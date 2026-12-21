using UnrealBuildTool;

public class HorseGame : ModuleRules
{
    public HorseGame(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        RuntimeDependencies.Add("$(ProjectDir)/Content/Features/Neigh/*.pcm", StagedFileType.UFS);
        PrivateDependencyModuleNames.AddRange(new[] { "Slate", "SlateCore", "ApplicationCore", "ProceduralMeshComponent", "PhysicsCore", "EngineSettings", "RenderCore", "RHI" });
        // Feature code includes shared headers by module-relative path, e.g. "Foundation/PastureFeature.h".
        PublicIncludePaths.Add(ModuleDirectory);
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "InputCore" });
        // Online play: Online Services v2 (Auth, Lobbies), the EOS SDK for the one-time device ID and
        // Sockets for the EOS P2P address. The modules load on Linux even where EOS isn't set up.
        PrivateDependencyModuleNames.AddRange(new[] { "CoreOnline", "OnlineServicesInterface", "EOSShared", "EOSSDK", "Sockets" });
    }
}
