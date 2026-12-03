// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentExportFiles.h"

#include "AgentExportSettings.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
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

	FIndexEntry Entry;
	Entry.Name = Export.Name;
	Entry.ClassName = Export.ClassName;
	Entry.Path = Export.PackagePath;
	Entry.SummaryRel = FString::Printf(TEXT("Assets/%s/%s/_summary.md"), *SafeName(Export.ClassName), *FolderName);
	Entry.Line = FString::Printf(TEXT("- [%s](%s) · %s · %s · %s · %s"), *Export.Name, *Entry.SummaryRel, *Export.ClassName,
		*Export.PackagePath, *FDateTime::Now().ToString(TEXT("%Y-%m-%d %H:%M")), *Export.Stats);
	Index.Add(Entry.Path, Entry);
	SaveIndex(RootDir, Index);
	WriteReadme(RootDir);
	return bOk ? Folder : FString();
}
