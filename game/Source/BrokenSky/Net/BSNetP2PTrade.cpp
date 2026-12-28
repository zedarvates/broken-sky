#include "BSNetP2PTrade.h"
#include "BSGameState.h"
#include "BSOdycerIsolation.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSHeroPawn.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSNet.h"
#include "BSNetRealm.h"
#include "BSNetRequests.h"
#include "BrokenSky.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"

namespace
{
	const FName KindInvite(TEXT("p2p.invite"));
	const FName KindAccept(TEXT("p2p.accept"));
	const FName KindDecline(TEXT("p2p.decline"));
	const FName KindOffer(TEXT("p2p.offer"));
	const FName KindSilver(TEXT("p2p.silver"));
	const FName KindLock(TEXT("p2p.lock"));
	const FName KindConfirm(TEXT("p2p.confirm"));
	const FName KindCancel(TEXT("p2p.cancel"));

	const FName NoticeInvited(TEXT("p2p.invited"));
	const FName NoticeState(TEXT("p2p.state"));
	const FName NoticeRefused(TEXT("p2p.refused"));
	const FName NoticeDone(TEXT("p2p.done"));
	const FName NoticeCancelled(TEXT("p2p.cancelled"));

	FString HeroNameOf(const APlayerController* PC)
	{
		const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
		return Pawn ? IBSHeroPawn::NameOf(Pawn) : FString();
	}

	UBSInventoryComponent* InventoryOf(const APlayerController* PC)
	{
		const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
		return Pawn ? UBSItemSubsystem::GetInventoryOf(Pawn) : nullptr;
	}

	bool IsAliveHero(const APlayerController* PC)
	{
		const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
		if (!Pawn)
		{
			return false;
		}
		const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Pawn);
		return Combat && !Combat->IsDead();
	}

#if !BS_PUBLIC_BUILD
	FAutoConsoleCommandWithWorldAndArgs CmdP2PTrade(
		TEXT("BSP2PTrade"),
		TEXT("P2P trade command: invite <name> | accept | decline | offer <slot> <count> [itemId] | silver <amount> | lock | confirm | cancel | status"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			UBSP2PTradeSubsystem* Trade = UBSP2PTradeSubsystem::Get(World);
			if (!Trade || Args.Num() == 0)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("BSP2PTrade: missing subsystem or verb"));
				return;
			}
			const FString Verb = Args[0].ToLower();
			if (Verb == TEXT("invite") && Args.Num() >= 2)
			{
				Trade->SendInvite(Args[1]);
			}
			else if (Verb == TEXT("accept"))
			{
				Trade->SendAccept();
			}
			else if (Verb == TEXT("decline"))
			{
				Trade->SendDecline();
			}
			else if (Verb == TEXT("offer") && Args.Num() >= 3)
			{
				const int32 Slot = FCString::Atoi(*Args[1]);
				const int32 Count = FCString::Atoi(*Args[2]);
				FName Expected = Args.Num() >= 4 ? FName(*Args[3]) : NAME_None;
				if (Expected.IsNone() && Count > 0)
				{
					const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
					const UBSInventoryComponent* Bag = InventoryOf(PC);
					if (Bag && Bag->ReadSlots().IsValidIndex(Slot))
					{
						Expected = Bag->ReadSlots()[Slot].ItemId;
					}
				}
				Trade->SendOffer(Slot, Count, Expected);
			}
			else if (Verb == TEXT("silver") && Args.Num() >= 2)
			{
				Trade->SendSilver(FCString::Atoi(*Args[1]));
			}
			else if (Verb == TEXT("lock"))
			{
				Trade->SendLock();
			}
			else if (Verb == TEXT("confirm"))
			{
				Trade->SendConfirm();
			}
			else if (Verb == TEXT("cancel"))
			{
				Trade->SendCancel();
			}
			else if (Verb == TEXT("status"))
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSP2PTrade: %s"), *Trade->DescribeState());
			}
			else
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("BSP2PTrade: unknown command '%s'"), *Args[0]);
			}
		}));

	FAutoConsoleCommandWithWorldAndArgs CmdP2PTradeExpect(
		TEXT("BSP2PTradeExpect"),
		TEXT("BSP2PTradeExpect <active|invite|completed|own_silver|other_silver|locked|refusal> <expected>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const UBSP2PTradeSubsystem* Trade = UBSP2PTradeSubsystem::Get(World);
			if (!Trade || Args.Num() < 2)
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSP2PTradeExpect: invalid arguments"));
				return;
			}
			const FBSP2PTradeView& V = Trade->GetClientView();
			const FString Key = Args[0].ToLower();
			const FString Want = Args[1];
			FString Actual;
			if (Key == TEXT("active")) { Actual = V.bActive ? TEXT("1") : TEXT("0"); }
			else if (Key == TEXT("invite")) { Actual = V.bHasInvite ? TEXT("1") : TEXT("0"); }
			else if (Key == TEXT("completed")) { Actual = FString::FromInt(V.CompletedCount); }
			else if (Key == TEXT("own_silver")) { Actual = FString::FromInt(V.OwnSilver); }
			else if (Key == TEXT("other_silver")) { Actual = FString::FromInt(V.OtherSilver); }
			else if (Key == TEXT("locked")) { Actual = (V.bOwnLocked && V.bOtherLocked) ? TEXT("1") : TEXT("0"); }
			else if (Key == TEXT("refusal")) { Actual = V.LastRefusal; }
			else { Actual = TEXT("unknown_key"); }

			const bool bOk = Actual.Equals(Want, ESearchCase::IgnoreCase);
			if (bOk)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSP2PTradeExpect %s=%s: yes (%s)"), *Key, *Want, *Trade->DescribeState());
			}
			else
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSP2PTradeExpect %s=%s: NO, got %s (%s)"), *Key, *Want, *Actual, *Trade->DescribeState());
			}
		}));
#endif
}

UBSP2PTradeSubsystem* UBSP2PTradeSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSP2PTradeSubsystem>() : nullptr;
}

bool UBSP2PTradeSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return !BSIsOdycerClient() && Super::ShouldCreateSubsystem(Outer);
}

void UBSP2PTradeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	EffectiveReachCm = TradeReachCm;
	EffectiveBreakCm = TradeBreakCm;
	EffectiveTimeoutSeconds = TradeTimeoutSeconds;
	bAddonConfigured = false;

	const FString Raw = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_P2P_TRADE_ADDON")).TrimStartAndEnd();
	if (!Raw.IsEmpty())
	{
		TArray<FString> Parts;
		Raw.ParseIntoArray(Parts, TEXT(":"), false);
		if (Parts.Num() == 3 && Parts[0] == TEXT("1") && Parts[1].IsNumeric() && Parts[2].IsNumeric())
		{
			const int32 DistM = FCString::Atoi(*Parts[1]);
			const int32 TimeoutSec = FCString::Atoi(*Parts[2]);
			if (DistM >= 2 && DistM <= 20 && TimeoutSec >= 10 && TimeoutSec <= 300)
			{
				EffectiveReachCm = static_cast<float>(DistM) * 100.f;
				EffectiveBreakCm = EffectiveReachCm + 200.f;
				EffectiveTimeoutSeconds = static_cast<double>(TimeoutSec);
				bAddonConfigured = true;
				UE_LOG(LogBrokenSky, Display, TEXT("P2P trade addon: reach=%dm timeout=%ds"), DistM, TimeoutSec);
			}
		}
	}
	RegisterOnce();
}

