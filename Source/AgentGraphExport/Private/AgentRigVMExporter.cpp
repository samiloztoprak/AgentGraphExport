// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentRigVMExporter.h"

#include "AgentExportFiles.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "RigVMBlueprintLegacy.h"
#include "RigVMModel/Nodes/RigVMAggregateNode.h"
#include "RigVMModel/Nodes/RigVMCollapseNode.h"
#include "RigVMModel/Nodes/RigVMCommentNode.h"
#include "RigVMModel/Nodes/RigVMFunctionEntryNode.h"
#include "RigVMModel/Nodes/RigVMFunctionReferenceNode.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "RigVMModel/Nodes/RigVMRerouteNode.h"
#include "RigVMModel/Nodes/RigVMVariableNode.h"
#include "RigVMModel/RigVMFunctionLibrary.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/RigVMLink.h"
#include "RigVMModel/RigVMNode.h"
#include "RigVMModel/RigVMPin.h"

namespace
{
	/** Safety net against data cycles only; reaching it is marked with "<max depth>". */
	constexpr int32 RigExprMaxDepth = 128;
	constexpr int32 RigMaxStatements = 4000;
	/** Repeated pure sub-expressions longer than this are hoisted into named temporaries. */
	constexpr int32 RigHoistMinLength = 80;

	FString RigClamp(const FString& Text)
	{
		// Expressions are never cut: exports stay complete so that they remain readable in git history.
		return Text;
	}

	/** "0.500000" -> "0.5", "1.000000" -> "1": engine default value strings are noisy. */
	FString RigTidyNumbers(const FString& In)
	{
		FString Out;
		const int32 Num = In.Len();
		int32 Index = 0;
		while (Index < Num)
		{
			const TCHAR Char = In[Index];
			const bool bAfterIdentifier = Index > 0 && (FChar::IsAlnum(In[Index - 1]) || In[Index - 1] == TEXT('_'));
			const bool bStartsNumber = FChar::IsDigit(Char) || (Char == TEXT('-') && Index + 1 < Num && FChar::IsDigit(In[Index + 1]));
			if (bAfterIdentifier || !bStartsNumber)
			{
				Out.AppendChar(Char);
				++Index;
				continue;
			}
			int32 End = Index + (Char == TEXT('-') ? 1 : 0);
			while (End < Num && FChar::IsDigit(In[End]))
			{
				++End;
			}
			Out += In.Mid(Index, End - Index);
			if (End + 1 < Num && In[End] == TEXT('.') && FChar::IsDigit(In[End + 1]))
			{
				int32 FractionEnd = End + 1;
				while (FractionEnd < Num && FChar::IsDigit(In[FractionEnd]))
				{
					++FractionEnd;
				}
				FString Fraction = In.Mid(End + 1, FractionEnd - End - 1);
				while (Fraction.EndsWith(TEXT("0")))
				{
					Fraction.LeftChopInline(1);
				}
				Out += Fraction.IsEmpty() ? FString() : TEXT(".") + Fraction;
				End = FractionEnd;
			}
			Index = End;
		}
		return Out;
	}

	FString RigSingleLine(FString Text)
	{
		Text.ReplaceInline(TEXT("\r"), TEXT(" "));
		Text.ReplaceInline(TEXT("\n"), TEXT(" "));
		return Text.TrimStartAndEnd();
	}

	bool RigIsExecPin(const URigVMPin* Pin)
	{
		return Pin && Pin->IsExecuteContext();
	}

	bool RigIsInputDirection(const URigVMPin* Pin)
	{
		return Pin->GetDirection() == ERigVMPinDirection::Input || Pin->GetDirection() == ERigVMPinDirection::IO;
	}

	bool RigIsOutputDirection(const URigVMPin* Pin)
	{
		return Pin->GetDirection() == ERigVMPinDirection::Output || Pin->GetDirection() == ERigVMPinDirection::IO;
	}

	/** True for nodes that are listed as numbered statements (they have execute pins). */
	bool RigIsStatement(const URigVMNode* Node)
	{
		if (!Node || Node->IsInjected() || Node->IsA<URigVMCommentNode>() || Node->IsA<URigVMRerouteNode>())
		{
			return false;
		}
		for (const URigVMPin* Pin : Node->GetPins())
		{
			if (RigIsExecPin(Pin))
			{
				return true;
			}
		}
		return false;
	}

