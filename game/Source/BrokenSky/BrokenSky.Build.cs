using UnrealBuildTool;

public class BrokenSky : ModuleRules
{
	public BrokenSky(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"AIModule",
			"Json",
			"HTTP",
			"NavigationSystem",
			"GameplayTags",
			"ImageCore",
			"DeveloperSettings",
			"Niagara",
			"UMG",
			"Slate",
			"SlateCore",
			"RenderCore",
			"RHI",
			"ProceduralMeshComponent",
			"NetCore"
		});

		// Editor builds only: the small tools of BSDevLibrary for the editor's Python.
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "UnrealEd", "StatusBar" });
		}

		// Folders of the module, so a header is included by its file name.
		PublicIncludePaths.AddRange(new string[] {
			"BrokenSky",
			"BrokenSky/AIPlayers",
			"BrokenSky/Combat",
			"BrokenSky/Items",
			"BrokenSky/Creatures",
			"BrokenSky/Social",
			"BrokenSky/Core",
			"BrokenSky/Player",
			"BrokenSky/Save",
			"BrokenSky/UI",
			"BrokenSky/Mounts",
			"BrokenSky/Animation",
			"BrokenSky/NPCs",
			"BrokenSky/Quests",
			"BrokenSky/Audio",
			"BrokenSky/Movement",
			"BrokenSky/Effects",
			"BrokenSky/Photo",
			"BrokenSky/Light",
			"BrokenSky/Net",
			"BrokenSky/Stable",
			"BrokenSky/Runes",
			"BrokenSky/Travel",
			"BrokenSky/Demon",
			"BrokenSky/Party"
		});

		// Audio: the surface under a boot (physical materials) and the recording of the game's own output for tests.
		PrivateDependencyModuleNames.AddRange(new string[] {
			"PhysicsCore",
			"AudioMixer",
			"AudioMixerCore",
			"SignalProcessing",
			"AudioExtensions"
		});

		// Online: the line to the realm is encrypted with the engine's own packets (Source/BrokenSky/Net/BSNetLine.h).
		PrivateDependencyModuleNames.AddRange(new string[] { "PacketHandler", "AESGCMHandlerComponent" });
		PrivateIncludePathModuleNames.Add("PlatformCryptoTypes");
		PrivateDependencyModuleNames.AddRange(new[] { "PlatformCrypto", "PlatformCryptoContext" });

		// The loading screen: the engine's loading thread draws it while a level loads (Source/BrokenSky/UI/BSLoadingSubsystem.cpp).
		PrivateDependencyModuleNames.Add("MoviePlayer");
		// The landscape in every build: BSDevLibrary's tools in the editor, and the photo camera's still, which has
		// the grass made round the camera at once (time may stand still, and the landscape then makes none).
		PrivateDependencyModuleNames.Add("Landscape");

		// Compile the Linux player server with the same test commands stripped as the public game.
		bool PublicRealm = Target.Type == TargetType.Server && Target.Platform == UnrealTargetPlatform.Linux
			&& Target.Configuration == UnrealTargetConfiguration.Shipping;
		PublicDefinitions.Add("BS_PUBLIC_BUILD=" + (Target.Name == "BrokenSkyPublic" || PublicRealm ? "1" : "0"));
	}
}
