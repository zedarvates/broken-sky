#include "BSCombatCheats.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSCreature.h"
#include "BSCreatureSubsystem.h"
#include "BSHeroCharacter.h"
#include "BSMountComponent.h"
#include "BSAIPlayerSubsystem.h"
#include "BSCombatSettings.h"
#include "BSGameSettings.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "EngineUtils.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Character.h"
#include "BrokenSky.h"
#include "GameFramework/PlayerController.h"
#include "Components/BoxComponent.h"
#include "HAL/IConsoleManager.h"
#include "BSShelter.h"
#include "BSNetSettings.h"
#include "BSNetSkill.h"
#include "Containers/Ticker.h"
#if WITH_EDITOR
#include "Engine/GameViewportClient.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#endif

void UBSCombatCheats::BSCombatExpectSpared(float MaxSeconds)
{
	// The shelter (the playtest of the packaged build, 22 Nov 2026: struck under a loading screen and under the title):
	// asked while the screen or the title hides the world, the player's hero's health now and again in the frame it
	// lifts. Unchanged, and alive, is a yes.
	UBSCombatComponent* Player = GetPlayer();
	if (!Player || !FBSShelter::IsUp(Player))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectSpared: NO, %s"), Player ? TEXT("nothing hides the world now") : TEXT("there is no player"));
		return;
	}
	const float Before = Player->GetHealth();
	const double Began = FPlatformTime::Seconds();
	const TWeakObjectPtr<UBSCombatComponent> Hero(Player);
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatExpectSpared: %s has %.0f under the screen; asked again when it lifts"), *Player->GetUnitName(), Before);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Hero, Before, Began, MaxSeconds](float) -> bool
	{
		const UBSCombatComponent* Unit = Hero.Get();
		if (!Unit)
		{
			return false;
		}
		const double Up = FPlatformTime::Seconds() - Began;
		const bool bStillUp = FBSShelter::IsUp(Unit);
		if (bStillUp && Up < MaxSeconds)
		{
			return true;
		}
		const float After = Unit->GetHealth();
		const FString Line = FString::Printf(TEXT("BSCombatExpectSpared: the screen %s after %.1f s; %s's health %.0f when asked, %.0f now, %s"), bStillUp ? TEXT("still up") : TEXT("lifted"),
			Up, *Unit->GetUnitName(), Before, After, Unit->IsInCombat() ? TEXT("in a fight") : TEXT("out of a fight"));
		if (!bStillUp && !Unit->IsDead() && After >= Before - 0.5f)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("%s: yes"), *Line);
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("%s: NO, %s"), *Line, bStillUp ? TEXT("it did not lift in time") : TEXT("he was struck under it"));
		}
		return false;
	}));
}

void UBSCombatCheats::BSCombatSightHole(int32 Case, int32 Ask)
{
	// The line of sight's two holes, before and after 947745bf (the reviewer's first finding, 22 Nov 2026).
	static const TCHAR* const Cases[] = { TEXT(""), TEXT("seventeen things seen through, then a wall"), TEXT("his eyes inside a box 4 m deep"), TEXT("his eyes inside a box 1 m deep") };
	const int32 Which = FMath::Clamp(Case, 1, 3);
	auto TakeAway = [this]()
	{
		for (const TWeakObjectPtr<AActor>& Box : SightHoleBoxes)
		{
			if (Box.IsValid())
			{
				Box->Destroy();
			}
		}
		SightHoleBoxes.Reset();
	};
	UWorld* World = GetWorld();
	UBSCombatComponent* Player = GetPlayer();
	UBSCombatComponent* Target = Player ? Player->GetTarget() : nullptr;
	const APawn* Hero = Player ? Cast<APawn>(Player->GetOwner()) : nullptr;
	if (!World || !Hero || !Target || !Target->GetOwner())
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatSightHole %d (%s): NO, the player's hero has no target"), Which, Cases[Which]);
		TakeAway();
		return;
	}
	if (Ask == 0)
	{
		TakeAway();
		const FVector Eyes = Hero->GetPawnViewLocation();
		const FVector Way = Target->GetUnitLocation() - Eyes;
		const double Length = Way.Size();
		const FVector Along = Way.GetSafeNormal();
		const FRotator Turn = Along.Rotation();
		// A box across the line At cm from his eyes, Deep along it and Wide across: a box shape (simple collision, as a
		// rock's hull) that blocks a look and no one's step; a hidden one is seen through, as every hidden piece is.
		auto Box = [&](double At, double Deep, double Wide, bool bSeen)
		{
			const FTransform Place(Turn, Eyes + Along * At);
			AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), Place);
			if (!Actor)
			{
				return;
			}
			UBoxComponent* Shape = NewObject<UBoxComponent>(Actor, TEXT("SightHoleBox"));
			Shape->SetBoxExtent(FVector(Deep, Wide, Wide) * 0.5, false);
			Shape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Shape->SetCollisionObjectType(ECC_WorldStatic);
			Shape->SetCollisionResponseToAllChannels(ECR_Block);
			Shape->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
			Shape->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
			Actor->SetRootComponent(Shape);
			Shape->SetWorldTransform(Place);
			Shape->RegisterComponent();
			Actor->SetActorHiddenInGame(!bSeen);
			SightHoleBoxes.Add(Actor);
		};
		if (Which == 1)
		{
			for (int32 Index = 0; Index < 17; ++Index)
			{
				Box(Length * (0.15 + 0.03 * Index), 10.0, 160.0, false);
			}
			Box(Length * 0.8, 40.0, 500.0, true);
		}
		else
		{
			const double Deep = Which == 2 ? 400.0 : 100.0;
			Box(Deep * 0.5 - 50.0, Deep, 300.0, true);   // its near face 50 cm behind his eyes
		}
		Target->ApplyStun(20.f);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatSightHole %d (%s): %d boxes on the line of %.0f cm from %s's eyes to %s, who is stunned"), Which, Cases[Which], SightHoleBoxes.Num(), Length,
			*Player->GetUnitName(), *Target->GetUnitName());
		return;
	}
	IConsoleVariable* OldWay = IConsoleManager::Get().FindConsoleVariable(TEXT("bs.OldWay.Sight"));
	if (!OldWay)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatSightHole %d (%s): NO, there is no bs.OldWay.Sight"), Which, Cases[Which]);
		TakeAway();
		return;
	}
	const int32 Was = OldWay->GetInt();
	FString Blockers[2];
	bool bSeen[2] = { false, false };
	for (int32 Now = 0; Now < 2; ++Now)
	{
		OldWay->Set(Now == 0 ? 1 : 0, ECVF_SetByConsole);
		bSeen[Now] = Player->HasLineOfSight(Target, &Blockers[Now]);
	}
	OldWay->Set(Was, ECVF_SetByConsole);
	// In sight is the right answer only where the box ends long before the target (3).
	const bool bWanted = Which == 3;
	for (int32 Now = 0; Now < 2; ++Now)
	{
		const FString Answer = bSeen[Now] ? FString(TEXT("in sight")) : FString::Printf(TEXT("not in sight (%s)"), *Blockers[Now]);
		const FString Line = FString::Printf(TEXT("BSCombatSightHole %d (%s), %s: %s"), Which, Cases[Which], Now == 0 ? TEXT("before 947745bf (bs.OldWay.Sight 1)") : TEXT("now"), *Answer);
		if (bSeen[Now] == bWanted)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("%s: yes"), *Line);
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("%s: NO, %s"), *Line, bWanted ? TEXT("nothing solid stands between them") : Which == 1 ? TEXT("the wall stands behind them") : TEXT("the box stands between them"));
		}
	}
	TakeAway();
}

void UBSCombatCheats::RegisterWithCheatManagers()
{
	static bool bRegistered = false;
	if (bRegistered)
	{
		return;
	}
	bRegistered = true;
	UCheatManager::RegisterForOnCheatManagerCreated(FOnCheatManagerCreated::FDelegate::CreateLambda([](UCheatManager* Manager)
	{
		if (Manager && !Manager->FindCheatManagerExtension(UBSCombatCheats::StaticClass()))
		{
			Manager->AddCheatManagerExtension(NewObject<UBSCombatCheats>(Manager));
		}
	}));
}

UBSCombatComponent* UBSCombatCheats::GetPlayer() const
{
	const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	return Combat ? Combat->GetPlayerCombat() : nullptr;
}

