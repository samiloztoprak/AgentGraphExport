// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentObjectDiff.h"

#include "Animation/AnimNodeBase.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace
{
	/** Properties that are noise or not user editable data. */
	constexpr EPropertyFlags DiffSkippedFlags = CPF_Transient | CPF_Deprecated | CPF_InstancedReference | CPF_ContainsInstancedReference;
	/** Struct fields that are never worth listing. */
	constexpr EPropertyFlags DiffStructSkippedFlags = CPF_Transient | CPF_Deprecated;

	TSharedPtr<FJsonValue> DiffString(const FString& Text)
	{
		return MakeShared<FJsonValueString>(Text);
	}

	bool IsDiffScalar(const FProperty* Property)
	{
		return CastField<FNumericProperty>(Property) || CastField<FBoolProperty>(Property) || CastField<FNameProperty>(Property)
			|| CastField<FStrProperty>(Property) || CastField<FTextProperty>(Property) || CastField<FEnumProperty>(Property)
			|| CastField<FObjectPropertyBase>(Property);
	}

	/** Small flat structs (vectors, colors, gameplay tags, ...) read better as one line. */
	bool IsDiffLeafStruct(const UScriptStruct* Struct)
	{
		if (Struct->StructFlags & STRUCT_ExportTextItemNative)
		{
			return true;
		}
		int32 Count = 0;
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			if (++Count > 4 || !IsDiffScalar(*It))
			{
				return false;
			}
		}
		return true;
	}

	TSharedPtr<FJsonValue> DiffSingleValue(const FProperty* Property, const void* Value, const void* Default, int32 Depth);

	TSharedPtr<FJsonValue> DiffLeaf(const FProperty* Property, const void* Value)
	{
		FString Text;
		Property->ExportText_Direct(Text, Value, nullptr, nullptr, PPF_None);
		return DiffString(FAgentObjectDiff::ClampString(Text));
	}

	void DiffAppendOverflow(TArray<TSharedPtr<FJsonValue>>& Elements, int32 Total)
	{
		if (Total > FAgentObjectDiff::MaxElements)
		{
			Elements.Add(DiffString(FString::Printf(TEXT("... %d more elements not listed (total %d)"), Total - FAgentObjectDiff::MaxElements, Total)));
		}
	}

	TSharedPtr<FJsonValue> DiffStruct(const FStructProperty* Property, const void* Value, const void* Default, int32 Depth)
	{
		FStructOnScope Fallback;
		if (!Default)
		{
			Fallback.Initialize(Property->Struct);
			Default = Fallback.GetStructMemory();
		}
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		for (TFieldIterator<FProperty> It(Property->Struct); It; ++It)
		{
			const FProperty* Field = *It;
			const FStructProperty* FieldStruct = CastField<FStructProperty>(Field);
			if (Field->HasAnyPropertyFlags(DiffStructSkippedFlags) || (FieldStruct && FieldStruct->Struct->IsChildOf(FPoseLinkBase::StaticStruct())))
			{
				continue;
			}
			const void* FieldValue = Field->ContainerPtrToValuePtr<void>(Value);
			const void* FieldDefault = Field->ContainerPtrToValuePtr<void>(Default);
			if (!Field->Identical(FieldValue, FieldDefault))
			{
				Object->SetField(Field->GetName(), FAgentObjectDiff::ValueToJson(Field, FieldValue, FieldDefault, Depth + 1));
			}
		}
		return Object->Values.IsEmpty() ? DiffString(TEXT("(defaults)")) : MakeShared<FJsonValueObject>(Object);
	}

	TSharedPtr<FJsonValue> DiffSingleValue(const FProperty* Property, const void* Value, const void* Default, int32 Depth)
	{
		if (Depth > FAgentObjectDiff::MaxValueDepth)
		{
			return DiffLeaf(Property, Value);
		}
		if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
		{
			FScriptArrayHelper Helper(Array, Value);
			TArray<TSharedPtr<FJsonValue>> Elements;
			for (int32 Index = 0; Index < FMath::Min(Helper.Num(), FAgentObjectDiff::MaxElements); ++Index)
			{
				Elements.Add(FAgentObjectDiff::ValueToJson(Array->Inner, Helper.GetRawPtr(Index), nullptr, Depth + 1));
			}
			DiffAppendOverflow(Elements, Helper.Num());
			return MakeShared<FJsonValueArray>(Elements);
		}
		if (const FSetProperty* Set = CastField<FSetProperty>(Property))
		{
			FScriptSetHelper Helper(Set, Value);
			TArray<TSharedPtr<FJsonValue>> Elements;
			for (int32 Index = 0; Index < Helper.GetMaxIndex() && Elements.Num() < FAgentObjectDiff::MaxElements; ++Index)
			{
				if (Helper.IsValidIndex(Index))
				{
					Elements.Add(FAgentObjectDiff::ValueToJson(Set->ElementProp, Helper.GetElementPtr(Index), nullptr, Depth + 1));
				}
			}
			DiffAppendOverflow(Elements, Helper.Num());
			return MakeShared<FJsonValueArray>(Elements);
		}
		if (const FMapProperty* Map = CastField<FMapProperty>(Property))
		{
			FScriptMapHelper Helper(Map, Value);
			TSharedRef<FJsonObject> Entries = MakeShared<FJsonObject>();
			for (int32 Index = 0; Index < Helper.GetMaxIndex() && Entries->Values.Num() < FAgentObjectDiff::MaxElements; ++Index)
			{
				if (!Helper.IsValidIndex(Index))
				{
					continue;
				}
				FString Key;
				Map->KeyProp->ExportText_Direct(Key, Helper.GetKeyPtr(Index), nullptr, nullptr, PPF_None);
				Entries->SetField(Key, FAgentObjectDiff::ValueToJson(Map->ValueProp, Helper.GetValuePtr(Index), nullptr, Depth + 1));
			}
			if (Helper.Num() > FAgentObjectDiff::MaxElements)
			{
				Entries->SetStringField(TEXT("..."), FString::Printf(TEXT("%d more entries not listed (total %d)"), Helper.Num() - FAgentObjectDiff::MaxElements, Helper.Num()));
			}
			return MakeShared<FJsonValueObject>(Entries);
		}
		if (const FStructProperty* Struct = CastField<FStructProperty>(Property); Struct && !IsDiffLeafStruct(Struct->Struct))
		{
			return DiffStruct(Struct, Value, Default, Depth);
		}
		return DiffLeaf(Property, Value);
	}

	/** Compact text of one JSON value, shared by arrays and objects. */
	void DiffAppendCompact(FString& Out, const TSharedPtr<FJsonValue>& Value)
	{
		if (!Value.IsValid())
		{
			return;
		}
		FString String;
		if (Value->TryGetString(String))
		{
			Out += String;
			return;
		}
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (Value->TryGetArray(Array) && Array)
		{
			Out += TEXT("[");
			for (int32 Index = 0; Index < Array->Num(); ++Index)
			{
				Out += Index ? TEXT(", ") : TEXT("");
				DiffAppendCompact(Out, (*Array)[Index]);
			}
			Out += TEXT("]");
			return;
		}
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (Value->TryGetObject(Object) && Object)
		{
			Out += TEXT("{");
			bool bFirst = true;
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : (*Object)->Values)
			{
				Out += bFirst ? TEXT("") : TEXT(", ");
				bFirst = false;
				Out += Field.Key + TEXT("=");
				DiffAppendCompact(Out, Field.Value);
			}
			Out += TEXT("}");
		}
	}
}

