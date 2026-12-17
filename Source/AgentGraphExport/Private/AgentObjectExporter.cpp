// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentObjectExporter.h"

#include "AgentCameraSupport.h"
#include "AgentExportFiles.h"
#include "AgentExportPolicy.h"
#include "AgentObjectDiff.h"

#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/AnimTypes.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "UObject/UnrealType.h"
#include "UObject/StructOnScope.h"

namespace
{
	/** Properties that are never useful. */
	constexpr EPropertyFlags SkippedFlags = CPF_Transient | CPF_Deprecated;

	TSharedPtr<FJsonValue> Str(const FString& Text)
	{
		return MakeShared<FJsonValueString>(Text);
	}

	/**
	 * Safety net against runaway nesting only. Object cycles are handled by State.Ids ("ref"),
	 * so real data is never cut by this; reaching it is marked in the output.
	 */
	constexpr int32 ObjectMaxDepth = 64;

	/** Markdown values longer than this are written as a fenced block instead of one list line. */
	constexpr int32 LongValueLength = 200;

	/** Editor graph data of an asset is noise for a data export. */
	bool IsEditorGraphObject(const UObject* Object)
	{
		return Object->IsA<UEdGraph>() || Object->IsA<UEdGraphNode>();
	}

	/** An empty collection is written as "none" so that "empty" and "not shown" cannot be confused. */
	TSharedPtr<FJsonValue> ExplicitNone(const TSharedPtr<FJsonValue>& Json)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		return Json.IsValid() && Json->TryGetArray(Array) && Array && Array->IsEmpty() ? Str(TEXT("none")) : Json;
	}
}

/** State of one export. */
struct FAgentObjectExporter::FState
{
	const UObject* Root = nullptr;
	TMap<const UObject*, int32> Ids;
};

bool FAgentObjectExporter::NeedsExpansion(const FProperty* Property, int32 Depth)
{
	if (Depth > ObjectMaxDepth)
	{
		return false;
	}
	if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
	{
		return !ObjectProperty->IsA<FSoftObjectProperty>();
	}
	if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
	{
		for (TFieldIterator<FProperty> It(StructProperty->Struct); It; ++It)
		{
			if (NeedsExpansion(*It, Depth + 1))
			{
				return true;
			}
		}
		return false;
	}
	if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
	{
		return NeedsExpansion(ArrayProperty->Inner, Depth + 1);
	}
	if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
	{
		return NeedsExpansion(SetProperty->ElementProp, Depth + 1);
	}
	if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
	{
		return NeedsExpansion(MapProperty->KeyProp, Depth + 1) || NeedsExpansion(MapProperty->ValueProp, Depth + 1);
	}
	return false;
}

TSharedRef<FJsonObject> FAgentObjectExporter::StructToJson(const UStruct* Struct, const void* Data, const void* Defaults, FState& State, int32 Depth)
{
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	if (Depth > ObjectMaxDepth)
	{
		Result->SetStringField(TEXT("_max_depth"), TEXT("nesting limit reached, remaining properties not listed"));
		return Result;
	}
	for (TFieldIterator<FProperty> It(Struct); It; ++It)
	{
		const FProperty* Property = *It;
		if (Property->HasAnyPropertyFlags(SkippedFlags))
		{
			continue;
		}
		const void* Value = Property->ContainerPtrToValuePtr<void>(Data);
		const void* Default = Defaults ? Property->ContainerPtrToValuePtr<void>(Defaults) : nullptr;
		if (const TSharedPtr<FJsonValue> Custom = CustomPropertyJson(Struct, Data, Property, State, Depth + 1))
		{
			Result->SetField(Property->GetName(), Custom);
			continue;
		}
		if (Default && Property->Identical(Value, Default) && !AgentExportPolicy::ShouldAlwaysShow(Struct, Property))
		{
			continue;
		}
		if (const TSharedPtr<FJsonValue> Json = ExplicitNone(PropertyToJson(Property, Value, Default, State, Depth + 1)))
		{
			Result->SetField(Property->GetName(), Json);
		}
	}
	return Result;
}