void UBSCombatCheats::BSCombatSpawn(FName CreatureId, float Forward, float Right)
{
	UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	const UBSCombatComponent* Player = GetPlayer();
	const AActor* Hero = Player ? Player->GetOwner() : nullptr;
	if (!Creatures || !Hero)
	{
		return;
	}
	if (CreatureId.IsNone())
	{
		CreatureId = TEXT("cr_furrow_boar");
	}
	const FVector At = Hero->GetActorLocation() + Hero->GetActorForwardVector() * Forward + Hero->GetActorRightVector() * Right;
	const int32 Camp = Creatures->AddCamp(CreatureId, At, 50.f, 1);
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatSpawn %s: %s at x=%.0f y=%.0f"), *CreatureId.ToString(), Camp == INDEX_NONE ? TEXT("no such kind") : TEXT("lives"), At.X, At.Y);
}

void UBSCombatCheats::BSCombatCamp(FName CreatureId, int32 Count, float Radius, float Forward)
{
	UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	const UBSCombatComponent* Player = GetPlayer();
	const AActor* Hero = Player ? Player->GetOwner() : nullptr;
	if (!Creatures || !Hero)
	{
		return;
	}
	if (CreatureId.IsNone())
	{
		CreatureId = TEXT("cr_furrow_boar");
	}
	const FVector At = Hero->GetActorLocation() + Hero->GetActorForwardVector() * Forward;
	const int32 Camp = Creatures->AddCamp(CreatureId, At, Radius, FMath::Max(Count, 1));
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatCamp %s: %s, %d within %.0f cm of x=%.0f y=%.0f"), *CreatureId.ToString(), Camp == INDEX_NONE ? TEXT("no such kind") : TEXT("made"), Count, Radius, At.X, At.Y);
}

void UBSCombatCheats::BSCombatDesignCamps()
{
	if (UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this))
	{
		Creatures->StartDesignCamps();
	}
}

void UBSCombatCheats::BSCombatTargetNearest(FName CreatureId, float Radius)
{
	UBSCombatComponent* Player = GetPlayer();
	const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	if (!Player || !Creatures)
	{
		return;
	}
	TArray<ABSCreature*> Near;
	Creatures->GetCreaturesNear(Player->GetUnitLocation(), Radius, Near);
	for (ABSCreature* Body : Near)
	{
		if ((CreatureId.IsNone() || Body->GetCreatureId() == CreatureId) && Player->IsHostileTo(Body->GetCombat()))
		{
			Player->SetTarget(Body->GetCombat());
			UE_LOG(LogBrokenSky, Display, TEXT("BSCombatTargetNearest %s: target %s, %.0f cm away"), *CreatureId.ToString(), *Body->GetCombat()->GetUnitName(), Player->GetDistanceTo(Body->GetCombat()));
			return;
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatTargetNearest %s: none within %.0f cm (%d creatures with bodies there)"), *CreatureId.ToString(), Radius, Near.Num());
}

void UBSCombatCheats::BSCombatFollow(FName CreatureId, int32 On)
{
	UBSCombatComponent* Player = GetPlayer();
	const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	ABSCreature* Body = (Player && Creatures) ? Creatures->FindNearestOfKind(CreatureId, Player->GetUnitLocation(), 6000.f) : nullptr;
	if (!Body)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatFollow %s: none within 60 m"), *CreatureId.ToString());
		return;
	}
	if (On != 0)
	{
		const bool bFollows = Body->FollowUnit(Player);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatFollow %s: %s %s"), *CreatureId.ToString(), *Body->GetCombat()->GetUnitName(), bFollows ? TEXT("follows the player") : TEXT("cannot follow now"));
	}
	else
	{
		Body->StopFollowing();
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatFollow %s: %s follows nobody"), *CreatureId.ToString(), *Body->GetCombat()->GetUnitName());
	}
}

void UBSCombatCheats::BSCombatExpectKilled(FName CreatureId, int32 AtLeast)
{
	// A kill counts whether the player struck the last blow or one who fights for him did (his party).
	const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const int32 Killed = Combat ? Combat->GetPlayerKillsOf(CreatureId) : 0;
	if (Killed >= AtLeast)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatExpectKilled %s %d: yes, the player and his party have killed %d of that kind since the level began"), *CreatureId.ToString(), AtLeast, Killed);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectKilled %s %d: NO, the player and his party have killed %d of that kind since the level began"), *CreatureId.ToString(), AtLeast, Killed);
	}
}

void UBSCombatCheats::BSCombatExpectKills(int32 AtLeast)
{
	const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const int32 Kills = Combat ? Combat->GetPlayerKills() : 0;
	if (Kills >= AtLeast)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatExpectKills %d: the player has killed %d"), AtLeast, Kills);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectKills %d: the player has killed only %d, so this test did not fight as it should"), AtLeast, Kills);
	}
}

void UBSCombatCheats::BSCombatHerdRun()
{
	if (UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatHerdRun: %d herds run"), Creatures->StartHerdRuns());
	}
}

void UBSCombatCheats::BSCombatClear()
{
	if (UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this))
	{
		Creatures->ClearAll();
	}
}

void UBSCombatCheats::BSCombatTab(int32 Backwards)
{
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		const bool bFound = Combat->TabTarget(Backwards != 0);
		const UBSCombatComponent* Player = Combat->GetPlayerCombat();
		const UBSCombatComponent* Aimed = Player ? Player->GetTarget() : nullptr;
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatTab: %s"), bFound && Aimed ? *FString::Printf(TEXT("target %s, %.0f cm away"), *Aimed->GetUnitName(), Player->GetDistanceTo(Aimed)) : TEXT("nothing hostile in front"));
	}
}

void UBSCombatCheats::BSCombatClickNearest()
{
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	const APlayerController* Controller = GetPlayerController();
	const UBSCombatComponent* Player = GetPlayer();
	if (!Combat || !Creatures || !Controller || !Player)
	{
		return;
	}
	TArray<ABSCreature*> Near;
	Creatures->GetCreaturesNear(Player->GetUnitLocation(), 6000.f, Near);
	FVector2D At;
	if (Near.Num() == 0 || !Controller->ProjectWorldLocationToScreen(Near[0]->GetActorLocation(), At))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatClickNearest: no creature on the screen"));
		return;
	}
	const bool bFound = Combat->SelectAtScreen(static_cast<float>(At.X), static_cast<float>(At.Y));
	const UBSCombatComponent* Aimed = Player->GetTarget();
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatClickNearest: a click at %.0f %.0f on the screen, %s"), At.X, At.Y,
		bFound && Aimed ? *FString::Printf(TEXT("target %s"), *Aimed->GetUnitName()) : TEXT("nobody there"));
}

void UBSCombatCheats::BSCombatClick(float X, float Y)
{
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		const bool bFound = Combat->SelectAtScreen(X, Y);
		const UBSCombatComponent* Player = Combat->GetPlayerCombat();
		const UBSCombatComponent* Aimed = Player ? Player->GetTarget() : nullptr;
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatClick %.0f %.0f: %s; target %s"), X, Y, bFound ? TEXT("someone there") : TEXT("nobody there"), Aimed ? *Aimed->GetUnitName() : TEXT("none"));
	}
}

void UBSCombatCheats::BSCombatEscape()
{
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->EscapePressed();
		const UBSCombatComponent* Player = Combat->GetPlayerCombat();
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatEscape: target %s, casting %d"), Player && Player->GetTarget() ? *Player->GetTarget()->GetUnitName() : TEXT("none"), Player && Player->IsCasting() ? 1 : 0);
	}
}

void UBSCombatCheats::BSCombatKey(int32 Slot, int32 Down)
{
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		EBSSkillResult Result = EBSSkillResult::Started;
		const bool bUsed = Combat->PressSlotKeyForTest(Slot, Down != 0, Result);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatKey %d %d: held %d, used %d, result %d"), Slot, Down, Combat->GetHeldPlayerSlot(), bUsed, static_cast<int32>(Result));
	}
}

void UBSCombatCheats::BSCombatUse(int32 Slot)
{
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	UBSCombatComponent* Player = GetPlayer();
	if (!Combat || !Player)
	{
		return;
	}
	FBSSkillSpec Skill;
	Player->GetSkillInSlot(Slot, Skill);
	const UBSCombatComponent* Aimed = Player->GetTarget();
	const float Distance = Aimed ? Player->GetDistanceTo(Aimed) : -1.f;
	const EBSSkillResult Result = Combat->UsePlayerSkill(Slot);
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatUse %d (%s): %s; target %s at %.0f cm"), Slot, Skill.Name.IsEmpty() ? TEXT("empty") : *Skill.Name,
		*UBSCombatComponent::ResultText(Result), Aimed ? *Aimed->GetUnitName() : TEXT("none"), Distance);
}

