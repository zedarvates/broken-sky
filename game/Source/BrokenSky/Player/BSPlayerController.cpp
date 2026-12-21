#include "BSPlayerController.h"
#include "GameFramework/CheatManager.h"
#include "Misc/OutputDeviceRedirector.h"
#include "DevTools/BSDevSubsystem.h"
#include "DevTools/BSDevSettings.h"
#include "Kismet/GameplayStatics.h"
#include "RenderTimer.h"
#include "RHI.h"
#include "BSHeroCharacter.h"
#include "BSActionAnimator.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "EngineUtils.h"
#include "BSGameSettings.h"
#include "Gear/BSGearSettings.h"
#include "Gear/BSWornComponent.h"
#include "BSGlideComponent.h"
#include "BSMountComponent.h"
#include "BSNet.h"
#include "BSNetAccount.h"
#include "BSNetPlayerComponent.h"
#include "BSNetRealm.h"
#include "BSPluginAdmin.h"
#include "BSNetTools.h"
#include "BSNetRequests.h"
#include "BSNetSettings.h"
#include "BSSwimComponent.h"
#include "BSQuestSubsystem.h"
#include "BSSpyglass.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSItemSettings.h"
#include "BSDraughtEffects.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSUISubsystem.h"
#include "BSKeyMap.h"
#include "BSText.h"
#include "BrokenSky.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InputComponent.h"
#include "InputCoreTypes.h"

ABSPlayerController::ABSPlayerController()
{
	bShowMouseCursor = true;
	bEnableClickEvents = false;
	bEnableMouseOverEvents = false;
	NetPlayer = CreateDefaultSubobject<UBSNetPlayerComponent>(TEXT("NetPlayer"));   // online only: Net/BSNetPlayerComponent.h
}

void ABSPlayerController::PawnLeavingGame()
{
	if (UBSNetRealm* Realm = UBSNetRealm::Get(this))
	{
		Realm->PlayerLeaves(this);
	}
	Super::PawnLeavingGame();
}

namespace
{
	/** The calls of the engine's own controller a client of this game makes as it is played: that he has his hero, his world
	 *  and its levels, where his camera is, and what the engine asks again when a packet of these was lost. */
	bool IsCallOfThisGame(const FName Name)
	{
		static const TSet<FName> Used = {
			TEXT("ServerAcknowledgePossession"), TEXT("ServerCheckClientPossession"), TEXT("ServerCheckClientPossessionReliable"),
			TEXT("ServerNotifyLoadedWorld"), TEXT("ServerUpdateLevelVisibility"), TEXT("ServerUpdateMultipleLevelsVisibility"),
			TEXT("ServerUpdateContainerVisibility"), TEXT("ServerUpdateCamera"), TEXT("ServerVerifyViewTarget"),
			TEXT("ServerSetSpectatorLocation"), TEXT("ServerShortTimeout") };
		return Used.Contains(Name);
	}
}

void ABSPlayerController::ProcessEvent(UFunction* Function, void* Parms)
{
	// (This game's own server calls none of these itself: what comes here with the flag comes from a client. Its respawn is
	// the hero standing up in his own body, never the engine's ServerRestartPlayer.)
	if (Function && Function->HasAnyFunctionFlags(FUNC_NetServer) && Function->GetOuter() == APlayerController::StaticClass()
		&& !IsCallOfThisGame(Function->GetFName()) && FBSNet::IsDedicatedServer(GetWorld()))
	{
		FBSNetRequests::Refuse(this, *(TEXT("engine.") + Function->GetName()), TEXT("a call of the engine's this game has no use for"));
		return;
	}
	Super::ProcessEvent(Function, Parms);
}

void ABSPlayerController::GetPlayerViewPoint(FVector& OutLocation, FRotator& OutRotation) const
{
	Super::GetPlayerViewPoint(OutLocation, OutRotation);
	const APawn* Hero = GetPawn();
	if (Hero && !IsLocalController() && FBSNet::IsDedicatedServer(GetWorld())
		&& (OutLocation.ContainsNaN() || FVector::DistSquared(OutLocation, Hero->GetActorLocation()) > FMath::Square(static_cast<double>(UBSNetSettings::Get()->CameraReach))))
	{
		Hero->GetActorEyesViewPoint(OutLocation, OutRotation);
	}
}

void ABSPlayerController::ServerUpdateCamera_Implementation(FVector_NetQuantize CamLoc, int32 CamPitchAndYaw)
{
	const APawn* Hero = GetPawn();
	if (FBSNet::IsDedicatedServer(GetWorld())
		&& (!Hero || CamLoc.ContainsNaN() || FVector::DistSquared(CamLoc, Hero->GetActorLocation()) > FMath::Square(static_cast<double>(UBSNetSettings::Get()->CameraReach))))
	{
		// (An honest client's camera is behind for a moment when the server moves his hero far: a trip, a return. With no
		// hero, while he loads, the server goes by the place it has for him itself.)
		FBSNetRequests::Refuse(this, TEXT("engine.camera"), Hero ? TEXT("his camera is too far from his hero") : TEXT("a camera with no hero"), true);
		return;
	}
	Super::ServerUpdateCamera_Implementation(CamLoc, CamPitchAndYaw);
}

void ABSPlayerController::ClientWasKicked_Implementation(const FText& KickReason)
{
	Super::ClientWasKicked_Implementation(KickReason);
	if (UBSNetAccount* Account = UBSNetAccount::Get(this))
	{
		Account->NoteSentAway(KickReason.ToString());
	}
}

void ABSPlayerController::BeginPlay()
{
	Super::BeginPlay();

	if (PlayerCameraManager)
	{
		PlayerCameraManager->ViewPitchMin = MinCameraPitch;
		PlayerCameraManager->ViewPitchMax = MaxCameraPitch;
	}

	// The pointer is free until a mouse button is held; then the view takes the mouse and hides it.
	FInputModeGameAndUI Mode;
	Mode.SetHideCursorDuringCapture(true);
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	SetInputMode(Mode);

	SetControlRotation(FRotator(-18.f, GetControlRotation().Yaw, 0.f));
	PlayCamera.Begin(*this);

	// The bag's things that do something of the hero's own (the whistle calls his mount): heard here, so that the
	// items need not know the mounts.
	if (UBSItemSubsystem* Items = UBSItemSubsystem::Get(this))
	{
		Items->OnInventoryReady.AddUniqueDynamic(this, &ABSPlayerController::HandleInventoryReady);
		if (UBSInventoryComponent* Bag = Items->GetPlayerInventory())
		{
			HandleInventoryReady(Bag);
		}
	}

	FString TestFile;
	if (FParse::Value(FCommandLine::Get(), TEXT("BSTest="), TestFile))
	{
		BSTest(TestFile);
	}
}

