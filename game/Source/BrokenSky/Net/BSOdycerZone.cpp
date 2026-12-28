#include "BSOdycerZone.h"
#include "BSOdycerIsolation.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Core/BSGameSettings.h"
#include "HAL/FileManager.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "UnrealClient.h"
#include "Misc/Paths.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Subsystems/WorldSubsystem.h"

namespace
{
	bool LocalAuthority(const USubsystem* System)
	{
		static const TSet<FName> Names = {
			TEXT("BSSaveSubsystem"), TEXT("BSHeroWaySubsystem"), TEXT("BSNetRealm"),
			TEXT("BSNetAccount"), TEXT("BSNetCombatSubsystem"), TEXT("BSCombatSubsystem"),
			TEXT("BSQuestSession"), TEXT("BSQuestSubsystem"), TEXT("BSNpcSubsystem"),
			TEXT("BSCreatureSubsystem"), TEXT("BSAIPlayerSubsystem"), TEXT("BSItemSubsystem"),
			TEXT("BSDemonSubsystem"), TEXT("BSPartySubsystem"), TEXT("BSRuneSubsystem"),
			TEXT("BSReturnSubsystem"), TEXT("BSTravelSubsystem"), TEXT("BSStableSubsystem")
		};
		return Names.Contains(System->GetClass()->GetFName());
	}
}

bool FBSOdycerZone::Start(UWorld* World, int32 Direction, bool bWelcome)
{
	if (!BSIsOdycerClient() || !World || !World->GetGameInstance()) return false;
	for (const USubsystem* S : World->GetSubsystemArrayCopy<UWorldSubsystem>())
		if (LocalAuthority(S)) return false;
	for (const USubsystem* S : World->GetGameInstance()->GetSubsystemArrayCopy<UGameInstanceSubsystem>())
		if (LocalAuthority(S)) return false;
	const FString Package = World->GetOutermost()->GetName();
	bLoaded = Package == TEXT("/Game/BrokenSky/Maps/L_Zone");
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	// Private duo only. Never infer appearance from roster order or a display name.
	bLocalLyra = FParse::Param(FCommandLine::Get(), TEXT("BSLocalLyra"));
	FParse::Value(FCommandLine::Get(), TEXT("-BSLyraActor="), LyraActor);
	bPartyReplay = FParse::Param(FCommandLine::Get(), TEXT("BSPartyReplay")) &&
		FParse::Param(FCommandLine::Get(), TEXT("unattended")) && !Direction && bLoaded;
#endif
	if (!bLoaded && Package != TEXT("/Engine/Maps/Entry")) return false;
	UE_LOG(LogTemp, Display, TEXT("SkyClient isolated map=%s"), *Package);
	bool bWalk = false;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	bWalk = FParse::Param(FCommandLine::Get(), TEXT("BSHewnwoodWalk"));
	if (bWalk && (!bLoaded || Direction || bWelcome || !FApp::IsUnattended() ||
		!FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) ||
		!FParse::Param(FCommandLine::Get(), TEXT("BSOdycerHewnwood")) ||
		FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField")))) return false;
#endif
	if (!bWalk && (!bLoaded || Direction != 1 || !bWelcome)) return true;

	FString Path, Steps;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-BSOdycerRoute="), Path) ||
		IFileManager::Get().FileSize(*Path) > 4096 || !FFileHelper::LoadFileToString(Steps, *Path)) return false;
	Steps.TrimStartAndEndInline();
	if (Steps.IsEmpty()) return false;
	FIntPoint Cell(0, 0);
	for (TCHAR Step : Steps)
	{
		switch (Step)
		{
		case '|':
			if (bWalk || QuestStop != INDEX_NONE || Route.IsEmpty()) return false;
			QuestStop = Route.Num();
			continue;
		case 'E': ++Cell.X; break;
		case 'W': --Cell.X; break;
		case 'S': ++Cell.Y; break;
		case 'N': --Cell.Y; break;
		default: return false;
		}
		Route.Add(Cell);
	}
	return true;
}

FVector FBSOdycerZone::Project(FVector Relative) const
{
	if (!bLoaded) return Relative;
	return FVector(-153125. + Relative.Y, 56750. + Relative.X, 924. + Relative.Z);
}

