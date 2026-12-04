// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentExportSync.h"

#include "AgentAutoExport.h"
#include "AgentExportFiles.h"
#include "AgentExportSettings.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Notifications/SNotificationList.h"

DEFINE_LOG_CATEGORY_STATIC(LogAgentExportSync, Log, All);

namespace
{
	/** Delay between a registry event and the check; lets rename (remove + add), reload and redirector fix-up settle. */
	constexpr float CleanupDelaySeconds = 2.0f;

	IAssetRegistry& GetRegistry()
	{
		return FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	}

	/** Legacy folders only know the package: it is gone when the registry has no non-redirector asset in it. */
	bool PackageHasAssets(const FString& PackageName)
	{
		TArray<FAssetData> Assets;
		GetRegistry().GetAssetsByPackageName(FName(*PackageName), Assets);
		return Assets.ContainsByPredicate([](const FAssetData& Data) { return !Data.IsRedirector(); });
	}

	FAutoConsoleCommand SyncCommand(
		TEXT("AgentExport.Sync"),
		TEXT("Delete export folders of assets that no longer exist and rebuild _index.md."),
		FConsoleCommandDelegate::CreateLambda([]() { AgentExportSync::Report(AgentExportSync::Run(), true); }));
}

bool AgentExportSync::AssetExists(const FString& ObjectPath)
{
	const FAssetData Data = GetRegistry().GetAssetByObjectPath(FSoftObjectPath(ObjectPath));
	return Data.IsValid() && !Data.IsRedirector();
}

AgentExportSync::FResult AgentExportSync::Run(const TSet<FString>* OnlyObjectPaths)
{
	FResult Result;
	const FString Root = UAgentExportSettings::GetOutputRoot();
	if (GetRegistry().IsLoadingAssets() || !IFileManager::Get().DirectoryExists(*FPaths::Combine(Root, TEXT("Assets"))))
	{
		return Result;
	}
	Result.bRan = true;
	for (const FString& Folder : AgentExportFiles::ListAssetFolders(Root))
	{
		FAgentAssetSource Source;
		if (!AgentExportFiles::ReadSource(Folder, Source))
		{
			if (!OnlyObjectPaths)
			{
				Result.UnknownFolders.Add(Folder);
			}
			continue;
		}
		if (OnlyObjectPaths && (!Source.bHasMarker || !OnlyObjectPaths->Contains(Source.ObjectPath)))
		{
			continue;
		}
		const bool bExists = Source.bHasMarker ? AssetExists(Source.ObjectPath) : PackageHasAssets(Source.PackagePath);
		if (!bExists && IFileManager::Get().DeleteDirectory(*Folder, false, true))
		{
			UE_LOG(LogAgentExportSync, Log, TEXT("Removed export of deleted asset %s (%s)"), *Source.PackagePath, *Folder);
			++Result.Removed;
		}
	}
	if (Result.Removed > 0 || !OnlyObjectPaths)
	{
		AgentExportFiles::RebuildIndex(Root);
	}
	return Result;
}

void AgentExportSync::Report(const FResult& Result, bool bToast)
{
	if (!Result.bRan)
	{
		UE_LOG(LogAgentExportSync, Log, TEXT("Sync skipped: asset registry still loading or nothing exported yet."));
		if (bToast && FSlateApplication::IsInitialized())
		{
			FNotificationInfo Info(FText::FromString(TEXT("AI export sync skipped (registry loading or no export yet).")));
			Info.ExpireDuration = 4.f;
			FSlateNotificationManager::Get().AddNotification(Info);
		}
		return;
	}
	const FString Summary = FString::Printf(TEXT("AI export sync: removed %d folder(s), updated index, unknown %d"), Result.Removed, Result.UnknownFolders.Num());
	UE_LOG(LogAgentExportSync, Log, TEXT("%s"), *Summary);
	for (const FString& Unknown : Result.UnknownFolders)
	{
		UE_LOG(LogAgentExportSync, Warning, TEXT("Unknown owner, left untouched: %s"), *Unknown);
	}
	if (bToast && FSlateApplication::IsInitialized())
	{
		FNotificationInfo Info(FText::FromString(Summary));
		Info.ExpireDuration = 6.f;
		Info.bUseSuccessFailIcons = true;
		FSlateNotificationManager::Get().AddNotification(Info)->SetCompletionState(SNotificationItem::CS_Success);
	}
}

void FAgentExportCleanup::Startup()
{
	if (IsRunningCommandlet())
	{
		return;
	}
	IAssetRegistry& Registry = GetRegistry();
	RemovedHandle = Registry.OnAssetRemoved().AddRaw(this, &FAgentExportCleanup::OnAssetRemoved);
	RenamedHandle = Registry.OnAssetRenamed().AddRaw(this, &FAgentExportCleanup::OnAssetRenamed);
}

void FAgentExportCleanup::Shutdown()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	if (FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry")))
	{
		IAssetRegistry& Registry = GetRegistry();
		Registry.OnAssetRemoved().Remove(RemovedHandle);
		Registry.OnAssetRenamed().Remove(RenamedHandle);
	}
}

void FAgentExportCleanup::OnAssetRemoved(const FAssetData& Asset)
{
	Queue(Asset.GetSoftObjectPath().ToString());
}

void FAgentExportCleanup::OnAssetRenamed(const FAssetData& /*Asset*/, const FString& OldObjectPath)
{
	// Only the old name is cleaned up; the asset is re-exported under its new name by the next save or compile.
	Queue(OldObjectPath);
}

void FAgentExportCleanup::Queue(const FString& ObjectPath)
{
	// Registry events can arrive on any thread, and during the initial scan: ignore those entirely.
	const UAgentExportSettings* Settings = GetDefault<UAgentExportSettings>();
	if ((!Settings->bAutoExportOnCompile && !Settings->bAutoExportOnSave) || GetRegistry().IsLoadingAssets()
		|| !FAgentAutoExport::PassesFilter(FSoftObjectPath(ObjectPath).GetLongPackageName()))
	{
		return;
	}
	FScopeLock ScopeLock(&Lock);
	Pending.Add(ObjectPath);
	if (!TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FAgentExportCleanup::Tick), CleanupDelaySeconds);
	}
}

bool FAgentExportCleanup::Tick(float /*DeltaTime*/)
{
	TSet<FString> Paths;
	{
		FScopeLock ScopeLock(&Lock);
		Paths = MoveTemp(Pending);
		Pending.Reset();
		TickHandle.Reset();
	}
	const AgentExportSync::FResult Result = AgentExportSync::Run(&Paths);
	if (Result.Removed > 0)
	{
		AgentExportSync::Report(Result, GetDefault<UAgentExportSettings>()->bShowNotification);
	}
	return false;
}
