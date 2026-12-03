// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentObjectExporter.h"

#include "AgentExportFiles.h"
#include "AgentObjectDiff.h"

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

	/** Marks container elements beyond FAgentObjectExporter::MaxElements explicitly instead of dropping them silently. */
	void ObjectAppendOverflow(TArray<TSharedPtr<FJsonValue>>& Elements, int32 Total)
	{
		if (Total > FAgentObjectExporter::MaxElements)
		{
			Elements.Add(Str(FString::Printf(TEXT("... %d more elements not listed (total %d)"), Total - FAgentObjectExporter::MaxElements, Total)));
		}
	}

	/** Editor graph data of an asset is noise for a data export. */
	bool IsEditorGraphObject(const UObject* Object)
	{
		return Object->IsA<UEdGraph>() || Object->IsA<UEdGraphNode>();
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
	if (Depth > MaxDepth)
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
	if (Depth > MaxDepth)
	{
		Result->SetStringField(TEXT("_truncated"), TEXT("max depth"));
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
		if (Default && Property->Identical(Value, Default))
		{
			continue;
		}
		if (const TSharedPtr<FJsonValue> Json = PropertyToJson(Property, Value, Default, State, Depth + 1))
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
		if (!NeedsExpansion(Property))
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
		for (int32 Index = 0; Index < FMath::Min(Helper.Num(), MaxElements); ++Index)
		{
			if (const TSharedPtr<FJsonValue> Element = PropertyToJson(ArrayProperty->Inner, Helper.GetRawPtr(Index), nullptr, State, Depth + 1))
			{
				Elements.Add(Element);
			}
		}
		ObjectAppendOverflow(Elements, Helper.Num());
		return MakeShared<FJsonValueArray>(Elements);
	}
	if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
	{
		FScriptSetHelper Helper(SetProperty, Value);
		TArray<TSharedPtr<FJsonValue>> Elements;
		for (int32 Index = 0; Index < Helper.GetMaxIndex() && Elements.Num() < MaxElements; ++Index)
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
		ObjectAppendOverflow(Elements, Helper.Num());
		return MakeShared<FJsonValueArray>(Elements);
	}
	if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
	{
		FScriptMapHelper Helper(MapProperty, Value);
		TArray<TSharedPtr<FJsonValue>> Entries;
		for (int32 Index = 0; Index < Helper.GetMaxIndex() && Entries.Num() < MaxElements; ++Index)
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
		ObjectAppendOverflow(Entries, Helper.Num());
		return MakeShared<FJsonValueArray>(Entries);
	}
	return FAgentObjectDiff::ValueToJson(Property, Value, Default);
}

TSharedPtr<FJsonValue> FAgentObjectExporter::ObjectToJson(const UObject* Object, FState& State, int32 Depth)
{
	if (const int32* Existing = State.Ids.Find(Object))
	{
		TSharedRef<FJsonObject> Ref = MakeShared<FJsonObject>();
		Ref->SetNumberField(TEXT("ref"), *Existing);
		return MakeShared<FJsonValueObject>(Ref);
	}
	if (Depth > MaxDepth || State.Ids.Num() >= MaxObjects)
	{
		return Str(FString::Printf(TEXT("<%s not expanded: limit>"), *Object->GetName()));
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
			Markdown += FString::Printf(TEXT("%s- %s: %s (#%d)\n"), *Pad, *Name, *(*Object)->GetStringField(TEXT("class")), static_cast<int32>((*Object)->GetNumberField(TEXT("id"))));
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