namespace BSPublicBuild
{
	/** Piece L: true in a public build, where the controller's test words that move, change or slow the hero do nothing,
	 * however they are reached (the judge's second read). Logs the refusal. */
	static bool Refuses(const TCHAR* Word)
	{
#if BS_PUBLIC_BUILD
		UE_LOG(LogBrokenSky, Warning, TEXT("%s: not in a public build"), Word);
		return true;
#else
		return false;
#endif
	}
}

bool ABSPlayerController::ProcessConsoleExec(const TCHAR* Cmd, FOutputDevice& Ar, UObject* Executor)
{
#if BS_PUBLIC_BUILD
	// Piece L (12 Dec 2026): the Exec words this game's controller declares are test words. A public build refuses them
	// whoever sends them (the command line, a widget, a script); the engine's own words go on as before. Code that calls
	// these functions directly is not affected.
	const TCHAR* Rest = Cmd;
	FString Word;
	if (FParse::Token(Rest, Word, false))
	{
		const UFunction* Function = FindFunction(FName(*Word));
		if (Function && Function->HasAnyFunctionFlags(FUNC_Exec) && Function->GetOwnerClass()->IsChildOf(ABSPlayerController::StaticClass()))
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("%s: not in a public build"), *Word);
			return true;
		}
	}
#endif
	return Super::ProcessConsoleExec(Cmd, Ar, Executor);
}

void ABSPlayerController::BSTest(const FString& File)
{
#if BS_PUBLIC_BUILD
	// Piece L (12 Dec 2026): a public build runs no test script, from the command line (-BSTest=) or anywhere else.
	UE_LOG(LogBrokenSky, Warning, TEXT("BSTest: a public build runs no test script (%s)"), *File);
#else
	FString Path = File;
	if (FPaths::IsRelative(Path))
	{
		Path = FPaths::Combine(FPaths::ProjectDir(), Path);
	}

	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *Path))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSTest: cannot read %s"), *Path);
		return;
	}

	TestSteps.Reset();
	for (const FString& Raw : Lines)
	{
		const FString Line = Raw.TrimStartAndEnd();
		if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
		{
			continue;
		}
		FString TimeText;
		FString Command;
		if (!Line.Split(TEXT(" "), &TimeText, &Command) || !TimeText.IsNumeric())
		{
			// An error, not a warning: a test with a skipped line (often its `quit`) is a broken test.
			UE_LOG(LogBrokenSky, Error, TEXT("BSTest: skipped line '%s' (want '<seconds> <command>')"), *Line);
			continue;
		}
		FTestStep Step;
		Step.Time = FCString::Atof(*TimeText);
		Step.Command = Command.TrimStartAndEnd();
		TestSteps.Add(Step);
	}
	TestSteps.StableSort([](const FTestStep& A, const FTestStep& B) { return A.Time < B.Time; });

	NextTestStep = 0;
	TestSeconds = 0.f;
	bTestRunning = TestSteps.Num() > 0;
	UE_LOG(LogBrokenSky, Display, TEXT("BSTest: %d steps from %s"), TestSteps.Num(), *Path);
#endif
}

float ABSPlayerController::GetSteerRate() const
{
	FBSPlayCameraParts Parts;
	if (const APawn* Hero = GetPawn())
	{
		Parts.Refresh(*Hero);
	}
	return FBSPlayCamera::SteerRateOf(*this, Parts);
}

float ABSPlayerController::SkipTestWait(float Lead)
{
	if (!bTestRunning || !TestSteps.IsValidIndex(NextTestStep))
	{
		return 0.f;
	}
	const float To = TestSteps[NextTestStep].Time - FMath::Max(Lead, 0.f);
	const float Jumped = FMath::Max(To - TestSeconds, 0.f);
	if (Jumped > 0.f)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSTest %.2f: what the script waited for is done; its clock jumps %.1f s to %.2f, before '%s'"), TestSeconds, Jumped, To, *TestSteps[NextTestStep].Command);
		TestSeconds = To;
	}
	return Jumped;
}

bool ABSPlayerController::SkipTestTo(const FString& Prefix, float Lead)
{
	if (!bTestRunning)
	{
		return false;
	}
	for (int32 Index = NextTestStep; Index < TestSteps.Num(); ++Index)
	{
		if (TestSteps[Index].Command.StartsWith(Prefix))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSTest %.2f: this part of the script has failed; %d of its lines are not run, and it goes on at %.2f with '%s'"), TestSeconds, Index - NextTestStep,
				TestSteps[Index].Time, *TestSteps[Index].Command);
			NextTestStep = Index;
			TestSeconds = FMath::Max(TestSteps[Index].Time - FMath::Max(Lead, 0.f), TestSeconds);
			return true;
		}
	}
	return false;
}

void ABSPlayerController::HoldTestUntil(TFunction<bool()> Done, float Gap, float Most, const FString& What, TFunction<void()> OnGiveUp)
{
	if (!bTestRunning || !Done)
	{
		return;
	}
	// (From the time of the line that asks, not the clock: a long frame may have run it late, with later lines.)
	FTestHold& Hold = TestHolds.AddDefaulted_GetRef();
	Hold.Done = MoveTemp(Done);
	Hold.From = (StepTimeRunning >= 0.f ? StepTimeRunning : TestSeconds) + FMath::Max(Gap, 0.f);
	Hold.Until = FPlatformTime::Seconds() + FMath::Max(Most, 0.f);
	Hold.What = What;
	Hold.OnGiveUp = MoveTemp(OnGiveUp);
}

bool ABSPlayerController::IsTestHeld(float StepTime, bool bEveryHold)
{
	// Lines from a hold's time on wait while it holds (the last line, every hold): the script's clock stays just
	// before them. A hold whose wait is seen over is taken away; one past its time is given up.
	bool bHeld = false;
	for (int32 Index = TestHolds.Num() - 1; Index >= 0; --Index)
	{
		FTestHold& Hold = TestHolds[Index];
		const bool bOver = Hold.Done();
		if (!bOver && FPlatformTime::Seconds() < Hold.Until)
		{
			if (StepTime >= Hold.From || bEveryHold)
			{
				if (Hold.HeldSince <= 0.0)
				{
					Hold.HeldSince = FPlatformTime::Seconds();
					UE_LOG(LogBrokenSky, Display, TEXT("BSTest %.2f: the script waits for %s"), Hold.From, *Hold.What);
				}
				TestSeconds = FMath::Min(TestSeconds, Hold.From - 0.001f);
				bHeld = true;
			}
			continue;
		}
		if (Hold.HeldSince > 0.0)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSTest %.2f: the script waited %.2f s for %s%s"), Hold.From, FPlatformTime::Seconds() - Hold.HeldSince, *Hold.What,
				bOver ? TEXT("") : TEXT(", and goes on without it"));
		}
		TFunction<void()> GiveUp = bOver ? nullptr : MoveTemp(Hold.OnGiveUp);
		TestHolds.RemoveAt(Index);
		if (GiveUp)
		{
			GiveUp();
		}
	}
	return bHeld;
}

