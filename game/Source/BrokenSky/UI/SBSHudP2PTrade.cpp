// Player-to-player trade overlay (SBSHudP2PTrade.h).
// Uses Broken Sky's FBSUIPaint kit (window frame, slots, item icons, quality edges, silver coin, buttons and tooltips).

#include "SBSHudP2PTrade.h"
#include "BSGameState.h"
#include "BSWindowDrag.h"
#include "BSInventoryComponent.h"
#include "BSNetGuild.h"
#include "BSNetP2PTrade.h"
#include "BSText.h"
#include "BSUIBag.h"
#include "BSUIPaint.h"
#include "BSUIStyle.h"
#include "BSUISubsystem.h"
#include "SBSHud.h"
#include "SBSHudGroup.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

namespace
{
	constexpr double InviteGuardSeconds = 0.30;

	bool P2PInBox(const FBox2f& Box, const FVector2f& Point)
	{
		return Point.X >= Box.Min.X && Point.X <= Box.Max.X && Point.Y >= Box.Min.Y && Point.Y <= Box.Max.Y;
	}

	float PaintP2PSilver(FBSUIPaint& Paint, int32 Silver, const FBSUITypeStyle& Type, float Right, float Middle, const FLinearColor& Color)
	{
		const FBox2f Coin(FVector2f(Right - 18.f, Middle - 9.f), FVector2f(Right, Middle + 9.f));
		Paint.Piece(TEXT("coin_silver"), Coin);
		const FString Number = FString::FromInt(Silver);
		const float Width = Paint.Measure(Number, Type.Font);
		Paint.Text(FBSText::Raw(Number), Type,
			FBox2f(FVector2f(Coin.Min.X - 6.f - Width - 4.f, Middle - 12.f), FVector2f(Coin.Min.X - 5.f, Middle + 12.f)),
			Color, EBSUIAlign::Right, false);
		return Coin.Min.X - 6.f - Width;
	}

	FString LocalizedRefusal(const FString& Code)
	{
		if (Code == TEXT("too_far")) { return BSLOC("The other player is too far away."); }
		if (Code == TEXT("busy")) { return BSLOC("That player is already trading."); }
		if (Code == TEXT("not_tradable")) { return BSLOC("That item cannot be traded."); }
		if (Code == TEXT("offer_full")) { return BSLOC("You can offer at most six items."); }
		if (Code == TEXT("no_silver")) { return BSLOC("You do not have enough silver."); }
		if (Code == TEXT("bag_full")) { return BSLOC("Not enough room in one of the bags."); }
		if (Code == TEXT("not_locked")) { return BSLOC("Both players must lock their offer first."); }
		if (Code == TEXT("stale_revision")) { return BSLOC("The offer changed. Review and confirm again."); }
		if (Code == TEXT("declined")) { return BSLOC("Trade invitation declined."); }
		if (Code == TEXT("not_found")) { return BSLOC("Player not found."); }
		if (Code == TEXT("dead")) { return BSLOC("Cannot trade while defeated."); }
		return Code;
	}

	const UBSInventoryComponent* LocalInventory(const UBSUISubsystem* Subsystem)
	{
		const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
		const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
		const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
		return Pawn ? Pawn->FindComponentByClass<UBSInventoryComponent>() : nullptr;
	}
}

