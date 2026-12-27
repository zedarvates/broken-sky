#pragma once

#include "CoreMinimal.h"
#include "BSDevSubsystem.h"
#include "Widgets/SLeafWidget.h"

/**
 * The admin panel's window: the interface's own frame, buttons and type (the kit, as the menu draws them), the pages'
 * tabs down its left side, the page's sections and buttons at the right, the last answer at its foot. It is as big
 * as the window and no bigger, so the world and the interface round it take the mouse as before. Laid out in the
 * interface's design pixels at the interface's scale. A click acts at once, as the menu's buttons do.
 */
class SBSDevPanel : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBSDevPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UBSDevSubsystem* InOwner);

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyChar(const FGeometry&, const FCharacterEvent& Event) override;
	virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override;
	virtual void OnFocusLost(const FFocusEvent& Event) override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/** Viewport units a design pixel. */
	float GetInnerScale() const { return Inner; }
	void OnPageChanged();
	/** The window opens or closes: no press of before is its own any more. */
	void ForgetPress() { PressedHere.Reset(); Addons.Reset(); BuiltPage = INDEX_NONE; }
	/** The middle of the button or tab with these words, on the desktop; it is scrolled into sight first. */
	bool FindButton(const FString& Words, FVector2f& OutAbsolute, FString& OutLabel);

private:
	enum class EKind : uint8 { Tab, Button, Close, Addon };
	mutable TSharedPtr<class FBSDevAddons> Addons;
	struct FItem
	{
		EKind Kind = EKind::Button;
		FBox2f Rect = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
		int32 Index = 0;
		FBSDevButton Button;
		/** The label of the row it stands on (a race, a quest, a tour's stop), for a test's "Row: Button". */
		FString RowLabel;
		bool bShown = true;
	};
	enum class EText : uint8 { Group, Title, Note, Label, RowNote, TallLabel, TallNote, Fact, Value };
	struct FTextItem
	{
		EText Kind = EText::Label;
		FBox2f Rect = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
		FString Text;
	};

	void Refresh(bool bForce) const;
	void Layout() const;
	FGeometry DesignGeometry(const FGeometry& Geometry) const;
	FVector2f ToDesign(const FGeometry& Geometry, const FVector2D& ScreenPosition) const;
	FBox2f ContentBox() const;
	void Activate(const FItem& Item);
	/** What names one item and no other: its row, its words and the line it sends (every tour row says "Set it up"). */
	static FString ItemKey(const FItem& Item);

	TWeakObjectPtr<UBSDevSubsystem> Owner;
	float Inner = 1.f;
	mutable float Scroll = 0.f;
	mutable TArray<FBSDevSection> Sections;
	mutable double BuiltAt = -1000.0;
	mutable int32 BuiltPage = INDEX_NONE;
	mutable TArray<FItem> Items;
	mutable TArray<FTextItem> Texts;
	mutable TArray<FBox2f> Rules;
	mutable float ContentHeight = 0.f;
	/** The buttons whose press began on the window: each one's release is the window's too; any other goes on to the game. */
	TSet<FKey> PressedHere;
};