void ABSPlayerController::TickTestScript(float DeltaTime)
{
	TestSeconds += DeltaTime;
	// The holds are looked at every frame, whether a line is due or not: one whose time is up is given up then.
	IsTestHeld(TNumericLimits<float>::Lowest());
	// (A quit, and the script's last line, wait for every hold: none is left open when the script ends.)
	auto IsLast = [this](int32 Step) { return Step == TestSteps.Num() - 1 || TestSteps[Step].Command == TEXT("quit"); };
	while (bTestRunning && NextTestStep < TestSteps.Num() && TestSteps[NextTestStep].Time <= TestSeconds && !IsTestHeld(TestSteps[NextTestStep].Time, IsLast(NextTestStep)))
	{
		const FString Command = TestSteps[NextTestStep].Command;
		StepTimeRunning = TestSteps[NextTestStep].Time;
		++NextTestStep;
		UE_LOG(LogBrokenSky, Display, TEXT("BSTest %.2f: %s"), TestSeconds, *Command);

		if (Command.StartsWith(TEXT("shot ")))
		{
			const FString Name = Command.Mid(5).TrimStartAndEnd();
			const FString File = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Tests"), Name + TEXT(".png")));
			FScreenshotRequest::RequestScreenshot(File, true, false);
			// A picture is taken when this frame is drawn: the lines after it wait for the next frame, so a slow frame
			// (one of 0.75 s took the glove off before its picture, chars-update-001) cannot change what it shows.
			StepTimeRunning = -1.f;
			break;
		}
		else if (Command == TEXT("quit"))
		{
			bTestRunning = false;
			FPlatformMisc::RequestExit(false);
		}
		else
		{
#if UE_WITH_CHEAT_MANAGER && !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD
			// Use the registered UI test extension for repeated single commands. ConsoleCommand
			// would probe the console variable registry (and miss) on every click, key or cut check.
			const bool bUITestCommand = Command.StartsWith(TEXT("BSUIClick ")) || Command.StartsWith(TEXT("BSUIKey "))
				|| Command.StartsWith(TEXT("BSUICuts "));
			if (bUITestCommand && CheatManager && !Command.Contains(TEXT("|"))
				&& CheatManager->ProcessConsoleExec(*Command, *GLog, this))
			{
				StepTimeRunning = -1.f;
				continue;
			}
#endif
			ConsoleCommand(Command, true);
		}
		StepTimeRunning = -1.f;
	}
	if (NextTestStep >= TestSteps.Num() && (TestHolds.Num() == 0 || !IsTestHeld(TNumericLimits<float>::Max(), true)))
	{
		bTestRunning = false;
	}
}

bool ABSPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
	if (Params.Key == EKeys::F10 && IsLocalController())
	{
		if (UBSPluginAdmin* Panel = GetWorld()->GetSubsystem<UBSPluginAdmin>())
		{
			if (Params.Event == IE_Pressed)
			{
				Panel->Toggle(bTestRunning);
			}
			return true;
		}
	}
	const bool bCanOpenDevPanel = GetNetMode() == NM_Standalone
#if !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD
		|| FBSNetTools::TestsAllowed()
#endif
		;
	if (Params.Key == UBSDevSettings::Get()->OpenKey && UBSDevSubsystem::IsPanelAllowed()
		&& IsLocalController() && bCanOpenDevPanel)
	{
		if (UBSDevSubsystem* Dev = UBSDevSubsystem::Get(this))
		{
			if (Params.Event == IE_Pressed)
			{
				Dev->OnOpenKey();
			}
			return true;
		}
	}
	return Super::InputKey(Params);
}

void ABSPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();

	// The mouse's wheel stays the camera's (UBSKeyMap::FixedKeys). Every other key here is the player's own: an Enhanced
	// Input action of the key map (controls-001), so a key changed in the Controls tab changes it at once.
	InputComponent->BindKey(EKeys::MouseScrollUp, IE_Pressed, this, &ABSPlayerController::OnZoomIn);
	InputComponent->BindKey(EKeys::MouseScrollDown, IE_Pressed, this, &ABSPlayerController::OnZoomOut);
	UBSKeyMap::Bind(this, InputComponent, EBSKey::Jump, ETriggerEvent::Started, this, &ABSPlayerController::OnJumpPressed);
	UBSKeyMap::Bind(this, InputComponent, EBSKey::Jump, ETriggerEvent::Completed, this, &ABSPlayerController::OnJumpReleased);
	UBSKeyMap::Bind(this, InputComponent, EBSKey::AutoRun, ETriggerEvent::Started, this, &ABSPlayerController::OnToggleAutoRun);
	UBSKeyMap::Bind(this, InputComponent, EBSKey::Mount, ETriggerEvent::Started, this, &ABSPlayerController::OnToggleMount);
	if (UBSKeyMap* Keys = UBSKeyMap::Get(this))
	{
		Keys->ApplyTo(this);
	}
}

void ABSPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);

	// A key that nobody holds any more is let go before anything below asks for it.
	KeyWatch.Tick(*this, DeltaTime, bTestRunning);

	if (bTestRunning)
	{
		TickTestScript(DeltaTime);
	}

	if (PerfSecondsLeft > 0.f)
	{
		PerfFrames.Add(FApp::GetDeltaTime() * 1000.f);
		// The engine's own counters of the frame before (what `stat unit` smooths): where the time went.
		PerfGame.Add(FPlatformTime::ToMilliseconds(GGameThreadTime));
		PerfRender.Add(FPlatformTime::ToMilliseconds(GRenderThreadTime));
		PerfGpu.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)));
		PerfSecondsLeft -= FApp::GetDeltaTime();
		if (PerfSecondsLeft <= 0.f && PerfFrames.Num() > 0)
		{
			PerfFrames.Sort();
			PerfGame.Sort();
			PerfRender.Sort();
			PerfGpu.Sort();
			const int32 Count = PerfFrames.Num();
			const float Median = PerfFrames[Count / 2];
			const float P95 = PerfFrames[FMath::Min(Count - 1, FMath::FloorToInt32(Count * 0.95f))];
			// A frame is as long as the slowest of the three: game_ms or render_ms high with a low gpu_ms is the
			// CPU (the scene's own work, or another chat's jobs on the machine); gpu_ms high is the picture.
			UE_LOG(LogBrokenSky, Display, TEXT("BSPerf frames=%d median_ms=%.2f p95_ms=%.2f worst_ms=%.2f median_fps=%.1f | game_ms=%.2f render_ms=%.2f gpu_ms=%.2f"),
				Count, Median, P95, PerfFrames.Last(), Median > 0.f ? 1000.f / Median : 0.f,
				PerfGame[Count / 2], PerfRender[Count / 2], PerfGpu[Count / 2]);
			PerfFrames.Reset();
			PerfGame.Reset();
			PerfRender.Reset();
			PerfGpu.Reset();
		}
	}

	APawn* Owned = GetPawn();
	IBSHeroPawn* Body = Cast<IBSHeroPawn>(Owned);
	ACharacter* Hero = Body ? Cast<ACharacter>(Owned) : nullptr;
	if (!Hero)
	{
		return;
	}

	bool bLeftMouse = IsInputKeyDown(EKeys::LeftMouseButton);
	bool bRightMouse = IsInputKeyDown(EKeys::RightMouseButton);

	// The mouse turns the camera while a button is held (BSPlayCamera.h says what each button does). After a hold
	// that was cancelled (the window or the picture lost the mouse) the camera reads both as up until a fresh press.
	PlayCamera.TickLook(*this, bLeftMouse, bRightMouse, DeltaTime);

	// Through a spyglass: what the mouse turned turns the glass, and the hero stands where he is. No key moves or
	// turns him, the camera does not come round behind him, and a test's drive ends.
	if (UBSSpyglassSubsystem* Glass = UBSSpyglassSubsystem::Get(this); Glass && Glass->IsOpen())
	{
		Glass->TickLook(*this, DeltaTime);
		bAutoRun = false;
		DriveSecondsLeft = 0.f;
		Body->MoveByFacing(0.f, 0.f);
		return;
	}

	// A dead hero lies still: the mouse still turns the camera, but no key and no mouse button moves or turns the body.
	if (const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero); Unit && Unit->IsDead())
	{
		bAutoRun = false;
		DriveSecondsLeft = 0.f;   // a test's drive ends with the hero, it does not wait for it to stand up
		return;
	}

	// Keys.
	float Forward = 0.f;
	float Right = 0.f;
	float Turn = 0.f;

	// The player's own keys (UBSKeyMap: W or the up arrow until he changes them).
	const UBSKeyMap* KeyMap = UBSKeyMap::Get(this);
	auto Held = [this, KeyMap](EBSKey Key) { return KeyMap && KeyMap->IsDown(this, Key); };
	if (Held(EBSKey::MoveForward)) { Forward += 1.f; }
	if (Held(EBSKey::MoveBack)) { Forward -= 1.f; }
	if (Held(EBSKey::StrafeLeft)) { Right -= 1.f; }
	if (Held(EBSKey::StrafeRight)) { Right += 1.f; }

	float Sideways = 0.f;
	if (Held(EBSKey::TurnLeft)) { Sideways -= 1.f; }
	if (Held(EBSKey::TurnRight)) { Sideways += 1.f; }
	if (bRightMouse)
	{
		Right += Sideways;   // steering with the mouse: A and D strafe
	}
	else
	{
		Turn += Sideways;
	}

	if (bLeftMouse && bRightMouse) { Forward = 1.f; }

	// Auto-run holds forward until a forward or back key is pressed.
	if (Forward != 0.f && !(bLeftMouse && bRightMouse)) { bAutoRun = false; }
	if (bAutoRun) { Forward = 1.f; }

	// The test drive adds its intent.
	if (DriveSecondsLeft > 0.f)
	{
		DriveSecondsLeft -= DeltaTime;
		Forward += DriveForward;
		Right += DriveRight;
		Turn += DriveTurn;
	}

	// His facing (the right button steers, else the turn keys) and the camera's slow return behind a hero who moves.
	PlayCamera.TickSteer(*this, *Hero, *Body, Forward, Right, Turn, DeltaTime);

	// No hand on him (no key moves or turns him, the right button is up): he turns to the foe his attack is on, at the
	// keys' own rate, so one who has run round his foe and stops does not strike it with his back to it (task
	// combat-001; UBSCombatSettings::bPlayerTurnsToFoe). The camera stays where it is; any key has him again at once.
	if (Forward == 0.f && Right == 0.f && Turn == 0.f && !bRightMouse && !PlayCamera.IsSteering() && !Body->IsSeatLocked())
	{
		const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
		if (const UBSCombatComponent* Foe = Unit ? Unit->GetFoeToFace() : nullptr)
		{
			const UBSGlideComponent* Glide = Hero->FindComponentByClass<UBSGlideComponent>();
			const FVector To = Foe->GetUnitLocation() - Hero->GetActorLocation();
			if (!(Glide && Glide->IsGliding()) && To.SizeSquared2D() > FMath::Square(20.0))
			{
				Body->SetFacingYaw(FMath::FixedTurn(Body->GetFacingYaw(), static_cast<float>(To.Rotation().Yaw), KeyTurnRate * Body->GetTurnRateShare() * DeltaTime));
			}
		}
	}

	// A swimming head (the Dreamer's Draught, dreamer-001): his steps drift a little sideways while he walks; he can steer
	// against it. His own input, so the server and the other players see the crooked path he walks.
	if (const UBSDraughtEffects* Draughts = UBSDraughtEffects::Get(this))
	{
		Right = FMath::Clamp(Right + Draughts->DriftFor(Hero, Forward, Right), -1.f, 1.f);
	}

	Body->MoveByFacing(Forward, Right);
}

void ABSPlayerController::OnZoomIn()
{
	if (IBSHeroPawn* Hero = Cast<IBSHeroPawn>(GetPawn())) { Hero->AddZoom(1.f); }
}

void ABSPlayerController::OnZoomOut()
{
	if (IBSHeroPawn* Hero = Cast<IBSHeroPawn>(GetPawn())) { Hero->AddZoom(-1.f); }
}

void ABSPlayerController::OnJumpPressed()
{
	// In the air the key is the glider's: it opens the wing (if he has one and is high enough) or closes it.
	if (UBSGlideComponent* Glide = GetPawn() ? GetPawn()->FindComponentByClass<UBSGlideComponent>() : nullptr; Glide && Glide->ToggleFromKey())
	{
		return;
	}
	if (ACharacter* Body = GetCharacter()) { Body->Jump(); }
}

void ABSPlayerController::OnJumpReleased()
{
	if (ACharacter* Body = GetCharacter()) { Body->StopJumping(); }
}

void ABSPlayerController::OnToggleAutoRun()
{
	bAutoRun = !bAutoRun;
}

void ABSPlayerController::BSDrive(float Forward, float Right, float Turn, float Seconds)
{
	DriveForward = FMath::Clamp(Forward, -1.f, 1.f);
	DriveRight = FMath::Clamp(Right, -1.f, 1.f);
	DriveTurn = FMath::Clamp(Turn, -1.f, 1.f);
	DriveSecondsLeft = FMath::Max(Seconds, 0.f);
}

void ABSPlayerController::BSLook(float Yaw, float Pitch)
{
	SetControlRotation(FRotator(FMath::Clamp(Pitch, MinCameraPitch, MaxCameraPitch), Yaw, 0.f));
}

