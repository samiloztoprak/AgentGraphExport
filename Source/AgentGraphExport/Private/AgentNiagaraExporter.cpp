// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#include "AgentNiagaraExporter.h"

#include "AgentExportFiles.h"
#include "AgentNiagaraStack.h"
#include "AgentNiagaraValues.h"

#include "NiagaraDataInterface.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterBase.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraSystem.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"

namespace
{
	/** Top level inputs worth repeating in the emitter list of _summary.md (first matches, enabled modules only). */
	const TCHAR* const KeyInputNames[] = {
		TEXT("Spawn Rate"), TEXT("Spawn Count"), TEXT("Lifetime"), TEXT("Lifetime Min"), TEXT("Lifetime Max"),
		TEXT("Uniform Sprite Size"), TEXT("Sprite Size"), TEXT("Mesh Scale"), TEXT("Color"), TEXT("Velocity"), TEXT("Velocity Speed")
	};
	constexpr int32 MaxKeyValues = 4;
	constexpr int32 MaxKeyValueLength = 48;

	/** Counters of one export, written to the index line. */
	struct FNiagaraExportStats
	{
		int32 SystemModules = 0;
		int32 EmitterModules = 0;
		int32 Renderers = 0;
		int32 Unresolved = 0;

		/** Adds the unresolved inputs of Groups and returns their module count. */
		int32 AddGroups(const TArray<FAgentNiagaraGroup>& Groups)
		{
			int32 Modules = 0;
			for (const FAgentNiagaraGroup& Group : Groups)
			{
				Modules += Group.Modules.Num();
				for (const FAgentNiagaraModule& Module : Group.Modules)
				{
					Unresolved += Module.UnresolvedCount;
				}
			}
			return Modules;
		}

		/** "emitters 1, modules 12 (system 1 + emitters 11), renderers 1[, unresolved N]". */
		FString IndexText(int32 Emitters) const
		{
			FString Text = FString::Printf(TEXT("emitters %d, modules %d (system %d + emitters %d), renderers %d"), Emitters,
				SystemModules + EmitterModules, SystemModules, EmitterModules, Renderers);
			return Unresolved > 0 ? Text + FString::Printf(TEXT(", unresolved %d"), Unresolved) : Text;
		}
	};

	template <typename TEnum>
	FString EnumText(TEnum Value)
	{
		return StaticEnum<TEnum>()->GetDisplayNameTextByValue(static_cast<int64>(Value)).ToString();
	}

	const TCHAR* YesNo(bool bValue)
	{
		return bValue ? TEXT("yes") : TEXT("no");
	}

