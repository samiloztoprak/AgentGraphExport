// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentGraphExporter.h"

#include "AgentAnimNodeSettings.h"
#include "AgentCameraSupport.h"
#include "AgentExportFiles.h"
#include "AgentExportSettings.h"
#include "AgentGraphExpression.h"
#include "AgentObjectDiff.h"
#include "AgentRigVMExporter.h"
#include "RigVMBlueprintLegacy.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimationAsset.h"
#include "AnimGraphNode_AssetPlayerBase.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SaveCachedPose.h"
#include "AnimGraphNode_StateMachineBase.h"
#include "AnimGraphNode_StateResult.h"
#include "AnimGraphNode_TransitionResult.h"
#include "AnimStateConduitNode.h"
#include "AnimStateEntryNode.h"
#include "AnimStateNode.h"
#include "AnimStateTransitionNode.h"
#include "AnimationGraph.h"
#include "AnimationStateMachineGraph.h"
#include "AnimationTransitionGraph.h"
#include "AnimationStateGraph.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "HAL/FileManager.h"
#include "K2Node_Knot.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	FString Shorten(const FString& Text, int32 MaxLength)
	{
		return Text.Len() <= MaxLength ? Text : Text.Left(MaxLength - 3) + TEXT("...");
	}

	FString PinTypeToString(const FEdGraphPinType& Type)
	{
		FString Name = Type.PinCategory.ToString();
		if (Type.PinSubCategoryObject.IsValid())
		{
			Name = Type.PinSubCategoryObject->GetName();
		}
		else if (!Type.PinSubCategory.IsNone())
		{
			Name = Type.PinSubCategory.ToString();
		}
		switch (Type.ContainerType)
		{
		case EPinContainerType::Array: return FString::Printf(TEXT("Array<%s>"), *Name);
		case EPinContainerType::Set:   return FString::Printf(TEXT("Set<%s>"), *Name);
		case EPinContainerType::Map:   return FString::Printf(TEXT("Map<%s>"), *Name);
		default:                       return Name;
		}
	}

	TSharedPtr<FJsonValue> Str(const FString& Value)
	{
		return MakeShared<FJsonValueString>(Value);
	}

	FString MermaidId(int32 Index)
	{
		return FString::Printf(TEXT("s%d"), Index);
	}

	constexpr int32 MaxMermaidLabelLength = 70;
	constexpr int32 MaxGraphRecursion = 16;

	/** Removes characters that break mermaid state diagram syntax. */
	FString MermaidLabel(const FString& Text)
	{
		FString Out = Shorten(Text, MaxMermaidLabelLength);
		for (const TCHAR* Bad : { TEXT("\r"), TEXT("\n") })
		{
			Out.ReplaceInline(Bad, TEXT(" "));
		}
		for (const TCHAR* Bad : { TEXT(";"), TEXT("#"), TEXT("{"), TEXT("}") })
		{
			Out.ReplaceInline(Bad, TEXT(","));
		}
		Out.ReplaceInline(TEXT("\""), TEXT("'"));
		return Out;
	}

	/** Value of a Blueprint variable from the generated class default object, else the stored default text. */
	TSharedPtr<FJsonValue> VariableDefault(const UBlueprint* Blueprint, const FBPVariableDescription& Variable)
	{
		const UClass* GeneratedClass = Blueprint->GeneratedClass;
		const UObject* CDO = GeneratedClass ? GeneratedClass->GetDefaultObject(false) : nullptr;
		if (const FProperty* Property = CDO ? GeneratedClass->FindPropertyByName(Variable.VarName) : nullptr)
		{
			return FAgentObjectDiff::ValueToJsonInContainer(Property, CDO);
		}
		return Str(Variable.DefaultValue);
	}

	/** Writes an object of "name: value" fields as a markdown list. */
	FString ObjectToMarkdown(const TSharedPtr<FJsonObject>& Object, int32 Indent)
	{
		FString Text;
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Object->Values)
		{
			FAgentObjectDiff::RenderMarkdown(Text, Field.Key, Field.Value, Indent);
		}
		return Text;
	}

	/** Gameplay Cameras: a camera component also lists the value every parameter ends up with and where it comes from. */
	TSharedRef<FJsonObject> WithEffectiveCameraParameters(const UObject* Component, const TSharedRef<FJsonObject>& Changed)
	{
		if (const TSharedPtr<FJsonObject> Table = AgentCameraSupport::BuildEffectiveParameters(Component))
		{
			Changed->SetObjectField(TEXT("EffectiveParameters"), Table);
		}
		return Changed;
	}

	TSharedPtr<FJsonObject> MakeComponent(const FString& Name, const UClass* Class, const FString& Parent,
		const FString& Socket, const FString& Source, const TSharedRef<FJsonObject>& Changed)
	{
		TSharedPtr<FJsonObject> Component = MakeShared<FJsonObject>();
		Component->SetStringField(TEXT("name"), Name);
		Component->SetStringField(TEXT("class"), Class ? Class->GetName() : FString());
		Component->SetStringField(TEXT("parent"), Parent);
		Component->SetStringField(TEXT("socket"), Socket);
		Component->SetStringField(TEXT("source"), Source);
		Component->SetObjectField(TEXT("changed"), Changed);
		return Component;
	}
}

