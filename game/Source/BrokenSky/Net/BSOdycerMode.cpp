#include "BSOdycerMode.h"
#include "BSWindowDrag.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "UI/BSProfessions.h"
#include "UI/BSWestInput.h"
#include "BSOdycerFriends.h"
#include "BSOdycerMending.h"
#include "BSOdycerMarket.h"
#include "BSText.h"
#include "BSOdycerHUD.h"
#include "BSNetCall.h"
#include "SBSHud.h"
#include "BSUIPaint.h"
#include "BSUIBag.h"
#include "BSUISettings.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "BSText.h"
#include "Engine/GameViewportClient.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SBox.h"
#include "Framework/Application/SlateApplication.h"
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
#include "DevTools/BSDevSettings.h"
#include "BSOdycerLogout.h"
#include "Engine/GameViewportClient.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#endif
#include "Camera/CameraActor.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
	// Collision bake paired with the 3.14 Dawnglade map and capsule.
	const TCHAR* DawngladeGrid()
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("BSOdycerHewnwood")))
			return TEXT("43e8938d3eb26e2315637fa43f568fe1166a5dd62932d663394615bd5c122c31");
		return FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField"))
			? TEXT("27b6cccc1fadad28ee3f494a7b3c03fc9d811677dbc88e9dfa2094f34d3c2987")
			: TEXT("620fce723bb383f68b4d535eb60140e7cb28c35c70b0b4cdb250ae67350eeeaf");
	}

	bool SkyPosition(const FJsonObject& Record, FVector& Result)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Record.TryGetArrayField(TEXT("position"), Values) || Values->Num() != 3) return false;
		double XYZ[3];
		for (int32 I = 0; I < 3; ++I)
		{
			if (!(*Values)[I]->TryGetNumber(XYZ[I]) || !FMath::IsFinite(XYZ[I]) || FMath::Abs(XYZ[I]) > 1.e6) return false;
		}
		Result = FVector(XYZ[2], XYZ[0], XYZ[1]) * 100.;
		return true;
	}
}

ABSOdycerMode::ABSOdycerMode()
{
	PrimaryActorTick.bCanEverTick = true;
	DefaultPawnClass = nullptr;
	HUDClass = ABSOdycerHUD::StaticClass();
}

void ABSOdycerMode::BeginPlay()
{
	Super::BeginPlay();
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	Started = FPlatformTime::Seconds();
	if (GetNetMode() != NM_Standalone) return Fail();
	FParse::Value(FCommandLine::Get(), TEXT("-BSOdycerProbe="), TestDirection);
	bWelcome = FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWelcome"));
	bResumeProbe = FParse::Param(FCommandLine::Get(), TEXT("BSOdycerResumeProbe"));
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (FParse::Value(FCommandLine::Get(), TEXT("-BSOdycerHonorProbe="), HonorRole) &&
		(HonorRole < 0 || HonorRole > 3 || !bWelcome || TestDirection || bResumeProbe ||
		 !FParse::Param(FCommandLine::Get(), TEXT("unattended")) || !FPlatformMisc::GetEnvironmentVariable(TEXT("BS_UO_TEST_SESSION")).Len())) return Fail();
#endif
	bVendorWindow = FParse::Param(FCommandLine::Get(), TEXT("BSOdycerShop")) &&
		!FParse::Param(FCommandLine::Get(), TEXT("BSOdycerLegacyShop"));
	bBagInputProbe = FParse::Param(FCommandLine::Get(), TEXT("BSOdycerBagInputProbe"));
	if (bBagInputProbe && (bResumeProbe || TestDirection || !bWelcome ||
		!FParse::Param(FCommandLine::Get(), TEXT("BSOdycerShop")) ||
		!FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField")) ||
		!FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) ||
		!FParse::Param(FCommandLine::Get(), TEXT("unattended")))) return Fail();
	if (bResumeProbe && (TestDirection || !bWelcome ||
		!FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField")) ||
		FParse::Param(FCommandLine::Get(), TEXT("BSOdycerShop")))) return Fail();
	Hero = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_UO_TEST_HERO"));
	Session = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_UO_TEST_SESSION"));
	FPlatformMisc::SetEnvironmentVar(TEXT("BS_UO_TEST_SESSION"), TEXT(""));
	bHewProbe = TestDirection == 1 && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerHewProbe"));
	if (FParse::Param(FCommandLine::Get(), TEXT("unattended")) && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) &&
		FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField")) && !TestDirection && !bResumeProbe)
	{
		ProbeMarketItem = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_UO_DISPOSABLE_LOAF"));
		if (ProbeMarketItem.IsNumeric() && !ProbeMarketItem.IsEmpty())
			FParse::Value(FCommandLine::Get(), TEXT("-BSMarketProof="), MarketRole);
	}
	FParse::Value(FCommandLine::Get(), TEXT("-BSOdycerPartyProbe="), PartyProbeRole);
	bPartyProbe = PartyProbeRole == 1 || PartyProbeRole == 2;
	if (!Zone.Start(GetWorld(), TestDirection, bWelcome) || (bResumeProbe && !Zone.bLoaded)) return Fail();
	if (Session.Len() != 43 || Hero.IsEmpty() || !Hero.IsNumeric() || TestDirection < -1 || TestDirection > 1) return Fail();
	SentAt = FPlatformTime::Seconds();
	bSheetEnabled = !TestDirection && !bResumeProbe && Zone.bLoaded;
	if (!bSheetEnabled) return Enter();

	// Read identity from the owned roster before entering. Never use a local save.
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/heroes"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (!Weak.IsValid() || Weak->bDone) return;
			const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
			if (!Reply.bOk || !Reply.Body.IsValid() || !Reply.Body->TryGetArrayField(TEXT("heroes"), Rows)) return Weak->Fail();
			for (const auto& Value : *Rows)
			{
				const TSharedPtr<FJsonObject>* Row = nullptr;
				FString Id;
				if (!Value->TryGetObject(Row) || !Row->IsValid() || !(*Row)->TryGetStringField(TEXT("id"), Id)) return Weak->Fail();
				if (Id != Weak->Hero) continue;
				if (!Weak->SheetName.IsEmpty() || !(*Row)->TryGetStringField(TEXT("name"), Weak->SheetName) ||
					Weak->SheetName.IsEmpty() || !(*Row)->TryGetStringField(TEXT("class"), Weak->SheetClass)) return Weak->Fail();
			}
			if (Weak->SheetName.IsEmpty()) return Weak->Fail();
			// Reverse broken_sky_kits.zig nativeClass for the authored class labels and slots.
			static const TMap<FString, FString> ClassIds = {
				{TEXT("warrior"), TEXT("cl_knight")}, {TEXT("ranger"), TEXT("cl_archer")},
				{TEXT("mage"), TEXT("cl_mage")}, {TEXT("healer"), TEXT("cl_mender")},
				{TEXT("adventurer"), TEXT("cl_skirmisher")}
			};
			if (const FString* Authored = ClassIds.Find(Weak->SheetClass)) Weak->SheetClass = *Authored;
			Weak->Enter();
		}, 20.f);
#else
	bDone = true;
#endif
}

void ABSOdycerMode::Enter()
{
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	Request->SetStringField(TEXT("hero"), Hero);
	if (Zone.bLoaded) Request->SetStringField(TEXT("zone"), DawngladeGrid());
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/enter"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->Receive(Reply);
		}, 45.f);
}

