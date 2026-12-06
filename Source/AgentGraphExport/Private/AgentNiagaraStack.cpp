// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentNiagaraStack.h"

#include "AgentNiagaraValues.h"

#include "NiagaraDataInterface.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraSystem.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackInputCategory.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackScriptHierarchyRoot.h"
#include "ViewModels/Stack/NiagaraStackScriptItemGroup.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

DEFINE_LOG_CATEGORY_STATIC(LogAgentNiagaraStack, Log, All);

namespace
{
	using EValueMode = UNiagaraStackFunctionInput::EValueMode;

	/** Inputs are nested below "1. Module" lines; three spaces keep them inside the numbered item. */
	FString InputPad(int32 Depth)
	{
		return TEXT("   ") + FString::ChrN(Depth * 2, TEXT(' '));
	}

	/** Display texts (titles, HLSL) on one line: newlines become spaces. */
	FString JoinLines(FString Text)
	{
		Text.ReplaceInline(TEXT("\r"), TEXT(""));
		Text.ReplaceInline(TEXT("\n"), TEXT(" "));
		return Text.TrimStartAndEnd();
	}

	/** Mirrors the editor's stack filters: hidden rows, inline edit condition toggles and inputs hidden by a visible condition. */
	bool IsShownInEditor(const UNiagaraStackFunctionInput& Input)
	{
		return !Input.GetIsHidden() && !Input.GetIsInlineEditConditionToggle() && Input.GetShouldPassFilterForVisibleCondition();
	}

	/** Advanced inputs are collapsed in the editor; they are only worth listing when changed. */
	bool ShouldList(const UNiagaraStackFunctionInput& Input)
	{
		return IsShownInEditor(Input) && (!Input.GetIsAdvanced() || Input.CanReset());
	}

	/** Function inputs directly below Entry; hierarchy roots and categories in between are flattened. */
	void CollectDirectInputs(const UNiagaraStackEntry& Entry, TArray<UNiagaraStackFunctionInput*>& OutInputs)
	{
		TArray<UNiagaraStackEntry*> Children;
		Entry.GetUnfilteredChildren(Children);
		for (UNiagaraStackEntry* Child : Children)
		{
			if (UNiagaraStackFunctionInput* Input = Cast<UNiagaraStackFunctionInput>(Child))
			{
				OutInputs.Add(Input);
			}
			else if (Child)
			{
				CollectDirectInputs(*Child, OutInputs);
			}
		}
	}

	/** Script asset name (what the dynamic input menu lists), node title for scripts without an asset. */
	FString FunctionName(const UNiagaraNodeFunctionCall* Node)
	{
		if (!Node)
		{
			return TEXT("?");
		}
		return Node->FunctionScript ? Node->FunctionScript->GetName() : JoinLines(Node->GetNodeTitle(ENodeTitleType::ListView).ToString());
	}

	FString HandleName(const UNiagaraStackFunctionInput& Input)
	{
		return Input.GetInputParameterHandle().GetParameterHandleString().ToString();
	}

	/** Inputs of a dynamic input, a default function or a data interface belong to that value, not to the module. */
	bool OwnsNestedValue(EValueMode Mode)
	{
		return Mode == EValueMode::Dynamic || Mode == EValueMode::DefaultFunction || Mode == EValueMode::Data;
	}

	/** Local value text of the direct child input named ChildName (e.g. "Minimum"), empty if there is none. */
	FString LocalChildValue(const UNiagaraStackFunctionInput& Parent, const TCHAR* ChildName)
	{
		TArray<UNiagaraStackFunctionInput*> Children;
		CollectDirectInputs(Parent, Children);
		for (UNiagaraStackFunctionInput* Child : Children)
		{
			if (Child->GetValueMode() == EValueMode::Local && Child->GetDisplayName().ToString() == ChildName)
			{
				const TSharedPtr<const FStructOnScope> Local = Child->GetLocalValueStruct();
				return Local.IsValid() && Local->IsValid() ? AgentNiagaraValues::FormatTypedValue(Child->GetInputType(), Local->GetStructMemory()) : FString();
			}
		}
		return FString();
	}

