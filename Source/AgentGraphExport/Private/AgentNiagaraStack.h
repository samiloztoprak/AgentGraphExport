// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class FNiagaraSystemViewModel;
class UNiagaraStackViewModel;
class UNiagaraSystem;

/** One module of a stack group, inputs already rendered as an indented markdown list. */
struct FAgentNiagaraModule
{
	FString Name;
	bool bEnabled = true;
	/** "- Input = value" lines in editor order, "- [Category]" lines, nested inputs indented. */
	FString Inputs;
	/** Module level inputs (not those inside a dynamic input or data interface): display name and summary value ("15..25" for random ranges). */
	TArray<TPair<FString, FString>> Values;
	int32 UnresolvedCount = 0;
};

/** One stack group as shown in the Niagara editor: "Emitter Spawn", "Particle Update", an event handler, a simulation stage. */
struct FAgentNiagaraGroup
{
	FString Name;
	TArray<FAgentNiagaraModule> Modules;
};

/**
 * Builds a data-processing-only Niagara system view model (the same kind the engine's system audit commandlet and
 * emitter upgrade use; no preview, no compile, no undo registration) and reads the editor stack from it, so module
 * order, enabled state and every input mode are resolved by the Niagara editor itself.
 */
class FAgentNiagaraStackReader
{
public:
	explicit FAgentNiagaraStackReader(UNiagaraSystem& System);
	~FAgentNiagaraStackReader();

	FAgentNiagaraStackReader(const FAgentNiagaraStackReader&) = delete;
	FAgentNiagaraStackReader& operator=(const FAgentNiagaraStackReader&) = delete;

	/** System Spawn / System Update groups. */
	TArray<FAgentNiagaraGroup> ReadSystemGroups() const;

	/** Script groups of one emitter (spawn, update, events, simulation stages). Empty if the handle is unknown. */
	TArray<FAgentNiagaraGroup> ReadEmitterGroups(const FGuid& EmitterHandleId) const;

	/** Markdown of groups: "### Group" headings, numbered modules, indented inputs. */
	static FString Render(const TArray<FAgentNiagaraGroup>& Groups);

	/** Legend line written once above rendered stacks. */
	static const TCHAR* Legend();

private:
	TSharedPtr<FNiagaraSystemViewModel> ViewModel;
	TWeakObjectPtr<UPackage> Package;
	bool bPackageWasDirty = false;

	static TArray<FAgentNiagaraGroup> ReadGroups(UNiagaraStackViewModel* StackViewModel);
};
