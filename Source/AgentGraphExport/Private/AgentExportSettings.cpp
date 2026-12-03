// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentExportSettings.h"

#include "Misc/Paths.h"

UAgentExportSettings::UAgentExportSettings()
{
	CategoryName = TEXT("Plugins");
	AutoExportPathFilters.Reset();
}

FString UAgentExportSettings::GetOutputRoot()
{
	const UAgentExportSettings* Settings = GetDefault<UAgentExportSettings>();
	const FString Configured = Settings->OutputDirectory.Path;
	const FString Root = Configured.IsEmpty() ? FPaths::Combine(FPaths::ProjectDir(), TEXT("AgentExport")) : Configured;
	return FPaths::ConvertRelativePathToFull(Root);
}