	/** Value for one line summaries: "15..25" for a RandomRange dynamic input with constant bounds, else the stack text. */
	FString SummaryValue(const UNiagaraStackFunctionInput& Input, const FString& Value)
	{
		if (Input.GetValueMode() != EValueMode::Dynamic || !FunctionName(Input.GetDynamicInputNode()).StartsWith(TEXT("RandomRange")))
		{
			return Value;
		}
		const FString Minimum = LocalChildValue(Input, TEXT("Minimum"));
		const FString Maximum = LocalChildValue(Input, TEXT("Maximum"));
		return Minimum.IsEmpty() || Maximum.IsEmpty() ? Value : Minimum + TEXT("..") + Maximum;
	}

	/**
	 * Recursive input writer that follows the editor stack: categories of the module's parameter hierarchy become
	 * "- [Category]" lines, inputs nested under another input (e.g. "Lifetime Min" under "Lifetime Mode") and the
	 * inputs of dynamic inputs are written below their parent.
	 */
	struct FInputWriter
	{
		FString& Out;
		/** Module level inputs (not inside a dynamic input or data interface) as display name and summary value. */
		TArray<TPair<FString, FString>>& Values;
		int32 Unresolved = 0;

		/** Inputs and categories below Parent in stack order; hierarchy roots in between are transparent. */
		void WriteEntries(const UNiagaraStackEntry& Parent, int32 Depth, bool bModuleLevel)
		{
			TArray<UNiagaraStackEntry*> Children;
			Parent.GetUnfilteredChildren(Children);
			for (UNiagaraStackEntry* Child : Children)
			{
				if (UNiagaraStackFunctionInput* Input = Cast<UNiagaraStackFunctionInput>(Child))
				{
					if (ShouldList(*Input))
					{
						Write(*Input, Depth, bModuleLevel);
					}
				}
				else if (const UNiagaraStackCategory* Category = Cast<UNiagaraStackCategory>(Child))
				{
					WriteCategory(*Category, Depth, bModuleLevel);
				}
				else if (Child)
				{
					WriteEntries(*Child, Depth, bModuleLevel);
				}
			}
		}

		/** "- [Category]" with its inputs nested; categories without listed inputs are left out. */
		void WriteCategory(const UNiagaraStackCategory& Category, int32 Depth, bool bModuleLevel)
		{
			FString Body;
			FInputWriter CategoryWriter{Body, Values};
			CategoryWriter.WriteEntries(Category, Depth + 1, bModuleLevel);
			Unresolved += CategoryWriter.Unresolved;
			if (!Body.IsEmpty())
			{
				Out += FString::Printf(TEXT("%s- [%s]\n"), *InputPad(Depth), *JoinLines(Category.GetDisplayName().ToString())) + Body;
			}
		}

		void Write(UNiagaraStackFunctionInput& Input, int32 Depth, bool bModuleLevel)
		{
			FString Nested;
			const FString Value = DescribeValue(Input, Depth, Nested);
			FString Marks = Input.CanReset() ? TEXT(" *") : TEXT("");
			if (Input.GetHasEditCondition() && !Input.GetEditConditionEnabled())
			{
				Marks += TEXT(" (inactive)");
			}
			Out += FString::Printf(TEXT("%s- %s = %s%s\n"), *InputPad(Depth), *Input.GetDisplayName().ToString(), *Value, *Marks);
			Out += Nested;
			if (bModuleLevel)
			{
				Values.Emplace(Input.GetDisplayName().ToString(), SummaryValue(Input, Value));
			}
			WriteEntries(Input, Depth + 1, bModuleLevel && !OwnsNestedValue(Input.GetValueMode()));
		}

		FString Unresolve(const FString& Reason)
		{
			++Unresolved;
			return TEXT("unresolved (") + Reason + TEXT(")");
		}

