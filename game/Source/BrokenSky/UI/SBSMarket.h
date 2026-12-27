#pragma once
#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"
#include "BSNetP2PTrade.h"

class UBSUISubsystem;

class SBSMarket : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBSMarket) {}
	SLATE_END_ARGS()
	void Construct(const FArguments&, UBSUISubsystem* InOwner) { Owner = InOwner; }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(960, 574); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
	virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
	virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override;
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyChar(const FGeometry&, const FCharacterEvent&) override;
	virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override;
private:
	enum class EHit { Close, Tab, Refresh, Search, Clear, Star, Sort, Page, Select, Suggest, Price, Quantity, Duration, Action };
	using FBSMarketLot = UBSP2PTradeSubsystem::FBSMarketLot;
	struct FHit { FBox2f Rect; EHit Kind; int32 Value; FBSMarketLot Lot; };
	TWeakObjectPtr<UBSUISubsystem> Owner;
	mutable TArray<FHit> Hits;
	mutable int32 Opening = -1, Tab = 0, Offset = 0, Hours = 8;
	mutable FBSMarketLot Selected;
	mutable bool bConfirm = false, bEditing = false;
	bool bDescending = false;
	TSet<FName> Favorites;
};
