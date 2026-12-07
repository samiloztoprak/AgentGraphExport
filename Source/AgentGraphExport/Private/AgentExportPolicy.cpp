// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentExportPolicy.h"

#include "UObject/UnrealType.h"

namespace
{
	/** One class or struct (without the U/F prefix) and the properties that are always listed. */
	struct FAlwaysShowEntry
	{
		const TCHAR* TypeName;
		TArray<FName> Properties;
	};

	const TArray<FAlwaysShowEntry>& AlwaysShowTable()
	{
		static const TArray<FAlwaysShowEntry> Table = {
			// Animation: values that decide how a montage or sequence plays but usually sit at their default.
			{ TEXT("AnimMontage"), { TEXT("BlendIn"), TEXT("BlendOut"), TEXT("BlendOutTriggerTime"), TEXT("bEnableAutoBlendOut") } },
			{ TEXT("SlotAnimationTrack"), { TEXT("SlotName") } },
			{ TEXT("AlphaBlend"), { TEXT("BlendTime"), TEXT("BlendOption") } },
			{ TEXT("AnimSequence"), { TEXT("SequenceLength"), TEXT("bLoop"), TEXT("bEnableRootMotion"), TEXT("RootMotionRootLock"), TEXT("bForceRootLock") } },
			// Gameplay Cameras: "no transition" must read as "none", not as "not shown".
			{ TEXT("CameraAsset"), { TEXT("CameraDirector"), TEXT("EnterTransitions"), TEXT("ExitTransitions") } },
			{ TEXT("CameraRigAsset"), { TEXT("RootNode"), TEXT("EnterTransitions"), TEXT("ExitTransitions"), TEXT("InitialOrientation") } },
			{ TEXT("CameraRigTransition"), { TEXT("Conditions"), TEXT("Blend") } },
			{ TEXT("SimpleBlendCameraNode"), { TEXT("BlendTime") } },
			{ TEXT("SmoothBlendCameraNode"), { TEXT("BlendType") } },
		};
		return Table;
	}
}

bool AgentExportPolicy::ShouldAlwaysShow(const UStruct* Owner, const FProperty* Property)
{
	for (const UStruct* Type = Owner; Type; Type = Type->GetSuperStruct())
	{
		for (const FAlwaysShowEntry& Entry : AlwaysShowTable())
		{
			if (Type->GetName() == Entry.TypeName && Entry.Properties.Contains(Property->GetFName()))
			{
				return true;
			}
		}
	}
	return false;
}
