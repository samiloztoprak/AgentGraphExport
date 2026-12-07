// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class FProperty;
class UStruct;

/** What the generic export lists even when it equals the default. Extend the table in AgentExportPolicy.cpp. */
namespace AgentExportPolicy
{
	/**
	 * True if Property of Owner (a class or struct, base classes included) is always listed, because "same as the
	 * default" and "not shown" would otherwise look identical to the reader (blend times, root motion flags, transitions).
	 */
	bool ShouldAlwaysShow(const UStruct* Owner, const FProperty* Property);
}