bool FBSOdycerZone::Next(const FVector& Confirmed, int32& X, int32& Z, bool& bTalk)
{
	const FIntPoint Here(FMath::FloorToInt(Confirmed.Y / 50. + .5), FMath::FloorToInt(Confirmed.X / 50. + .5));
	while (Route.IsValidIndex(Cursor) && Route[Cursor] == Here) ++Cursor;
	if (Cursor == Route.Num() || Cursor == QuestStop)
	{
		QuestStop = INDEX_NONE;
		bTalk = true;
		UE_LOG(LogTemp, Display, TEXT("SkyClient completed path steps=%d feet=%s"), Cursor, *Project(Confirmed).ToString());
		return true;
	}
	const FIntPoint Delta = Route[Cursor] - Here;
	if (FMath::Abs(Delta.X) + FMath::Abs(Delta.Y) != 1) return false;
	X = Delta.X;
	Z = Delta.Y;
	return true;
}

// Presentation only. These actors have no controller, gameplay components,
// collision or replicated transform. All peers use the pilot human body.
// The local model only displays equipment confirmed by a native bag snapshot.
void FBSOdycerZone::SetPrimaryWeapon(FName ClassId)
{
	if (ClassId == WeaponClass) return;
	if (OffWeapon.IsValid()) OffWeapon->DestroyComponent();
	OffWeapon.Reset();
	if (Weapon.IsValid())
	{
		Weapon->DestroyComponent();
		Weapon.Reset();
		UE_LOG(LogTemp, Display, TEXT("SkyClient %s removed"), WeaponClass == TEXT("cl_knight") ? TEXT("sword") : WeaponClass == TEXT("cl_mage") ? TEXT("staff") : WeaponClass == TEXT("cl_skirmisher") ? TEXT("daggers") : WeaponClass == TEXT("cl_mender") ? TEXT("crook") : TEXT("bow"));
	}
	PrimaryClip.Reset();
	WeaponClass = ClassId;
}

void FBSOdycerZone::ShowRuneImpact(const FVector& Target)
{
	const FView* Local = Views.Find(FString());
	if (!Local || !Local->Model.IsValid()) return;
	if (UNiagaraSystem* Impact = LoadObject<UNiagaraSystem>(nullptr,
		TEXT("/Game/BrokenSky/VFX/Skills/Mage/NS_RuneBolt_Impact.NS_RuneBolt_Impact")))
	{
		UNiagaraFunctionLibrary::SpawnSystemAtLocation(Local->Model->GetWorld(), Impact,
			Project(Target) + FVector(0., 0., 95.));
	}
}

void FBSOdycerZone::ShowPrimary(const FVector& Target)
{
	const FView* Local = Views.Find(FString());
	if (!Local || !Local->Model.IsValid() || !Weapon.IsValid() || !PrimaryClip.IsValid()) return;
	ASkeletalMeshActor* Model = Local->Model.Get();
	const FVector Aim = Project(Target) - Model->GetActorLocation();
	if (Aim.SizeSquared2D() > 1.) Model->SetActorRotation(FRotator(0., Aim.Rotation().Yaw - 90., 0.));
	Model->GetSkeletalMeshComponent()->PlayAnimation(PrimaryClip.Get(), false);
	ShotEnd = Model->GetWorld()->GetTimeSeconds() + PrimaryClip->GetPlayLength();
	if (WeaponClass == TEXT("cl_mage"))
	{
		if (UNiagaraSystem* Gather = LoadObject<UNiagaraSystem>(nullptr,
			TEXT("/Game/BrokenSky/VFX/Skills/Mage/NS_RuneBolt_Gather.NS_RuneBolt_Gather")))
		{
			UNiagaraFunctionLibrary::SpawnSystemAtLocation(Model->GetWorld(), Gather,
				Model->GetActorLocation() + FVector(0., 0., 125.), Aim.Rotation());
		}
	}
	else if (WeaponClass == TEXT("cl_mender"))
	{
		if (UNiagaraSystem* Impact = LoadObject<UNiagaraSystem>(nullptr,
			TEXT("/Game/BrokenSky/VFX/Skills/Mender/NS_DawnSpark_Impact.NS_DawnSpark_Impact")))
		{
			UNiagaraFunctionLibrary::SpawnSystemAtLocation(Model->GetWorld(), Impact,
				Project(Target) + FVector(0., 0., 95.), Aim.Rotation());
		}
		UE_LOG(LogTemp, Display, TEXT("SkyClient confirmed crook cast"));
	}
	else if (WeaponClass == TEXT("cl_archer")) UE_LOG(LogTemp, Display, TEXT("SkyClient confirmed bow shot"));
}