int32 SBSP2PTradeLayer::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	bPaintedInvite = false;
	bPaintedActive = false;
	OwnOfferBoxes.Reset();
	BagPickBoxes.Reset();
	SilverBtnBoxes.Reset();

	UBSUISubsystem* Subsystem = Owner.Get();
	const UBSP2PTradeSubsystem* P2P = UBSP2PTradeSubsystem::Get(Subsystem);
	const UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(Subsystem);
	if (!Subsystem || !Subsystem->GetStyle().IsLoaded())
	{
		return LayerId;
	}
	const FBSP2PTradeView EmptyTrade;
	const FBSP2PTradeView& View = P2P ? P2P->GetClientView() : EmptyTrade;
	const bool bGuildInvite = !View.bHasInvite && !View.bActive && Guilds && Guilds->GetClientView().bHasInvite;
	if (!View.bHasInvite && !View.bActive && !bGuildInvite)
	{
		InviteShownFrom.Reset();
		return LayerId;
	}

	FBSUIStyle& Style = Subsystem->GetStyle();
	const FVector2f Picture(AllottedGeometry.GetLocalSize());
	const FGeometry& Desk = GetTickSpaceGeometry();
	const FVector2f Pointer(Desk.AbsoluteToLocal(FVector2D(Subsystem->GetPointerAbsolute())));

	FBSUIPaint Paint(Style, AllottedGeometry, OutDrawElements, LayerId + 1, InWidgetStyle.GetColorAndOpacityTint().A);

	const FBSUITypeStyle& BodyType = Style.Type(TEXT("body"));
	const FBSUITypeStyle& BoldType = Style.Type(TEXT("body.bold"));
	const FBSUITypeStyle& SmallType = Style.Type(TEXT("small"));

	const FVector2f DesignView = Picture;

	// ------------------------------------------------------------------ incoming invite dialog (trade or guild)
	if ((View.bHasInvite && !View.bActive) || bGuildInvite)
	{
		const FString FromName = bGuildInvite ? Guilds->GetClientView().InviteFrom : View.InviteFrom;
		const FString KeyName = bGuildInvite ? (TEXT("guild:") + FromName) : FromName;
		if (InviteShownFrom != KeyName)
		{
			InviteShownFrom = KeyName;
			InviteShownAt = Subsystem->GetModel().Now;
			Subsystem->PlaySound(TEXT("window_open"));
		}
		const FVector2f Size(440.f, 186.f);
		Frame = FBSWindowDrag::Modal(*this, (DesignView - Size) * FVector2f(0.5f, 0.42f), Size, DesignView);
		const FVector2f Origin = Frame.Min;
		bPaintedInvite = true;

		Paint.WindowPanel(Frame);
		Paint.WindowHeader(Frame, bGuildInvite ? BSLOC("Guild") : BSLOC("Trade"), 0.f);

		const FString Prompt = bGuildInvite
			? BSFMT("{Name} invites you to join <{Guild}>", FBSArg::Plain(TEXT("Name"), FromName), FBSArg::Plain(TEXT("Guild"), Guilds->GetClientView().InviteGuildName))
			: BSFMT("{Name} wants to trade with you", FBSArg::Plain(TEXT("Name"), FromName));
		Paint.Text(FBSText::Raw(Prompt), BodyType,
			FBox2f(FVector2f(Origin.X + 24.f, Origin.Y + 66.f), FVector2f(Origin.X + Size.X - 24.f, Origin.Y + 112.f)),
			Style.Color(TEXT("ivory")), EBSUIAlign::Centre, false);

		const bool bReady = (Subsystem->GetModel().Now - InviteShownAt) >= InviteGuardSeconds;
		const float Half = (Size.X - 48.f - 12.f) * 0.5f;
		const float BtnY = Origin.Y + Size.Y - 62.f;
		InviteAcceptBtn = FBox2f(FVector2f(Origin.X + 24.f, BtnY), FVector2f(Origin.X + 24.f + Half, BtnY + 42.f));
		InviteDeclineBtn = FBox2f(FVector2f(Origin.X + 24.f + Half + 12.f, BtnY), FVector2f(Origin.X + Size.X - 24.f, BtnY + 42.f));
		BSUIPaintButton(Paint, InviteAcceptBtn, BSLOC("Accept"), Pointer, bReady, true);
		BSUIPaintButton(Paint, InviteDeclineBtn, BSLOC("Decline"), Pointer, bReady, false);
		return LayerId + 2;
	}

	// ------------------------------------------------------------------ active two-column P2P trade window
	InviteShownFrom.Reset();
	const FVector2f Size(680.f, 540.f);
	Frame = FBSWindowDrag::Modal(*this, (DesignView - Size) * FVector2f(0.5f, 0.46f), Size, DesignView);
	const FVector2f Origin = Frame.Min;
	bPaintedActive = true;

	const FString Title = BSFMT("Trade with {Name}", FBSArg::Plain(TEXT("Name"), View.PartnerName));
	BSUIPaintWindowFrame(Paint, Frame, Title, Pointer);
	CloseBtn = FBox2f(FVector2f(Frame.Max.X - 46.f, Frame.Min.Y + 10.f), FVector2f(Frame.Max.X - 10.f, Frame.Min.Y + 46.f));

	const FBSUIBag& UIBag = Subsystem->GetBag();
	const UBSInventoryComponent* Inv = LocalInventory(Subsystem);
	const int32 OwnMoney = Inv ? Inv->GetMoney() : UIBag.GetMoney();

	// Vertical divider between your offer (left) and partner's offer (right).
	const float MidX = Origin.X + Size.X * 0.5f;
	Paint.Fill(FBox2f(FVector2f(MidX, Origin.Y + 62.f), FVector2f(MidX + 1.f, Origin.Y + 306.f)), Style.Color(TEXT("thread.400"), 0.28f));

	auto PaintColumn = [&](bool bOwn, float ColLeft, float ColRight)
	{
		const FString Heading = bOwn ? FString(BSLOC("Your offer")) : View.PartnerName;
		const bool bLocked = bOwn ? View.bOwnLocked : View.bOtherLocked;
		const bool bConfirmed = bOwn ? View.bOwnConfirmed : View.bOtherConfirmed;
		const FString StatusText = bConfirmed ? FString(BSLOC("Confirmed"))
			: bLocked ? FString(BSLOC("Locked"))
			: FString(BSLOC("Editing"));
		const FName StatusColor = bConfirmed ? FName(TEXT("ok"))
			: bLocked ? FName(TEXT("thread.300"))
			: FName(TEXT("ivory.dim"));

		Paint.Text(bOwn ? Heading : FBSText::Raw(Heading), BoldType,
			FBox2f(FVector2f(ColLeft, Origin.Y + 64.f), FVector2f(ColRight - 96.f, Origin.Y + 88.f)),
			Style.Color(bOwn ? TEXT("ivory") : TEXT("who.player")), EBSUIAlign::Left, false);
		Paint.Text(StatusText, SmallType,
			FBox2f(FVector2f(ColRight - 94.f, Origin.Y + 67.f), FVector2f(ColRight, Origin.Y + 88.f)),
			Style.Color(StatusColor), EBSUIAlign::Right, false);

		// 6 offer slots: 3 columns x 2 rows of 54x54 slots.
		const TArray<FBSP2POfferSlot>& Offers = bOwn ? View.OwnOffers : View.OtherOffers;
		const float SlotSize = 54.f;
		const float Gap = 12.f;
		const float GridLeft = ColLeft + ((ColRight - ColLeft) - (3.f * SlotSize + 2.f * Gap)) * 0.5f;
		const float GridTop = Origin.Y + 98.f;

		for (int32 Index = 0; Index < UBSP2PTradeSubsystem::MaxOfferSlots; ++Index)
		{
			const int32 Col = Index % 3;
			const int32 Row = Index / 3;
			const float SX = GridLeft + static_cast<float>(Col) * (SlotSize + Gap);
			const float SY = GridTop + static_cast<float>(Row) * (SlotSize + Gap);
			const FBox2f SlotRect(FVector2f(SX, SY), FVector2f(SX + SlotSize, SY + SlotSize));
			const bool bHover = P2PInBox(SlotRect, Pointer);

			Paint.Piece(TEXT("slot_normal"), SlotRect);
			if (Offers.IsValidIndex(Index))
			{
				const FBSP2POfferSlot& Offer = Offers[Index];
				const FBSUIItem* Item = UIBag.FindItem(Offer.ItemId);
				Paint.Item(Item && !Item->Icon.IsNone() ? Item->Icon : FName(TEXT("icon_ui_bag")),
					SlotRect.ExpandBy(-3.f), Item ? Item->QualityToken : NAME_None, false, FLinearColor::White);
				BSUIPaintItemQuality(Paint, SlotRect, Item ? Item->QualityToken : NAME_None);
				if (Offer.Count > 1)
				{
					Paint.Text(FBSText::Raw(FString::FromInt(Offer.Count)), SmallType,
						FBox2f(FVector2f(SlotRect.Min.X + 4.f, SlotRect.Max.Y - 20.f), FVector2f(SlotRect.Max.X - 5.f, SlotRect.Max.Y - 2.f)),
						Style.Color(TEXT("ivory")), EBSUIAlign::Right, false);
				}
				if (bOwn)
				{
					OwnOfferBoxes.Add({ SlotRect, Offer.BagSlot, Offer.ItemId });
				}
				if (bHover)
				{
					FBSUITooltip Tip;
					if (Subsystem->BuildItemTooltipById(Offer.ItemId, Offer.Count, Tip))
					{
						Tip.Key = FName(*(FString(bOwn ? TEXT("p2p_own_") : TEXT("p2p_other_")) + FString::FromInt(Index)));
						if (bOwn)
						{
							Tip.Section();
							Tip.Add(BSLOC("Click to remove from offer"), TEXT("thread.300"));
						}
						Tip.Side = 2;
						Tip.Anchor = Paint.ToAbsolute(SlotRect);
						Subsystem->OfferTooltip(Tip);
					}
				}
			}
			Paint.Piece(bHover ? TEXT("slot_line_hover") : TEXT("slot_line"), SlotRect);
		}

		// Silver row
		const float SilverY = Origin.Y + 234.f;
		const int32 TransferTax = ABSGameState::Rule(Subsystem, TEXT("trade_tax"), 0);
		Paint.Text(!bOwn && TransferTax ? FString::Printf(TEXT("Net (-%d%%)"), TransferTax) : FString(BSLOC("Silver")), SmallType,
			FBox2f(FVector2f(ColLeft, SilverY - 10.f), FVector2f(ColLeft + 90.f, SilverY + 12.f)),
			Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left, false);
		const int32 Rate = ABSGameState::Rule(Subsystem, TEXT("trade_tax"), 0);
		const int32 ShownSilver = bOwn ? View.OwnSilver : int32(int64(View.OtherSilver) * (100 - Rate) / 100);
		PaintP2PSilver(Paint, ShownSilver, BoldType, ColRight, SilverY, Style.Color(TEXT("ivory")));

		if (bOwn)
		{
			// Quick silver adjustment buttons: -10, -1, +1, +10, 0
			struct FBtnSpec { const TCHAR* Label; int32 Delta; bool bClear; };
			const FBtnSpec Specs[] = {
				{ TEXT("-10"), -10, false },
				{ TEXT("-1"), -1, false },
				{ TEXT("+1"), 1, false },
				{ TEXT("+10"), 10, false },
				{ TEXT("0"), 0, true }
			};
			const float BtnW = 54.f;
			const float BtnGap = 6.f;
			const float RowW = 5.f * BtnW + 4.f * BtnGap;
			const float RowLeft = ColLeft + ((ColRight - ColLeft) - RowW) * 0.5f;
			const float RowTop = Origin.Y + 260.f;
			for (int32 B = 0; B < 5; ++B)
			{
				const FBox2f Rect(FVector2f(RowLeft + static_cast<float>(B) * (BtnW + BtnGap), RowTop),
					FVector2f(RowLeft + static_cast<float>(B) * (BtnW + BtnGap) + BtnW, RowTop + 32.f));
				const bool bCanAct = Specs[B].bClear ? (View.OwnSilver > 0)
					: (Specs[B].Delta < 0 ? View.OwnSilver > 0 : View.OwnSilver < OwnMoney);
				BSUIPaintButton(Paint, Rect, FBSText::Raw(Specs[B].Label), Pointer, bCanAct, false);
				SilverBtnBoxes.Add({ Rect, Specs[B].Delta, Specs[B].bClear });
			}
		}
		else
		{
			Paint.Text(BSFMT("Your purse: {Silver}", { TEXT("Silver"), OwnMoney }), SmallType,
				FBox2f(FVector2f(ColLeft, Origin.Y + 266.f), FVector2f(ColRight, Origin.Y + 288.f)),
				Style.Color(TEXT("ivory.dim")), EBSUIAlign::Right, false);
		}
	};

	PaintColumn(true, Origin.X + 24.f, MidX - 18.f);
	PaintColumn(false, MidX + 18.f, Frame.Max.X - 24.f);

	// ------------------------------------------------------------------ tradable bag picker strip
	const float PickerLineY = Origin.Y + 312.f;
	Paint.Fill(FBox2f(FVector2f(Origin.X + 20.f, PickerLineY), FVector2f(Frame.Max.X - 20.f, PickerLineY + 1.f)), Style.Color(TEXT("thread.400"), 0.28f));
	Paint.Text(BSLOC("Your bag (click to offer, right-click to remove)"), SmallType,
		FBox2f(FVector2f(Origin.X + 24.f, PickerLineY + 6.f), FVector2f(Frame.Max.X - 24.f, PickerLineY + 26.f)),
		Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left, false);

	if (Inv)
	{
		const TArray<FBSBagSlot>& Slots = Inv->ReadSlots();
		const float PickSize = 44.f;
		const float PickGap = 8.f;
		const int32 PerRow = 12;
		const float StripLeft = Origin.X + 24.f;
		const float StripTop = PickerLineY + 30.f;
		int32 Shown = 0;
		for (int32 SlotIdx = 0; SlotIdx < Slots.Num() && Shown < 24; ++SlotIdx)
		{
			if (!P2P->CanOfferBagSlot(SlotIdx))
			{
				continue;
			}
			const FBSBagSlot& Held = Slots[SlotIdx];
			int32 Offered = 0;
			if (const FBSP2POfferSlot* Existing = View.OwnOffers.FindByPredicate([SlotIdx](const FBSP2POfferSlot& E) { return E.BagSlot == SlotIdx; }))
			{
				Offered = Existing->Count;
			}
			const int32 Col = Shown % PerRow;
			const int32 Row = Shown / PerRow;
			const float PX = StripLeft + static_cast<float>(Col) * (PickSize + PickGap);
			const float PY = StripTop + static_cast<float>(Row) * (PickSize + PickGap);
			const FBox2f Rect(FVector2f(PX, PY), FVector2f(PX + PickSize, PY + PickSize));
			const bool bHover = P2PInBox(Rect, Pointer);

			Paint.Piece(TEXT("slot_normal"), Rect);
			const FBSUIItem* Item = UIBag.FindItem(Held.ItemId);
			const FLinearColor Tint = (Offered >= Held.Count) ? FLinearColor(0.55f, 0.55f, 0.6f, 1.f) : FLinearColor::White;
			Paint.Item(Item && !Item->Icon.IsNone() ? Item->Icon : FName(TEXT("icon_ui_bag")),
				Rect.ExpandBy(-3.f), Item ? Item->QualityToken : NAME_None, false, Tint);
			BSUIPaintItemQuality(Paint, Rect, Item ? Item->QualityToken : NAME_None);
			if (Held.Count > 1 || Offered > 0)
			{
				const FString Badge = Offered > 0
					? FString::Printf(TEXT("%d/%d"), Offered, Held.Count)
					: FString::FromInt(Held.Count);
				Paint.Text(FBSText::Raw(Badge), SmallType,
					FBox2f(FVector2f(Rect.Min.X + 2.f, Rect.Max.Y - 18.f), FVector2f(Rect.Max.X - 3.f, Rect.Max.Y - 1.f)),
					Style.Color(Offered > 0 ? TEXT("thread.300") : TEXT("ivory")), EBSUIAlign::Right, false);
			}
			Paint.Piece(bHover ? TEXT("slot_line_hover") : TEXT("slot_line"), Rect);
			BagPickBoxes.Add({ Rect, SlotIdx, Held.ItemId, Held.Count, Offered });

			if (bHover)
			{
				FBSUITooltip Tip;
				if (Subsystem->BuildItemTooltipById(Held.ItemId, Held.Count, Tip))
				{
					Tip.Key = FName(*(TEXT("p2p_bag_") + FString::FromInt(SlotIdx)));
					Tip.Section();
					Tip.Add(BSLOC("Left-click to add, right-click to remove"), TEXT("thread.300"));
					Tip.Side = 2;
					Tip.Anchor = Paint.ToAbsolute(Rect);
					Subsystem->OfferTooltip(Tip);
				}
			}
			++Shown;
		}
		if (Shown == 0)
		{
			Paint.Text(BSLOC("No tradable items in your bag."), SmallType,
				FBox2f(FVector2f(StripLeft, StripTop + 12.f), FVector2f(Frame.Max.X - 24.f, StripTop + 36.f)),
				Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left, false);
		}
	}

	// ------------------------------------------------------------------ status / refusal line
	const float StatusY = Origin.Y + 444.f;
	FString StatusMsg;
	FName StatusMsgColor = TEXT("ivory.dim");
	if (!View.LastRefusal.IsEmpty())
	{
		StatusMsg = LocalizedRefusal(View.LastRefusal);
		StatusMsgColor = TEXT("danger");
	}
	else if (View.bOwnConfirmed)
	{
		StatusMsg = BSLOC("Waiting for the other player to confirm...");
		StatusMsgColor = TEXT("ok");
	}
	else if (View.bOwnLocked && View.bOtherLocked)
	{
		StatusMsg = BSLOC("Both offers locked. Click Confirm to complete the trade.");
		StatusMsgColor = TEXT("thread.300");
	}
	else if (View.bOwnLocked)
	{
		StatusMsg = BSLOC("Waiting for the other player to lock...");
	}
	else
	{
		StatusMsg = BSLOC("Adjust your offer, then click Lock.");
	}
	// Measure the translated instruction before centring it between the two frame edges.
	Paint.Text(StatusMsg, SmallType,
		FBox2f(FVector2f(Origin.X + 24.f, StatusY), FVector2f(Frame.Max.X - 24.f, StatusY + 22.f)),
		Style.Color(StatusMsgColor), EBSUIAlign::Centre, false);

	// ------------------------------------------------------------------ footer buttons: Lock, Confirm, Cancel
	const float FooterY = Origin.Y + Size.Y - 60.f;
	const float FooterW = (Size.X - 48.f - 24.f) / 3.f;
	LockBtn = FBox2f(FVector2f(Origin.X + 24.f, FooterY), FVector2f(Origin.X + 24.f + FooterW, FooterY + 42.f));
	ConfirmBtn = FBox2f(FVector2f(LockBtn.Max.X + 12.f, FooterY), FVector2f(LockBtn.Max.X + 12.f + FooterW, FooterY + 42.f));
	CancelBtn = FBox2f(FVector2f(ConfirmBtn.Max.X + 12.f, FooterY), FVector2f(Frame.Max.X - 24.f, FooterY + 42.f));

	const bool bCanLock = !View.bOwnLocked;
	const bool bCanConfirm = View.bOwnLocked && View.bOtherLocked && !View.bOwnConfirmed;
	BSUIPaintButton(Paint, LockBtn, BSLOC("Lock"), Pointer, bCanLock, !View.bOwnLocked);
	BSUIPaintButton(Paint, ConfirmBtn, BSLOC("Confirm"), Pointer, bCanConfirm, bCanConfirm);
	BSUIPaintButton(Paint, CancelBtn, BSLOC("Cancel"), Pointer, true, false);

	return LayerId + 2;
}