/** Adds SCS components, overrides of inherited Blueprint components and edited native components. */
static void ExportComponents(const UBlueprint* Blueprint, TArray<TSharedPtr<FJsonValue>>& OutComponents, FString& OutMarkdown)
{
	TArray<TSharedPtr<FJsonObject>> Entries;
	if (Blueprint->SimpleConstructionScript)
	{
		for (const USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
		{
			if (!Node || !Node->ComponentClass)
			{
				continue;
			}
			const UObject* Baseline = Node->ComponentClass->GetDefaultObject(false);
			Entries.Add(MakeComponent(Node->GetVariableName().ToString(), Node->ComponentClass, Node->ParentComponentOrVariableName.ToString(),
				Node->AttachToName.ToString(), TEXT("scs"),
				WithEffectiveCameraParameters(Node->ComponentTemplate, FAgentObjectDiff::ChangedProperties(Node->ComponentTemplate, Baseline))));
		}
	}
	if (UInheritableComponentHandler* Handler = const_cast<UBlueprint*>(Blueprint)->GetInheritableComponentHandler(false))
	{
		for (auto It = Handler->CreateRecordIterator(); It; ++It)
		{
			const UActorComponent* Original = It->ComponentKey.GetOriginalTemplate();
			if (It->ComponentTemplate && Original)
			{
				Entries.Add(MakeComponent(It->ComponentKey.GetSCSVariableName().ToString(), Original->GetClass(), FString(), FString(),
					TEXT("inherited override"),
					WithEffectiveCameraParameters(It->ComponentTemplate, FAgentObjectDiff::ChangedProperties(It->ComponentTemplate, Original))));
			}
		}
	}
	// Native components live on the generated class default object; compare them with the parent's.
	const AActor* CDO = Blueprint->GeneratedClass ? Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject(false)) : nullptr;
	const AActor* ParentCDO = Blueprint->ParentClass ? Cast<AActor>(Blueprint->ParentClass->GetDefaultObject(false)) : nullptr;
	if (CDO && ParentCDO)
	{
		TInlineComponentArray<UActorComponent*> Components(CDO);
		for (const UActorComponent* Component : Components)
		{
			const UObject* ParentComponent = Component->HasAnyFlags(RF_DefaultSubObject) ? const_cast<AActor*>(ParentCDO)->GetDefaultSubobjectByName(Component->GetFName()) /* non-const engine getter, read only */ : nullptr;
			if (!ParentComponent || !Component->GetClass()->IsChildOf(ParentComponent->GetClass()))
			{
				continue;
			}
			const TSharedRef<FJsonObject> Changed = WithEffectiveCameraParameters(Component, FAgentObjectDiff::ChangedProperties(Component, ParentComponent));
			if (!Changed->Values.IsEmpty())
			{
				Entries.Add(MakeComponent(Component->GetName(), Component->GetClass(), FString(), FString(), TEXT("native override"), Changed));
			}
		}
	}

	for (const TSharedPtr<FJsonObject>& Entry : Entries)
	{
		OutComponents.Add(MakeShared<FJsonValueObject>(Entry));
		OutMarkdown += FString::Printf(TEXT("- %s (%s, %s) parent=%s socket=%s\n"), *Entry->GetStringField(TEXT("name")),
			*Entry->GetStringField(TEXT("class")), *Entry->GetStringField(TEXT("source")),
			*Entry->GetStringField(TEXT("parent")), *Entry->GetStringField(TEXT("socket")));
		OutMarkdown += ObjectToMarkdown(Entry->GetObjectField(TEXT("changed")), 1);
	}
}

