// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UObject;

/** One markdown file inside an asset folder (a graph, a state machine, a data dump). */
struct FAgentDoc
{
	/** Heading of the table of contents section, e.g. "Graphs". */
	FString Section;
	/** Link text in the table of contents. */
	FString Title;
	/** Path relative to the asset folder, e.g. "graphs/EventGraph.md". Made unique on write. */
	FString RelPath;
	/** File content without the breadcrumb line. */
	FString Body;
	/** Short note shown after the link, e.g. "12 nodes". */
	FString Note;
};

/** Everything one asset export produces; written by AgentExportFiles::Write. */
struct FAgentAssetExport
{
	FString Name;
	FString PackagePath;
	FString ClassName;
	/** Single "Path: ... · Class: ... · Parent: ..." line; the Path field is read back to detect name collisions. */
	FString Header;
	/** Markdown sections placed in _summary.md before the table of contents. */
	FString SummaryBody;
	/** Short counts for the index, e.g. "vars 3, graphs 5, nodes 120". */
	FString Stats;
	TArray<FAgentDoc> Docs;
	/** Written as asset.json only when the plugin setting is on. */
	TSharedPtr<FJsonObject> Json;
};

/** What an asset folder says about its source asset (read back from _source.json, or from the legacy "Path:" line). */
struct FAgentAssetSource
{
	FString Name;
	FString ClassName;
	/** Package name, e.g. /Game/Props/BP_Door. */
	FString PackagePath;
	/** Object path of the asset, e.g. /Game/Props/BP_Door.BP_Door. Empty for legacy folders without a marker. */
	FString ObjectPath;
	FString Exported;
	FString Stats;
	/** True when _source.json exists. Legacy folders only know the package name. */
	bool bHasMarker = false;
};

/**
 * Output layout under the export root:
 *   _index.md, README.md, Assets/<Class>/<Name>/_summary.md, _source.json (+ graphs/, statemachines/, data/, asset.json).
 * _source.json is the ownership marker; _index.md can be rebuilt from the folders alone (RebuildIndex).
 */
namespace AgentExportFiles
{
	/** Writes the asset folder and merges the asset into _index.md. Returns the asset folder or empty on failure. */
	FString Write(const UObject* Asset, FAgentAssetExport& Export, const FString& RootDir);

	/** Absolute paths of every Assets/<Class>/<Name> folder under the root. */
	TArray<FString> ListAssetFolders(const FString& RootDir);

	/** Reads the marker of an asset folder; falls back to the summary's Path line. False if the owner is unknown. */
	bool ReadSource(const FString& AssetFolder, FAgentAssetSource& OutSource);

	/** Rewrites _index.md from the asset folders. Legacy folders keep their old index line; unattributable ones are listed too. */
	void RebuildIndex(const FString& RootDir);

	/** File system safe name. */
	FString SafeName(const FString& Name);
}