void UBSCombatCheats::BSCombatAuto(int32 On)
{
	if (UBSCombatComponent* Player = GetPlayer())
	{
		Player->SetAutoAttack(On != 0);
	}
}

void UBSCombatCheats::BSCombatFaceTarget()
{
	APlayerController* Controller = GetPlayerController();
	const UBSCombatComponent* Player = GetPlayer();
	const UBSCombatComponent* Aimed = Player ? Player->GetTarget() : nullptr;
	ACharacter* Hero = Controller ? IBSHeroPawn::CharacterOf(Controller->GetPawn()) : nullptr;
	if (!Hero || !Aimed)
	{
		return;
	}
	const float Yaw = static_cast<float>((Aimed->GetUnitLocation() - Hero->GetActorLocation()).Rotation().Yaw);
	// The hero turns; the camera stays where the test put it.
	Cast<IBSHeroPawn>(Hero)->SetFacingYaw(Yaw);
	Hero->SetActorRotation(FRotator(0.f, Yaw, 0.f));
}

void UBSCombatCheats::BSCombatClass(FName ClassId)
{
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	UBSCombatComponent* Player = GetPlayer();
	if (!Combat || !Player)
	{
		return;
	}
	if (!Combat->GetData().FindClass(ClassId))
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("BSCombatClass: no class '%s' in classes.json"), *ClassId.ToString());
		return;
	}
	Player->SetupHero(ClassId, Player->GetLevel(), Player->GetUnitName());
	if (IBSHeroPawn* Hero = Cast<IBSHeroPawn>(Player->GetOwner()))
	{
		Hero->EditIdentity().ClassId = ClassId;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatClass: %s"), *UBSCombatSubsystem::Describe(Player));
}

void UBSCombatCheats::BSCombatLevel(int32 Level)
{
	if (UBSCombatComponent* Player = GetPlayer())
	{
		Player->SetLevel(Level);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatLevel: %s"), *UBSCombatSubsystem::Describe(Player));
	}
}

void UBSCombatCheats::BSCombatLevelUp(int32 Level)
{
	if (UBSCombatComponent* Player = GetPlayer())
	{
		Player->SetLevel(Level, false);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatLevelUp: %s (nothing of the tree taught)"), *UBSCombatSubsystem::Describe(Player));
	}
}

void UBSCombatCheats::BSCombatBranch(FName Branch)
{
	if (UBSCombatComponent* Player = GetPlayer())
	{
		Player->SetPreferredBranch(Branch == TEXT("none") ? FName() : Branch);
		Player->SetLevel(Player->GetLevel(), true);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatBranch: %s holds the branch %s at level %d"), *Player->GetUnitName(), *Player->GetBranch().ToString(), Player->GetLevel());
	}
}

void UBSCombatCheats::BSCombatTeach(FName NodeId)
{
	if (UBSCombatComponent* Player = GetPlayer())
	{
		const EBSNodeState Before = Player->GetNodeState(NodeId);
		const bool bTaught = Player->TeachSkill(NodeId);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatTeach: %s %s (it was %s)"), *NodeId.ToString(), bTaught ? TEXT("taught") : TEXT("NOT taught"), *UEnum::GetValueAsString(Before));
	}
}

void UBSCombatCheats::BSCombatForgetChoice()
{
	if (UBSCombatComponent* Player = GetPlayer())
	{
		const int32 Forgotten = Player->ForgetChoice();
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatForgetChoice: %d nodes forgotten; the branch is now %s"), Forgotten, *Player->GetBranch().ToString());
	}
}

void UBSCombatCheats::BSCombatRace(FName RaceId)
{
	if (UBSCombatComponent* Player = GetPlayer())
	{
		Player->SetRaceForTest(RaceId == TEXT("none") ? FName() : RaceId);
		const FBSRaceSpec* Race = Player->GetRace();
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatRace: %s is %s for combat: %s"), *Player->GetUnitName(), *Player->GetRaceId().ToString(),
			Race ? *FString::Printf(TEXT("%s (slot %d, cooldown %.0f s) and %s; health %.0f of %.0f"), *Race->Ability.Name, Race->Ability.Slot, Race->Ability.Cooldown, *Race->TraitName, Player->GetHealth(), Player->GetMaxHealth())
			: TEXT("no racial part in the data"));
	}
}

void UBSCombatCheats::BSCombatExpectNode(FName NodeId, int32 Known)
{
	if (const UBSCombatComponent* Player = GetPlayer())
	{
		const bool bHolds = Player->HoldsNode(NodeId);
		const bool bYes = bHolds == (Known != 0);
		const FString Said = FString::Printf(TEXT("BSCombatExpectNode: %s, %s %s (wanted: %s); its state %s; branch %s"), bYes ? TEXT("yes") : TEXT("NO"), *NodeId.ToString(),
			bHolds ? TEXT("held") : TEXT("not held"), Known != 0 ? TEXT("held") : TEXT("not held"), *UEnum::GetValueAsString(Player->GetNodeState(NodeId)), *Player->GetBranch().ToString());
		if (bYes)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Said);
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Said);
		}
	}
}

void UBSCombatCheats::BSCombatSkills()
{
	const UBSCombatComponent* Player = GetPlayer();
	if (!Player)
	{
		return;
	}
	TArray<FBSSkillView> Views;
	const_cast<UBSCombatComponent*>(Player)->GetSkillViews(Views);
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatSkills: %s, %s level %d, branch %s, race %s; health %.0f of %.0f"), *Player->GetUnitName(), *Player->GetClassId().ToString(), Player->GetLevel(),
		*Player->GetBranch().ToString(), *Player->GetRaceId().ToString(), Player->GetHealth(), Player->GetMaxHealth());
	for (const FBSSkillView& View : Views)
	{
		const FBSSkillSpec& S = View.Spec;
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatSkills:   slot %d %s (%s)%s%s rank %d: cast %.1f s, cooldown %.0f s, range %.0f, damage %.0f-%.0f x%d, heal %.0f-%.0f, stun %.1f, root %.1f, slow %.2f/%.1f s, radius %.0f, cone %.0f, line %.0f, crit +%.2f, buff %.0f s, guard %.2f, absorb %.0f, move %.0f%s, per s %.0f/%.0f, linger %.0f/%.0f s, mark %.2f, self guard %.2f/%.1f s, heal at end %.0f, clip %s"),
			S.Slot, *S.Name, *S.Id.ToString(), View.bKnown ? TEXT("") : TEXT(" NOT KNOWN"), S.bRacial ? TEXT(" racial") : TEXT(""), S.Rank, S.CastTime, S.Cooldown, S.Range, S.DamageMin, S.DamageMax, S.Hits,
			S.HealMin, S.HealMax, S.StunSeconds, S.RootSeconds, S.Slow, S.SlowSeconds, S.Radius, S.ConeDegrees, S.LineWidth, S.CritChanceAdd, S.BuffSeconds, S.DamageTakenMultiplier, S.Absorb,
			S.MoveDistance, S.bArrivesAtOnce ? TEXT(" at once") : TEXT(""), S.DamagePerSecond, S.HealPerSecond, S.LingerDamagePerSecond, S.LingerSeconds, S.TargetDamageTakenMultiplier,
			S.SelfDamageTakenMultiplier, S.SelfGuardSeconds, S.HealAtEnd, *S.Clip.ToString());
	}
}

void UBSCombatCheats::BSCombatAim(const FString& Mode)
{
	const bool bMixed = Mode.Equals(TEXT("mixed"), ESearchCase::IgnoreCase) || Mode == TEXT("1");
	UBSCombatSubsystem::SetMixedAim(bMixed);
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatAim: %s aiming"), bMixed ? TEXT("mixed") : TEXT("classic"));
}

void UBSCombatCheats::BSCombatExpectRing(int32 Shown, int32 Slot)
{
	// 1: a key held and its ring shown (of that slot, if one is named); 0: no key held at all and no ring. Combat must be
	// there (the judge's read of the answers, 3 Dec 2026: a 0 must not pass for want of it).
	const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	if (!Combat)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectRing %d %d: NO, no combat here"), Shown, Slot);
		return;
	}
	FVector At = FVector::ZeroVector;
	float Radius = 0.f;
	const bool bShown = Combat->GetHeldGroundAim(At, Radius);
	const int32 Held = Combat->GetHeldPlayerSlot();
	const bool bRight = Shown != 0 ? (bShown && Held != 0 && (Slot == 0 || Held == Slot)) : (!bShown && Held == 0);
	if (bRight)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatExpectRing %d %d: yes (%s)"), Shown, Slot,
			bShown ? *FString::Printf(TEXT("slot %d held, its ring %.0f cm round at x=%.0f y=%.0f"), Held, Radius, At.X, At.Y) : TEXT("no key held, no ring"));
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectRing %d %d: NO (%s; the held slot %d)"), Shown, Slot, bShown ? TEXT("a ring is shown") : TEXT("no ring is shown"), Held);
	}
}

