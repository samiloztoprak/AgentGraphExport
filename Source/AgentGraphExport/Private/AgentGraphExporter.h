// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;
class UAnimGraphNode_StateMachineBase;
class UAnimStateTransitionNode;
class UBlueprint;
class UEdGraph;
class UEdGraphNode;
class UEdGraphPin;

/**
 * Deterministic exporter: Blueprint / Animation Blueprint to compact JSON and Markdown.
 * No AI involved; positions, GUIDs and reroute nodes are dropped.
 */
class FAgentGraphExporter
{
public:
	/** Exports the blueprint into OutputDir. Returns the written asset folder or empty on failure. */
	static FString Export(UBlueprint* Blueprint, const FString& OutputDir);

	/** Export root from the plugin settings (default <Project>/AgentExport). */
	static FString GetDefaultOutputDir();

private:
	struct FContext;
	using FNodeIds = TMap<const UEdGraphNode*, int32>;

	static void ExportAllGraphs(const UBlueprint* Blueprint, FContext& Context);
	static TSharedPtr<FJsonObject> ExportCodeGraph(const UEdGraph* Graph, const TCHAR* Kind, FContext& Context);
	static TSharedPtr<FJsonObject> ExportNode(const UEdGraphNode* Node, int32 Id, const FNodeIds& Ids, FString& OutMarkdownLine);
	static void CollectExecTargets(const UEdGraphPin* ExecOut, const FNodeIds& Ids, TArray<FString>& OutTargets, int32 Depth);
	static TSharedPtr<FJsonObject> ExportAnimGraph(const UEdGraph* Graph, FContext& Context);
	static TSharedPtr<FJsonObject> ExportStateMachine(UAnimGraphNode_StateMachineBase* Machine, FContext& Context);
	static FString DescribeStatePose(const UEdGraph* BoundGraph, TArray<FString>& OutPlays);
	static FString DescribeTransition(const UAnimStateTransitionNode* Transition);
	static void AddComments(const UEdGraph* Graph, TArray<TSharedPtr<FJsonValue>>& OutComments);
};