	FString EmitterName(const UNiagaraSystem& System, const FGuid& HandleId)
	{
		for (const FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
		{
			if (Handle.GetId() == HandleId)
			{
				return Handle.GetName().ToString();
			}
		}
		return HandleId.IsValid() ? TEXT("(unknown emitter)") : TEXT("(this emitter)");
	}

	// ----- _summary.md -----

	FString SystemSection(const UNiagaraSystem& System)
	{
		FString Text = TEXT("## System\n");
		Text += FString::Printf(TEXT("- EffectType = %s\n"), *AgentNiagaraValues::ObjectPath(System.GetEffectType()));
		// Asset browser texts say nothing about the effect.
		static const TSet<FName> Skipped = { TEXT("EffectType"), TEXT("TemplateAssetDescription"), TEXT("PreviewMoviePath") };
		AgentNiagaraValues::AppendChangedObjectProperties(Text, &System, System.GetClass()->GetDefaultObject(), 0, Skipped);
		return Text;
	}

	FString UserParameterLine(const FNiagaraUserRedirectionParameterStore& Store, const FNiagaraVariable& Variable)
	{
		const FNiagaraTypeDefinition& Type = Variable.GetType();
		FString Line = FString::Printf(TEXT("- %s: %s = "), *Variable.GetName().ToString(), *AgentNiagaraValues::TypeName(Type));
		if (Variable.IsDataInterface())
		{
			const UNiagaraDataInterface* DataInterface = Store.GetDataInterface(Variable);
			if (!DataInterface)
			{
				return Line + TEXT("unresolved (no data interface in the parameter store)\n");
			}
			FString Properties;
			AgentNiagaraValues::AppendChangedObjectProperties(Properties, DataInterface, DataInterface->GetClass()->GetDefaultObject(), 1);
			return Line + TEXT("data ") + AgentNiagaraValues::ShortClassName(DataInterface->GetClass()) + TEXT("\n") + Properties;
		}
		if (Type.IsUObject())
		{
			return Line + AgentNiagaraValues::ObjectPath(Store.GetUObject(Variable)) + TEXT("\n");
		}
		return Line + AgentNiagaraValues::FormatTypedValue(Type, Store.GetParameterData(Variable)) + TEXT("\n");
	}

	FString UserParameterSection(const UNiagaraSystem& System)
	{
		const FNiagaraUserRedirectionParameterStore& Store = System.GetExposedParameters();
		TArray<FNiagaraVariable> Variables;
		Store.GetParameters(Variables);
		if (Variables.IsEmpty())
		{
			return FString();
		}
		Variables.Sort([](const FNiagaraVariable& A, const FNiagaraVariable& B) { return A.GetName().LexicalLess(B.GetName()); });
		FString Text = TEXT("## User parameters\n");
		for (const FNiagaraVariable& Variable : Variables)
		{
			Text += UserParameterLine(Store, Variable);
		}
		return Text;
	}

	// ----- emitters/<Emitter>.md -----

	FString EmitterHeader(const UNiagaraSystem& System, const FNiagaraEmitterHandle& Handle, const FVersionedNiagaraEmitterData& Data)
	{
		FString Text = FString::Printf(TEXT("System: [%s](../_summary.md) · enabled: %s · sim: %s · local space: %s · bounds: %s"),
			*System.GetName(), YesNo(Handle.GetIsEnabled()), *EnumText(Data.SimTarget), YesNo(Data.bLocalSpace), *EnumText(Data.CalculateBoundsMode));
		if (Data.CalculateBoundsMode == ENiagaraEmitterCalculateBoundMode::Fixed)
		{
			Text += TEXT(" ") + Data.FixedBounds.ToString();
		}
		const FVersionedNiagaraEmitter Parent = Data.GetParent();
		Text += TEXT(" · parent: ") + (Parent.Emitter ? Parent.Emitter->GetPathName() : FString(TEXT("none")));
		return Text + TEXT("\n");
	}

	FString EmitterPropertiesSection(const FVersionedNiagaraEmitterData& Data)
	{
		static const TSet<FName> ShownInHeader = { TEXT("SimTarget"), TEXT("bLocalSpace"), TEXT("CalculateBoundsMode"), TEXT("FixedBounds") };
		const UScriptStruct* Struct = StaticStruct<FVersionedNiagaraEmitterData>();
		FStructOnScope Defaults(Struct);
		// Baseline is a new emitter as the editor creates it: NiagaraEmitterFactoryNew.cpp:278 turns interpolated spawning on.
		reinterpret_cast<FVersionedNiagaraEmitterData*>(Defaults.GetStructMemory())->InterpolatedSpawnMode = ENiagaraInterpolatedSpawnMode::Interpolation;
		FString Lines;
		AgentNiagaraValues::AppendChangedProperties(Lines, Struct, &Data, Defaults.GetStructMemory(), 0, ShownInHeader);
		return Lines.IsEmpty() ? FString() : TEXT("## Properties (non-default)\n") + Lines;
	}

	FString EventHandlersSection(const UNiagaraSystem& System, const FVersionedNiagaraEmitterData& Data)
	{
		if (Data.GetEventHandlers().IsEmpty())
		{
			return FString();
		}
		FString Text = TEXT("## Event handlers\nModules are in the matching stack group above.\n");
		for (const FNiagaraEventScriptProperties& Event : Data.GetEventHandlers())
		{
			Text += FString::Printf(TEXT("- source %s, event %s · mode %s · spawn %u%s · max events/frame %u%s\n"),
				*EmitterName(System, Event.SourceEmitterID), *Event.SourceEventName.ToString(), *EnumText(Event.ExecutionMode), Event.SpawnNumber,
				Event.bRandomSpawnNumber ? *FString::Printf(TEXT(" (random from %u)"), Event.MinSpawnNumber) : TEXT(""), Event.MaxEventsPerFrame,
				Event.UpdateAttributeInitialValues ? TEXT(" · updates initial values") : TEXT(""));
		}
		return Text;
	}

	FString RendererBlock(int32 Index, const UNiagaraRendererProperties& Renderer)
	{
		// Renderer CDOs skip InitBindings (PostInitProperties checks RF_ClassDefaultObject), so a fresh instance is the baseline.
		// It is unreferenced and transient; the next garbage collection removes it.
		const UNiagaraRendererProperties* Baseline = NewObject<UNiagaraRendererProperties>(GetTransientPackage(), Renderer.GetClass());
		static const TSet<FName> ShownInHeader = { TEXT("bIsEnabled") };
		FString Properties;
		AgentNiagaraValues::AppendChangedObjectProperties(Properties, &Renderer, Baseline, 0, ShownInHeader);
		return FString::Printf(TEXT("%d. %s%s\n"), Index + 1, *AgentNiagaraValues::ShortClassName(Renderer.GetClass()), Renderer.GetIsEnabled() ? TEXT("") : TEXT(" (off)"))
			+ AgentNiagaraValues::IndentLines(Properties, TEXT("   "));
	}

	FString RenderersSection(const FVersionedNiagaraEmitterData& Data, FNiagaraExportStats& Stats)
	{
		const TArray<UNiagaraRendererProperties*>& Renderers = Data.GetRenderers();
		if (Renderers.IsEmpty())
		{
			return TEXT("## Renderers\n(none)\n");
		}
		FString Text = TEXT("## Renderers\nProperties that differ from a new renderer of the same type.\n");
		for (int32 Index = 0; Index < Renderers.Num(); ++Index)
		{
			if (Renderers[Index])
			{
				Text += RendererBlock(Index, *Renderers[Index]);
				++Stats.Renderers;
			}
		}
		return Text;
	}

	FString RendererTypes(const FVersionedNiagaraEmitterData& Data)
	{
		TArray<FString> Types;
		for (const UNiagaraRendererProperties* Renderer : Data.GetRenderers())
		{
			if (Renderer)
			{
				Types.Add(AgentNiagaraValues::ShortClassName(Renderer->GetClass()));
			}
		}
		return Types.IsEmpty() ? TEXT("no renderer") : FString::Join(Types, TEXT("+"));
	}

	/** Module authors write "SpawnRate" or "Spawn Rate"; spaces and case are ignored. */
	bool SameInputName(const FString& DisplayName, const TCHAR* KeyName)
	{
		return DisplayName.Replace(TEXT(" "), TEXT("")).Equals(FString(KeyName).Replace(TEXT(" "), TEXT("")), ESearchCase::IgnoreCase);
	}

	/** Value of the first input named KeyName in an enabled module, stack order. */
	const FString* FindKeyValue(const TArray<FAgentNiagaraGroup>& Groups, const TCHAR* KeyName)
	{
		for (const FAgentNiagaraGroup& Group : Groups)
		{
			for (const FAgentNiagaraModule& Module : Group.Modules)
			{
				const TPair<FString, FString>* Found = Module.bEnabled
					? Module.Values.FindByPredicate([KeyName](const TPair<FString, FString>& Pair) { return SameInputName(Pair.Key, KeyName); })
					: nullptr;
				if (Found)
				{
					return &Found->Value;
				}
			}
		}
		return nullptr;
	}

	/** "Spawn Count=15..25, Lifetime=0.4" from the first module level key inputs of enabled modules. */
	FString KeyValues(const TArray<FAgentNiagaraGroup>& Groups)
	{
		TArray<FString> Parts;
		for (const TCHAR* KeyName : KeyInputNames)
		{
			const FString* Value = FindKeyValue(Groups, KeyName);
			if (Value && Parts.Num() < MaxKeyValues)
			{
				Parts.Add(FString::Printf(TEXT("%s=%s"), KeyName, Value->Len() > MaxKeyValueLength ? *(Value->Left(MaxKeyValueLength) + TEXT("...")) : **Value));
			}
		}
		return FString::Join(Parts, TEXT(", "));
	}

	/** Emitter without stateful emitter data (stateless / lightweight): only its changed properties are listed. */
	FString StatelessEmitterBody(const FNiagaraEmitterHandle& Handle)
	{
		FString Text = TEXT("## Stack\nunresolved (stateless/lightweight emitter: module stack export is not supported; changed properties below)\n");
		if (const UNiagaraEmitterBase* Emitter = Handle.GetEmitterBase())
		{
			AgentNiagaraValues::AppendChangedObjectProperties(Text, Emitter, Emitter->GetClass()->GetDefaultObject(), 0);
		}
		return Text;
	}

	FAgentDoc EmitterDoc(const UNiagaraSystem& System, const FNiagaraEmitterHandle& Handle, const FAgentNiagaraStackReader& Reader, FNiagaraExportStats& Stats)
	{
		FAgentDoc Doc;
		Doc.Section = TEXT("Emitters");
		Doc.Title = Handle.GetName().ToString();
		Doc.RelPath = TEXT("emitters/") + AgentExportFiles::SafeName(Doc.Title) + TEXT(".md");
		Doc.Body = FString::Printf(TEXT("# Emitter %s\n"), *Doc.Title);

		if (Handle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
		{
			Doc.Body += StatelessEmitterBody(Handle);
			Doc.Note = FString::Printf(TEXT("enabled %s, stateless"), YesNo(Handle.GetIsEnabled()));
			++Stats.Unresolved;
			return Doc;
		}
		const FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData();
		if (!Data)
		{
			Doc.Body += TEXT("unresolved (emitter data missing)\n");
			Doc.Note = TEXT("unresolved (emitter data missing)");
			++Stats.Unresolved;
			return Doc;
		}
		const TArray<FAgentNiagaraGroup> Groups = Reader.ReadEmitterGroups(Handle.GetId());
		const int32 ModuleCount = Stats.AddGroups(Groups);
		Stats.EmitterModules += ModuleCount;

		Doc.Body += EmitterHeader(System, Handle, *Data) + EmitterPropertiesSection(*Data);
		Doc.Body += TEXT("## Stack\n") + FString(FAgentNiagaraStackReader::Legend());
		if (Groups.IsEmpty())
		{
			Doc.Body += TEXT("unresolved (no script groups in the editor stack; the emitter may use Summary View)\n");
			++Stats.Unresolved;
		}
		Doc.Body += FAgentNiagaraStackReader::Render(Groups) + EventHandlersSection(System, *Data) + RenderersSection(*Data, Stats);

		const FString Keys = KeyValues(Groups);
		Doc.Note = FString::Printf(TEXT("enabled %s, %s, %s, %d modules%s%s"), YesNo(Handle.GetIsEnabled()), *EnumText(Data->SimTarget), *RendererTypes(*Data),
			ModuleCount, Keys.IsEmpty() ? TEXT("") : TEXT(" · "), *Keys);
		return Doc;
	}
}

FString FAgentNiagaraExporter::Export(UNiagaraSystem* System, const FString& OutputDir)
{
	if (!System)
	{
		return FString();
	}
	const FAgentNiagaraStackReader Reader(*System);
	FNiagaraExportStats Stats;

	FAgentAssetExport Result;
	Result.Name = System->GetName();
	Result.PackagePath = System->GetOutermost()->GetName();
	Result.ClassName = System->GetClass()->GetName();
	Result.Header = FString::Printf(TEXT("Path: %s · Class: %s · Emitters: %d"), *Result.PackagePath, *Result.ClassName, System->GetEmitterHandles().Num());

	const TArray<FAgentNiagaraGroup> SystemGroups = Reader.ReadSystemGroups();
	Stats.SystemModules = Stats.AddGroups(SystemGroups);
	Result.SummaryBody = SystemSection(*System) + UserParameterSection(*System)
		+ TEXT("## System stack\n") + FAgentNiagaraStackReader::Legend() + FAgentNiagaraStackReader::Render(SystemGroups);

	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		Result.Docs.Add(EmitterDoc(*System, Handle, Reader, Stats));
	}
	Result.Stats = Stats.IndexText(Result.Docs.Num());
	return AgentExportFiles::Write(System, Result, OutputDir);
}
