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

/**
 * Output layout under the export root:
 *   _index.md, README.md, Assets/<Class>/<Name>/_summary.md (+ graphs/, statemachines/, data/, asset.json).
 */
namespace AgentExportFiles
{
	/** Writes the asset folder and merges the asset into _index.md. Returns the asset folder or empty on failure. */
	FString Write(const UObject* Asset, FAgentAssetExport& Export, const FString& RootDir);

	/** File system safe name. */
	FString SafeName(const FString& Name);
}
