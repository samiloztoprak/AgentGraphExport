// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class UAnimGraphNode_Base;
class UAnimStateTransitionNode;

/** Reads animation node settings that are not visible as pins (blend types, layer setups, alpha options, ...). */
namespace AgentAnimNodeSettings
{
	/**
	 * "{Settings: Name=value, ...}" for every property of the node's FAnimNode_* struct that differs from a default
	 * constructed struct and has no visible pin. Empty when there is nothing to report.
	 */
	FString Describe(const UAnimGraphNode_Base* Node);

	/** Blend logic of a state machine transition: standard / inertialization / custom, duration, mode, profile, flags. */
	FString DescribeTransitionBlend(const UAnimStateTransitionNode* Transition);
}