bool FBSOdycerZone::UpdateView(UWorld* World, const FVector& Display, const TMap<FString, FVector>& Peers, float DeltaTime)
{
	if (!Body.IsValid())
	{
		Body.Reset(LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/BrokenSky/Characters/HumanM/SK_HumanM.SK_HumanM")));
		Idle.Reset(LoadObject<UAnimSequence>(nullptr, TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Idle.A_Hero_Idle")));
		Walk.Reset(LoadObject<UAnimSequence>(nullptr, TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Run.A_Hero_Run")));
		if (!Body.IsValid() || !Idle.IsValid() || !Walk.IsValid()) return false;
	}
	for (auto It = Views.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsEmpty() && !Peers.Contains(It.Key()))
		{
			It.Value().Seat.Clear();
			if (It.Value().Model.IsValid()) It.Value().Model->Destroy();
			It.RemoveCurrent();
		}
	}
	auto Place = [&](const FString& Id, const FVector& Relative)
	{
		FView& View = Views.FindOrAdd(Id);
		const FVector Goal = Project(Relative);
		ASkeletalMeshActor* Model = View.Model.Get();
		if (!Model)
		{
			Model = World->SpawnActor<ASkeletalMeshActor>(Goal, FRotator::ZeroRotator);
			if (!Model) return false;
			View.Model = Model;
			Model->SetActorEnableCollision(false);
			USkeletalMeshComponent* Mesh = Model->GetSkeletalMeshComponent();
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			USkeletalMesh* Appearance = Body.Get();
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
			if (Id.IsEmpty() ? bLocalLyra : Id == LyraActor)
			{
				Appearance = LoadObject<USkeletalMesh>(nullptr,
					TEXT("/Game/BrokenSky/Characters/HumanF/SK_HumanF.SK_HumanF"));
				if (!Appearance) return false;
				UE_LOG(LogTemp, Display, TEXT("SkyParty Lyra HumanF local=%d"), Id.IsEmpty());
			}
#endif
			Mesh->SetSkeletalMesh(Appearance);
			Mesh->PlayAnimation(Idle.Get(), true);
			UE_LOG(LogTemp, Display, TEXT("SkyClient human view local=%d collision=%d"), Id.IsEmpty(), Model->GetActorEnableCollision());
		}
		if (Id.IsEmpty() && !WeaponClass.IsNone() && !Weapon.IsValid())
		{
			const FBSClassGear* Gear = UBSGameSettings::Get()->FindGear(WeaponClass);
			USkeletalMeshComponent* Mesh = Model->GetSkeletalMeshComponent();
			if (!Gear) return false;
			const bool bSword = WeaponClass == TEXT("cl_knight");
			const bool bTwin = WeaponClass == TEXT("cl_skirmisher");
			const bool bMage = WeaponClass == TEXT("cl_mage");
			const bool bMender = WeaponClass == TEXT("cl_mender");
			if (!PrimaryClip.IsValid())
				PrimaryClip.Reset(LoadObject<UAnimSequence>(nullptr, bTwin
					? TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Attack1HTwin.A_Hero_Attack1HTwin")
					: bSword ? TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Attack1H.A_Hero_Attack1H")
					: (bMender || bMage) ? TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Cast.A_Hero_Cast")
					: TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Shoot.A_Hero_Shoot")));
			if (!PrimaryClip.IsValid()) return false;
			auto AttachPiece = [&](const FBSGearPiece& Part) -> UStaticMeshComponent*
			{
				if (!Mesh->DoesSocketExist(Part.DrawnSocket)) return nullptr;
				UStaticMesh* Asset = Cast<UStaticMesh>(Part.Mesh.TryLoad());
				if (!Asset) return nullptr;
				UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(Model);
				Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Piece->SetCanEverAffectNavigation(false);
				Piece->SetStaticMesh(Asset);
				Piece->SetupAttachment(Mesh, Part.DrawnSocket);
				Piece->RegisterComponent();
				UE_LOG(LogTemp, Display, TEXT("SkyClient %s %s socket=%s collision=%d"),
					bSword ? TEXT("sword") : bTwin ? TEXT("daggers") : bMage ? TEXT("staff") : bMender ? TEXT("crook") : TEXT("bow"),
					*Asset->GetName(), *Piece->GetAttachSocketName().ToString(), int32(Piece->GetCollisionEnabled()));
				return Piece;
			};
			Weapon = AttachPiece(Gear->MainHand);
			if (!Weapon.IsValid()) return false;
			if (bTwin)
			{
				OffWeapon = AttachPiece(Gear->OffHand);
				if (!OffWeapon.IsValid())
				{
					Weapon->DestroyComponent();
					Weapon.Reset();
					return false;
				}
			}
		}
		if (Transit.InTransit(Id)) return Transit.Place(View.Seat, Id, *Model, Goal, Relative.Y, DeltaTime);
		if (View.Seat.Current)
		{
			View.Seat.Clear();
			Model->GetSkeletalMeshComponent()->PlayAnimation(Idle.Get(), true);
			View.bWalking = false;
		}
		const FVector Old = Model->GetActorLocation();
		const FVector NextLocation = Id.IsEmpty() || FVector::DistSquared(Old, Goal) > 40000.
			? Goal : FMath::VInterpTo(Old, Goal, DeltaTime, 12.f);
		const FVector Delta = NextLocation - Old;
		if (Delta.SizeSquared2D() > 1.)
		{
			View.LastMove = World->GetTimeSeconds();
			Model->SetActorRotation(FRotator(0., Delta.Rotation().Yaw - 90., 0.));
		}
		Model->SetActorLocation(NextLocation);
		const bool bMoving = World->GetTimeSeconds() - View.LastMove < .16;
		if (Id.IsEmpty() && ShotEnd > World->GetTimeSeconds() && Delta.SizeSquared2D() <= 1.) return true;
		const bool bEndShot = Id.IsEmpty() && ShotEnd > 0.;
		if (bEndShot || View.bWalking != bMoving)
		{
			if (bEndShot) ShotEnd = 0.;
			View.bWalking = bMoving;
			Model->GetSkeletalMeshComponent()->PlayAnimation(bMoving ? Walk.Get() : Idle.Get(), true);
		}
		return true;
	};
	if (!Place(FString(), Display)) return false;
	for (const auto& Pair : Peers)
		if (!Place(Pair.Key, Pair.Value)) return false;
	// Only smooth the model. Selection and attack range still use the snapshot.
	for (const auto& Pair : Creatures)
	{
		const auto* View = CreatureModels.Find(Pair.Key);
		if (!View || !View->IsValid()) continue;
		const FVector Goal = Project(Pair.Value.Feet);
		const FVector Old = View->Get()->GetActorLocation();
		if (Old.Equals(Goal, .01)) continue;
		const FVector Location = FVector::DistSquared(Old, Goal) > 10000.
			? Goal : FMath::VInterpTo(Old, Goal, DeltaTime, 18.f);
		View->Get()->SetActorLocation(Location);
	}
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (bPartyReplay)
	{
		const double Now = FPlatformTime::Seconds();
		if (ReplayStart == 0.) ReplayStart = Now;
		if (ReplayFrame < 3 && Now - ReplayStart >= 12. + 8. * ReplayFrame &&
			!FScreenshotRequest::IsScreenshotRequested())
		{
			const FString File = FPaths::Combine(FPaths::ScreenShotDir(),
				FString::Printf(TEXT("Party-%d.png"), ++ReplayFrame));
			FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(File), false, false);
			UE_LOG(LogTemp, Display, TEXT("SkyParty replay frame %d"), ReplayFrame);
		}
		if (ReplayFrame == 3 && Now - ReplayStart >= 31.)
		{
			bPartyReplay = false;
			FPlatformMisc::RequestExit(false, TEXT("SkyParty replay complete"));
		}
	}
#endif
	return true;
}

FVector FBSOdycerZone::CreatureViewPoint(const FString& Id, const FVector& Feet) const
{
	const auto* View = CreatureModels.Find(Id);
	return View && View->IsValid() ? View->Get()->GetActorLocation() : Project(Feet);
}

// The quest snapshot and the optional stall response supply these views.
void FBSOdycerZone::SyncContact(UWorld* World, int32 Index, const FString& ActorId, const FVector& Point)
{
	if (!bLoaded || !Idle.IsValid() || Index < 0 || Index >= 3) return;
	auto& Contact = Contacts[Index];
	if (ContactIds[Index] != ActorId)
	{
		if (Contact.IsValid()) Contact->Destroy();
		Contact.Reset();
		ContactIds[Index] = ActorId;
	}
	if (ActorId.IsEmpty()) return;
	const FVector Feet = Project(Point);
	if (Contact.IsValid())
	{
		if (!Contact->GetActorLocation().Equals(Feet)) Contact->SetActorLocation(Feet);
		return;
	}
	const bool bGiver = Index == 0;
	const TCHAR* Asset = Index == 2
		? TEXT("/Game/BrokenSky/Characters/TownManHumanM/SK_TownManHumanM.SK_TownManHumanM")
		: bGiver
		? TEXT("/Game/BrokenSky/Characters/TownWardenOrcF/SK_TownWardenOrcF.SK_TownWardenOrcF")
		: TEXT("/Game/BrokenSky/Characters/TownRobeOldHumanF/SK_TownRobeOldHumanF.SK_TownRobeOldHumanF");
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, Asset);
	if (!Mesh) return;
	ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>(Feet, FRotator(0, 78, 0));
	if (!Actor) return;
	Contact = Actor;
	if (Index == 2) Actor->SetActorScale3D(FVector(1.022));
	Actor->SetActorEnableCollision(false);
	USkeletalMeshComponent* Model = Actor->GetSkeletalMeshComponent();
	Model->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Model->SetSkeletalMesh(Mesh);
	Model->PlayAnimation(Idle.Get(), true);
	UE_LOG(LogTemp, Display, TEXT("SkyClient contact view %s actor=%s"), Index == 2 ? TEXT("Alder") : bGiver ? TEXT("Hegga") : TEXT("Maera"), *ActorId);
}

bool FBSOdycerZone::SyncCreatures(UWorld* World, TMap<FString, FCreature>&& Snapshot)
{
	if (!World || !bLoaded) return false;
	if (!Snapshot.IsEmpty())
	{
		if (!StoneBody.IsValid())
			StoneBody.Reset(LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/BrokenSky/Mounts/Driftstone/SK_Driftstone.SK_Driftstone")));
		if (!StoneIdle.IsValid())
			StoneIdle.Reset(LoadObject<UAnimSequence>(nullptr, TEXT("/Game/BrokenSky/Mounts/Driftstone/Animations/A_Driftstone_Idle.A_Driftstone_Idle")));
		if (!StoneBody.IsValid() || !StoneIdle.IsValid()) return false;
	}
	for (auto It = CreatureModels.CreateIterator(); It; ++It)
	{
		if (Snapshot.Contains(It.Key())) continue;
		if (It.Value().IsValid()) It.Value()->Destroy();
		UE_LOG(LogTemp, Display, TEXT("SkyClient Driftstone removed actor=%s"), *It.Key());
		It.RemoveCurrent();
	}
	for (const auto& Pair : Snapshot)
	{
		const FVector Point = Project(Pair.Value.Feet);
		auto& View = CreatureModels.FindOrAdd(Pair.Key);
		if (View.IsValid()) continue;
		// A plain mesh has no local combat, AI, movement or respawn logic.
		ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>(Point, FRotator::ZeroRotator);
		if (!Actor) return false;
		View = Actor;
		Actor->SetActorEnableCollision(false);
		USkeletalMeshComponent* Model = Actor->GetSkeletalMeshComponent();
		Model->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Model->SetSkeletalMesh(StoneBody.Get());
		Model->PlayAnimation(StoneIdle.Get(), true);
		UE_LOG(LogTemp, Display, TEXT("SkyClient Driftstone view actor=%s level=%u hp=%u/%u collision=%d"),
			*Pair.Key, uint32(Pair.Value.Level), Pair.Value.Health, Pair.Value.Maximum, int32(Actor->GetActorEnableCollision()));
	}
	Creatures = MoveTemp(Snapshot);
	return true;
}

void FBSOdycerZone::ClearView()
{
	for (auto& Pair : CreatureModels)
		if (Pair.Value.IsValid()) Pair.Value->Destroy();
	CreatureModels.Reset();
	Creatures.Reset();
	StoneIdle.Reset();
	StoneBody.Reset();
	for (int32 Index = 0; Index < 3; ++Index)
	{
		if (Contacts[Index].IsValid()) Contacts[Index]->Destroy();
		Contacts[Index].Reset();
		ContactIds[Index].Reset();
	}
	for (auto& Pair : Views)
	{
		Pair.Value.Seat.Clear();
		if (Pair.Value.Model.IsValid()) Pair.Value.Model->Destroy();
	}
	Views.Reset();
	Idle.Reset();
	Walk.Reset();
	PrimaryClip.Reset();
	Weapon.Reset();
	OffWeapon.Reset();
	ShotEnd = 0.;
	WeaponClass = NAME_None;
	Body.Reset();
}
