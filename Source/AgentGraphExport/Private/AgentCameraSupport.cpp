// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentCameraSupport.h"

#include "AgentObjectDiff.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/UnrealType.h"

namespace AgentCameraSupportParts
{
	/** A struct or object instance read by property name. */
	struct FReflected
	{
		const UStruct* Type = nullptr;
		const void* Data = nullptr;

		bool IsValid() const { return Type && Data; }
		const UObject* AsObject() const { return Type && Type->IsA<UClass>() ? static_cast<const UObject*>(Data) : nullptr; }
	};

	FReflected FromObject(const UObject* Object)
	{
		return Object ? FReflected{ Object->GetClass(), Object } : FReflected();
	}

	/** Struct member or object reference member named Name. */
	FReflected Member(const FReflected& Parent, const TCHAR* Name)
	{
		const FProperty* Property = Parent.IsValid() ? Parent.Type->FindPropertyByName(Name) : nullptr;
		if (!Property)
		{
			return FReflected();
		}
		const void* Value = Property->ContainerPtrToValuePtr<void>(Parent.Data);
		if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
		{
			return FReflected{ Struct->Struct, Value };
		}
		if (const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Property))
		{
			return FromObject(Object->GetObjectPropertyValue(Value));
		}
		return FReflected();
	}

	/** Elements of an array of structs or objects. */
	TArray<FReflected> Elements(const FReflected& Parent, const TCHAR* Name)
	{
		TArray<FReflected> Result;
		const FArrayProperty* Array = Parent.IsValid() ? CastField<FArrayProperty>(Parent.Type->FindPropertyByName(Name)) : nullptr;
		if (!Array)
		{
			return Result;
		}
		FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(Parent.Data));
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			const void* Element = Helper.GetRawPtr(Index);
			if (const FStructProperty* Struct = CastField<FStructProperty>(Array->Inner))
			{
				Result.Add(FReflected{ Struct->Struct, Element });
			}
			else if (const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Array->Inner))
			{
				Result.Add(FromObject(Object->GetObjectPropertyValue(Element)));
			}
		}
		return Result;
	}

	/** Export text of a scalar member; empty when missing. */
	FString Text(const FReflected& Parent, const TCHAR* Name)
	{
		const FProperty* Property = Parent.IsValid() ? Parent.Type->FindPropertyByName(Name) : nullptr;
		return Property ? FAgentObjectDiff::LeafText(Property, Property->ContainerPtrToValuePtr<void>(Parent.Data)) : FString();
	}

	/** Unsigned integer member (such as FCameraVariableID::Value); false when missing. */
	bool Number(const FReflected& Parent, const TCHAR* Name, uint32& OutValue)
	{
		const FNumericProperty* Property = Parent.IsValid() ? CastField<FNumericProperty>(Parent.Type->FindPropertyByName(Name)) : nullptr;
		if (!Property)
		{
			return false;
		}
		OutValue = static_cast<uint32>(Property->GetUnsignedIntPropertyValue(Property->ContainerPtrToValuePtr<void>(Parent.Data)));
		return true;
	}

	/** FGuid member; the default (invalid) guid when missing. */
	FGuid GuidMember(const FReflected& Parent, const TCHAR* Name)
	{
		const FReflected Guid = Member(Parent, Name);
		return Guid.IsValid() && Guid.Type == TBaseStructure<FGuid>::Get() ? *static_cast<const FGuid*>(Guid.Data) : FGuid();
	}

	bool IsClassNamed(const UObject* Object, const TCHAR* ClassName)
	{
		for (const UStruct* Type = Object ? Object->GetClass() : nullptr; Type; Type = Type->GetSuperStruct())
		{
			if (Type->GetName() == ClassName)
			{
				return true;
			}
		}
		return false;
	}

	/** Camera rigs the camera asset points to, directly or through its (instanced) camera director. */
	void CollectRigs(const UObject* Owner, const UObject* Root, TSet<const UObject*>& Visited, TArray<const UObject*>& OutRigs, int32 Depth)
	{
		if (!Owner || Depth > 4 || Visited.Contains(Owner))
		{
			return;
		}
		Visited.Add(Owner);
		for (TPropertyValueIterator<const FObjectPropertyBase> It(Owner->GetClass(), Owner); It; ++It)
		{
			const UObject* Target = It.Key()->GetObjectPropertyValue(It.Value());
			if (IsClassNamed(Target, TEXT("CameraRigAsset")))
			{
				OutRigs.AddUnique(Target);
			}
			else if (Target && Target->IsIn(Root))
			{
				CollectRigs(Target, Root, Visited, OutRigs, Depth + 1);
			}
		}
	}

	/** A node property that is a camera variable reference has no value: the default comes from the referenced variable asset. */
	bool VariableReferenceDefault(const UStruct* ReferenceStruct, const void* Reference, FString& OutValue, FString& OutSource)
	{
		const FObjectPropertyBase* VariableProperty = CastField<FObjectPropertyBase>(ReferenceStruct->FindPropertyByName(TEXT("Variable")));
		const UObject* Variable = VariableProperty ? VariableProperty->GetObjectPropertyValue_InContainer(Reference) : nullptr;
		const FProperty* DefaultValue = Variable ? Variable->GetClass()->FindPropertyByName(TEXT("DefaultValue")) : nullptr;
		if (!DefaultValue)
		{
			OutValue = TEXT("unresolved (variable reference without a readable variable asset; the node has no value of its own)");
			return false;
		}
		OutValue = FAgentObjectDiff::TrimFloatText(FAgentObjectDiff::LeafText(DefaultValue, DefaultValue->ContainerPtrToValuePtr<void>(Variable)));
		OutSource += FString::Printf(TEXT(" (default of variable %s)"), *Variable->GetName());
		return true;
	}

	/**
	 * A parameter exposed from a node that forwards it to a prefab (camera shake reference): the node has no property of that
	 * name, the value lives in the prefab reference's own parameter bag (BaseCameraObjectReference.cpp:134-190).
	 */
	bool CustomNodeParameterValue(const FReflected& Node, const FString& ParameterName, FString& OutValue, FString& OutSource)
	{
		for (TFieldIterator<FStructProperty> It(Node.IsValid() ? Node.Type : nullptr); It; ++It)
		{
			const FStructProperty* ReferenceProperty = *It;
			const FStructProperty* BagProperty = CastField<FStructProperty>(ReferenceProperty->Struct->FindPropertyByName(TEXT("Parameters")));
			FAgentObjectDiff::FPropertyBagView Bag;
			if (!BagProperty || !FAgentObjectDiff::ReadPropertyBag(BagProperty->Struct,
					BagProperty->ContainerPtrToValuePtr<void>(ReferenceProperty->ContainerPtrToValuePtr<void>(Node.Data)), Bag) || !Bag.Struct)
			{
				continue;
			}
			for (const FPropertyBagPropertyDesc& Desc : Bag.Struct->GetPropertyDescs())
			{
				if (Desc.Name.ToString() != ParameterName || !Desc.CachedProperty)
				{
					continue;
				}
				OutSource += FString::Printf(TEXT(" (prefab parameter of %s)"), *ReferenceProperty->GetName());
				if (!Bag.OverriddenIds.Contains(Desc.ID))
				{
					OutValue = TEXT("unresolved (the node does not override the prefab parameter, the prefab's own default applies and is not read)");
					return false;
				}
				const FStructProperty* ValueStruct = CastField<FStructProperty>(Desc.CachedProperty);
				const void* ValuePtr = Desc.CachedProperty->ContainerPtrToValuePtr<void>(Bag.Memory);
				OutValue = ValueStruct && FAgentObjectDiff::IsCameraParameterStruct(ValueStruct->Struct)
					? FAgentObjectDiff::CameraParameterText(ValueStruct->Struct, ValuePtr, false)
					: FAgentObjectDiff::ToCompactText(FAgentObjectDiff::ValueToJson(Desc.CachedProperty, ValuePtr));
				return true;
			}
		}
		OutValue = TEXT("unresolved (the exposing node has no property or prefab parameter of that name)");
		return false;
	}

	/** The value a parameter has when the component does not override it: the exposing camera node's own value. */
	bool RigDefaultValue(const TArray<const UObject*>& Rigs, const FGuid& ParameterGuid, FString& OutValue, FString& OutSource)
	{
		for (const UObject* Rig : Rigs)
		{
			for (const FReflected& Parameter : Elements(Member(FromObject(Rig), TEXT("Interface")), TEXT("BlendableParameters")))
			{
				if (GuidMember(Parameter, TEXT("Guid")) != ParameterGuid)
				{
					continue;
				}
				const FReflected Node = Member(Parameter, TEXT("Target"));
				const FString PropertyName = Text(Parameter, TEXT("TargetPropertyName"));
				const FString NodeName = Node.AsObject() ? Node.AsObject()->GetName() : FString();
				OutSource = FString::Printf(TEXT("rig default: %s / %s.%s"), *Rig->GetName(), *NodeName, *PropertyName);
				const FStructProperty* Property = Node.IsValid() ? CastField<FStructProperty>(Node.Type->FindPropertyByName(*PropertyName)) : nullptr;
				if (Property)
				{
					const void* Value = Property->ContainerPtrToValuePtr<void>(Node.Data);
					if (FAgentObjectDiff::IsCameraParameterStruct(Property->Struct) && !Property->Struct->FindPropertyByName(TEXT("Value")))
					{
						return VariableReferenceDefault(Property->Struct, Value, OutValue, OutSource);
					}
					OutValue = FAgentObjectDiff::IsCameraParameterStruct(Property->Struct)
						? FAgentObjectDiff::CameraParameterText(Property->Struct, Value, false)
						: FAgentObjectDiff::ToCompactText(FAgentObjectDiff::ValueToJson(Property, Value));
					return true;
				}
				return CustomNodeParameterValue(Node, PropertyName, OutValue, OutSource);
			}
		}
		return false;
	}
}

