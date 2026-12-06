// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentNiagaraValues.h"

#include "AgentObjectDiff.h"

#include "Curves/RichCurve.h"
#include "NiagaraCommon.h"
#include "NiagaraPlatformSet.h"
#include "NiagaraSettings.h"
#include "NiagaraTypes.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

#include <cstdio>
#include <cstdlib>

namespace
{
	/** Properties that are never user data. Instanced sub objects are exported by their own sections. */
	constexpr EPropertyFlags SkippedPropertyFlags = CPF_Transient | CPF_Deprecated | CPF_InstancedReference | CPF_ContainsInstancedReference;
	/** Integral values below this are written without exponent or fraction. */
	constexpr double MaxPlainInteger = 1e15;
	/** Listed elements of one array value; the rest is summarized as a count. */
	constexpr int32 MaxArrayElements = 32;
	/** Structs with at most this many scalar fields (vectors, colors) are written in full as (X=1, Y=2). */
	constexpr int32 MaxLeafStructFields = 4;

	FString Pad(int32 Indent)
	{
		return FString::ChrN(Indent * 2, TEXT(' '));
	}

	/** Multi-line UE texts (HLSL, descriptions) on one markdown line. */
	FString EscapeNewlines(FString Text)
	{
		Text.ReplaceInline(TEXT("\r"), TEXT(""));
		Text.ReplaceInline(TEXT("\n"), TEXT("\\n"));
		return Text;
	}

	/** Shortest %g text that reads back to the same value; bFloat compares in float precision (0.1f -> 0.1). */
	FString ShortestRoundTrip(double Value, bool bFloat)
	{
		if (FMath::IsNaN(Value) || !FMath::IsFinite(Value))
		{
			return FMath::IsNaN(Value) ? TEXT("nan") : (Value > 0 ? TEXT("inf") : TEXT("-inf"));
		}
		if (Value == FMath::RoundToDouble(Value) && FMath::Abs(Value) < MaxPlainInteger)
		{
			return FString::Printf(TEXT("%.0f"), Value);
		}
		char Buffer[64];
		for (int32 Precision = 6; Precision <= 17; ++Precision)
		{
			std::snprintf(Buffer, sizeof(Buffer), "%.*g", Precision, Value);
			const double ReadBack = std::strtod(Buffer, nullptr);
			if (bFloat ? static_cast<float>(ReadBack) == static_cast<float>(Value) : ReadBack == Value)
			{
				break;
			}
		}
		return FString(ANSI_TO_TCHAR(Buffer));
	}

	FString FormatEnum(const UEnum* Enum, int64 Value)
	{
		const FText Display = Enum->GetDisplayNameTextByValue(Value);
		return Display.IsEmpty() ? FString::Printf(TEXT("%lld (no %s entry)"), Value, *Enum->GetName()) : Display.ToString();
	}