/** Accumulates the output while exporting one blueprint. */
struct FAgentGraphExporter::FContext
{
	TArray<TSharedPtr<FJsonValue>> Graphs;
	TArray<TSharedPtr<FJsonValue>> StateMachines;
	TArray<FAgentDoc> Docs;
	int32 NodeCount = 0;
	int32 GraphCount = 0;

	void AddDoc(const TCHAR* Section, const FString& Title, const FString& Folder, const FString& Body, const FString& Note)
	{
		FAgentDoc& Doc = Docs.AddDefaulted_GetRef();
		Doc.Section = Section;
		Doc.Title = Title;
		Doc.RelPath = FString::Printf(TEXT("%s/%s.md"), *Folder, *AgentExportFiles::SafeName(Title));
		Doc.Body = Body;
		Doc.Note = Note;
	}
};

FString FAgentGraphExporter::GetDefaultOutputDir()
{
	return UAgentExportSettings::GetOutputRoot();
}

void FAgentGraphExporter::AddComments(const UEdGraph* Graph, TArray<TSharedPtr<FJsonValue>>& OutComments)
{
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		if (const UEdGraphNode_Comment* Comment = Cast<UEdGraphNode_Comment>(Node))
		{
			OutComments.Add(Str(Comment->NodeComment));
		}
		else if (Node && !Node->NodeComment.IsEmpty())
		{
			OutComments.Add(Str(FAgentGraphExpression::NodeTitle(Node) + TEXT(": ") + Node->NodeComment));
		}
	}
}

void FAgentGraphExporter::CollectExecTargets(const UEdGraphPin* ExecOut, const FNodeIds& Ids, TArray<FString>& OutTargets, int32 Depth)
{
	if (!ExecOut)
	{
		return;
	}
	for (const UEdGraphPin* Linked : ExecOut->LinkedTo)
	{
		const UEdGraphNode* Target = Linked ? Linked->GetOwningNode() : nullptr;
		if (const UK2Node_Knot* Knot = Cast<UK2Node_Knot>(Target))
		{
			if (Depth < MaxGraphRecursion)
			{
				CollectExecTargets(Knot->GetOutputPin(), Ids, OutTargets, Depth + 1);
			}
		}
		else if (const int32* Id = Target ? Ids.Find(Target) : nullptr)
		{
			OutTargets.Add(FString::Printf(TEXT("n%d"), *Id));
		}
	}
}

TSharedPtr<FJsonObject> FAgentGraphExporter::ExportNode(const UEdGraphNode* Node, int32 Id, const FNodeIds& Ids, FString& OutMarkdownLine)
{
	const FAgentGraphExpression Expression(&Ids);
	const FString Title = FAgentGraphExpression::NodeTitle(Node);

	TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("id"), FString::Printf(TEXT("n%d"), Id));
	Entry->SetStringField(TEXT("title"), Title);
	Entry->SetStringField(TEXT("type"), Node->GetClass()->GetName().Replace(TEXT("K2Node_"), TEXT("")));

	TSharedPtr<FJsonObject> InputObject = MakeShared<FJsonObject>();
	TSharedPtr<FJsonObject> ExecObject = MakeShared<FJsonObject>();
	FString InputText, ExecText;
	for (const UEdGraphPin* Pin : Node->Pins)
	{
		if (!Pin || Pin->bHidden)
		{
			continue;
		}
		if (FAgentGraphExpression::IsExecPin(Pin) && Pin->Direction == EGPD_Output)
		{
			TArray<FString> Targets;
			CollectExecTargets(Pin, Ids, Targets, 0);
			if (!Targets.IsEmpty())
			{
				const FString Joined = FString::Join(Targets, TEXT(","));
				ExecObject->SetStringField(Pin->PinName.ToString(), Joined);
				ExecText += FString::Printf(TEXT(" %s->%s"), *Pin->PinName.ToString(), *Joined);
			}
		}
		else if (Pin->Direction == EGPD_Input && !FAgentGraphExpression::IsNoisePin(Pin))
		{
			const FString Value = Expression.FromInputPin(Pin);
			if (!Value.IsEmpty())
			{
				InputObject->SetStringField(FAgentGraphExpression::PinLabel(Pin), Value);
				InputText += FString::Printf(TEXT(" %s=%s"), *FAgentGraphExpression::PinLabel(Pin), *Value);
			}
		}
	}
	Entry->SetObjectField(TEXT("inputs"), InputObject);
	Entry->SetObjectField(TEXT("exec"), ExecObject);
	OutMarkdownLine = FString::Printf(TEXT("- n%d %s |%s |%s\n"), Id, *Title, *InputText, *ExecText);
	return Entry;
}