void ABSOdycerMode::Receive(const FBSNetAnswer& Reply)
{
	if (bDone) return;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	// A lost movement acknowledgement must not replay a movement or an economic intent.
	if (!ActorId.IsEmpty() && !TestDirection && !bResumeProbe && !bPartyProbe && Reply.IsToAskAgain() && !Reply.bOk)
	{
		const double Now = FPlatformTime::Seconds();
		if (!EveningRetryUntil) EveningRetryUntil = Now + 45.;
		if (Now < EveningRetryUntil)
		{
			bPending = false;
			NextInput = Now + .75;
			return;
		}
	}
	EveningRetryUntil = 0.;
#endif
	const auto Id = Reply.Text(TEXT("actor"));
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	FVector Position;
	if (!Reply.bOk || Id.IsEmpty() || (!ActorId.IsEmpty() && Id != ActorId) ||
		Reply.Int(TEXT("sequence"), -1) != Sequence || !SkyPosition(*Reply.Body, Position) ||
		!Reply.Body->TryGetArrayField(TEXT("peers"), List)) return Fail();

	TMap<FString, FVector> Snapshot;
	TMap<FString, FString> TitlesInView;
	for (const auto& Value : *List)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FString Peer;
		FVector Point;
		if (!Value->TryGetObject(Row) || !Row->IsValid() || !(*Row)->TryGetStringField(TEXT("actor"), Peer) ||
			Peer.IsEmpty() || Peer == Id || Snapshot.Contains(Peer) || !SkyPosition(**Row, Point)) return Fail();
		Snapshot.Add(Peer, Point);
		FString PeerTitle;
		if ((*Row)->TryGetStringField(TEXT("title"), PeerTitle) && !PeerTitle.IsEmpty() && PeerTitle.Len() <= 96)
			TitlesInView.Add(Peer, MoveTemp(PeerTitle));
	}
	if (Zone.bLoaded)
	{
		const TArray<TSharedPtr<FJsonValue>>* Npcs = nullptr;
		if (!Reply.Body->TryGetArrayField(TEXT("npcs"), Npcs) || Npcs->Num() > 2) return Fail();
		FContact Next[2];
		for (const auto& Value : *Npcs)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			FString Key;
			if (!Value->TryGetObject(Row) || !Row->IsValid() || !(*Row)->TryGetStringField(TEXT("template"), Key)) return Fail();
			const int32 Index = Key == TEXT("bs_npc_hegga") ? 0 : Key == TEXT("bs_npc_maera") ? 1 : INDEX_NONE;
			if (Index == INDEX_NONE || !Next[Index].Actor.IsEmpty()) return Fail();
			FContact& Npc = Next[Index];
			if (!(*Row)->TryGetStringField(TEXT("actor"), Npc.Actor) || Npc.Actor.IsEmpty() ||
				Npc.Actor == Id || Snapshot.Contains(Npc.Actor) || Npc.Actor == Next[1 - Index].Actor ||
				!(*Row)->TryGetStringField(TEXT("name"), Npc.Name) || Npc.Name.IsEmpty() ||
				!SkyPosition(**Row, Npc.Feet)) return Fail();
		}
		for (int32 Index = 0; Index < 2; ++Index)
		{
			if (TestDirection && Contacts[Index].Actor != Next[Index].Actor)
				UE_LOG(LogTemp, Display, TEXT("SkyClient NPC role=%d actor=%s"), Index, *Next[Index].Actor);
			Contacts[Index] = MoveTemp(Next[Index]);
		}
		if (QuestPhase == TEXT("offered") || QuestPhase == TEXT("active"))
			QuestPoint = Contacts[QuestPhase == TEXT("offered") ? 0 : 1].Feet;
	}
	if (Sequence == 0)
	{
		if (Zone.bLoaded)
		{
			if (Reply.Text(TEXT("zone")) != DawngladeGrid()) return Fail();
			UE_LOG(LogTemp, Display, TEXT("SkyClient confirmed Dawnglade grid"));
		}
		ActorId = Id;
		if (Zone.bLoaded && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField"))) RequestTitles(TEXT("list"));
		PrimarySkill = Reply.Text(TEXT("primary"));
		if (!PrimarySkill.IsEmpty() && PrimarySkill != TEXT("sk_hew") && !HasWeaponView()) return Fail();
		if (TestDirection) UE_LOG(LogTemp, Display, TEXT("SkyClient primary %s"), *PrimarySkill);
		if (HasWeaponView()) bBagRefresh = true;
		bShopProbe = TestDirection == 1 && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerShopProbe"));
		if (Zone.bLoaded && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField")) &&
			((!TestDirection && !bResumeProbe) || bShopProbe ||
			 (bResumeProbe && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerMarketReview"))))) ShopAction = TEXT("browse");
		Initial = Position;
		if (bResumeProbe || (TestDirection && Zone.bLoaded && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerBagProbe"))))
			bBagOpen = bBagRefresh = true;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
		// Cold asset loading can outlast the entire market probe.
		if (MarketRole) Started = FPlatformTime::Seconds();
#endif
		UE_LOG(LogTemp, Display, TEXT("SkyClient admitted"));
	}
	if (Zone.bLoaded && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField")))
	{
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (!Reply.Body->TryGetArrayField(TEXT("creatures"), Rows) || Rows->Num() > 3) return Fail();
		const TSharedPtr<FJsonObject>* Vitals = nullptr;
		uint32 HP = 0, Maximum = 0;
		if (!Reply.Body->TryGetObjectField(TEXT("vitals"), Vitals) || !Vitals->IsValid() ||
			!(*Vitals)->TryGetNumberField(TEXT("hp"), HP) ||
			!(*Vitals)->TryGetNumberField(TEXT("maximum"), Maximum) || !Maximum || HP > Maximum) return Fail();
		uint32 Rank = 0, Progress = 0, Needed = 0, Cap = 0;
		if ((*Vitals)->HasField(TEXT("level")))
		{
			FString Digits;
			if (!(*Vitals)->TryGetNumberField(TEXT("level"), Rank) || !Rank ||
				!(*Vitals)->TryGetNumberField(TEXT("xp_to_next"), Needed) ||
				!(*Vitals)->TryGetNumberField(TEXT("max_level"), Cap) ||
				!(*Vitals)->TryGetStringField(TEXT("xp"), Digits)) return Fail();
			if (Cap && (Rank > Cap || !LexTryParseString(Progress, *Digits) ||
				FString::Printf(TEXT("%u"), Progress) != Digits ||
				(Rank == Cap ? (Needed != 0 || Progress != 0) : Progress >= Needed))) return Fail();
		}
		TMap<FString, FBSOdycerZone::FCreature> Next;
		for (const auto& Value : *Rows)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			FString Key, Instance;
			FBSOdycerZone::FCreature Mob;
			uint32 Level = 0;
			if (!Value->TryGetObject(Row) || !Row->IsValid() ||
				!(*Row)->TryGetStringField(TEXT("template"), Key) || Key != TEXT("bs_cr_driftstone") ||
				!(*Row)->TryGetStringField(TEXT("actor"), Instance) || Instance.IsEmpty() || !Instance.IsNumeric() ||
				Instance == Id || Snapshot.Contains(Instance) || Next.Contains(Instance) ||
				Instance == Contacts[0].Actor || Instance == Contacts[1].Actor ||
				!(*Row)->TryGetNumberField(TEXT("level"), Level) || !Level || Level > MAX_uint16 ||
				!(*Row)->TryGetNumberField(TEXT("hp"), Mob.Health) || !Mob.Health ||
				!(*Row)->TryGetNumberField(TEXT("maximum"), Mob.Maximum) || Mob.Health > Mob.Maximum ||
				!SkyPosition(**Row, Mob.Feet)) return Fail();
			Mob.Level = uint16(Level);
			Next.Add(Instance, Mob);
		}
		if (!Zone.SyncCreatures(GetWorld(), MoveTemp(Next))) return Fail();
		if (HP < PlayerHP) HurtUntil = FPlatformTime::Seconds() + .75;
		if (TestDirection && (HP != PlayerHP || Maximum != PlayerMaxHP))
			UE_LOG(LogTemp, Display, TEXT("SkyClient vitals %u/%u"), HP, Maximum);
		if (HP == 0 || IsFallen())
		{
			GearIntent.Reset();
			FoodIntent.Reset();
			HewIntent.Reset();
			bAwaitingBolt = false;
			bPickup = bInteract = false;
			if (bBagOpen && HP != PlayerHP)
			{
				ClearBag();
				bBagRefresh = true;
			}
		}
		if (TestDirection && (HeroLevel != Rank || HeroXP != Progress))
			UE_LOG(LogTemp, Display, TEXT("SkyClient progress level=%u xp=%u next=%u cap=%u"), Rank, Progress, Needed, Cap);
		HeroLevel = Rank;
		HeroXP = Progress;
		HeroNextXP = Needed;
		HeroLevelCap = Cap;
		PlayerHP = HP;
		PlayerMaxHP = Maximum;
		if (bFoodProbeWaiting && HP == Maximum)
		{
			bFoodProbeWaiting = false;
			if (bShopProbe) bVisitShop = true;
			else BagProofUntil = FPlatformTime::Seconds() + 3.;
		}
	}
	// Rebase every prediction, including a rejected or obstructed move.
	if (!Zone.Transit.Read(*Reply.Body)) return Fail();
	if (Zone.Transit.bArrived) bBagRefresh = true;
	if (!Zone.Transit.Riding()) Display = Position;
	Confirmed = Position;
	Peers = MoveTemp(Snapshot);
	PeerTitles = MoveTemp(TitlesInView);
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	// Odycer renders the selected actor without possessing a pawn. Only
	// advertise proximity from a confirmed world snapshot. Zig checks again.
	if (Zone.bLoaded && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField")))
	{
		static const FName Gate(TEXT("CaldeiraDawnglade"));
		if (FVector::DistSquared2D(Confirmed, FVector(-300, 0, 0)) <= FMath::Square(450.0))
			Tags.AddUnique(Gate);
		else
			Tags.Remove(Gate);
	}
	SnapshotAt = FPlatformTime::Seconds();
	if (FParse::Param(FCommandLine::Get(), TEXT("BSHewnwoodWalk"))) NextInput = SnapshotAt + .105;
	RoundTripMs = (SnapshotAt - SentAt) * 1000.;
	ConfirmedSequence = Sequence;
	WorldGeneration = Reply.Text(TEXT("generation"));
	bLastBlocked = false;
	if (Sequence && Reply.Body->TryGetBoolField(TEXT("blocked"), bLastBlocked) && bLastBlocked) ++BlockedCount;
#endif
	bPending = false;
	// Only observe acknowledged state. The fresh-hero route must never run on resume.
	if (bResumeProbe)
	{
		if (!Position.Equals(Initial, 1.)) return Fail();
		if (ReadyAt == 0. && Sequence > 0 && !Peers.IsEmpty() && !QuestPhase.IsEmpty() &&
			!bBagRefresh && !BagSilver.IsEmpty() && HeroLevelCap)
		{
			ReadyAt = FPlatformTime::Seconds();
			UE_LOG(LogTemp, Display, TEXT("SkyClient resumed %s phase=%s level=%u xp=%u hp=%u/%u stacks=%d silver=%s peers=%d"),
				*PrimarySkill, *QuestPhase, HeroLevel, HeroXP, PlayerHP, PlayerMaxHP, BagRows.Num(), *BagSilver, Peers.Num());
		}
		return;
	}
	if (TestDirection == 0) return;
	bSawPeer |= !Peers.IsEmpty();
	for (const auto& Pair : Peers)
	{
		const FVector& First = FirstSeen.FindOrAdd(Pair.Key, Pair.Value);
		bPeerStarted |= FVector::DistSquared2D(First, Pair.Value) > FMath::Square(10.);
		bPeerMoved |= (First.Y - Pair.Value.Y) * TestDirection > 10.;
	}
	bMoved |= (Position.Y - Initial.Y) * TestDirection > 10.;
	if (ReadyAt == 0 && bMoved && bPeerMoved && !Peers.IsEmpty())
	{
		ReadyAt = FPlatformTime::Seconds();
		UE_LOG(LogTemp, Display, TEXT("SkyClient confirmed local and remote movement direction=%d sequence=%d"), TestDirection, Sequence);
	}
	// Allow the other client to collect its own proof. A departure during
	// this grace period does not undo a previously confirmed movement.
	if (!bWelcome && ReadyAt > 0 && FPlatformTime::Seconds() - ReadyAt > 8.) Finish();
	if (bWelcome && TestDirection == -1 && ReadyAt > 0 && Peers.IsEmpty())
	{
		UE_LOG(LogTemp, Display, TEXT("SkyClient confirmed departure"));
		Finish();
	}
}

void ABSOdycerMode::ToggleFeats()
{
	if (!bSheetEnabled) return;
	if (bSheetOpen && bFeatsOpen) { ToggleSheet(); return; }
	if (!bSheetOpen) ToggleSheet();
	bFeatsOpen = true;
	RequestFeats();
}

void ABSOdycerMode::RequestFeats()
{
	if (bDone || bFeatsPending) return;
	bFeatsPending = true;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/achievements"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (!Weak.IsValid() || Weak->bDone) return;
			Weak->bFeatsPending = false;
			Weak->Feats.Reset();
			const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
			if (!Reply.bOk || !Reply.Body.IsValid() || !Reply.Body->TryGetArrayField(TEXT("achievements"), Rows) || Rows->Num() != 5) return;
			TArray<FFeat> Items;
			for (const auto& Entry : *Rows)
			{
				const TSharedPtr<FJsonObject>* Row = nullptr;
				int32 Category = 0;
				FFeat Item;
				if (!Entry.IsValid() || !Entry->TryGetObject(Row) || !Row->IsValid() ||
					!(*Row)->TryGetNumberField(TEXT("category"), Category) || Category != Items.Num()+1 ||
					!(*Row)->TryGetNumberField(TEXT("progress"), Item.Progress) || Item.Progress < 0 ||
					!(*Row)->TryGetNumberField(TEXT("goal"), Item.Goal) || Item.Goal < 1 || Item.Progress > Item.Goal ||
					!(*Row)->TryGetNumberField(TEXT("title"), Item.Title) || Item.Title < 1 ||
					!(*Row)->TryGetStringField(TEXT("reward"), Item.Reward) || Item.Reward.IsEmpty() ||
					!(*Row)->TryGetBoolField(TEXT("earned"), Item.Earned) || (Item.Earned && Item.Progress != Item.Goal)) return;
				Items.Add(MoveTemp(Item));
			}
			Weak->Feats = MoveTemp(Items);
		}, 15.f);
}

void ABSOdycerMode::ToggleSheet()
{
	bFeatsOpen = false;
	if (!bSheetEnabled) return;
	if (!bBagOpen) ToggleBag();
	bShopOpen = false;
	bSheetOpen = !bSheetOpen;
}

void ABSOdycerMode::ToggleBag()
{
	bFeatsOpen = false;
	bSheetOpen = false;
	bShopOpen = false;
	bBagOpen = !bBagOpen;
	bBagRefresh = bBagOpen;
	ClearBag();
	BagPage = BagCursor = 0;
}

bool ABSOdycerMode::BagCanAct() const
{
	return !bDone && !bResumeProbe && !TestDirection && bBagOpen && !bBagRefresh && !BagSilver.IsEmpty() &&
		ShopAction.IsEmpty() && !bGearPending && GearIntent.IsEmpty() && FoodIntent.IsEmpty() && !IsFallen();
}

bool ABSOdycerMode::ActOnItem(int32 Index, bool bSell)
{
	if (!BagCanAct() || !BagIds.IsValidIndex(Index)) return false;
	if (bSell)
	{
		if (!bShopOpen || BagWorn[Index] || Vendor.Actor.IsEmpty() ||
			!BSOdycerMarket::InReach(FVector::Dist2D(Confirmed, Vendor.Feet))) return false;
		ShopAction = TEXT("sell");
		ShopSelector = BagIds[Index];
	}
	else if (BagConsumable[Index]) FoodIntent = BagIds[Index];
	else
	{
		GearIntent = BagIds[Index];
		bRemoveGear = BagWorn[Index];
	}
	return true;
}

bool ABSOdycerMode::BuyOffer(int32 Index)
{
	if (!BagCanAct() || !bShopOpen || !OfferIds.IsValidIndex(Index) || Vendor.Actor.IsEmpty() ||
		!BSOdycerMarket::InReach(FVector::Dist2D(Confirmed, Vendor.Feet))) return false;
	ShopAction = TEXT("buy");
	ShopSelector = OfferIds[Index];
	return true;
}

void ABSOdycerMode::ClearBag()
{
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	HideBagPanel();
#endif
	BagRows.Reset();
	BagIds.Reset();
	BagWorn.Reset();
	BagConsumable.Reset();
	if (FoodOperation.IsEmpty()) FoodIntent.Reset();
	BagSilver.Reset();
	BagGems.Reset();
	GearIntent.Reset();
	GearResult.Reset();
}

void ABSOdycerMode::RequestShop()
{
	bPending = true;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	Request->SetNumberField(TEXT("sequence"), ++ShopSequence);
	Request->SetStringField(TEXT("action"), ShopAction);
	if (ShopAction != TEXT("browse"))
	{
		ShopOperation = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
		Request->SetStringField(TEXT("vendor"), Vendor.Actor);
		Request->SetStringField(TEXT("operation"), ShopOperation);
		Request->SetStringField(ShopAction == TEXT("buy") ? TEXT("offer") : TEXT("item"), ShopSelector);
		GearResult.Reset();
		ShopResult = BSLOCX("Waiting for server...", "west");
	}
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/shop"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->ReceiveShop(Reply);
		}, 20.f);
}

void ABSOdycerMode::ReceiveShop(const FBSNetAnswer& Reply)
{
	if (bDone) return;
	if (!Reply.bOk || !Reply.Body.IsValid() || Reply.Int(TEXT("sequence")) != ShopSequence ||
		Reply.Text(TEXT("action")) != ShopAction) return Fail();
	bPending = false;
	const FString Result = Reply.Text(TEXT("result"));
	if (TestDirection || bBagInputProbe) UE_LOG(LogTemp, Display, TEXT("SkyClient shop %d %s %s"), ShopSequence, *ShopAction, *Result);
	if (ShopAction == TEXT("browse"))
	{
		ShopAction.Reset();
		if (Result == TEXT("unavailable") && !bShopProbe && !bResumeProbe) return;
		const TArray<TSharedPtr<FJsonValue>>* Offers = nullptr;
		Vendor.Actor = Reply.Text(TEXT("vendor"));
		Vendor.Name = Reply.Text(TEXT("name"));
		if (Result != TEXT("ok") || Vendor.Actor.IsEmpty() || Vendor.Name.IsEmpty() ||
			!SkyPosition(*Reply.Body, Vendor.Feet) ||
			!Reply.Body->TryGetArrayField(TEXT("offers"), Offers) || Offers->Num() != 3) return Fail();
		Vendor.Name += TEXT("  [H] HDV");
		for (const auto& Offer : *Offers)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			uint32 Price = 0;
			FString Id, Name;
			if (!Offer->TryGetObject(Row) || !Row->IsValid() ||
				!(*Row)->TryGetStringField(TEXT("offer"), Id) || Id.IsEmpty() || OfferIds.Contains(Id) ||
				!(*Row)->TryGetStringField(TEXT("name"), Name) || Name.IsEmpty() ||
				!(*Row)->TryGetNumberField(TEXT("price"), Price) || !Price || Price > MAX_uint16) return Fail();
			OfferNames.Add(Name);
			OfferPrices.Add(static_cast<int32>(Price));
			OfferIds.Add(Id);
			ShopRows.Add(FString::Printf(TEXT("[%d]  %s     %u %s"), OfferIds.Num() + 1,
				*FBSText::Tr(Name), Price, *FBSText::Tr(BSLOC("silver"))));
		}
		if (bResumeProbe)
		{
			if (!BSOdycerMarket::InReach(FVector::Dist2D(Confirmed, Vendor.Feet))) return Fail();
			bShopOpen = true;
			UE_LOG(LogTemp, Display, TEXT("SkyClient market review offers=%d"), OfferIds.Num());
		}
		return;
	}
	const bool bBuy = ShopAction == TEXT("buy");
	if (Reply.Text(TEXT("vendor")) != Vendor.Actor || Reply.Text(TEXT("operation")) != ShopOperation ||
		Reply.Text(bBuy ? TEXT("offer") : TEXT("item")) != ShopSelector) return Fail();
	ShopAction.Reset();
	if (Result == TEXT("ok")) ShopResult = bBuy ? BSLOCX("Purchased one", "west") : BSLOCX("Sold one", "west");
	else if (Result == TEXT("poor")) ShopResult = FBSText::Tr(BSLOC("You do not have enough silver."));
	else if (Result == TEXT("full")) ShopResult = FBSText::Tr(BSLOC("No room in your bag"));
	else if (Result == TEXT("distant")) ShopResult = BSLOCX("Move closer and clear the counter", "west");
	else if (Result == TEXT("unavailable")) ShopResult = BSLOCX("Item unavailable", "west");
	else if (Result == TEXT("replayed")) ShopResult = BSLOCX("Already traded", "west");
	else if (Result == TEXT("stale") || Result == TEXT("conflict")) ShopResult = BSLOCX("Request rejected", "west");
	else return Fail();
	ReceiveBag(Reply);
	if (bDone || !bShopProbe) return;
	if (Result != TEXT("ok")) return Fail();
	if (ShopSequence == 2)
	{
		BagCursor = BagRows.IndexOfByPredicate([](const FString& Row) { return Row.EndsWith(FBSText::Tr(TEXT("Glade Cider"))); });
		if (BagCursor == INDEX_NONE) return Fail();
		ShopAction = TEXT("sell");
		ShopSelector = BagIds[BagCursor];
	}
	else if (ShopSequence == 3)
	{
		ShopAction = TEXT("buy");
		ShopSelector = OfferIds[2];
	}
	else BagProofUntil = FPlatformTime::Seconds() + 3.;
}

void ABSOdycerMode::SendParty(const TCHAR* Action, const FString& Target)
{
	bPartyPoll = true;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	// The gateway keeps one strictly increasing counter per link for all four party routes.
	Request->SetNumberField(TEXT("sequence"), ++PartySequence);
	if (!Target.IsEmpty()) Request->SetStringField(TEXT("target"), Target);
	const FString Intent(Action);
	const TCHAR* Route = Intent == TEXT("invite") ? TEXT("/uo/party/invite") :
		Intent == TEXT("accept") ? TEXT("/uo/party/accept") :
		Intent == TEXT("leave") ? TEXT("/uo/party/leave") : TEXT("/uo/party");
	FBSNetCall::Post(FBSNetCall::GetPort(), Route, Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->ReceiveParty(Reply);
		}, 20.f);
}

void ABSOdycerMode::RequestParty()
{
	SendParty(TEXT("poll"), FString());
}

void ABSOdycerMode::ReceiveParty(const FBSNetAnswer& Reply)
{
	bPartyPoll = false;
	if (bDone) return;
	if (!Reply.bCame)
	{
		PartyResult = (FBSText::GetLanguage() == TEXT("fr") ? TEXT("Le serveur ne répond pas") : TEXT("No answer from the server"));
		return;
	}
	if (!Reply.bOk)
	{
		PartyResult = Reply.Why == TEXT("bad_request") ? BSLOCX("Request rejected", "west") :
			FBSText::GetLanguage() == TEXT("fr") ? FString(TEXT("Groupe indisponible")) :
			Reply.Why == TEXT("unavailable") ? TEXT("Party service unavailable") : Reply.Why;
		return;
	}
	if (!Reply.Body.IsValid()) return;
	const int64 Revision = Reply.Int(TEXT("revision"), -1);
	if (Revision < PartyRevision) return; // A stale snapshot never overwrites a newer one.
	PartyRevision = int32(Revision);
	bCryptInvited = !Reply.Text(TEXT("inviter")).IsEmpty();
	PartyIds.Reset();
	const FString Leader = Reply.Text(TEXT("leader"));
	const TArray<TSharedPtr<FJsonValue>>* Members = nullptr;
	if (!Reply.Body->TryGetArrayField(TEXT("members"), Members)) return Fail();
	TArray<FString> Rows;
	for (const auto& Value : *Members)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FString Id;
		if (!Value->TryGetObject(Row) || !Row->IsValid() ||
			!(*Row)->TryGetStringField(TEXT("id"), Id) || Id.IsEmpty() || !Id.IsNumeric()) return Fail();
		PartyIds.Add(Id);
		const bool bLeader = Id == Leader;
		bool bOnline = false, bAlive = false;
		(*Row)->TryGetBoolField(TEXT("online"), bOnline);
		(*Row)->TryGetBoolField(TEXT("alive"), bAlive);
		FString Line = FString::Printf(TEXT("%s%s%s%s"), *Id,
			bLeader ? TEXT("  (leader)") : TEXT(""), bOnline ? TEXT("  online") : TEXT("  offline"),
			bAlive ? TEXT("  alive") : TEXT("  down"));
		int64 HP = 0, Maximum = 0;
		if ((*Row)->TryGetNumberField(TEXT("hp"), HP) && (*Row)->TryGetNumberField(TEXT("hp_max"), Maximum) && Maximum > 0)
			Line += FString::Printf(TEXT("  %lld/%lld HP"), HP, Maximum);
		Rows.Add(Line);
	}
	PartyRows = MoveTemp(Rows);
	PartyLeader = Leader;
	PartyResult.Reset();
}

void ABSOdycerMode::RequestTitles(const FString& Action, int32 Id)
{
	if (bDone || bTitlesPending || TitleSequence == MAX_int32) return;
	bTitlesPending = true;
	bTitleDenied = false;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	Request->SetStringField(TEXT("action"), Action);
	Request->SetNumberField(TEXT("sequence"), ++TitleSequence);
	Request->SetNumberField(TEXT("title"), Id);
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/titles"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (!Weak.IsValid() || Weak->bDone) return;
			Weak->bTitlesPending = false;
			Weak->bTitlesReady = false;
			Weak->TitleIds.Reset();
			Weak->TitleNames.Reset();
			Weak->ActiveTitle = 0;
			const FString Result = Reply.Text(TEXT("result"));
			const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
			int32 Active = 0;
			if (!Reply.bOk || !Reply.Body.IsValid() || (Result != TEXT("ok") && Result != TEXT("denied")) ||
				!Reply.Body->TryGetNumberField(TEXT("active"), Active) ||
				!Reply.Body->TryGetArrayField(TEXT("titles"), Rows) || Rows->Num() > 32) return;
			TArray<int32> Ids;
			TArray<FString> Names;
			for (const auto& Entry : *Rows)
			{
				const TSharedPtr<FJsonObject>* Row = nullptr;
				FString Label;
				int32 Key = 0;
				if (!Entry.IsValid() || !Entry->TryGetObject(Row) || !Row->IsValid() ||
					!(*Row)->TryGetNumberField(TEXT("id"), Key) || Key <= 0 || Ids.Contains(Key) ||
					!(*Row)->TryGetStringField(TEXT("name"), Label) || Label.IsEmpty()) return;
				Ids.Add(Key);
				Names.Add(Label);
			}
			if (Active && !Ids.Contains(Active)) return;
			Weak->TitleIds = MoveTemp(Ids);
			Weak->TitleNames = MoveTemp(Names);
			Weak->ActiveTitle = Active;
			Weak->bTitleDenied = Result == TEXT("denied");
			Weak->bTitlesReady = true;
			if (Weak->bBagInputProbe) UE_LOG(LogTemp, Display, TEXT("SkyClient titles count=%d active=%d"), Weak->TitleIds.Num(), Active);
		}, 15.f);
}

void ABSOdycerMode::RequestFaction()
{
	bFactionPoll = true;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/faction"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->ReceiveFaction(Reply);
		}, 20.f);
}