	bool IsLeafStruct(const UScriptStruct* Struct)
	{
		int32 Count = 0;
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			if (++Count > MaxLeafStructFields || !(CastField<FNumericProperty>(*It) || CastField<FBoolProperty>(*It) || CastField<FEnumProperty>(*It)))
			{
				return false;
			}
		}
		return Count > 0;
	}

	FString ValueText(const FProperty* Property, const void* Value, const void* Default);

	/** "(X=1, Y=2)" for every field; used for Niagara values and small structs. */
	FString FullStructText(const UScriptStruct* Struct, const void* Data)
	{
		TArray<FString> Fields;
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			Fields.Add(FString::Printf(TEXT("%s=%s"), *It->GetName(), *ValueText(*It, It->ContainerPtrToValuePtr<void>(Data), nullptr)));
		}
		return Fields.Num() == 1 ? Fields[0].RightChop(Fields[0].Find(TEXT("=")) + 1) : TEXT("(") + FString::Join(Fields, TEXT(", ")) + TEXT(")");
	}

	/** "{Field=value, ...}" with only the fields that differ from Default (or the struct's own defaults). */
	FString ChangedStructText(const UScriptStruct* Struct, const void* Data, const void* Default)
	{
		FStructOnScope Fallback;
		if (!Default)
		{
			Fallback.Initialize(Struct);
			Default = Fallback.GetStructMemory();
		}
		TArray<FString> Fields;
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			if (It->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
			{
				continue;
			}
			const void* FieldValue = It->ContainerPtrToValuePtr<void>(Data);
			const void* FieldDefault = It->ContainerPtrToValuePtr<void>(Default);
			if (!It->Identical(FieldValue, FieldDefault))
			{
				Fields.Add(FString::Printf(TEXT("%s=%s"), *It->GetName(), *ValueText(*It, FieldValue, FieldDefault)));
			}
		}
		return Fields.IsEmpty() ? TEXT("(defaults)") : TEXT("{") + FString::Join(Fields, TEXT(", ")) + TEXT("}");
	}

	FString ArrayText(const FArrayProperty* Array, const void* Value)
	{
		FScriptArrayHelper Helper(Array, Value);
		TArray<FString> Elements;
		for (int32 Index = 0; Index < FMath::Min(Helper.Num(), MaxArrayElements); ++Index)
		{
			Elements.Add(ValueText(Array->Inner, Helper.GetRawPtr(Index), nullptr));
		}
		if (Helper.Num() > MaxArrayElements)
		{
			Elements.Add(FString::Printf(TEXT("... %d more (total %d)"), Helper.Num() - MaxArrayElements, Helper.Num()));
		}
		return TEXT("[") + FString::Join(Elements, TEXT(", ")) + TEXT("]");
	}

	FString StructText(const FStructProperty* Property, const void* Value, const void* Default)
	{
		if (Property->Struct == StaticStruct<FRichCurve>())
		{
			return AgentNiagaraValues::FormatCurve(*static_cast<const FRichCurve*>(Value));
		}
		if (Property->Struct == StaticStruct<FNiagaraVariableAttributeBinding>())
		{
			return static_cast<const FNiagaraVariableAttributeBinding*>(Value)->GetParamMapBindableVariable().GetName().ToString();
		}
		return IsLeafStruct(Property->Struct) ? FullStructText(Property->Struct, Value) : ChangedStructText(Property->Struct, Value, Default);
	}

	/** One value in the short stack format: 1, 0.5, true, (X=1, Y=2), enum display names, object paths. */
	FString ValueText(const FProperty* Property, const void* Value, const void* Default)
	{
		if (const FFloatProperty* Float = CastField<FFloatProperty>(Property))
		{
			return AgentNiagaraValues::FormatFloat(Float->GetPropertyValue(Value));
		}
		if (const FDoubleProperty* Double = CastField<FDoubleProperty>(Property))
		{
			return AgentNiagaraValues::FormatNumber(Double->GetPropertyValue(Value));
		}
		if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
		{
			return Bool->GetPropertyValue(Value) ? TEXT("true") : TEXT("false");
		}
		if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			return FormatEnum(EnumProperty->GetEnum(), EnumProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value));
		}
		if (const FByteProperty* Byte = CastField<FByteProperty>(Property); Byte && Byte->Enum)
		{
			return FormatEnum(Byte->Enum, Byte->GetPropertyValue(Value));
		}
		if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property); Numeric && Numeric->IsInteger())
		{
			return Numeric->GetNumericPropertyValueToString(Value);
		}
		if (const FStrProperty* String = CastField<FStrProperty>(Property))
		{
			return EscapeNewlines(FAgentObjectDiff::ClampString(String->GetPropertyValue(Value)));
		}
		if (const FNameProperty* Name = CastField<FNameProperty>(Property))
		{
			return Name->GetPropertyValue(Value).ToString();
		}
		if (const FTextProperty* Text = CastField<FTextProperty>(Property))
		{
			return EscapeNewlines(FAgentObjectDiff::ClampString(Text->GetPropertyValue(Value).ToString()));
		}
		if (const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Property); Object && !Object->IsA<FSoftObjectProperty>())
		{
			return AgentNiagaraValues::ObjectPath(Object->GetObjectPropertyValue(Value));
		}
		if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
		{
			return StructText(Struct, Value, Default);
		}
		if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
		{
			return ArrayText(Array, Value);
		}
		if (CastField<FSetProperty>(Property) || CastField<FMapProperty>(Property))
		{
			return EscapeNewlines(FAgentObjectDiff::ToCompactText(FAgentObjectDiff::ValueToJson(Property, Value, Default)));
		}
		FString Text;
		Property->ExportText_Direct(Text, Value, nullptr, nullptr, PPF_None);
		return EscapeNewlines(FAgentObjectDiff::ClampString(Text));
	}

	const TCHAR* InterpModeName(ERichCurveInterpMode Mode)
	{
		switch (Mode)
		{
		case RCIM_Linear: return TEXT("linear");
		case RCIM_Constant: return TEXT("constant");
		case RCIM_Cubic: return TEXT("cubic");
		default: return TEXT("none");
		}
	}

	/** Enabled on every available effect quality without device profile or CVar rules: the editor's "all platforms". */
	bool IsAllPlatforms(const FNiagaraPlatformSet& Set)
	{
		// Every effect quality level of the project settings (the editor allows all, so GetAvailableQualityLevelMask does not help).
		const int32 Full = FNiagaraPlatformSet::GetFullQualityLevelMask(GetDefault<UNiagaraSettings>()->QualityLevels.Num());
		return (Set.QualityLevelMask & Full) == Full && Set.DeviceProfileStates.IsEmpty() && Set.CVarConditions.IsEmpty();
	}

	bool IsDefaultEquivalent(const FProperty* Property, const void* Value, const void* Default)
	{
		const FStructProperty* Struct = CastField<FStructProperty>(Property);
		if (Struct && Struct->Struct == StaticStruct<FNiagaraPlatformSet>())
		{
			return IsAllPlatforms(*static_cast<const FNiagaraPlatformSet*>(Value)) && (!Default || IsAllPlatforms(*static_cast<const FNiagaraPlatformSet*>(Default)));
		}
		if (Struct && Struct->Struct == StaticStruct<FNiagaraVariableAttributeBinding>() && Default)
		{
			return static_cast<const FNiagaraVariableAttributeBinding*>(Value)->GetParamMapBindableVariable().GetName()
				== static_cast<const FNiagaraVariableAttributeBinding*>(Default)->GetParamMapBindableVariable().GetName();
		}
		return Default && Property->Identical(Value, Default);
	}

	/** Text of one changed property, empty when it should be skipped. Curves are always listed. */
	FString ChangedValueText(const FProperty* Property, const void* Value, const void* Default)
	{
		const FStructProperty* Struct = CastField<FStructProperty>(Property);
		const bool bCurve = Struct && Struct->Struct == StaticStruct<FRichCurve>();
		return !bCurve && IsDefaultEquivalent(Property, Value, Default) ? FString() : ValueText(Property, Value, Default);
	}
}

