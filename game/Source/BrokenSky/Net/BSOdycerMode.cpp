#include "BSOdycerMode.h"
#include "BSOdycerHUD.h"
#include "BSNetCall.h"
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
#include "DevTools/BSDevSettings.h"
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
	if (bResumeProbe && (TestDirection || !bWelcome ||
		!FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField")) ||
		FParse::Param(FCommandLine::Get(), TEXT("BSOdycerShop")))) return Fail();
	Hero = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_UO_TEST_HERO"));
	Session = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_UO_TEST_SESSION"));
	FPlatformMisc::SetEnvironmentVar(TEXT("BS_UO_TEST_SESSION"), TEXT(""));
	bHewProbe = TestDirection == 1 && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerHewProbe"));
	FParse::Value(FCommandLine::Get(), TEXT("-BSOdycerPartyProbe="), PartyProbeRole);
	bPartyProbe = PartyProbeRole == 1 || PartyProbeRole == 2;
	if (!Zone.Start(GetWorld(), TestDirection, bWelcome) || (bResumeProbe && !Zone.bLoaded)) return Fail();
	if (Session.Len() != 43 || Hero.IsEmpty() || !Hero.IsNumeric() || TestDirection < -1 || TestDirection > 1) return Fail();
	SentAt = FPlatformTime::Seconds();
	Enter();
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
	const auto Id = Reply.Text(TEXT("actor"));
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	FVector Position;
	if (!Reply.bOk || Id.IsEmpty() || (!ActorId.IsEmpty() && Id != ActorId) ||
		Reply.Int(TEXT("sequence"), -1) != Sequence || !SkyPosition(*Reply.Body, Position) ||
		!Reply.Body->TryGetArrayField(TEXT("peers"), List)) return Fail();

	TMap<FString, FVector> Snapshot;
	for (const auto& Value : *List)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FString Peer;
		FVector Point;
		if (!Value->TryGetObject(Row) || !Row->IsValid() || !(*Row)->TryGetStringField(TEXT("actor"), Peer) ||
			Peer.IsEmpty() || Peer == Id || Snapshot.Contains(Peer) || !SkyPosition(**Row, Point)) return Fail();
		Snapshot.Add(Peer, Point);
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
		PrimarySkill = Reply.Text(TEXT("primary"));
		if (!PrimarySkill.IsEmpty() && PrimarySkill != TEXT("sk_hew") && !HasWeaponView()) return Fail();
		if (TestDirection) UE_LOG(LogTemp, Display, TEXT("SkyClient primary %s"), *PrimarySkill);
		if (HasWeaponView()) bBagRefresh = true;
		bShopProbe = TestDirection == 1 && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerShopProbe"));
		if (Zone.bLoaded && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField")) &&
			((!TestDirection && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerShop"))) || bShopProbe)) ShopAction = TEXT("browse");
		Initial = Position;
		if (bResumeProbe || (TestDirection && Zone.bLoaded && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerBagProbe"))))
			bBagOpen = bBagRefresh = true;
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
	Display = Confirmed = Position;
	Peers = MoveTemp(Snapshot);
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	SnapshotAt = FPlatformTime::Seconds();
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

void ABSOdycerMode::ClearBag()
{
	BagRows.Reset();
	BagIds.Reset();
	BagWorn.Reset();
	BagConsumable.Reset();
	if (FoodOperation.IsEmpty()) FoodIntent.Reset();
	BagSilver.Reset();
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
		ShopResult = TEXT("Waiting for server...");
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
	if (TestDirection) UE_LOG(LogTemp, Display, TEXT("SkyClient shop %d %s %s"), ShopSequence, *ShopAction, *Result);
	if (ShopAction == TEXT("browse"))
	{
		ShopAction.Reset();
		if (Result == TEXT("unavailable") && !bShopProbe) return;
		const TArray<TSharedPtr<FJsonValue>>* Offers = nullptr;
		Vendor.Actor = Reply.Text(TEXT("vendor"));
		Vendor.Name = Reply.Text(TEXT("name"));
		if (Result != TEXT("ok") || Vendor.Actor.IsEmpty() || Vendor.Name.IsEmpty() ||
			!SkyPosition(*Reply.Body, Vendor.Feet) ||
			!Reply.Body->TryGetArrayField(TEXT("offers"), Offers) || Offers->Num() != 3) return Fail();
		for (const auto& Offer : *Offers)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			uint32 Price = 0;
			FString Id, Name;
			if (!Offer->TryGetObject(Row) || !Row->IsValid() ||
				!(*Row)->TryGetStringField(TEXT("offer"), Id) || Id.IsEmpty() || OfferIds.Contains(Id) ||
				!(*Row)->TryGetStringField(TEXT("name"), Name) || Name.IsEmpty() ||
				!(*Row)->TryGetNumberField(TEXT("price"), Price) || !Price) return Fail();
			OfferIds.Add(Id);
			ShopRows.Add(FString::Printf(TEXT("[%d]  %s     %u silver"), OfferIds.Num() + 1, *Name, Price));
		}
		return;
	}
	const bool bBuy = ShopAction == TEXT("buy");
	if (Reply.Text(TEXT("vendor")) != Vendor.Actor || Reply.Text(TEXT("operation")) != ShopOperation ||
		Reply.Text(bBuy ? TEXT("offer") : TEXT("item")) != ShopSelector) return Fail();
	ShopAction.Reset();
	if (Result == TEXT("ok")) ShopResult = bBuy ? TEXT("Purchased one") : TEXT("Sold one");
	else if (Result == TEXT("poor")) ShopResult = TEXT("Not enough silver");
	else if (Result == TEXT("full")) ShopResult = TEXT("Bag full");
	else if (Result == TEXT("distant")) ShopResult = TEXT("Move closer and clear the counter");
	else if (Result == TEXT("unavailable")) ShopResult = TEXT("Item unavailable");
	else if (Result == TEXT("replayed")) ShopResult = TEXT("Already traded");
	else if (Result == TEXT("stale") || Result == TEXT("conflict")) ShopResult = TEXT("Request rejected");
	else return Fail();
	ReceiveBag(Reply);
	if (bDone || !bShopProbe) return;
	if (Result != TEXT("ok")) return Fail();
	if (ShopSequence == 2)
	{
		BagCursor = BagRows.IndexOfByPredicate([](const FString& Row) { return Row.EndsWith(TEXT("Glade Cider")); });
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
		PartyResult = TEXT("No answer from the server");
		return;
	}
	if (!Reply.bOk)
	{
		PartyResult = Reply.Why == TEXT("bad_request") ? TEXT("Request rejected") :
			Reply.Why == TEXT("unavailable") ? TEXT("Party service unavailable") : Reply.Why;
		return;
	}
	if (!Reply.Body.IsValid()) return;
	const int64 Revision = Reply.Int(TEXT("revision"), -1);
	if (Revision < PartyRevision) return; // A stale snapshot never overwrites a newer one.
	PartyRevision = int32(Revision);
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
	if (!Reply.bCame)
	{
		FactionResult = TEXT("No answer from the server");
		return;
	}
	if (!Reply.bOk)
	{
		FactionResult = Reply.Why;
		return;
	}
	if (!Reply.Body.IsValid()) return;
	const FString Id = Reply.Text(TEXT("faction"));
	if (Id.IsEmpty())
	{
		FactionResult = TEXT("No faction data");
		return;
	}
	FactionId = Id;
	FactionName = Reply.Text(TEXT("name"));
	FactionStanding = int32(Reply.Int(TEXT("standing"), 0));
	FactionResult.Reset();
}

void ABSOdycerMode::RequestFood()
{
	bGearPending = bPending = true;
	ShopResult.Reset();
	BagFeedbackUntil = 0.;
	GearResult = TEXT("Waiting for server...");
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
	if (Result == TEXT("ok")) GearResult = TEXT("Meal started");
	else if (Result == TEXT("full")) GearResult = TEXT("Health is full");
	else if (Result == TEXT("fighting")) GearResult = TEXT("Wait until out of combat");
	else if (Result == TEXT("eating")) GearResult = TEXT("Already eating");
	else if (Result == TEXT("replayed")) GearResult = TEXT("Already consumed");
	else if (Result == TEXT("unavailable")) GearResult = TEXT("Cannot use this item");
	else if (Result == TEXT("stale") || Result == TEXT("conflict")) GearResult = TEXT("Request rejected");
	else return Fail();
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
	GearResult = TEXT("Waiting for server...");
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
	if (Result == TEXT("ok")) GearResult = bRemoveGear ? TEXT("Unequipped") : TEXT("Equipped");
	else if (Result == TEXT("changed")) GearResult = TEXT("Slot changed");
	else if (Result == TEXT("unavailable")) GearResult = TEXT("Cannot equip this item");
	else if (Result == TEXT("stale")) GearResult = TEXT("Request expired");
	else return Fail();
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
			if (Weak.IsValid()) Weak->ReceiveBag(Reply);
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
	bool bMainHand = false;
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
		if (bEquipped && (*Row)->TryGetNumberField(TEXT("slot"), Slot) && Slot == 13) bMainHand = true;
		Consumable.Add(Kind == 2 && PlayerMaxHP > 0);
		Rows.Add(FString::Printf(TEXT("%s%u   %s"), bEquipped ? TEXT("* ") : TEXT(""), Quantity, *Name));
	}
	// Each current ranged kit permits a single main hand. Use the admission
	// hint for the mesh and the inventory response for its equipped state.
	FName WeaponClass = NAME_None;
	if (bMainHand && HasWeaponView())
		WeaponClass = IsRuneBolt() ? TEXT("cl_mage") : IsTwinCut() ? TEXT("cl_skirmisher") : PrimarySkill == TEXT("sk_dawn_spark") ? TEXT("cl_mender") : TEXT("cl_archer");
	Zone.SetPrimaryWeapon(WeaponClass);
	if (!bBagOpen) return;
	BagRows = MoveTemp(Rows);
	BagSilver = Silver;
	BagIds = MoveTemp(Ids);
	BagWorn = MoveTemp(Worn);
	BagConsumable = MoveTemp(Consumable);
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
				BagCursor = BagRows.IndexOfByPredicate([&](const FString& Row) { return Row.EndsWith(Target); });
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

void ABSOdycerMode::ReceiveLoot(const FBSNetAnswer& Reply)
{
	if (bDone) return;
	if (!Reply.bOk || Reply.Int(TEXT("sequence")) != LootSequence ||
		Reply.Text(TEXT("target")) != LootTarget) return Fail();
	const FString Result = Reply.Text(TEXT("result"));
	if (TestDirection) UE_LOG(LogTemp, Display, TEXT("SkyClient loot %d %s actor=%s"), LootSequence, *Result, *LootTarget);
	if (Result == TEXT("ok")) HewResult = TEXT("Loot collected   /   [I] Inventory");
	else if (Result == TEXT("empty")) HewResult = TEXT("Nothing to collect");
	else
	{
		if (bHewProbe || Result.IsEmpty()) return Fail();
		HewResult = TEXT("Loot   /   ") + Result.Replace(TEXT("_"), TEXT(" "));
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
		HewResult = bDead ? FString::Printf(TEXT("Driftstone defeated   /   %s XP"), *Reply.Text(TEXT("xp"))) :
			FString::Printf(TEXT("%s   /   %lld damage"), PrimaryName(), Damage);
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
			if (!bDead) HewResult = FString::Printf(TEXT("Twin Cut   /   %s damage"), *Detail);
			if (!Interrupted.IsEmpty()) HewResult += TEXT("   /   ") + Interrupted.Replace(TEXT("_"), TEXT(" "));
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
		HewResult = Result.Replace(TEXT("_"), TEXT(" "));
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
	if ((TestDirection || bResumeProbe) && Result != TEXT("ok")) return Fail();
	if (QuestPhase == TEXT("offered") || QuestPhase == TEXT("active"))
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
	RewardSummary = FString::Printf(TEXT("%s XP    /    %s silver"),
		*Reply.Text(TEXT("xp")), *Reply.Text(TEXT("silver")));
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
	if (TestDirection && Now - Started > (bWelcome ? 320. : 65.)) return Fail();
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC || ActorId.IsEmpty()) return;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (!TestDirection) UpdateInspector(*PC, Now);
#endif
	if (BagFeedbackUntil > 0. && Now >= BagFeedbackUntil)
	{
		GearResult.Reset();
		BagFeedbackUntil = 0.;
	}
	if (BagProofUntil > 0. && Now >= BagProofUntil) return Finish();
	const bool bManual = !TestDirection && !bResumeProbe;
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
				// Invite the nearest peer; its actor key is the player id the gateway expects.
				double Best = TNumericLimits<double>::Max();
				for (const auto& Pair : Peers)
				{
					const double Distance = FVector::Dist2D(Confirmed, Pair.Value);
					if (Distance < Best) { Best = Distance; Target = Pair.Key; }
				}
				if (Target.IsEmpty()) PartyResult = TEXT("No one nearby to invite");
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
		if (PC->WasInputKeyJustPressed(EKeys::F))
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
		if (bShopOpen && (IsFallen() || FVector::Dist2D(Confirmed, Vendor.Feet) > 400.)) bShopOpen = false;
		if (PC->WasInputKeyJustPressed(EKeys::B) && !IsFallen() && !Vendor.Actor.IsEmpty() &&
			FVector::Dist2D(Confirmed, Vendor.Feet) <= 400.)
		{
			bShopOpen = !bShopOpen;
			ShopResult.Reset();
			if (bShopOpen && !bBagOpen) bBagOpen = bBagRefresh = true;
		}
		if (PC->WasInputKeyJustPressed(EKeys::I))
		{
			bShopOpen = false;
			bBagOpen = !bBagOpen;
			bBagRefresh = bBagOpen;
			ClearBag();
			BagPage = BagCursor = 0;
		}
		if (bBagOpen && !BagRows.IsEmpty() && ShopAction.IsEmpty() && !bGearPending && GearIntent.IsEmpty() && FoodIntent.IsEmpty())
		{
			int32 Step = 0;
			if (PC->WasInputKeyJustPressed(EKeys::Up)) Step = -1;
			if (PC->WasInputKeyJustPressed(EKeys::Down)) Step = 1;
			if (PC->WasInputKeyJustPressed(EKeys::PageUp)) Step = -BagPageSize;
			if (PC->WasInputKeyJustPressed(EKeys::PageDown)) Step = BagPageSize;
			if (Step) GearResult.Reset();
			BagCursor = FMath::Clamp(BagCursor + Step, 0, BagRows.Num() - 1);
			BagPage = BagCursor / BagPageSize;
			if (bShopOpen && PC->WasInputKeyJustPressed(EKeys::X))
			{
				ShopAction = TEXT("sell");
				ShopSelector = BagIds[BagCursor];
			}
			else if (bShopOpen && (PC->WasInputKeyJustPressed(EKeys::Two) ||
				PC->WasInputKeyJustPressed(EKeys::Three) || PC->WasInputKeyJustPressed(EKeys::Four)))
			{
				ShopAction = TEXT("buy");
				ShopSelector = OfferIds[PC->WasInputKeyJustPressed(EKeys::Two) ? 0 :
					PC->WasInputKeyJustPressed(EKeys::Three) ? 1 : 2];
			}
			else if (!IsFallen() && PC->WasInputKeyJustPressed(EKeys::Enter))
			{
				if (BagConsumable[BagCursor]) FoodIntent = BagIds[BagCursor];
				else
				{
					GearIntent = BagIds[BagCursor];
					bRemoveGear = BagWorn[BagCursor];
				}
			}
		}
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
				Finish();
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
				if (Target.IsEmpty()) { UE_LOG(LogTemp, Error, TEXT("SkyClient party probe no peer target")); Finish(); return; }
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
					Finish();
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
			else if (PartyProbePhase == 5 && Now >= PartyShotAt && (!FactionId.IsEmpty() || !FactionResult.IsEmpty()))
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
				Finish();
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
					Finish();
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
			else if (PartyProbePhase == 5 && Now >= PartyShotAt && (!FactionId.IsEmpty() || !FactionResult.IsEmpty()))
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
				Finish();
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
	if (!IsFallen() && Mob && !PrimarySkill.IsEmpty() && HewIntent.IsEmpty() && ((bManual && PC->WasInputKeyJustPressed(EKeys::One)) ||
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
	if (!IsFallen() && !LootTarget.IsEmpty())
	{
		const auto* Drop = LootPoints.Find(LootTarget);
		const bool bProbeInReach = bHewProbe && Drop && FVector::DistSquared(*Drop, Confirmed) <= FMath::Square(190.);
		if (bProbeInReach || (bManual && PC->WasInputKeyJustPressed(EKeys::F))) bPickup = true;
	}
	if (!bPending && bPickup && !LootTarget.IsEmpty()) RequestLoot();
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
	if (IsFallen() || (TestDirection == -1 && bWelcome && Zone.bLoaded && !bPeerStarted)) X = Z = 0;
	if (bWelcome && !IsFallen())
	{
		const FVector Delta = QuestPoint - Confirmed;
		const bool bOffered = QuestPhase == TEXT("offered");
		const bool bActive = QuestPhase == TEXT("active");
		if (bManual)
		{
			bInteract |= PC->WasInputKeyJustPressed(EKeys::E);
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
		if (!bPending && (QuestSequence == 0 || bInteract))
		{
			bInteract = false;
			RequestQuest(bOffered ? TEXT("accept") : bActive ? TEXT("talk") : TEXT("journal"));
			return;
		}
	}
	if (!bPending && Now >= NextInput)
	{
		NextInput = Now + .08;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
		SentAt = Now;
#endif
		bPending = true;
		auto Request = MakeShared<FJsonObject>();
		Request->SetStringField(TEXT("session"), Session);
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
	Display = Confirmed + (Display + Advance - Confirmed).GetClampedToMaxSize(42.);
	if (Zone.bLoaded && !Zone.UpdateView(GetWorld(), Display, Peers, DeltaSeconds)) return Fail();
	if (Zone.bLoaded)
		for (int32 Index = 0; Index < 2; ++Index)
			Zone.SyncContact(GetWorld(), Index, Contacts[Index].Actor, Contacts[Index].Feet);
	Zone.SyncContact(GetWorld(), 2, Vendor.Actor, Vendor.Feet);
	RenderPlayers();
}

#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
void ABSOdycerMode::CloseInspector()
{
	if (Inspector && GetWorld() && GetWorld()->GetGameViewport())
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(Inspector.ToSharedRef());
	InspectorBody.Reset();
	Inspector.Reset();
}

void ABSOdycerMode::UpdateInspector(APlayerController& PC, double Now)
{
	const UBSDevSettings* Settings = UBSDevSettings::Get();
	const bool bToggle = PC.WasInputKeyJustPressed(Settings->OpenKey);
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
			.Visibility(EVisibility::HitTestInvisible)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(18.f)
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
		const double DesiredYaw = Blend > 0. ? ShotDirection.Rotation().Yaw : -90.;
		ViewYaw = FMath::RInterpTo(FRotator(0., ViewYaw, 0.), FRotator(0., DesiredYaw, 0.),
			World->GetDeltaSeconds(), 14.f).Yaw;
		const FVector Forward = FRotator(0., ViewYaw, 0.).Vector();
		const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
		const FVector Desired = Focus - Forward * FMath::Lerp(490., 395., Blend)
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
	Finish();
}

void ABSOdycerMode::Finish()
{
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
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
	Zone.ClearView();
	bDone = true;
	if (!Session.IsEmpty())
	{
		auto Request = MakeShared<FJsonObject>();
		Request->SetStringField(TEXT("session"), Session);
		Session.Reset();
		FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/logout"), Request, [](const FBSNetAnswer&) {});
	}
	if (TestDirection || bResumeProbe || bPartyProbe) FPlatformMisc::RequestExit(false, TEXT("SkyClient probe ended"));
}

void ABSOdycerMode::EndPlay(const EEndPlayReason::Type Reason)
{
	if (!bDone) Finish();
	Super::EndPlay(Reason);
}