void ABSOdycerMode::ReceiveFaction(const FBSNetAnswer& Reply)
{
	bFactionPoll = false;
	if (bDone) return;
	FactionId.Reset();
	FactionName.Reset();
	FactionStanding = 0;
	double Standing = 0.;
	if (!Reply.bCame) FactionResult = (FBSText::GetLanguage() == TEXT("fr") ? TEXT("Le serveur ne répond pas") : TEXT("No answer from the server"));
	else if (!Reply.bOk) FactionResult = FBSText::GetLanguage() == TEXT("fr") ? FString(TEXT("Échec de la demande de faction")) : Reply.Why.IsEmpty() ? TEXT("Faction request failed") : Reply.Why;
	else if (!Reply.Body || Reply.Text(TEXT("faction")).TrimStartAndEnd().IsEmpty() ||
		Reply.Text(TEXT("name")).TrimStartAndEnd().IsEmpty() || !Reply.Body->TryGetNumberField(TEXT("standing"), Standing) ||
		!FMath::IsFinite(Standing) || Standing < MIN_int32 || Standing > MAX_int32 || Standing != double(int32(Standing)))
	{
		FactionResult = FBSText::GetLanguage() == TEXT("fr") ? TEXT("Aucune faction") : TEXT("No faction data");
	}
	else
	{
		FactionId = Reply.Text(TEXT("faction"));
		FactionName = Reply.Text(TEXT("name"));
		FactionStanding = int32(Standing);
		FactionResult.Reset();
		return;
	}
	if (bPartyProbe)
	{
		UE_LOG(LogTemp, Error, TEXT("SkyClient party probe faction failed: %s"), *FactionResult);
		Fail();
	}
}

void ABSOdycerMode::RequestFood()
{
	bGearPending = bPending = true;
	ShopResult.Reset();
	BagFeedbackUntil = 0.;
	GearResult = BSLOCX("Waiting for server...", "west");
	FoodOperation = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	Request->SetStringField(TEXT("item"), FoodIntent);
	Request->SetStringField(TEXT("operation"), FoodOperation);
	Request->SetNumberField(TEXT("sequence"), ++FoodSequence);
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/consume"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->ReceiveFood(Reply);
		}, 20.f);
}

void ABSOdycerMode::ReceiveFood(const FBSNetAnswer& Reply)
{
	if (bDone) return;
	if (!Reply.bOk || Reply.Int(TEXT("sequence")) != FoodSequence ||
		Reply.Text(TEXT("item")) != FoodIntent || Reply.Text(TEXT("operation")) != FoodOperation) return Fail();
	FoodIntent.Reset();
	FoodOperation.Reset();
	bGearPending = false;
	BagFeedbackUntil = FPlatformTime::Seconds() + 3.;
	const FString Result = Reply.Text(TEXT("result"));
	if (Result == TEXT("ok")) GearResult = BSLOCX("Meal started", "west");
	else if (Result == TEXT("full")) GearResult = BSLOCX("Health is full", "west");
	else if (Result == TEXT("fighting")) GearResult = BSLOCX("Wait until out of combat", "west");
	else if (Result == TEXT("eating")) GearResult = BSLOCX("Already eating", "west");
	else if (Result == TEXT("replayed")) GearResult = BSLOCX("Already consumed", "west");
	else if (Result == TEXT("unavailable")) GearResult = BSLOCX("Cannot use this item", "west");
	else if (Result == TEXT("stale") || Result == TEXT("conflict")) GearResult = BSLOCX("Request rejected", "west");
	else return Fail();
	if (bBagInputProbe)
	{
		UE_LOG(LogTemp, Display, TEXT("SkyClient full health response %s"), *Result);
		if (Result != TEXT("full")) return Fail();
	}
	if (TestDirection)
	{
		UE_LOG(LogTemp, Display, TEXT("SkyClient food %d %s"), FoodSequence, *Result);
		if (Result != TEXT("ok")) return Fail();
		bFoodProbeWaiting = true;
	}
	ReceiveBag(Reply);
}

void ABSOdycerMode::RequestGear()
{
	bGearPending = bPending = true;
	ShopResult.Reset();
	BagFeedbackUntil = 0.;
	GearResult = BSLOCX("Waiting for server...", "west");
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	Request->SetStringField(TEXT("item"), GearIntent);
	Request->SetStringField(TEXT("action"), bRemoveGear ? TEXT("unequip") : TEXT("equip"));
	Request->SetNumberField(TEXT("sequence"), ++GearSequence);
	GearIntent.Reset();
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/equipment"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->ReceiveGear(Reply);
		}, 20.f);
}

void ABSOdycerMode::ReceiveGear(const FBSNetAnswer& Reply)
{
	if (bDone) return;
	if (!Reply.bOk || Reply.Int(TEXT("sequence")) != GearSequence) return Fail();
	bGearPending = false;
	BagFeedbackUntil = FPlatformTime::Seconds() + 3.;
	const FString Result = Reply.Text(TEXT("result"));
	if (Result == TEXT("ok")) GearResult = bRemoveGear ? BSLOCX("Unequipped", "west") : BSLOCX("Equipped", "west");
	else if (Result == TEXT("changed")) GearResult = BSLOCX("Slot changed", "west");
	else if (Result == TEXT("unavailable")) GearResult = BSLOCX("Cannot equip this item", "west");
	else if (Result == TEXT("stale")) GearResult = BSLOCX("Request expired", "west");
	else return Fail();
	if (bBagInputProbe)
	{
		UE_LOG(LogTemp, Display, TEXT("SkyClient gear response %d %s"), GearSequence, *Result);
		if (Result != TEXT("ok")) return Fail();
	}
	if (TestDirection)
	{
		UE_LOG(LogTemp, Display, TEXT("SkyClient equipment %d %s"), GearSequence, *Result);
		if (Result != (GearSequence == 1 ? TEXT("unavailable") : TEXT("ok"))) return Fail();
	}
	ReceiveBag(Reply);
}

void ABSOdycerMode::RequestBag()
{
	bPending = true;
	bBagRefresh = false;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/inventory"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (!Weak.IsValid() || Weak->bDone) return;
			// A missing shop push is different from a confirmed zero. Keep uint64 values as text.
			const FString Gems = Reply.Text(TEXT("gems"));
			Weak->BagGems = Gems.Len() <= 20 && Gems.IsNumeric() ? Gems : FString();
			Weak->ReceiveBag(Reply);
		}, 15.f);
}

void ABSOdycerMode::ReceiveBag(const FBSNetAnswer& Reply)
{
	if (bDone) return;
	bPending = false;
	if (!Reply.bOk || !Reply.Body.IsValid()) return Fail();
	if (bBagRefresh) return;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	const FString Silver = Reply.Text(TEXT("silver"));
	if (Silver.IsEmpty() || !Silver.IsNumeric() || !Reply.Body->TryGetArrayField(TEXT("items"), Items)) return Fail();
	TArray<FString> Rows, Ids;
	TArray<bool> Worn, Consumable;
	bool bMainHand = false, bBronzeBlade = false;
	const FString PreviousId = BagIds.IsValidIndex(BagCursor) ? BagIds[BagCursor] : FString();
	for (const auto& Item : *Items)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FString Name, Id;
		uint32 Quantity = 0, Kind = 0;
		bool bEquipped = false;
		if (!Item->TryGetObject(Row) || !Row->IsValid() ||
			!(*Row)->TryGetStringField(TEXT("id"), Id) || Id.IsEmpty() || Ids.Contains(Id) ||
			!(*Row)->TryGetStringField(TEXT("name"), Name) ||
			!(*Row)->TryGetNumberField(TEXT("quantity"), Quantity) || !Quantity ||
			!(*Row)->TryGetNumberField(TEXT("kind"), Kind) ||
			!(*Row)->TryGetBoolField(TEXT("equipped"), bEquipped)) return Fail();
		Name.ReplaceInline(TEXT("\n"), TEXT(" "));
		Name.ReplaceInline(TEXT("\r"), TEXT(" "));
		Ids.Add(Id);
		Worn.Add(bEquipped);
		uint32 Slot = 0;
		if (bEquipped && (*Row)->TryGetNumberField(TEXT("slot"), Slot) && Slot == 13)
        {
            bMainHand = true;
            // Inventory v5 supplies the catalogue display name. Only choose a local mesh here.
            bBronzeBlade = Kind == 0 && Name == TEXT("Lame de bronze");
        }
		Consumable.Add(Kind == 2 && PlayerMaxHP > 0);
		Rows.Add(FString::Printf(TEXT("%s%u   %s"), bEquipped ? TEXT("* ") : TEXT(""), Quantity, *FBSText::Tr(Name)));
	}
	// Each current ranged kit permits a single main hand. Use the admission
	// hint for the mesh and the inventory response for its equipped state.
	FName WeaponClass = NAME_None;
	if (bBronzeBlade) WeaponClass = TEXT("cl_knight");
	else if (bMainHand && HasWeaponView())
		WeaponClass = IsRuneBolt() ? TEXT("cl_mage") : IsTwinCut() ? TEXT("cl_skirmisher") : PrimarySkill == TEXT("sk_dawn_spark") ? TEXT("cl_mender") : TEXT("cl_archer");
	Zone.SetPrimaryWeapon(WeaponClass);
	if (!bBagOpen) return;
	BagRows = MoveTemp(Rows);
	BagSilver = Silver;
	BagIds = MoveTemp(Ids);
	BagWorn = MoveTemp(Worn);
	BagConsumable = MoveTemp(Consumable);
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (!TestDirection && Zone.bLoaded && (!bResumeProbe || FParse::Param(FCommandLine::Get(), TEXT("BSOdycerOriginalBag"))))
		ShowBagPanel(*Items);
#endif
	const int32 PreviousIndex = BagIds.IndexOfByKey(PreviousId);
	BagCursor = PreviousIndex == INDEX_NONE ? FMath::Clamp(BagCursor, 0, FMath::Max(0, BagRows.Num() - 1)) : PreviousIndex;
	BagPage = BagCursor / BagPageSize;
	if (TestDirection)
	{
		UE_LOG(LogTemp, Display, TEXT("SkyClient bag stacks=%d silver=%s"), BagRows.Num(), *BagSilver);
		if (QuestPhase == TEXT("completed") && TestDirection == 1)
		{
			const bool bCheckWeapon = HasWeaponView() && FParse::Param(FCommandLine::Get(),
				IsRuneBolt() ? TEXT("BSOdycerStaffProbe") : IsTwinCut() ? TEXT("BSOdycerDaggersProbe") : PrimarySkill == TEXT("sk_dawn_spark") ? TEXT("BSOdycerCrookProbe") : TEXT("BSOdycerBowProbe"));
			if (FParse::Param(FCommandLine::Get(), TEXT("BSOdycerGearProbe")) && GearSequence < (bCheckWeapon ? 6 : 4))
			{
				const FString Target = GearSequence == 0 ? TEXT("Millwheel Loaf") :
					GearSequence >= 4 ? (IsRuneBolt() ? TEXT("Shardtip Staff") : IsTwinCut() ? TEXT("Needle Daggers") : PrimarySkill == TEXT("sk_dawn_spark") ? TEXT("Curlwood Crook") : TEXT("Ashwood Bow")) : TEXT("Reeve's Badge");
				BagCursor = BagRows.IndexOfByPredicate([&](const FString& Row) { return Row.EndsWith(FBSText::Tr(Target)); });
				if (BagCursor == INDEX_NONE) return Fail();
				GearIntent = BagIds[BagCursor];
				bRemoveGear = BagWorn[BagCursor];
				return;
			}
			if (FParse::Param(FCommandLine::Get(), TEXT("BSOdycerFoodProbe")))
			{
				if (!FoodSequence)
				{
					BagCursor = BagConsumable.IndexOfByKey(true);
					if (BagCursor == INDEX_NONE || PlayerHP >= PlayerMaxHP) return Fail();
					FoodIntent = BagIds[BagCursor];
				}
				return;
			}
			BagProofUntil = FPlatformTime::Seconds() + 3.;
		}
		else if (TestDirection < 0) bBagOpen = false;
	}
}

void ABSOdycerMode::SelectCreature(bool bCycle)
{
	const auto& Mobs = Zone.GetCreatures();
	if (Mobs.IsEmpty())
	{
		HewTarget.Reset();
		return;
	}
	if (!bCycle && Mobs.Contains(HewTarget)) return;
	TArray<FString> Ids;
	Mobs.GetKeys(Ids);
	Ids.Sort([&](const FString& A, const FString& B)
	{
		const double Left = FVector::DistSquared(Confirmed, Mobs.FindChecked(A).Feet);
		const double Right = FVector::DistSquared(Confirmed, Mobs.FindChecked(B).Feet);
		return Left == Right ? A < B : Left < Right;
	});
	HewTarget = Ids[(Ids.IndexOfByKey(HewTarget) + 1) % Ids.Num()];
}

void ABSOdycerMode::RequestLoot()
{
	bLootPending = bPending = true;
	bPickup = false;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	Request->SetStringField(TEXT("target"), LootTarget);
	Request->SetNumberField(TEXT("sequence"), ++LootSequence);
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/loot"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->ReceiveLoot(Reply);
		}, 15.f);
}

static FString WestActionReason(const FString& Reason)
{
	if (FBSText::GetLanguage() != TEXT("fr")) return Reason.Replace(TEXT("_"), TEXT(" "));
	if (Reason == TEXT("out_of_range")) return TEXT("Hors de portée");
	if (Reason == TEXT("obstructed")) return TEXT("Un obstacle vous bloque");
	if (Reason == TEXT("full")) return TEXT("Sac plein");
	if (Reason == TEXT("cooldown")) return TEXT("En recharge");
	if (Reason == TEXT("dead")) return TEXT("Cible vaincue");
	if (Reason == TEXT("stale")) return TEXT("Demande expirée");
	if (Reason == TEXT("interrupted")) return TEXT("Interrompu");
	return TEXT("Action impossible");
}

void ABSOdycerMode::ReceiveLoot(const FBSNetAnswer& Reply)
{
	if (bDone) return;
	if (!Reply.bOk || Reply.Int(TEXT("sequence")) != LootSequence ||
		Reply.Text(TEXT("target")) != LootTarget) return Fail();
	const FString Result = Reply.Text(TEXT("result"));
	if (TestDirection) UE_LOG(LogTemp, Display, TEXT("SkyClient loot %d %s actor=%s"), LootSequence, *Result, *LootTarget);
	if (Result == TEXT("ok")) HewResult = FBSText::GetLanguage() == TEXT("fr") ? TEXT("Butin récupéré   /   [I] Sac") : TEXT("Loot collected   /   [I] Inventory");
	else if (Result == TEXT("empty")) HewResult = FBSText::GetLanguage() == TEXT("fr") ? TEXT("Rien à récupérer") : TEXT("Nothing to collect");
	else
	{
		if (bHewProbe || Result.IsEmpty()) return Fail();
		HewResult = (FBSText::GetLanguage() == TEXT("fr") ? TEXT("Butin   /   ") : TEXT("Loot   /   ")) + WestActionReason(Result);
	}
	if (Result != TEXT("out_of_range") && Result != TEXT("obstructed") &&
		Result != TEXT("unavailable"))
	{
		LootPoints.Remove(LootTarget);
		LootTarget.Reset();
	}
	if (bBagOpen)
	{
		ClearBag();
		bBagRefresh = true;
	}
	FeedbackUntil = FPlatformTime::Seconds() + 2.5;
	bPickup = bLootPending = false;
	bPending = false;
	NextInput = 0.;
}

const TCHAR* ABSOdycerMode::PrimaryName() const
{
	if (IsRuneBolt()) return TEXT("Rune Bolt");
	if (IsTwinCut()) return TEXT("Twin Cut");
	if (PrimarySkill == TEXT("sk_dawn_spark")) return TEXT("Dawn Spark");
	if (PrimarySkill == TEXT("sk_quick_shot")) return TEXT("Quick Shot");
	return TEXT("Hew");
}

void ABSOdycerMode::RequestHew()
{
	bPending = true;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	Request->SetStringField(TEXT("target"), HewIntent);
	if (!bAwaitingBolt)
	{
		Request->SetStringField(TEXT("skill"), PrimarySkill);
		++HewSequence;
		if (const auto* Victim = Zone.GetCreatures().Find(HewIntent)) BoltTarget = Victim->Feet;
	}
	Request->SetNumberField(TEXT("sequence"), HewSequence);
	FBSNetCall::Post(FBSNetCall::GetPort(), bAwaitingBolt ? TEXT("/uo/cast-result") : TEXT("/uo/attack"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->ReceiveHew(Reply);
		}, 15.f);
}

