#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "InputCoreTypes.h"
#include "BSDevSettings.generated.h"

/**
 * The admin panel's key and numbers: [/Script/BrokenSky.BSDevSettings] in Config/DefaultGame.ini. Everything has a
 * default here, so the section may be missing. The panel's places, sets and tour are data: Content/BrokenSky/Data/
 * dev_panel.json (DataFile).
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Broken Sky: Admin panel"))
class BROKENSKY_API UBSDevSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	static const UBSDevSettings* Get() { return GetDefault<UBSDevSettings>(); }

	/** False: no key opens the panel and BSDev does nothing (the console command still answers that it is off). */
	UPROPERTY(EditAnywhere, Config, Category = "Panel")
	bool bEnabled = true;

	/** The key that opens and closes the panel. */
	UPROPERTY(EditAnywhere, Config, Category = "Panel")
	FKey OpenKey = EKeys::F1;

	/**
	 * In an unattended test run (-unattended with -BSTest=) the panel takes its keys and clicks only from the test's own
	 * script: a key or a mouse button that Windows itself holds down (a person at the desktop, another program) is left
	 * alone and logged. A player's game is never unattended, so this never touches play.
	 */
	UPROPERTY(EditAnywhere, Config, Category = "Panel")
	bool bLeaveDesktopAloneInTests = true;

	/** The panel's data under Content/BrokenSky/Data. */
	UPROPERTY(EditAnywhere, Config, Category = "Panel")
	FString DataFile = TEXT("dev_panel.json");

	/** The window's size in the interface's design pixels (1920 x 1080 at a scale of 1), and its distance from the picture's left edge. */
	UPROPERTY(EditAnywhere, Config, Category = "Panel")
	FVector2D WindowSize = FVector2D(940.0, 492.0);

	UPROPERTY(EditAnywhere, Config, Category = "Panel")
	float WindowLeft = 40.f;

	/** Every action and its answer in LogBrokenSky. */
	UPROPERTY(EditAnywhere, Config, Category = "Panel")
	bool bLog = true;

	// ------------------------------------------------------------------ the teleport

	/** How far from a place's point open ground is looked for (cm), as the game's own rule for a new hero's first step. */
	UPROPERTY(EditAnywhere, Config, Category = "Teleport")
	float OpenGroundSearchCm = 2400.f;

	/** The hero is held still where he was put until the place has loaded: at least this long (s)... */
	UPROPERTY(EditAnywhere, Config, Category = "Teleport")
	float HoldMinSeconds = 0.6f;

	/** ...for textures and meshes on their way at most this long (s), and for ground under him at most this long (s). */
	UPROPERTY(EditAnywhere, Config, Category = "Teleport")
	float HoldStreamingSeconds = 3.f;

	UPROPERTY(EditAnywhere, Config, Category = "Teleport")
	float HoldMaxSeconds = 20.f;

	/** The loading screen's move must come within this time (s); else it is given up and the queue goes on. */
	UPROPERTY(EditAnywhere, Config, Category = "Teleport")
	float CoverWaitSeconds = 20.f;

	/** A deck's top (a bridge, a tower) is looked for from this far over the place's height hint (cm). */
	UPROPERTY(EditAnywhere, Config, Category = "Teleport")
	float TopSearchCm = 1500.f;

	/** A place of demon-001's stones (dev_panel.json "demon"): he stands this far out on the side the stone's runes face
	 *  (cm), past its reach (demon.json stone_reach_cm), so nothing is offered to press until he steps up to it. 524 since
	 *  the stones grew three times (demon-stones-001, lane fx: the reach 384): 140 cm past it, as 400 was past the old 260. */
	UPROPERTY(EditAnywhere, Config, Category = "Teleport")
	float DemonStoneStandCm = 524.f;

	// ------------------------------------------------------------------ the cheats

	/** Flight's speed at a speed of 1 (cm/s) and how fast it stops when no key is held (cm/s/s). */
	UPROPERTY(EditAnywhere, Config, Category = "Cheats")
	float FlySpeed = 1800.f;

	UPROPERTY(EditAnywhere, Config, Category = "Cheats")
	float FlyBraking = 5000.f;

	/** In flight the camera's pitch beyond this (degrees) makes forward climb or sink. */
	UPROPERTY(EditAnywhere, Config, Category = "Cheats")
	float FlyPitchDeadZone = 12.f;

	/** The keys that climb and sink in flight. Sinking was X until 3 Dec 2026: X is the emote wheel's now (design point
	 *  6), and V is bound to nothing else (Z is photo mode's Alt+Z). */
	UPROPERTY(EditAnywhere, Config, Category = "Cheats")
	FKey FlyUpKey = EKeys::SpaceBar;

	UPROPERTY(EditAnywhere, Config, Category = "Cheats")
	FKey FlyDownKey = EKeys::V;

	/** Where a creature of the panel comes (cm in front of the hero). */
	UPROPERTY(EditAnywhere, Config, Category = "Cheats")
	float SpawnForwardCm = 700.f;

	/** Between getting off one mount and onto another (s): the game's getting off must be over. */
	UPROPERTY(EditAnywhere, Config, Category = "Cheats")
	float RemountSeconds = 1.5f;

	/** A change of body or mount waits at most this long (s) for him to stand on his feet; after it, it is not made. */
	UPROPERTY(EditAnywhere, Config, Category = "Cheats")
	float FootWaitSeconds = 6.f;
};