void UBSCombatCheats::BSCombatPointer(const FString& Where)
{
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const UBSCombatComponent* Player = GetPlayer();
	const APlayerController* Controller = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!Combat || !Player || !Controller)
	{
		return;
	}
	FString Kind;
	FString Value;
	if (!Where.Split(TEXT(" "), &Kind, &Value))
	{
		Kind = Where;
	}
	FVector World = FVector::ZeroVector;
	bool bHave = false;
	if (Kind == TEXT("unit"))
	{
		TArray<UBSCombatComponent*> Units;
		Combat->GetUnits(Units);
		float Best = TNumericLimits<float>::Max();
		for (const UBSCombatComponent* Unit : Units)
		{
			if (Unit && Unit != Player && !Unit->IsDead() && (Value.IsEmpty() || Unit->GetCreatureId() == FName(*Value)) && Player->GetDistanceTo(Unit) < Best)
			{
				Best = Player->GetDistanceTo(Unit);
				World = Unit->GetUnitLocation();
				bHave = true;
			}
		}
	}
	else if (Kind == TEXT("ahead") && Player->GetOwner())
	{
		const float Cm = Value.IsEmpty() ? 800.f : FCString::Atof(*Value);
		World = Player->GetUnitLocation() + Player->GetOwner()->GetActorForwardVector().GetSafeNormal2D() * Cm;
		bHave = Combat->TraceGround(World, World);
	}
	FVector2D At;
	if (bHave && Controller->ProjectWorldLocationToScreen(World, At))
	{
		Combat->SetTestPointer(At);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatPointer: %s at %.0f %.0f of the screen (x=%.0f y=%.0f)"), *Where, At.X, At.Y, World.X, World.Y);
	}
	else
	{
		Combat->SetTestPointer(TOptional<FVector2D>());
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatPointer: %s: the real pointer"), *Where);
	}
}

void UBSCombatCheats::BSCombatServerCheck()
{
	const UBSCombatComponent* Player = GetPlayer();
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	if (!Player || !Combat || !GetWorld())
	{
		return;
	}
	// What the server would keep of him: the skills he holds and his race's ability, from his record, not from an ask.
	FBSNetSkill::FHeld Held;
	TArray<FBSSkillView> Views;
	const_cast<UBSCombatComponent*>(Player)->GetSkillViews(Views);
	for (const FBSSkillView& View : Views)
	{
		if (View.bKnown && !View.Spec.bRacial)
		{
			Held.Skills.Add(View.Spec.Id);
		}
	}
	if (const FBSRaceSpec* Race = Player->GetRace())
	{
		Held.RacialAbility = Race->Ability.Id;
	}
	const UBSNetSettings& Net = *UBSNetSettings::Get();
	const double Now = GetWorld()->GetTimeSeconds();
	const float Global = Player->GetGlobalCooldownLeft();
	int32 Asked = 0;
	int32 Wrong = 0;
	auto Ask = [&](FName SkillId, const FString& What, bool bHis, float OwnLeft)
	{
		const FBSNetSkill::EVerdict Verdict = FBSNetSkill::MayUse(SkillId, Held, Now, Now + OwnLeft, Now + Global, Net);
		const FBSNetSkill::EVerdict Wanted = !bHis ? FBSNetSkill::EVerdict::NotHis
			: FMath::Max(OwnLeft, Global) > Net.SkillCooldownSlack ? FBSNetSkill::EVerdict::OnCooldown : FBSNetSkill::EVerdict::Yes;
		++Asked;
		if (Verdict == Wanted)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSCombatServerCheck: %s (%s): %s, as the client has it"), *What, *SkillId.ToString(), FBSNetSkill::VerdictWord(Verdict));
		}
		else
		{
			++Wrong;
			UE_LOG(LogBrokenSky, Error, TEXT("BSCombatServerCheck: NO: %s (%s): the server says %s, the client %s"), *What, *SkillId.ToString(), FBSNetSkill::VerdictWord(Verdict), FBSNetSkill::VerdictWord(Wanted));
		}
	};
	for (const FBSSkillView& View : Views)
	{
		// The skill's own cooldown, read on its own (the bar shows the longer of it and the pause, which could hide it).
		const float OwnLeft = Player->GetOwnCooldownLeft(View.Spec.Id);
		Ask(View.Spec.Id, FString::Printf(TEXT("slot %d %s%s"), View.Spec.Slot, *View.Spec.Name, View.bKnown ? TEXT("") : TEXT(", not learned")), View.bKnown, OwnLeft);
	}
	// Another race's ability, and another class's first skill: never his.
	for (const FName Other : { FName(TEXT("rc_mud_coat")), FName(TEXT("rc_long_stride")) })
	{
		if (Other != Held.RacialAbility)
		{
			Ask(Other, TEXT("another race's ability"), false, 0.f);
			break;
		}
	}
	Ask(Player->GetClassId() == TEXT("cl_mage") ? FName(TEXT("sk_hew")) : FName(TEXT("sk_rune_bolt")), TEXT("another class's skill"), false, 0.f);
	// Each timer alone, a hundredth of a second inside and outside the slack (the judge's third read, 3 Dec 2026): one
	// timer must not hide the other, and the slack must be the slack.
	if (Held.Skills.Num() > 0)
	{
		const FName Any = *Held.Skills.CreateConstIterator();
		const double Slack = Net.SkillCooldownSlack;
		struct FEdge { const TCHAR* What; double Own; double Pause; FBSNetSkill::EVerdict Want; };
		const FEdge Edges[] = {
			{ TEXT("its own cooldown just past the slack"), Slack + 0.01, 0.0, FBSNetSkill::EVerdict::OnCooldown },
			{ TEXT("its own cooldown just inside the slack"), Slack - 0.01, 0.0, FBSNetSkill::EVerdict::Yes },
			{ TEXT("the pause just past the slack"), 0.0, Slack + 0.01, FBSNetSkill::EVerdict::OnCooldown },
			{ TEXT("the pause just inside the slack"), 0.0, Slack - 0.01, FBSNetSkill::EVerdict::Yes },
			{ TEXT("a long cooldown under a short pause"), 5.0, Slack - 0.01, FBSNetSkill::EVerdict::OnCooldown },
			{ TEXT("a long pause over a short cooldown"), Slack - 0.01, 5.0, FBSNetSkill::EVerdict::OnCooldown },
		};
		for (const FEdge& Edge : Edges)
		{
			const FBSNetSkill::EVerdict Verdict = FBSNetSkill::MayUse(Any, Held, Now, Now + Edge.Own, Now + Edge.Pause, Net);
			++Asked;
			if (Verdict == Edge.Want)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSCombatServerCheck: %s (%s, %.2f s and %.2f s, slack %.2f s): %s, as wanted"), Edge.What, *Any.ToString(), Edge.Own, Edge.Pause, Slack, FBSNetSkill::VerdictWord(Verdict));
			}
			else
			{
				++Wrong;
				UE_LOG(LogBrokenSky, Error, TEXT("BSCombatServerCheck: NO: %s (%s, %.2f s and %.2f s, slack %.2f s): the server says %s, wanted %s"), Edge.What, *Any.ToString(), Edge.Own, Edge.Pause, Slack,
					FBSNetSkill::VerdictWord(Verdict), FBSNetSkill::VerdictWord(Edge.Want));
			}
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatServerCheck: %d asked, %d where the server and the client disagree (%s, race %s)"), Asked, Wrong, *Player->GetUnitName(), *Player->GetRaceId().ToString());
}

void UBSCombatCheats::BSCombatExpectTarget(FName CreatureId, int32 Picked)
{
	const UBSCombatComponent* Player = GetPlayer();
	const UBSCombatComponent* Aimed = Player ? Player->GetTarget() : nullptr;
	const bool bKind = Aimed && (CreatureId.IsNone() || Aimed->GetCreatureId() == CreatureId);
	const bool bPicked = Picked < 0 || (Player && Player->IsTargetPicked() == (Picked != 0));
	if (bKind && bPicked)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatExpectTarget: yes, %s%s"), *Aimed->GetUnitName(), Player->IsTargetPicked() ? TEXT(" (picked by the game)") : TEXT(" (chosen)"));
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectTarget: NO: wanted %s%s, the target is %s%s"), CreatureId.IsNone() ? TEXT("any") : *CreatureId.ToString(),
			Picked < 0 ? TEXT("") : Picked ? TEXT(" picked by the game") : TEXT(" chosen"), Aimed ? *Aimed->GetUnitName() : TEXT("nobody"),
			(Player && Player->IsTargetPicked()) ? TEXT(" (picked)") : TEXT(""));
	}
}

