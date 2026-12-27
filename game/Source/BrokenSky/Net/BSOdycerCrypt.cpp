#include "BSOdycerMode.h"
#include "BSNetCall.h"
#include "BSText.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Materials/MaterialInterface.h"
#include "Engine/PointLight.h"
#include "Components/PointLightComponent.h"

void ABSOdycerMode::SendCrypt(const FString& Action, int32 Direction)
{
	if (bCryptBusy || bDone) return;
	bCryptBusy = true;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	Request->SetStringField(TEXT("action"), Action);
	Request->SetNumberField(TEXT("sequence"), ++CryptSequence);
	if (Direction >= 0) Request->SetNumberField(TEXT("direction"), Direction);
	if (Action == TEXT("attack"))
	{
		Request->SetStringField(TEXT("target"), CryptTarget);
		const auto& Enemy = CryptUnits.FindChecked(CryptTarget);
		Zone.ShowPrimary(Enemy.Feet);
		++CryptAttacks;
		UE_LOG(LogTemp, Display, TEXT("SkyCrypt strike kind=%d target=%s hp=%d"), Enemy.Kind, *CryptTarget, Enemy.HP);
	}
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/crypt"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this), Action](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->ReadCrypt(Reply, Action);
		}, 15.f);
}

void ABSOdycerMode::ReadCrypt(const FBSNetAnswer& Reply, const FString& Action)
{
	bCryptBusy = false;
	if (bDone) return;
	const FString Status = Reply.Text(TEXT("status"));
	if (!Reply.bOk || !Reply.Body.IsValid() || Status == TEXT("denied") || Status == TEXT("party"))
	{
		CryptError = FBSText::GetLanguage() == TEXT("fr") ? TEXT("Crypte indisponible") : TEXT("Crypt unavailable");
		UE_LOG(LogTemp, Warning, TEXT("SkyCrypt refused %s %s %s"), *Action, *Status, *Reply.Why);
		CryptNext = FPlatformTime::Seconds()+1.;
		return;
	}
	CryptError.Reset();
	if (Status == TEXT("outside"))
	{
		UE_LOG(LogTemp, Display, TEXT("SkyCrypt outside copy=%s"), *CryptCopy);
		ClearCrypt();
		CryptPhase = 6;
		CryptAt = FPlatformTime::Seconds()+2.;
		NextInput = FPlatformTime::Seconds()+.65;
		RequestTitles(TEXT("list"), 0);
		RequestFeats();
		return;
	}
	const FString Copy = Reply.Text(TEXT("instance"));
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if ((Status != TEXT("inside") && Status != TEXT("cleared")) || Copy.IsEmpty() || !Copy.IsNumeric() ||
		Copy == TEXT("0") || (!CryptCopy.IsEmpty() && Copy != CryptCopy) ||
		!Reply.Body->TryGetArrayField(TEXT("actors"), Rows) || Rows->Num() > 16) return Fail();
	TMap<FString, FCryptUnit> Units;
	for (const auto& Value : *Rows)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FString Id;
		FCryptUnit Unit;
		double X, Z;
		if (!Value->TryGetObject(Row) || !Row->IsValid() || !(*Row)->TryGetStringField(TEXT("actor"), Id) ||
			Id.IsEmpty() || Units.Contains(Id) || !(*Row)->TryGetNumberField(TEXT("kind"), Unit.Kind) ||
			Unit.Kind < 0 || Unit.Kind > 2 || !(*Row)->TryGetNumberField(TEXT("x"), X) ||
			!(*Row)->TryGetNumberField(TEXT("z"), Z) || !FMath::IsFinite(X) || !FMath::IsFinite(Z) ||
			!(*Row)->TryGetNumberField(TEXT("hp"), Unit.HP) || !(*Row)->TryGetNumberField(TEXT("maximum"), Unit.MaxHP) ||
			Unit.MaxHP <= 0 || Unit.HP < 0 || Unit.HP > Unit.MaxHP) return Fail();
		Unit.Feet = FVector(Z*100., X*100., 0.);
		Units.Add(Id,Unit);
	}
	if (CryptCopy.IsEmpty())
	{
		if (!Units.Contains(ActorId)) return Fail();
		CryptAnchor = Units[ActorId].Feet;
		CryptCopy = Copy;
		bPartyOpen = false;
		bCryptWon = false;
		CryptPhase = 2;
		CryptAt = 0.;
		CryptAttacks = 0;
		UE_LOG(LogTemp,Display,TEXT("SkyCrypt entered copy=%s actor=%s party=%d"), *Copy,*ActorId,PartyIds.Num());
	}
	CryptTarget.Reset();
	int32 Priority = 3;
	// Separate overlapping spawn points visually. Never send these offsets to Zig.
	TArray<FString> Keys;
	Units.GetKeys(Keys);
	Keys.Sort();
	int32 Slot = 0, Guards = 0;
	for (const FString& Id : Keys)
	{
		auto& Unit = Units[Id];
		Unit.Feet = (Unit.Feet-CryptAnchor)*1.65 + FVector(0.,0.,12000.);
		if (!Unit.Kind)
		{
			Unit.Feet += FVector((Slot%2)*182.-91., (Slot/2)*148.-74. + (Slot%2)*54.-27., 0.);
			++Slot;
		}
		if (Unit.Kind == 1 && Guards++) Unit.Feet.X += 148.;
		if (Unit.Kind && Unit.HP && Unit.Kind < Priority) { Priority = Unit.Kind; CryptTarget = Id; }
	}
	if (Action == TEXT("poll") && Units.Contains(ActorId) && CryptUnits.Contains(ActorId) &&
		(CryptPhase == 9 || CryptPhase == 10))
	{
		const double Step = Units[ActorId].Feet.X - CryptUnits[ActorId].Feet.X;
		if (FMath::Abs(Step)>1.) UE_LOG(LogTemp,Display,TEXT("SkyCrypt motion cm=%.1f"),Step/1.65);
	}
	CryptUnits = MoveTemp(Units);
	if (Status == TEXT("cleared") && !bCryptWon)
	{
		CryptGold = int32(Reply.Int(TEXT("gold"),-1));
		CryptXP = int32(Reply.Int(TEXT("xp"),-1));
		if (CryptGold < 0 || CryptXP < 0) return Fail();
		bCryptWon = true;
		CryptAt = FPlatformTime::Seconds() + 1.;
		CryptPhase = 4;
		UE_LOG(LogTemp,Display,TEXT("SkyCrypt cleared copy=%s gold=%d xp=%d strikes=%d"),*Copy,CryptGold,CryptXP,CryptAttacks);
	}
}