void UBSP2PTradeSubsystem::SetRealmTrade(bool bEnabled, int32 Meters, int32 Seconds)
{
	check(GetWorld()->GetNetMode() == NM_DedicatedServer && CanChangeRealmTrade());
	EffectiveReachCm = bEnabled ? Meters * 100.f : TradeReachCm;
	EffectiveBreakCm = bEnabled ? EffectiveReachCm + 200.f : TradeBreakCm;
	EffectiveTimeoutSeconds = bEnabled ? Seconds : TradeTimeoutSeconds;
	bAddonConfigured = bEnabled;
}

void UBSP2PTradeSubsystem::Deinitialize()
{
	Invites.Reset();
	Sessions.Reset();
	Super::Deinitialize();
}

TStatId UBSP2PTradeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSP2PTradeSubsystem, STATGROUP_Tickables);
}

UBSP2PTradeSubsystem::FSide* UBSP2PTradeSubsystem::FSession::FindSide(const APlayerController* PC)
{
	if (!PC)
	{
		return nullptr;
	}
	if (A.Controller.Get() == PC) { return &A; }
	if (B.Controller.Get() == PC) { return &B; }
	return nullptr;
}

UBSP2PTradeSubsystem::FSide* UBSP2PTradeSubsystem::FSession::OtherSide(const APlayerController* PC)
{
	if (!PC)
	{
		return nullptr;
	}
	if (A.Controller.Get() == PC) { return &B; }
	if (B.Controller.Get() == PC) { return &A; }
	return nullptr;
}

void UBSP2PTradeSubsystem::RegisterOnce()
{
	static bool bRegistered = false;
	if (bRegistered)
	{
		return;
	}
	bRegistered = true;

	FBSNetRequests::Handle(TEXT("market.request"), [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (auto* Self = Get(From)) Self->HandleMarket(From, Hero, Args);
	});
	FBSNetRequests::HandleNotice(TEXT("market.page"), [](UWorld* World, const FBSNetArgs& Args)
	{
		auto* Self = Get(World);
		if (!Self) return;
		if (Args.Int(0))
		{
			Self->Listings.Reset();
			Self->MarketStatus = Args.Text;
		}
		for (int32 I = 0; I < Args.Names.Num(); ++I)
		{
			const int32 N = 1 + I * 5;
			FBSMarketLot Lot;
			Lot.Id = Args.Int(N);
			Lot.Stack = { INDEX_NONE, Args.Name(I), Args.Int(N+1) };
			Lot.Unit = Args.Int(N+2);
			Lot.End = FPlatformTime::Seconds() + Args.Int(N+3);
			Lot.bMine = Args.Int(N+4) != 0;
			if (Lot.Id > 0) Self->Listings.Add(Lot);
			else
			{
				Self->Receipts.Insert(Lot, 0);
				if (Self->Receipts.Num() > 50) Self->Receipts.Pop();
			}
		}
	});
	FBSNetRequests::Handle(KindInvite, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSP2PTradeSubsystem* Self = Get(From)) { Self->HandleInvite(From, Hero, Args); }
	});
	FBSNetRequests::Handle(KindAccept, [](APlayerController* From, APawn* Hero, const FBSNetArgs&)
	{
		if (UBSP2PTradeSubsystem* Self = Get(From)) { Self->HandleAccept(From, Hero); }
	});
	FBSNetRequests::Handle(KindDecline, [](APlayerController* From, APawn* Hero, const FBSNetArgs&)
	{
		if (UBSP2PTradeSubsystem* Self = Get(From)) { Self->HandleDecline(From, Hero); }
	});
	FBSNetRequests::Handle(KindOffer, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSP2PTradeSubsystem* Self = Get(From)) { Self->HandleOffer(From, Hero, Args); }
	});
	FBSNetRequests::Handle(KindSilver, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSP2PTradeSubsystem* Self = Get(From)) { Self->HandleSilver(From, Hero, Args); }
	});
	FBSNetRequests::Handle(KindLock, [](APlayerController* From, APawn* Hero, const FBSNetArgs&)
	{
		if (UBSP2PTradeSubsystem* Self = Get(From)) { Self->HandleLock(From, Hero); }
	});
	FBSNetRequests::Handle(KindConfirm, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSP2PTradeSubsystem* Self = Get(From)) { Self->HandleConfirm(From, Hero, Args); }
	});
	FBSNetRequests::Handle(KindCancel, [](APlayerController* From, APawn* Hero, const FBSNetArgs&)
	{
		if (UBSP2PTradeSubsystem* Self = Get(From)) { Self->HandleCancel(From, Hero); }
	});

	FBSNetRequests::HandleNotice(NoticeInvited, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSP2PTradeSubsystem* Self = Get(World)) { Self->OnClientInvited(Args); }
	});
	FBSNetRequests::HandleNotice(NoticeState, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSP2PTradeSubsystem* Self = Get(World)) { Self->OnClientState(Args); }
	});
	FBSNetRequests::HandleNotice(NoticeRefused, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSP2PTradeSubsystem* Self = Get(World)) { Self->OnClientRefused(Args); }
	});
	FBSNetRequests::HandleNotice(NoticeDone, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSP2PTradeSubsystem* Self = Get(World)) { Self->OnClientDone(Args); }
	});
	FBSNetRequests::HandleNotice(NoticeCancelled, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSP2PTradeSubsystem* Self = Get(World)) { Self->OnClientCancelled(Args); }
	});
}

void UBSP2PTradeSubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World || !FBSNet::IsDedicatedServer(World))
	{
		return;
	}
	const double Now = World->GetTimeSeconds();

	for (int32 Index = Invites.Num() - 1; Index >= 0; --Index)
	{
		const FInvite& Inv = Invites[Index];
		if (!Inv.From.IsValid() || !Inv.To.IsValid() || Now >= Inv.ExpiresAt)
		{
			if (Inv.From.IsValid()) { NotifyRefused(Inv.From.Get(), TEXT("invite_expired")); }
			if (Inv.To.IsValid()) { FBSNetRequests::Notify(Inv.To.Get(), NoticeCancelled, FBSNetArgs().SetText(TEXT("invite_expired"))); }
			Invites.RemoveAtSwap(Index);
		}
	}

	for (int32 Index = Sessions.Num() - 1; Index >= 0; --Index)
	{
		const FSession& Session = Sessions[Index];
		if (Session.bCommitting) continue;
		FString Why;
		if (!AreBothValidAndNear(Session.A.Controller.Get(), Session.B.Controller.Get(), EffectiveBreakCm, Why))
		{
			CancelSession(Index, *Why);
		}
		else if (Now - Session.LastActivityAt > EffectiveTimeoutSeconds)
		{
			CancelSession(Index, TEXT("timeout"));
		}
	}
}