void ABSOdycerMode::ReceiveHew(const FBSNetAnswer& Reply)
{
	if (bDone) return;
	if (!Reply.bOk || Reply.Int(TEXT("sequence")) != HewSequence ||
		Reply.Text(TEXT("target")) != HewIntent) return Fail();
	const FString Result = Reply.Text(TEXT("result"));
	const double Now = FPlatformTime::Seconds();
	if (IsRuneBolt() && Result == TEXT("pending"))
	{
		if (!bAwaitingBolt)
		{
			BoltStart = Now;
			Zone.ShowPrimary(BoltTarget);
			bAwaitingBolt = true;
			if (TestDirection) UE_LOG(LogTemp, Display, TEXT("SkyClient Rune Bolt started %d"), HewSequence);
		}
		if (Now - BoltStart > 8.) return Fail();
		NextBoltRead = Now + .12;
		bPending = false;
		return;
	}
	if (IsRuneBolt() && !bAwaitingBolt && (Result == TEXT("ok") || Result == TEXT("defeated"))) return Fail();
	bAwaitingBolt = false;
	if (Result == TEXT("ok") || Result == TEXT("defeated"))
	{
		const bool bDead = Result == TEXT("defeated");
		const int64 Damage = Reply.Int(TEXT("damage"), -1);
		const int64 HP = Reply.Int(TEXT("hp"), -1);
		if (Damage <= 0 || HP < 0 || (HP == 0) != bDead) return Fail();
		const bool bFrenchHit = FBSText::GetLanguage() == TEXT("fr");
		HewResult = bDead ? FString::Printf(TEXT("%s   /   %s XP"), bFrenchHit ? TEXT("Pierre flottante vaincue") : TEXT("Driftstone defeated"), *Reply.Text(TEXT("xp"))) :
			FString::Printf(TEXT("%s   /   %lld %s"), *FBSText::Tr(PrimaryName()), Damage, bFrenchHit ? TEXT("dégâts") : TEXT("damage"));
		if (IsTwinCut())
		{
			const TArray<TSharedPtr<FJsonValue>>* Hits = nullptr;
			if (!Reply.Body->TryGetArrayField(TEXT("hits"), Hits) || Hits->Num() < 1 || Hits->Num() > 2) return Fail();
			int64 Total = 0;
			FString Detail;
			for (const auto& Hit : *Hits)
			{
				double Value = 0.;
				if (!Hit.IsValid() || Hit->Type != EJson::Number || !Hit->TryGetNumber(Value) ||
					!FMath::IsFinite(Value) || Value < 1. || Value > MAX_uint32 || Value != double(uint32(Value))) return Fail();
				Total += int64(Value);
				if (!Detail.IsEmpty()) Detail += TEXT(" + ");
				Detail += FString::Printf(TEXT("%u"), uint32(Value));
			}
			const FString Interrupted = Reply.Text(TEXT("interrupted"));
			if (Total != Damage || (!Interrupted.IsEmpty()) != (Hits->Num() == 1 && !bDead)) return Fail();
			if (!bDead) HewResult = FString::Printf(TEXT("%s   /   %s %s"), *FBSText::Tr(TEXT("Twin Cut")), *Detail, bFrenchHit ? TEXT("dégâts") : TEXT("damage"));
			if (!Interrupted.IsEmpty()) HewResult += TEXT("   /   ") + WestActionReason(Interrupted);
			if (TestDirection) UE_LOG(LogTemp, Display, TEXT("SkyClient confirmed Twin Cut %s"), *Detail);
		}
		if (IsRuneBolt())
		{
			Zone.ShowRuneImpact(BoltTarget);
			ShotDirection = (Zone.Project(BoltTarget) - Zone.Project(Confirmed)).GetSafeNormal2D();
			FrameShotUntil = Now + 1.45;
		}
		else if (HasWeaponView())
		{
			if (const auto* Victim = Zone.GetCreatures().Find(HewIntent))
			{
				Zone.ShowPrimary(Victim->Feet);
				if (IsRangedPrimary())
				{
					ShotDirection = (Zone.Project(Victim->Feet) - Zone.Project(Confirmed)).GetSafeNormal2D();
					FrameShotUntil = Now + 1.45;
				}
			}
		}
		if (bDead)
		{
			if (IsRuneBolt()) LootPoints.Add(HewIntent, BoltTarget);
			else if (const auto* Victim = Zone.GetCreatures().Find(HewIntent)) LootPoints.Add(HewIntent, Victim->Feet);
			LootTarget = HewIntent;
			const FVector* Drop = LootPoints.Find(HewIntent);
			bPickup = Drop && FVector::DistSquared(*Drop, Confirmed) <= FMath::Square(250.);
			if (bHewProbe)
			{
				ProbeKillXP = Reply.Text(TEXT("xp"));
				bHewComplete = true;
			}
		}
		NextHew = Now + (IsRuneBolt() ? .75 : 1.05);
	}
	else
	{
		if (bHewProbe) return Fail();
		HewResult = WestActionReason(Result);
	}
	if (TestDirection) UE_LOG(LogTemp, Display, TEXT("SkyClient %s %d %s actor=%s"), PrimarySkill == TEXT("sk_quick_shot") ? TEXT("QuickShot") : PrimaryName(), HewSequence, *Result, *HewIntent);
	FeedbackUntil = Now + 2.5;
	HewIntent.Reset();
	bPending = false;
	NextInput = 0.; // Refresh health and membership from the next world snapshot.
}

void ABSOdycerMode::RequestQuest(const TCHAR* Action)
{
	bPending = true;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	Request->SetStringField(TEXT("action"), Action);
	if (Zone.bLoaded && FCString::Strcmp(Action, TEXT("journal")) != 0)
	{
		const FContact& Npc = Contacts[QuestPhase == TEXT("offered") ? 0 : 1];
		if (Npc.Actor.IsEmpty()) return Fail();
		Request->SetStringField(TEXT("npc"), Npc.Actor);
	}
	Request->SetNumberField(TEXT("sequence"), ++QuestSequence);
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/quest"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->ReceiveQuest(Reply);
		}, 15.f);
}

void ABSOdycerMode::ReceiveQuest(const FBSNetAnswer& Reply)
{
	if (bDone) return;
	if (!Reply.bOk || Reply.Int(TEXT("sequence")) != QuestSequence) return Fail();
	bPending = false;
	// Never carry an interaction across phases. An acceptance in flight
	// can span multiple ticks, each still seeing the previous objective.
	bInteract = false;
	const FString Result = Reply.Text(TEXT("result"));
	QuestPhase = Reply.Text(TEXT("phase"));
	FirstVictory = Reply.Text(TEXT("first_victory"));
	NextVictoryRead = FPlatformTime::Seconds() + 2.;
	if ((TestDirection || bResumeProbe) && Result != TEXT("ok")) return Fail();
	if (QuestPhase == TEXT("offered") || QuestPhase == TEXT("active") || FirstVictory == TEXT("active"))
	{
		const TArray<TSharedPtr<FJsonValue>>* Point = nullptr;
		double X, Z;
		if (!Reply.Body->TryGetArrayField(TEXT("point"), Point) || Point->Num() != 2 ||
			!(*Point)[0]->TryGetNumber(X) || !(*Point)[1]->TryGetNumber(Z) ||
			!FMath::IsFinite(X) || !FMath::IsFinite(Z)) return Fail();
		double Height = 0.;
		if (Zone.bLoaded && (!Reply.Body->TryGetNumberField(TEXT("height"), Height) ||
			!FMath::IsFinite(Height) || FMath::Abs(Height) > 2000.)) return Fail();
		QuestPoint = FVector(Z, X, Height) * 100.;
	}
	Journal = FString::Printf(TEXT("The Reeve's Welcome | %s | %s | XP %s | Silver %s | Badges %lld | Loaves %lld"),
		*QuestPhase, *Result, *Reply.Text(TEXT("xp")), *Reply.Text(TEXT("silver")),
		Reply.Int(TEXT("badges")), Reply.Int(TEXT("loaves")));
	// The journal carries current XP and wallet totals. Neither is the quest reward.
	RewardSummary = FBSText::Tr(BSLOC("Done"));
	if (bBagOpen && Result == TEXT("ok"))
	{
		ClearBag();
		bBagRefresh = true;
	}
	if (TestDirection == 1 && QuestPhase == TEXT("completed"))
	{
		// Only the scripted fresh hero checks a single kill plus the authored reward.
		uint32 Before = 0;
		if (bHewProbe && (!bHewComplete || !LexTryParseString(Before, *ProbeKillXP) ||
			(Before != 15 && Before != 17))) return Fail();
		if (ReadyAt == 0 || Reply.Int(TEXT("badges")) != 1 || Reply.Int(TEXT("loaves")) != 2 ||
			Reply.Text(TEXT("xp")) != FString::Printf(TEXT("%u"), Before + 55u)) return Fail();
		UE_LOG(LogTemp, Display, TEXT("SkyClient confirmed welcome reward"));
		if (Zone.bLoaded && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerBagProbe")))
			bBagOpen = bBagRefresh = true;
		else Finish();
	}
}

#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
void ABSOdycerMode::ToggleEvening()
{
	auto* View = GetWorld()->GetGameViewport();
	auto* PC = GetWorld()->GetFirstPlayerController();
	if (!View || !PC) return;
	if (EveningPanel)
	{
		View->RemoveViewportWidgetContent(EveningPanel.ToSharedRef());
		EveningPanel.Reset();
		PC->SetShowMouseCursor(bEveningCursor);
		PC->SetInputMode(FInputModeGameOnly());
		return;
	}
	bEveningCursor = PC->bShowMouseCursor;
	PC->SetShowMouseCursor(true);
	PC->SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
	EveningPanel = SNew(SBSOdycerLogout, TFunction<void(FString)>([Weak = TWeakObjectPtr<ABSOdycerMode>(this)](FString Action)
	{
		if (Weak.IsValid()) Weak->EveningCommand(MoveTemp(Action));
	}));
	View->AddViewportWidgetContent(EveningPanel.ToSharedRef(), 145);
	EveningNext = 0.;
}

void ABSOdycerMode::EveningCommand(FString Action)
{
	if (bDone || Session.IsEmpty()) return;
	if (Action == TEXT("stay"))
	{
		if (EveningQueued == TEXT("safe")) EveningQueued.Reset();
		if (EveningPanel && EveningPanel->Waiting && EveningPanel->CanCancel) Action = TEXT("cancel");
		else { if (EveningPanel) ToggleEvening(); return; }
	}
	if (Action == TEXT("leave"))
	{
		Finish();
		if (!GIsEditor) FPlatformMisc::RequestExit(false,TEXT("Sky player logout"));
		return;
	}
	// A safe exit must not close the world session before the pickup receipt.
	if (Action == TEXT("safe") && (bPickup || bLootPending))
	{
		EveningQueued = MoveTemp(Action);
		return;
	}
	if (Action == TEXT("cancel") && EveningQueued == TEXT("safe")) EveningQueued.Reset();
	if (bEveningPending) { if (Action != TEXT("poll")) EveningQueued = Action; return; }
	bEveningPending = true;
	EveningNext = FPlatformTime::Seconds() + 1.;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"),Session);
	Request->SetStringField(TEXT("action"),Action);
	FBSNetCall::Post(FBSNetCall::GetPort(),TEXT("/uo/presence"),Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this),Action](const FBSNetAnswer& Reply)
		{
			if (!Weak.IsValid() || Weak->bDone) return;
			auto& Game = *Weak.Get();
			Game.bEveningPending = false;
			if (Game.EveningPanel) Game.EveningPanel->Update(Reply);
			if (Reply.bOk && Reply.Body)
			{
				Game.bEveningConfirmed = true;
				bool Close=false,Kick=false,Warn=false;
				Reply.Body->TryGetBoolField(TEXT("close"),Close);
				Reply.Body->TryGetBoolField(TEXT("kick"),Kick);
				Reply.Body->TryGetBoolField(TEXT("warn"),Warn);
				if (Close || Kick)
				{
					Game.Session.Reset();
					Game.Finish();
					if (!GIsEditor) FPlatformMisc::RequestExit(false,TEXT("Sky confirmed logout"));
					return;
				}
				if (Game.EveningPanel && Action == TEXT("cancel")) Game.ToggleEvening();
				if (GEngine && (Warn || Reply.Int(TEXT("seconds"))>0))
					GEngine->AddOnScreenDebugMessage(710052,1.5f,FColor::Yellow,Warn ?
						TEXT("Inactivité prolongée. Déconnexion prévue.") : TEXT("Vote d’exclusion en cours · F10"));
			}
			if (!Game.EveningQueued.IsEmpty())
			{
				FString Next = MoveTemp(Game.EveningQueued);
				Game.EveningQueued.Reset();
				Game.EveningCommand(MoveTemp(Next));
			}
		}, 4.f);
}
#endif

void ABSOdycerMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bDone) return;
	const double Now = FPlatformTime::Seconds();
	if (bResumeProbe)
	{
		if (Now - Started > 150.) return Fail();
		if (ReadyAt > 0. && Now - ReadyAt >= 14.) return Finish();
	}
	if (bBagInputProbe && Now - Started > 145.) return Fail();
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	const bool bHewnwoodWalk = FParse::Param(FCommandLine::Get(), TEXT("BSHewnwoodWalk"));
	if (bHewnwoodWalk && Now - Started > 1050.) return Fail();
#endif
	if (TestDirection && Now - Started > (bWelcome ? 320. : 65.)) return Fail();
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC || ActorId.IsEmpty()) return;
	// Keep the same sequenced input and camera updates while a relay owns movement.
	const auto PollWorld = [&](int32 X, int32 Z)
	{
		if (!bPending && Now >= NextInput)
		{
			NextInput = Now + .08;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
			if (bHewnwoodWalk)
			{
				// Exercise the normal input and snapshot path. Wait for the partner
				// at bends and allow a full movement tick after each response.
				X = Z = 0;
				if (ReadyAt < 0.)
				{
					if (Now + ReadyAt > 4. && !FScreenshotRequest::IsScreenshotRequested()) return Finish();
				}
				else if (Peers.Num() == 1)
				{
					const auto Partner = Peers.CreateConstIterator();
					const FVector Delta = Partner.Value() - Confirmed;
					if (bLastBlocked) return Fail();
					bool bEnd = ReadyAt > 0.;
					if (!bEnd && !Zone.Next(Confirmed, X, Z, bEnd)) return Fail();
					if (Delta.SizeSquared2D() > FMath::Square(400.) && (Delta.X * Z + Delta.Y * X) <= 0.) X = Z = 0;
					// The second route ends four cells east of the first.
					const bool bPair = bEnd && FMath::Abs(Delta.X) < 1. && FMath::Abs(FMath::Abs(Delta.Y) - 200.) < 1.;
					if (!bPair) ReadyAt = 0.;
					else if (ReadyAt == 0.) ReadyAt = Now + 2.;
					else if (Now >= ReadyAt)
					{
						FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir() / TEXT("Hewnwood.png"), true, false);
						ReadyAt = -Now;
					}
					if (Sequence % 250 == 0 || ReadyAt < 0.)
						UE_LOG(LogTemp, Display, TEXT("Hewnwood seq=%d self=%s %s peer=%s %s blocked=%d shot=%d"),
							Sequence, *ActorId, *Confirmed.ToString(), *Partner.Key(), *Partner.Value().ToString(), BlockedCount, ReadyAt < 0.);
				}
			}
			SentAt = Now;
#endif
			bPending = true;
			auto Request = MakeShared<FJsonObject>();
			Request->SetStringField(TEXT("session"), Session);
			Zone.Transit.Write(*Request);
			Request->SetNumberField(TEXT("sequence"), ++Sequence);
			Request->SetNumberField(TEXT("dx"), X);
			Request->SetNumberField(TEXT("dz"), Z);
			FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/input"), Request,
				[Weak = TWeakObjectPtr<ABSOdycerMode>(this)](const FBSNetAnswer& Reply)
				{
					if (Weak.IsValid()) Weak->Receive(Reply);
				});
		}
		const FVector Advance = FVector(Z, X, 0).GetSafeNormal() * 420. * DeltaSeconds;
		if (Zone.Transit.Riding()) Display = FMath::VInterpTo(Display, Confirmed, DeltaSeconds, 16.f);
		else Display = Confirmed + (Display + Advance - Confirmed).GetClampedToMaxSize(42.);
		if (Zone.bLoaded && !Zone.UpdateView(GetWorld(), Display, Peers, DeltaSeconds)) return Fail();
		if (Zone.bLoaded)
			for (int32 Index = 0; Index < 2; ++Index)
				Zone.SyncContact(GetWorld(), Index, Contacts[Index].Actor, Contacts[Index].Feet);
		Zone.SyncContact(GetWorld(), 2, Vendor.Actor, Vendor.Feet);
		RenderPlayers();
	};