FString FAgentObjectDiff::ClampString(const FString& Text)
{
	return Text.Len() <= MaxStringLength ? Text
		: Text.Left(MaxStringLength) + FString::Printf(TEXT("... [truncated, total %d chars]"), Text.Len());
}

TSharedPtr<FJsonValue> FAgentObjectDiff::ValueToJson(const FProperty* Property, const void* Value, const void* Default, int32 Depth)
{
	if (Property->ArrayDim <= 1)
	{
		return DiffSingleValue(Property, Value, Default, Depth);
	}
	TArray<TSharedPtr<FJsonValue>> Elements;
	for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
	{
		const int32 Offset = Index * Property->GetElementSize();
		Elements.Add(DiffSingleValue(Property, static_cast<const uint8*>(Value) + Offset,
			Default ? static_cast<const uint8*>(Default) + Offset : nullptr, Depth + 1));
	}
	return MakeShared<FJsonValueArray>(Elements);
}

TSharedPtr<FJsonValue> FAgentObjectDiff::ValueToJsonInContainer(const FProperty* Property, const void* Container, const void* BaselineContainer)
{
	return ValueToJson(Property, Property->ContainerPtrToValuePtr<void>(Container),
		BaselineContainer ? Property->ContainerPtrToValuePtr<void>(BaselineContainer) : nullptr);
}

FString FAgentObjectDiff::ToCompactText(const TSharedPtr<FJsonValue>& Value)
{
	FString Out;
	DiffAppendCompact(Out, Value);
	return Out;
}

void FAgentObjectDiff::RenderMarkdown(FString& Out, const FString& Name, const TSharedPtr<FJsonValue>& Value, int32 Indent)
{
	if (!Value.IsValid())
	{
		return;
	}
	const FString Pad = FString::ChrN(Indent * 2, TEXT(' '));
	FString String;
	if (Value->TryGetString(String))
	{
		String.ReplaceInline(TEXT("\r"), TEXT(""));
		String.ReplaceInline(TEXT("\n"), TEXT("\\n"));
		Out += FString::Printf(TEXT("%s- %s = %s\n"), *Pad, *Name, *String);
		return;
	}
	const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
	if (Value->TryGetArray(Array) && Array)
	{
		Out += FString::Printf(TEXT("%s- %s: (%d)\n"), *Pad, *Name, Array->Num());
		for (int32 Index = 0; Index < Array->Num(); ++Index)
		{
			RenderMarkdown(Out, FString::Printf(TEXT("[%d]"), Index), (*Array)[Index], Indent + 1);
		}
		return;
	}
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (Value->TryGetObject(Object) && Object)
	{
		Out += FString::Printf(TEXT("%s- %s:\n"), *Pad, *Name);
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : (*Object)->Values)
		{
			RenderMarkdown(Out, Field.Key, Field.Value, Indent + 1);
		}
	}
}

TSharedRef<FJsonObject> FAgentObjectDiff::ChangedProperties(const UObject* Object, const UObject* Baseline)
{
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	if (!Object || !Baseline || !Object->GetClass()->IsChildOf(Baseline->GetClass()))
	{
		return Result;
	}

	int32 Count = 0;
	for (TFieldIterator<FProperty> It(Baseline->GetClass()); It; ++It)
	{
		const FProperty* Property = *It;
		if (!Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(DiffSkippedFlags))
		{
			continue;
		}
		if (Property->Identical_InContainer(Object, Baseline))
		{
			continue;
		}
		if (++Count > MaxProperties)
		{
			Result->SetStringField(TEXT("_truncated"), FString::Printf(TEXT("more than %d changed properties"), MaxProperties));
			break;
		}
		Result->SetField(Property->GetName(), ValueToJsonInContainer(Property, Object, Baseline));
	}
	return Result;
}