	int32 RigCountDataOutputs(const URigVMNode* Node)
	{
		int32 Count = 0;
		for (const URigVMPin* Pin : Node->GetPins())
		{
			Count += (!RigIsExecPin(Pin) && Pin->GetDirection() == ERigVMPinDirection::Output) ? 1 : 0;
		}
		return Count;
	}

	FString RigPinName(const URigVMPin* Pin)
	{
		const FName Display = Pin->GetDisplayName();
		return Display.IsNone() ? Pin->GetName() : Display.ToString();
	}

	enum class ERigGraphKind : uint8 { RigGraph, Function, Collapsed };

	ERigGraphKind RigKindOf(const URigVMGraph* Graph)
	{
		const URigVMLibraryNode* Owner = Cast<URigVMLibraryNode>(Graph->GetOuter());
		if (!Owner)
		{
			return ERigGraphKind::RigGraph;
		}
		return Owner->GetOuter() && Owner->GetOuter()->IsA<URigVMFunctionLibrary>() ? ERigGraphKind::Function : ERigGraphKind::Collapsed;
	}

	const TCHAR* RigKindName(ERigGraphKind Kind)
	{
		switch (Kind)
		{
		case ERigGraphKind::Function:  return TEXT("Function");
		case ERigGraphKind::Collapsed: return TEXT("Collapsed");
		default:                       return TEXT("RigGraph");
		}
	}

	/** Stable readable name used both as graph title and as the target of "[graph: ...]" references. */
	FString RigGraphLabel(const URigVMGraph* Graph)
	{
		if (const URigVMLibraryNode* Owner = Cast<URigVMLibraryNode>(Graph->GetOuter()))
		{
			if (RigKindOf(Graph) == ERigGraphKind::Function)
			{
				return Owner->GetName();
			}
			FString Path = Graph->GetNodePath();
			Path.RemoveFromEnd(TEXT("::"));
			return Path;
		}
		return Graph->GetName();
	}

	/** Resolves linked data sources recursively into one readable expression. */
	class FRigExpression
	{
	public:
		explicit FRigExpression(const TMap<const URigVMNode*, int32>& InIds, const TSet<const URigVMPin*>* InHoist = nullptr)
			: Ids(InIds), Hoist(InHoist) {}

		/** Pure output pins that were reached at least twice and whose expression is long: hoisting candidates. */
		TSet<const URigVMPin*> FindHoistCandidates() const
		{
			TSet<const URigVMPin*> Result;
			for (const TPair<const URigVMPin*, int32>& Hit : Hits)
			{
				const FString* Text = Memo.Find(Hit.Key);
				if (Hit.Value >= 2 && Text && Text->Len() > RigHoistMinLength)
				{
					Result.Add(Hit.Key);
				}
			}
			return Result;
		}

		/** Temporaries defined since the last call, in definition order (inner before outer). */
		TArray<TPair<FString, FString>> TakePendingTemps() const
		{
			return MoveTemp(Pending);
		}

		FString FromInput(const URigVMPin* Pin, int32 Depth = 0) const
		{
			if (!Pin)
			{
				return TEXT("?");
			}
			if (Depth > RigExprMaxDepth)
			{
				return TEXT("<max depth>");
			}
			TArray<FString> Sources;
			for (const URigVMPin* Source : Pin->GetLinkedSourcePins())
			{
				Sources.Add(FromOutput(Source, Depth + 1));
			}
			if (!Sources.IsEmpty())
			{
				return RigClamp(FString::Join(Sources, TEXT(" | ")));
			}
			if (Pin->IsBoundToVariable())
			{
				return Pin->GetBoundVariablePath();
			}
			if (!Pin->GetSubPins().IsEmpty() && Pin->IsLinked(true))
			{
				return RigClamp(ComposeFromSubPins(Pin, Depth));
			}
			return RigTidyNumbers(Pin->GetDefaultValue());
		}