TSharedPtr<FJsonObject> FAgentGraphExporter::ExportCodeGraph(const UEdGraph* Graph, const TCHAR* Kind, FContext& Context)
{
	// Statements (nodes with exec pins) get short ids; pure nodes are inlined into expressions.
	FNodeIds Ids;
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		if (Node && !Node->IsA<UEdGraphNode_Comment>() && FAgentGraphExpression::IsStatement(Node))
		{
			Ids.Add(Node, Ids.Num() + 1);
		}
	}

	TArray<TSharedPtr<FJsonValue>> NodeValues;
	FString Body = FString::Printf(TEXT("# %s: %s\n"), Kind, *Graph->GetName());
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		const int32* Id = Node ? Ids.Find(Node) : nullptr;
		if (Id)
		{
			FString Line;
			NodeValues.Add(MakeShared<FJsonValueObject>(ExportNode(Node, *Id, Ids, Line)));
			Body += Line;
		}
	}

	TSharedPtr<FJsonObject> GraphObject = MakeShared<FJsonObject>();
	GraphObject->SetStringField(TEXT("name"), Graph->GetName());
	GraphObject->SetStringField(TEXT("kind"), Kind);
	GraphObject->SetArrayField(TEXT("nodes"), NodeValues);
	TArray<TSharedPtr<FJsonValue>> Comments;
	AddComments(Graph, Comments);
	GraphObject->SetArrayField(TEXT("comments"), Comments);
	for (const TSharedPtr<FJsonValue>& Comment : Comments)
	{
		Body += FString::Printf(TEXT("- comment: %s\n"), *Comment->AsString().Replace(TEXT("\n"), TEXT(" ")));
	}
	Context.AddDoc(TEXT("Graphs"), Graph->GetName(), TEXT("graphs"), Body, FString::Printf(TEXT("%s, %d nodes"), Kind, NodeValues.Num()));
	Context.NodeCount += NodeValues.Num();
	++Context.GraphCount;
	return GraphObject;
}