		FString DescribeValue(UNiagaraStackFunctionInput& Input, int32 Depth, FString& OutNested)
		{
			switch (Input.GetValueMode())
			{
			case EValueMode::Local:
			{
				const TSharedPtr<const FStructOnScope> Local = Input.GetLocalValueStruct();
				return Local.IsValid() && Local->IsValid()
					? AgentNiagaraValues::FormatTypedValue(Input.GetInputType(), Local->GetStructMemory())
					: Unresolve(TEXT("local value missing for ") + HandleName(Input));
			}
			case EValueMode::Linked:
				return TEXT("link ") + Input.GetLinkedParameterValue().GetName().ToString();
			case EValueMode::Dynamic:
				return TEXT("dynamic ") + FunctionName(Input.GetDynamicInputNode());
			case EValueMode::DefaultFunction:
				return TEXT("module default ") + FunctionName(Input.GetDefaultFunctionNode());
			case EValueMode::Data:
				return DescribeDataInterface(Input.GetDataValueObject(), Input, Depth, OutNested);
			case EValueMode::ObjectAsset:
				return TEXT("asset ") + AgentNiagaraValues::ObjectPath(Input.GetObjectAssetValue());
			case EValueMode::Expression:
				return TEXT("hlsl `") + JoinLines(Input.GetCustomExpressionText().ToString()) + TEXT("`");
			case EValueMode::InvalidOverride:
				return Unresolve(TEXT("invalid override of ") + HandleName(Input));
			case EValueMode::UnsupportedDefault:
				return Unresolve(TEXT("graph default of ") + HandleName(Input) + TEXT(" is not shown in the stack"));
			default:
				return Unresolve(TEXT("no value for ") + HandleName(Input));
			}
		}

		FString DescribeDataInterface(const UNiagaraDataInterface* DataInterface, const UNiagaraStackFunctionInput& Input, int32 Depth, FString& OutNested)
		{
			if (!DataInterface)
			{
				return Unresolve(TEXT("data interface missing for ") + HandleName(Input));
			}
			FString Properties;
			AgentNiagaraValues::AppendChangedObjectProperties(Properties, DataInterface, DataInterface->GetClass()->GetDefaultObject(), 0);
			OutNested += AgentNiagaraValues::IndentLines(Properties, InputPad(Depth + 1));
			return TEXT("data ") + AgentNiagaraValues::ShortClassName(DataInterface->GetClass());
		}
	};

	/** "Spawn Rate", with the script name when the module was renamed and a scratch pad marker. */
	FString ModuleName(UNiagaraStackModuleItem& Item)
	{
		FString Name = Item.GetDisplayName().ToString();
		const UNiagaraScript* Script = Item.GetModuleNode().FunctionScript;
		if (Item.IsScratchModule())
		{
			Name += TEXT(" [scratch pad]");
		}
		// Set Parameters modules use generated scripts with GUID names; only asset scripts are worth naming.
		else if (Script && Script->IsAsset() && !Name.Replace(TEXT(" "), TEXT("")).Equals(Script->GetName().Replace(TEXT("_"), TEXT("")), ESearchCase::IgnoreCase))
		{
			Name += FString::Printf(TEXT(" (script %s)"), *Script->GetName());
		}
		return Name;
	}

	/**
	 * The module's input hierarchy root. Its children are inputs and categories in editor order
	 * (NiagaraStackScriptHierarchyRoot.cpp:213-273); GetParameterInputs would list categorized inputs first and
	 * skip sub categories.
	 */
	const UNiagaraStackScriptHierarchyRoot* FindInputRoot(const UNiagaraStackModuleItem& Item)
	{
		TArray<UNiagaraStackEntry*> Children;
		Item.GetUnfilteredChildren(Children);
		for (UNiagaraStackEntry* Child : Children)
		{
			if (const UNiagaraStackScriptHierarchyRoot* Root = Cast<UNiagaraStackScriptHierarchyRoot>(Child))
			{
				return Root;
			}
		}
		return nullptr;
	}

	FAgentNiagaraModule ReadModule(UNiagaraStackModuleItem& Item)
	{
		FAgentNiagaraModule Module;
		Module.Name = ModuleName(Item);
		Module.bEnabled = Item.GetIsEnabled();
		FInputWriter Writer{Module.Inputs, Module.Values};
		if (const UNiagaraStackScriptHierarchyRoot* InputRoot = FindInputRoot(Item))
		{
			Writer.WriteEntries(*InputRoot, 0, true);
		}
		else
		{
			TArray<UNiagaraStackFunctionInput*> Inputs;
			Item.GetParameterInputs(Inputs);
			for (UNiagaraStackFunctionInput* Input : Inputs)
			{
				if (Input && ShouldList(*Input))
				{
					Writer.Write(*Input, 0, true);
				}
			}
		}
		Module.UnresolvedCount = Writer.Unresolved;
		return Module;
	}
}

