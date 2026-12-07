// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;
class FProperty;
class UAnimSequenceBase;
class UObject;
class UStruct;

/**
 * Generic reflection based export of any asset (Data Assets, Gameplay Cameras assets, ...).
 * Only values that differ from the class defaults are listed. Objects owned by the asset
 * (same outer chain) are expanded as nested objects, other objects are written as paths.
 * Properties in AgentExportPolicy are listed even at their default, empty collections read "none".
 */
class FAgentObjectExporter
{
public:
	/** Writes the asset folder (summary, optional data file) below OutputDir. Returns the folder, empty on failure. */
	static FString Export(UObject* Asset, const FString& OutputDir);

	/** Maximum nesting depth of expanded objects and structs. */
	static constexpr int32 MaxDepth = 12;
	/** Maximum number of expanded objects per export. */
	static constexpr int32 MaxObjects = 500;
	/** Maximum listed elements of one array, set or map; the remainder is summarized as a count. */
	static constexpr int32 MaxElements = 500;

private:
	struct FState;

	static TSharedPtr<FJsonValue> ObjectToJson(const UObject* Object, FState& State, int32 Depth);
	static TSharedPtr<FJsonValue> PropertyToJson(const FProperty* Property, const void* Value, const void* Default, FState& State, int32 Depth);
	/** Properties exported in a custom form (animation notifies with explicit times). Null when the property is not custom. */
	static TSharedPtr<FJsonValue> CustomPropertyJson(const UStruct* Struct, const void* Data, const FProperty* Property, FState& State, int32 Depth);
	static TSharedPtr<FJsonValue> NotifiesToJson(const UAnimSequenceBase* Sequence, FState& State, int32 Depth);
	static TSharedRef<FJsonObject> StructToJson(const UStruct* Struct, const void* Data, const void* Defaults, FState& State, int32 Depth);
	static bool NeedsExpansion(const FProperty* Property, int32 Depth = 0);
	static void Render(FString& Markdown, const FString& Name, const TSharedPtr<FJsonValue>& Value, int32 Indent);
};
