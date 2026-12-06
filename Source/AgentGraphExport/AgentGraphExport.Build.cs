using UnrealBuildTool;

public class AgentGraphExport : ModuleRules
{
	public AgentGraphExport(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bUseUnity = false;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "Json", "Projects", "DeveloperSettings", "AssetRegistry",
			"Slate", "SlateCore", "UnrealEd", "ToolMenus", "ContentBrowser",
			"BlueprintGraph", "AnimGraph", "AnimGraphRuntime",
			"RigVM", "RigVMDeveloper",
			"Niagara", "NiagaraCore", "NiagaraEditor"
		});
	}
}