TSharedPtr<FJsonObject> FAgentGraphExporter::ExportAnimGraph(const UEdGraph* Graph, FContext& Context)
{
	const FAgentGraphExpression Expression;
	FString Result;
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		if (const UAnimGraphNode_Root* Root = Cast<UAnimGraphNode_Root>(Node))
		{
			for (const UEdGraphPin* Pin : Root->Pins)
			{
				if (Pin && Pin->Direction == EGPD_Input && !Pin->bHidden)
				{
					Result = Expression.FromInputPin(Pin);
					break;
				}
			}
		}
	}
	// Cached poses are named sub trees referenced elsewhere by "Use cached pose"; list their sources once.
	TArray<TSharedPtr<FJsonValue>> CachedPoses;
	FString CachedMarkdown;
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		const UAnimGraphNode_SaveCachedPose* Save = Cast<UAnimGraphNode_SaveCachedPose>(Node);
		if (!Save)
		{
			continue;
		}
		FString Source;
		for (const UEdGraphPin* Pin : Save->Pins)
		{
			if (Pin && Pin->Direction == EGPD_Input && !Pin->bHidden)
			{
				Source = Expression.FromInputPin(Pin);
				break;
			}
		}
		TSharedPtr<FJsonObject> Cached = MakeShared<FJsonObject>();
		Cached->SetStringField(TEXT("name"), Save->CacheName);
		Cached->SetStringField(TEXT("source"), Source);
		CachedPoses.Add(MakeShared<FJsonValueObject>(Cached));
		CachedMarkdown += FString::Printf(TEXT("- '%s' = %s\n"), *Save->CacheName, *Source);
	}

	TSharedPtr<FJsonObject> GraphObject = MakeShared<FJsonObject>();
	GraphObject->SetStringField(TEXT("name"), Graph->GetName());
	GraphObject->SetStringField(TEXT("kind"), TEXT("AnimGraph"));
	GraphObject->SetStringField(TEXT("output"), Result);
	GraphObject->SetArrayField(TEXT("cachedPoses"), CachedPoses);
	TArray<TSharedPtr<FJsonValue>> Comments;
	AddComments(Graph, Comments);
	GraphObject->SetArrayField(TEXT("comments"), Comments);
	FString Body = FString::Printf(TEXT("# AnimGraph: %s\nOutput pose = %s\n"), *Graph->GetName(), *Result);
	if (!CachedMarkdown.IsEmpty())
	{
		Body += TEXT("## Cached poses\n") + CachedMarkdown;
	}
	for (const TSharedPtr<FJsonValue>& Comment : Comments)
	{
		Body += FString::Printf(TEXT("- comment: %s\n"), *Comment->AsString().Replace(TEXT("\n"), TEXT(" ")));
	}
	Context.AddDoc(TEXT("Graphs"), Graph->GetName(), TEXT("graphs"), Body, FString::Printf(TEXT("AnimGraph, %d nodes"), Graph->Nodes.Num()));
	Context.NodeCount += Graph->Nodes.Num();
	++Context.GraphCount;
	return GraphObject;
}

FString FAgentGraphExporter::DescribeStatePose(const UEdGraph* BoundGraph, TArray<FString>& OutPlays)
{
	if (!BoundGraph)
	{
		return FString();
	}
	for (const UEdGraphNode* Node : BoundGraph->Nodes)
	{
		if (const UAnimGraphNode_AssetPlayerBase* Player = Cast<UAnimGraphNode_AssetPlayerBase>(Node))
		{
			if (const UAnimationAsset* Asset = Player->GetAnimationAsset())
			{
				OutPlays.AddUnique(Asset->GetName());
			}
		}
	}
	const FAgentGraphExpression Expression;
	if (const UAnimationStateGraph* StateGraph = Cast<UAnimationStateGraph>(BoundGraph))
	{
		if (UAnimGraphNode_StateResult* ResultNode = const_cast<UAnimationStateGraph*>(StateGraph)->GetResultNode() /* non-const engine getter, read only */)
		{
			for (const UEdGraphPin* Pin : ResultNode->Pins)
			{
				if (Pin && Pin->Direction == EGPD_Input && !Pin->bHidden)
				{
					return Expression.FromInputPin(Pin);
				}
			}
		}
	}
	return FString();
}

FString FAgentGraphExporter::DescribeTransition(const UAnimStateTransitionNode* Transition)
{
	if (Transition->bAutomaticRuleBasedOnSequencePlayerInState)
	{
		return TEXT("auto: time remaining");
	}
	const FString SharedSuffix = (Transition->bSharedRules && !Transition->SharedRulesName.IsEmpty())
		? FString::Printf(TEXT(" [shared rules: %s]"), *Transition->SharedRulesName) : FString();
	const UAnimationTransitionGraph* Graph = Cast<UAnimationTransitionGraph>(Transition->BoundGraph);
	if (!Graph)
	{
		return TEXT("?");
	}
	// const_cast: GetResultNode() is a non-const engine getter that only reads.
	UAnimGraphNode_TransitionResult* ResultNode = const_cast<UAnimationTransitionGraph*>(Graph)->GetResultNode();
	const UEdGraphPin* CanEnter = ResultNode ? ResultNode->FindPin(TEXT("bCanEnterTransition")) : nullptr;
	if (!CanEnter)
	{
		return TEXT("?");
	}
	const FString Condition = FAgentGraphExpression().FromInputPin(CanEnter);
	return (Condition.IsEmpty() ? FString(TEXT("false")) : Condition) + SharedSuffix;
}

