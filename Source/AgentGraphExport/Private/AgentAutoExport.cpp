// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentAutoExport.h"

#include "AgentExportSettings.h"
#include "AgentGraphExporter.h"
#include "AgentObjectExporter.h"

#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Misc/CoreMisc.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/Notifications/SNotificationList.h"

DEFINE_LOG_CATEGORY_STATIC(LogAgentAutoExport, Log, All);

bool AgentExportAction::ExportAsset(UObject* Asset)
{
	const FString OutputDir = FAgentGraphExporter::GetDefaultOutputDir();
	const FString Path = Cast<UBlueprint>(Asset)
		? FAgentGraphExporter::Export(Cast<UBlueprint>(Asset), OutputDir)
		: FAgentObjectExporter::Export(Asset, OutputDir);
	return !Path.IsEmpty();
}

void AgentExportAction::ShowExportToast(const FString& AssetName)
{
	if (!GetDefault<UAgentExportSettings>()->bShowNotification || !FSlateApplication::IsInitialized())
	{
		return;
	}
	FNotificationInfo Info(FText::FromString(TEXT("AI export: ") + AssetName));
	Info.ExpireDuration = 2.5f;
	Info.bFireAndForget = true;
	FSlateNotificationManager::Get().AddNotification(Info);
}

void FAgentAutoExport::Startup()
{
	if (GEditor)
	{
		if (UAssetEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			OpenedHandle = Subsystem->OnAssetOpenedInEditor().AddRaw(this, &FAgentAutoExport::OnAssetOpened);
		}
	}
	SavedHandle = UPackage::PackageSavedWithContextEvent.AddRaw(this, &FAgentAutoExport::OnPackageSaved);
}

void FAgentAutoExport::Shutdown()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	UPackage::PackageSavedWithContextEvent.Remove(SavedHandle);
	if (GEditor && OpenedHandle.IsValid())
	{
		if (UAssetEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			Subsystem->OnAssetOpenedInEditor().Remove(OpenedHandle);
		}
	}
	for (const TPair<TWeakObjectPtr<UBlueprint>, FDelegateHandle>& Bound : BoundBlueprints)
	{
		if (UBlueprint* Blueprint = Bound.Key.Get())
		{
			Blueprint->OnCompiled().Remove(Bound.Value);
		}
	}
	BoundBlueprints.Empty();
}

bool FAgentAutoExport::PassesFilter(const FString& PackageName)
{
	const TArray<FString>& Filters = GetDefault<UAgentExportSettings>()->AutoExportPathFilters;
	if (Filters.IsEmpty())
	{
		if (PackageName.StartsWith(TEXT("/Game/")))
		{
			return true;
		}
		UE_LOG(LogAgentAutoExport, Verbose, TEXT("Skipped %s: not under /Game/."), *PackageName);
		return false;
	}
	for (const FString& RawFilter : Filters)
	{
		FString Filter = RawFilter.TrimStartAndEnd();
		if (Filter.IsEmpty())
		{
			continue;
		}
		Filter.ReplaceInline(TEXT("\\"), TEXT("/"));
		// Content Browser style paths start with "/All/Game/...".
		if (Filter.StartsWith(TEXT("/All/"), ESearchCase::IgnoreCase))
		{
			Filter.RightChopInline(4);
		}
		if (!Filter.StartsWith(TEXT("/")))
		{
			Filter = TEXT("/") + Filter;
		}
		// "/Content/..." is the disk-style spelling of "/Game/...".
		if (Filter.StartsWith(TEXT("/Content/"), ESearchCase::IgnoreCase) || Filter.Equals(TEXT("/Content"), ESearchCase::IgnoreCase))
		{
			Filter = TEXT("/Game") + Filter.RightChop(8);
		}
		if (PackageName.StartsWith(Filter, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	UE_LOG(LogAgentAutoExport, Verbose, TEXT("Skipped %s: no AutoExportPathFilters entry matches."), *PackageName);
	return false;
}

bool FAgentAutoExport::IsExportAllowedNow()
{
	return GEditor && !GEditor->IsPlaySessionInProgress() && !IsRunningCommandlet();
}

void FAgentAutoExport::OnAssetOpened(UObject* Asset, IAssetEditorInstance* /*Instance*/)
{
	UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
	if (!Blueprint || BoundBlueprints.Contains(Blueprint))
	{
		return;
	}
	for (auto It = BoundBlueprints.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	BoundBlueprints.Add(Blueprint, Blueprint->OnCompiled().AddRaw(this, &FAgentAutoExport::OnBlueprintCompiled));
}

void FAgentAutoExport::OnBlueprintCompiled(UBlueprint* Blueprint)
{
	if (Blueprint && GetDefault<UAgentExportSettings>()->bAutoExportOnCompile && IsExportAllowedNow()
		&& PassesFilter(Blueprint->GetOutermost()->GetName()))
	{
		Enqueue(Blueprint);
	}
}

void FAgentAutoExport::OnPackageSaved(const FString& /*Filename*/, UPackage* Package, FObjectPostSaveContext Context)
{
	if (!Package || !GetDefault<UAgentExportSettings>()->bAutoExportOnSave || Context.IsProceduralSave() || !Context.SaveSucceeded()
		|| !IsExportAllowedNow() || !PassesFilter(Package->GetName()))
	{
		return;
	}
	PendingPackages.AddUnique(Package);
	Enqueue(nullptr);
}

void FAgentAutoExport::Enqueue(const TWeakObjectPtr<UObject>& Asset)
{
	if (Asset.IsValid())
	{
		PendingAssets.AddUnique(Asset);
	}
	if (!TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FAgentAutoExport::Tick));
	}
}

bool FAgentAutoExport::Tick(float /*DeltaTime*/)
{
	TickHandle.Reset();
	// Saved packages: their main asset, except Blueprints (covered by compile) and worlds.
	for (const TWeakObjectPtr<UPackage>& WeakPackage : PendingPackages)
	{
		// FindAssetInPackage returns the package's main asset (the UBlueprint, not its generated class).
		UObject* Main = nullptr;
		if (UPackage* Package = WeakPackage.Get())
		{
			Main = Package->FindAssetInPackage();
		}
		if (Main && !Main->IsA<UBlueprint>() && !Main->IsA<UClass>() && !Main->IsA<UWorld>())
		{
			PendingAssets.AddUnique(Main);
		}
	}
	PendingPackages.Reset();

	TArray<TWeakObjectPtr<UObject>> Assets = MoveTemp(PendingAssets);
	PendingAssets.Reset();
	if (IsExportAllowedNow())
	{
		for (const TWeakObjectPtr<UObject>& WeakAsset : Assets)
		{
			if (UObject* Asset = WeakAsset.Get())
			{
				if (AgentExportAction::ExportAsset(Asset))
				{
					AgentExportAction::ShowExportToast(Asset->GetName());
				}
			}
		}
	}
	return false;
}
