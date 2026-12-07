// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentObjectDiff.h"

#include "AgentExportPolicy.h"

#include "Animation/AnimNodeBase.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace
{
	/** FCameraVariableID::INVALID (GameplayCameras, CameraVariableTableFwd.h): a parameter that is not driven by a variable. */
	constexpr uint32 AgentDiffInvalidVariableId = 0xFFFFFFFF;
	/** Names for camera variable ids, set by FAgentObjectDiff::FVariableNameScope. */
	const TMap<uint32, FString>* AgentDiffVariableNames = nullptr;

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
	TSharedPtr<FJsonValue> DiffStructFields(const UScriptStruct* Struct, const void* Value, const void* Default, int32 Depth);

	/** Camera parameter number with the float noise removed: 72 instead of 72.000000. */
	FString DiffNumberText(const FProperty* Property, const void* Value)
	{
		if (const FFloatProperty* Float = CastField<FFloatProperty>(Property))
		{
			return FAgentObjectDiff::FormatNumber(Float->GetPropertyValue(Value));
		}
		if (const FDoubleProperty* Double = CastField<FDoubleProperty>(Property))
		{
			return FAgentObjectDiff::FormatNumber(Double->GetPropertyValue(Value));
		}
		return FAgentObjectDiff::TrimFloatText(FAgentObjectDiff::LeafText(Property, Value));
	}

	bool DiffReadVariableId(const UScriptStruct* ParameterStruct, const void* Parameter, uint32& OutId)
	{
		const FStructProperty* IdProperty = CastField<FStructProperty>(ParameterStruct->FindPropertyByName(TEXT("VariableID")));
		const FNumericProperty* Raw = IdProperty ? CastField<FNumericProperty>(IdProperty->Struct->FindPropertyByName(TEXT("Value"))) : nullptr;
		if (!Raw)
		{
			return false;
		}
		OutId = static_cast<uint32>(Raw->GetUnsignedIntPropertyValue(IdProperty->ContainerPtrToValuePtr<void>(Parameter)));
		return true;
	}

	/** Appends " [override]" / " [inherited]" to a bag property's value (strings) or adds a "_state" field (objects). */
	TSharedPtr<FJsonValue> DiffWithOverrideState(const TSharedPtr<FJsonValue>& Json, bool bOverridden)
	{
		const TCHAR* State = bOverridden ? TEXT("override") : TEXT("inherited, not applied");
		FString Text;
		if (Json->TryGetString(Text))
		{
			return DiffString(FString::Printf(TEXT("%s [%s]"), *Text, State));
		}
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (Json->TryGetObject(Object) && Object)
		{
			(*Object)->SetStringField(TEXT("_state"), State);
		}
		return Json;
	}

	/** One line per bag property, with its override state when the bag type has an override list. */
	TSharedPtr<FJsonValue> DiffBag(const FAgentObjectDiff::FPropertyBagView& View, int32 Depth)
	{
		if (!View.Struct || !View.Memory || View.Struct->GetPropertyDescs().IsEmpty())
		{
			return DiffString(TEXT("(empty)"));
		}
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		if (View.bHasOverrideList)
		{
			int32 Overridden = 0;
			for (const FPropertyBagPropertyDesc& Desc : View.Struct->GetPropertyDescs())
			{
				Overridden += View.OverriddenIds.Contains(Desc.ID) ? 1 : 0;
			}
			Object->SetStringField(TEXT("_overrides"), FString::Printf(TEXT("%d of %d overridden; inherited values are stored copies that are not applied, the default of the referenced rig or prefab wins"), Overridden, View.Struct->GetPropertyDescs().Num()));
		}
		for (const FPropertyBagPropertyDesc& Desc : View.Struct->GetPropertyDescs())
		{
			if (!Desc.CachedProperty)
			{
				continue;
			}
			TSharedPtr<FJsonValue> Json = FAgentObjectDiff::ValueToJson(Desc.CachedProperty, Desc.CachedProperty->ContainerPtrToValuePtr<void>(View.Memory), nullptr, Depth + 1);
			if (Json.IsValid() && View.bHasOverrideList)
			{
				Json = DiffWithOverrideState(Json, View.OverriddenIds.Contains(Desc.ID));
			}
			Object->SetField(Desc.Name.ToString(), Json);
		}
		return MakeShared<FJsonValueObject>(Object);
	}

	/** An FInstancedStruct holds any struct (or a property bag); show its fields instead of one export text line. */
	TSharedPtr<FJsonValue> DiffInstancedStruct(const void* Value, int32 Depth)
	{
		const FInstancedStruct& Instance = *static_cast<const FInstancedStruct*>(Value);
		if (!Instance.IsValid())
		{
			return DiffString(TEXT("(none)"));
		}
		const UScriptStruct* Inner = Instance.GetScriptStruct();
		if (const UPropertyBag* BagStruct = Cast<UPropertyBag>(Inner))
		{
			FAgentObjectDiff::FPropertyBagView View;
			View.Struct = BagStruct;
			View.Memory = Instance.GetMemory();
			return DiffBag(View, Depth);
		}
		const TSharedPtr<FJsonValue> Fields = DiffStructFields(Inner, Instance.GetMemory(), nullptr, Depth);
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (Fields->TryGetObject(Object) && Object)
		{
			(*Object)->Values.Add(TEXT("_struct"), DiffString(Inner->GetName()));
			return Fields;
		}
		return DiffString(FString::Printf(TEXT("%s (defaults)"), *Inner->GetName()));
	}

	TSharedPtr<FJsonValue> DiffLeaf(const FProperty* Property, const void* Value)
	{
		return DiffString(FAgentObjectDiff::ClampString(FAgentObjectDiff::LeafText(Property, Value)));
	}

	void DiffAppendOverflow(TArray<TSharedPtr<FJsonValue>>& Elements, int32 Total)
	{
		if (Total > FAgentObjectDiff::MaxElements)
		{
			Elements.Add(DiffString(FString::Printf(TEXT("... %d more elements not listed (total %d)"), Total - FAgentObjectDiff::MaxElements, Total)));
		}
	}

	TSharedPtr<FJsonValue> DiffStructFields(const UScriptStruct* Struct, const void* Value, const void* Default, int32 Depth)
	{
		FStructOnScope Fallback;
		if (!Default)
		{
			Fallback.Initialize(Struct);
			Default = Fallback.GetStructMemory();
		}
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			const FProperty* Field = *It;
			const FStructProperty* FieldStruct = CastField<FStructProperty>(Field);
			if (Field->HasAnyPropertyFlags(DiffStructSkippedFlags) || (FieldStruct && FieldStruct->Struct->IsChildOf(FPoseLinkBase::StaticStruct())))
			{
				continue;
			}
			const void* FieldValue = Field->ContainerPtrToValuePtr<void>(Value);
			const void* FieldDefault = Field->ContainerPtrToValuePtr<void>(Default);
			if (AgentExportPolicy::ShouldAlwaysShow(Struct, Field) || !Field->Identical(FieldValue, FieldDefault))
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
				const FString Key = FAgentObjectDiff::LeafText(Map->KeyProp, Helper.GetKeyPtr(Index));
				Entries->SetField(Key, FAgentObjectDiff::ValueToJson(Map->ValueProp, Helper.GetValuePtr(Index), nullptr, Depth + 1));
			}
			if (Helper.Num() > FAgentObjectDiff::MaxElements)
			{
				Entries->SetStringField(TEXT("..."), FString::Printf(TEXT("%d more entries not listed (total %d)"), Helper.Num() - FAgentObjectDiff::MaxElements, Helper.Num()));
			}
			return MakeShared<FJsonValueObject>(Entries);
		}
		if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
		{
			if (Struct->Struct == FInstancedStruct::StaticStruct())
			{
				return DiffInstancedStruct(Value, Depth);
			}
			FAgentObjectDiff::FPropertyBagView Bag;
			if (FAgentObjectDiff::ReadPropertyBag(Struct->Struct, Value, Bag))
			{
				return DiffBag(Bag, Depth);
			}
			if (FAgentObjectDiff::IsCameraParameterStruct(Struct->Struct))
			{
				return DiffString(FAgentObjectDiff::CameraParameterText(Struct->Struct, Value, true));
			}
			if (!IsDiffLeafStruct(Struct->Struct))
			{
				return DiffStructFields(Struct->Struct, Value, Default, Depth);
			}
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

FAgentObjectDiff::FVariableNameScope::FVariableNameScope(const TMap<uint32, FString>& Names)
	: Previous(AgentDiffVariableNames)
{
	AgentDiffVariableNames = &Names;
}

FAgentObjectDiff::FVariableNameScope::~FVariableNameScope()
{
	AgentDiffVariableNames = Previous;
}

FString FAgentObjectDiff::LeafText(const FProperty* Property, const void* Value)
{
	// Data == Delta forces the export; with a null delta FProperty::ExportText_Direct writes nothing for zero, false and empty values.
	FString Text;
	Property->ExportText_Direct(Text, Value, Value, nullptr, PPF_None);
	return Text;
}

FString FAgentObjectDiff::FormatNumber(double Value, int32 MaxFractionalDigits)
{
	FString Text = FString::Printf(TEXT("%.*f"), MaxFractionalDigits, Value);
	if (Text.Contains(TEXT(".")))
	{
		while (Text.EndsWith(TEXT("0")))
		{
			Text.LeftChopInline(1);
		}
		if (Text.EndsWith(TEXT(".")))
		{
			Text.LeftChopInline(1);
		}
	}
	return Text == TEXT("-0") ? FString(TEXT("0")) : Text;
}

FString FAgentObjectDiff::TrimFloatText(const FString& Text)
{
	FString Out;
	Out.Reserve(Text.Len());
	const int32 Length = Text.Len();
	int32 Index = 0;
	while (Index < Length)
	{
		const bool bFraction = Text[Index] == TEXT('.') && Index > 0 && FChar::IsDigit(Text[Index - 1])
			&& Index + 1 < Length && FChar::IsDigit(Text[Index + 1]);
		if (!bFraction)
		{
			Out.AppendChar(Text[Index++]);
			continue;
		}
		int32 End = Index + 1;
		while (End < Length && FChar::IsDigit(Text[End]))
		{
			++End;
		}
		int32 Last = End;
		while (Last > Index + 1 && Text[Last - 1] == TEXT('0'))
		{
			--Last;
		}
		Out += Last > Index + 1 ? Text.Mid(Index, Last - Index) : FString();
		Index = End;
	}
	return Out;
}

bool FAgentObjectDiff::IsCameraParameterStruct(const UScriptStruct* Struct)
{
	const FStructProperty* Id = CastField<FStructProperty>(Struct->FindPropertyByName(TEXT("VariableID")));
	// A camera parameter has Value; a camera variable reference (no value of its own) has only VariableID and Variable.
	return Id && Id->Struct->GetName() == TEXT("CameraVariableID") && Struct->FindPropertyByName(TEXT("Variable"));
}

bool FAgentObjectDiff::HasSpecialStructExport(const UScriptStruct* Struct)
{
	return Struct == FInstancedStruct::StaticStruct() || Struct->IsChildOf(FInstancedPropertyBag::StaticStruct()) || IsCameraParameterStruct(Struct);
}

FString FAgentObjectDiff::CameraParameterText(const UScriptStruct* Struct, const void* Value, bool bIncludeLink)
{
	const FProperty* ValueProperty = Struct->FindPropertyByName(TEXT("Value"));
	const FString Text = ValueProperty ? DiffNumberText(ValueProperty, ValueProperty->ContainerPtrToValuePtr<void>(Value)) : FString();
	if (!bIncludeLink)
	{
		return Text;
	}
	FString Link;
	const FObjectPropertyBase* Variable = CastField<FObjectPropertyBase>(Struct->FindPropertyByName(TEXT("Variable")));
	if (const UObject* VariableAsset = Variable ? Variable->GetObjectPropertyValue_InContainer(Value) : nullptr)
	{
		Link = FString::Printf(TEXT("variable \"%s\""), *VariableAsset->GetName());
	}
	uint32 Id = AgentDiffInvalidVariableId;
	if (Link.IsEmpty() && DiffReadVariableId(Struct, Value, Id) && Id != AgentDiffInvalidVariableId)
	{
		const FString* Name = AgentDiffVariableNames ? AgentDiffVariableNames->Find(Id) : nullptr;
		Link = Name ? *Name : FString::Printf(TEXT("variable id %u"), Id);
	}
	if (Text.IsEmpty())
	{
		return Link.IsEmpty() ? FString(TEXT("(unbound variable reference)")) : Link; // a variable reference has no value of its own
	}
	return Link.IsEmpty() ? Text : FString::Printf(TEXT("%s (%s)"), *Text, *Link);
}

bool FAgentObjectDiff::ReadPropertyBag(const UScriptStruct* Struct, const void* Value, FPropertyBagView& OutView)
{
	if (!Struct->IsChildOf(FInstancedPropertyBag::StaticStruct()))
	{
		return false;
	}
	// A struct derived from FInstancedPropertyBag starts with the base, so the base view of the same memory is valid.
	const FInstancedPropertyBag& Bag = *static_cast<const FInstancedPropertyBag*>(Value);
	OutView.Struct = Bag.GetPropertyBagStruct();
	OutView.Memory = Bag.GetValue().GetMemory();
	// "Overridable" bags (GameplayCameras FInstancedOverridablePropertyBag) add a TArray<FGuid> of overridden property ids.
	for (TFieldIterator<FArrayProperty> It(Struct); It; ++It)
	{
		const FStructProperty* Inner = CastField<FStructProperty>(It->Inner);
		if (Inner && Inner->Struct == TBaseStructure<FGuid>::Get() && It->GetName().Contains(TEXT("Overrid")))
		{
			OutView.bHasOverrideList = true;
			FScriptArrayHelper Helper(*It, It->ContainerPtrToValuePtr<void>(Value));
			for (int32 Index = 0; Index < Helper.Num(); ++Index)
			{
				OutView.OverriddenIds.Add(*reinterpret_cast<const FGuid*>(Helper.GetRawPtr(Index)));
			}
			break;
		}
	}
	return true;
}