TSharedPtr<FJsonValue> FAgentObjectExporter::PropertyToJson(const FProperty* Property, const void* Value, const void* Default, FState& State, int32 Depth)
{
	if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
		ObjectProperty && !ObjectProperty->IsA<FSoftObjectProperty>())
	{
		const UObject* Target = ObjectProperty->GetObjectPropertyValue(Value);
		if (!Target)
		{
			return Str(TEXT("None"));
		}
		if (IsEditorGraphObject(Target))
		{
			return nullptr;
		}
		// Owned objects (outer chain reaches the asset) are expanded, everything else is a path.
		return Target->IsIn(State.Root) ? ObjectToJson(Target, State, Depth) : Str(Target->GetPathName());
	}
	if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
	{
		if (FAgentObjectDiff::HasSpecialStructExport(StructProperty->Struct) || !NeedsExpansion(Property))
		{
			return FAgentObjectDiff::ValueToJson(Property, Value, Default);
		}
		FStructOnScope Fallback;
		if (!Default)
		{
			Fallback.Initialize(StructProperty->Struct);
			Default = Fallback.GetStructMemory();
		}
		return MakeShared<FJsonValueObject>(StructToJson(StructProperty->Struct, Value, Default, State, Depth));
	}
	if (!NeedsExpansion(Property))
	{
		return FAgentObjectDiff::ValueToJson(Property, Value, Default);
	}
	if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
	{
		FScriptArrayHelper Helper(ArrayProperty, Value);
		TArray<TSharedPtr<FJsonValue>> Elements;
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			if (const TSharedPtr<FJsonValue> Element = PropertyToJson(ArrayProperty->Inner, Helper.GetRawPtr(Index), nullptr, State, Depth + 1))
			{
				Elements.Add(Element);
			}
		}
		return MakeShared<FJsonValueArray>(Elements);
	}
	if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
	{
		FScriptSetHelper Helper(SetProperty, Value);
		TArray<TSharedPtr<FJsonValue>> Elements;
		for (int32 Index = 0; Index < Helper.GetMaxIndex(); ++Index)
		{
			if (!Helper.IsValidIndex(Index))
			{
				continue;
			}
			if (const TSharedPtr<FJsonValue> Element = PropertyToJson(SetProperty->ElementProp, Helper.GetElementPtr(Index), nullptr, State, Depth + 1))
			{
				Elements.Add(Element);
			}
		}
		return MakeShared<FJsonValueArray>(Elements);
	}
	if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
	{
		FScriptMapHelper Helper(MapProperty, Value);
		TArray<TSharedPtr<FJsonValue>> Entries;
		for (int32 Index = 0; Index < Helper.GetMaxIndex(); ++Index)
		{
			if (!Helper.IsValidIndex(Index))
			{
				continue;
			}
			TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			if (const TSharedPtr<FJsonValue> Key = PropertyToJson(MapProperty->KeyProp, Helper.GetKeyPtr(Index), nullptr, State, Depth + 1))
			{
				Entry->SetField(TEXT("key"), Key);
			}
			if (const TSharedPtr<FJsonValue> MapValue = PropertyToJson(MapProperty->ValueProp, Helper.GetValuePtr(Index), nullptr, State, Depth + 1))
			{
				Entry->SetField(TEXT("value"), MapValue);
			}
			Entries.Add(MakeShared<FJsonValueObject>(Entry));
		}
		return MakeShared<FJsonValueArray>(Entries);
	}
	return FAgentObjectDiff::ValueToJson(Property, Value, Default);
}

TSharedPtr<FJsonValue> FAgentObjectExporter::CustomPropertyJson(const UStruct* Struct, const void* Data, const FProperty* Property, FState& State, int32 Depth)
{
	if (Property->GetFName() == TEXT("Notifies") && Struct->IsChildOf(UAnimSequenceBase::StaticClass()))
	{
		return NotifiesToJson(static_cast<const UAnimSequenceBase*>(static_cast<const UObject*>(Data)), State, Depth);
	}
	return nullptr;
}

