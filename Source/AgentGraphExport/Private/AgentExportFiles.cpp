// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentExportFiles.h"

#include "AgentExportSettings.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "HAL/FileManager.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	/** One _index.md line. */
	struct FIndexEntry
	{
		FString Name;
		FString ClassName;
		FString Path;
		/** Asset summary relative to the export root, forward slashes. */
		FString SummaryRel;
		FString Line;
	};

	const TCHAR* IndexFileName = TEXT("_index.md");
	const TCHAR* SourceFileName = TEXT("_source.json");

	bool SaveText(const FString& Text, const FString& File)
	{
		return FFileHelper::SaveStringToFile(Text, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	/** "Path: /Game/X" value of a summary's header line, empty if the file does not exist. */
	FString ReadSummaryPath(const FString& SummaryFile)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *SummaryFile))
		{
			return FString();
		}
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines);
		for (int32 Index = 0; Index < FMath::Min(Lines.Num(), 6); ++Index)
		{
			if (Lines[Index].StartsWith(TEXT("Path: ")))
			{
				const FString Value = Lines[Index].Mid(6);
				int32 Separator;
				return Value.FindChar(TEXT('·'), Separator) ? Value.Left(Separator).TrimStartAndEnd() : Value.TrimStartAndEnd();
			}
		}
		return FString();
	}

	FString PathBasedName(const FString& PackagePath)
	{
		return AgentExportFiles::SafeName(PackagePath.Replace(TEXT("/"), TEXT("_")).TrimChar(TEXT('_')));
	}

	/** <Name> unless another asset (different package path) of the same class already owns the folder. */
	FString ChooseFolderName(const FString& ClassDir, const FAgentAssetExport& Export)
	{
		const FString Simple = AgentExportFiles::SafeName(Export.Name);
		const FString ExistingPath = ReadSummaryPath(FPaths::Combine(ClassDir, Simple, TEXT("_summary.md")));
		if (!ExistingPath.IsEmpty() && ExistingPath != Export.PackagePath)
		{
			return PathBasedName(Export.PackagePath);
		}
		// The asset owns the plain name again: drop its stale path based folder from an earlier collision.
		const FString Stale = FPaths::Combine(ClassDir, PathBasedName(Export.PackagePath));
		if (ReadSummaryPath(FPaths::Combine(Stale, TEXT("_summary.md"))) == Export.PackagePath)
		{
			IFileManager::Get().DeleteDirectory(*Stale, false, true);
		}
		return Simple;
	}

	FIndexEntry MakeIndexEntry(const FAgentAssetSource& Source, const FString& FolderName)
	{
		FIndexEntry Entry;
		Entry.Name = Source.Name;
		Entry.ClassName = Source.ClassName;
		Entry.Path = Source.PackagePath;
		Entry.SummaryRel = FString::Printf(TEXT("Assets/%s/%s/_summary.md"), *AgentExportFiles::SafeName(Source.ClassName), *FolderName);
		Entry.Line = FString::Printf(TEXT("- [%s](%s) · %s · %s · %s · %s"), *Source.Name, *Entry.SummaryRel, *Source.ClassName,
			*Source.PackagePath, *Source.Exported, *Source.Stats);
		return Entry;
	}

	bool WriteSourceMarker(const FString& Folder, const FAgentAssetSource& Source)
	{
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("objectPath"), Source.ObjectPath);
		Json->SetStringField(TEXT("package"), Source.PackagePath);
		Json->SetStringField(TEXT("name"), Source.Name);
		Json->SetStringField(TEXT("class"), Source.ClassName);
		Json->SetStringField(TEXT("exported"), Source.Exported);
		Json->SetStringField(TEXT("stats"), Source.Stats);
		FString Text;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
		FJsonSerializer::Serialize(Json, Writer);
		return SaveText(Text, FPaths::Combine(Folder, SourceFileName));
	}

	FString BreadcrumbFor(const FString& RelPath)
	{
		int32 Depth = 0;
		for (const TCHAR Char : RelPath)
		{
			Depth += (Char == TEXT('/')) ? 1 : 0;
		}
		const FString Up = FString::ChrN(Depth, TEXT('.')).Replace(TEXT("."), TEXT("../"));
		return FString::Printf(TEXT("[summary](%s_summary.md) · [index](%s../../../_index.md)"), *Up, *Up);
	}

	TMap<FString, FIndexEntry> LoadIndex(const FString& RootDir)
	{
		TMap<FString, FIndexEntry> Entries;
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(RootDir, IndexFileName)))
		{
			return Entries;
		}
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines);
		for (const FString& Line : Lines)
		{
			TArray<FString> Parts;
			Line.ParseIntoArray(Parts, TEXT(" · "));
			int32 LinkStart, LinkEnd;
			if (!Line.StartsWith(TEXT("- [")) || Parts.Num() < 4 || !Line.FindChar(TEXT('('), LinkStart) || !Line.FindChar(TEXT(')'), LinkEnd))
			{
				continue;
			}
			FIndexEntry Entry;
			Entry.Name = Parts[0].Mid(3, Parts[0].Find(TEXT("]")) - 3);
			Entry.ClassName = Parts[1];
			Entry.Path = Parts[2];
			Entry.SummaryRel = Line.Mid(LinkStart + 1, LinkEnd - LinkStart - 1);
			Entry.Line = Line;
			Entries.Add(Entry.Path, Entry);
		}
		return Entries;
	}

	void SaveIndex(const FString& RootDir, TMap<FString, FIndexEntry>& Entries)
	{
		TArray<FIndexEntry> Sorted;
		Entries.GenerateValueArray(Sorted);
		Sorted.Sort([](const FIndexEntry& A, const FIndexEntry& B)
		{
			return A.ClassName == B.ClassName ? A.Name < B.Name : A.ClassName < B.ClassName;
		});
		FString Text = TEXT("# Agent export index\nOpen an entry's _summary.md first; it links to every graph and state machine.\n");
		FString CurrentClass;
		for (const FIndexEntry& Entry : Sorted)
		{
			if (Entry.ClassName != CurrentClass)
			{
				CurrentClass = Entry.ClassName;
				Text += FString::Printf(TEXT("## %s\n"), *CurrentClass);
			}
			Text += Entry.Line + TEXT("\n");
		}
		SaveText(Text, FPaths::Combine(RootDir, IndexFileName));
	}

	/** "- [Name](rel) · Path" for assets already exported, plain path otherwise. */
	FString BuildReferences(const FString& Package, const TMap<FString, FIndexEntry>& Index)
	{
		const IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		TArray<FName> Dependencies;
		Registry.GetDependencies(FName(*Package), Dependencies, UE::AssetRegistry::EDependencyCategory::Package);
		TArray<FString> Paths;
		for (const FName Dependency : Dependencies)
		{
			const FString Path = Dependency.ToString();
			if (Path.StartsWith(TEXT("/Game/")) && Path != Package)
			{
				Paths.AddUnique(Path);
			}
		}
		Paths.Sort();
		FString Text;
		for (const FString& Path : Paths)
		{
			if (const FIndexEntry* Entry = Index.Find(Path))
			{
				Text += FString::Printf(TEXT("- [%s](../../../%s) · %s\n"), *Entry->Name, *Entry->SummaryRel, *Path);
			}
			else
			{
				Text += FString::Printf(TEXT("- %s\n"), *Path);
			}
		}
		return Text;
	}

	/** Makes doc paths unique; the same name twice gets a numeric suffix. */
	void MakeDocPathsUnique(TArray<FAgentDoc>& Docs)
	{
		TSet<FString> Used;
		for (FAgentDoc& Doc : Docs)
		{
			const FString Base = FPaths::GetBaseFilename(Doc.RelPath, false);
			FString Candidate = Doc.RelPath;
			for (int32 Suffix = 2; Used.Contains(Candidate.ToLower()); ++Suffix)
			{
				Candidate = FString::Printf(TEXT("%s_%d.md"), *Base, Suffix);
			}
			Used.Add(Candidate.ToLower());
			Doc.RelPath = Candidate;
		}
	}

	FString BuildSummary(const FAgentAssetExport& Export, const TMap<FString, FIndexEntry>& Index)
	{
		FString Text = BreadcrumbFor(TEXT("_summary.md")) + TEXT("\n# ") + Export.Name + TEXT("\n") + Export.Header + TEXT("\n") + Export.SummaryBody;
		if (!Export.Docs.IsEmpty())
		{
			Text += TEXT("## Contents\n");
			TArray<FString> Sections;
			for (const FAgentDoc& Doc : Export.Docs)
			{
				Sections.AddUnique(Doc.Section);
			}
			for (const FString& Section : Sections)
			{
				Text += FString::Printf(TEXT("### %s\n"), *Section);
				for (const FAgentDoc& Doc : Export.Docs)
				{
					if (Doc.Section == Section)
					{
						Text += FString::Printf(TEXT("- [%s](%s)%s\n"), *Doc.Title, *Doc.RelPath, Doc.Note.IsEmpty() ? TEXT("") : *(TEXT(" — ") + Doc.Note));
					}
				}
			}
		}
		const FString References = BuildReferences(Export.PackagePath, Index);
		if (!References.IsEmpty())
		{
			Text += TEXT("## References\n") + References;
		}
		return Text;
	}

	void WriteReadme(const FString& RootDir)
	{
		SaveText(TEXT("# Agent export\n"
			"Generated by the AgentGraphExport plugin (\"Export for AI Agents\"). Do not edit.\n"
			"- Start at `_index.md`: one line per exported asset, grouped by class.\n"
			"- Open the asset's `_summary.md`: header, variables, components, class defaults, contents and references.\n"
			"- Open only the linked file you need: `graphs/<Graph>.md` (one per graph), `statemachines/<Machine>.md`, `data/*.md`.\n"
			"- Niagara systems: `_summary.md` has system settings, user parameters, the system stack and one line per emitter; `emitters/<Emitter>.md` has that emitter's full module stack, event handlers and renderers.\n"
			"- Layout: `Assets/<Class>/<Name>/...`. A name shared by two assets of one class uses the package path as folder name.\n"
			"- `asset.json` exists only when enabled in Editor Preferences > Plugins > Agent Graph Export.\n"
			"- Node ids (n1, n2, ...) are local to one graph file. Pure nodes are inlined as expressions.\n"),
			FPaths::Combine(RootDir, TEXT("README.md")));
	}
}