void ABSPlayerController::BSStop()
{
	DriveSecondsLeft = 0.f;
	bAutoRun = false;
}

void ABSPlayerController::BSJump()
{
	if (ACharacter* Body = GetCharacter()) { Body->Jump(); }
	else { UE_LOG(LogBrokenSky, Error, TEXT("BSJump: the player has no hero")); }
}

void ABSPlayerController::OnToggleMount()
{
	UBSMountComponent* Mount = GetPawn() ? GetPawn()->FindComponentByClass<UBSMountComponent>() : nullptr;
	if (!Mount)
	{
		return;
	}
	// The one call the key, the bar's button and Oswin's Whistle share (UBSMountComponent::CallFromPlayer): his own
	// mount, once the quests say he may ride. A refusal is said (no mount yet; a fight, a fall, deep water).
	const EBSMountCall Did = Mount->CallFromPlayer();
	if (Did == EBSMountCall::NotYet || Did == EBSMountCall::Refused)
	{
		if (UBSUISubsystem* UI = UBSUISubsystem::Get(this))
		{
			UI->ShowError(Did == EBSMountCall::NotYet && !Mount->GetNotYetText().IsEmpty() ? Mount->GetNotYetText() : FString(BSLOC("You cannot mount now")));
		}
	}
}

void ABSPlayerController::HandleInventoryReady(UBSInventoryComponent* Inventory)
{
	// Another body for the same hero brings another bag (UBSItemSubsystem::HandlePlayerReady).
	if (UBSInventoryComponent* Old = BoundBag.Get())
	{
		Old->OnItemUsed.RemoveDynamic(this, &ABSPlayerController::HandleItemUsed);
	}
	BoundBag = Inventory;
	if (Inventory)
	{
		Inventory->OnItemUsed.AddUniqueDynamic(this, &ABSPlayerController::HandleItemUsed);
	}
}

void ABSPlayerController::HandleItemUsed(FName ItemId, int32 Slot)
{
	// Oswin's Whistle (the kind mount_call) does what H does: it calls his mount, or sends it off. Until 30 Nov 2026
	// using it did nothing: the bag fired its event and nobody listened.
	static const FName MountCall(TEXT("mount_call"));
	FBSItemSpec Spec;
	if (BoundBag.IsValid() && BoundBag->GetItemSpec(ItemId, Spec) && Spec.Kind == MountCall)
	{
		OnToggleMount();
	}
	// A thing that shows pictures (quests-002: the treasure map): its window opens.
	if (BoundBag.IsValid() && Spec.Pictures.Num() > 0)
	{
		if (UBSUISubsystem* UI = UBSUISubsystem::Get(this))
		{
			UI->OpenPictures(ItemId);
		}
	}
	// A toy whose use is an emote (the Wishing Coin's wish): played as the chat's command plays it (task items-001).
	if (const FName* Emote = UBSItemSettings::Get()->ToyEmotes.Find(ItemId))
	{
		if (UBSUISubsystem* UI = UBSUISubsystem::Get(this))
		{
			UI->PlayPlayerEmote(*Emote);
		}
	}
}

void ABSPlayerController::BSMount(FName MountId)
{
	if (BSPublicBuild::Refuses(TEXT("BSMount")))
	{
		return;
	}
	if (UBSMountComponent* Mount = GetPawn() ? GetPawn()->FindComponentByClass<UBSMountComponent>() : nullptr)
	{
		const FName Id = MountId.IsNone() ? UBSGameSettings::Get()->DefaultMountId : MountId;
		const bool bOk = Mount->MountById(Id);
		UE_LOG(LogBrokenSky, Display, TEXT("BSMount %s: %s"), *Id.ToString(), bOk ? TEXT("getting on") : TEXT("refused"));
		// The admin panel's mounts come this way: a refusal (a fight, a fall, deep water) is said as the H key says it.
		if (!bOk)
		{
			if (UBSUISubsystem* UI = UBSUISubsystem::Get(this))
			{
				UI->ShowError(BSLOC("You cannot mount now"));
			}
		}
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSMount: the player has no hero"));
	}
}

void ABSPlayerController::BSDismount()
{
	if (UBSMountComponent* Mount = GetPawn() ? GetPawn()->FindComponentByClass<UBSMountComponent>() : nullptr)
	{
		Mount->Dismount();
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSDismount: the player has no hero"));
	}
}

void ABSPlayerController::BSTeleport(float X, float Y, float Z, float Yaw)
{
	if (BSPublicBuild::Refuses(TEXT("BSTeleport")))
	{
		return;
	}
	if (ACharacter* Hero = IBSHeroPawn::CharacterOf(GetPawn()))
	{
		Hero->SetActorLocation(FVector(X, Y, Z), false, nullptr, ETeleportType::TeleportPhysics);
		Cast<IBSHeroPawn>(Hero)->SetFacingYaw(Yaw);
		Hero->SetActorRotation(FRotator(0.f, Yaw, 0.f));
		SetControlRotation(FRotator(GetControlRotation().Pitch, Yaw, 0.f));
		Hero->GetCharacterMovement()->StopMovementImmediately();
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSTeleport: the player has no hero"));
	}
}

void ABSPlayerController::BSPerf(float Seconds)
{
	PerfFrames.Reset();
	PerfGame.Reset();
	PerfRender.Reset();
	PerfGpu.Reset();
	PerfSecondsLeft = FMath::Max(Seconds, 0.5f);
}

void ABSPlayerController::BSSlomo(float Rate)
{
	if (BSPublicBuild::Refuses(TEXT("BSSlomo")))
	{
		return;
	}
	const float Clamped = FMath::Clamp(Rate, 0.02f, 4.f);
	UGameplayStatics::SetGlobalTimeDilation(this, Clamped);
	UE_LOG(LogBrokenSky, Display, TEXT("BSSlomo: the game runs at %.0f percent of its speed"), Clamped * 100.f);
}

void ABSPlayerController::BSBody(const FString& Race, const FString& Sex, FName ClassId)
{
	if (BSPublicBuild::Refuses(TEXT("BSBody")))
	{
		return;
	}
	ACharacter* Hero = IBSHeroPawn::CharacterOf(GetPawn());
	IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero);
	if (!Hero)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSBody: the player has no hero"));
		return;
	}
	FBSHeroIdentity Who = Body->GetIdentity();
	Who.RaceId = FName(*Race.ToLower());
	Who.bFemale = Sex.StartsWith(TEXT("f"), ESearchCase::IgnoreCase) || Sex.StartsWith(TEXT("w"), ESearchCase::IgnoreCase);
	if (!ClassId.IsNone())
	{
		Who.ClassId = ClassId;
	}
	Body->SetIdentity(Who);
	const bool bListed = UBSGameSettings::Get()->FindHeroBody(Who.RaceId, Who.bFemale) != nullptr;
	UE_LOG(LogBrokenSky, Display, TEXT("BSBody race=%s sex=%s class=%s mesh=%s stride=%.3f%s"), *Who.RaceId.ToString(), Who.bFemale ? TEXT("f") : TEXT("m"),
		*Who.ClassId.ToString(), *GetNameSafe(Hero->GetMesh()->GetSkeletalMeshAsset()), Body->GetStrideScale(),
		bListed ? TEXT("") : TEXT(" (NO BODY LISTED for this race and sex: the default body)"));
}

