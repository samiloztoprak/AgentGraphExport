// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "AgentExportSettings.generated.h"

/** Editor preferences of the Agent export (Editor Preferences > Plugins > Agent Graph Export; EditorPerProjectUserSettings config is shown there, DeveloperSettings.cpp:28). */
UCLASS(Config = EditorPerProjectUserSettings, meta = (DisplayName = "Agent Graph Export"))
class UAgentExportSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UAgentExportSettings();

	/** Export root. Empty means <Project>/AgentExport. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Export")
	FDirectoryPath OutputDirectory;

	/** Also write asset.json next to the markdown (duplicates the markdown, costs tokens when read). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Export")
	bool bWriteJson = false;

	/** Export Blueprints (incl. Anim and Control Rig) every time they compile. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Auto Export")
	bool bAutoExportOnCompile = true;

	/** Export every other asset type whenever it is saved. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Auto Export")
	bool bAutoExportOnSave = true;

	/** Only packages whose name starts with one of these prefixes are exported automatically. Empty means all of /Game/. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Auto Export")
	TArray<FString> AutoExportPathFilters;

	/** Show a short toast after an automatic export. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Auto Export")
	bool bShowNotification = true;

	/** After a manual export, delete export folders whose asset no longer exists and rebuild _index.md. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Export")
	bool bSyncOnExport = true;

	/** Resolved export root directory (absolute). */
	static FString GetOutputRoot();
};