FString AgentExportFiles::SafeName(const FString& Name)
{
	return FPaths::MakeValidFileName(Name);
}

FString AgentExportFiles::Write(const UObject* Asset, FAgentAssetExport& Export, const FString& RootDir)
{
	const FString ClassDir = FPaths::Combine(RootDir, TEXT("Assets"), SafeName(Export.ClassName));
	const FString FolderName = ChooseFolderName(ClassDir, Export);
	const FString Folder = FPaths::Combine(ClassDir, FolderName);
	IFileManager& Files = IFileManager::Get();
	Files.DeleteDirectory(*Folder, false, true);
	Files.MakeDirectory(*Folder, true);

	TMap<FString, FIndexEntry> Index = LoadIndex(RootDir);
	MakeDocPathsUnique(Export.Docs);

	bool bOk = SaveText(BuildSummary(Export, Index), FPaths::Combine(Folder, TEXT("_summary.md")));
	for (const FAgentDoc& Doc : Export.Docs)
	{
		bOk &= SaveText(BreadcrumbFor(Doc.RelPath) + TEXT("\n") + Doc.Body, FPaths::Combine(Folder, Doc.RelPath));
	}
	if (Export.Json.IsValid() && GetDefault<UAgentExportSettings>()->bWriteJson)
	{
		FString Json;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Json);
		FJsonSerializer::Serialize(Export.Json.ToSharedRef(), Writer);
		bOk &= SaveText(Json, FPaths::Combine(Folder, TEXT("asset.json")));
	}

	FAgentAssetSource Source;
	Source.Name = Export.Name;
	Source.ClassName = Export.ClassName;
	Source.PackagePath = Export.PackagePath;
	Source.ObjectPath = Asset ? Asset->GetPathName() : FString();
	Source.Exported = FDateTime::Now().ToString(TEXT("%Y-%m-%d %H:%M"));
	Source.Stats = Export.Stats;
	bOk &= WriteSourceMarker(Folder, Source);

	const FIndexEntry Entry = MakeIndexEntry(Source, FolderName);
	Index.Add(Entry.Path, Entry);
	SaveIndex(RootDir, Index);
	WriteReadme(RootDir);
	return bOk ? Folder : FString();
}

