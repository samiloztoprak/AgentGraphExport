// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/WeakObjectPtrTemplates.h"

class IAssetEditorInstance;
class UBlueprint;
class UPackage;

/** Export of one asset, shared by the menu action and the automatic exports. */
namespace AgentExportAction
{
	/** Blueprints get the graph export, Niagara systems the stack export, every other asset the generic reflection export. True on success. */
	bool ExportAsset(UObject* Asset);

	/** Object path of an asset given as package path, object path or Copy Reference text; empty if the text is no asset path. */
	FString ToAssetObjectPath(const FString& RawPath);

	/** Trimmed, non-empty entries of a user supplied path list. */
	TArray<FString> CleanPathList(const TArray<FString>& RawPaths);

	/** Loads the assets of the non-empty entries (any form ToAssetObjectPath accepts) and exports them. Returns the number exported. */
	int32 ExportAssetPaths(const TArray<FString>& Paths);

	/** Short toast "AI export: <Name>" (no sound), if enabled in the settings. */
	void ShowExportToast(const FString& AssetName);
}

/**
 * Exports automatically: Blueprints when they compile (hooked when their editor opens), all other assets when
 * their package is saved. Only packages that pass the settings path filter are exported.
 */
class FAgentAutoExport
{
public:
	void Startup();
	void Shutdown();

	/** Settings path filter (AutoExportPathFilters) applied to a package name. */
	static bool PassesFilter(const FString& PackageName);

private:
	void OnAssetOpened(UObject* Asset, IAssetEditorInstance* Instance);
	void OnBlueprintCompiled(UBlueprint* Blueprint);
	void OnPackageSaved(const FString& Filename, UPackage* Package, FObjectPostSaveContext Context);
	void Enqueue(const TWeakObjectPtr<UObject>& Asset);
	bool Tick(float DeltaTime);

	static bool IsExportAllowedNow();

	TMap<TWeakObjectPtr<UBlueprint>, FDelegateHandle> BoundBlueprints;
	TArray<TWeakObjectPtr<UObject>> PendingAssets;
	TArray<TWeakObjectPtr<UPackage>> PendingPackages;
	FTSTicker::FDelegateHandle TickHandle;
	FDelegateHandle OpenedHandle;
	FDelegateHandle SavedHandle;
};