		/** "Name=expr, ..." for every plain data input of the node; empty values are skipped. */
		FString Arguments(const URigVMNode* Node, int32 Depth, bool bNamed) const
		{
			TArray<FString> Args;
			for (const URigVMPin* Pin : Node->GetPins())
			{
				if (RigIsExecPin(Pin) || !RigIsInputDirection(Pin))
				{
					continue;
				}
				const FString Value = FromInput(Pin, Depth);
				if (!Value.IsEmpty())
				{
					Args.Add(bNamed ? FString::Printf(TEXT("%s=%s"), *RigPinName(Pin), *Value) : Value);
				}
			}
			return FString::Join(Args, TEXT(", "));
		}

		FString FromOutput(const URigVMPin* Pin, int32 Depth) const
		{
			if (!Pin || !Pin->GetNode())
			{
				return TEXT("?");
			}
			if (Depth > RigExprMaxDepth)
			{
				return TEXT("<max depth>");
			}
			const URigVMPin* Root = Pin->GetRootPin();
			if (Root && Root != Pin)
			{
				// Split struct output: the value of the whole struct plus the component, e.g. "Break(...).Z".
				return RigClamp(FromOutput(Root, Depth + 1) + TEXT(".") + Pin->GetSubPinPath(Root, false));
			}
			++Hits.FindOrAdd(Pin);
			if (const FString* Cached = Hoist ? TempNames.Find(Pin) : nullptr)
			{
				return *Cached;
			}
			if (const FString* Cached = Memo.Find(Pin))
			{
				return *Cached;
			}
			FString Result = RigClamp(BuildFromOutput(Pin, Depth));
			if (Hoist && Hoist->Contains(Pin))
			{
				const FString Name = FString::Printf(TEXT("t%d"), TempNames.Num() + 1);
				TempNames.Add(Pin, Name);
				Pending.Emplace(Name, Result);
				Result = Name;
			}
			Memo.Add(Pin, Result);
			return Result;
		}

	private:
		FString ComposeFromSubPins(const URigVMPin* Pin, int32 Depth) const
		{
			TArray<FString> Parts;
			for (const URigVMPin* SubPin : Pin->GetSubPins())
			{
				Parts.Add(FString::Printf(TEXT("%s=%s"), *SubPin->GetName(), *FromInput(SubPin, Depth + 1)));
			}
			return TEXT("(") + FString::Join(Parts, TEXT(", ")) + TEXT(")");
		}

		FString BuildFromOutput(const URigVMPin* Pin, int32 Depth) const
		{
			const URigVMNode* Node = Pin->GetNode();
			if (const int32* Id = Ids.Find(Node))
			{
				const FString Ref = FString::Printf(TEXT("n%d"), *Id);
				return RigCountDataOutputs(Node) > 1 ? Ref + TEXT(".") + RigPinName(Pin) : Ref;
			}
			if (const URigVMVariableNode* Variable = Cast<URigVMVariableNode>(Node))
			{
				return Variable->GetVariableName().ToString();
			}
			if (Node->IsA<URigVMRerouteNode>())
			{
				return FromInput(Node->FindPin(TEXT("Value")), Depth + 1);
			}
			if (Node->IsA<URigVMFunctionEntryNode>())
			{
				return RigPinName(Pin);
			}
			// Pure node: positional for the common one or two input math nodes, named otherwise.
			const FString Title = RigSingleLine(Node->GetNodeTitle());
			int32 InputCount = 0;
			for (const URigVMPin* Input : Node->GetPins())
			{
				InputCount += (!RigIsExecPin(Input) && RigIsInputDirection(Input)) ? 1 : 0;
			}
			const FString Result = FString::Printf(TEXT("%s(%s)"), *Title, *Arguments(Node, Depth + 1, InputCount > 2));
			return RigCountDataOutputs(Node) > 1 ? Result + TEXT(".") + RigPinName(Pin) : Result;
		}

		const TMap<const URigVMNode*, int32>& Ids;
		const TSet<const URigVMPin*>* Hoist;
		mutable TMap<const URigVMPin*, FString> Memo;
		mutable TMap<const URigVMPin*, int32> Hits;
		mutable TMap<const URigVMPin*, FString> TempNames;
		mutable TArray<TPair<FString, FString>> Pending;
	};

	/** One graph: finds the statements, numbers them in execution order and writes JSON and Markdown. */
	class FRigGraphWriter
	{
	public:
		explicit FRigGraphWriter(const URigVMGraph* InGraph) : Graph(InGraph) {}

