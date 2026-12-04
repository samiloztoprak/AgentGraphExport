// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"

/** Removes export output of assets that no longer exist. */
namespace AgentExportSync
{
	struct FResult
	{
		int32 Removed = 0;
		/** Folders whose source asset could not be determined; never deleted. */
		TArray<FString> UnknownFolders;
		/** False when nothing was done (registry still loading, no export root). */
		bool bRan = false;
	};

	/** True if the asset exists in the registry (no loading) and is not a redirector. */
	bool AssetExists(const FString& ObjectPath);

	/**
	 * Deletes asset folders whose asset is gone, then rewrites _index.md. With OnlyObjectPaths set, only folders
	 * owned by those object paths are checked (event path); otherwise every folder is checked (full sync).
	 */
	FResult Run(const TSet<FString>* OnlyObjectPaths = nullptr);

	/** Toast + log line: "removed N folders, updated index, unknown M". */
	void Report(const FResult& Result, bool bToast);
}

/**
 * Immediate cleanup: listens to Asset Registry removed/renamed events and, shortly after, deletes the export of
 * assets that are really gone. Events only queue object paths; the delayed check re-asks the registry.
 */
class FAgentExportCleanup
{
public:
	void Startup();
	void Shutdown();

private:
	void OnAssetRemoved(const struct FAssetData& Asset);
	void OnAssetRenamed(const struct FAssetData& Asset, const FString& OldObjectPath);
	void Queue(const FString& ObjectPath);
	bool Tick(float DeltaTime);

	FCriticalSection Lock;
	TSet<FString> Pending;
	FTSTicker::FDelegateHandle TickHandle;
	FDelegateHandle RemovedHandle;
	FDelegateHandle RenamedHandle;
};