bool UBSP2PTradeSubsystem::IsTradableItem(const UBSInventoryComponent& Bag, FName ItemId)
{
	FBSItemSpec Spec;
	if (ItemId.IsNone() || !Bag.GetItemSpec(ItemId, Spec))
	{
		return false;
	}
	if (Spec.EquipSlot != EBSEquipSlot::None)
	{
		if (auto* GS = Bag.GetWorld()->GetGameState<ABSGameState>())
			if (GS->BoundEquipment(Cast<APawn>(Bag.GetOwner()), ItemId, false)) return false;
	}
	if (Spec.bKept)
	{
		return false;
	}
	static const FName KindQuest(TEXT("quest"));
	static const FName KindEmblem(TEXT("emblem"));
	static const FName KindMountCall(TEXT("mount_call"));
	static const FName KindGlider(TEXT("glider"));
	return Spec.Kind != KindQuest && Spec.Kind != KindEmblem && Spec.Kind != KindMountCall && Spec.Kind != KindGlider;
}

bool UBSP2PTradeSubsystem::ValidateSideAssets(const APlayerController* PC, const FSide& Side, FString& OutWhy)
{
	const UBSInventoryComponent* Bag = InventoryOf(PC);
	if (!Bag)
	{
		OutWhy = TEXT("no_bag");
		return false;
	}
	if (Side.Silver < 0 || !Bag->CanAfford(Side.Silver))
	{
		OutWhy = TEXT("no_silver");
		return false;
	}
	const TArray<FBSBagSlot>& Slots = Bag->ReadSlots();
	TSet<int32> SeenSlots;
	for (const FBSP2POfferSlot& Offer : Side.Offers)
	{
		if (Offer.Count <= 0 || !Slots.IsValidIndex(Offer.BagSlot) || SeenSlots.Contains(Offer.BagSlot))
		{
			OutWhy = TEXT("invalid_slot");
			return false;
		}
		SeenSlots.Add(Offer.BagSlot);
		const FBSBagSlot& Held = Slots[Offer.BagSlot];
		if (Held.ItemId.IsNone() || Held.ItemId != Offer.ItemId || Held.Count < Offer.Count)
		{
			OutWhy = TEXT("slot_changed");
			return false;
		}
		if (!IsTradableItem(*Bag, Offer.ItemId))
		{
			OutWhy = TEXT("not_tradable");
			return false;
		}
	}
	return true;
}

bool UBSP2PTradeSubsystem::PlanTransfer(TArray<FBSBagSlot>& Sim, TArray<int32>& Destinations, const UBSInventoryComponent& Receiver, const TArray<FBSP2POfferSlot>& Incoming, const TArray<FBSP2POfferSlot>& Outgoing)
{
	// Build exactly the arrays that will be installed. No callbacks or deliveries between the two sides.
	Sim = Receiver.ReadSlots();
	for (const FBSP2POfferSlot& Out : Outgoing)
	{
		if (Sim.IsValidIndex(Out.BagSlot) && Sim[Out.BagSlot].ItemId == Out.ItemId && Sim[Out.BagSlot].Count >= Out.Count)
		{
			Sim[Out.BagSlot].Count -= Out.Count;
			if (Sim[Out.BagSlot].Count <= 0)
			{
				Sim[Out.BagSlot] = FBSBagSlot();
			}
		}
	}
	for (const FBSP2POfferSlot& In : Incoming)
	{
		FBSItemSpec Spec;
		if (!Receiver.GetItemSpec(In.ItemId, Spec))
		{
			return false;
		}
		const int32 MaxStack = FMath::Max(Spec.MaxStack, 1);
		int32 Left = In.Count;
		int32& First = Destinations.Add_GetRef(INDEX_NONE);
		for (FBSBagSlot& Slot : Sim)
		{
			if (Left <= 0) { break; }
			if (Slot.ItemId == In.ItemId && Slot.Count < MaxStack)
			{
				if (First == INDEX_NONE) First = int32(&Slot - Sim.GetData());
				const int32 Add = FMath::Min(Left, MaxStack - Slot.Count);
				Slot.Count += Add;
				Left -= Add;
			}
		}
		for (FBSBagSlot& Slot : Sim)
		{
			if (Left <= 0) { break; }
			if (Slot.ItemId.IsNone() || Slot.Count <= 0)
			{
				if (First == INDEX_NONE) First = int32(&Slot - Sim.GetData());
				const int32 Add = FMath::Min(Left, MaxStack);
				Slot.ItemId = In.ItemId;
				Slot.Count = Add;
				Left -= Add;
			}
		}
		if (Left > 0)
		{
			return false;
		}
	}
	return true;
}

APlayerController* UBSP2PTradeSubsystem::FindHeroByName(const FString& Name) const
{
	UWorld* World = GetWorld();
	if (!World || Name.IsEmpty())
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && HeroNameOf(PC).Equals(Name, ESearchCase::IgnoreCase))
		{
			return PC;
		}
	}
	return nullptr;
}

UBSP2PTradeSubsystem::FSession* UBSP2PTradeSubsystem::FindSession(const APlayerController* PC)
{
	for (FSession& Session : Sessions)
	{
		if (Session.FindSide(PC))
		{
			return &Session;
		}
	}
	return nullptr;
}

bool UBSP2PTradeSubsystem::AreBothValidAndNear(const APlayerController* A, const APlayerController* B, float MaxDistCm, FString& OutWhy) const
{
	if (!A || !B || !A->GetPawn() || !B->GetPawn())
	{
		OutWhy = TEXT("disconnected");
		return false;
	}
	if (!IsAliveHero(A) || !IsAliveHero(B))
	{
		OutWhy = TEXT("dead");
		return false;
	}
	if (FVector::DistSquared(A->GetPawn()->GetActorLocation(), B->GetPawn()->GetActorLocation()) > FMath::Square(MaxDistCm))
	{
		OutWhy = TEXT("too_far");
		return false;
	}
	return true;
}

void UBSP2PTradeSubsystem::NotifyRefused(APlayerController* PC, const TCHAR* Code) const
{
	if (PC)
	{
		FBSNetRequests::Notify(PC, NoticeRefused, FBSNetArgs().SetText(Code));
	}
}