		TSharedPtr<FJsonObject> Write(FString& OutMarkdown)
		{
			BuildExecLinks();
			CollectExecutionOrder();

			// Pass 1 only counts how often pure sub-expressions are reached; pass 2 writes with temporaries.
			const FRigExpression Counting(Ids);
			for (const FRootGroup& Group : Groups)
			{
				for (const URigVMNode* Node : Group.Nodes)
				{
					Counting.Arguments(Node, 0, true);
				}
			}
			const TSet<const URigVMPin*> Hoist = Counting.FindHoistCandidates();
			const FRigExpression Expression(Ids, &Hoist);

			TArray<TSharedPtr<FJsonValue>> NodeValues;
			const ERigGraphKind Kind = RigKindOf(Graph);
			OutMarkdown += FString::Printf(TEXT("# %s: %s\n"), RigKindName(Kind), *RigGraphLabel(Graph));
			for (const FRootGroup& Group : Groups)
			{
				const URigVMNode* Head = Group.Nodes[0];
				const TCHAR* Suffix = Head->IsEvent() ? TEXT("") : (HasIncomingExec(Head) ? TEXT(" (continues from another branch)") : TEXT(" (no incoming exec)"));
				OutMarkdown += FString::Printf(TEXT("## %s%s\n"), *RigSingleLine(Head->GetNodeTitle()), Suffix);
				for (const URigVMNode* Node : Group.Nodes)
				{
					FString Line;
					NodeValues.Add(MakeShared<FJsonValueObject>(WriteNode(Node, Expression, Node == Group.Nodes[0], Line)));
					OutMarkdown += Line;
					++EmittedCount;
				}
			}

			TSharedPtr<FJsonObject> GraphObject = MakeShared<FJsonObject>();
			GraphObject->SetStringField(TEXT("name"), RigGraphLabel(Graph));
			GraphObject->SetStringField(TEXT("kind"), RigKindName(Kind));
			GraphObject->SetArrayField(TEXT("nodes"), NodeValues);
			GraphObject->SetArrayField(TEXT("comments"), CollectComments());
			return GraphObject;
		}

		/** Exec output pins that have links but no resolved target: lists their raw links, to spot lost logic. */
		FString UnresolvedText() const
		{
			FString Text;
			for (const URigVMNode* Node : Graph->GetNodes())
			{
				if (!Node || !Ids.Contains(Node))
				{
					continue;
				}
				for (const URigVMPin* Pin : Node->GetPins())
				{
					if (!RigIsExecPin(Pin) || !RigIsOutputDirection(Pin) || Pin->GetLinks().IsEmpty())
					{
						continue;
					}
					TArray<const URigVMNode*> Resolved;
					CollectExecTargets(Pin, Resolved);
					if (!Resolved.IsEmpty())
					{
						continue;
					}
					for (const URigVMLink* Link : Pin->GetLinks())
					{
						Text += FString::Printf(TEXT("- %s n%d.%s unresolved link %s\n"), *RigGraphLabel(Graph), Ids.FindChecked(Node), *Pin->GetName(),
							Link ? *Link->GetPinPathRepresentation() : TEXT("null"));
					}
				}
			}
			return Text;
		}

		int32 GetEmittedCount() const { return EmittedCount; }

	private:
		struct FRootGroup
		{
			TArray<const URigVMNode*> Nodes;
		};

		/** Node owning the pin a link end points to; resolved by pointer first, then by the stored pin path. */
		const URigVMNode* LinkEndNode(const URigVMPin* EndPin, const FString& EndPath) const
		{
			if (EndPin && EndPin->GetNode())
			{
				return EndPin->GetNode();
			}
			FString NodeName, Rest;
			if (!URigVMPin::SplitPinPathAtStart(EndPath, NodeName, Rest))
			{
				NodeName = EndPath;
			}
			return Graph->FindNodeByName(*NodeName);
		}