#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (Zone.bLoaded && !TestDirection && !bResumeProbe && !bPartyProbe && !MarketRole && HonorRole < 0 && !bBagInputProbe)
	{
		const bool bFreeTransit = !bReadingRules && !FriendsPanel && !bPartyOpen && !bFactionOpen && !RulesPanel && !MarketWidget &&
			!bBagOpen && !bShopOpen && !bFeatsOpen && !bSheetOpen && !EveningPanel && !BSProfessions::IsOpen(GetWorld()) &&
			!IsFallen() && CryptCopy.IsEmpty() && HewIntent.IsEmpty() && MendCast.IsEmpty() && !bAwaitingBolt;
		if (Zone.Transit.Input(*PC, bFreeTransit)) return PollWorld(0, 0);
		if (!bEveningPending && !bPickup && !bLootPending && EveningQueued == TEXT("safe"))
		{
			EveningQueued.Reset();
			EveningCommand(TEXT("safe"));
		}
		else if (Now >= EveningNext && !bEveningPending) EveningCommand(TEXT("poll"));
		if (FApp::IsUnattended() && FParse::Param(FCommandLine::Get(),TEXT("RenderOffscreen")) &&
			FParse::Param(FCommandLine::Get(),TEXT("BSEveningProbe")))
		{
			const bool Admin = FParse::Param(FCommandLine::Get(),TEXT("BSEveningAdminProbe"));
			if (Now-Started > 150.) { Fail(); FPlatformMisc::RequestExitWithStatus(false,1,TEXT("Evening timeout")); return; }
			if (EveningStep == 0 && bEveningConfirmed && !Peers.IsEmpty() && !bPending && !bBagRefresh)
			{
				if (Admin) ToggleRules(); else ToggleEvening();
				EveningAt=Now+3.;
				++EveningStep;
			}
			else if (EveningStep == 1 && Now >= EveningAt && (Admin ? RulesPanel.IsValid() : EveningPanel.IsValid()))
			{
				FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir() / TEXT("evening.png"),true,false);
				EveningAt=Now+2.;
				++EveningStep;
			}
			else if (EveningStep == 2 && Now >= EveningAt && !FScreenshotRequest::IsScreenshotRequested())
			{
				if (Admin) CloseRules(); else EveningCommand(TEXT("safe"));
				EveningAt=Now+3.;
				++EveningStep;
			}
			else if (EveningStep == 3 && Now >= EveningAt && (Admin || (EveningPanel && EveningPanel->Waiting)))
			{
				if (!Admin) FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir() / TEXT("countdown.png"),true,false);
				EveningAt=Now+1.;
				++EveningStep;
			}
			else if (EveningStep == 4 && Now >= EveningAt && !FScreenshotRequest::IsScreenshotRequested())
			{
				if (!Admin) EveningCommand(TEXT("cancel"));
				EveningAt=Now+2.;
				++EveningStep;
			}
			else if (EveningStep == 5 && Now >= EveningAt && !EveningPanel && !bEveningPending)
			{
				UE_LOG(LogTemp,Display,TEXT("Evening paired probe complete admin=%d"),int32(Admin));
				Finish();
				FPlatformMisc::RequestExitWithStatus(false,0,TEXT("Evening paired probe"));
				return;
			}
		}
		const bool Free = !FriendsPanel && !bPartyOpen && !bFactionOpen && !RulesPanel && !MarketWidget && !bBagOpen && !bShopOpen && !bSheetOpen && !BSProfessions::IsOpen(GetWorld());
		if ((EveningPanel || Free) && (PC->WasInputKeyJustPressed(EKeys::F10) || PC->WasInputKeyJustPressed(EKeys::Escape)))
		{
			if (EveningPanel) EveningCommand(TEXT("stay")); else ToggleEvening();
			return;
		}
		if (EveningPanel) return;
	}
#endif
	const bool bHadPanel = bBagOpen || bSheetOpen || bShopOpen || bPartyOpen || bFactionOpen ||
		MarketWidget || FriendsPanel || BSProfessions::IsOpen(GetWorld());
	if (Zone.bLoaded && !FriendsPanel && TickCrypt(*PC, Now, DeltaSeconds)) return;
	bool bRulesOpen = false;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (MarketRole)
	{
		ProbeMarket(PC,Now);
		if (bDone) return;
	}
	else if (!TestDirection && !bResumeProbe && !ActorHasTag(TEXT("CaldeiraView")))
	{
		if ((RulesPanel || bReadingRules) && (IsFallen() || PC->WasInputKeyJustPressed(EKeys::Escape)))
			CloseRules();
		else if (Zone.bLoaded && !FriendsPanel && !IsFallen() && !MarketWidget && !BSProfessions::IsOpen(GetWorld())
			&& PC->WasInputKeyJustPressed(EKeys::F1))
			ToggleRules();
		bRulesOpen = RulesPanel.IsValid() || bReadingRules;
		if (!bRulesOpen) UpdateInspector(*PC, Now);
	}
	if (HonorRole >= 0 && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerFeatProbe")))
		TickFeatProbe(Now);
	else if (HonorRole >= 0 && !FParse::Param(FCommandLine::Get(), TEXT("BSOdycerCryptProbe")))
	{
		if (Now - Started > 360.) return Fail();
		if (Now >= HonorAt && bTitlesReady && !bTitlesPending)
		{
			const int32 Visible = PeerTitles.Num() + int32(ActiveTitle != 0);
			const int32 Expected = (HonorStep == 2 || HonorStep == 3) ? 3 : 4;
			if (HonorStep == 5)
			{
				UE_LOG(LogTemp, Display, TEXT("SkyClient honor complete role=%d"), HonorRole);
				return Finish();
			}
			if (Peers.Num() == 3 && Visible == Expected)
			{
				UE_LOG(LogTemp, Display, TEXT("SkyClient honors role=%d step=%d remote=%d active=%d"), HonorRole, HonorStep, PeerTitles.Num(), ActiveTitle);
				if (HonorStep == 1 || HonorStep == 3)
				{
					if (HonorRole == 0) RequestTitles(HonorStep == 1 ? TEXT("clear") : TEXT("equip"), HonorStep == 1 ? 0 : 710001);
				}
				else if (HonorRole < 2)
				{
					const FString File = FString::Printf(TEXT("Honor-%d.png"), HonorStep);
					FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ScreenShotDir(), File), true, false);
				}
				HonorAt = Now + (HonorStep == 0 ? 5. : HonorStep == 2 ? 4. : 1.5);
				++HonorStep;
			}
			else if (HonorRole != 0 && (HonorStep == 1 || HonorStep == 3))
				++HonorStep;
		}
	}
#endif
	if (BagFeedbackUntil > 0. && Now >= BagFeedbackUntil)
	{
		GearResult.Reset();
		BagFeedbackUntil = 0.;
	}
	if (BagProofUntil > 0. && Now >= BagProofUntil) return Finish();
	if (Zone.bLoaded && ResourceSites.IsEmpty() && !ActorHasTag(TEXT("CaldeiraView")) &&
        FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField"))) PlaceResources();
    const bool bWorkshopOpen = BSProfessions::IsOpen(GetWorld());
    if (bWorkshopWasOpen && !bWorkshopOpen && bBagOpen) bBagRefresh=true;
    bWorkshopWasOpen=bWorkshopOpen;
	const bool bHarvestPressed = PC->WasInputKeyJustPressed(EKeys::J) &&
		(PC->IsInputKeyDown(EKeys::LeftShift) || PC->IsInputKeyDown(EKeys::RightShift));
	const bool bPlaying = !TestDirection && !bResumeProbe && !ActorHasTag(TEXT("CaldeiraView"));
	const bool bWest = Zone.bLoaded && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField"));
	const bool bFriendsOpen = FBSOdycerFriends::Tick(FriendsPanel, *PC, Session, Now,
		bPlaying && bWest && !bRulesOpen && !MarketWidget && !bBagOpen && !bShopOpen && !bSheetOpen &&
		!bPartyOpen && !bFactionOpen && !IsFallen() && !bWorkshopOpen);
	if (bPlaying && !bFriendsOpen && !bRulesOpen && bWest)
	{
		if (!MarketWidget && !bDone && !IsFallen() && !ActorId.IsEmpty() && (bHarvestPressed || PC->WasInputKeyJustPressed(EKeys::K)))
		{
			if (BSProfessions::IsOpen(GetWorld())) BSProfessions::Close(GetWorld());
			else
            {
                bBagOpen = bSheetOpen = bShopOpen = false;
                ClearBag();
                BSProfessions::Open(GetWorld(), Session, PC->WasInputKeyJustPressed(EKeys::K) ? INDEX_NONE : NearbyRecipe(), Hero);
            }
		}
		else if (BSProfessions::IsOpen(GetWorld()))
		{
			if (PC->WasInputKeyJustPressed(EKeys::Escape) || IsFallen()) BSProfessions::Close(GetWorld());
		}
		else if (!MarketWidget && PC->WasInputKeyJustPressed(EKeys::M))
			ToggleMarket(PC,false,true);
		else if (PC->WasInputKeyJustPressed(EKeys::H) || (MarketWidget && PC->WasInputKeyJustPressed(EKeys::Escape)))
			ToggleMarket(PC);
		else if (MarketWidget)
		{
			if (PC->WasInputKeyJustPressed(EKeys::Up)) MarketCommand(TEXT("row"), MarketIndex - 1);
			if (PC->WasInputKeyJustPressed(EKeys::Down)) MarketCommand(TEXT("row"), MarketIndex + 1);
			if (PC->WasInputKeyJustPressed(EKeys::R)) MarketCommand(TEXT("refresh"));
			if (PC->WasInputKeyJustPressed(EKeys::Tab)) MarketCommand(TEXT("tab"), (MarketTab + 1) % 3);
			if (PC->WasInputKeyJustPressed(EKeys::Enter)) MarketCommand(TEXT("act"));
		}
	}
	const bool bManual = bPlaying && !bFriendsOpen && !bRulesOpen && !MarketWidget && !BSProfessions::IsOpen(GetWorld());
	if (bManual && Zone.bLoaded)
	{
		if (PC->WasInputKeyJustPressed(EKeys::P))
		{
			bPartyOpen = !bPartyOpen;
			PartyRows.Reset();
			PartyLeader.Reset();
			PartyResult.Reset();
			NextPartyPoll = 0.;
		}
		if (bPartyOpen && !bPartyPoll)
		{
			FString Target;
			const TCHAR* Intent = nullptr;
			if (PC->WasInputKeyJustPressed(EKeys::Y)) Intent = TEXT("accept");
			else if (PC->WasInputKeyJustPressed(EKeys::L)) Intent = TEXT("leave");
			else if (PC->WasInputKeyJustPressed(EKeys::U))
			{
				// Invite the nearest ungrouped peer.
				double Best = TNumericLimits<double>::Max();
				for (const auto& Pair : Peers)
				{
					if (PartyIds.Contains(Pair.Key)) continue;
					const double Distance = FVector::Dist2D(Confirmed, Pair.Value);
					if (Distance < Best) { Best = Distance; Target = Pair.Key; }
				}
				if (Target.IsEmpty()) PartyResult = FBSText::GetLanguage() == TEXT("fr") ? TEXT("Personne à inviter à proximité") : TEXT("No one nearby to invite");
				else Intent = TEXT("invite");
			}
			if (Intent)
			{
				PartyResult.Reset();
				SendParty(Intent, Target);
			}
			else if (Now >= NextPartyPoll)
			{
				NextPartyPoll = Now + 2.;
				RequestParty();
			}
		}
		if (PC->WasInputKeyJustPressed(EKeys::G))
		{
			bFactionOpen = !bFactionOpen;
			FactionResult.Reset();
			NextFactionPoll = 0.;
		}
		if (bFactionOpen && !bFactionPoll && Now >= NextFactionPoll)
		{
			NextFactionPoll = Now + 3.;
			RequestFaction();
		}
		const bool bInReach = BSOdycerMarket::InReach(FVector::Dist2D(Confirmed, Vendor.Feet));
		if (bShopOpen && (IsFallen() || !bInReach)) bShopOpen = false;
		if (!bHarvestPressed && PC->WasInputKeyJustPressed(EKeys::J) && !IsFallen()) ToggleFeats();
		if (PC->WasInputKeyJustPressed(EKeys::C) && !IsFallen())
		{
			if (bFeatsOpen) bFeatsOpen = false;
			else ToggleSheet();
		}
		if (PC->WasInputKeyJustPressed(EKeys::B) && !IsFallen() && !Vendor.Actor.IsEmpty() && bInReach)
		{
			bSheetOpen = false;
			bShopOpen = !bShopOpen;
			ShopResult.Reset();
			if (bShopOpen && !bBagOpen) bBagOpen = bBagRefresh = true;
		}
		if (PC->WasInputKeyJustPressed(EKeys::I) || (bBagOpen && PC->WasInputKeyJustPressed(EKeys::Escape)))
			ToggleBag();
		if (BagCanAct())
		{
			const int32 Pressed = !bShopOpen ? INDEX_NONE :
				PC->WasInputKeyJustPressed(EKeys::Two) ? 0 :
				PC->WasInputKeyJustPressed(EKeys::Three) ? 1 :
				PC->WasInputKeyJustPressed(EKeys::Four) ? 2 : INDEX_NONE;
			const int32 Offer = BSOdycerMarket::OfferIndex(Pressed, OfferIds.Num());
			const bool bSell = bShopOpen && PC->WasInputKeyJustPressed(EKeys::X) && !BagRows.IsEmpty();
			if (!bSell && Offer != INDEX_NONE) BuyOffer(Offer);
			else if (!BagRows.IsEmpty())
			{
				int32 Step = 0;
				if (PC->WasInputKeyJustPressed(EKeys::Up)) Step = -1;
				if (PC->WasInputKeyJustPressed(EKeys::Down)) Step = 1;
				if (PC->WasInputKeyJustPressed(EKeys::PageUp)) Step = -BagPageSize;
				if (PC->WasInputKeyJustPressed(EKeys::PageDown)) Step = BagPageSize;
				if (Step)
				{
					GearResult.Reset();
					BagCursor = FMath::Clamp(BagCursor + Step, 0, BagRows.Num() - 1);
					BagPage = BagCursor / BagPageSize;
				}
				if (bSell || PC->WasInputKeyJustPressed(EKeys::Enter)) ActOnItem(BagCursor, bSell);
			}
		}
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
		if (bBagInputProbe)
		{
			TickBagProbe(Now);
			if (bDone) return;
		}
#endif
	}
	if (bPartyProbe && Zone.bLoaded && !ActorId.IsEmpty() && !bPartyPoll && !bFactionPoll)
	{
		auto TakeShot = [&](const TCHAR* Name)
		{
			if (FScreenshotRequest::IsScreenshotRequested()) return;
			const FString File = FPaths::Combine(FPaths::ScreenShotDir(), Name);
			FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(File), false, false);
			UE_LOG(LogTemp, Display, TEXT("SkyClient party probe shot %s phase=%d rows=%d faction=%s"),
				Name, PartyProbePhase, PartyRows.Num(), *FactionId);
		};
		if (PartyExitAt > 0. && Now >= PartyExitAt)
		{
			PartyExitAt = 0.;
			Finish();
			return;
		}
		if (PartyProbePhase == 0)
		{
			if (PartyShotAt == 0.) PartyShotAt = Now;
			if (Peers.Num() > 0 && Now - PartyShotAt >= 1.5)
			{
				bPartyOpen = true;
				NextPartyPoll = 0.;
				PartyProbePhase = 1;
				PartyShotAt = Now + 1.5;
				UE_LOG(LogTemp, Display, TEXT("SkyClient party probe started role=%d peers=%d"), PartyProbeRole, Peers.Num());
			}
			else if (Now - Started > 90.)
			{
				UE_LOG(LogTemp, Error, TEXT("SkyClient party probe timeout waiting for peer"));
				Fail();
				return;
			}
		}
		else if (PartyProbeRole == 1)
		{
			if (PartyProbePhase == 1 && Now >= PartyShotAt)
			{
				TakeShot(TEXT("party-leader-1-idle.png"));
				FString Target;
				double Best = TNumericLimits<double>::Max();
				for (const auto& Pair : Peers)
				{
					const double Distance = FVector::Dist2D(Confirmed, Pair.Value);
					if (Distance < Best) { Best = Distance; Target = Pair.Key; }
				}
				PartyProbePhase = 2;
				PartyShotAt = Now + 4.0;
				if (Target.IsEmpty()) { UE_LOG(LogTemp, Error, TEXT("SkyClient party probe no peer target")); Fail(); return; }
				PartyResult.Reset();
				SendParty(TEXT("invite"), Target);
				UE_LOG(LogTemp, Display, TEXT("SkyClient party probe invite target=%s"), *Target);
			}
			else if (PartyProbePhase == 2 && Now >= PartyShotAt && PartyRows.Num() == 2)
			{
				TakeShot(TEXT("party-leader-2-joined.png"));
				PartyProbePhase = 3;
				PartyShotAt = Now + 5.0;
			}
			else if (PartyProbePhase == 3 && Now >= PartyShotAt)
			{
				if (PartyRows.Num() <= 1)
				{
					TakeShot(TEXT("party-leader-3-left.png"));
					PartyProbePhase = 4;
					PartyShotAt = Now + 1.4;
				}
				else if (Now - Started > 120.)
				{
					UE_LOG(LogTemp, Error, TEXT("SkyClient party probe timeout waiting for leave"));
					Fail();
					return;
				}
			}
			else if (PartyProbePhase == 4 && Now >= PartyShotAt)
			{
				bPartyOpen = false;
				bFactionOpen = true;
				NextFactionPoll = 0.;
				PartyProbePhase = 5;
				PartyShotAt = Now + 2.0;
			}
			else if (PartyProbePhase == 5 && Now >= PartyShotAt && !FactionId.IsEmpty() && FactionResult.IsEmpty())
			{
				TakeShot(TEXT("faction-leader.png"));
				PartyProbePhase = 6;
				PartyShotAt = Now + 1.4;
			}
			else if (PartyProbePhase == 6 && Now >= PartyShotAt)
			{
				PartyProbePhase = 7;
				PartyExitAt = Now + 0.4;
			}
			if (PartyExitAt == 0. && Now - Started > 160.)
			{
				UE_LOG(LogTemp, Error, TEXT("SkyClient party probe watchdog role=1"));
				Fail();
				return;
			}
		}
		else
		{
			if (PartyProbePhase == 1 && Now >= PartyShotAt)
			{
				if (PartyRows.Num() == 2)
				{
					TakeShot(TEXT("party-member-2-joined.png"));
					PartyProbePhase = 2;
					PartyShotAt = Now + 4.0;
				}
				else
				{
					PartyResult.Reset();
					SendParty(TEXT("accept"), FString());
					PartyShotAt = Now + 1.5;
				}
			}
			else if (PartyProbePhase == 2 && Now >= PartyShotAt)
			{
				SendParty(TEXT("leave"), FString());
				PartyProbePhase = 3;
				PartyShotAt = Now + 2.5;
			}
			else if (PartyProbePhase == 3 && Now >= PartyShotAt)
			{
				if (PartyRows.Num() <= 1)
				{
					TakeShot(TEXT("party-member-3-left.png"));
					PartyProbePhase = 4;
					PartyShotAt = Now + 1.4;
				}
				else if (Now - Started > 110.)
				{
					UE_LOG(LogTemp, Error, TEXT("SkyClient party probe timeout waiting for leave"));
					Fail();
					return;
				}
			}
			else if (PartyProbePhase == 4 && Now >= PartyShotAt)
			{
				bPartyOpen = false;
				bFactionOpen = true;
				NextFactionPoll = 0.;
				PartyProbePhase = 5;
				PartyShotAt = Now + 2.0;
			}
			else if (PartyProbePhase == 5 && Now >= PartyShotAt && !FactionId.IsEmpty() && FactionResult.IsEmpty())
			{
				TakeShot(TEXT("faction-member.png"));
				PartyProbePhase = 6;
				PartyShotAt = Now + 1.4;
			}
			else if (PartyProbePhase == 6 && Now >= PartyShotAt)
			{
				PartyProbePhase = 7;
				PartyExitAt = Now + 0.4;
			}
			if (PartyExitAt == 0. && Now - Started > 150.)
			{
				UE_LOG(LogTemp, Error, TEXT("SkyClient party probe watchdog role=2"));
				Fail();
				return;
			}
		}
	}
	SelectCreature(bManual && PC->WasInputKeyJustPressed(EKeys::Tab));
	const auto* Mob = Zone.GetCreatures().Find(HewTarget);
	const bool bStopForHew = bHewProbe && !bHewComplete && Mob &&
		FVector::DistSquared(Mob->Feet, Confirmed) <= FMath::Square(IsRangedPrimary() ? 2150. : 210.);
	if (bAwaitingBolt)
	{
		if (const auto* Victim = Zone.GetCreatures().Find(HewIntent)) BoltTarget = Victim->Feet;
	}
	else if (!bPending && !HewIntent.IsEmpty() && !Zone.GetCreatures().Contains(HewIntent)) HewIntent.Reset();
	if (!IsFallen() && Mob && !PrimarySkill.IsEmpty() && HewIntent.IsEmpty() && MendCast.IsEmpty() && ((bManual && PC->WasInputKeyJustPressed(EKeys::One)) ||
		(bStopForHew && Now >= NextHew))) HewIntent = HewTarget;
	if (!bPending && !bPickup && !LootPoints.IsEmpty())
	{
		double Best = TNumericLimits<double>::Max();
		for (const auto& Entry : LootPoints)
		{
			const double Distance = FVector::DistSquared(Confirmed, Entry.Value);
			if (Distance < Best)
			{
				Best = Distance;
				LootTarget = Entry.Key;
			}
		}
	}
	// Resolve key edges once. An unsuccessful action must never fall through to a second intent.
	const bool bFreeInput = bManual && !bDone && !IsFallen() && !bHadPanel && !bBagOpen &&
		!bSheetOpen && !bShopOpen && !bPartyOpen && !bFactionOpen && !bHarvestPressed &&
		!PC->WasInputKeyJustPressed(EKeys::K) && !PC->WasInputKeyJustPressed(EKeys::Escape);
	if (bWest && FBSOdycerMending::Tick(*this, *PC, bFreeInput, Now)) return;
	const bool bWestF = bWest && bFreeInput && PC->WasInputKeyJustPressed(EKeys::F);
	const int32 WestRecipe = bWestF ? NearbyRecipe() : INDEX_NONE;
	const auto* WestDrop = LootPoints.Find(LootTarget);
	const bool bContact = bWelcome && (QuestPhase == TEXT("active") || QuestPhase == TEXT("offered")) &&
		FVector::DistSquared2D(Confirmed, QuestPoint) <= FMath::Square(250.);
	const auto WestAction = BSWestInput::Resolve(bWestF, bFreeInput && bWelcome && PC->WasInputKeyJustPressed(EKeys::E),
		bPickup || bLootPending || bInteract, WestDrop && FVector::DistSquared(*WestDrop, Confirmed) <= FMath::Square(250.),
		WestRecipe != INDEX_NONE, bContact);
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (bWestF && !bPartyProbe && !MarketRole && HonorRole < 0 && !bBagInputProbe && CryptCopy.IsEmpty() &&
		!bPickup && !bLootPending && !bInteract && !bFeatsOpen && !bAwaitingBolt &&
		HewIntent.IsEmpty() && MendCast.IsEmpty() && !PC->WasInputKeyJustPressed(EKeys::E) &&
		WestAction != BSWestInput::EAction::Harvest && WestAction != BSWestInput::EAction::Loot &&
		Zone.Transit.Talk(*PC, !Contacts[0].Actor.IsEmpty(), !Contacts[1].Actor.IsEmpty(), !Vendor.Actor.IsEmpty()))
		return PollWorld(0, 0);