void UBSP2PTradeSubsystem::NotifySessionState(const FSession& Session) const
{
	auto SendTo = [&](const FSide& Self, const FSide& Other)
	{
		if (!Self.Controller.IsValid())
		{
			return;
		}
		FBSNetArgs Args;
		Args.AddInt(Session.Id)
			.AddInt(Session.Revision)
			.AddInt(Self.Silver)
			.AddInt(Other.Silver)
			.AddInt(Self.bLocked ? 1 : 0)
			.AddInt(Other.bLocked ? 1 : 0)
			.AddInt(Self.bConfirmed ? 1 : 0)
			.AddInt(Other.bConfirmed ? 1 : 0)
			.AddInt(Self.Offers.Num())
			.AddInt(Other.Offers.Num());

		// Pack offered item IDs in Args.Names (max 6 + 6 = 12 <= MostNames 16) and bagSlot:count pairs in Args.Text.
		auto PackMeta = [&Args](const TArray<FBSP2POfferSlot>& Offers)
		{
			FString Out;
			for (int32 Index = 0; Index < Offers.Num(); ++Index)
			{
				Args.AddName(Offers[Index].ItemId);
				if (Index > 0)
				{
					Out += TEXT(",");
				}
				Out += FString::Printf(TEXT("%d:%d"), Offers[Index].BagSlot, Offers[Index].Count);
			}
			return Out;
		};
		const FString OwnMeta = PackMeta(Self.Offers);
		const FString OtherMeta = PackMeta(Other.Offers);
		Args.SetText(FString::Printf(TEXT("%s\t%s\t%s"), *HeroNameOf(Other.Controller.Get()), *OwnMeta, *OtherMeta));
		FBSNetRequests::Notify(Self.Controller.Get(), NoticeState, Args);
	};
	SendTo(Session.A, Session.B);
	SendTo(Session.B, Session.A);
}

void UBSP2PTradeSubsystem::CancelSession(int32 SessionIndex, const TCHAR* Reason)
{
	if (!Sessions.IsValidIndex(SessionIndex))
	{
		return;
	}
	const FSession Session = Sessions[SessionIndex];
	Sessions.RemoveAtSwap(SessionIndex);
	if (Session.Purchase.Id)
	{
		MarketReply(Session.A.Controller.Get(), Reason);
		MarketReply(Session.B.Controller.Get(), Reason);
		return;
	}
	const FBSNetArgs Args = FBSNetArgs().AddInt(Session.Id).SetText(Reason);
	if (Session.A.Controller.IsValid()) { FBSNetRequests::Notify(Session.A.Controller.Get(), NoticeCancelled, Args); }
	if (Session.B.Controller.IsValid()) { FBSNetRequests::Notify(Session.B.Controller.Get(), NoticeCancelled, Args); }
	UE_LOG(LogBrokenSky, Display, TEXT("P2PTrade: trade %d cancelled (%s)"), Session.Id, Reason);
}

void UBSP2PTradeSubsystem::CommitSession(int32 SessionIndex)
{
	if (!Sessions.IsValidIndex(SessionIndex))
	{
		return;
	}
	const FSession Session = Sessions[SessionIndex];
	APlayerController* PCA = Session.A.Controller.Get();
	APlayerController* PCB = Session.B.Controller.Get();

	FString Why;
	// A market seller already agreed to these exact terms on posting.
	const bool bEligible = Session.Purchase.Id ? (IsAliveHero(PCA) && IsAliveHero(PCB))
		: AreBothValidAndNear(PCA, PCB, EffectiveReachCm, Why);
	if (!bEligible ||
		!ValidateSideAssets(PCA, Session.A, Why) ||
		!ValidateSideAssets(PCB, Session.B, Why))
	{
		CancelSession(SessionIndex, *Why);
		return;
	}

	UBSInventoryComponent* BagA = InventoryOf(PCA);
	UBSInventoryComponent* BagB = InventoryOf(PCB);
	if (!BagA || !BagB)
	{
		CancelSession(SessionIndex, TEXT("no_bag"));
		return;
	}
	const int32 Rate = Session.Purchase.Id ? Session.Purchase.SaleTax : Session.AcceptedTax;
	const auto Received = [Rate](int32 Gross) { return int64(Gross) * (100 - Rate) / 100; };
	const int64 NetA = int64(BagA->GetMoney()) - Session.A.Silver + Received(Session.B.Silver);
	const int64 NetB = int64(BagB->GetMoney()) - Session.B.Silver + Received(Session.A.Silver);
	if (BagA == BagB || !ABSGameState::PurseAllows(this, BagA->GetMoney(), NetA)
		|| !ABSGameState::PurseAllows(this, BagB->GetMoney(), NetB))
	{
		CancelSession(SessionIndex, TEXT("invalid_balance"));
		return;
	}
	TArray<FBSBagSlot> SlotsA, SlotsB;
	TArray<int32> DestA, DestB;
	if (!PlanTransfer(SlotsA, DestA, *BagA, Session.B.Offers, Session.A.Offers) ||
		!PlanTransfer(SlotsB, DestB, *BagB, Session.A.Offers, Session.B.Offers))
	{
		if (Session.Purchase.Id)
		{
			CancelSession(SessionIndex, TEXT("bag_full"));
			return;
		}
		NotifyRefused(PCA, TEXT("bag_full"));
		NotifyRefused(PCB, TEXT("bag_full"));
		// Unlock and unconfirm both so they can adjust items or free space.
		Sessions[SessionIndex].A.bLocked = false;
		Sessions[SessionIndex].A.bConfirmed = false;
		Sessions[SessionIndex].B.bLocked = false;
		Sessions[SessionIndex].B.bConfirmed = false;
		++Sessions[SessionIndex].Revision;
		NotifySessionState(Sessions[SessionIndex]);
		return;
	}

	int32 MoneyA = int32(NetA), MoneyB = int32(NetB);
	auto SwapBags = [&]()
	{
		Swap(BagA->Slots, SlotsA);
		Swap(BagB->Slots, SlotsB);
		Swap(BagA->Money, MoneyA);
		Swap(BagB->Money, MoneyB);
	};
	Sessions[SessionIndex].bCommitting = true;
	SwapBags();
	UBSNetRealm* Realm = UBSNetRealm::Get(this);
	if (Realm && !Realm->SaveTrade(PCA, PCB, [Weak = TWeakObjectPtr<UBSP2PTradeSubsystem>(this), Id = Session.Id](bool bSaved)
	{
		if (Weak.IsValid()) Weak->FinishTrade(Id, bSaved);
	}))
	{
		// A previous save is unsettled, or one of the records could not be gathered.
		SwapBags();
		CancelSession(SessionIndex, TEXT("save_busy"));
		return;
	}

	auto Publish = [](UBSInventoryComponent* Bag, int32 Before, const FSide& Own, const FSide& Other, const TArray<int32>& Dest)
	{
		if (Bag->Money != Before) Bag->OnMoneyChanged.Broadcast(Bag->Money, Bag->Money - Before);
		for (const auto& Offer : Own.Offers) Bag->OnItemRemoved.Broadcast(Offer.ItemId, Offer.Count);
		for (int32 I = 0; I < Other.Offers.Num(); ++I)
		{
			const auto& Offer = Other.Offers[I];
			Bag->OnItemAdded.Broadcast(Offer.ItemId, Offer.Count, Dest[I], EBSItemWhy::Other);
		}
		Bag->DeliverWaiting();
		Bag->Changed(TEXT("p2p transfer"));
	};
	Publish(BagA, MoneyA, Session.A, Session.B, DestA);
	Publish(BagB, MoneyB, Session.B, Session.A, DestB);
	if (!Realm) FinishTrade(Session.Id, true); // Dedicated server without persistent accounts.
}