FString AgentNiagaraValues::FormatNumber(double Value)
{
	return ShortestRoundTrip(Value, false);
}

FString AgentNiagaraValues::FormatFloat(float Value)
{
	return ShortestRoundTrip(Value, true);
}

FString AgentNiagaraValues::FormatTypedValue(const FNiagaraTypeDefinition& Type, const uint8* Data)
{
	if (!Data)
	{
		return TEXT("unresolved (no value data)");
	}
	if (const UEnum* Enum = Type.GetEnum())
	{
		return FormatEnum(Enum, *reinterpret_cast<const int32*>(Data));
	}
	const UScriptStruct* Struct = Type.GetScriptStruct();
	if (!Struct)
	{
		return FString::Printf(TEXT("unresolved (type %s has no value struct)"), *TypeName(Type));
	}
	if (Struct == FNiagaraTypeDefinition::GetFloatStruct())
	{
		return FormatFloat(*reinterpret_cast<const float*>(Data));
	}
	if (Struct == FNiagaraTypeDefinition::GetIntStruct())
	{
		return FString::FromInt(*reinterpret_cast<const int32*>(Data));
	}
	if (Struct == FNiagaraTypeDefinition::GetBoolStruct())
	{
		return *reinterpret_cast<const int32*>(Data) != 0 ? TEXT("true") : TEXT("false");
	}
	return FullStructText(Struct, Data);
}

