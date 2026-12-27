using UnrealBuildTool;
public class Caldeira : ModuleRules
{
    public Caldeira(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[]{"Core","CoreUObject","Engine"});
        PrivateDependencyModuleNames.AddRange(new[]{"Slate","SlateCore","WebBrowser","InputCore","HTTP","Json"});
    }
}