void ABSPlayerController::BSBodies()
{
	const UBSGameSettings* Settings = UBSGameSettings::Get();
	int32 Heroes = 0;
	int32 Faults = 0;
	for (TActorIterator<ABSHeroCharacter> It(GetWorld()); It; ++It)
	{
		const ABSHeroCharacter* Hero = *It;
		if (Hero->ActorHasTag(TEXT("NPC")))
		{
			continue;   // the zone's people wear what npc_bodies.json gives them
		}
		const FBSHeroIdentity& Who = Hero->Identity;
		const FBSHeroBody* Row = Settings->FindHeroBody(Who.RaceId, Who.bFemale);
		const USkeletalMesh* Worn = Hero->GetMesh()->GetSkeletalMeshAsset();
		const bool bMeshFault = !Row || !Worn || Row->Mesh.GetAssetName() != Worn->GetName();
		// A body in parts: the head of the right name is not enough, every part must be drawn or under a worn piece.
		// (And a part that goes with another's place, the foot's cuff: drawn while both its places are bare, else not.)
		int32 Parts = 0, Bare = 0, Under = 0, Wrong = 0;
		const UBSWornComponent* WornParts = Hero->FindComponentByClass<UBSWornComponent>();
		const bool bPartsFault = !bMeshFault && !(WornParts && WornParts->CountParts(Parts, Bare, Under, nullptr, &Wrong) && Bare + Under == Parts && Wrong == 0);
		const bool bFault = bMeshFault || bPartsFault;
		++Heroes;
		Faults += bFault ? 1 : 0;
		UE_LOG(LogBrokenSky, Display, TEXT("BSBodies %s: %s %s %s wears %s%s"), Who.bIsPlayer || Hero == GetPawn() ? TEXT("the player") : *Who.Name,
			*Who.RaceId.ToString(), Who.bFemale ? TEXT("f") : TEXT("m"), *Who.ClassId.ToString(), *GetNameSafe(Worn),
			!Row ? TEXT(" FAULT: no body listed for this race and sex") : bMeshFault ? TEXT(" FAULT: not the mesh its row names")
			: bPartsFault ? *FString::Printf(TEXT(" FAULT: its parts are not all drawn or covered (%d parts, %d bare, %d under, %d cuff part(s) wrong)"), Parts, Bare, Under, Wrong) : TEXT(""));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSBodies: %d heroes in the body of their race and sex, %d faults"), Heroes - Faults, Faults);
}

void ABSPlayerController::BSGear(FName Id, int32 Drawn)
{
	if (BSPublicBuild::Refuses(TEXT("BSGear")))
	{
		return;
	}
	ACharacter* Hero = IBSHeroPawn::CharacterOf(GetPawn());
	IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero);
	if (!Hero)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSGear: the player has no hero"));
		return;
	}
	FBSClassGear Arms;
	const FName ClassId = Body->GetIdentity().ClassId;
	const FBSWeaponLook* Look = Id.IsNone() ? nullptr : UBSGearSettings::LookOf(Id);
	if (Look && Look->bOffHand)
	{
		// One of the shields (shields-001) in the other hand, with the weapon he holds now (else his class's row).
		FBSCarriedPiece Main;
		if (!(Body->GetCarriedPiece(EBSGearSlot::MainHand, Main) && UBSGearSettings::MakePieces(ClassId, Main.ItemId, Arms)))
		{
			if (const FBSClassGear* Own = UBSGameSettings::Get()->FindGear(ClassId))
			{
				Arms = *Own;
			}
		}
		if (UBSGearSettings::MakeOffHand(ClassId, Id, Arms.OffHand))
		{
			Arms.Id = Id;
			Body->SetGearId(FName());
			Body->SetGearPieces(Arms);
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSGear: %s is a shield his class (%s) does not carry"), *Id.ToString(), *ClassId.ToString());
		}
	}
	else if (!Id.IsNone() && Look && UBSGearSettings::MakePieces(ClassId, Id, Arms))
	{
		// One of the weapons (weapons-001) alone, on the sockets of its kind: no shield with a sword, as a bare back asks.
		Arms.Id = Id;
		Body->SetGearId(FName());   // pieces show only while no row is asked for by id
		Body->SetGearPieces(Arms);
	}
	else if (!Id.IsNone())
	{
		Body->SetGearId(Id == FName(TEXT("class")) ? FName() : Id);
	}
	if (Drawn >= 0)
	{
		Body->SetWeaponsDrawn(Drawn > 0);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSGear %s body=%s"), *Body->DescribeGear(), *GetNameSafe(Hero->GetMesh()->GetSkeletalMeshAsset()));
}