void UBSCombatCheats::BSCombatHealth(float Health)
{
	if (UBSCombatComponent* Player = GetPlayer())
	{
		Player->SetHealthForTest(Health);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatHealth: %s"), *UBSCombatSubsystem::Describe(Player));
	}
}

void UBSCombatCheats::BSCombatTargetHealth(float Health)
{
	const UBSCombatComponent* Player = GetPlayer();
	if (UBSCombatComponent* Aimed = Player ? Player->GetTarget() : nullptr)
	{
		Aimed->SetHealthForTest(Health);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatTargetHealth: %s"), *UBSCombatSubsystem::Describe(Aimed));
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatTargetHealth: the player has no target"));
	}
}

void UBSCombatCheats::BSCombatSaving(int32 On)
{
	if (UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this))
	{
		Creatures->SetSaving(On != 0);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatSaving %d"), On != 0 ? 1 : 0);
	}
}

void UBSCombatCheats::BSCombatBot(FName CreatureId, int32 Goal, int32 QuitWhenDone, float RestUnderPercent, int32 MayDie)
{
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->StartBot(CreatureId.IsNone() ? FName(TEXT("cr_furrow_boar")) : CreatureId, Goal, QuitWhenDone != 0, RestUnderPercent / 100.f, MayDie != 0, MayDie != 0 ? 90.f : 0.f);
	}
}

void UBSCombatCheats::BSCombatSeries(FName CreatureId, int32 Goal, int32 Level, float X, float Y, int32 QuitWhenDone, float RestUnderPercent, FName OnlyClass)
{
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		TArray<FName> Classes;
		if (!OnlyClass.IsNone())
		{
			Classes.Add(OnlyClass);
		}
		Combat->StartSeries(CreatureId.IsNone() ? FName(TEXT("cr_furrow_boar")) : CreatureId, Goal, Level, FVector2D(X, Y), QuitWhenDone != 0, Classes, RestUnderPercent / 100.f);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatSeries: %d of %s by each class at level %d, from x=%.0f y=%.0f; he rests before a pull when under %.0f%% of his health"), Goal, *CreatureId.ToString(), Level, X, Y, RestUnderPercent);
	}
}

void UBSCombatCheats::BSCombatEngagers(int32 Most)
{
	ABSCreature::MaxEngagersOverride = Most;
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatEngagers %d: %s"), Most, Most < 0 ? *FString::Printf(TEXT("the settings' %d fight one hero at once"), UBSCombatSettings::Get()->MaxEngagers)
		: Most == 0 ? TEXT("any number fight one hero at once") : TEXT("so many fight one hero at once, the others wait their turn"));
}

void UBSCombatCheats::BSCombatGather(FName CreatureId, float Radius)
{
	UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	UBSCombatComponent* Player = GetPlayer();
	const int32 Called = (Creatures && Player) ? Creatures->EngageAll(CreatureId, Player->GetUnitLocation(), Radius, Player) : 0;
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatGather %s %.0f: %d creatures fight the player now"), *CreatureId.ToString(), Radius, Called);
}

void UBSCombatCheats::BSCombatGrounds()
{
	if (const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this))
	{
		Creatures->LogGrounds();
	}
}

void UBSCombatCheats::BSCombatExpectDead(int32 Dead)
{
	const UBSCombatComponent* Player = GetPlayer();
	const bool bDead = Player && Player->IsDead();
	if (bDead == (Dead != 0))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatExpectDead %d: yes, %s"), Dead, *UBSCombatSubsystem::Describe(Player));
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectDead %d: NO, %s"), Dead, *UBSCombatSubsystem::Describe(Player));
	}
}

void UBSCombatCheats::BSCombatExpectState(FName CreatureId, FName StateWord, int32 Wanted, float Radius)
{
	const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	const UBSCombatComponent* Player = GetPlayer();
	TArray<ABSCreature*> Round;
	if (Creatures && Player)
	{
		Creatures->GetCreaturesNear(Player->GetUnitLocation(), Radius, Round);
	}
	int32 Found = 0;
	int32 OfKind = 0;
	for (const ABSCreature* Body : Round)
	{
		if (!CreatureId.IsNone() && Body->GetCreatureId() != CreatureId)
		{
			continue;
		}
		++OfKind;
		const bool bIs = StateWord == TEXT("waiting") ? Body->IsWaiting() : StateWord == FName(ABSCreature::StateWord(Body->GetState()));
		Found += bIs ? 1 : 0;
	}
	const bool bRight = Wanted != 0 ? Found > 0 : Found == 0;
	if (bRight)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatExpectState %s %s %d: yes, %d of %d within %.0f cm"), *CreatureId.ToString(), *StateWord.ToString(), Wanted, Found, OfKind, Radius);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectState %s %s %d: NO, %d of %d within %.0f cm"), *CreatureId.ToString(), *StateWord.ToString(), Wanted, Found, OfKind, Radius);
	}
}

void UBSCombatCheats::BSCombatXp(int32 Amount, FName Whom, int32 ExpectLevel)
{
	static const FName Other(TEXT("other"));
	if (!Whom.IsNone() && Whom != Other)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatXp %d %s: NO, the second word is \"other\" or nothing"), Amount, *Whom.ToString());
		return;
	}
	UBSCombatComponent* Player = GetPlayer();
	UBSCombatComponent* Gains = Player;
	if (Whom == Other)
	{
		// The nearest other living player (an AI player): what his level gained looks like from beside him.
		Gains = nullptr;
		UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
		const AActor* Hero = Player ? Player->GetOwner() : nullptr;
		if (!Combat || !Hero)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSCombatXp %d other: NO, there is no %s to look from"), Amount, Combat ? TEXT("player's hero") : TEXT("combat on this level"));
			return;
		}
		TArray<UBSCombatComponent*> Units;
		Combat->GetUnits(Units);
		double Best = TNumericLimits<double>::Max();
		for (UBSCombatComponent* Unit : Units)
		{
			if (Unit && Unit != Player && Unit->GetCreatureId().IsNone() && !Unit->IsDead() && Unit->GetOwner())
			{
				const double Far = FVector::DistSquared(Unit->GetOwner()->GetActorLocation(), Hero->GetActorLocation());
				if (Far < Best)
				{
					Best = Far;
					Gains = Unit;
				}
			}
		}
		if (!Gains)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSCombatXp %d other: NO, no other living player was found"), Amount);
			return;
		}
	}
	if (!Gains)
	{
		if (ExpectLevel > 0)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSCombatXp %d: NO, there is no player's hero (level %d was expected)"), Amount, ExpectLevel);
		}
		return;
	}
	const int32 Before = Gains->GetLevel();
	Gains->GiveExperience(Amount);
	const double Away = (Gains != Player && Player && Player->GetOwner() && Gains->GetOwner())
		? FVector::Dist(Gains->GetOwner()->GetActorLocation(), Player->GetOwner()->GetActorLocation()) : 0.0;
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatXp %d%s: %s, level %d to %d, %d of %d to the next level%s"), Amount, Gains == Player ? TEXT("") : TEXT(" other"),
		*UBSCombatSubsystem::Describe(Gains), Before, Gains->GetLevel(), Gains->GetExperience(), Gains->GetExperienceForNextLevel(),
		Gains == Player ? TEXT("") : *FString::Printf(TEXT(", %.0f cm from the player"), Away));
	if (ExpectLevel > 0 && Gains->GetLevel() != ExpectLevel)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatXp %d%s: NO, level %d was expected and it is %d (it was %d)"), Amount, Gains == Player ? TEXT("") : TEXT(" other"),
			ExpectLevel, Gains->GetLevel(), Before);
	}
}

void UBSCombatCheats::BSCombatRelease()
{
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const float Left = Combat ? Combat->GetPlayerReviveLeft() : 0.f;
	const bool bReleased = Combat && Combat->ReleasePlayer();
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatRelease: %s"), bReleased ? *FString::Printf(TEXT("released with %.1f s of the wait left"), Left) : TEXT("the player is not dead"));
}

