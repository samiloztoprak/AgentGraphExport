// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentAutoExport.h"
#include "AgentExportSettings.h"
#include "AgentExportSync.h"
#include "AgentGraphExporter.h"
#include "AgentObjectExporter.h"

#include "AssetRegistry/AssetData.h"
#include "ContentBrowserMenuContexts.h"
#include "Engine/Blueprint.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "Toolkits/AssetEditorToolkitMenuContext.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "AgentGraphExport"

namespace AgentGraphExportUI
{
	bool ExportAsset(UObject* Asset)
	{
		return AgentExportAction::ExportAsset(Asset);
	}

	void ExportAndNotify(const TArray<UObject*>& Assets, int32 Requested)
	{
		int32 Written = 0;
		for (UObject* Asset : Assets)
		{
			Written += ExportAsset(Asset) ? 1 : 0;
		}
		if (GetDefault<UAgentExportSettings>()->bSyncOnExport)
		{
			AgentExportSync::Report(AgentExportSync::Run(), false);
		}
		const bool bOk = Written > 0 && Written == Requested;
		FNotificationInfo Info(bOk
			? FText::Format(LOCTEXT("Done", "Exported {0}/{1} asset(s) to {2}"), Written, Requested, FText::FromString(FAgentGraphExporter::GetDefaultOutputDir()))
			: FText::Format(LOCTEXT("Failed", "AI export failed ({0}/{1} exported)."), Written, Requested));
		Info.ExpireDuration = 6.f;
		Info.bUseSuccessFailIcons = true;
		FSlateNotificationManager::Get().AddNotification(Info)->SetCompletionState(bOk ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
	}

	void ExecuteFromEditor(const FToolMenuContext& Context)
	{
		TArray<UObject*> Assets;
		if (const UAssetEditorToolkitMenuContext* ToolkitContext = Context.FindContext<UAssetEditorToolkitMenuContext>())
		{
			for (UObject* Object : ToolkitContext->GetEditingObjects())
			{
				if (Cast<UBlueprint>(Object))
				{
					Assets.Add(Object);
				}
			}
		}
		ExportAndNotify(Assets, Assets.Num());
	}

	void ExecuteFromContentBrowser(const FToolMenuContext& Context)
	{
		TArray<UObject*> Assets;
		int32 Requested = 0;
		if (const UContentBrowserAssetContextMenuContext* BrowserContext = Context.FindContext<UContentBrowserAssetContextMenuContext>())
		{
			for (const FAssetData& Asset : BrowserContext->SelectedAssets)
			{
				++Requested;
				if (UObject* Loaded = Asset.GetAsset())
				{
					Assets.Add(Loaded);
				}
			}
		}
		ExportAndNotify(Assets, Requested);
	}

	FToolMenuEntry MakeEntry(FToolMenuExecuteAction Execute, bool bToolbar)
	{
		FToolUIAction Action;
		Action.ExecuteAction = Execute;
		const FText Label = LOCTEXT("ExportLabel", "Export for AI Agents");
		const FText Tooltip = LOCTEXT("ExportTooltip", "Write Markdown of this asset's graphs to the AgentExport folder (see _index.md).");
		const FSlateIcon Icon(FAppStyle::GetAppStyleSetName(), "Icons.Save");
		return bToolbar
			? FToolMenuEntry::InitToolBarButton("AgentGraphExport", FToolUIActionChoice(Action), Label, Tooltip, Icon)
			: FToolMenuEntry::InitMenuEntry("AgentGraphExport", Label, Tooltip, Icon, FToolUIActionChoice(Action));
	}
}

/** Editor module: registers the "Export for AI Agents" toolbar button and Content Browser menu entry. */
class FAgentGraphExportModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FAgentGraphExportModule::RegisterMenus));
		AutoExport.Startup();
		Cleanup.Startup();
	}

	virtual void ShutdownModule() override
	{
		Cleanup.Shutdown();
		AutoExport.Shutdown();
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
	}

private:
	FAgentAutoExport AutoExport;
	FAgentExportCleanup Cleanup;

	void RegisterMenus()
	{
		FToolMenuOwnerScoped OwnerScoped(this);
		UToolMenus* ToolMenus = UToolMenus::Get();

		FToolMenuSection& ToolsSection = ToolMenus->ExtendMenu("LevelEditor.MainMenu.Tools")->FindOrAddSection("AgentGraphExport");
		ToolsSection.AddMenuEntry("AgentGraphExportSync", LOCTEXT("SyncLabel", "Sync Export (remove orphans)"),
			LOCTEXT("SyncTooltip", "Delete AgentExport folders of deleted assets and rebuild _index.md. Console: AgentExport.Sync"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
			FToolUIAction(FToolMenuExecuteAction::CreateLambda([](const FToolMenuContext&) { AgentExportSync::Report(AgentExportSync::Run(), true); })));

		// Names follow AssetEditorToolkit: "AssetEditor.<ToolkitFName>.ToolBar".
		for (const FName MenuName : { FName("AssetEditor.BlueprintEditor.ToolBar"), FName("AssetEditor.AnimationBlueprintEditor.ToolBar") })
		{
			FToolMenuSection& Section = ToolMenus->ExtendMenu(MenuName)->FindOrAddSection("AgentGraphExport");
			Section.AddEntry(AgentGraphExportUI::MakeEntry(FToolMenuExecuteAction::CreateStatic(&AgentGraphExportUI::ExecuteFromEditor), true));
		}

		// The root menu is the parent of every class menu (AssetContextMenu.cpp RegisterMenuHierarchy), so the
		// entry shows for all assets; Blueprints are routed to the graph export when executed.
		FToolMenuSection& BrowserSection = ToolMenus->ExtendMenu("ContentBrowser.AssetContextMenu")->FindOrAddSection("AgentGraphExport");
		BrowserSection.AddEntry(AgentGraphExportUI::MakeEntry(FToolMenuExecuteAction::CreateStatic(&AgentGraphExportUI::ExecuteFromContentBrowser), false));
	}
};

IMPLEMENT_MODULE(FAgentGraphExportModule, AgentGraphExport)

#undef LOCTEXT_NAMESPACE