TSharedPtr<FJsonObject> FAgentGraphExporter::ExportStateMachine(UAnimGraphNode_StateMachineBase* Machine, FContext& Context)
{
	const UAnimationStateMachineGraph* Graph = Machine->EditorStateMachineGraph;
	TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
	const FString MachineName = Machine->GetStateMachineName();
	Object->SetStringField(TEXT("name"), MachineName);
	if (!Graph)
	{
		return Object;
	}

	TMap<const UEdGraphNode*, int32> StateIndex;
	TArray<const UAnimStateNodeBase*> States;
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		if (const UAnimStateNodeBase* State = Cast<UAnimStateNodeBase>(Node))
		{
			if (!Node->IsA<UAnimStateTransitionNode>())
			{
				StateIndex.Add(Node, States.Num());
				States.Add(State);
			}
		}
	}

	FString EntryName;
	if (Graph->EntryNode)
	{
		if (const UAnimStateNodeBase* First = Cast<UAnimStateNodeBase>(Graph->EntryNode->GetOutputNode()))
		{
			EntryName = First->GetStateName();
		}
	}
	Object->SetStringField(TEXT("entry"), EntryName);

	FString Markdown = FString::Printf(TEXT("# StateMachine: %s (entry: %s)\n"), *MachineName, *EntryName);
	FString Mermaid = TEXT("## Diagram\n```mermaid\nstateDiagram-v2\n");
	for (int32 Index = 0; Index < States.Num(); ++Index)
	{
		Mermaid += FString::Printf(TEXT("    state \"%s\" as %s\n"), *MermaidLabel(States[Index]->GetStateName()), *MermaidId(Index));
	}
	if (const int32* EntryIndex = Graph->EntryNode ? StateIndex.Find(Graph->EntryNode->GetOutputNode()) : nullptr)
	{
		Mermaid += FString::Printf(TEXT("    [*] --> %s\n"), *MermaidId(*EntryIndex));
	}

	TArray<TSharedPtr<FJsonValue>> StateValues;
	for (const UAnimStateNodeBase* State : States)
	{
		TSharedPtr<FJsonObject> StateObject = MakeShared<FJsonObject>();
		StateObject->SetStringField(TEXT("name"), State->GetStateName());
		TArray<FString> Plays;
		const FString Pose = DescribeStatePose(State->GetBoundGraph(), Plays);
		StateObject->SetStringField(TEXT("type"), State->IsA<UAnimStateConduitNode>() ? TEXT("Conduit") : TEXT("State"));
		TArray<TSharedPtr<FJsonValue>> PlayValues;
		for (const FString& Play : Plays)
		{
			PlayValues.Add(Str(Play));
		}
		StateObject->SetArrayField(TEXT("plays"), PlayValues);
		StateObject->SetStringField(TEXT("notes"), Pose);
		StateValues.Add(MakeShared<FJsonValueObject>(StateObject));
		Markdown += FString::Printf(TEXT("- State %s: plays [%s] pose = %s\n"), *State->GetStateName(), *FString::Join(Plays, TEXT(", ")), *Pose);
	}
	Object->SetArrayField(TEXT("states"), StateValues);

	TArray<TSharedPtr<FJsonValue>> TransitionValues;
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		const UAnimStateTransitionNode* Transition = Cast<UAnimStateTransitionNode>(Node);
		if (!Transition)
		{
			continue;
		}
		const UAnimStateNodeBase* From = Transition->GetPreviousState();
		const UAnimStateNodeBase* To = Transition->GetNextState();
		if (!From || !To)
		{
			continue;
		}
		const FString Condition = DescribeTransition(Transition);
		TSharedPtr<FJsonObject> TransitionObject = MakeShared<FJsonObject>();
		TransitionObject->SetStringField(TEXT("from"), From->GetStateName());
		TransitionObject->SetStringField(TEXT("to"), To->GetStateName());
		TransitionObject->SetStringField(TEXT("condition"), Condition);
		TransitionObject->SetNumberField(TEXT("priority"), Transition->PriorityOrder);
		TransitionObject->SetNumberField(TEXT("blendTime"), Transition->CrossfadeDuration);
		const FString Blend = AgentAnimNodeSettings::DescribeTransitionBlend(Transition);
		TransitionObject->SetStringField(TEXT("blend"), Blend);
		TransitionValues.Add(MakeShared<FJsonValueObject>(TransitionObject));

		Markdown += FString::Printf(TEXT("- %s -> %s when %s (priority %d; %s)\n"),
			*From->GetStateName(), *To->GetStateName(), *Condition, Transition->PriorityOrder, *Blend);
		const int32* FromIndex = StateIndex.Find(From);
		const int32* ToIndex = StateIndex.Find(To);
		if (FromIndex && ToIndex)
		{
			Mermaid += FString::Printf(TEXT("    %s --> %s: %s\n"), *MermaidId(*FromIndex), *MermaidId(*ToIndex), *MermaidLabel(Condition));
		}
	}
	Object->SetArrayField(TEXT("transitions"), TransitionValues);
	Context.AddDoc(TEXT("State machines"), MachineName, TEXT("statemachines"), Markdown + Mermaid + TEXT("```\n"),
		FString::Printf(TEXT("%d states, %d transitions"), States.Num(), TransitionValues.Num()));
	return Object;
}