TMap<uint32, FString> AgentCameraSupport::CollectVariableNames(const UObject* CameraObject)
{
	using namespace AgentCameraSupportParts;
	TMap<uint32, FString> Names;
	const FReflected Root = FromObject(CameraObject);
	for (const FReflected& Parameter : Elements(Member(Root, TEXT("Interface")), TEXT("BlendableParameters")))
	{
		uint32 Id = 0;
		if (Number(Member(Parameter, TEXT("PrivateVariableID")), TEXT("Value"), Id))
		{
			Names.Add(Id, FString::Printf(TEXT("param \"%s\""), *Text(Parameter, TEXT("InterfaceParameterName"))));
		}
	}
	const FReflected Table = Member(Member(Root, TEXT("AllocationInfo")), TEXT("VariableTableInfo"));
	for (const FReflected& Definition : Elements(Table, TEXT("VariableDefinitions")))
	{
		uint32 Id = 0;
		const FString Name = Text(Definition, TEXT("VariableName"));
		if (!Name.IsEmpty() && Number(Member(Definition, TEXT("VariableID")), TEXT("Value"), Id) && !Names.Contains(Id))
		{
			Names.Add(Id, FString::Printf(TEXT("variable \"%s\""), *Name));
		}
	}
	return Names;
}

TSharedPtr<FJsonObject> AgentCameraSupport::BuildEffectiveParameters(const UObject* CameraComponent)
{
	using namespace AgentCameraSupportParts;
	const FReflected Reference = Member(FromObject(CameraComponent), TEXT("CameraReference"));
	if (!Reference.IsValid() || Reference.Type->GetName() != TEXT("CameraAssetReference"))
	{
		return nullptr;
	}
	TSharedRef<FJsonObject> Table = MakeShared<FJsonObject>();
	const FReflected Asset = Member(Reference, TEXT("CameraAsset"));
	const FStructProperty* ParametersProperty = CastField<FStructProperty>(Reference.Type->FindPropertyByName(TEXT("Parameters")));
	FAgentObjectDiff::FPropertyBagView Bag;
	if (!Asset.IsValid() || !ParametersProperty
		|| !FAgentObjectDiff::ReadPropertyBag(ParametersProperty->Struct, ParametersProperty->ContainerPtrToValuePtr<void>(Reference.Data), Bag))
	{
		Table->SetStringField(TEXT("_note"), TEXT("no camera asset assigned, no parameters"));
		return Table;
	}

	// GameplayCameras: CameraObjectInterfaceParameterOverrideHelper.cpp:430 writes only overridden parameters into the variable table
	// (activation: GameplayCameraComponentBase.cpp:360). An unwritten variable makes the node read its own Value
	// (CameraParameterReader.h:58-62). The asset's DefaultParameters bag is not applied on this path.
	Table->SetStringField(TEXT("_resolution"), TEXT("override in the component's Parameters wins; otherwise the exposing rig node's own value; "
		"values written at runtime by gameplay (camera variables, Blueprint) are not known here"));

	TArray<const UObject*> Rigs;
	TSet<const UObject*> Visited;
	CollectRigs(Asset.AsObject(), Asset.AsObject(), Visited, Rigs, 0);

	for (const FReflected& Definition : Elements(Asset, TEXT("ParameterDefinitions")))
	{
		const FString Name = Text(Definition, TEXT("ParameterName"));
		const FGuid Guid = GuidMember(Definition, TEXT("ParameterGuid"));
		FString Value;
		FString Source;
		if (Bag.OverriddenIds.Contains(Guid))
		{
			const FPropertyBagPropertyDesc* Desc = Bag.Struct ? Bag.Struct->FindPropertyDescByID(Guid) : nullptr;
			Value = Desc && Desc->CachedProperty
				? FAgentObjectDiff::ToCompactText(FAgentObjectDiff::ValueToJson(Desc->CachedProperty, Desc->CachedProperty->ContainerPtrToValuePtr<void>(Bag.Memory)))
				: FString(TEXT("unresolved (override without bag value)"));
			Source = TEXT("component override");
		}
		else if (Text(Definition, TEXT("ParameterType")).Contains(TEXT("Data")))
		{
			Value = TEXT("unresolved (data parameter defaults are not read)");
			Source = TEXT("rig");
		}
		else if (!RigDefaultValue(Rigs, Guid, Value, Source) && Value.IsEmpty())
		{
			Value = TEXT("unresolved (no loaded rig exposes this parameter)");
			Source = TEXT("rig");
		}
		Table->SetStringField(Name, FString::Printf(TEXT("%s [%s]"), *Value, *Source));
	}
	return Table;
}