		/**
		 * Exec links are read from the graph link list (by pin pointer and by pin path) as well as from the pins,
		 * so neither source can hide a link. Aggregate nodes such as Sequence expose A, B, C... as outer pins whose
		 * links are only reliably matched by path.
		 */
		void BuildExecLinks()
		{
			for (const URigVMLink* Link : Graph->GetLinks())
			{
				if (!Link)
				{
					continue;
				}
				const URigVMPin* Source = Link->GetSourcePin();
				const URigVMPin* Target = Link->GetTargetPin();
				if (!RigIsExecPin(Source) && !RigIsExecPin(Target))
				{
					continue;
				}
				const URigVMNode* TargetNode = LinkEndNode(Target, Link->GetTargetPinPath());
				if (!TargetNode)
				{
					continue;
				}
				ExecTargetsByPath.FindOrAdd(Link->GetSourcePinPath()).AddUnique(TargetNode);
				HasIncoming.Add(TargetNode);
				if (Source)
				{
					ExecTargets.FindOrAdd(Source).AddUnique(TargetNode);
				}
			}
		}

		bool HasIncomingExec(const URigVMNode* Node) const
		{
			if (HasIncoming.Contains(Node))
			{
				return true;
			}
			for (const URigVMPin* Pin : Node->GetPins())
			{
				if (RigIsExecPin(Pin) && RigIsInputDirection(Pin) && !Pin->GetLinkedSourcePins().IsEmpty())
				{
					return true;
				}
			}
			return false;
		}

		void CollectExecTargets(const URigVMPin* ExecOut, TArray<const URigVMNode*>& OutTargets) const
		{
			if (const TArray<const URigVMNode*>* Linked = ExecTargets.Find(ExecOut))
			{
				for (const URigVMNode* Node : *Linked)
				{
					OutTargets.AddUnique(Node);
				}
			}
			if (const TArray<const URigVMNode*>* Linked = ExecTargetsByPath.Find(ExecOut->GetPinPath()))
			{
				for (const URigVMNode* Node : *Linked)
				{
					OutTargets.AddUnique(Node);
				}
			}
			for (const URigVMPin* Target : ExecOut->GetLinkedTargetPins())
			{
				if (const URigVMNode* Node = Target ? Target->GetNode() : nullptr)
				{
					OutTargets.AddUnique(Node);
				}
			}
			CollectFromPinLinks(ExecOut, OutTargets);
		}

		/** Walks the links stored on the pin itself; an outgoing link is one that does not end at this pin. */
		void CollectFromPinLinks(const URigVMPin* ExecOut, TArray<const URigVMNode*>& OutTargets) const
		{
			const FString OutPath = ExecOut->GetPinPath();
			for (const URigVMLink* Link : ExecOut->GetLinks())
			{
				const URigVMPin* Target = Link ? Link->GetTargetPin() : nullptr;
				if (!Target || Target == ExecOut || !Target->GetNode())
				{
					continue;
				}
				const bool bFromThisPin = Link->GetSourcePin() == ExecOut || Link->GetSourcePinPath() == OutPath;
				if (bFromThisPin || Target->GetNode() != ExecOut->GetNode())
				{
					OutTargets.AddUnique(Target->GetNode());
				}
			}
		}

		void CollectExecutionOrder()
		{
			TArray<const URigVMNode*> Roots;
			for (const URigVMNode* Node : Graph->GetNodes())
			{
				if (RigIsStatement(Node) && (Node->IsEvent() || !HasIncomingExec(Node)))
				{
					Roots.Add(Node);
				}
			}
			// Events first, then entry nodes and dangling statements, each keeping graph order.
			Roots.StableSort([](const URigVMNode& A, const URigVMNode& B) { return A.IsEvent() && !B.IsEvent(); });
			for (const URigVMNode* Root : Roots)
			{
				if (!Ids.Contains(Root))
				{
					FRootGroup& Group = Groups.AddDefaulted_GetRef();
					Visit(Root, Group);
				}
			}
			// Statements nothing above reached (e.g. cycles) are still listed, so no logic is ever dropped.
			for (const URigVMNode* Node : Graph->GetNodes())
			{
				if (RigIsStatement(Node) && !Ids.Contains(Node))
				{
					Visit(Node, Groups.AddDefaulted_GetRef());
				}
			}
		}

		void Visit(const URigVMNode* Node, FRootGroup& Group)
		{
			if (Ids.Contains(Node) || Ids.Num() >= RigMaxStatements || !RigIsStatement(Node))
			{
				return;
			}
			Ids.Add(Node, Ids.Num() + 1);
			Group.Nodes.Add(Node);
			for (const URigVMPin* Pin : Node->GetPins())
			{
				if (RigIsExecPin(Pin) && RigIsOutputDirection(Pin))
				{
					TArray<const URigVMNode*> Targets;
					CollectExecTargets(Pin, Targets);
					for (const URigVMNode* Target : Targets)
					{
						Visit(Target, Group);
					}
				}
			}
		}