void UBSCombatCheats::BSCombatExpectStatus(FName Who, FName Kind, float MinLeft, float MaxLeft, int32 Points)
{
	const UBSCombatComponent* Player = GetPlayer();
	const UBSCombatComponent* Unit = Who == TEXT("player") ? Player : Player && Who == TEXT("target") ? Player->GetTarget() : nullptr;
	TArray<FBSCombatStatusView> Rows;
	if (Unit)
	{
		Unit->GetStatuses(Rows);
	}
	const FBSCombatStatusView* Found = Rows.FindByPredicate([Kind](const FBSCombatStatusView& Row) { return Row.Kind == Kind; });
	const float Left = Found ? Found->SecondsLeft : -1.f;
	const bool bValid = Unit && (Points < 0 || (Found && Found->Points == Points)) && Left >= MinLeft && Left <= MaxLeft && (!Found || (!Found->Name.IsEmpty() && !Found->Does.IsEmpty()
		&& (Found->SecondsTotal == 0.f || Left <= Found->SecondsTotal + .01f)));
	const FString Line = FString::Printf(TEXT("BSCombatExpectStatus %s %s [%.2f, %.2f]: %s (%.2f left, %s)"),
		*Who.ToString(), *Kind.ToString(), MinLeft, MaxLeft, bValid ? TEXT("yes") : TEXT("NO"), Left, Found ? *Found->Does : TEXT("absent"));
	if (bValid)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Line);
	}
}

void UBSCombatCheats::BSCombatPushMark()
{
	const UBSCombatComponent* Player = GetPlayer();
	UBSCombatComponent* Unit = Player ? Player->GetTarget() : nullptr;
	PushTarget.Reset();
	if (Unit && Unit->GetCreatureSpec() && Unit->GetOwner() && GetWorld()->GetNetMode() == NM_Standalone)
	{
		Unit->ApplyStun(6.f);
		PushTarget = Unit;
		PushStart = Unit->GetOwner()->GetActorLocation();
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatPushMark: %s at %s"), *Unit->GetUnitName(), *PushStart.ToString());
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatPushMark: no test creature"));
	}
}

void UBSCombatCheats::BSCombatExpectPush(float Least, float Most)
{
	const UBSCombatComponent* Unit = PushTarget.Get();
	const ACharacter* Target = Unit ? Cast<ACharacter>(Unit->GetOwner()) : nullptr;
	if (!Target || Unit->IsDead())
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectPush: no living test creature"));
		return;
	}
	const FVector End = Target->GetActorLocation();
	const float By = FVector::Dist2D(End, PushStart);
	FFindFloorResult Floor;
	Target->GetCharacterMovement()->FindFloor(End, Floor, false);
	const bool bClear = Floor.IsWalkableFloor() && FMath::Abs(End.Z - PushStart.Z) < 25. && Unit->IsPlaceFree(nullptr);
	const FString Line = FString::Printf(TEXT("BSCombatExpectPush %s: %.1f cm, wanted %.1f to %.1f, clear on floor %d at %s"),
		*Unit->GetUnitName(), By, Least, Most, bClear, *End.ToString());
	if (By >= Least && By <= Most && bClear)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s, yes"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s, NO"), *Line);
	}
}

void UBSCombatCheats::BSCombatStatus()
{
	const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const UBSCombatComponent* Player = GetPlayer();
	if (!Combat || !Player)
	{
		return;
	}
	const AActor* Hero = Player->GetOwner();
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatStatus player: %s | x=%.0f y=%.0f | experience %d of %d | auto-attack %d | global cooldown %.1f s"), *UBSCombatSubsystem::Describe(Player),
		Hero ? Hero->GetActorLocation().X : 0.0, Hero ? Hero->GetActorLocation().Y : 0.0, Player->GetExperience(), Player->GetExperienceForNextLevel(),
		Player->IsAutoAttacking() ? 1 : 0, Player->GetGlobalCooldownLeft());
	if (const UBSCombatComponent* Aimed = Player->GetTarget())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatStatus target: %s | %.0f cm away | hostile %d"), *UBSCombatSubsystem::Describe(Aimed), Player->GetDistanceTo(Aimed), Player->IsHostileTo(Aimed) ? 1 : 0);
	}
	for (const UBSCombatComponent* Unit : { Player, static_cast<const UBSCombatComponent*>(Player->GetTarget()) })
	{
		if (Unit)
		{
			TArray<FBSCombatStatusView> Rows;
			Unit->GetStatuses(Rows);
			for (const FBSCombatStatusView& Row : Rows)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSCombatStatus effect: %s | %s | %s | %s | %.2f of %.2f"),
					*Unit->GetUnitName(), *Row.Kind.ToString(), *Row.Name, *Row.Does, Row.SecondsLeft, Row.SecondsTotal);
			}
		}
	}
	TArray<FBSSkillView> Skills;
	Player->GetSkillViews(Skills);
	for (const FBSSkillView& View : Skills)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatStatus slot %d: %s | %s | range %.0f cast %.1f s cooldown %.0f s | damage %.0f-%.0f heal %.0f-%.0f | clip %s | ready in %.1f s%s"),
			View.Spec.Slot, *View.Spec.Name, View.bKnown ? TEXT("known") : *FString::Printf(TEXT("at level %d"), View.Spec.LearnedAtLevel), View.Spec.Range, View.Spec.CastTime,
			View.Spec.Cooldown, View.Spec.DamageMin, View.Spec.DamageMax, View.Spec.HealMin, View.Spec.HealMax, *View.Spec.Clip.ToString(), View.CooldownLeft,
			View.Spec.bBuilt ? TEXT("") : TEXT(" | waits for stage 2"));
	}
	if (const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this))
	{
		Creatures->LogStatus();
	}
}

void UBSCombatCheats::BSCombatLog(int32 On)
{
#if WITH_EDITOR
	// Offscreen test films only. The ordinary high-compression still writer can take longer than
	// rendering the next twenty frames. The film runner consumes these lossless frames as they arrive.
	static FDelegateHandle FilmHandle;
	FString TestRouteForFilm;
	const TCHAR* Args = FCommandLine::Get();
	if (On && FParse::Param(Args, TEXT("BSCombatFrames")) && FParse::Param(Args, TEXT("RenderOffscreen"))
		&& FParse::Param(Args, TEXT("game")) && FParse::Value(Args, TEXT("BSTest="), TestRouteForFilm)
		&& !UGameViewportClient::OnScreenshotCaptured().IsBound())
	{
		IFileManager::Get().MakeDirectory(*FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Tests")), true);
		FilmHandle = UGameViewportClient::OnScreenshotCaptured().AddLambda([](int32 Width, int32 Height, const TArray<FColor>& Pixels)
		{
			const FString Name = FPaths::GetCleanFilename(FScreenshotRequest::GetFilename());
			const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Tests"), Name);
			if (!Name.EndsWith(TEXT(".png")) || !FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Width, Height), 1))
			{
				UE_LOG(LogBrokenSky, Error, TEXT("Combat film could not write %s"), *Name);
			}
		});
	}
	else if (!On && FilmHandle.IsValid())
	{
		UGameViewportClient::OnScreenshotCaptured().Remove(FilmHandle);
		FilmHandle.Reset();
	}
#endif
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->SetLogEvents(On != 0);
	}
}

void UBSCombatCheats::BSCombatDebug(int32 On)
{
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->SetDebugDraw(On != 0);
	}
}

// ------------------------------------------------------------------------------------------------ bodies never share a place

void UBSCombatCheats::BSCombatApartWatch(int32 On)
{
	ABSCreature::Apart.bOn = On != 0;
	ABSCreature::Apart.Reset();
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatApartWatch: %s"), On != 0 ? TEXT("counting from now") : TEXT("off"));
}