void UBSP2PTradeSubsystem::FinishTrade(int32 Id, bool bSaved)
{
	const int32 Index = Sessions.IndexOfByPredicate([Id](const FSession& S) { return S.Id == Id && S.bCommitting; });
	if (Index == INDEX_NONE) return;
	if (!bSaved)
	{
		CancelSession(Index, TEXT("save_refused"));
		return;
	}
	const FSession Session = Sessions[Index];
	Sessions.RemoveAtSwap(Index);
	if (Session.Purchase.Id)
	{
		MarketReply(Session.A.Controller.Get(), TEXT("sold"), &Session.Purchase);
		MarketReply(Session.B.Controller.Get(), TEXT("bought"), &Session.Purchase);
		return;
	}
	const FBSNetArgs DoneArgs = FBSNetArgs().AddInt(Id);
	if (Session.A.Controller.IsValid()) FBSNetRequests::Notify(Session.A.Controller.Get(), NoticeDone, DoneArgs);
	if (Session.B.Controller.IsValid()) FBSNetRequests::Notify(Session.B.Controller.Get(), NoticeDone, DoneArgs);
	UE_LOG(LogBrokenSky, Display, TEXT("P2PTrade: trade %d committed"), Id);
}

void UBSP2PTradeSubsystem::HandleInvite(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	if (From && !ABSGameState::Rule(this, TEXT("trade"), 1)) return NotifyRefused(From, TEXT("trade_disabled"));
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	if (FindSession(From))
	{
		NotifyRefused(From, TEXT("already_trading"));
		return;
	}
	APlayerController* Target = nullptr;
	if (AActor* Actor = Args.Actor(0))
	{
		if (APawn* TargetPawn = Cast<APawn>(Actor))
		{
			Target = Cast<APlayerController>(TargetPawn->GetController());
		}
	}
	if (!Target && !Args.Text.IsEmpty())
	{
		Target = FindHeroByName(Args.Text);
	}
	if (!Target || Target == From)
	{
		NotifyRefused(From, TEXT("invalid_target"));
		return;
	}
	if (FindSession(Target))
	{
		NotifyRefused(From, TEXT("target_busy"));
		return;
	}
	FString Why;
	if (!AreBothValidAndNear(From, Target, EffectiveReachCm, Why))
	{
		NotifyRefused(From, *Why);
		return;
	}
	for (const FInvite& Existing : Invites)
	{
		if (Existing.From.Get() == From || Existing.To.Get() == Target ||
			Existing.From.Get() == Target || Existing.To.Get() == From)
		{
			NotifyRefused(From, TEXT("invite_pending"));
			return;
		}
	}
	FInvite& Inv = Invites.AddDefaulted_GetRef();
	Inv.From = From;
	Inv.To = Target;
	Inv.ExpiresAt = GetWorld()->GetTimeSeconds() + InviteTimeoutSeconds;
	FBSNetRequests::Notify(Target, NoticeInvited, FBSNetArgs().SetText(HeroNameOf(From)));
	UE_LOG(LogBrokenSky, Display, TEXT("P2PTrade: %s invited %s to trade"), *HeroNameOf(From), *HeroNameOf(Target));
}

void UBSP2PTradeSubsystem::HandleAccept(APlayerController* From, APawn* Hero)
{
	if (From && !ABSGameState::Rule(this, TEXT("trade"), 1)) return NotifyRefused(From, TEXT("trade_disabled"));
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	const int32 Found = Invites.IndexOfByPredicate([From](const FInvite& Inv) { return Inv.To.Get() == From; });
	if (Found == INDEX_NONE)
	{
		NotifyRefused(From, TEXT("no_invite"));
		return;
	}
	APlayerController* Inviter = Invites[Found].From.Get();
	Invites.RemoveAtSwap(Found);

	FString Why;
	if (!AreBothValidAndNear(Inviter, From, EffectiveReachCm, Why))
	{
		NotifyRefused(From, *Why);
		if (Inviter) { NotifyRefused(Inviter, *Why); }
		return;
	}
	if (FindSession(Inviter) || FindSession(From))
	{
		NotifyRefused(From, TEXT("already_trading"));
		return;
	}

	FSession& Session = Sessions.AddDefaulted_GetRef();
	Session.AcceptedTax = ABSGameState::Rule(this, TEXT("trade_tax"), 0);
	Session.Id = NextTradeId++;
	Session.Revision = 1;
	Session.LastActivityAt = GetWorld()->GetTimeSeconds();
	Session.A.Controller = Inviter;
	Session.B.Controller = From;
	NotifySessionState(Session);
	UE_LOG(LogBrokenSky, Display, TEXT("P2PTrade: trade %d opened between %s and %s"), Session.Id, *HeroNameOf(Inviter), *HeroNameOf(From));
}

void UBSP2PTradeSubsystem::HandleDecline(APlayerController* From, APawn* Hero)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	const int32 Found = Invites.IndexOfByPredicate([From](const FInvite& Inv) { return Inv.To.Get() == From; });
	if (Found == INDEX_NONE)
	{
		return;
	}
	APlayerController* Inviter = Invites[Found].From.Get();
	Invites.RemoveAtSwap(Found);
	if (Inviter)
	{
		NotifyRefused(Inviter, TEXT("declined"));
	}
	FBSNetRequests::Notify(From, NoticeCancelled, FBSNetArgs().SetText(TEXT("declined")));
}

void UBSP2PTradeSubsystem::HandleOffer(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	FSession* Session = FindSession(From);
	if (Session && Session->bCommitting) return;
	if (!Session)
	{
		NotifyRefused(From, TEXT("no_trade"));
		return;
	}
	FSide* Side = Session->FindSide(From);
	const UBSInventoryComponent* Bag = InventoryOf(From);
	if (!Side || !Bag)
	{
		NotifyRefused(From, TEXT("no_bag"));
		return;
	}
	const int32 BagSlot = Args.Int(0, INDEX_NONE);
	const int32 Count = Args.Int(1, 0);
	const FName ExpectedId = Args.Name(0);

	if (Count <= 0)
	{
		Side->Offers.RemoveAll([BagSlot](const FBSP2POfferSlot& Entry) { return Entry.BagSlot == BagSlot; });
	}
	else
	{
		const TArray<FBSBagSlot>& Slots = Bag->ReadSlots();
		if (!Slots.IsValidIndex(BagSlot))
		{
			NotifyRefused(From, TEXT("invalid_slot"));
			return;
		}
		const FBSBagSlot& Held = Slots[BagSlot];
		if (Held.ItemId.IsNone() || (!ExpectedId.IsNone() && Held.ItemId != ExpectedId) || Held.Count < Count)
		{
			NotifyRefused(From, TEXT("slot_changed"));
			return;
		}
		if (!IsTradableItem(*Bag, Held.ItemId))
		{
			NotifyRefused(From, TEXT("not_tradable"));
			return;
		}
		FBSP2POfferSlot* Existing = Side->Offers.FindByPredicate([BagSlot](const FBSP2POfferSlot& Entry) { return Entry.BagSlot == BagSlot; });
		if (Existing)
		{
			Existing->ItemId = Held.ItemId;
			Existing->Count = Count;
		}
		else
		{
			if (Side->Offers.Num() >= MaxOfferSlots)
			{
				NotifyRefused(From, TEXT("offer_full"));
				return;
			}
			Side->Offers.Add({ BagSlot, Held.ItemId, Count });
		}
	}

	// Anti-scam: any offer change unlocks and unconfirms both sides and bumps Revision.
	Session->A.bLocked = false;
	Session->A.bConfirmed = false;
	Session->B.bLocked = false;
	Session->B.bConfirmed = false;
	++Session->Revision;
	Session->LastActivityAt = GetWorld()->GetTimeSeconds();
	NotifySessionState(*Session);
}