FAgentNiagaraStackReader::FAgentNiagaraStackReader(UNiagaraSystem& System)
	: Package(System.GetOutermost())
	, bPackageWasDirty(System.GetOutermost()->IsDirty())
{
	// Same options as the engine's NiagaraSystemAuditCommandlet and CreateSystemViewModelForUpgrade.
	FNiagaraSystemViewModelOptions Options;
	Options.bCanModifyEmittersFromTimeline = false;
	Options.bCanSimulate = false;
	Options.bCanAutoCompile = false;
	Options.bIsForDataProcessingOnly = true;
	Options.MessageLogGuid = System.GetAssetGuid();
	ViewModel = MakeShared<FNiagaraSystemViewModel>();
	ViewModel->Initialize(System, Options);
}

FAgentNiagaraStackReader::~FAgentNiagaraStackReader()
{
	ViewModel.Reset();
	// Reading must never leave the asset modified: a stack refresh can touch editor data during fix-ups.
	if (UPackage* Pinned = Package.Get(); Pinned && !bPackageWasDirty && Pinned->IsDirty())
	{
		Pinned->SetDirtyFlag(false);
		UE_LOG(LogAgentNiagaraStack, Warning, TEXT("Reading the Niagara stack modified package %s (stack fix-up); its dirty flag was cleared. Please report this."),
			*Pinned->GetName());
	}
}

TArray<FAgentNiagaraGroup> FAgentNiagaraStackReader::ReadSystemGroups() const
{
	return ReadGroups(ViewModel->GetSystemStackViewModel());
}

TArray<FAgentNiagaraGroup> FAgentNiagaraStackReader::ReadEmitterGroups(const FGuid& EmitterHandleId) const
{
	const TSharedPtr<FNiagaraEmitterHandleViewModel> Handle = ViewModel->GetEmitterHandleViewModelById(EmitterHandleId);
	return Handle.IsValid() ? ReadGroups(Handle->GetEmitterStackViewModel()) : TArray<FAgentNiagaraGroup>();
}

TArray<FAgentNiagaraGroup> FAgentNiagaraStackReader::ReadGroups(UNiagaraStackViewModel* StackViewModel)
{
	TArray<FAgentNiagaraGroup> Groups;
	UNiagaraStackEntry* Root = StackViewModel ? StackViewModel->GetRootEntry() : nullptr;
	if (!Root)
	{
		return Groups;
	}
	TArray<UNiagaraStackEntry*> GroupEntries;
	Root->GetUnfilteredChildren(GroupEntries);
	for (UNiagaraStackEntry* Entry : GroupEntries)
	{
		const UNiagaraStackScriptItemGroup* ScriptGroup = Cast<UNiagaraStackScriptItemGroup>(Entry);
		if (!ScriptGroup)
		{
			continue;
		}
		FAgentNiagaraGroup& Group = Groups.AddDefaulted_GetRef();
		Group.Name = JoinLines(ScriptGroup->GetDisplayName().ToString());
		TArray<UNiagaraStackEntry*> Items;
		ScriptGroup->GetUnfilteredChildren(Items);
		for (UNiagaraStackEntry* Item : Items)
		{
			if (UNiagaraStackModuleItem* ModuleItem = Cast<UNiagaraStackModuleItem>(Item))
			{
				Group.Modules.Add(ReadModule(*ModuleItem));
			}
		}
	}
	return Groups;
}

FString FAgentNiagaraStackReader::Render(const TArray<FAgentNiagaraGroup>& Groups)
{
	FString Text;
	for (const FAgentNiagaraGroup& Group : Groups)
	{
		Text += FString::Printf(TEXT("### %s\n"), *Group.Name);
		if (Group.Modules.IsEmpty())
		{
			Text += TEXT("(no modules)\n");
		}
		for (int32 Index = 0; Index < Group.Modules.Num(); ++Index)
		{
			const FAgentNiagaraModule& Module = Group.Modules[Index];
			Text += FString::Printf(TEXT("%d. %s%s\n"), Index + 1, *Module.Name, Module.bEnabled ? TEXT("") : TEXT(" (off)"));
			Text += Module.Inputs;
		}
	}
	return Text;
}

const TCHAR* FAgentNiagaraStackReader::Legend()
{
	return TEXT("Stack legend: modules in execution order, inputs in editor order · `[Name]` input category · `(off)` disabled module · `*` input differs from the module default · "
		"`(inactive)` edit condition off · `link X` bound to parameter X · `dynamic X` dynamic input with its inputs nested · "
		"`data X` data interface with changed properties nested · advanced inputs only when changed.\n");
}