void UBSCombatCheats::BSCombatApart(float MaxSeconds, float MaxDeep, float MaxBeastSeconds, float MaxBeastDeep)
{
	const UBSCombatComponent* Player = GetPlayer();
	const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	if (!Player || !Creatures)
	{
		return;
	}
	const float Depth = UBSCombatSettings::Get()->ApartCountDepth;
	TArray<ABSCreature*> Near;
	Creatures->GetCreaturesNear(Player->GetUnitLocation(), 800.f, Near);
	FString Now;
	float Least = 1.e9f;
	for (const ABSCreature* Body : Near)
	{
		const ACharacter* Beside = Body->GetNearestBody();
		const UBSCombatComponent* Unit = Beside ? Beside->FindComponentByClass<UBSCombatComponent>() : nullptr;
		const float ToPlayer = Body->GetCombat()->GetGapTo(Player);
		Least = FMath::Min3(Least, ToPlayer, Body->GetNearestGap());
		Now += FString::Printf(TEXT("%s%s %.0f cm from him"), Now.IsEmpty() ? TEXT("") : TEXT("; "), *Body->GetCombat()->GetUnitName(), ToPlayer);
		if (Beside && Unit != Player)
		{
			Now += FString::Printf(TEXT(" and %.0f from %s"), Body->GetNearestGap(), Unit ? *Unit->GetUnitName() : TEXT("a body that is no unit"));
		}
	}
	FBSApartStats& Stats = ABSCreature::Apart;
	const bool bBad = Least < -Depth || Stats.DeepSeconds > MaxSeconds || Stats.Deepest > MaxDeep || Stats.DeepSecondsBeasts > MaxBeastSeconds || Stats.DeepestBeasts > MaxBeastDeep;
	const FString Line = FString::Printf(TEXT("BSCombatApart: within 8 m of %s now: %s. The watch (%s, %.1f s of creatures with a body beside them): a creature in a hero or an AI player at the deepest %.0f cm%s, %.2f s deeper than %.0f cm; creature in creature at the deepest %.0f cm, %.2f s deeper than %.0f cm. %s"),
		*Player->GetUnitName(), Now.IsEmpty() ? TEXT("no creature") : *Now, Stats.bOn ? TEXT("on") : TEXT("off"), Stats.Seconds, Stats.Deepest,
		Stats.DeepestWho.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *Stats.DeepestWho), Stats.DeepSeconds, Depth, Stats.DeepestBeasts, Stats.DeepSecondsBeasts, Depth,
		bBad ? *FString::Printf(TEXT("NO: bodies share a place (allowed: none now; %.2f s and %.0f cm with a hero; %.2f s and %.0f cm between creatures)"), MaxSeconds, MaxDeep, MaxBeastSeconds, MaxBeastDeep) : TEXT("yes: no two share a place"));
	if (bBad)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
	}
	Stats.Reset();
}

void UBSCombatCheats::BSCombatWatch(FName What, float Distance, float Yaw, float Pitch)
{
	APlayerController* Controller = GetPlayerController();
	const UBSCombatComponent* Player = GetPlayer();
	UWorld* World = GetWorld();
	if (!Controller || !Player || !World)
	{
		return;
	}
	FVector At = Player->GetUnitLocation();
	FString Whom = Player->GetUnitName();
	if (!What.IsNone() && What != TEXT("player"))
	{
		const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
		const ABSCreature* Body = Creatures ? Creatures->FindNearestOfKind(What, At, 6000.f) : nullptr;
		if (!Body)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSCombatWatch %s: none within 60 m"), *What.ToString());
			return;
		}
		At = Body->GetActorLocation();
		Whom = Body->GetCombat()->GetUnitName();
	}
	const FRotator Along(Pitch, Yaw, 0.f);
	const FVector Eye = At - Along.Vector() * Distance;
	ACameraActor* Camera = TestCamera.Get();
	if (!Camera)
	{
		Camera = World->SpawnActor<ACameraActor>(Eye, Along);
		TestCamera = Camera;
	}
	if (Camera)
	{
		Camera->SetActorLocationAndRotation(Eye, Along);
		Camera->GetCameraComponent()->SetFieldOfView(55.f);
		Camera->GetCameraComponent()->SetConstraintAspectRatio(false);
		Controller->SetViewTarget(Camera);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatWatch: a fixed camera %.0f cm from %s, looking along yaw %.0f, pitch %.0f"), Distance, *Whom, Yaw, Pitch);
}

void UBSCombatCheats::BSCombatWatchOff()
{
	APlayerController* Controller = GetPlayerController();
	if (Controller && Controller->GetPawn())
	{
		Controller->SetViewTarget(Controller->GetPawn());
	}
}

void UBSCombatCheats::BSCombatSpawnOnAI(FName CreatureId, float Offset)
{
	UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	const UBSCombatComponent* Player = GetPlayer();
	const UWorld* World = GetWorld();
	const UBSAIPlayerSubsystem* People = World ? World->GetSubsystem<UBSAIPlayerSubsystem>() : nullptr;
	if (!Creatures || !Player || !People)
	{
		return;
	}
	if (CreatureId.IsNone())
	{
		CreatureId = TEXT("cr_furrow_boar");
	}
	TArray<FBSNearbyHero> Heroes;
	People->GetHeroesNear(Player->GetUnitLocation(), 6000.f, Heroes, true);
	if (Heroes.Num() == 0)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatSpawnOnAI %s: no AI player has a body within 60 m"), *CreatureId.ToString());
		return;
	}
	const FVector At = Heroes[0].Location + FVector(Offset, 0.f, 0.f);
	const int32 Camp = Creatures->AddCamp(CreatureId, At, 1.f, 1);
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatSpawnOnAI %s: %s %.0f cm from the middle of %s at x=%.0f y=%.0f"), *CreatureId.ToString(), Camp == INDEX_NONE ? TEXT("no such kind") : TEXT("made"),
		Offset, *Heroes[0].Identity.Name, Heroes[0].Location.X, Heroes[0].Location.Y);
}

void UBSCombatCheats::BSCombatExpectMount(int32 Riding)
{
	const UBSCombatComponent* Player = GetPlayer();
	const UBSMountComponent* Mount = (Player && Player->GetOwner()) ? Player->GetOwner()->FindComponentByClass<UBSMountComponent>() : nullptr;
	if (!Mount)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectMount %d: NO, the player has no hero"), Riding);
		return;
	}
	const EBSMountState State = Mount->GetState();
	const bool bOn = State == EBSMountState::Mounted;
	const bool bEndState = State == EBSMountState::Mounted || State == EBSMountState::OnFoot;
	const TCHAR* Word = State == EBSMountState::Mounted ? TEXT("in the saddle") : State == EBSMountState::GettingOn ? TEXT("getting on")
		: State == EBSMountState::GettingOff ? TEXT("getting off") : TEXT("on foot");
	const FString Line = FString::Printf(TEXT("BSCombatExpectMount %d: %s is %s, %s"), Riding, *Player->GetUnitName(), Word, Player->IsInCombat() ? TEXT("in a fight") : TEXT("out of a fight"));
	if (bEndState && bOn == (Riding != 0))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s: yes"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s: NO, he was expected %s"), *Line, Riding != 0 ? TEXT("in the saddle") : TEXT("on foot"));
	}
}

void UBSCombatCheats::BSCombatDashCut(float AfterCm)
{
	if (UBSCombatComponent* Player = GetPlayer())
	{
		Player->CutNextDash(AfterCm);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatDashCut: %s's next dash is cut short %s"), *Player->GetUnitName(), AfterCm < 0.f ? TEXT("in its target's middle") : *FString::Printf(TEXT("after %.0f cm"), AfterCm));
	}
}

void UBSCombatCheats::BSCombatExpectFree(float AboveZ)
{
	const UBSCombatComponent* Player = GetPlayer();
	const ACharacter* Body = Player ? Cast<ACharacter>(Player->GetOwner()) : nullptr;
	if (!Body)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectFree: NO, the player has no hero"));
		return;
	}
	FString What;
	const bool bFree = Player->IsPlaceFree(&What);
	const bool bGround = Player->IsDead() || Body->GetCharacterMovement()->IsMovingOnGround();
	const FVector Here = Body->GetActorLocation();
	const double Feet = Here.Z - Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const FString Line = FString::Printf(TEXT("BSCombatExpectFree: %s at x=%.0f y=%.0f, his feet at z=%.0f (asked: %.0f or higher), %s, %s"), *Player->GetUnitName(), Here.X, Here.Y, Feet, AboveZ,
		bGround ? TEXT("on the ground") : TEXT("in the air"), bFree ? TEXT("in no wall and no body") : *FString::Printf(TEXT("standing in %s"), *What));
	if (bFree && bGround && Feet >= AboveZ)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s: yes"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s: NO"), *Line);
	}
}

void UBSCombatCheats::BSCombatKillTarget(int32 FromInside)
{
	UBSCombatComponent* Player = GetPlayer();
	UBSCombatComponent* Aimed = Player ? Player->GetTarget() : nullptr;
	AActor* Hero = Player ? Player->GetOwner() : nullptr;
	if (!Aimed || !Hero || Aimed->IsDead())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatKillTarget: the player has no living target"));
		return;
	}
	if (FromInside != 0)
	{
		const FVector There = Aimed->GetUnitLocation();
		Hero->SetActorLocation(FVector(There.X, There.Y, Hero->GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
	}
	const float Gap = Aimed->GetGapTo(Player);
	Aimed->ApplyDamage(1000000.f, Player, TEXT("test_blow"), false);
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatKillTarget: %s dies %.0f cm from %s's body%s"), *Aimed->GetUnitName(), Gap, *Player->GetUnitName(), FromInside != 0 ? TEXT(" (he was put in its middle)") : TEXT(""));
}

void UBSCombatCheats::BSCombatDieNow()
{
	UBSCombatComponent* Player = GetPlayer();
	if (!Player || Player->IsDead())
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatDieNow: the player has no living hero"));
		return;
	}
	Player->ApplyDamage(1000000.f, nullptr, TEXT("test_blow"), false);
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatDieNow: %s"), *UBSCombatSubsystem::Describe(Player));
}