TArray<FString> AgentExportFiles::ListAssetFolders(const FString& RootDir)
{
	TArray<FString> Result;
	IFileManager& Files = IFileManager::Get();
	const FString AssetsDir = FPaths::Combine(RootDir, TEXT("Assets"));
	TArray<FString> ClassDirs;
	Files.FindFiles(ClassDirs, *FPaths::Combine(AssetsDir, TEXT("*")), false, true);
	for (const FString& ClassDir : ClassDirs)
	{
		TArray<FString> Folders;
		Files.FindFiles(Folders, *FPaths::Combine(AssetsDir, ClassDir, TEXT("*")), false, true);
		for (const FString& Folder : Folders)
		{
			Result.Add(FPaths::Combine(AssetsDir, ClassDir, Folder));
		}
	}
	return Result;
}

bool AgentExportFiles::ReadSource(const FString& AssetFolder, FAgentAssetSource& OutSource)
{
	FString Text;
	TSharedPtr<FJsonObject> Json;
	if (FFileHelper::LoadFileToString(Text, *FPaths::Combine(AssetFolder, SourceFileName))
		&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) && Json.IsValid())
	{
		OutSource.ObjectPath = Json->GetStringField(TEXT("objectPath"));
		OutSource.PackagePath = Json->GetStringField(TEXT("package"));
		OutSource.Name = Json->GetStringField(TEXT("name"));
		OutSource.ClassName = Json->GetStringField(TEXT("class"));
		OutSource.Exported = Json->GetStringField(TEXT("exported"));
		OutSource.Stats = Json->GetStringField(TEXT("stats"));
		OutSource.bHasMarker = true;
		return !OutSource.ObjectPath.IsEmpty() && !OutSource.PackagePath.IsEmpty();
	}
	// Legacy folder (exported before the marker existed): only the package name is known.
	OutSource.PackagePath = ReadSummaryPath(FPaths::Combine(AssetFolder, TEXT("_summary.md")));
	OutSource.Name = FPaths::GetCleanFilename(AssetFolder);
	OutSource.ClassName = FPaths::GetCleanFilename(FPaths::GetPath(AssetFolder));
	return OutSource.PackagePath.StartsWith(TEXT("/"));
}

