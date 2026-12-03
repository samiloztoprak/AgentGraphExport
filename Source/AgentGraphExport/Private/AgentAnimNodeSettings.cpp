// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentAnimNodeSettings.h"

#include "AgentObjectDiff.h"

#include "AnimGraphNode_AssetPlayerBase.h"
#include "AnimGraphNode_Base.h"
#include "AnimStateTransitionNode.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/BlendProfile.h"
#include "Curves/CurveFloat.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraphPin.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace
{
	constexpr EPropertyFlags AnimSettingsSkippedFlags = CPF_Transient | CPF_Deprecated;

	/** True when a visible input pin carries this property (plain, array "Name_0" or split struct "Name_X"). */
	bool AnimSettingHasPin(const UAnimGraphNode_Base* Node, const FProperty* Property)
	{
		const FString Prefix = Property->GetName() + TEXT("_");
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin && !Pin->bHidden && Pin->Direction == EGPD_Input
				&& (Pin->PinName == Property->GetFName() || Pin->PinName.ToString().StartsWith(Prefix)))
			{
				return true;
			}
		}
		return false;
	}

	bool AnimSettingIsPoseLink(const FProperty* Property)
	{
		const FProperty* Inner = Property;
		if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
		{
			Inner = Array->Inner;
		}
		const FStructProperty* Struct = CastField<FStructProperty>(Inner);
		return Struct && Struct->Struct->IsChildOf(FPoseLinkBase::StaticStruct());
	}

	/** The animation asset of a player node is already part of its title. */
	bool AnimSettingIsPlayedAsset(const UAnimGraphNode_Base* Node, const FProperty* Property, const void* Value)
	{
		const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Property);
		const UAnimGraphNode_AssetPlayerBase* Player = Cast<UAnimGraphNode_AssetPlayerBase>(Node);
		return Object && Player && Object->GetObjectPropertyValue(Value) == Player->GetAnimationAsset();
	}

	FString AnimEnumName(const UEnum* Enum, int64 Value)
	{
		return Enum ? Enum->GetNameStringByValue(Value) : FString::Printf(TEXT("%lld"), Value);
	}
}

FString AgentAnimNodeSettings::Describe(const UAnimGraphNode_Base* Node)
{
	const FStructProperty* NodeProperty = Node ? Node->GetFNodeProperty() : nullptr;
	if (!NodeProperty)
	{
		return FString();
	}
	const void* Data = NodeProperty->ContainerPtrToValuePtr<void>(Node);
	FStructOnScope Defaults(NodeProperty->Struct);

	TArray<FString> Parts;
	for (TFieldIterator<FProperty> It(NodeProperty->Struct); It; ++It)
	{
		const FProperty* Property = *It;
		if (!Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(AnimSettingsSkippedFlags) || AnimSettingIsPoseLink(Property))
		{
			continue;
		}
		const void* Value = Property->ContainerPtrToValuePtr<void>(Data);
		const void* Default = Property->ContainerPtrToValuePtr<void>(Defaults.GetStructMemory());
		if (Property->Identical(Value, Default) || AnimSettingHasPin(Node, Property) || AnimSettingIsPlayedAsset(Node, Property, Value))
		{
			continue;
		}
		Parts.Add(Property->GetName() + TEXT("=") + FAgentObjectDiff::ToCompactText(FAgentObjectDiff::ValueToJson(Property, Value, Default)));
	}
	return Parts.IsEmpty() ? FString() : FString::Printf(TEXT("{Settings: %s}"), *FString::Join(Parts, TEXT(", ")));
}

FString AgentAnimNodeSettings::DescribeTransitionBlend(const UAnimStateTransitionNode* Transition)
{
	TArray<FString> Parts;
	switch (Transition->LogicType)
	{
	case ETransitionLogicType::TLT_Inertialization:
		Parts.Add(TEXT("inertialization"));
		break;
	case ETransitionLogicType::TLT_Custom:
		Parts.Add(Transition->CustomTransitionGraph ? FString::Printf(TEXT("custom blend graph '%s'"), *Transition->CustomTransitionGraph->GetName()) : FString(TEXT("custom blend")));
		break;
	default:
		Parts.Add(FString::Printf(TEXT("standard blend %.2fs %s"), Transition->CrossfadeDuration, *AnimEnumName(StaticEnum<EAlphaBlendOption>(), static_cast<int64>(Transition->BlendMode))));
		if (Transition->CustomBlendCurve)
		{
			Parts.Add(TEXT("curve ") + Transition->CustomBlendCurve->GetName());
		}
		break;
	}
	if (const UBlendProfile* Profile = Transition->BlendProfileWrapper.GetBlendProfile())
	{
		Parts.Add(TEXT("blend profile ") + Profile->GetName());
	}
	else if (const UObject* Provider = Transition->BlendProfileWrapper.GetCustomProviderObject())
	{
		Parts.Add(TEXT("blend profile ") + Provider->GetName());
	}
	if (Transition->Bidirectional)
	{
		Parts.Add(TEXT("bidirectional"));
	}
	if (Transition->bDisabled)
	{
		Parts.Add(TEXT("DISABLED"));
	}
	if (Transition->MinTimeBeforeReentry > 0.f)
	{
		Parts.Add(FString::Printf(TEXT("min reentry %.2fs"), Transition->MinTimeBeforeReentry));
	}
	return FString::Join(Parts, TEXT(", "));
}