TSharedPtr<FJsonValue> FAgentObjectExporter::NotifiesToJson(const UAnimSequenceBase* Sequence, FState& State, int32 Depth)
{
	if (Sequence->Notifies.IsEmpty())
	{
		return Str(TEXT("none"));
	}
	TArray<int32> Order;
	for (int32 Index = 0; Index < Sequence->Notifies.Num(); ++Index)
	{
		Order.Add(Index);
	}
	Order.StableSort([Sequence](int32 A, int32 B) { return Sequence->Notifies[A].GetTriggerTime() < Sequence->Notifies[B].GetTriggerTime(); });

	TArray<TSharedPtr<FJsonValue>> Entries;
	for (const int32 Index : Order)
	{
		const FAnimNotifyEvent& Event = Sequence->Notifies[Index];
		TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		// Time is the moment the notify fires (link time plus trigger offset), in seconds on this asset's timeline.
		Entry->SetStringField(TEXT("Time"), FAgentObjectDiff::FormatNumber(Event.GetTriggerTime()));
		if (Event.NotifyStateClass)
		{
			Entry->SetStringField(TEXT("Duration"), FAgentObjectDiff::FormatNumber(Event.GetDuration()));
			Entry->SetStringField(TEXT("EndTime"), FAgentObjectDiff::FormatNumber(Event.GetEndTriggerTime()));
		}
		Entry->SetStringField(TEXT("Name"), Event.NotifyName.ToString());
		if (Event.Notify)
		{
			Entry->SetField(TEXT("Notify"), ObjectToJson(Event.Notify, State, Depth + 1));
		}
		if (Event.NotifyStateClass)
		{
			Entry->SetField(TEXT("NotifyState"), ObjectToJson(Event.NotifyStateClass, State, Depth + 1));
		}
		Entry->SetStringField(TEXT("Track"), FString::FromInt(Event.TrackIndex));
		if (!FMath::IsNearlyEqual(Event.NotifyTriggerChance, 1.f))
		{
			Entry->SetStringField(TEXT("TriggerChance"), FAgentObjectDiff::FormatNumber(Event.NotifyTriggerChance));
		}
		Entries.Add(MakeShared<FJsonValueObject>(Entry));
	}
	return MakeShared<FJsonValueArray>(Entries);
}

TSharedPtr<FJsonValue> FAgentObjectExporter::ObjectToJson(const UObject* Object, FState& State, int32 Depth)
{
	if (const int32* Existing = State.Ids.Find(Object))
	{
		TSharedRef<FJsonObject> Ref = MakeShared<FJsonObject>();
		Ref->SetNumberField(TEXT("ref"), *Existing);
		return MakeShared<FJsonValueObject>(Ref);
	}
	if (Depth > ObjectMaxDepth)
	{
		return Str(FString::Printf(TEXT("<%s not expanded: nesting limit>"), *Object->GetName()));
	}
	const int32 Id = State.Ids.Num() + 1;
	State.Ids.Add(Object, Id);

	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("id"), Id);
	Result->SetStringField(TEXT("class"), Object->GetClass()->GetName());
	Result->SetStringField(TEXT("name"), Object->GetName());
	Result->SetObjectField(TEXT("properties"), StructToJson(Object->GetClass(), Object, Object->GetClass()->GetDefaultObject(false), State, Depth));
	return MakeShared<FJsonValueObject>(Result);
}

