// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class UNiagaraSystem;

/**
 * Niagara System export: _summary.md (system settings, user parameters, system stack, emitter list) and
 * emitters/<Emitter>.md (emitter properties, full module stack with every input, event handlers, renderers).
 * The stack is read through the Niagara editor's own stack view models (see FAgentNiagaraStackReader).
 */
class FAgentNiagaraExporter
{
public:
	/** Writes the asset folder below OutputDir. Returns the folder, empty on failure. */
	static FString Export(UNiagaraSystem* System, const FString& OutputDir);
};