void FAgentGraphExporter::ExportAllGraphs(const UBlueprint* Blueprint, FContext& Context)
{
	// Control Rig and other RigVM Blueprints keep their logic in URigVMGraph models, not in UEdGraph K2 nodes.
	if (const URigVMBlueprint* RigBlueprint = Cast<URigVMBlueprint>(Blueprint))
	{
		Context.NodeCount += FAgentRigVMExporter::Export(RigBlueprint, Context.Graphs, Context.Docs);
		Context.GraphCount += Context.Graphs.Num();
		return;
	}
	TSet<const UEdGraph*> Ubergraphs(TArray<const UEdGraph*>(Blueprint->UbergraphPages));
	TSet<const UEdGraph*> Macros(TArray<const UEdGraph*>(Blueprint->MacroGraphs));
	TSet<const UEdGraph*> Functions(TArray<const UEdGraph*>(Blueprint->FunctionGraphs));
	TSet<const UEdGraph*> InterfaceGraphs;
	for (const FBPInterfaceDescription& Interface : Blueprint->ImplementedInterfaces)
	{
		for (const UEdGraph* Graph : Interface.Graphs)
		{
			InterfaceGraphs.Add(Graph);
		}
	}

	TArray<UEdGraph*> AllGraphs;
	Blueprint->GetAllGraphs(AllGraphs);
	TArray<UAnimGraphNode_StateMachineBase*> Machines;
	for (const UEdGraph* Graph : AllGraphs)
	{
		if (!Graph)
		{
			continue;
		}
		// Each machine node lives in exactly one graph, so scanning every graph never double counts.
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (UAnimGraphNode_StateMachineBase* Machine = Cast<UAnimGraphNode_StateMachineBase>(Node))
			{
				Machines.Add(Machine);
			}
		}
		// State machine internals are exported through their owning node, not as standalone graphs.
		if (Graph->IsA<UAnimationStateMachineGraph>() || Graph->IsA<UAnimationStateGraph>() || Graph->IsA<UAnimationTransitionGraph>())
		{
			continue;
		}
		if (Graph->IsA<UAnimationGraph>())
		{
			Context.Graphs.Add(MakeShared<FJsonValueObject>(ExportAnimGraph(Graph, Context)));
			continue;
		}
		const TCHAR* Kind = Ubergraphs.Contains(Graph) ? TEXT("EventGraph")
			: Macros.Contains(Graph) ? TEXT("Macro")
			: Functions.Contains(Graph) ? TEXT("Function")
			: InterfaceGraphs.Contains(Graph) ? TEXT("Interface")
			: TEXT("Collapsed");
		Context.Graphs.Add(MakeShared<FJsonValueObject>(ExportCodeGraph(Graph, Kind, Context)));
	}

	for (UAnimGraphNode_StateMachineBase* Machine : Machines)
	{
		Context.StateMachines.Add(MakeShared<FJsonValueObject>(ExportStateMachine(Machine, Context)));
	}
}