#endif
	if (WestAction == BSWestInput::EAction::Harvest)
	{
		BSProfessions::Open(GetWorld(), Session, WestRecipe, Hero, true);
		return;
	}
	if (!IsFallen() && !LootTarget.IsEmpty())
	{
		const auto* Drop = LootPoints.Find(LootTarget);
		const bool bProbeInReach = bHewProbe && Drop && FVector::DistSquared(*Drop, Confirmed) <= FMath::Square(190.);
		if (bProbeInReach || WestAction == BSWestInput::EAction::Loot ||
			(!bWest && bManual && PC->WasInputKeyJustPressed(EKeys::F))) bPickup = true;
	}
	if (!bPending && !MarketIntent.IsEmpty()) RequestMarket(MarketIntent);
	else if (!bPending && bMarketReload && MarketWidget) RequestMarket(MarketTab==2 ? TEXT("inbox") : TEXT("browse"));
	else if (!bPending && bPickup && !LootTarget.IsEmpty()) RequestLoot();
	else if (!bPending && !HewIntent.IsEmpty() && (!bAwaitingBolt || Now >= NextBoltRead)) RequestHew();
	else if (!bPending && bBagRefresh) RequestBag();
	else if (!bPending && !ShopAction.IsEmpty()) RequestShop();
	else if (!bPending && !FoodIntent.IsEmpty()) RequestFood();
	else if (!bPending && !GearIntent.IsEmpty()) RequestGear();
	int32 X = !bManual ? (bSawPeer ? TestDirection : 0) :
		int32(PC->IsInputKeyDown(EKeys::D)) - int32(PC->IsInputKeyDown(EKeys::A));
	int32 Z = !bManual ? 0 : int32(PC->IsInputKeyDown(EKeys::W)) - int32(PC->IsInputKeyDown(EKeys::S));
	if (bManual && Zone.bLoaded) Z = -Z;
	// The short counter-route can hit its wall before the other client has a first sample.
	// Wait for observed motion on either axis. Still require the signed movement proof above.
	if (bRulesOpen || MarketWidget || BSProfessions::IsOpen(GetWorld()) || IsFallen() || (TestDirection == -1 && bWelcome && Zone.bLoaded && !bPeerStarted)) X = Z = 0;
	if (bWelcome && !bRulesOpen && !IsFallen() && !MarketWidget && !BSProfessions::IsOpen(GetWorld()))
	{
		const FVector Delta = QuestPoint - Confirmed;
		const bool bOffered = QuestPhase == TEXT("offered");
		const bool bActive = QuestPhase == TEXT("active");
		if (bManual)
		{
			bInteract |= bWest ? WestAction == BSWestInput::EAction::Interact : PC->WasInputKeyJustPressed(EKeys::E);
			if (!Zone.bLoaded && GEngine) GEngine->AddOnScreenDebugMessage(710001, 1.f, FColor::White, Journal);
		}
		else if (TestDirection == 1)
		{
			X = Z = 0;
			const bool bFrames = Zone.bLoaded && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerFrames"));
			if (bFrames && bSawPeer && bOffered && Zone.PreviewStart == 0.) Zone.PreviewStart = Now;
			const bool bHold = bFrames && bOffered && Now - Zone.PreviewStart < 14.;
			if (!bPending && bVisitShop)
			{
				bool bArrived = false;
				if (!Zone.Next(Confirmed, X, Z, bArrived)) return Fail();
				if (bArrived)
				{
					if (OfferIds.Num() != 3) return Fail();
					bVisitShop = false;
					bShopOpen = true;
					ShopAction = TEXT("buy");
					ShopSelector = OfferIds[1];
				}
			}
			else if (!bPending && bSawPeer && bActive && Zone.bLoaded)
			{
				if (bHewComplete && WatchReturnUntil == 0. && Confirmed.X < 10000. &&
					FParse::Param(FCommandLine::Get(), TEXT("BSOdycerChaseProbe")))
				{
					WatchReturnUntil = Now + 12.;
					UE_LOG(LogTemp, Display, TEXT("SkyClient observing return"));
				}
				if (!bAwaitingBolt && !bStopForHew && Now >= WatchReturnUntil && !Zone.Next(Confirmed, X, Z, bInteract)) return Fail();
			}
			else if (!bPending && !bHold && bSawPeer && (bOffered || bActive))
			{
				X = FMath::Abs(Delta.Y) > 30 ? FMath::Sign(Delta.Y) : 0;
				Z = FMath::Abs(Delta.X) > 30 ? FMath::Sign(Delta.X) : 0;
				bInteract = Delta.Size2D() < 190;
			}
		}
		else if (FMath::Abs(Initial.Y - Confirmed.Y) > 800.) X = 0;
		if (Zone.bLoaded && (bOffered || bActive) && Contacts[bOffered ? 0 : 1].Actor.IsEmpty())
			bInteract = false;
		const bool bRefreshVictory = bManual && FirstVictory == TEXT("active") && Now >= NextVictoryRead &&
			!bBagOpen && !bAwaitingBolt && HewIntent.IsEmpty();
		if (!bPending && (QuestSequence == 0 || bInteract || bRefreshVictory))
		{
			bInteract = false;
			RequestQuest(bOffered ? TEXT("accept") : bActive ? TEXT("talk") : TEXT("journal"));
			return;
		}
	}
	PollWorld(X, Z);
}

#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
void ABSOdycerMode::CloseInspector()
{
	if (Inspector && GetWorld() && GetWorld()->GetGameViewport())
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(Inspector.ToSharedRef());
	InspectorBody.Reset();
	Inspector.Reset();
}

// Isolated test accounts only. Wait for a peer and the exact stack issued
// by this fixture. No fallback to a different item, seller, price or amount.
void ABSOdycerMode::ProbeMarket(APlayerController* PC, double Now)
{
	if ((MarketRole!=1 && MarketRole!=2) || Now-Started>165.) return Fail();
	if (Now<MarketAt || bMarketWait || bMarketReload || !MarketIntent.IsEmpty() || FScreenshotRequest::IsScreenshotRequested()) return;
	const bool Seller = MarketRole==1;
	auto Shot = [&](const TCHAR* Name)
	{
		const auto Path = FPaths::Combine(FPaths::ScreenShotDir(),FString::Printf(TEXT("HDV-%d-%s.png"),MarketRole,Name));
		FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(Path),true,false);
		UE_LOG(LogTemp,Display,TEXT("SkyClient market shot %s role=%d peers=%d"),Name,MarketRole,Peers.Num());
		MarketAt = Now+1.;
	};
	if (MarketStep==0)
	{
		if (Peers.Num()!=1 || !AtMarket()) return;
		ToggleMarket(PC);
		MarketStep = 1;
		return;
	}
	if (!MarketWidget || !bMarketReady) return Fail();
	if (MarketStep==1)
	{
		MarketCommand(TEXT("tab"),Seller ? 1 : 0);
		const auto& Rows = MarketRows();
		const int32 I = Rows.IndexOfByPredicate([this,Seller](const auto& R)
		{
			return R.Item==ProbeMarketItem && R.Name==TEXT("Millwheel Loaf") && R.Count==2 && (Seller || (!R.bMine && R.Unit==1));
		});
		if (I==INDEX_NONE || Peers.Num()!=1)
		{
			if (Seller) return Fail();
			MarketCommand(TEXT("refresh"));
			MarketAt = Now+1.;
			return;
		}
		if (MarketSilver!=TEXT("5") || MarketUnit!=1) return Fail();
		MarketCommand(TEXT("row"),I);
		MarketCommand(TEXT("act"));
		MarketStep = 2;
		MarketAt = Now+1.;
	}
	else if (MarketStep==2) { Shot(Seller ? TEXT("vente") : TEXT("achat")); MarketStep = 3; }
	else if (MarketStep==3)
	{
		if (!bMarketConfirm || Peers.Num()!=1) return Fail();
		MarketCommand(TEXT("act"));
		MarketStep = 4;
	}
	else if (MarketStep==4)
	{
		if (MarketSilver!=(Seller ? TEXT("4") : TEXT("3"))) return Fail();
		MarketCommand(TEXT("tab"),0);
		MarketStep = 5;
		MarketAt = Now+.7;
	}
	else if (MarketStep==5) { Shot(TEXT("recu")); MarketStep = 6; }
	else if (MarketStep==6) { MarketCommand(TEXT("tab"),2); MarketStep = 7; }
	else if (MarketStep==7)
	{
		if (MarketLots.IsEmpty()) { MarketCommand(TEXT("refresh")); MarketAt = Now+1.; return; }
		if (MarketLots.Num()!=1) return Fail();
		const auto& Parcel = MarketLots[0];
		if (Seller ? (Parcel.Amount!=TEXT("2") || Parcel.Count!=0) :
			(Parcel.Amount!=TEXT("0") || Parcel.Count!=2 || Parcel.Name!=TEXT("Millwheel Loaf"))) return Fail();
		Shot(TEXT("courrier"));
		MarketCommand(TEXT("act"));
		MarketStep = 8;
	}
	else if (MarketStep==8)
	{
		if (!bMarketConfirm) return Fail();
		MarketCommand(TEXT("act"));
		MarketStep = 9;
	}
	else if (MarketStep==9)
	{
		if (!MarketLots.IsEmpty() || MarketSilver!=(Seller ? TEXT("6") : TEXT("3"))) return Fail();
		const bool Received = MarketBag.ContainsByPredicate([this](const auto& Item)
		{
			return Item.Item==ProbeMarketItem && Item.Name==TEXT("Millwheel Loaf") && Item.Count==2;
		});
		if (Received==Seller) return Fail();
		Shot(TEXT("retrait"));
		MarketStep = 10;
		MarketAt = Now+3.;
	}
	else Finish();
}

void ABSOdycerMode::UpdateInspector(APlayerController& PC, double Now)
{
	const UBSDevSettings* Settings = UBSDevSettings::Get();
	const bool bToggle = PC.WasInputKeyJustPressed(Settings->OpenKey == EKeys::F1 ? EKeys::F2 : Settings->OpenKey);
	if (!Settings->bEnabled || (Inspector && (bToggle || PC.WasInputKeyJustPressed(EKeys::Escape))))
	{
		if (Inspector) CloseInspector();
		return;
	}
	if (!Inspector)
	{
		UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
		if (!bToggle || !Viewport) return;
		bShowPeers = false;
		NextRefresh = 0;
		const FLinearColor Gold(1.f, .73f, .32f);
		SAssignNew(Inspector, SVerticalBox)
			.Visibility(EVisibility::SelfHitTestInvisible)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(18.f)
			[
				SNew(SBSMovableWindow, Viewport->GetGameViewportWidget())
				[
					SNew(SBorder)
					.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
					.BorderBackgroundColor(FLinearColor(.012f, .025f, .047f, .96f))
					.Padding(18.f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("ULTIMATE ODYCER   /   INSPECTOR")))
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 16)).ColorAndOpacity(Gold)
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 10)
						[
							SAssignNew(InspectorBody, STextBlock)
							.MinDesiredWidth(460.f).WrapTextAt(460.f)
							.Font(FCoreStyle::GetDefaultFontStyle("Regular", 14))
							.ColorAndOpacity(FLinearColor::White)
						]
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("Tab   Overview / Nearby      Esc   Close")))
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
							.ColorAndOpacity(Gold)
						]
					]
				]
			];
		Viewport->AddViewportWidgetContent(Inspector.ToSharedRef(), 120);
	}
	if (PC.WasInputKeyJustPressed(EKeys::Tab))
	{
		bShowPeers = !bShowPeers;
		NextRefresh = 0;
	}
	if (Now < NextRefresh) return;
	NextRefresh = Now + .25;
	const double Age = Now - SnapshotAt;
	FString Lines = FString::Printf(TEXT("%s   |   Snapshot %.1f s old   |   %.0f ms RTT\nActor %s   /   Generation %s\n"),
		Age > 2. ? TEXT("STALE") : TEXT("LIVE"), Age, RoundTripMs, *ActorId, *WorldGeneration);
	if (bShowPeers)
	{
		Lines += FString::Printf(TEXT("\nNEARBY   /   %d visible peers\n"), Peers.Num());
		TArray<FString> Ids;
		Peers.GetKeys(Ids);
		Ids.Sort([this](const FString& A, const FString& B)
		{
			const double Left = FVector::DistSquared(Confirmed, Peers.FindChecked(A));
			const double Right = FVector::DistSquared(Confirmed, Peers.FindChecked(B));
			return Left == Right ? A < B : Left < Right;
		});
		if (Ids.IsEmpty()) Lines += TEXT("No other actors in this snapshot.");
		for (int32 I = 0; I < FMath::Min(Ids.Num(), 8); ++I)
			Lines += FString::Printf(TEXT("%s      %.1f m\n"), *Ids[I], FVector::Dist(Confirmed, Peers.FindChecked(Ids[I])) / 100.);
		if (Ids.Num() > 8) Lines += TEXT("Showing the closest eight.");
	}
	else
	{
		// Inverse of SkyPosition. Never report the predicted camera as a server coordinate.
		Lines += FString::Printf(TEXT("\nWORLD   /   %d visible peers\nUO metres     X %.2f     Y %.2f     Z %.2f\nInput confirmed %d / %d    |    Blocked %d\n"),
			Peers.Num(), Confirmed.Y / 100., Confirmed.Z / 100., Confirmed.X / 100., ConfirmedSequence, Sequence, BlockedCount);
		if (bLastBlocked) Lines += TEXT("Last move blocked by server.\n");
		Lines += TEXT("\nQUEST   /   Last journal response\n");
		if (!bWelcome) Lines += TEXT("Welcome scenario disabled.");
		else if (Journal.IsEmpty()) Lines += TEXT("Waiting for journal...");
		else Lines += Journal.Replace(TEXT(" | XP "), TEXT("\nXP "));
		if (QuestPhase == TEXT("offered") || QuestPhase == TEXT("active"))
			Lines += FString::Printf(TEXT("\nObjective   %.1f m"), (QuestPoint - Confirmed).Size2D() / 100.);
	}
	InspectorBody->SetText(FText::FromString(Lines));
}
#endif