void UBSCombatCheats::BSCombatExpectDeadClear(float Gap, float Radius)
{
	const UBSCombatComponent* Player = GetPlayer();
	const UWorld* World = GetWorld();
	if (!Player || !World)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectDeadClear: NO, there is no player"));
		return;
	}
	int32 Dead = 0;
	float Least = 1.e9f;
	FString Who;
	for (TActorIterator<ABSCreature> It(World); It; ++It)
	{
		const UBSCombatComponent* Unit = It->GetCombat();
		if (!Unit || !Unit->IsDead() || FVector::Dist2D(Unit->GetUnitLocation(), Player->GetUnitLocation()) > Radius)
		{
			continue;
		}
		++Dead;
		const float Lies = Unit->GetGapTo(Player);
		if (Lies < Least)
		{
			Least = Lies;
			Who = Unit->GetUnitName();
		}
	}
	if (Dead > 0 && Least >= Gap)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatExpectDeadClear %.0f: %d dead within %.0f cm of %s, the nearest (%s) lies %.0f cm from his body: yes"), Gap, Dead, Radius, *Player->GetUnitName(), *Who, Least);
	}
	else if (Dead > 0)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectDeadClear %.0f: %d dead within %.0f cm of %s, the nearest (%s) lies %.0f cm from his body: NO, he stands in it"), Gap, Dead, Radius, *Player->GetUnitName(), *Who, Least);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectDeadClear %.0f: NO, no dead creature lies within %.0f cm of %s"), Gap, Radius, *Player->GetUnitName());
	}
}

void UBSCombatCheats::BSCombatStrike(float Amount)
{
	if (UBSCombatComponent* Player = GetPlayer())
	{
		const float Taken = Player->ApplyDamage(Amount, nullptr, TEXT("test_blow"), false);
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatStrike %.0f: %.0f taken; %s"), Amount, Taken, *UBSCombatSubsystem::Describe(Player));
	}
}

void UBSCombatCheats::BSCombatExpectFight(int32 Fighting)
{
	const UBSCombatComponent* Player = GetPlayer();
	if (!Player)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectFight %d: NO, there is no player"), Fighting);
		return;
	}
	const FString Line = FString::Printf(TEXT("BSCombatExpectFight %d: %s is %s"), Fighting, *Player->GetUnitName(), Player->IsInCombat() ? TEXT("in a fight") : TEXT("out of a fight"));
	if (Player->IsInCombat() == (Fighting != 0))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s: yes"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s: NO"), *Line);
	}
}

void UBSCombatCheats::BSCombatExpectNear(FName CreatureId, float Within)
{
	const UBSCombatComponent* Player = GetPlayer();
	const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	const ABSCreature* Body = (Player && Creatures) ? Creatures->FindNearestOfKind(CreatureId, Player->GetUnitLocation(), 100000.f) : nullptr;
	if (!Body)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectNear %s %.0f: NO, there is none"), *CreatureId.ToString(), Within);
		return;
	}
	const float Gap = Body->GetCombat()->GetGapTo(Player);
	const AActor* Hero = Player->GetOwner();
	const FString Line = FString::Printf(TEXT("BSCombatExpectNear %s %.0f: %s is %.0f cm from %s (it goes at %.0f cm/s, he at %.0f; it is %s)"), *CreatureId.ToString(), Within, *Body->GetCombat()->GetUnitName(), Gap,
		*Player->GetUnitName(), Body->GetVelocity().Size2D(), Hero ? Hero->GetVelocity().Size2D() : 0.0, ABSCreature::StateWord(Body->GetState()));
	if (Gap <= Within)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s: yes"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s: NO, it was expected within %.0f cm"), *Line, Within);
	}
}

void UBSCombatCheats::BSCombatExpectHowls(FName CreatureId, int32 AtLeast, float Radius)
{
	const UBSCombatComponent* Player = GetPlayer();
	UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	if (!Player || !Creatures)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatExpectHowls %s: NO, no hero or no creatures"), *CreatureId.ToString());
		return;
	}
	TArray<ABSCreature*> Near;
	Creatures->GetCreaturesNear(Player->GetUnitLocation(), Radius, Near);
	int32 Howls = 0;
	int32 Bodies = 0;
	FString Each;
	for (const ABSCreature* Body : Near)
	{
		if (!Body || Body->GetCreatureId() != CreatureId || Body->GetState() == EBSCreatureState::Dead)
		{
			continue;
		}
		++Bodies;
		Howls += Body->GetHowlCount();
		Each += FString::Printf(TEXT("%s%s (level %d, %s, %d howls, %.0f m off)"), Each.IsEmpty() ? TEXT("") : TEXT("; "), *Body->GetCombat()->GetUnitName(), Body->GetCombat()->GetLevel(),
			ABSCreature::StateWord(Body->GetState()), Body->GetHowlCount(), FVector::Dist2D(Body->GetActorLocation(), Player->GetUnitLocation()) / 100.0);
	}
	const FString Line = FString::Printf(TEXT("BSCombatExpectHowls %s %d: %d howls by %d of them within %.0f m, the sun %.1f degrees up: %s"), *CreatureId.ToString(), AtLeast, Howls, Bodies, Radius / 100.f,
		Creatures->GetSunDegreesNow(), Each.IsEmpty() ? TEXT("none") : *Each);
	if (Bodies > 0 && (AtLeast > 0 ? Howls >= AtLeast : Howls == 0))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s: yes"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s: NO"), *Line);
	}
}

void UBSCombatCheats::BSCombatExpectKillXp(FName CreatureId, int32 Expected)
{
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	if (!Combat)
	{
		return;
	}
	const UBSCombatSubsystem::FKillExperience& Kill = Combat->GetLastKillExperience();
	const int32 Rule = FMath::RoundToInt32(static_cast<float>(Kill.Base) * Combat->GetData().KillExperienceShare(Kill.CreatureLevel, Kill.HeroLevel) * Kill.WornFactor);
	const int32 Wanted = Expected >= 0 ? Expected : Rule;
	const bool bOk = Kill.Count > 0 && Kill.Creature == CreatureId && Kill.Gained == Wanted;
	const FString Line = FString::Printf(TEXT("BSCombatExpectKillXp %s: kill #%d of %s (level %d) by a level %d hero: %d x %.3f (share) x %.2f (worn gear) = %d experience; expected %d: %s"),
		*CreatureId.ToString(), Kill.Count, *Kill.Creature.ToString(), Kill.CreatureLevel, Kill.HeroLevel, Kill.Base, Kill.Share, Kill.WornFactor, Kill.Gained, Wanted,
		bOk ? TEXT("yes") : TEXT("NO"));
	if (bOk)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Line);
	}
}

void UBSCombatCheats::BSCombatRollDrops(FName CreatureId, int32 Times, FName Item, int32 AtLeast, int32 AtMost)
{
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const FBSCreatureSpec* Creature = Combat ? Combat->GetData().FindCreature(CreatureId) : nullptr;
	if (!Creature || Times <= 0)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSCombatRollDrops %s %d: NO SUCH creature (or no rolls asked)"), *CreatureId.ToString(), Times);
		return;
	}
	TMap<FName, int32> Came;
	for (int32 Roll = 0; Roll < Times; ++Roll)
	{
		TSet<FName> ThisRoll;
		Combat->RollDrops(*Creature, [&ThisRoll](FName Got, int32 /*Count*/) { ThisRoll.Add(Got); }, /*Recipient=*/nullptr);
		for (const FName& Got : ThisRoll)
		{
			++Came.FindOrAdd(Got);
		}
	}
	for (const TPair<FName, int32>& Pair : Came)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatRollDrops %s x%d: %s came up %d times"), *CreatureId.ToString(), Times, *Pair.Key.ToString(), Pair.Value);
	}
	if (Item.IsNone())
	{
		return;
	}
	const int32 Count = Came.FindRef(Item);
	const bool bOk = Count >= AtLeast && Count <= AtMost;
	const FString Line = FString::Printf(TEXT("BSCombatRollDrops %s x%d %s: came up %d times, expected %d to %d: %s"),
		*CreatureId.ToString(), Times, *Item.ToString(), Count, AtLeast, AtMost,
		bOk ? TEXT("yes") : TEXT("NO"));
	if (bOk)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Line);
	}
}