void UBSP2PTradeSubsystem::HandleSilver(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	FSession* Session = FindSession(From);
	if (Session && Session->bCommitting) return;
	if (!Session)
	{
		NotifyRefused(From, TEXT("no_trade"));
		return;
	}
	FSide* Side = Session->FindSide(From);
	const UBSInventoryComponent* Bag = InventoryOf(From);
	const int32 Silver = Args.Int(0, -1);
	if (!Side || !Bag || Silver < 0 || !Bag->CanAfford(Silver))
	{
		NotifyRefused(From, TEXT("no_silver"));
		return;
	}
	Side->Silver = Silver;
	Session->A.bLocked = false;
	Session->A.bConfirmed = false;
	Session->B.bLocked = false;
	Session->B.bConfirmed = false;
	++Session->Revision;
	Session->LastActivityAt = GetWorld()->GetTimeSeconds();
	NotifySessionState(*Session);
}

void UBSP2PTradeSubsystem::HandleLock(APlayerController* From, APawn* Hero)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	FSession* Session = FindSession(From);
	if (Session && Session->bCommitting) return;
	if (!Session)
	{
		NotifyRefused(From, TEXT("no_trade"));
		return;
	}
	FSide* Side = Session->FindSide(From);
	if (!Side)
	{
		return;
	}
	FString Why;
	if (!ValidateSideAssets(From, *Side, Why))
	{
		NotifyRefused(From, *Why);
		return;
	}
	Side->bLocked = true;
	Session->LastActivityAt = GetWorld()->GetTimeSeconds();
	NotifySessionState(*Session);
}

void UBSP2PTradeSubsystem::HandleConfirm(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	const int32 Index = Sessions.IndexOfByPredicate([From](const FSession& S) { return S.A.Controller.Get() == From || S.B.Controller.Get() == From; });
	if (Index == INDEX_NONE)
	{
		NotifyRefused(From, TEXT("no_trade"));
		return;
	}
	FSession& Session = Sessions[Index];
	if (Session.bCommitting) return;
	if (!ABSGameState::Rule(this, TEXT("trade"), 1) || Session.AcceptedTax != ABSGameState::Rule(this, TEXT("trade_tax"), 0)
		|| Session.AcceptedTax != Args.Int(1, 0))
	{
		CancelSession(Index, TEXT("trade_terms_changed"));
		return;
	}
	const int32 ClientRev = Args.Int(0, -1);
	if (ClientRev != Session.Revision)
	{
		NotifyRefused(From, TEXT("stale_revision"));
		return;
	}
	if (!Session.A.bLocked || !Session.B.bLocked)
	{
		NotifyRefused(From, TEXT("not_locked"));
		return;
	}
	FSide* Side = Session.FindSide(From);
	if (!Side)
	{
		return;
	}
	Side->bConfirmed = true;
	Session.LastActivityAt = GetWorld()->GetTimeSeconds();
	if (Session.A.bConfirmed && Session.B.bConfirmed)
	{
		CommitSession(Index);
	}
	else
	{
		NotifySessionState(Session);
	}
}

void UBSP2PTradeSubsystem::HandleCancel(APlayerController* From, APawn* Hero)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	for (int32 Index = Invites.Num() - 1; Index >= 0; --Index)
	{
		if (Invites[Index].From.Get() == From || Invites[Index].To.Get() == From)
		{
			APlayerController* Other = Invites[Index].From.Get() == From ? Invites[Index].To.Get() : Invites[Index].From.Get();
			Invites.RemoveAtSwap(Index);
			if (Other) { FBSNetRequests::Notify(Other, NoticeCancelled, FBSNetArgs().SetText(TEXT("cancelled"))); }
			FBSNetRequests::Notify(From, NoticeCancelled, FBSNetArgs().SetText(TEXT("cancelled")));
		}
	}
	const int32 Index = Sessions.IndexOfByPredicate([From](const FSession& S) { return S.A.Controller.Get() == From || S.B.Controller.Get() == From; });
	if (Index != INDEX_NONE && !Sessions[Index].bCommitting)
	{
		CancelSession(Index, TEXT("cancelled"));
	}
}

// ------------------------------------------------------------------ client API & notices

void UBSP2PTradeSubsystem::SendInvite(const FString& TargetName)
{
	FBSNetRequests::Send(GetWorld(), KindInvite, FBSNetArgs().SetText(TargetName));
}

void UBSP2PTradeSubsystem::SendAccept()
{
	FBSNetRequests::Send(GetWorld(), KindAccept, FBSNetArgs());
}

void UBSP2PTradeSubsystem::SendDecline()
{
	FBSNetRequests::Send(GetWorld(), KindDecline, FBSNetArgs());
}

void UBSP2PTradeSubsystem::SendOffer(int32 BagSlot, int32 Count, FName ExpectedItemId)
{
	FBSNetRequests::Send(GetWorld(), KindOffer, FBSNetArgs().AddInt(BagSlot).AddInt(Count).AddName(ExpectedItemId));
}

void UBSP2PTradeSubsystem::SendSilver(int32 Silver)
{
	FBSNetRequests::Send(GetWorld(), KindSilver, FBSNetArgs().AddInt(Silver));
}

void UBSP2PTradeSubsystem::SendLock()
{
	FBSNetRequests::Send(GetWorld(), KindLock, FBSNetArgs());
}

void UBSP2PTradeSubsystem::SendConfirm()
{
	FBSNetRequests::Send(GetWorld(), KindConfirm, FBSNetArgs().AddInt(ClientView.Revision).AddInt(ABSGameState::Rule(this, TEXT("trade_tax"), 0)));
}

void UBSP2PTradeSubsystem::SendCancel()
{
	FBSNetRequests::Send(GetWorld(), KindCancel, FBSNetArgs());
}