void FAgentObjectExporter::Render(FString& Markdown, const FString& Name, const TSharedPtr<FJsonValue>& Value, int32 Indent)
{
	const FString Pad = FString::ChrN(Indent * 2, TEXT(' '));
	if (!Value.IsValid())
	{
		return;
	}
	FString String;
	if (Value->TryGetString(String))
	{
		if (String.Contains(TEXT("\n")) || String.Len() > LongValueLength)
		{
			// Long or multi-line values go into a fenced block below the list item so they stay readable.
			const FString Fence = String.Contains(TEXT("```")) ? TEXT("~~~~") : TEXT("```");
			const FString Inner = Pad + TEXT("  ");
			const FString Body = String.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), *(TEXT("\n") + Inner));
			Markdown += FString::Printf(TEXT("%s- %s =\n%s%s\n%s%s\n%s%s\n"), *Pad, *Name, *Inner, *Fence, *Inner, *Body, *Inner, *Fence);
			return;
		}
		Markdown += FString::Printf(TEXT("%s- %s = %s\n"), *Pad, *Name, *String);
		return;
	}
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (Value->TryGetObject(Object) && Object)
	{
		double Ref = 0;
		if ((*Object)->TryGetNumberField(TEXT("ref"), Ref))
		{
			Markdown += FString::Printf(TEXT("%s- %s: ref #%d\n"), *Pad, *Name, static_cast<int32>(Ref));
			return;
		}
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		if ((*Object)->TryGetObjectField(TEXT("properties"), Properties))
		{
			// Expanded object.
			const FString ClassName = (*Object)->GetStringField(TEXT("class"));
			const FString ObjectName = (*Object)->GetStringField(TEXT("name"));
			const FString NameSuffix = ObjectName == ClassName ? FString() : FString::Printf(TEXT(", %s"), *ObjectName);
			Markdown += FString::Printf(TEXT("%s- %s: %s (#%d%s)\n"), *Pad, *Name, *ClassName, static_cast<int32>((*Object)->GetNumberField(TEXT("id"))), *NameSuffix);
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : (*Properties)->Values)
			{
				Render(Markdown, Field.Key, Field.Value, Indent + 1);
			}
			return;
		}
		Markdown += FString::Printf(TEXT("%s- %s:\n"), *Pad, *Name);
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : (*Object)->Values)
		{
			Render(Markdown, Field.Key, Field.Value, Indent + 1);
		}
		return;
	}
	const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
	if (Value->TryGetArray(Array) && Array)
	{
		Markdown += FString::Printf(TEXT("%s- %s: (%d)\n"), *Pad, *Name, Array->Num());
		for (int32 Index = 0; Index < Array->Num(); ++Index)
		{
			Render(Markdown, FString::Printf(TEXT("[%d]"), Index), (*Array)[Index], Indent + 1);
		}
	}
}

FString FAgentObjectExporter::Export(UObject* Asset, const FString& OutputDir)
{
	if (!Asset)
	{
		return FString();
	}
	FState State;
	State.Root = Asset;
	State.Ids.Add(Asset, 1);
	// Camera parameters that are driven by a variable or a rig interface parameter name it instead of printing an id.
	const TMap<uint32, FString> VariableNames = AgentCameraSupport::CollectVariableNames(Asset);
	FAgentObjectDiff::FVariableNameScope VariableNameScope(VariableNames);

	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("asset"), Asset->GetName());
	Root->SetStringField(TEXT("path"), Asset->GetOutermost()->GetName());
	Root->SetStringField(TEXT("class"), Asset->GetClass()->GetName());
	const TSharedRef<FJsonObject> Properties = StructToJson(Asset->GetClass(), Asset, Asset->GetClass()->GetDefaultObject(false), State, 0);
	Root->SetObjectField(TEXT("properties"), Properties);

	FString PropertiesMarkdown;
	int32 LineCount = 0;
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Properties->Values)
	{
		Render(PropertiesMarkdown, Field.Key, Field.Value, 0);
	}
	for (const TCHAR Char : PropertiesMarkdown)
	{
		LineCount += (Char == TEXT('\n')) ? 1 : 0;
	}

	FAgentAssetExport Result;
	Result.Name = Asset->GetName();
	Result.PackagePath = Asset->GetOutermost()->GetName();
	Result.ClassName = Asset->GetClass()->GetName();
	Result.Header = FString::Printf(TEXT("Path: %s · Class: %s"), *Result.PackagePath, *Result.ClassName);
	Result.Stats = FString::Printf(TEXT("properties %d, objects %d"), Properties->Values.Num(), State.Ids.Num());
	Result.Json = Root;
	constexpr int32 MaxInlineLines = 120;
	if (LineCount > MaxInlineLines)
	{
		FAgentDoc& Doc = Result.Docs.AddDefaulted_GetRef();
		Doc.Section = TEXT("Data");
		Doc.Title = TEXT("Properties");
		Doc.RelPath = TEXT("data/properties.md");
		Doc.Body = TEXT("# Properties\n") + PropertiesMarkdown;
		Doc.Note = FString::Printf(TEXT("%d lines"), LineCount);
	}
	else
	{
		Result.SummaryBody = TEXT("## Properties\n") + PropertiesMarkdown;
	}
	return AgentExportFiles::Write(Asset, Result, OutputDir);
}