bool ABSOdycerMode::TickCrypt(APlayerController& PC, double Now, float Delta)
{
	bool Probe = false;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	Probe = HonorRole >= 0 && FParse::Param(FCommandLine::Get(),TEXT("BSOdycerCryptProbe"));
	auto Shot = [&](const TCHAR* Name)
	{
		if (HonorRole < 2)
			FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ScreenShotDir(),FString(Name)+TEXT(".png")),true,false);
	};
	if (Probe)
	{
		if (Now-Started > 300. || !CryptError.IsEmpty()) { Fail(); return true; }
		if (CryptPhase == 0 && (Peers.Num() == 3 || PartyIds.Num() == 4) && !bPartyPoll && Now >= CryptNext)
		{
			bPartyOpen = true;
			NextPartyPoll = Now + 3.;
			CryptNext = Now + .75;
			if (PartyIds.Num() == 4)
			{
				UE_LOG(LogTemp,Display,TEXT("SkyCrypt party ready role=%d"),HonorRole);
				CryptPhase = 1;
				CryptAt = Now + 1.5;
				Shot(TEXT("Crypt-party"));
			}
			else if (HonorRole == 0)
			{
				TArray<FString> Ids;
				Peers.GetKeys(Ids);
				Ids.Sort();
				if (Now >= CryptAt)
				{
					for (const auto& Id : Ids)
						if (!PartyIds.Contains(Id))
						{
							SendParty(TEXT("invite"),Id);
							CryptAt = Now + 2.5;
							break;
						}
				}
				if (!bPartyPoll) RequestParty();
			}
			else if (!PartyIds.Contains(ActorId) && bCryptInvited) SendParty(TEXT("accept"),FString());
			else RequestParty();
		}
		if (CryptPhase == 1 && !bCryptBusy && Now >= CryptAt) bCryptEnter = true;
		if (CryptPhase == 6 && Now >= CryptAt && !bFeatsPending && !bTitlesPending)
		{
			if (Feats.Num()!=5 || !Feats[3].Earned || Feats[3].Title!=710004 || !TitleIds.Contains(710004))
			{ Fail(); return true; }
			Shot(TEXT("Crypt-return"));
			CryptPhase = 7;
			CryptAt = Now+2.;
			RequestTitles(TEXT("equip"),710004);
		}
		if (CryptPhase == 7 && Now >= CryptAt && !bTitlesPending && ActiveTitle == 710004)
		{
			UE_LOG(LogTemp,Display,TEXT("SkyCrypt complete role=%d title=%d"),HonorRole,ActiveTitle);
			Finish();
			return true;
		}
	}
