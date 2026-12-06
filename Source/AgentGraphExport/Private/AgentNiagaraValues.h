// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class UObject;
class UStruct;
struct FNiagaraTypeDefinition;
struct FRichCurve;

/**
 * Compact text of Niagara values: typed parameter data (floats, vectors, colors, enums, structs), curves and
 * the edited properties of Niagara objects (data interfaces, renderers, emitter data) that differ from a baseline.
 */
namespace AgentNiagaraValues
{
	/** Curves with more keys than this list the first keys and the number of omitted ones. */
	constexpr int32 MaxCurveKeys = 32;

	/**
	 * Shortest text that reads back to the same double: 1234567, 12345.67, 0.1, 1e-05.
	 * Integral values below 1e15 never use an exponent.
	 */
	FString FormatNumber(double Value);

	/** FormatNumber compared in float precision, so 0.1f is written 0.1 and not 0.100000001. */
	FString FormatFloat(float Value);

	/** Value stored in Niagara layout for Type (FNiagaraFloat, FNiagaraBool, enum int, vectors, structs). */
	FString FormatTypedValue(const FNiagaraTypeDefinition& Type, const uint8* Data);

	/** "Float", "Vector", "LinearColor", enum name, data interface class. */
	FString TypeName(const FNiagaraTypeDefinition& Type);

	/** "0→1, 0.5→2 (cubic)"; tangents are not listed. */
	FString FormatCurve(const FRichCurve& Curve);

	/** Short class label: NiagaraSpriteRendererProperties -> Sprite, NiagaraDataInterfaceCurve -> Curve. */
	FString ShortClassName(const UClass* Class);

	/**
	 * Appends "- Name = value" lines for every editable property of Struct whose value differs between Data and
	 * Baseline, in the short stack format. Curves are always listed; renderer attribute bindings are written as the
	 * bound variable name; a platform set covering every quality level counts as default.
	 * Returns the number of lines written.
	 */
	int32 AppendChangedProperties(FString& Out, const UStruct* Struct, const void* Data, const void* Baseline, int32 Indent,
		const TSet<FName>& SkippedNames = TSet<FName>());

	/** AppendChangedProperties for objects: Baseline must be of the same class (CDO or a fresh instance). */
	int32 AppendChangedObjectProperties(FString& Out, const UObject* Object, const UObject* Baseline, int32 Indent,
		const TSet<FName>& SkippedNames = TSet<FName>());

	/** Package path of an object, "None" for null. */
	FString ObjectPath(const UObject* Object);

	/** Prefixes every line of Text (used to nest property lists below numbered items). */
	FString IndentLines(const FString& Text, const FString& Prefix);
}
