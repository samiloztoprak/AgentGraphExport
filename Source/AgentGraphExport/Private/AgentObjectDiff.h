// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;
class FProperty;
class UObject;

/**
 * Finds editable properties of an object that differ from a baseline object (usually a parent CDO) and
 * converts property values to JSON without losing data: containers and structs are exported element by
 * element, only single huge strings are clamped (and marked).
 */
class FAgentObjectDiff
{
public:
	/** Upper bound of listed properties, to keep exports small. */
	static constexpr int32 MaxProperties = 200;
	/** Upper bound of one exported leaf string; longer ones end with an explicit "[truncated, total N chars]" marker. */
	static constexpr int32 MaxStringLength = 4000;
	/** Upper bound of listed elements of one container; the remainder is summarized as a count. */
	static constexpr int32 MaxElements = 500;
	/** Maximum nesting of structs and containers inside one value. */
	static constexpr int32 MaxValueDepth = 8;

	/**
	 * Properties of Baseline's class (including parents) whose value differs between Object and Baseline.
	 * Object must be an instance of Baseline's class. Returns property name to JSON value.
	 */
	static TSharedRef<FJsonObject> ChangedProperties(const UObject* Object, const UObject* Baseline);

	/**
	 * Value of one property (all ArrayDim elements). Scalars are strings; arrays and sets are JSON arrays; maps and
	 * structs are JSON objects (structs list only fields that differ from Default or the struct's default values).
	 */
	static TSharedPtr<FJsonValue> ValueToJson(const FProperty* Property, const void* Value, const void* Default = nullptr, int32 Depth = 0);

	/** Same as ValueToJson for a property inside a container (object or struct memory). */
	static TSharedPtr<FJsonValue> ValueToJsonInContainer(const FProperty* Property, const void* Container, const void* BaselineContainer = nullptr);

	/** Single line rendering of a JSON value produced by ValueToJson: [a, b] for arrays, {k=v} for objects. */
	static FString ToCompactText(const TSharedPtr<FJsonValue>& Value);

	/** Appends "- Name = value" or a nested list "- Name: (n)" for arrays and objects. */
	static void RenderMarkdown(FString& Out, const FString& Name, const TSharedPtr<FJsonValue>& Value, int32 Indent);

	/** Clamps a leaf string to MaxStringLength and marks the cut. */
	static FString ClampString(const FString& Text);
};
