// The windows a hero trades and learns in, both at win.left: a vendor's stock with its prices, and a trainer's
// four skills. They read the combat lane's item subsystem while they paint (agents/reports/INVENTORY.md) and
// act through the interface's subsystem (BSUITrade.cpp), which owns whose window is open.

#include "BSPrice.h"
#include "SBSHud.h"
#include "BSText.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSNpcSubsystem.h"
#include "BSNpcTypes.h"
#include "BSUISettings.h"
#include "BrokenSky.h"
#include "Framework/Application/SlateApplication.h"

namespace
{
	bool TradeInBox(const FBox2f& Rect, const FVector2f& Point)
	{
		return Point.X >= Rect.Min.X && Point.X < Rect.Max.X && Point.Y >= Rect.Min.Y && Point.Y < Rect.Max.Y;
	}

	float TradeEase(float T)
	{
		const float Inverse = 1.f - FMath::Clamp(T, 0.f, 1.f);
		return 1.f - Inverse * Inverse * Inverse;
	}

	// The vendor's window in design pixels of win.left (440 x 620): seven wares of 48 on a pitch of 52 from 92 down,
	// the foot from 462: the chosen ware and its sum, the count's three buttons and Buy, the purse, one line of help.
	const int32 MaxWareRows = 7;

	/** The wares in view: seven, or six when there are more, so that "the wheel shows the rest" has a line of its own under
	 *  the last one (dreamer-001: it was drawn over the seventh row's lower half, the shields' judge saw it). */
	int32 WareRowsShown(int32 Wares)
	{
		return Wares > MaxWareRows ? MaxWareRows - 1 : MaxWareRows;
	}
	const float WareTop = 92.f;
	const float WarePitch = 52.f;
	const float FootTop = 462.f;

	FBox2f WareRow(const FBSUIGroup& Group, int32 Row)
	{
		const float Y = WareTop + WarePitch * static_cast<float>(Row);
		return FBox2f(FVector2f(20.f, Y), FVector2f(Group.Size.X - 20.f, Y + 48.f));
	}

	FBox2f MinusRect() { return FBox2f(FVector2f(28.f, 506.f), FVector2f(64.f, 542.f)); }
	FBox2f CountRect() { return FBox2f(FVector2f(64.f, 506.f), FVector2f(104.f, 542.f)); }
	FBox2f PlusRect() { return FBox2f(FVector2f(104.f, 506.f), FVector2f(140.f, 542.f)); }
	FBox2f MaxRect() { return FBox2f(FVector2f(148.f, 506.f), FVector2f(208.f, 542.f)); }
	FBox2f BuyRect(const FBSUIGroup& Group) { return FBox2f(FVector2f(220.f, 502.f), FVector2f(Group.Size.X - 28.f, 546.f)); }

	/** A sum of silver with its coin, its right end at Right; returns where it begins. */
	float PaintSilver(FBSUIPaint& Paint, const FString& Number, const FBSUITypeStyle& Type, float Right, float Middle, const FLinearColor& Color)
	{
		const FBox2f Coin(FVector2f(Right - 18.f, Middle - 9.f), FVector2f(Right, Middle + 9.f));
		Paint.Piece(TEXT("coin_silver"), Coin);
		const float Width = Paint.Measure(Number, Type.Font);
		Paint.Text(Number, Type, FBox2f(FVector2f(Coin.Min.X - 6.f - Width - 4.f, Middle - 12.f), FVector2f(Coin.Min.X - 5.f, Middle + 12.f)), Color, EBSUIAlign::Right, false);
		return Coin.Min.X - 6.f - Width;
	}

	// The trainer's window: what he teaches and what is next for the hero in up to two lines from 84 down (task items-001);
	// his list below them (TrainerRowTop).
	const float ServiceTop = 84.f;
}

// ---------------------------------------------------------------------------------------------- a vendor

void SBSVendorWindow::TakeOpening(const FBSUIModel& Model) const
{
	if (PaintedOpening == Model.ShopOpenings)
	{
		return;
	}
	// A window just opened shows its list from the top; the wheel moves it while it stays open (tradescroll, 10 Dec 2026:
	// it kept the last window's Scroll, so after Bolka's list was wheeled down, Ossenka's opened at ware 10). Taken by
	// whichever comes first, its first paint, a wheel or a click: a wheel before the first paint is kept, and the rows
	// the last opening painted are not this one's, so no row can be clicked until it paints (the judge's read).
	PaintedOpening = Model.ShopOpenings;
	Scroll = 0;
	PaintedWares.Reset();
}

bool SBSVendorWindow::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return TradeInBox(FBox2f(FVector2f::ZeroVector, Group.Size), Local);
}

