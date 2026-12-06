// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentExportCommandlet.h"

#include "AgentAutoExport.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogAgentExportCommandlet, Log, All);

UAgentExportCommandlet::UAgentExportCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UAgentExportCommandlet::Main(const FString& Params)
{
	FString AssetList;
	if (!FParse::Value(*Params, TEXT("Assets="), AssetList, false))
	{
		UE_LOG(LogAgentExportCommandlet, Error, TEXT("Usage: -run=AgentGraphExport.AgentExportCommandlet -Assets=/Game/A,/Game/B"));
		return 1;
	}
	TArray<FString> RawPaths;
	AssetList.ParseIntoArray(RawPaths, TEXT(","));
	const TArray<FString> Paths = AgentExportAction::CleanPathList(RawPaths);
	if (Paths.IsEmpty())
	{
		UE_LOG(LogAgentExportCommandlet, Error, TEXT("No asset path in -Assets=%s"), *AssetList);
		return 1;
	}

	// The summary's References section reads package dependencies from the registry.
	FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().SearchAllAssets(true);

	const int32 Exported = AgentExportAction::ExportAssetPaths(Paths);
	UE_LOG(LogAgentExportCommandlet, Display, TEXT("AgentExport: %d/%d asset(s) exported."), Exported, Paths.Num());
	return Exported == Paths.Num() ? 0 : 1;
}