void ABSPlayerController::BSGearExpect(const FString& What, const FString& Value, FName Clip)
{
	const ACharacter* Hero = IBSHeroPawn::CharacterOf(GetPawn());
	const IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero);
	if (!Body)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSGearExpect: the player has no hero"));
		return;
	}
	FString Is;
	bool bYes = false;
	FString Asked = Value;
	if (What.Equals(TEXT("take"), ESearchCase::IgnoreCase))
	{
		// How the main piece last changed socket: keyed, short, plain, cut or now, and the clip (the bow's own way).
		Is = Body->GetLastGearTake();
		TArray<FString> Words;
		Is.ParseIntoArrayWS(Words);
		bYes = Words.Num() >= 2 && Words[0].Equals(Value, ESearchCase::IgnoreCase)
			&& (Clip.IsNone() || Words[1].Equals(Clip.ToString(), ESearchCase::IgnoreCase));
		Asked = Clip.IsNone() ? Value : FString::Printf(TEXT("%s %s"), *Value, *Clip.ToString());
	}
	else if (What.Equals(TEXT("lean"), ESearchCase::IgnoreCase))
	{
		// The piece in the other hand: how far its longest side leans from upright now, at most Value degrees (a tall
		// shield laid flat is near 90; polish-002 item 11). Its longest side is read off its mesh's own box.
		FBSCarriedPiece Piece;
		const UStaticMeshComponent* Found = nullptr;
		if (Body->GetCarriedPiece(EBSGearSlot::OffHand, Piece) && Piece.Mesh)
		{
			TArray<UStaticMeshComponent*> Parts;
			Hero->GetComponents<UStaticMeshComponent>(Parts);
			for (const UStaticMeshComponent* Part : Parts)
			{
				if (Part->GetStaticMesh() == Piece.Mesh && Part->GetAttachSocketName() == Piece.Socket && Part->IsVisible())
				{
					Found = Part;
					break;
				}
			}
		}
		if (!Found)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSGearExpect lean %s: NO, there is no piece in the other hand"), *Value);
			return;
		}
		const FVector Size = Piece.Mesh->GetBoundingBox().GetSize();
		const EAxis::Type Long = (Size.Z >= Size.X && Size.Z >= Size.Y) ? EAxis::Z : (Size.Y >= Size.X ? EAxis::Y : EAxis::X);
		const FVector Axis = Found->GetComponentTransform().GetUnitAxis(Long);
		const float Lean = static_cast<float>(FMath::RadiansToDegrees(FMath::Acos(FMath::Min(FMath::Abs(Axis.Z), 1.0))));
		Is = FString::Printf(TEXT("%.0f degrees (%s on %s)"), Lean, *GetNameSafe(Piece.Mesh), *Piece.Socket.ToString());
		bYes = Lean <= FCString::Atof(*Value);
	}
	else if (What.Equals(TEXT("clip"), ESearchCase::IgnoreCase))
	{
		// The hero plays this action now, on the whole body or from the spine up (its Upper cut): the rush test's proof
		// that the clip it measures is the one the skill asked for.
		const IBSActionAnimator* Anim = Hero->GetMesh() ? Cast<IBSActionAnimator>(Hero->GetMesh()->GetAnimInstance()) : nullptr;
		const FName Whole(*Value);
		const FName Upper(*(Value + TEXT("Upper")));
		const bool bWhole = Anim && Anim->IsActionPlaying(Whole);
		const bool bUpper = Anim && Anim->IsActionPlaying(Upper);
		Is = bWhole ? Value : bUpper ? Upper.ToString() : FString(TEXT("not playing"));
		bYes = bWhole || bUpper;
	}
	else if (What.Equals(TEXT("fall"), ESearchCase::IgnoreCase))
	{
		// The piece in his right hand turned in the grip now while he is dead (pig-fall-001), as the piece sits on its
		// socket; always a NO with no visible piece there. Value: degrees (within one of the turn now), "<low>..<high>"
		// (the turn now between them: a turn on its way), "<x>,<y>,<z>" (the turn now within a degree of
		// FQuat(X, x) * FQuat(Y, y) * FQuat(Z, z), which tells a turn the other way from the right one) or "whole" (his
		// body's whole turn, which must be more than a degree). Anything else is a NO, not a 0.
		FQuat Now, Whole;
		const bool bPiece = Body->GetGearFallTurn(Now, Whole);
		const double NowDeg = FMath::RadiansToDegrees(Now.AngularDistance(FQuat::Identity));
		const double WholeDeg = FMath::RadiansToDegrees(Whole.AngularDistance(FQuat::Identity));
		TArray<FString> Parts;
		bool bRead = true;
		auto Number = [&bRead](const FString& Text) { bRead &= Text.IsNumeric(); return FCString::Atod(*Text); };
		if (Value.Equals(TEXT("whole"), ESearchCase::IgnoreCase))
		{
			bYes = WholeDeg > 1.0 && FMath::RadiansToDegrees(Now.AngularDistance(Whole)) <= 1.0;
		}
		else if (Value.ParseIntoArray(Parts, TEXT(","), false) == 3)
		{
			const FQuat Wanted = FQuat(FVector::XAxisVector, FMath::DegreesToRadians(Number(Parts[0])))
				* FQuat(FVector::YAxisVector, FMath::DegreesToRadians(Number(Parts[1])))
				* FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(Number(Parts[2])));
			bYes = bRead && FMath::RadiansToDegrees(Now.AngularDistance(Wanted)) <= 1.0;
		}
		else if (FString Low, High; Value.Split(TEXT(".."), &Low, &High))
		{
			const double LowDeg = Number(Low);
			const double HighDeg = Number(High);
			bYes = bRead && NowDeg >= LowDeg && NowDeg <= HighDeg;
		}
		else
		{
			bYes = FMath::Abs(NowDeg - Number(Value)) <= 1.0 && bRead;
		}
		bYes &= bPiece;
		Is = !bPiece ? FString(TEXT("no visible piece on his right hand's socket"))
			: !bRead ? FString::Printf(TEXT("%.1f degrees of %.1f, and \"%s\" is not a number"), NowDeg, WholeDeg, *Value)
			: FString::Printf(TEXT("%.1f degrees of %.1f"), NowDeg, WholeDeg);
	}
	else if (What.Equals(TEXT("death"), ESearchCase::IgnoreCase))
	{
		// The death fix laid on now (pig-fall-002, BSDeathFix.h): Value is "<left arm's set>,<right arm's set>,<body's set>",
		// each a set's name or none, as UBSHeroAnimInstance::DescribeDeathFix begins.
		const IBSActionAnimator* Anim = Hero->GetMesh() ? Cast<IBSActionAnimator>(Hero->GetMesh()->GetAnimInstance()) : nullptr;
		Is = Anim ? Anim->DescribeDeathFix() : FString();
		FString Names;
		Is.Split(TEXT(" "), &Names, nullptr);
		bYes = !Is.IsEmpty() && Names.Equals(Value, ESearchCase::IgnoreCase);
		if (Is.IsEmpty())
		{
			Is = TEXT("a body with no death fix");
		}
	}
	else if (What.Equals(TEXT("ground"), ESearchCase::IgnoreCase))
	{
		// His lowest joint over the ground under it now, centimetres (pig-fall-002): each bone of his body against a
		// line straight down through it onto the world's static ground (his own body left out; the root and the
		// cloak's swaying chains are not counted). Value is
		// "<low>..<high>", or "<low>..<high>/<joint>+<joint>..." for a known fault in those joints: then the lowest of every
		// other joint must also be at least 0 (on or over the ground), and the line gives it too. A joint lies inside the body, so a body lying on the ground has its lowest joints a few
		// centimetres over it; a joint under the ground is a negative number. The line also tells how the ground under
		// that joint lies against the ground under his feet (a slope: the fall is made for flat ground). The line starts
		// 150 cm over the joint, so ask it on open ground: under a roof or a bridge it would find that.
		USkeletalMeshComponent* Mesh = Hero->GetMesh();
		FString Range = Value, Known;
		TArray<FString> KnownJoints;
		if (Value.Split(TEXT("/"), &Range, &Known))
		{
			Known.ParseIntoArray(KnownJoints, TEXT("+"));
		}
		FString Low, High;
		auto Number = [](const FString& Text) { return Text.IsNumeric() || (Text.StartsWith(TEXT("-")) && Text.RightChop(1).IsNumeric()); };
		if (!Mesh || !Range.Split(TEXT(".."), &Low, &High) || !Number(Low) || !Number(High) || (Value.Contains(TEXT("/")) && KnownJoints.Num() == 0))
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSGearExpect ground %s: NO, ask it as <low>..<high> centimetres, or <low>..<high>/<joint>+<joint>..."), *Value);
			return;
		}
		// A game that draws nothing (-nullrhi: a test with no window) ticks the pose and leaves the bones where they
		// were; the check brings them up to the pose first.
		if (!Mesh->WasRecentlyRendered(0.5f))
		{
			Mesh->RefreshBoneTransforms();
		}
		FCollisionQueryParams Params(SCENE_QUERY_STAT(BSGearExpectGround), false, Hero);
		auto GroundUnder = [this, &Params](const FVector& At, double& OutZ)
		{
			FHitResult Hit;
			if (!GetWorld()->LineTraceSingleByChannel(Hit, At + FVector(0.0, 0.0, 150.0), At - FVector(0.0, 0.0, 400.0), ECC_WorldStatic, Params))
			{
				return false;
			}
			OutZ = Hit.ImpactPoint.Z;
			return true;
		};
		double Least = TNumericLimits<double>::Max();
		double LeastGround = 0.0;
		FName LeastBone;
		double LeastOther = TNumericLimits<double>::Max();   // the lowest joint not among the known fault's
		FName LeastOtherBone;
		int32 NoGround = 0;
		FName FirstNoGround;
		for (int32 Bone = 1; Bone < Mesh->GetNumBones(); ++Bone)   // not the root: it stays under his feet
		{
			if (Mesh->GetBoneName(Bone).ToString().Contains(TEXT("Cloak")))
			{
				continue;   // the cloak's chains sway by themselves: not his body
			}
			const FVector At = Mesh->GetBoneTransform(Bone).GetLocation();
			double GroundZ = 0.0;
			if (!GroundUnder(At, GroundZ))
			{
				// a joint with no ground found under it is not passed over: the reading would say less than it claims
				if (NoGround++ == 0)
				{
					FirstNoGround = Mesh->GetBoneName(Bone);
				}
			}
			else
			{
				if (At.Z - GroundZ < Least)
				{
					Least = At.Z - GroundZ;
					LeastGround = GroundZ;
					LeastBone = Mesh->GetBoneName(Bone);
				}
				if (KnownJoints.Num() && !KnownJoints.Contains(Mesh->GetBoneName(Bone).ToString()) && At.Z - GroundZ < LeastOther)
				{
					LeastOther = At.Z - GroundZ;
					LeastOtherBone = Mesh->GetBoneName(Bone);
				}
			}
		}
		double FeetGround = 0.0;
		if (NoGround > 0 || LeastBone.IsNone() || !GroundUnder(Hero->GetActorLocation(), FeetGround))
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSGearExpect ground %s: NO, no ground found under %d of his joints (the first %s) or under his feet"), *Value, NoGround, *FirstNoGround.ToString());
			return;
		}
		Is = FString::Printf(TEXT("%.1f cm (%s), the ground there %.1f cm from the ground under his feet"), Least, *LeastBone.ToString(), LeastGround - FeetGround);
		bYes = Least >= FCString::Atod(*Low) && Least <= FCString::Atod(*High);
		if (KnownJoints.Num())
		{
			Is += FString::Printf(TEXT("; the lowest of the other joints %.1f cm (%s)"), LeastOther, *LeastOtherBone.ToString());
			bYes = bYes && !LeastOtherBone.IsNone() && LeastOther >= 0.0;
		}
	}
	else if (What.Equals(TEXT("drop"), ESearchCase::IgnoreCase))
	{
		// The pieces that leave his hands in the death fall (pig-fall-003): "held" (none off his hands, each shown piece
		// on its socket) or "lying <n>" (n at rest flat on the ground beside him: its face on the ground 1 cm in to 2 cm
		// over it at its lowest and at most 15 over it anywhere, at least 8 cm from every joint of his body).
		Asked = Clip.IsNone() ? Value : FString::Printf(TEXT("%s %s"), *Value, *Clip.ToString());   // "lying 1": the count comes as the third word
		bYes = Body->ExpectGearDrop(Asked, Is);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSGearExpect %s: no such thing to ask (take, lean, clip, fall, death, ground, drop)"), *What);
		return;
	}
	if (bYes)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSGearExpect %s %s: yes, it is %s"), *What, *Asked, *Is);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSGearExpect %s %s: NO, it is %s"), *What, *Asked, *Is);
	}
}