void SBSVendorWindow::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	const UBSItemSubsystem* Items = Subsystem ? UBSItemSubsystem::Get(Subsystem) : nullptr;
	TArray<FBSVendorOffer> Offers;
	PaintedWares.Reset();
	if (!Items || !Items->GetVendorStock(Model.ShopNpc, Offers))
	{
		return;
	}
	const float Opening = static_cast<float>(Model.Now - Model.ShopChanged) / 0.16f;
	Paint.Alpha *= FMath::Clamp(Opening, 0.f, 1.f);
	Paint.Origin = FVector2f(0.f, 12.f * (1.f - TradeEase(Opening)));

	FString Name = Items->NpcName(Model.ShopNpc);
	FString Trade;
	FBSNpcSpec Person;
	const UBSNpcSubsystem* People = UBSNpcSubsystem::Get(Subsystem);
	if (People && People->GetNpcSpec(Model.ShopNpc, Person))
	{
		Name = Person.Name;
		Trade = Person.Title;
	}
	TakeOpening(Model);
	Scroll = FMath::Clamp(Scroll, 0, FMath::Max(Offers.Num() - WareRowsShown(Offers.Num()), 0));
	FBSVendorSheet Sheet;
	Sheet.Name = Name;
	Sheet.Trade = Trade;
	Sheet.Selected = Model.ShopSelected;
	Sheet.Count = Model.ShopCount;
	Sheet.Purse = FString::FromInt(Subsystem->GetBag().GetMoney());
	Sheet.Note = Subsystem->GetShopNote();
	PaintStock(Paint, Group, Pointer, Subsystem->GetBag(), Offers, Sheet, Subsystem, Scroll, &PaintedWares);
}

FBox2f SBSVendorWindow::StockRow(const FBSUIGroup& Group, int32 Index) { return WareRow(Group, Index); }
FBox2f SBSVendorWindow::BuyButton(const FBSUIGroup& Group) { return BuyRect(Group); }
FBox2f SBSVendorWindow::SellButton(const FBSUIGroup& Group)
{
	return FBox2f(FVector2f(185.f, FootTop - 58.f), FVector2f(Group.Size.X - 28.f, FootTop - 14.f));
}