FReply SBSP2PTradeLayer::Press(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent, bool bSlateDouble)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	UBSP2PTradeSubsystem* P2P = UBSP2PTradeSubsystem::Get(Subsystem);
	if (!Subsystem || !P2P || (!bPaintedInvite && !bPaintedActive))
	{
		return BSUIPressUnder(*this, MouseEvent, bSlateDouble);
	}

	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));

	if (!P2PInBox(Frame, Local))
	{
		return BSUIPressUnder(*this, MouseEvent, bSlateDouble);
	}

	const bool bLeft = MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton;
	const bool bRight = MouseEvent.GetEffectingButton() == EKeys::RightMouseButton;
	if (!bLeft && !bRight)
	{
		return FReply::Handled();
	}

	if (bPaintedInvite)
	{
		if (bLeft && !bSlateDouble && (Subsystem->GetModel().Now - InviteShownAt) >= InviteGuardSeconds)
		{
			UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(Subsystem);
			const bool bIsGuild = (!P2P || !P2P->GetClientView().bHasInvite) && Guilds && Guilds->GetClientView().bHasInvite;
			if (P2PInBox(InviteAcceptBtn, Local))
			{
				Subsystem->PlaySound(TEXT("click"));
				if (bIsGuild) { Guilds->SendAccept(); } else if (P2P) { P2P->SendAccept(); }
			}
			else if (P2PInBox(InviteDeclineBtn, Local))
			{
				Subsystem->PlaySound(TEXT("click"));
				if (bIsGuild) { Guilds->SendDecline(); } else if (P2P) { P2P->SendDecline(); }
			}
		}
		return FReply::Handled();
	}

	const FBSP2PTradeView& View = P2P->GetClientView();
	if (bLeft && P2PInBox(CloseBtn, Local))
	{
		Subsystem->PlaySound(TEXT("window_close"));
		P2P->SendCancel();
		return FReply::Handled();
	}
	if (bLeft && P2PInBox(CancelBtn, Local))
	{
		Subsystem->PlaySound(TEXT("window_close"));
		P2P->SendCancel();
		return FReply::Handled();
	}
	if (bLeft && P2PInBox(LockBtn, Local) && !View.bOwnLocked)
	{
		Subsystem->PlaySound(TEXT("click"));
		P2P->SendLock();
		return FReply::Handled();
	}
	if (bLeft && P2PInBox(ConfirmBtn, Local) && View.bOwnLocked && View.bOtherLocked && !View.bOwnConfirmed)
	{
		Subsystem->PlaySound(TEXT("click"));
		P2P->SendConfirm();
		return FReply::Handled();
	}

	// Remove offered item by clicking it in the "Your offer" grid.
	for (const FOwnOfferBox& Box : OwnOfferBoxes)
	{
		if (P2PInBox(Box.Rect, Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			P2P->SendOffer(Box.BagSlot, 0, Box.ItemId);
			return FReply::Handled();
		}
	}

	// Adjust silver offer.
	if (bLeft)
	{
		const UBSInventoryComponent* Inv = LocalInventory(Subsystem);
		const int32 OwnMoney = Inv ? Inv->GetMoney() : Subsystem->GetBag().GetMoney();
		for (const FSilverBtnBox& Btn : SilverBtnBoxes)
		{
			if (P2PInBox(Btn.Rect, Local))
			{
				const int32 Next = Btn.bClear ? 0 : FMath::Clamp(View.OwnSilver + Btn.Delta, 0, OwnMoney);
				if (Next != View.OwnSilver)
				{
					Subsystem->PlaySound(TEXT("click"));
					P2P->SendSilver(Next);
				}
				return FReply::Handled();
			}
		}
	}

	// Add/remove items from the tradable bag strip.
	for (const FBagPickBox& Pick : BagPickBoxes)
	{
		if (P2PInBox(Pick.Rect, Local))
		{
			const int32 NextCount = bRight
				? FMath::Max(Pick.OfferedCount - 1, 0)
				: FMath::Min(Pick.OfferedCount + 1, Pick.StackCount);
			if (NextCount != Pick.OfferedCount)
			{
				Subsystem->PlaySound(TEXT("click"));
				P2P->SendOffer(Pick.BagSlot, NextCount, Pick.ItemId);
			}
			return FReply::Handled();
		}
	}

	return FReply::Handled();
}