#endif
	if (!Probe && bPartyOpen && PartyIds.Num()==4 && PC.WasInputKeyJustPressed(EKeys::K) &&
		FParse::Param(FCommandLine::Get(),TEXT("BSOdycerCrypt"))) bCryptEnter = true;
	if (bCryptEnter)
	{
		if (!bPending && !bPartyPoll && !bCryptBusy)
		{
			bCryptEnter = false;
			SendCrypt(TEXT("enter"));
		}
		return true;
	}
	if (CryptCopy.IsEmpty()) return bCryptBusy;
	if (!RenderCrypt(Delta)) { Fail(); return true; }
	bool Attack = PC.IsInputKeyDown(EKeys::SpaceBar);
	if (PC.WasInputKeyJustPressed(EKeys::K)) bCryptExit = true;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (Probe)
	{
		int32 Players = 0;
		for (const auto& Pair : CryptUnits) if (!Pair.Value.Kind) ++Players;
		const FCryptUnit* Enemy = CryptUnits.Find(CryptTarget);
		if (CryptPhase == 2 && Players == 4 && Enemy && Enemy->Kind == 1 && !bCryptBusy)
		{
			CryptPhase = 9;
			CryptAt = Now + .9;
			SendCrypt(TEXT("move"),2);
		}
		if (CryptPhase == 9 && Now >= CryptAt && !bCryptBusy)
		{
			const double Offset = CryptUnits.FindRef(ActorId).Feet.X;
			UE_LOG(LogTemp,Display,TEXT("SkyCrypt step projected=%.1f"),Offset);
			SendCrypt(TEXT("move"),3);
			CryptPhase = 10;
			CryptAt = Now + 2.;
		}
		if (CryptPhase == 10 && Now >= CryptAt)
		{
			Shot(TEXT("Crypt-watch"));
			CryptPhase=3;
			CryptAt=Now+1.5;
		}
		if (CryptPhase == 3 && Enemy && Enemy->Kind == 2)
		{
			Shot(TEXT("Crypt-boss"));
			CryptPhase=8;
			CryptAt=Now+2.;
		}
		Attack = (CryptPhase==3 || CryptPhase==8) && Now >= CryptAt;
		if (CryptPhase==4 && Now>=CryptAt) { Shot(TEXT("Crypt-victory")); CryptPhase=5; CryptAt=Now+2.; }
		if (CryptPhase==5 && Now>=CryptAt) bCryptExit=true;
	}
#endif
	if (bCryptBusy || Now < CryptNext) return true;
	CryptNext = Now+.16;
	if (bCryptExit) { bCryptExit=false; SendCrypt(TEXT("leave")); }
	else if (!bCryptWon && Attack && !CryptTarget.IsEmpty() && Now>=CryptStrike)
	{
		CryptStrike=Now+1.05;
		SendCrypt(TEXT("attack"));
	}
	else
	{
		const FKey Keys[] = { EKeys::Right, EKeys::Left, EKeys::Down, EKeys::Up };
		for (int32 I=0; I<4; ++I)
			if (!Probe && PC.IsInputKeyDown(Keys[I])) { SendCrypt(TEXT("move"),I); return true; }
		SendCrypt(TEXT("poll"));
	}
	return true;
}