void ABSPlayerController::BSAnim()
{
	const ACharacter* Hero = IBSHeroPawn::CharacterOf(GetPawn());
	if (!Hero)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAnim: the player has no hero"));
		return;
	}
	UAnimInstance* Anim = Hero->GetMesh() ? Hero->GetMesh()->GetAnimInstance() : nullptr;
	const IBSActionAnimator* Mixer = Cast<IBSActionAnimator>(Anim);
	if (const FString Said = Mixer ? Mixer->Describe() : FString(); !Said.IsEmpty())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAnim %s"), *Said);
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAnim class=%s (not the hero's mixer)"), Anim ? *Anim->GetClass()->GetName() : TEXT("none"));
	}
}

void ABSPlayerController::BSWhere()
{
	if (const ACharacter* Hero = IBSHeroPawn::CharacterOf(GetPawn()))
	{
		const FVector At = Hero->GetActorLocation();
		const FVector Velocity = Hero->GetVelocity();
		const UBSMountComponent* Mount = Hero->FindComponentByClass<UBSMountComponent>();
		const UBSGlideComponent* Glide = Hero->FindComponentByClass<UBSGlideComponent>();
		const UBSSwimComponent* Swim = Hero->FindComponentByClass<UBSSwimComponent>();
		UE_LOG(LogBrokenSky, Display,
			TEXT("BSWhere x=%.0f y=%.0f z=%.0f yaw=%.1f speed=%.0f vz=%.0f falling=%d mount=%s state=%d top=%.0f camera_yaw=%.1f camera_pitch=%.1f glide=%d swim=%d water=%.0f"),
			At.X, At.Y, At.Z, Hero->GetActorRotation().Yaw, Velocity.Size2D(), Velocity.Z,
			Hero->GetCharacterMovement()->IsFalling() ? 1 : 0,
			Mount->HasMount() ? *Mount->GetSpec().Id.ToString() : TEXT("none"), static_cast<int32>(Mount->GetState()),
			Cast<IBSHeroPawn>(Hero)->GetTopSpeed(), GetControlRotation().Yaw, GetControlRotation().Pitch, Glide->IsGliding() ? 1 : 0,
			Swim->IsSwimming() ? 1 : 0, Swim->GetWaterDepth());
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSWhere: the player has no hero"));
	}
}