FString FAgentGraphExporter::Export(UBlueprint* Blueprint, const FString& OutputDir)
{
	if (!Blueprint)
	{
		return FString();
	}
	FContext Context;
	FAgentAssetExport Result;
	Result.Name = Blueprint->GetName();
	Result.PackagePath = Blueprint->GetOutermost()->GetName();
	Result.ClassName = Blueprint->GetClass()->GetName();
	const FString ParentName = Blueprint->ParentClass ? Blueprint->ParentClass->GetName() : FString(TEXT("-"));
	Result.Header = FString::Printf(TEXT("Path: %s · Class: %s · Parent: %s%s"), *Result.PackagePath, *Result.ClassName, *ParentName,
		Blueprint->Status == BS_Error ? TEXT(" · COMPILE ERRORS") : TEXT(""));

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("asset"), Result.Name);
	Root->SetStringField(TEXT("path"), Result.PackagePath);
	Root->SetStringField(TEXT("class"), Result.ClassName);
	Root->SetStringField(TEXT("parent"), Blueprint->ParentClass ? Blueprint->ParentClass->GetName() : FString());

	TArray<TSharedPtr<FJsonValue>> Variables;
	FString Summary;
	if (!Blueprint->NewVariables.IsEmpty())
	{
		Summary += TEXT("## Variables\n");
	}
	for (const FBPVariableDescription& Variable : Blueprint->NewVariables)
	{
		TSharedPtr<FJsonObject> VariableObject = MakeShared<FJsonObject>();
		VariableObject->SetStringField(TEXT("name"), Variable.VarName.ToString());
		const TSharedPtr<FJsonValue> Default = VariableDefault(Blueprint, Variable);
		VariableObject->SetStringField(TEXT("type"), PinTypeToString(Variable.VarType));
		VariableObject->SetField(TEXT("default"), Default);
		Variables.Add(MakeShared<FJsonValueObject>(VariableObject));
		FAgentObjectDiff::RenderMarkdown(Summary, FString::Printf(TEXT("%s: %s"), *Variable.VarName.ToString(), *PinTypeToString(Variable.VarType)), Default, 0);
	}
	Root->SetArrayField(TEXT("variables"), Variables);

	// Class defaults changed relative to the parent class, and components.
	const UObject* CDO = Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject(false) : nullptr;
	const UObject* ParentCDO = Blueprint->ParentClass ? Blueprint->ParentClass->GetDefaultObject(false) : nullptr;
	const TSharedRef<FJsonObject> ClassDefaults = FAgentObjectDiff::ChangedProperties(CDO, ParentCDO);
	Root->SetObjectField(TEXT("classDefaults"), ClassDefaults);
	if (!ClassDefaults->Values.IsEmpty())
	{
		Summary += TEXT("## Class defaults (changed from parent)\n") + ObjectToMarkdown(ClassDefaults, 0);
	}

	TArray<TSharedPtr<FJsonValue>> Components;
	FString ComponentsMarkdown;
	ExportComponents(Blueprint, Components, ComponentsMarkdown);
	Root->SetArrayField(TEXT("components"), Components);
	if (!ComponentsMarkdown.IsEmpty())
	{
		Summary += TEXT("## Components\n") + ComponentsMarkdown;
	}

	ExportAllGraphs(Blueprint, Context);
	Root->SetArrayField(TEXT("graphs"), Context.Graphs);
	Root->SetArrayField(TEXT("stateMachines"), Context.StateMachines);

	Result.SummaryBody = Summary;
	Result.Docs = Context.Docs;
	Result.Json = Root;
	Result.Stats = FString::Printf(TEXT("vars %d, graphs %d, nodes %d"), Blueprint->NewVariables.Num(), Context.GraphCount, Context.NodeCount);
	return AgentExportFiles::Write(Blueprint, Result, OutputDir);
}
