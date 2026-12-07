// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UObject;

/**
 * Gameplay Cameras helpers. The plugin does not depend on GameplayCameras: everything is read through reflection
 * (property names, not C++ types), so a missing or changed plugin only means the extra information is left out.
 */
namespace AgentCameraSupport
{
	/** Camera variable id to a readable name ("param "BoomOffset"" / "variable "Name""), for a camera rig or camera asset. */
	TMap<uint32, FString> CollectVariableNames(const UObject* CameraObject);

	/**
	 * Table of the value every camera asset parameter ends up with for a GameplayCameraComponent and the layer it
	 * comes from. Returns null when the object is not a GameplayCameraComponent.
	 */
	TSharedPtr<FJsonObject> BuildEffectiveParameters(const UObject* CameraComponent);
}