void ABSOdycerMode::RenderPlayers()
{
	if (TestDirection && !FParse::Param(FCommandLine::Get(), TEXT("BSOdycerFrames"))) return;
	UWorld* World = GetWorld();
	APlayerController* PC = World->GetFirstPlayerController();
	if (!Camera.IsValid())
	{
		Camera = World->SpawnActor<ACameraActor>();
		if (!Camera.IsValid()) return Fail();
		PC->SetViewTarget(Camera.Get());
	}
	const FVector Feet = Zone.Project(Display);
	if (Zone.bLoaded)
	{
		const FVector Focus = Feet + FVector(0, 0, 100);
		// Frame a confirmed shot over the shoulder, then ease back to the travel view.
		const double Remaining = FrameShotUntil - FPlatformTime::Seconds();
		const double Blend = IsFallen() || ShotDirection.IsNearlyZero() ? 0. : FMath::SmoothStep(0., .35, Remaining);
		const FVector Course = Zone.Project(Confirmed) - Feet;
		const double DesiredYaw = Zone.Transit.Riding() ? (Course.SizeSquared2D() > 1. ? Course.Rotation().Yaw : ViewYaw)
			: Blend > 0. ? ShotDirection.Rotation().Yaw : -90.;
		ViewYaw = FMath::RInterpTo(FRotator(0., ViewYaw, 0.), FRotator(0., DesiredYaw, 0.),
			World->GetDeltaSeconds(), 14.f).Yaw;
		const FVector Forward = FRotator(0., ViewYaw, 0.).Vector();
		const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
		const FVector Desired = Focus - Forward * (Zone.Transit.Flying() ? 1030. : Zone.Transit.Riding() ? 800. : FMath::Lerp(490., 395., Blend))
			+ Right * (95. * Blend) + FVector::UpVector * FMath::Lerp(355., 210., Blend);
		FHitResult Hit;
		const bool bHit = World->SweepSingleByChannel(Hit, Focus, Desired, FQuat::Identity,
			ECC_Camera, FCollisionShape::MakeSphere(14.f));
		const FVector Eye = bHit && !Hit.bStartPenetrating ? Hit.Location : Desired;
		const FVector LookAt = Focus + Forward * (270. * Blend);
		Camera->SetActorLocationAndRotation(Eye, (LookAt - Eye).Rotation());
		return;
	}
	else
		Camera->SetActorLocationAndRotation(Feet + FVector(-800, 0, 900), FRotator(-45, 0, 0));
	const FVector Origin(Display.X - FMath::Fmod(Display.X, 100.), Display.Y - FMath::Fmod(Display.Y, 100.), Display.Z);
	for (int I = -15; I <= 15; ++I)
	{
		DrawDebugLine(World, Origin + FVector(I*100,-1500,0), Origin + FVector(I*100,1500,0), FColor::Silver);
		DrawDebugLine(World, Origin + FVector(-1500,I*100,0), Origin + FVector(1500,I*100,0), FColor::Silver);
	}
	const FVector Lift(0,0,85);
	if (bWelcome && (QuestPhase == TEXT("offered") || QuestPhase == TEXT("active")))
	{
		const FVector Offset = Zone.Project(QuestPoint) - Feet;
		DrawDebugDirectionalArrow(World, Feet + Lift, Feet + Lift + Offset.GetClampedToMaxSize(350.),
			30.f, FColor::Yellow, false, -1, 0, 4.f);
		DrawDebugCapsule(World, Zone.Project(QuestPoint) + Lift, 85, 32, FQuat::Identity, FColor::Yellow, false, -1, 0, 3);
		GEngine->AddOnScreenDebugMessage(710002, 1.f, FColor::Yellow, FString::Printf(TEXT("E | %s | %.1f m"),
			QuestPhase == TEXT("offered") ? TEXT("Hegga") : TEXT("Maera"), Offset.Size2D() / 100.));
	}
	DrawDebugCapsule(World, Feet + Lift, 85, 32, FQuat::Identity, FColor::Cyan, false, -1, 0, 3);
	for (const auto& Pair : Peers)
		DrawDebugCapsule(World, Zone.Project(Pair.Value) + Lift, 85, 32, FQuat::Identity, FColor::Orange, false, -1, 0, 3);
}

void ABSOdycerMode::Fail()
{
	UE_LOG(LogTemp, Error, TEXT("SkyClient stopped sequence=%d admitted=%d peer=%d moved=%d remote=%d"), Sequence, !ActorId.IsEmpty(), bSawPeer, bMoved, bPeerMoved);
	Finish(true);
}

void ABSOdycerMode::Finish(bool bFailed)
{
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (EveningPanel) ToggleEvening();
#endif
	if (MarketWidget) ToggleMarket(GetWorld()->GetFirstPlayerController());
	Tags.Remove(TEXT("CaldeiraDawnglade"));
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	CloseRules();
	CloseInspector();
#endif
	ClearBag();
	bBagOpen = bBagRefresh = false;
	bPartyOpen = false;
	bPartyPoll = false;
	PartyRows.Reset();
	PartyLeader.Reset();
	PartyResult.Reset();
	PartyRevision = 0;
	PartySequence = 0;
	NextPartyPoll = 0.;
	bFactionOpen = false;
	bFactionPoll = false;
	FactionId.Reset();
	FactionName.Reset();
	FactionResult.Reset();
	FactionStanding = 0;
	NextFactionPoll = 0.;
	ClearCrypt();
	Zone.Transit.Close();
	Zone.ClearView();
	bDone = true;
	if (!Session.IsEmpty())
	{
		auto Request = MakeShared<FJsonObject>();
		Request->SetStringField(TEXT("session"), Session);
		Session.Reset();
		FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/logout"), Request, [](const FBSNetAnswer&) {});
	}
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("BSHewnwoodWalk")))
		FPlatformMisc::RequestExitWithStatus(false, bFailed ? 1 : 0, TEXT("Hewnwood walk ended"));
	if (MarketRole) FPlatformMisc::RequestExitWithStatus(false,bFailed ? 1 : 0,TEXT("Market proof ended"));
#endif
	if (TestDirection || bResumeProbe || bPartyProbe || bBagInputProbe || HonorRole >= 0) FPlatformMisc::RequestExitWithStatus(false, bFailed ? 1 : 0, TEXT("SkyClient probe ended"));
}

void ABSOdycerMode::PlaceResources()
{
    // Grid-relative (server Z, X, height), centimetres. Keep in step with broken_sky_workshop.sites.
    ResourceSites = {
        {FVector(-300,300,1),0,TEXT("Cuivre"),{}}, {FVector(-600,600,7),1,TEXT("\u00c9tain"),{}},
        {FVector(-600,1000,3),2,TEXT("Fer"),{}}, {FVector(-1000,1400,21),3,TEXT("Argent"),{}},
        {FVector(300,300,-14),8,TEXT("Feuille de brume"),{}}, {FVector(600,600,-25),9,TEXT("Sauge bleue"),{}},
        {FVector(600,1000,-31),10,TEXT("Ortie de lune"),{}}, {FVector(1000,1400,-39),11,TEXT("Rose des cimes"),{}},
        {FVector(-300,-300,16),16,TEXT("Pin des brumes"),{}},
        {FVector(-600,-600,36),17,TEXT("Saule des rives"),{}},
        {FVector(-600,-1000,49),18,TEXT("Frêne blanc"),{}},
        {FVector(-1000,-1400,81),19,TEXT("If des cimes"),{}},
        {FVector(300,-300,0),24,TEXT("Goujon"),{}},
        {FVector(600,-600,2),25,TEXT("Perche argentée"),{}},
        {FVector(600,-1000,15),26,TEXT("Truite de brume"),{}},
        {FVector(1000,-1400,26),27,TEXT("Saumon des cimes"),{}}
    };
    UStaticMesh* Rock=LoadObject<UStaticMesh>(nullptr,TEXT("/Game/BrokenSky/Environment/Quest/SM_SplitRock.SM_SplitRock"));
    UStaticMesh* Plant=LoadObject<UStaticMesh>(nullptr,TEXT("/Game/BrokenSky/Environment/Village/Props/SM_Dawnglade_FlowerBedRound.SM_Dawnglade_FlowerBedRound"));
    UStaticMesh* Wood=LoadObject<UStaticMesh>(nullptr,TEXT("/Game/BrokenSky/Environment/Flora/Wood/SM_Wood_Stump_01.SM_Wood_Stump_01"));
    UStaticMesh* Fish=LoadObject<UStaticMesh>(nullptr,TEXT("/Game/BrokenSky/Environment/Village/Props/SM_Dawnglade_Bucket.SM_Dawnglade_Bucket"));
    for (auto& Site : ResourceSites)
    {
        UStaticMesh* Mesh=Site.Recipe>=24 ? Fish : Site.Recipe>=16 ? Wood : Site.Recipe<4 ? Rock : Plant;
        if (!Mesh) continue;
        const FBox Bounds=Mesh->GetBoundingBox();
        const double Scale=(Site.Recipe<4 ? 115. : 90.)/FMath::Max(1.,Bounds.GetSize().GetMax());
        const FVector Offset(Bounds.GetCenter().X,Bounds.GetCenter().Y,Bounds.Min.Z);
        const FRotator Rotation(0.,Site.Recipe*47.,0.);
        const FVector Location=Zone.Project(Site.Point)-Rotation.RotateVector(Offset*Scale);
        FActorSpawnParameters Params;
        Params.ObjectFlags |= RF_Transient;
        Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* Model=GetWorld()->SpawnActor<AStaticMeshActor>(Location,Rotation,Params);
        if (!Model) continue;
        Model->SetActorEnableCollision(false);
        auto* Component=Model->GetStaticMeshComponent();
        Component->SetMobility(EComponentMobility::Movable);
        Component->SetStaticMesh(Mesh);
        Model->SetActorScale3D(FVector(Scale));
        Site.Model=Model;
    }
}

int32 ABSOdycerMode::NearbyRecipe() const
{
    double Best=300.;
    int32 Recipe=INDEX_NONE;
    for (const auto& Site : ResourceSites)
    {
        const double D=FVector::Dist2D(Confirmed,Site.Point);
        if (D<=Best) { Best=D; Recipe=Site.Recipe; }
    }
    return Recipe;
}

void ABSOdycerMode::EndPlay(const EEndPlayReason::Type Reason)
{
    for (const auto& Site : ResourceSites) if (Site.Model.IsValid()) Site.Model->Destroy();
    ResourceSites.Reset();
	BSProfessions::Close(GetWorld());
	ClearBag();
	if (!bDone) Finish();
	FBSOdycerFriends::Close(FriendsPanel);
	Super::EndPlay(Reason);
}