void AgentExportFiles::RebuildIndex(const FString& RootDir)
{
	TMap<FString, FIndexEntry> OldBySummary;
	for (const TPair<FString, FIndexEntry>& Old : LoadIndex(RootDir))
	{
		OldBySummary.Add(Old.Value.SummaryRel, Old.Value);
	}
	TMap<FString, FIndexEntry> Entries;
	for (const FString& Folder : ListAssetFolders(RootDir))
	{
		FAgentAssetSource Source;
		const bool bKnown = ReadSource(Folder, Source);
		const FString FolderName = FPaths::GetCleanFilename(Folder);
		FIndexEntry Entry = MakeIndexEntry(Source, FolderName);
		if (!Source.bHasMarker)
		{
			// Keep the old line (it has the real timestamp and stats); otherwise list the folder as it is.
			if (const FIndexEntry* Old = OldBySummary.Find(Entry.SummaryRel))
			{
				Entry = *Old;
			}
			else
			{
				Entry.Line = FString::Printf(TEXT("- [%s](%s) · %s · %s · unknown · legacy folder"), *Source.Name, *Entry.SummaryRel,
					*Source.ClassName, bKnown ? *Source.PackagePath : TEXT("(unknown)"));
			}
		}
		Entries.Add(Entry.SummaryRel, Entry);
	}
	SaveIndex(RootDir, Entries);
}