void SBSVendorWindow::PaintStock(FBSUIPaint& Paint, const FBSUIGroup& Group, const FVector2f& Pointer,
	const FBSUIBag& Bag, const TArray<FBSVendorOffer>& Offers, const FBSVendorSheet& Sheet,
	const UBSUISubsystem* Subsystem, int32 FirstRow, TArray<FName>* OutPainted)
{
	FBSUIStyle& Style = Paint.Style;
	BSUIPaintWindowFrame(Paint, FBox2f(FVector2f::ZeroVector, Group.Size), Sheet.Name, Pointer);
	const float Left = 28.f;
	const float Right = Group.Size.X - 28.f;
	const FBSUITypeStyle& Label = Style.Type(TEXT("label"));
	Paint.Text(Sheet.Trade.IsEmpty() ? FString(BSLOC("Wares")) : Sheet.Trade, Label, FBox2f(FVector2f(Left, 66.f), FVector2f(Right - 110.f, 82.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
	Paint.Text(BSLOC("Price"), Label, FBox2f(FVector2f(Right - 110.f, 66.f), FVector2f(Right, 82.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Right);

	// The wares, in the design's order.
	const int32 Shown = WareRowsShown(Offers.Num());
	const FBSUITypeStyle& NameType = Style.Type(TEXT("body.bold"));
	const FBSUITypeStyle& Small = Style.Type(TEXT("small"));
	if (Offers.Num() == 0)
	{
		Paint.Text(BSLOC("Nothing for sale today."), Style.Faced(Small, TEXT("text"), 400, true), FBox2f(FVector2f(Left, WareTop + 8.f), FVector2f(Right, WareTop + 28.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Left);
	}
	for (int32 Row = 0; Row < Shown && FirstRow + Row < Offers.Num(); ++Row)
	{
		const FBSVendorOffer& Offer = Offers[FirstRow + Row];
		if (OutPainted) OutPainted->Add(Offer.ItemId);
		const FBSUIItem* Item = Bag.FindItem(Offer.ItemId);
		const FBox2f Rect = WareRow(Group, Row);
		const bool bHover = TradeInBox(Rect, Pointer);
		const bool bCanBuy = Offer.bCanAfford && Offer.bFits;
		if (Offer.ItemId == Sheet.Selected)
		{
			Paint.Piece(TEXT("plate_row_selected"), Rect);
		}
		else if (bHover)
		{
			Paint.Piece(TEXT("plate_row_hover"), Rect);
		}
		const FBox2f Slot(FVector2f(Left, Rect.Min.Y + 2.f), FVector2f(Left + 44.f, Rect.Min.Y + 46.f));
		Paint.Piece(TEXT("slot_normal"), Slot);
		Paint.Item(Item && !Item->Icon.IsNone() ? Item->Icon : FName(TEXT("icon_ui_bag")), Slot.ExpandBy(-3.f), Item ? Item->QualityToken : NAME_None, Bag.IsWorn(Offer.ItemId), bCanBuy ? FLinearColor::White : FLinearColor(0.42f, 0.42f, 0.46f, 1.f));
		{
			// Its quality on its edge, as in the bag (bag-001); dimmed with the ware he cannot buy, as its name is.
			const float Before = Paint.Alpha;
			Paint.Alpha *= bCanBuy ? 1.f : 0.6f;
			BSUIPaintItemQuality(Paint, Slot, Item ? Item->QualityToken : NAME_None);
			Paint.Alpha = Before;
		}
		Paint.Piece(bHover ? TEXT("slot_line_hover") : TEXT("slot_line"), Slot);

		// What he cannot afford is plain: the price in red, the ware dimmed. What does not fit says so.
		const float PriceLeft = PaintSilver(Paint, FString::FromInt(Offer.PriceSilver), NameType, Right, Rect.Min.Y + 15.f, Style.Color(Offer.bCanAfford ? TEXT("ivory") : TEXT("danger")));
		Paint.Text(Item ? Item->Name : Offer.ItemId.ToString(), NameType, FBox2f(FVector2f(Left + 56.f, Rect.Min.Y + 4.f), FVector2f(PriceLeft - 10.f, Rect.Min.Y + 25.f)),
			Style.Color(Item ? Item->QualityToken : FName(TEXT("ivory")), bCanBuy ? 1.f : 0.6f), EBSUIAlign::Left);
		const bool bNoRoom = Offer.bCanAfford && !Offer.bFits;
		FString Description;
		if (!Offer.bCanAfford) Description = BSLOC("You cannot afford it");
		else if (bNoRoom) Description = BSLOC("No room in your bag");
		else if (Subsystem) Description = Subsystem->DescribeItemShort(Offer.ItemId);
		else
		{
			const FString Kind = Item && Item->Kind == TEXT("food") ? BSLOC("Food") : BSLOC("Buy");
			Description = FBSText::Raw(FString::Printf(TEXT("[%d]   %s"), Row + 2, *FBSText::Tr(Kind)));
		}
		Paint.Text(Description, Small,
			FBox2f(FVector2f(Left + 56.f, Rect.Min.Y + 26.f), FVector2f(Right, Rect.Min.Y + 43.f)), Style.Color(bCanBuy ? TEXT("ivory.dim") : TEXT("danger"), bCanBuy ? 1.f : 0.85f), EBSUIAlign::Left);
		if (bHover && Subsystem)
		{
			FBSUITooltip Tip;
			if (Subsystem->BuildItemTooltipById(Offer.ItemId, 1, Tip, Offer.PriceSilver))
			{
				Tip.Key = FName(*(TEXT("ware_") + Offer.ItemId.ToString()));
				Tip.Section();
				Tip.Add(BSLOC("Right-click to buy one"), TEXT("thread.300"));
				Tip.Side = 2;
				Tip.Anchor = Paint.ToAbsolute(FBox2f(FVector2f(0.f, Rect.Min.Y), FVector2f(Group.Size.X, Rect.Max.Y)));
				Subsystem->OfferTooltip(Tip);
			}
		}
	}
	if (Offers.Num() > Shown)
	{
		// In the free row's middle, between the last ware in view and the foot's line.
		const float Middle = 0.5f * (WareRow(Group, Shown - 1).Max.Y + FootTop);
		Paint.Text(BSFMT("{First} to {Last} of {Total}: the wheel shows the rest", { TEXT("First"), FirstRow + 1 }, { TEXT("Last"), FMath::Min(FirstRow + Shown, Offers.Num()) }, { TEXT("Total"), Offers.Num() }), Small,
			FBox2f(FVector2f(Left, Middle - 10.f), FVector2f(Right, Middle + 10.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Right);
	}

	// The foot: the chosen ware and its sum, how many, Buy, the purse.
	Paint.Fill(FBox2f(FVector2f(20.f, FootTop), FVector2f(Group.Size.X - 20.f, FootTop + 1.f)), Style.Color(TEXT("thread.400"), 0.26f));
	const FBSVendorOffer* Chosen = Offers.FindByPredicate([&Sheet](const FBSVendorOffer& Each) { return Each.ItemId == Sheet.Selected; });
	const int32 Count = Chosen ? FMath::Clamp(Sheet.Count, 1, FMath::Max(Chosen->MaxBuy, 1)) : 1;
	const bool bCanBuyChosen = Chosen && Chosen->MaxBuy >= Count;
	if (Chosen)
	{
		const FBSUIItem* Item = Bag.FindItem(Chosen->ItemId);
		const float SumLeft = PaintSilver(Paint, FString::FromInt(Chosen->PriceSilver * Count), NameType, Right, FootTop + 24.f, Style.Color(bCanBuyChosen ? TEXT("ivory") : TEXT("danger")));
		Paint.Text(Item ? Item->Name : Chosen->ItemId.ToString(), NameType, FBox2f(FVector2f(Left, FootTop + 13.f), FVector2f(SumLeft - 10.f, FootTop + 35.f)),
			Style.Color(Item ? Item->QualityToken : FName(TEXT("ivory"))), EBSUIAlign::Left);
	}
	else
	{
		Paint.Text(BSLOC("Choose a ware."), Style.Type(TEXT("body")), FBox2f(FVector2f(Left, FootTop + 13.f), FVector2f(Right, FootTop + 35.f)), Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left);
	}
	if (Sheet.bSingleUnit)
	{
		// This protocol has exactly three offers. The space above the foot
		// identifies the selected bag stack separately from the shop row.
		Paint.Text(BSLOC("Bag"), Label, FBox2f(FVector2f(Left, FootTop - 58.f), FVector2f(175.f, FootTop - 39.f)), Style.Color(TEXT("thread.400")));
		Paint.Text(Sheet.Sale, Small, FBox2f(FVector2f(Left, FootTop - 38.f), FVector2f(175.f, FootTop - 14.f)), Style.Color(TEXT("ivory")));
		const FBox2f Sell = SellButton(Group);
		const bool bEnabled = Sheet.bCanSell && !Sheet.bPending;
		const bool bHover = bEnabled && TradeInBox(Sell, Pointer);
		const bool bPressed = bHover && FSlateApplication::IsInitialized() &&
			FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
		Paint.Button(Sell, BSLOCX("Sell selected", "west"), bHover, bPressed, bEnabled, false, true);
		Paint.Text(TEXT("× 1"), NameType, FBox2f(FVector2f(Left, 502.f), FVector2f(210.f, 546.f)), Style.Color(TEXT("ivory.dim")));
	}
	else
	{
		BSUIPaintButton(Paint, MinusRect(), TEXT("-"), Pointer, Chosen && Count > 1, false);
		Paint.Text(Chosen ? FString::FromInt(Count) : FString(TEXT("-")), Style.Type(TEXT("heading")), CountRect(), Style.Color(Chosen ? TEXT("ivory") : TEXT("ivory.faint")), EBSUIAlign::Centre, false);
		BSUIPaintButton(Paint, PlusRect(), TEXT("+"), Pointer, Chosen && Count < Chosen->MaxBuy, false);
		BSUIPaintButton(Paint, MaxRect(), BSLOC("Max"), Pointer, Chosen && Chosen->MaxBuy > 1 && Count < Chosen->MaxBuy, false);
	}
	BSUIPaintButton(Paint, BuyRect(Group), BSLOC("Buy"), Pointer, bCanBuyChosen && !Sheet.bPending, true);

	// The help under the purse: one row, or two when the player's language needs them (lang-002: the Portuguese help was
	// cut). With two, the purse stands 6 higher and the help 10, so that both rows end over the frame's foot (the
	// window is win.left's size, which other windows share, so it cannot grow).
	// The help is looked up once and measured as Text draws it (in capitals if the type has them); the rows are drawn
	// as they are. The note is "Click again to sell {Item} for {Price}.", already in the player's words.
	const FString& Note = Sheet.Note;
	const FString Hint = Sheet.bSingleUnit ? BSLOC("Right-click to buy one") : BSLOC("Right click buys one. Bag: click sells one, hold sells all.");
	const FString Help = FBSText::Tr(Note.IsEmpty() ? Hint : Note);
	TArray<FString> HelpRows;
	FBSUIPaint::WrapText(FBSText::Raw(Small.bUpper ? FBSText::Upper(Help) : Help), Small.Font, Right - Left, Paint.GetScale(), 2, HelpRows);
	const bool bTwoRows = HelpRows.Num() > 1;
	const float PurseMiddle = bTwoRows ? 560.f : 566.f;
	Paint.Text(BSLOC("Your purse"), Small, FBox2f(FVector2f(Left, PurseMiddle - 10.f), FVector2f(Left + 160.f, PurseMiddle + 10.f)), Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left);
	PaintSilver(Paint, Sheet.Purse, NameType, Right, PurseMiddle, Style.Color(TEXT("ivory")));
	float HelpY = bTwoRows ? 572.f : 582.f;
	for (const FString& Row : HelpRows)
	{
		Paint.Text(FBSText::Raw(Row), Small, FBox2f(FVector2f(Left, HelpY), FVector2f(Right, HelpY + 18.f)), Style.Color(Note.IsEmpty() ? TEXT("ivory.soft") : TEXT("thread.300")), EBSUIAlign::Left);
		HelpY += Small.LinePx;
	}
}

FReply SBSVendorWindow::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	const UBSItemSubsystem* Items = Subsystem ? UBSItemSubsystem::Get(Subsystem) : nullptr;
	if (!Subsystem || !Items)
	{
		return FReply::Unhandled();
	}
	const FBSUIGroup& Group = Subsystem->GetStyle().Group(GroupName);
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	if (!IsSolidAt(Group, Local))
	{
		return FReply::Unhandled();
	}
	const FBSUIModel& Model = Subsystem->GetModel();
	TakeOpening(Model);
	TArray<FBSVendorOffer> Offers;
	Items->GetVendorStock(Model.ShopNpc, Offers);
	const bool bLeft = MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton;
	const bool bRight = MouseEvent.GetEffectingButton() == EKeys::RightMouseButton;
	if (bLeft && TradeInBox(BSUIWindowCloseButton(FBox2f(FVector2f::ZeroVector, Group.Size)), Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->CloseShop(true);
		return FReply::Handled();
	}
	// A row means the ware painted in it (the wheel may have moved Scroll since, and the stock may have changed).
	for (int32 Row = 0; Row < PaintedWares.Num(); ++Row)
	{
		if (!TradeInBox(WareRow(Group, Row), Local))
		{
			continue;
		}
		const FName Painted = PaintedWares[Row];
		const FBSVendorOffer* Found = Offers.FindByPredicate([Painted](const FBSVendorOffer& Each) { return Each.ItemId == Painted; });
		if (!Found)
		{
			return FReply::Handled();
		}
		const FBSVendorOffer& Offer = *Found;
		if (bLeft)
		{
			Subsystem->PlaySound(TEXT("click"));
			Subsystem->SelectWare(Offer.ItemId);
		}
		else if (bRight)
		{
			// One of it, at once.
			Subsystem->SelectWare(Offer.ItemId);
			Subsystem->BuyFromVendor(Offer.ItemId, 1);
		}
		return FReply::Handled();
	}
	const FBSVendorOffer* Chosen = Offers.FindByPredicate([&Model](const FBSVendorOffer& Each) { return Each.ItemId == Model.ShopSelected; });
	if (!bLeft || !Chosen)
	{
		return FReply::Handled();
	}
	const int32 Most = FMath::Max(Chosen->MaxBuy, 1);
	const int32 Count = FMath::Clamp(Model.ShopCount, 1, Most);
	if (TradeInBox(MinusRect(), Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->SetWareCount(Count - 1);
	}
	else if (TradeInBox(PlusRect(), Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->SetWareCount(FMath::Min(Count + 1, Most));
	}
	else if (TradeInBox(MaxRect(), Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->SetWareCount(Most);
	}
	else if (TradeInBox(BuyRect(Group), Local))
	{
		// The inventory answers a purse too light or a bag too full itself; its answer is the red line.
		Subsystem->BuyFromVendor(Chosen->ItemId, Count);
	}
	return FReply::Handled();
}

FReply SBSVendorWindow::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (const UBSUISubsystem* Subsystem = Owner.Get())
	{
		TakeOpening(Subsystem->GetModel());
	}
	Scroll = FMath::Max(Scroll - FMath::RoundToInt32(MouseEvent.GetWheelDelta()), 0);
	return FReply::Handled();
}

// ---------------------------------------------------------------------------------------------- a trainer

bool SBSTrainerWindow::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return TradeInBox(FBox2f(FVector2f::ZeroVector, Group.Size), Local);
}

namespace
{
	/** A row of the trainer's list: one node, or the two sides of a branch's level (the choice at 6, the talents at 10). */
	struct FTrainerRow
	{
		int32 First = INDEX_NONE;
		int32 Second = INDEX_NONE;
	};

	void TrainerRows(const TArray<FBSTrainerOffer>& Offers, TArray<FTrainerRow>& Out)
	{
		Out.Reset();
		for (int32 Index = 0; Index < Offers.Num(); ++Index)
		{
			const FBSTrainerOffer& Offer = Offers[Index];
			if (!Offer.Branch.IsNone())
			{
				// The other branch's talent of the same level joins this row, if it is already there.
				FTrainerRow* Pair = Out.FindByPredicate([&](const FTrainerRow& Row)
				{
					const FBSTrainerOffer& Other = Offers[Row.First];
					return Row.Second == INDEX_NONE && !Other.Branch.IsNone() && Other.Branch != Offer.Branch && Other.Level == Offer.Level && Other.Kind == Offer.Kind;
				});
				if (Pair)
				{
					Pair->Second = Index;
					continue;
				}
			}
			FTrainerRow Row;
			Row.First = Index;
			Out.Add(Row);
		}
	}

	// The existing trainer transaction checks the price and consumes the book on purchase.
	bool IsSpellbookOffer(const FBSTrainerOffer& Offer)
	{
		return Offer.Kind == TEXT("skill") && Offer.CostSilver > 0 && Offer.State != EBSTrainState::Known;
	}

	FString TrainerKindWord(const FBSTrainerOffer& Offer)
	{
		if (IsSpellbookOffer(Offer))
		{
			return BSLOC("Spellbook");
		}
		if (Offer.Kind == TEXT("rank"))
		{
			return BSLOC("Rank");
		}
		if (Offer.Kind == TEXT("talent"))
		{
			return Offer.BranchName.IsEmpty() ? FString(BSLOC("Talent")) : BSFMT("Talent of {Branch}", { TEXT("Branch"), Offer.BranchName });
		}
		if (Offer.Kind == TEXT("race"))
		{
			return BSFMT("Race ability ({Race}), slot {Slot}", { TEXT("Race"), Offer.BranchName }, { TEXT("Slot"), Offer.Slot });
		}
		return Offer.Slot > 0 ? BSFMT("Skill, slot {Slot}", { TEXT("Slot"), Offer.Slot }) : FString(BSLOC("Skill"));
	}

	FString TrainerStateWords(const FBSTrainerOffer& Offer)
	{
		switch (Offer.State)
		{
		case EBSTrainState::Known: return BSLOC("Known");
		case EBSTrainState::CanLearn:
			if (IsSpellbookOffer(Offer))
			{
				return BSFMT("Buy book for {Price}", FBSPrice::Amount(Offer.CostSilver));
			}
			return Offer.CostSilver > 0 ? BSFMT("Learn: {Price}", FBSPrice::Amount(Offer.CostSilver)) : FString(BSLOC("Learn: free"));
		case EBSTrainState::NeedsFirst: return !Offer.Branch.IsNone() && Offer.Choice.IsNone() ? FString(BSLOC("Choose the way first")) : FString(BSLOC("Learn the one before"));
		case EBSTrainState::OtherBranch: return BSLOC("The other way");
		default: return BSFMT("At level {Level}", { TEXT("Level"), Offer.Level });
		}
	}

	// The trainer's list: rows of 62 on a pitch of 64 from 120 down (a name and two small lines, set 4 higher than they were:
	// the third ran over the lit row's foot, skills-001; tests click the fourth row at 0.532 of the window's height), under the two lines of what he teaches (ServiceTop);
	// the foot keeps 112 (a line and two buttons), and 52 more for the row that undoes the choice when there is one.
	const float TrainerRowTop = 120.f;
	const float TrainerRowHeight = 62.f;
	const float TrainerRowPitch = 64.f;
}

void SBSTrainerWindow::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	const UBSItemSubsystem* Items = Subsystem ? UBSItemSubsystem::Get(Subsystem) : nullptr;
	TArray<FBSTrainerOffer> Offers;
	LearnRows.Reset();
	UndoButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	UndoBranchId = FName();
	if (!Items || Items->GetTrainerOffers(Model.ShopNpc, Offers) != EBSItemResult::Done)
	{
		return;
	}
	FBSUIStyle& Style = Paint.Style;
	const UBSUISettings* Config = UBSUISettings::Get();

	const float Opening = static_cast<float>(Model.Now - Model.ShopChanged) / 0.16f;
	Paint.Alpha *= FMath::Clamp(Opening, 0.f, 1.f);
	Paint.Origin = FVector2f(0.f, 12.f * (1.f - TradeEase(Opening)));

	FString Name = Items->NpcName(Model.ShopNpc);
	FString Trade;
	FBSNpcSpec Person;
	const UBSNpcSubsystem* People = UBSNpcSubsystem::Get(Subsystem);
	if (People && People->GetNpcSpec(Model.ShopNpc, Person))
	{
		Name = Person.Name;
		Trade = Person.Title;
	}
	BSUIPaintWindowFrame(Paint, FBox2f(FVector2f::ZeroVector, Group.Size), Name, Pointer);
	const float Left = 28.f;
	const float Right = Group.Size.X - 28.f;
	const FBSUITypeStyle& Label = Style.Type(TEXT("label"));
	Paint.Text(Trade.IsEmpty() ? FString(BSLOC("Trainer")) : Trade, Label, FBox2f(FVector2f(Left, 66.f), FVector2f(Right - 170.f, 82.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
	Paint.Text(BSFMT("You: level {Level} {Class}", { TEXT("Level"), Model.Player.Level }, { TEXT("Class"), Model.Player.ClassName }), Label, FBox2f(FVector2f(Right - 170.f, 66.f), FVector2f(Right, 82.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Right);

	int32 UndoSilver = 0;
	FString UndoBranch;
	const bool bUndo = Items->GetUndoChoice(Model.ShopNpc, UndoSilver, UndoBranch, &UndoBranchId);
	const float TrainerFootTop = Group.Size.Y - 68.f;
	const FBSUITypeStyle& NameType = Style.Type(TEXT("body.bold"));
	const FBSUITypeStyle& Small = Style.Type(TEXT("small"));

	float ListBottom = TrainerFootTop - 48.f - (bUndo ? 52.f : 0.f);
	TArray<FTrainerRow> Rows;
	TrainerRows(Offers, Rows);
	auto RowsIn = [&](float Bottom) { return FMath::Max(FMath::FloorToInt32((Bottom - TrainerRowTop + (TrainerRowPitch - TrainerRowHeight)) / TrainerRowPitch), 1); };
	int32 Shown = RowsIn(ListBottom);
	if (Rows.Num() > Shown)
	{
		// A list longer than the window keeps a line of its own under it for "the wheel shows the rest"; it was drawn over
		// the undo row's button before (skills-001, the trainer's window at level 10).
		ListBottom -= Small.LinePx + 4.f;
		Shown = RowsIn(ListBottom);
	}
	const bool bNewOpening = PaintedOpening != Model.ShopOpenings;
	if (bNewOpening)
	{
		// A window just opened shows the first row he can learn now, in the list's level order: from the top if it is in
		// view there, else at the top (the judge's look at skills-001: at level 6 the window said "Ready to learn: Follow
		// Through and Unbroken" over six rows of what he knew, the two out of view).
		PaintedOpening = Model.ShopOpenings;
		Scroll = 0;
		for (int32 Row = 0; Row < Rows.Num(); ++Row)
		{
			const FTrainerRow& Each = Rows[Row];
			if (Offers[Each.First].State == EBSTrainState::CanLearn || (Each.Second != INDEX_NONE && Offers[Each.Second].State == EBSTrainState::CanLearn))
			{
				Scroll = Row < Shown ? 0 : Row;
				break;
			}
		}
	}
	Scroll = FMath::Clamp(Scroll, 0, FMath::Max(Rows.Num() - Shown, 0));
	if (bNewOpening && Rows.Num() > Shown && Rows.IsValidIndex(Scroll))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the trainer's window opens at row %d of %d (%s)"), Scroll + 1, Rows.Num(),
			Scroll > 0 ? *Offers[Rows[Scroll].First].SkillId.ToString() : TEXT("its first"));
	}

	// What he teaches, and what is next for the hero: the same words as his map's tooltip and the line over his head.
	FBSUIService Service;
	if (Subsystem->GetService(Model.ShopNpc, Service))   // the copy made with the marks, four times a second
	{
		TArray<FString> ServiceLines;
		ServiceLines.Add(Service.Line);
		if (!Service.ForYou.IsEmpty())
		{
			ServiceLines.Add(Service.ForYou);
		}
		for (int32 Row = 0; Row < ServiceLines.Num() && Row < 2; ++Row)
		{
			const float Y = ServiceTop + Small.LinePx * static_cast<float>(Row);
			Paint.Text(ServiceLines[Row], Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)),
				Style.Color(Row == 0 ? TEXT("ivory.dim") : (Service.bReady ? TEXT("thread.300") : TEXT("ivory"))), EBSUIAlign::Left);
		}
	}

	int32 CanLearn = 0;
	int32 CanLearnAll = 0;
	for (const FBSTrainerOffer& Offer : Offers)
	{
		CanLearn += Offer.State == EBSTrainState::CanLearn ? 1 : 0;
		CanLearnAll += (Offer.State == EBSTrainState::CanLearn && Offer.Choice.IsNone()) ? 1 : 0;
	}

	auto PaintOffer = [&](const FBSTrainerOffer& Offer, const FBox2f& Rect)
	{
		const bool bLearn = Offer.State == EBSTrainState::CanLearn;
		const bool bDim = Offer.State == EBSTrainState::LevelTooLow || Offer.State == EBSTrainState::OtherBranch || Offer.State == EBSTrainState::NeedsFirst;
		const bool bHover = TradeInBox(Rect, Pointer);
		if (bLearn)
		{
			// What he teaches now is lit; the pointer over it lights it more.
			LearnRows.Add(TPair<FName, FBox2f>(Offer.SkillId, Rect));
			Paint.Piece(bHover ? TEXT("plate_row_hover") : TEXT("plate_row_selected"), Rect);
		}
		const float X = Rect.Min.X + 8.f;
		const FBox2f Slot(FVector2f(X, Rect.Min.Y + 8.f), FVector2f(X + 44.f, Rect.Min.Y + 52.f));
		// A rank shows its skill's icon; a talent the icon of the skill it changes, else the class's own.
		const FName* Icon = Config->SkillIcons.Find(Offer.IconOf.IsNone() ? Offer.SkillId : Offer.IconOf);
		Paint.Piece(TEXT("slot_normal"), Slot);
		const FName Art = IsSpellbookOffer(Offer) ? FName(TEXT("icon_ui_book")) : (Icon ? *Icon : Config->DefaultSkillIcon);
		Paint.Piece(Art, Slot.ExpandBy(-3.f), bDim ? FLinearColor(0.3f, 0.31f, 0.36f, 1.f) : FLinearColor::White);
		Paint.Piece(bHover && bLearn ? TEXT("slot_line_hover") : TEXT("slot_line"), Slot);
		if (bDim)
		{
			Paint.Piece(TEXT("icon_lock"), FBox2f(FVector2f(Slot.Max.X - 22.f, Slot.Max.Y - 22.f), FVector2f(Slot.Max.X - 2.f, Slot.Max.Y - 2.f)));
		}
		const float TextLeft = Slot.Max.X + 10.f;
		const float TextRight = Rect.Max.X - 8.f;
		Paint.Text(Offer.Name, NameType, FBox2f(FVector2f(TextLeft, Rect.Min.Y + 1.f), FVector2f(TextRight, Rect.Min.Y + 23.f)), Style.Color(bDim ? TEXT("ivory.faint") : TEXT("ivory")), EBSUIAlign::Left);
		Paint.Text(TrainerKindWord(Offer), Small, FBox2f(FVector2f(TextLeft, Rect.Min.Y + 23.f), FVector2f(TextRight, Rect.Min.Y + 23.f + Small.LinePx)), Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left, false);
		Paint.Text(TrainerStateWords(Offer), Small, FBox2f(FVector2f(TextLeft, Rect.Min.Y + 23.f + Small.LinePx), FVector2f(TextRight, Rect.Min.Y + 23.f + 2.f * Small.LinePx)),
			Style.Color(Offer.State == EBSTrainState::Known ? TEXT("ok") : bLearn ? TEXT("thread.300") : TEXT("ivory.faint")), EBSUIAlign::Left, false);
		if (bHover)
		{
			// What it does in full, with its price, by the window.
			FBSUITooltip Tip;
			Tip.Key = FName(*(TEXT("train_") + Offer.SkillId.ToString()));
			Tip.Title = Offer.Name;
			Tip.Add(TrainerKindWord(Offer), TEXT("thread.300"));
			Tip.Add(Offer.Does, TEXT("ivory"));
			if (IsSpellbookOffer(Offer))
			{
				Tip.Add(BSLOC("Buy this book from your class trainer to learn the spell immediately."));
			}
			Tip.Add(TrainerStateWords(Offer), Offer.State == EBSTrainState::Known ? TEXT("ok") : TEXT("ivory.dim"));
			if (!Offer.Choice.IsNone() && Offer.State == EBSTrainState::CanLearn)
			{
				Tip.Add(BSLOC("Choosing it closes the other way, until a trainer undoes the choice."), TEXT("ivory.dim"), true);
			}
			Tip.Side = 2;
			Tip.Anchor = Paint.ToAbsolute(FBox2f(FVector2f(0.f, Rect.Min.Y), FVector2f(Group.Size.X, Rect.Max.Y)));
			Subsystem->OfferTooltip(Tip);
		}
	};

	for (int32 Row = 0; Row < Shown && Scroll + Row < Rows.Num(); ++Row)
	{
		const FTrainerRow& Each = Rows[Scroll + Row];
		const float Y = TrainerRowTop + TrainerRowPitch * static_cast<float>(Row);
		if (Each.Second == INDEX_NONE)
		{
			PaintOffer(Offers[Each.First], FBox2f(FVector2f(20.f, Y), FVector2f(Group.Size.X - 20.f, Y + TrainerRowHeight)));
			continue;
		}
		// The two ways side by side, "or" between them.
		const float Middle = Group.Size.X * 0.5f;
		PaintOffer(Offers[Each.First], FBox2f(FVector2f(20.f, Y), FVector2f(Middle - 12.f, Y + TrainerRowHeight)));
		PaintOffer(Offers[Each.Second], FBox2f(FVector2f(Middle + 12.f, Y), FVector2f(Group.Size.X - 20.f, Y + TrainerRowHeight)));
		Paint.Text(BSLOC("or"), Small, FBox2f(FVector2f(Middle - 12.f, Y + 20.f), FVector2f(Middle + 12.f, Y + 40.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Centre, false);
	}
	if (Rows.Num() > Shown)
	{
		Paint.Text(BSFMT("{First} to {Last} of {Total}: the wheel shows the rest", { TEXT("First"), Scroll + 1 }, { TEXT("Last"), FMath::Min(Scroll + Shown, Rows.Num()) }, { TEXT("Total"), Rows.Num() }), Small,
			FBox2f(FVector2f(Left, ListBottom + 2.f), FVector2f(Right, ListBottom + 2.f + Small.LinePx)), Style.Color(TEXT("ivory.dim")), EBSUIAlign::Right, false);
	}

	// The row that undoes the choice at level 6.
	if (bUndo)
	{
		const float UndoTop = TrainerFootTop - 48.f - 48.f;
		// The price beside the button, not on it: "Undo the choice: 10 silver" did not fit a half-wide button.
		const float UndoText = UndoTop + 22.f - Small.LinePx;
		Paint.Text(BSFMT("You chose {Branch}.", { TEXT("Branch"), UndoBranch }), Small, FBox2f(FVector2f(Left, UndoText), FVector2f(Group.Size.X * 0.5f - 8.f, UndoText + Small.LinePx)), Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left);
		Paint.Text(BSFMT("To undo it: {Price}.", FBSPrice::Amount(UndoSilver)), Small, FBox2f(FVector2f(Left, UndoText + Small.LinePx), FVector2f(Group.Size.X * 0.5f - 8.f, UndoText + 2.f * Small.LinePx)), Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left);
		UndoButton = FBox2f(FVector2f(Group.Size.X * 0.5f, UndoTop), FVector2f(Group.Size.X - 20.f, UndoTop + 44.f));
		BSUIPaintButton(Paint, UndoButton, BSLOC("Undo the choice"), Pointer, true, false);
	}

	// The foot: what there is to do, Learn all, Goodbye.
	const float Middle = Group.Size.X * 0.5f;
	Paint.Fill(FBox2f(FVector2f(20.f, TrainerFootTop - 44.f), FVector2f(Group.Size.X - 20.f, TrainerFootTop - 43.f)), Style.Color(TEXT("thread.400"), 0.26f));
	// (What is next when there is nothing to learn now is said at the top: items-001.)
	const FString Words = CanLearn > CanLearnAll ? FString(BSLOC("Choose your way at level 6: click one of the two."))
		: CanLearn > 0 ? FString(BSLOC("Click a lit row to learn it."))
		: FString();
	Paint.Text(Words, Small, FBox2f(FVector2f(Left, TrainerFootTop - 34.f), FVector2f(Right, TrainerFootTop - 14.f)), Style.Color(CanLearn > 0 ? TEXT("thread.300") : TEXT("ivory.dim")), EBSUIAlign::Left);
	LearnAllButton = FBox2f(FVector2f(20.f, TrainerFootTop), FVector2f(Middle - 8.f, TrainerFootTop + 44.f));
	LeaveButton = FBox2f(FVector2f(Middle + 8.f, TrainerFootTop), FVector2f(Group.Size.X - 20.f, TrainerFootTop + 44.f));
	BSUIPaintButton(Paint, LearnAllButton, BSLOC("Learn all"), Pointer, CanLearnAll > 0, true);
	BSUIPaintButton(Paint, LeaveButton, BSLOC("Goodbye"), Pointer, true, false);
}

FReply SBSTrainerWindow::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	Scroll = FMath::Max(Scroll - FMath::RoundToInt32(MouseEvent.GetWheelDelta()), 0);
	return FReply::Handled();
}

void SBSTrainerWindow::OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	if (TradeInBox(BSUIWindowCloseButton(FBox2f(FVector2f::ZeroVector, Group.Size)), Local) || TradeInBox(LeaveButton, Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->CloseShop(true);
		return;
	}
	if (UndoButton.Max.X > UndoButton.Min.X && TradeInBox(UndoButton, Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->UndoTrainerChoice(UndoBranchId);
		return;
	}
	if (TradeInBox(LearnAllButton, Local))
	{
		if (LearnRows.Num() > 0)
		{
			Subsystem->PlaySound(TEXT("click"));
			Subsystem->LearnFromTrainer(NAME_None);
		}
		return;
	}
	for (const TPair<FName, FBox2f>& Row : LearnRows)
	{
		if (TradeInBox(Row.Value, Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			Subsystem->LearnFromTrainer(Row.Key);
			return;
		}
	}
}