// The Odycer profile intentionally has no local inventory or realm UI subsystem.
// Share the Slate kit, but feed it only acknowledged auction and inventory rows.
class SBSOdycerMarket final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBSOdycerMarket) {}
	SLATE_END_ARGS()
	void Construct(const FArguments&, ABSOdycerMode* InMode)
	{
		Mode = InMode;
		Kit.Load(false);
		// Odycer isolates the local inventory. Read only the visual catalogue.
		FString Source;
		TSharedPtr<FJsonObject> Root;
		const FString Path = FPaths::ProjectContentDir() / TEXT("BrokenSky/Data/items.json");
		if (FFileHelper::LoadFileToString(Source,*Path) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source),Root))
		{
			const auto* Settings = UBSUISettings::Get();
			FBSUIBag Catalogue;
			Catalogue.Load(Root,Settings->ItemIconByKind,Settings->ItemIcons,1,1);
			for (const auto& Entry : Catalogue.GetItems())
			{
				const auto& Item = Entry.Value;
				Art.Add(Item.Name,FMarketArt{Item.Icon,Item.QualityToken});
			}
		}
	}
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(948, 520); }

	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
		int32 Layer, const FWidgetStyle&, bool) const override
	{
		Hits.Reset();
		const auto* M = Mode.Get();
		if (!M || !Kit.IsLoaded()) return Layer;
		FBSUIPaint P(Kit, Geo, Out, Layer+1);
		const FVector2f Mouse(Geo.AbsoluteToLocal(FSlateApplication::Get().GetCursorPos()));
		auto Box = [](float X,float Y,float W,float H) { return FBox2f(FVector2f(X,Y),FVector2f(X+W,Y+H)); };
		const auto Frame = Box(0,0,948,520);
		const bool Mail = M->MarketTab==2;
		BSUIPaintWindowFrame(P,Frame,Mail ? TEXT("Courrier") : TEXT("H\u00f4tel des ventes"),Mouse);
		Hits.Add(FHit{BSUIWindowCloseButton(Frame),TEXT("close"),0});
		const bool Busy = M->bMarketWait || M->bMarketReload || !M->MarketIntent.IsEmpty();
		const bool Sell = M->MarketTab == 1;
		const auto& Rows = M->MarketRows();
		auto Label = [&](float X,float Y,float W,const FString& Text,FName Ink = TEXT("ivory"),bool Bold = false,EBSUIAlign Align = EBSUIAlign::Left)
		{
			P.Text(FBSText::Raw(Text),Kit.Type(Bold ? TEXT("body.bold") : TEXT("body")),Box(X,Y,W,26),Kit.Color(Ink),Align);
		};
		auto Coin = [&](float X,float Y,const FString& Sum)
		{
			Label(X-160,Y,137,Sum,TEXT("ivory"),true,EBSUIAlign::Right);
			P.Piece(TEXT("coin_silver"),Box(X-17,Y+5,17,17));
		};
		auto Button = [&](float X,float Y,float W,const FString& Title,FName Key,int32 Value = 0,bool Primary = false,bool Enabled = true)
		{
			const auto R = Box(X,Y,W,36);
			P.Button(R,Title,R.IsInside(Mouse),false,Enabled && !Busy,Primary,true);
			if (Enabled && !Busy) Hits.Add(FHit{R,Key,Value});
		};
		const FName Gold(TEXT("thread.300")), Dim(TEXT("ivory.dim"));
		const auto Rule = Kit.Color(TEXT("thread.400"),.42f);
		Coin(875,14,M->MarketSilver);
		Button(22,63,151,TEXT("Acheter"),TEXT("tab"),0,!Sell && !Mail,M->bMarketAccess);
		Button(180,63,151,TEXT("Vendre"),TEXT("tab"),1,Sell,M->bMarketAccess);
		Button(338,63,172,TEXT("Courrier [M]"),TEXT("tab"),2,Mail);
		Label(535,68,210,TEXT("Dawnglade"),Dim);
		Button(757,63,166,TEXT("Actualiser   [R]"),TEXT("refresh"));
		P.Fill(Box(22,114,901,1),Rule);
		P.Fill(Box(344,130,1,325),Rule);
		P.Fill(Box(634,130,1,325),Rule);
		Label(24,128,304,Mail ? TEXT("En attente") : Sell ? TEXT("Objets du sac") : TEXT("Lots en vente"),Gold,true);
		Label(364,128,248,Mail ? TEXT("Pi\u00e8ces jointes") : TEXT("March\u00e9 \u00b7 cette page"),Gold,true);
		Label(655,128,266,Mail ? TEXT("R\u00e9ception") : Sell ? TEXT("Mise en vente") : TEXT("D\u00e9tail du lot"),Gold,true);
		auto ItemIcon = [&](const FString& Name, float X, float Y, float Size)
		{
			if (Name.IsEmpty())
			{
				P.Piece(TEXT("coin_silver"),Box(X+4,Y+4,Size-8,Size-8));
				return Gold;
			}
			const auto* Found = Art.Find(Name);
			const FName Icon = Found && !Found->Icon.IsNone() ? Found->Icon : FName(TEXT("icon_ui_bag"));
			const FName Quality = Found ? Found->Quality : FName(TEXT("item.common"));
			const auto Tile = Box(X,Y,Size,Size);
			P.Fill(Tile,Kit.Color(TEXT("thread.400"),.55f));
			P.Fill(Box(X+1,Y+1,Size-2,Size-2),FLinearColor(.008f,.016f,.028f,.97f));
			P.Item(Icon,Box(X+2,Y+2,Size-4,Size-4),Quality,false);
			BSUIPaintItemQuality(P,Tile,Quality);
			return Quality;
		};
		const int32 Start = Sell ? M->MarketIndex / 5 * 5 : 0;
		for (int32 I=Start; I<FMath::Min(Start+5,Rows.Num()); ++I)
		{
			const auto& Row = Rows[I];
			const float Y = 166+(I-Start)*49;
			const auto R = Box(22,Y,305,46);
			P.Fill(R,Kit.Color(TEXT("thread.400"),I==M->MarketIndex ? .23f : R.IsInside(Mouse) ? .15f : .055f));
			if (I==M->MarketIndex) P.Fill(Box(22,Y,3,46),Kit.Color(Gold));
			const FName Quality = ItemIcon(Mail && !Row.Count ? FString() : Row.Name,30,Y+2,42);
			Label(80,Y-1,240,Row.Name,Quality,true);
			if (Mail)
			{
				if (Row.Count) Label(80,Y+20,110,FString::Printf(TEXT("\u00d7 %d"),Row.Count),Dim);
				if (Row.Amount!=TEXT("0")) Coin(318,Y+19,Row.Amount);
			}
			else Label(80,Y+20,129,FString::Printf(TEXT("\u00d7 %d  %s"),Row.Count,Row.bMine ? TEXT("\u00b7 votre lot") : TEXT("")),Dim);
			if (!Sell && !Mail) Coin(318,Y+19,FString::FromInt(Row.Unit));
			if (!Busy) Hits.Add(FHit{R,TEXT("row"),I});
		}
		if (Rows.IsEmpty()) Label(24,181,300,Busy ? TEXT("Chargement\u2026") : Mail ? TEXT("Aucune pi\u00e8ce jointe en attente") : TEXT("Aucun lot \u00e0 afficher"),Dim);
		Button(22,419,143,TEXT("Pr\u00e9c\u00e9dent"),TEXT("prev"),0,false,Sell ? Start>0 : !M->MarketPages.IsEmpty());
		Button(178,419,149,TEXT("Suivant"),TEXT("next"),0,false,Sell ? Start+5<Rows.Num() : M->bMarketMore);
		if (Mail)
		{
			Label(655,170,265,TEXT("Votre solde"),Dim);
			Coin(922,203,M->MarketSilver);
			if (Rows.IsValidIndex(M->MarketIndex))
			{
				const auto& R = Rows[M->MarketIndex];
				ItemIcon(R.Count ? R.Name : FString(),364,168,60);
				Label(364,243,250,R.Name,TEXT("ivory"),true);
				if (R.Count) Label(364,280,250,FString::Printf(TEXT("Quantit\u00e9   \u00d7 %d"),R.Count),Dim);
				if (R.Amount!=TEXT("0")) Coin(610,313,R.Amount);
				Label(655,260,266,TEXT("Apr\u00e8s r\u00e9cup\u00e9ration"),Gold);
				if (R.Count) Label(655,295,266,TEXT("Objets ajout\u00e9s au sac"),Dim);
				if (R.Amount!=TEXT("0")) Label(655,327,266,TEXT("Argent vers\u00e9 dans la bourse"),Dim);
				Button(655,419,268,M->bMarketConfirm ? TEXT("Confirmer") : TEXT("R\u00e9cup\u00e9rer"),TEXT("act"),0,true,M->bMarketReady && !M->IsFallen());
			}
			else if (!Busy && M->bMarketReady)
			{
				Label(364,174,250,TEXT("Dans votre sac"),Gold);
				for (int32 I=0; I<FMath::Min(4,M->MarketBag.Num()); ++I)
				{
					const auto& Item = M->MarketBag[I];
					const float Y = 211+I*57;
					ItemIcon(Item.Name,364,Y,42);
					Label(415,Y-2,200,Item.Name);
					Label(415,Y+19,200,FString::Printf(TEXT("\u00d7 %d"),Item.Count),Dim);
				}
			}
		}
		else if (Rows.IsValidIndex(M->MarketIndex))
		{
			const auto& R = Rows[M->MarketIndex];
			const FName Quality = ItemIcon(R.Name,364,162,56);
			Label(430,164,188,R.Name,Quality,true);
			Label(430,191,185,TEXT("Prix \u00e0 l\u2019unit\u00e9"),Dim);
			int32 N = 0;
			for (const auto& Offer : M->MarketLots)
			{
				if (Offer.TemplateId != R.TemplateId) continue;
				Label(364,240+N*42,106,FString::Printf(TEXT("\u00d7 %d"),Offer.Count),Dim);
				Coin(610,240+N*42,FString::FromInt(Offer.Unit));
				++N;
			}
			if (!N) Label(364,240,247,TEXT("Aucun prix comparable"),Dim);
			P.Fill(Box(364,380,249,1),Rule);
			Label(364,392,248,TEXT("Livraison par courrier"),Gold);
			Label(364,420,249,TEXT("Objet, paiement ou retour"),Dim);
			const int32 Price = Sell ? M->MarketUnit : R.Unit;
			const int64 Total = int64(Price)*R.Count;
			Label(655,169,125,TEXT("Prix unitaire"),Dim);
			Coin(922,169,FString::FromInt(Price));
			if (Sell)
			{
				const int32 Steps[] = {-10,-1,1,10};
				for (int32 I=0; I<4; ++I) Button(655+I*68,204,62,FString::Printf(TEXT("%+d"),Steps[I]),TEXT("price"),Steps[I]);
			}
			Label(655,254,265,FString::Printf(TEXT("Lot entier   \u00d7 %d"),R.Count));
			Label(655,288,265,Sell ? TEXT("Dur\u00e9e   8 heures") : FString::Printf(TEXT("Temps restant   %lld min"),
				FMath::Max<int64>(0,R.Expires-FDateTime::UtcNow().ToUnixTimestamp()+59)/60),Dim);
			if (Sell) Label(655,321,268,FString::Printf(TEXT("Frais de d\u00e9p\u00f4t   %lld"),FMath::Max<int64>(1,Total/20)),Dim);
			P.Fill(Box(655,360,268,1),Rule);
			Label(655,371,100,TEXT("Total"),Gold,true);
			Coin(922,371,LexToString(Total));
			const FString Action = Sell ? TEXT("Publier le lot") : R.bMine ? TEXT("Retirer le lot") : TEXT("Acheter le lot");
			Button(655,419,268,M->bMarketConfirm ? TEXT("Confirmer") : Action,TEXT("act"),0,true,
				M->bMarketReady && Total>0 && Total<=MAX_int32 && !M->IsFallen());
		}
		P.Fill(Box(22,467,901,1),Rule);
		Label(24,476,898,Busy ? TEXT("En attente du serveur\u2026") : M->MarketMessage,Dim);
		return P.GetLayer()+1;
	}

	virtual FReply OnMouseButtonDown(const FGeometry& Geo,const FPointerEvent& Event) override
	{
		const FVector2f Point(Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()));
		if (Mode.IsValid() && Event.GetEffectingButton()==EKeys::LeftMouseButton)
			for (const auto& Hit : Hits)
				if (Hit.Rect.IsInside(Point)) { Mode->MarketCommand(Hit.Name,Hit.Value); break; }
		return FReply::Handled();
	}
private:
	struct FHit { FBox2f Rect; FName Name; int32 Value; };
	TWeakObjectPtr<ABSOdycerMode> Mode;
	struct FMarketArt { FName Icon, Quality; };
	TMap<FString,FMarketArt> Art;
	mutable FBSUIStyle Kit;
	mutable TArray<FHit> Hits;
};

void ABSOdycerMode::ToggleMarket(APlayerController* PC, bool Admin, bool MailOnly)
{
	auto* View = GetWorld()->GetGameViewport();
	if (MarketWidget)
	{
		if (View) View->RemoveViewportWidgetContent(MarketWidget.ToSharedRef());
		MarketWidget.Reset();
		if (PC)
		{
			PC->SetShowMouseCursor(bMarketCursor);
			PC->SetInputMode(FInputModeGameOnly());
		}
		bMarketConfirm = bMarketReload = false;
		MarketIntent.Reset();
		return;
	}
	if (!PC || !View || bMarketWait || IsFallen()) return;
	bMarketAccess = Admin || AtMarket();
	if (!bMarketAccess && !MailOnly) return;
	bMarketCursor = PC->bShowMouseCursor;
	PC->SetShowMouseCursor(true);
	PC->SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
	bBagOpen = bShopOpen = bPartyOpen = bFactionOpen = false;
	MarketTab = MailOnly ? 2 : 0;
	MarketIndex = 0;
	MarketPages.Reset();
	MarketBefore.Reset();
	MarketBag.Reset();
	MarketLots.Reset();
	MarketMessage.Reset();
	bMarketReady = false;
	bMarketReload = true;
	MarketWidget = SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::Both)
		[ SNew(SBox).Padding(FMargin(52.f,32.f)) [ SNew(SBSMovableWindow, View->GetGameViewportWidget()) [ SNew(SBSOdycerMarket,this) ] ] ];
	View->AddViewportWidgetContent(MarketWidget.ToSharedRef(),100);
}

void ABSOdycerMode::MarketCommand(FName Command,int32 Value)
{
	if (Command==TEXT("close")) return ToggleMarket(GetWorld()->GetFirstPlayerController());
	if (bMarketWait || bMarketReload || !MarketIntent.IsEmpty()) return;
	const auto& Rows = MarketRows();
	if (Command==TEXT("act"))
	{
		if (!bMarketReady || !Rows.IsValidIndex(MarketIndex) || IsFallen()) return;
		const auto& Row = Rows[MarketIndex];
		if (MarketTab!=2 && int64(Row.Count)*(MarketTab ? MarketUnit : Row.Unit)>MAX_int32) return;
		if (!bMarketConfirm) { bMarketConfirm = true; return; }
		MarketIntent = MarketTab==2 ? TEXT("claim") : MarketTab ? TEXT("post") : Row.bMine ? TEXT("withdraw") : TEXT("buy");
	}
	else if (Command==TEXT("tab"))
	{
		if (Value<0 || Value>2 || (Value!=2 && !bMarketAccess)) return;
		if ((Value==2)!=(MarketTab==2))
		{
			MarketLots.Reset();
			MarketPages.Reset();
			MarketBefore.Reset();
			MarketMessage.Reset();
			bMarketReady = bMarketMore = false;
			bMarketReload = true;
		}
		MarketTab = Value;
		MarketIndex = 0;
	}
	else if (Command==TEXT("row")) MarketIndex = FMath::Clamp(Value,0,FMath::Max(0,Rows.Num()-1));
	else if (Command==TEXT("price")) MarketUnit = FMath::Clamp<int64>(int64(MarketUnit)+Value,1,MAX_int32);
	else if (Command==TEXT("refresh")) { MarketBefore.Reset(); MarketPages.Reset(); MarketMessage.Reset(); bMarketReload = true; }
	else if (MarketTab==1) MarketIndex = FMath::Clamp(MarketIndex+(Command==TEXT("prev") ? -5 : 5),0,FMath::Max(0,Rows.Num()-1));
	else if (Command==TEXT("next") && bMarketMore && !MarketLots.IsEmpty())
	{
		MarketPages.Add(MarketBefore);
		MarketBefore = MarketLots.Last().Lot;
		bMarketReload = true;
	}
	else if (Command==TEXT("prev") && !MarketPages.IsEmpty())
	{
		MarketBefore = MarketPages.Pop();
		bMarketReload = true;
	}
	bMarketConfirm = false;
}

void ABSOdycerMode::RequestMarket(const FString& Action)
{
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"),Session);
	Request->SetNumberField(TEXT("sequence"),++ShopSequence);
	Request->SetStringField(TEXT("action"),Action);
	if (Action == TEXT("browse") || Action == TEXT("inbox"))
	{
		if (!MarketBefore.IsEmpty()) Request->SetStringField(TEXT("before"),MarketBefore);
	}
	else
	{
		const auto& Row = MarketRows()[MarketIndex];
		MarketOperation = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
		Request->SetStringField(TEXT("operation"),MarketOperation);
		if (Action == TEXT("claim")) Request->SetStringField(TEXT("mail"),Row.Lot);
		else if (MarketTab) Request->SetStringField(TEXT("item"),Row.Item);
		else Request->SetStringField(TEXT("lot"),Row.Lot);
		if (Action != TEXT("withdraw") && Action != TEXT("claim"))
		{
			Request->SetNumberField(TEXT("quantity"),Row.Count);
			Request->SetNumberField(TEXT("unit"),MarketTab ? MarketUnit : Row.Unit);
		}
	}
	bPending = bMarketWait = true;
	bMarketReload = false;
	FBSNetCall::Post(FBSNetCall::GetPort(),TEXT("/uo/market"),Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this),Action](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->ReceiveMarket(Reply,Action);
		},20.f);
	MarketIntent.Reset();
}

void ABSOdycerMode::ReceiveMarket(const FBSNetAnswer& Reply,const FString& Action)
{
	if (bDone) return;
	bPending = bMarketWait = bMarketConfirm = bMarketReady = false;
	MarketIndex = 0;
	MarketLots.Reset();
	MarketBag.Reset();
	bMarketMore = false;
	if (!Reply.bOk || !Reply.Body.IsValid() || Reply.Int(TEXT("sequence"))!=ShopSequence ||
		Reply.Text(TEXT("action"))!=Action || (Action!=TEXT("browse") && Action!=TEXT("inbox") && Reply.Text(TEXT("operation"))!=MarketOperation))
	{
		MarketMessage = TEXT("R\u00e9ponse non confirm\u00e9e. V\u00e9rifiez le sac et les annonces avant de r\u00e9essayer.");
		return;
	}
	const FString Result = Reply.Text(TEXT("result"));
	MarketSilver = Reply.Text(TEXT("silver"));
	UE_LOG(LogTemp, Display, TEXT("SkyClient market %d %s %s lot=%s silver=%s"),ShopSequence,*Action,*Result,*Reply.Text(TEXT("lot")),*MarketSilver);
	if (Action!=TEXT("browse") && Action!=TEXT("inbox"))
	{
		MarketPages.Reset();
		MarketBefore.Reset();
		if (MarketWidget) bMarketReload = true;
		if (Result==TEXT("ok")) MarketMessage = Action==TEXT("claim") ? TEXT("Pi\u00e8ces jointes r\u00e9cup\u00e9r\u00e9es. Sac et solde actualis\u00e9s.") :
			Action==TEXT("post") ? TEXT("Lot publi\u00e9 pour 8 heures.") :
			Action==TEXT("buy") ? TEXT("Lot achet\u00e9. Objet envoy\u00e9 par courrier.") : TEXT("Annonce retir\u00e9e. Retour par courrier.");
		else MarketMessage = Result==TEXT("poor") ? TEXT("Solde insuffisant.") :
			Result==TEXT("full") && Action==TEXT("claim") ? TEXT("Sac plein. Lib\u00e9rez une place avant de r\u00e9essayer.") :
			Result==TEXT("full") ? TEXT("Bo\u00eete aux lettres pleine. Lib\u00e9rez de la place avant de r\u00e9essayer.") :
			Result==TEXT("unknown") ? TEXT("R\u00e9sultat incertain. V\u00e9rifiez votre courrier et votre sac.") : TEXT("Transaction refus\u00e9e. V\u00e9rifiez le lot et votre solde.");
		return;
	}
	if (Result!=TEXT("ok"))
	{
		MarketMessage = Result==TEXT("distant") ? TEXT("Approchez-vous du comptoir d\u2019Alder.") : TEXT("Service indisponible sur ce serveur.");
		return;
	}
	if (!MarketWidget) return;
	auto Read = [&](const TCHAR* Field,bool Selling,TArray<FMarketRow>& Dest)
	{
		const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
		if (!Reply.Body->TryGetArrayField(Field,Records)) return false;
		for (const auto& Value : *Records)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FMarketRow Row;
			if (!Value->TryGetObject(Object) || !Object->IsValid()) return false;
			const auto& O = **Object;
			if (!Selling && MarketTab==2)
			{
				if (!O.TryGetStringField(TEXT("name"),Row.Name) || !O.TryGetStringField(TEXT("mail"),Row.Lot) ||
					!O.TryGetStringField(TEXT("amount"),Row.Amount) || !O.TryGetNumberField(TEXT("quantity"),Row.Count)) return false;
				Dest.Add(MoveTemp(Row));
				continue;
			}
			if (!O.TryGetStringField(TEXT("name"),Row.Name) || !O.TryGetStringField(Selling ? TEXT("id") : TEXT("item"),Row.Item) ||
				!O.TryGetStringField(TEXT("template"),Row.TemplateId) || !O.TryGetNumberField(TEXT("quantity"),Row.Count) || Row.Count<=0) return false;
			if (Selling)
			{
				bool Worn = false;
				if (!O.TryGetBoolField(TEXT("equipped"),Worn)) return false;
				if (Worn || O.HasTypedField<EJson::Number>(TEXT("slot"))) continue;
			}
			else
			{
				FString Until;
				if (!O.TryGetStringField(TEXT("lot"),Row.Lot) || !O.TryGetNumberField(TEXT("unit"),Row.Unit) ||
					Row.Unit<=0 || !O.TryGetBoolField(TEXT("mine"),Row.bMine) || !O.TryGetStringField(TEXT("expires"),Until)) return false;
				Row.Expires = FCString::Atoi64(*Until);
			}
			Dest.Add(MoveTemp(Row));
		}
		return true;
	};
	if (!Read(MarketTab==2 ? TEXT("parcels") : TEXT("listings"),false,MarketLots) || !Read(TEXT("items"),true,MarketBag) ||
		!Reply.Body->TryGetBoolField(TEXT("more"),bMarketMore)) return Fail();
	bMarketReady = true;
	if (MarketMessage.IsEmpty() && MarketTab==2) MarketMessage = TEXT("Les pi\u00e8ces jointes sont vers\u00e9es dans votre sac ou votre bourse.   [R] Actualiser");
	if (MarketMessage.IsEmpty()) MarketMessage = TEXT("Taxe de vente 2 %   \u00b7   Livraison par courrier   [Tab] Changer d\u2019onglet     [H] Fermer");
}