bool UBSP2PTradeSubsystem::CanOfferBagSlot(int32 BagSlot) const
{
	const UWorld* World = GetWorld();
	const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	const UBSInventoryComponent* Bag = InventoryOf(PC);
	if (!Bag)
	{
		return false;
	}
	const TArray<FBSBagSlot>& Slots = Bag->ReadSlots();
	if (!Slots.IsValidIndex(BagSlot))
	{
		return false;
	}
	const FBSBagSlot& Held = Slots[BagSlot];
	return !Held.ItemId.IsNone() && Held.Count > 0 && IsTradableItem(*Bag, Held.ItemId);
}

void UBSP2PTradeSubsystem::OnClientInvited(const FBSNetArgs& Args)
{
	ClientView.bHasInvite = true;
	ClientView.InviteFrom = Args.Text;
	ClientView.LastNotice = TEXT("invited");
	ClientView.LastRefusal.Reset();
	ClientView.StateChangedAt = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	UE_LOG(LogBrokenSky, Display, TEXT("P2PTrade: invited by %s"), *ClientView.InviteFrom);
}

void UBSP2PTradeSubsystem::OnClientState(const FBSNetArgs& Args)
{
	const bool bWasActive = ClientView.bActive;
	ClientView.bHasInvite = false;
	ClientView.bActive = true;
	ClientView.TradeId = Args.Int(0);
	ClientView.Revision = Args.Int(1);
	ClientView.OwnSilver = Args.Int(2);
	ClientView.OtherSilver = Args.Int(3);
	ClientView.bOwnLocked = Args.Int(4) != 0;
	ClientView.bOtherLocked = Args.Int(5) != 0;
	ClientView.bOwnConfirmed = Args.Int(6) != 0;
	ClientView.bOtherConfirmed = Args.Int(7) != 0;

	const int32 OwnCount = FMath::Clamp(Args.Int(8), 0, MaxOfferSlots);
	const int32 OtherCount = FMath::Clamp(Args.Int(9), 0, MaxOfferSlots);
	TArray<FString> Parts;
	Args.Text.ParseIntoArray(Parts, TEXT("\t"), false);
	ClientView.PartnerName = Parts.IsValidIndex(0) ? Parts[0] : Args.Text;

	auto ParseOffers = [&Args](const FString& Meta, int32 NameOffset, int32 ExpectedCount, TArray<FBSP2POfferSlot>& Out)
	{
		Out.Reset();
		TArray<FString> Pairs;
		if (!Meta.IsEmpty())
		{
			Meta.ParseIntoArray(Pairs, TEXT(","), true);
		}
		for (int32 Index = 0; Index < ExpectedCount; ++Index)
		{
			const FName ItemId = Args.Name(NameOffset + Index);
			if (ItemId.IsNone())
			{
				continue;
			}
			int32 BagSlot = INDEX_NONE;
			int32 Count = 1;
			if (Pairs.IsValidIndex(Index))
			{
				FString SlotStr, CountStr;
				if (Pairs[Index].Split(TEXT(":"), &SlotStr, &CountStr))
				{
					BagSlot = FCString::Atoi(*SlotStr);
					Count = FMath::Max(FCString::Atoi(*CountStr), 1);
				}
			}
			Out.Add({ BagSlot, ItemId, Count });
		}
	};
	ParseOffers(Parts.IsValidIndex(1) ? Parts[1] : FString(), 0, OwnCount, ClientView.OwnOffers);
	ParseOffers(Parts.IsValidIndex(2) ? Parts[2] : FString(), OwnCount, OtherCount, ClientView.OtherOffers);

	ClientView.LastNotice = TEXT("state");
	ClientView.LastRefusal.Reset();
	if (!bWasActive)
	{
		ClientView.StateChangedAt = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	}
}

void UBSP2PTradeSubsystem::OnClientRefused(const FBSNetArgs& Args)
{
	ClientView.LastRefusal = Args.Text;
	ClientView.LastNotice = TEXT("refused");
	UE_LOG(LogBrokenSky, Display, TEXT("P2PTrade: refused (%s)"), *ClientView.LastRefusal);
}

void UBSP2PTradeSubsystem::OnClientDone(const FBSNetArgs& Args)
{
	if (!ClientView.bActive || ClientView.TradeId != Args.Int(0)) return;
	ClientView.bHasInvite = false;
	ClientView.bActive = false;
	ClientView.TradeId = 0;
	ClientView.Revision = 0;
	ClientView.OwnSilver = 0;
	ClientView.OtherSilver = 0;
	ClientView.bOwnLocked = false;
	ClientView.bOtherLocked = false;
	ClientView.bOwnConfirmed = false;
	ClientView.bOtherConfirmed = false;
	ClientView.OwnOffers.Reset();
	ClientView.OtherOffers.Reset();
	ClientView.LastRefusal.Reset();
	++ClientView.CompletedCount;
	ClientView.LastNotice = TEXT("done");
	UE_LOG(LogBrokenSky, Display, TEXT("P2PTrade: trade %d completed"), Args.Int(0));
}

void UBSP2PTradeSubsystem::OnClientCancelled(const FBSNetArgs& Args)
{
	// An invitation has no trade ID. It can never cancel an active session.
	if (ClientView.bActive ? Args.Int(0) != ClientView.TradeId : Args.Int(0) != 0) return;
	ClientView.bHasInvite = false;
	ClientView.bActive = false;
	ClientView.TradeId = 0;
	ClientView.Revision = 0;
	ClientView.OwnSilver = 0;
	ClientView.OtherSilver = 0;
	ClientView.bOwnLocked = false;
	ClientView.bOtherLocked = false;
	ClientView.bOwnConfirmed = false;
	ClientView.bOtherConfirmed = false;
	ClientView.OwnOffers.Reset();
	ClientView.OtherOffers.Reset();
	ClientView.LastNotice = TEXT("cancelled");
	UE_LOG(LogBrokenSky, Display, TEXT("P2PTrade: cancelled (%s)"), *Args.Text);
}

FString UBSP2PTradeSubsystem::DescribeState() const
{
	return FString::Printf(TEXT("active=%d invite=%d id=%d rev=%d partner=%s own_silver=%d other_silver=%d locked=%d/%d confirmed=%d/%d completed=%d last=%s refusal=%s"),
		ClientView.bActive ? 1 : 0, ClientView.bHasInvite ? 1 : 0, ClientView.TradeId, ClientView.Revision,
		*ClientView.PartnerName, ClientView.OwnSilver, ClientView.OtherSilver,
		ClientView.bOwnLocked ? 1 : 0, ClientView.bOtherLocked ? 1 : 0,
		ClientView.bOwnConfirmed ? 1 : 0, ClientView.bOtherConfirmed ? 1 : 0,
		ClientView.CompletedCount, *ClientView.LastNotice, *ClientView.LastRefusal);
}

namespace
{
	// Validate before narrowing to the inventory's signed 32-bit silver balance.
	constexpr bool ValidMarketTerms(int32 Count, int32 Unit, int32 Hours)
	{
		return Count > 0 && Unit > 0 && int64(Count) * Unit <= MAX_int32
			&& (Hours == 2 || Hours == 8 || Hours == 24);
	}

