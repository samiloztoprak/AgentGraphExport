// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "AgentExportCommandlet.generated.h"

/**
 * Headless export without opening the editor UI. Writes only below the export root; never saves assets.
 *   UnrealEditor-Cmd.exe <Project>.uproject -run=AgentGraphExport.AgentExportCommandlet -Assets=/Game/A,/Game/B
 * The module prefix is required: the plugin loads at PostEngineInit, after the engine looks up commandlet classes,
 * and "Module.Class" makes the engine load the module first (LaunchEngineLoop.cpp, commandlet lookup).
 * Returns 0 when every listed (non-empty) asset was exported.
 */
UCLASS()
class UAgentExportCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UAgentExportCommandlet();

	virtual int32 Main(const FString& Params) override;
};