FString AgentNiagaraValues::TypeName(const FNiagaraTypeDefinition& Type)
{
	if (const UEnum* Enum = Type.GetEnum())
	{
		return Enum->GetName();
	}
	if (const UClass* Class = Type.GetClass())
	{
		return ShortClassName(Class);
	}
	const UStruct* Struct = Type.GetStruct();
	if (!Struct)
	{
		return TEXT("?");
	}
	FString Name = Struct->GetName();
	Name.RemoveFromStart(TEXT("Niagara"));
	return Name;
}

FString AgentNiagaraValues::FormatCurve(const FRichCurve& Curve)
{
	const TArray<FRichCurveKey>& Keys = Curve.GetConstRefOfKeys();
	if (Keys.IsEmpty())
	{
		return FString::Printf(TEXT("empty curve (default %s)"), *FormatFloat(Curve.GetDefaultValue()));
	}
	bool bSameMode = true;
	for (const FRichCurveKey& Key : Keys)
	{
		bSameMode &= Key.InterpMode == Keys[0].InterpMode;
	}
	TArray<FString> Parts;
	for (int32 Index = 0; Index < FMath::Min(Keys.Num(), MaxCurveKeys); ++Index)
	{
		const FRichCurveKey& Key = Keys[Index];
		Parts.Add(FString::Printf(TEXT("%s→%s%s"), *FormatFloat(Key.Time), *FormatFloat(Key.Value),
			bSameMode ? TEXT("") : *FString::Printf(TEXT(" %s"), InterpModeName(Key.InterpMode))));
	}
	FString Text = FString::Join(Parts, TEXT(", "));
	if (Keys.Num() > MaxCurveKeys)
	{
		Text += FString::Printf(TEXT(", ... %d more keys (total %d)"), Keys.Num() - MaxCurveKeys, Keys.Num());
	}
	return bSameMode ? FString::Printf(TEXT("%s (%s)"), *Text, InterpModeName(Keys[0].InterpMode)) : Text;
}

FString AgentNiagaraValues::ShortClassName(const UClass* Class)
{
	if (!Class)
	{
		return TEXT("None");
	}
	FString Name = Class->GetName();
	Name.RemoveFromStart(TEXT("Niagara"));
	Name.RemoveFromStart(TEXT("DataInterface"));
	Name.RemoveFromEnd(TEXT("RendererProperties"));
	return Name.IsEmpty() ? Class->GetName() : Name;
}

int32 AgentNiagaraValues::AppendChangedProperties(FString& Out, const UStruct* Struct, const void* Data, const void* Baseline, int32 Indent,
	const TSet<FName>& SkippedNames)
{
	int32 Lines = 0;
	for (TFieldIterator<FProperty> It(Struct); It; ++It)
	{
		const FProperty* Property = *It;
		if (!Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(SkippedPropertyFlags) || SkippedNames.Contains(Property->GetFName()))
		{
			continue;
		}
		const void* Value = Property->ContainerPtrToValuePtr<void>(Data);
		const void* Default = Baseline ? Property->ContainerPtrToValuePtr<void>(Baseline) : nullptr;
		const FString Text = ChangedValueText(Property, Value, Default);
		if (!Text.IsEmpty())
		{
			Out += FString::Printf(TEXT("%s- %s = %s\n"), *Pad(Indent), *Property->GetName(), *Text);
			++Lines;
		}
	}
	return Lines;
}

int32 AgentNiagaraValues::AppendChangedObjectProperties(FString& Out, const UObject* Object, const UObject* Baseline, int32 Indent,
	const TSet<FName>& SkippedNames)
{
	if (!Object || !Baseline || Object->GetClass() != Baseline->GetClass())
	{
		return 0;
	}
	return AppendChangedProperties(Out, Object->GetClass(), Object, Baseline, Indent, SkippedNames);
}

FString AgentNiagaraValues::ObjectPath(const UObject* Object)
{
	return Object ? Object->GetPathName() : TEXT("None");
}

FString AgentNiagaraValues::IndentLines(const FString& Text, const FString& Prefix)
{
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines);
	FString Result;
	for (const FString& Line : Lines)
	{
		Result += Prefix + Line + TEXT("\n");
	}
	return Result;
}