	static_assert(ValidMarketTerms(3, 4, 2) && ValidMarketTerms(1, MAX_int32, 8) && ValidMarketTerms(1, 1, 24));
	static_assert(!ValidMarketTerms(0, 4, 2) && !ValidMarketTerms(-1, -1, 8) && !ValidMarketTerms(1, 0, 24));
	static_assert(!ValidMarketTerms(2, MAX_int32, 24) && !ValidMarketTerms(1, 1, 25));
	static_assert(1 + 3 * 5 <= FBSNetArgs::MostInts && 3 <= FBSNetArgs::MostNames);
}

void UBSP2PTradeSubsystem::MarketRequest(EMarket Action, int32 Id, FName Item, int32 Count, int32 Unit, int32 Hours)
{
	if (!FBSNetRequests::CanSend(GetWorld()))
	{
		MarketStatus = TEXT("offline");
		return;
	}
	MarketStatus = TEXT("waiting");
	FBSNetRequests::Send(GetWorld(), TEXT("market.request"),
		FBSNetArgs().AddInt(int32(Action)).AddInt(Id).AddName(Item).AddInt(Count).AddInt(Unit).AddInt(Hours)
			.AddInt(ABSGameState::Rule(this, TEXT("listing_tax"), 0)).AddInt(ABSGameState::Rule(this, TEXT("auction_tax"), 0)));
}

void UBSP2PTradeSubsystem::PruneMarket()
{
	const double Now = FPlatformTime::Seconds();
	Market.RemoveAll([Now](const FBSMarketLot& Lot)
	{
		if (Now >= Lot.End || !Lot.Seller.IsValid() || !Lot.Hero.IsValid() || Lot.Seller->GetPawn() != Lot.Hero.Get()) return true;
		FSide Side;
		Side.Offers.Add(Lot.Stack);
		FString Why;
		return !ValidateSideAssets(Lot.Seller.Get(), Side, Why);
	});
}

void UBSP2PTradeSubsystem::MarketReply(APlayerController* To, const FString& Status, const FBSMarketLot* Receipt)
{
	if (!To) return;
	PruneMarket();
	// One header plus three lots of five integers fits the 16-int wire limit.
	FBSNetArgs Page;
	Page.AddInt(1).SetText(Status);
	auto Append = [&](const FBSMarketLot& Lot, bool bReceipt)
	{
		if (Page.Names.Num() == 3)
		{
			FBSNetRequests::Notify(To, TEXT("market.page"), Page);
			Page = FBSNetArgs();
			Page.AddInt(0);
		}
		Page.AddName(Lot.Stack.ItemId).AddInt(bReceipt ? -Lot.Id : Lot.Id).AddInt(Lot.Stack.Count)
			.AddInt(Lot.Unit).AddInt(FMath::CeilToInt32(Lot.End - FPlatformTime::Seconds())).AddInt(Lot.Seller.Get() == To);
	};
	if (Receipt) Append(*Receipt, true);
	for (const auto& Lot : Market) Append(Lot, false);
	FBSNetRequests::Notify(To, TEXT("market.page"), Page);
}

void UBSP2PTradeSubsystem::HandleMarket(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	if (!From || !Hero || From->GetPawn() != Hero || !FBSNet::IsDedicatedServer(GetWorld())) return;
	const EMarket Action = EMarket(Args.Int(0));
	if (Action == EMarket::Browse) return MarketReply(From, TEXT("ready"));
	PruneMarket();
	if (!IsAliveHero(From) || FindSession(From)) return MarketReply(From, TEXT("busy"));
	const int32 Id = Args.Int(1, INDEX_NONE);
	if (Action == EMarket::Post)
	{
		const int32 Count = Args.Int(2), Unit = Args.Int(3), Hours = Args.Int(4);
		if (!ValidMarketTerms(Count, Unit, Hours) || Market.Num() >= 48 || NextLot >= MAX_int32)
			return MarketReply(From, TEXT("invalid"));
		FSide Side;
		Side.Offers.Add(FBSP2POfferSlot{Id, Args.Name(0), Count});
		FString Why;
		if (!ValidateSideAssets(From, Side, Why)) return MarketReply(From, Why);
		int32 Owned = 0;
		for (const auto& Existing : Market)
		{
			if (Existing.Seller.Get() != From) continue;
			if (Existing.Stack.BagSlot == Id || ++Owned >= 8) return MarketReply(From, TEXT("limit"));
		}
		const int32 ListingRate = ABSGameState::Rule(this, TEXT("listing_tax"), 0);
		const int32 SaleRate = ABSGameState::Rule(this, TEXT("auction_tax"), 0);
		if (Args.Int(5, 0) != ListingRate || Args.Int(6, 0) != SaleRate) return MarketReply(From, TEXT("terms_changed"));
		const int32 Fee = int32((int64(Count) * Unit * ListingRate + 99) / 100);
		auto* SellerBag = InventoryOf(From);
		if (Fee && (!SellerBag || !SellerBag->AddMoney(-Fee))) return MarketReply(From, TEXT("insufficient_funds"));
		auto& NewLot = Market.AddDefaulted_GetRef();
		NewLot.SaleTax = SaleRate;
		NewLot.Id = NextLot++;
		NewLot.Seller = From;
		NewLot.Hero = Hero;
		NewLot.Stack = Side.Offers[0];
		NewLot.Unit = Unit;
		NewLot.End = FPlatformTime::Seconds() + Hours * 3600;
		return MarketReply(From, TEXT("posted"));
	}
	const int32 Index = Market.IndexOfByPredicate([Id](const FBSMarketLot& Lot){ return Lot.Id == Id; });
	if (Index == INDEX_NONE) return MarketReply(From, TEXT("gone"));
	const FBSMarketLot Lot = Market[Index];
	APlayerController* Seller = Lot.Seller.Get();
	if (Action == EMarket::Withdraw && Seller == From)
	{
		Market.RemoveAtSwap(Index);
		return MarketReply(From, TEXT("withdrawn"));
	}
	if (Action != EMarket::Buy || Seller == From || !IsAliveHero(Seller) || FindSession(Seller)
		|| Args.Name(0) != Lot.Stack.ItemId || Args.Int(2) != Lot.Stack.Count || Args.Int(3) != Lot.Unit)
		return MarketReply(From, TEXT("gone"));

	FSession Deal;
	Deal.A.Controller = Seller;
	Deal.A.Offers.Add(Lot.Stack);
	Deal.B.Controller = From;
	Deal.B.Silver = Lot.Stack.Count * Lot.Unit;
	FString Why;
	if (!ValidateSideAssets(From, Deal.B, Why)) return MarketReply(From, Why);
	TArray<FBSBagSlot> Preview;
	TArray<int32> Dest;
	if (!PlanTransfer(Preview, Dest, *InventoryOf(From), Deal.A.Offers, Deal.B.Offers))
		return MarketReply(From, TEXT("bag_full"));
	Deal.Purchase = Lot;
	Deal.Id = NextTradeId++;
	Market.RemoveAtSwap(Index);
	CommitSession(Sessions.Add(Deal));
}
