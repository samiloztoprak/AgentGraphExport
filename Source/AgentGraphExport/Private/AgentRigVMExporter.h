// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

struct FAgentDoc;
class FJsonValue;
class URigVMBlueprint;

/**
 * Exports the RigVM graphs of a Control Rig style Blueprint (URigVMBlueprint): rig graph, local functions
 * and collapsed sub graphs. Statements (nodes with execute pins) get ids n1, n2, ... in execution order
 * starting at each entry event; pure nodes are inlined into the input expressions.
 */
class FAgentRigVMExporter
{
public:
	/** Appends one JSON object per graph to OutGraphs and one markdown file per graph to OutDocs. Returns the statement count. */
	static int32 Export(const URigVMBlueprint* Blueprint, TArray<TSharedPtr<FJsonValue>>& OutGraphs, TArray<FAgentDoc>& OutDocs);
};