		/** Title shown for a statement; setter variables read "Set Name", sub graph calls name their graph. */
		FString StatementTitle(const URigVMNode* Node, FString& OutGraphRef) const
		{
			if (const URigVMVariableNode* Variable = Cast<URigVMVariableNode>(Node))
			{
				return (Variable->IsGetter() ? TEXT("Get ") : TEXT("Set ")) + Variable->GetVariableName().ToString();
			}
			if (const URigVMCollapseNode* Collapse = Cast<URigVMCollapseNode>(Node))
			{
				// Aggregate nodes (Sequence, ...) only wrap a generated chain; their outer exec pins carry the logic.
				if (const URigVMGraph* Contained = Cast<URigVMAggregateNode>(Node) ? nullptr : Collapse->GetContainedGraph())
				{
					OutGraphRef = RigGraphLabel(Contained);
				}
				return RigSingleLine(Node->GetNodeTitle());
			}
			if (const URigVMFunctionReferenceNode* Reference = Cast<URigVMFunctionReferenceNode>(Node))
			{
				const FRigVMGraphFunctionHeader& Header = Reference->GetReferencedFunctionHeader();
				const URigVMFunctionLibrary* Library = Graph->GetDefaultFunctionLibrary();
				const bool bLocal = Library && Library->FindFunction(Header.Name);
				OutGraphRef = bLocal ? Header.Name.ToString() : TEXT("external ") + Header.LibraryPointer.GetHostPath().ToString();
				return TEXT("Call ") + Header.Name.ToString();
			}
			return RigSingleLine(Node->GetNodeTitle());
		}

		TSharedPtr<FJsonObject> WriteNode(const URigVMNode* Node, const FRigExpression& Expression, bool bIsRoot, FString& OutLine) const
		{
			FString GraphRef;
			const FString Title = StatementTitle(Node, GraphRef);
			const int32 Id = Ids.FindChecked(Node);

			TSharedPtr<FJsonObject> InputObject = MakeShared<FJsonObject>();
			TArray<FString> Args;
			for (const URigVMPin* Pin : Node->GetPins())
			{
				if (RigIsExecPin(Pin) || !RigIsInputDirection(Pin))
				{
					continue;
				}
				const FString Value = Expression.FromInput(Pin);
				if (!Value.IsEmpty())
				{
					InputObject->SetStringField(RigPinName(Pin), Value);
					Args.Add(FString::Printf(TEXT("%s=%s"), *RigPinName(Pin), *Value));
				}
			}

			TSharedPtr<FJsonObject> TempObject = MakeShared<FJsonObject>();
			FString TempText;
			for (const TPair<FString, FString>& Temp : Expression.TakePendingTemps())
			{
				TempObject->SetStringField(Temp.Key, Temp.Value);
				TempText += FString::Printf(TEXT("- %s = %s\n"), *Temp.Key, *Temp.Value);
			}

			TSharedPtr<FJsonObject> ExecObject = MakeShared<FJsonObject>();
			FString ExecText;
			for (const URigVMPin* Pin : Node->GetPins())
			{
				if (!RigIsExecPin(Pin) || !RigIsOutputDirection(Pin))
				{
					continue;
				}
				TArray<const URigVMNode*> Targets;
				CollectExecTargets(Pin, Targets);
				TArray<FString> TargetIds;
				for (const URigVMNode* Target : Targets)
				{
					if (const int32* TargetId = Ids.Find(Target))
					{
						TargetIds.Add(FString::Printf(TEXT("n%d"), *TargetId));
					}
				}
				if (!TargetIds.IsEmpty())
				{
					const FString Joined = FString::Join(TargetIds, TEXT(","));
					ExecObject->SetStringField(RigPinName(Pin), Joined);
					const bool bPlain = Pin->GetName() == TEXT("ExecuteContext");
					ExecText += FString::Printf(TEXT(" %s-> %s"), bPlain ? TEXT("") : *RigPinName(Pin), *Joined);
				}
			}

			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("id"), FString::Printf(TEXT("n%d"), Id));
			Entry->SetStringField(TEXT("title"), Title);
			Entry->SetStringField(TEXT("type"), Node->GetClass()->GetName().Replace(TEXT("RigVM"), TEXT("")));
			Entry->SetBoolField(TEXT("root"), bIsRoot);
			if (!GraphRef.IsEmpty())
			{
				Entry->SetStringField(TEXT("graph"), GraphRef);
			}
			if (!TempObject->Values.IsEmpty())
			{
				Entry->SetObjectField(TEXT("temps"), TempObject);
			}
			Entry->SetObjectField(TEXT("inputs"), InputObject);
			Entry->SetObjectField(TEXT("exec"), ExecObject);