bool ABSOdycerMode::RenderCrypt(float Delta)
{
	UWorld* World = GetWorld();
	const FVector Floor = Zone.Project(FVector(0,0,12000));
	if (CryptRoom.IsEmpty())
	{
		// Keep a continuous floor beneath the whole camera frustum.
		auto* Tile = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
		auto* Stone = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/BrokenSky/Demon/MI_DemonArenaFloor.MI_DemonArenaFloor"));
		if (!Tile || !Stone) return false;
		for (int32 X=-3;X<=3;++X)
			for (int32 Y=-3;Y<=3;++Y)
			{
				auto* Slab = World->SpawnActor<AStaticMeshActor>();
				if (!Slab) return false;
				CryptRoom.Add(Slab);
				Slab->SetActorEnableCollision(false);
				auto* Surface = Slab->GetStaticMeshComponent();
				Surface->SetMobility(EComponentMobility::Movable);
				Surface->SetStaticMesh(Tile);
				Surface->SetMaterial(0,Stone);
				Slab->SetActorScale3D(FVector(2.51,2.51,.35));
				Slab->SetActorLocation(Floor+FVector(X*250.,Y*250.,-19.));
			}
		auto Piece = [&](const FString& Name, FVector Center, FVector Size, double Yaw=0.)
		{
			const FString Asset = TEXT("/Game/BrokenSky/Environment/Highcrown/Meshes/SM_Highcrown_")+Name+TEXT(".SM_Highcrown_")+Name;
			auto* Mesh = LoadObject<UStaticMesh>(nullptr,*Asset);
			if (!Mesh) return false;
			const FBox Box = Mesh->GetBoundingBox();
			const FVector Scale = Size / Box.GetSize().ComponentMax(FVector(1.));
			const FRotator Rotation(0.,Yaw,0.);
			auto* Part = World->SpawnActor<AStaticMeshActor>();
			if (!Part) return false;
			CryptRoom.Add(Part);
			Part->SetActorEnableCollision(false);
			Part->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
			Part->GetStaticMeshComponent()->SetStaticMesh(Mesh);
			Part->SetActorTransform(FTransform(Rotation,Floor+Center-Rotation.RotateVector(Box.GetCenter()*Scale),Scale));
			return true;
		};
		if (!Piece(TEXT("Wall"),FVector(0,-580,350),FVector(1650,100,700)) ||
			!Piece(TEXT("Gatehouse"),FVector(0,-535,275),FVector(510,180,550))) return false;
		for (int32 Side : {-1,1})
		{
			if (!Piece(TEXT("Wall"),FVector(Side*730,0,320),FVector(1540,110,640),Side*90.) ||
				!Piece(TEXT("BannerPier"),FVector(Side*370,-430,220),FVector(130,130,440)) ||
				!Piece(TEXT("LampPost"),FVector(Side*490,160,169),FVector(84,84,338))) return false;
			auto* Torch = World->SpawnActor<APointLight>();
			if (!Torch) return false;
			CryptRoom.Add(Torch);
			auto* Light = CastChecked<UPointLightComponent>(Torch->GetLightComponent());
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetCastShadows(false);
			Light->SetLightColor(Side < 0 ? FLinearColor(.29f,.58f,1.f) : FLinearColor(1.f,.54f,.18f));
			Light->SetAttenuationRadius(740.f);
			Light->SetIntensity(4700.f);
			Torch->SetActorLocation(Floor+FVector(Side*415,95,260));
		}
	}
	for (auto It=CryptModels.CreateIterator();It;++It)
		if (!CryptUnits.Contains(It.Key()))
		{
			if (It.Value().IsValid()) It.Value()->Destroy();
			It.RemoveCurrent();
		}
	TMap<FString,FVector> Group;
	for (const auto& Pair : CryptUnits)
	{
		const auto& Unit = Pair.Value;
		if (!Unit.Kind)
		{
			if (Pair.Key!=ActorId) Group.Add(Pair.Key,Unit.Feet);
			continue;
		}
		auto& View = CryptModels.FindOrAdd(Pair.Key);
		if (!View.IsValid())
		{
			const FString Model = Unit.Kind==2 ? TEXT("Demon") : TEXT("GreyWolf");
			const FString Path = TEXT("/Game/BrokenSky/Mounts/")+Model;
			auto* Mesh = LoadObject<USkeletalMesh>(nullptr,*(Path+TEXT("/SK_")+Model+TEXT(".SK_")+Model));
			auto* Idle = LoadObject<UAnimSequence>(nullptr,*(Path+TEXT("/Animations/A_")+Model+TEXT("_Idle.A_")+Model+TEXT("_Idle")));
			if (!Mesh || !Idle) return false;
			View = World->SpawnActor<ASkeletalMeshActor>(Zone.Project(Unit.Feet),FRotator::ZeroRotator);
			if (!View.IsValid()) return false;
			View->SetActorEnableCollision(false);
			auto* Body = View->GetSkeletalMeshComponent();
			Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Body->SetSkeletalMesh(Mesh);
			Body->PlayAnimation(Idle,true);
			const double Height = FMath::Max(1.,double(Mesh->GetBounds().BoxExtent.Z)*2.);
			View->SetActorScale3D(FVector((Unit.Kind==2 ? 310. : 170.)/Height));
		}
		const FVector Point = Zone.Project(Unit.Feet);
		View->SetActorLocationAndRotation(Point,FRotator(0.,(Floor-Point).Rotation().Yaw-90.,0.));
	}
	if (!CryptUnits.Contains(ActorId)) return true;
	if (!Zone.UpdateView(World,CryptUnits[ActorId].Feet,Group,Delta)) return false;
	if (!Camera.IsValid()) RenderPlayers();
	if (!Camera.IsValid()) return false;
	const FVector Eye = Floor+FVector(0,600,555);
	Camera->SetActorLocationAndRotation(Eye,(Floor+FVector(0,0,90)-Eye).Rotation());
	return true;
}

void ABSOdycerMode::ClearCrypt()
{
	for (auto& View : CryptModels) if (View.Value.IsValid()) View.Value->Destroy();
	for (auto& Part : CryptRoom) if (Part.IsValid()) Part->Destroy();
	CryptModels.Reset();
	CryptRoom.Reset();
	CryptUnits.Reset();
	CryptCopy.Reset();
	CryptTarget.Reset();
	bCryptWon = false;
	bCryptExit = false;
}
