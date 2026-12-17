// Player-to-player trade overlay (Mission M6): incoming trade invite prompt and two-column active trade window.
// Server authority and state live in Net/BSNetP2PTrade.h (UBSP2PTradeSubsystem).
#pragma once

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

class UBSUISubsystem;

/**
 * Full-viewport Slate layer for player-to-player trade:
 *  - Shows a centered Accept / Decline dialog while an incoming invite is pending.
 *  - Shows the two-column trade window (your offer, partner's offer, silver controls, tradable bag picker,
 *    Lock / Confirm / Cancel) while a P2P trade session is active.
 *  - Passes clicks outside the window through to underlying HUD widgets via BSUIPressUnder.
 */
class SBSP2PTradeLayer : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBSP2PTradeLayer) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UBSUISubsystem* InOwner) { Owner = InOwner; }

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override { return Press(MyGeometry, MouseEvent, false); }
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override { return Press(MyGeometry, MouseEvent, true); }

private:
	struct FBagPickBox
	{
		FBox2f Rect;
		int32 BagSlot = INDEX_NONE;
		FName ItemId;
		int32 StackCount = 0;
		int32 OfferedCount = 0;
	};

	struct FOwnOfferBox
	{
		FBox2f Rect;
		int32 BagSlot = INDEX_NONE;
		FName ItemId;
	};

	struct FSilverBtnBox
	{
		FBox2f Rect;
		int32 Delta = 0;
		bool bClear = false;
	};

	FReply Press(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent, bool bSlateDouble);

	TWeakObjectPtr<UBSUISubsystem> Owner;

	// Hit boxes populated in OnPaint in design-scaled local coordinates.
	mutable FBox2f Frame = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable bool bPaintedInvite = false;
	mutable bool bPaintedActive = false;
	mutable double InviteShownAt = 0.0;
	mutable FString InviteShownFrom;

	mutable FBox2f InviteAcceptBtn = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f InviteDeclineBtn = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);

	mutable FBox2f CloseBtn = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f LockBtn = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f ConfirmBtn = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f CancelBtn = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);

	mutable TArray<FOwnOfferBox> OwnOfferBoxes;
	mutable TArray<FBagPickBox> BagPickBoxes;
	mutable TArray<FSilverBtnBox> SilverBtnBoxes;
};