			const URigVMVariableNode* Variable = Cast<URigVMVariableNode>(Node);
			const FString Call = (Variable && !Variable->IsGetter() && Args.Num() == 1)
				? FString::Printf(TEXT("%s = %s"), *Title, *InputObject->Values.CreateConstIterator().Value()->AsString())
				: FString::Printf(TEXT("%s(%s)"), *Title, *FString::Join(Args, TEXT(", ")));
			OutLine = TempText + FString::Printf(TEXT("- n%d: %s%s |%s\n"), Id, *Call,
				GraphRef.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" [graph: %s]"), *GraphRef), *ExecText);
			return Entry;
		}

		TArray<TSharedPtr<FJsonValue>> CollectComments() const
		{
			TArray<TSharedPtr<FJsonValue>> Comments;
			for (const URigVMNode* Node : Graph->GetNodes())
			{
				if (const URigVMCommentNode* Comment = Cast<URigVMCommentNode>(Node))
				{
					Comments.Add(MakeShared<FJsonValueString>(Comment->GetCommentText()));
				}
			}
			return Comments;
		}

		const URigVMGraph* Graph;
		TMap<const URigVMNode*, int32> Ids;
		TArray<FRootGroup> Groups;
		TMap<const URigVMPin*, TArray<const URigVMNode*>> ExecTargets;
		TMap<FString, TArray<const URigVMNode*>> ExecTargetsByPath;
		TSet<const URigVMNode*> HasIncoming;
		int32 EmittedCount = 0;
	};
}

int32 FAgentRigVMExporter::Export(const URigVMBlueprint* Blueprint, TArray<TSharedPtr<FJsonValue>>& OutGraphs, TArray<FAgentDoc>& OutDocs)
{
	FString Unresolved;
	int32 NodeCount = 0;
	for (const URigVMGraph* Graph : Blueprint->GetAllModels())
	{
		// The function library only holds the function entry nodes; each function is exported as its own graph.
		// Aggregate nodes (Sequence, ...) wrap a generated chain that is noise; their outer exec pins carry the logic.
		if (!Graph || Graph->IsA<URigVMFunctionLibrary>() || (Graph->GetOuter() && Graph->GetOuter()->IsA<URigVMAggregateNode>()))
		{
			continue;
		}
		FRigGraphWriter Writer(Graph);
		FString Body;
		OutGraphs.Add(MakeShared<FJsonValueObject>(Writer.Write(Body)));
		Unresolved += Writer.UnresolvedText();
		NodeCount += Writer.GetEmittedCount();

		FAgentDoc& Doc = OutDocs.AddDefaulted_GetRef();
		Doc.Section = TEXT("Graphs");
		Doc.Title = RigGraphLabel(Graph);
		Doc.RelPath = FString::Printf(TEXT("graphs/%s.md"), *AgentExportFiles::SafeName(Doc.Title));
		Doc.Body = Body;
		Doc.Note = FString::Printf(TEXT("%s, %d statements"), RigKindName(RigKindOf(Graph)), Writer.GetEmittedCount());
	}
	if (!Unresolved.IsEmpty())
	{
		FAgentDoc& Doc = OutDocs.AddDefaulted_GetRef();
		Doc.Section = TEXT("Diagnostics");
		Doc.Title = TEXT("RigVM unresolved exec links");
		Doc.RelPath = TEXT("data/rigvm_unresolved_links.md");
		Doc.Body = TEXT("# Unresolved exec links\nExec output pins with links the exporter could not follow:\n") + Unresolved;
	}
	return NodeCount;
}
