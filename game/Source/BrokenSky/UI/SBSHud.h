#pragma once

#include "CoreMinimal.h"
#include "BSUIPaint.h"
#include "BSUISubsystem.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "UObject/StrongObjectPtr.h"

class UTexture2D;

enum class EBSKey : uint8;

class SConstraintCanvas;
class SEditableText;

/** Declares a HUD part's Slate arguments and its Construct, which only remembers who owns it and which group it draws. */
#define BS_HUD_PART(ClassName) \
public: \
	SLATE_BEGIN_ARGS(ClassName) {} \
	SLATE_END_ARGS() \
	void Construct(const FArguments& InArgs, UBSUISubsystem* InOwner, FName InPart, FName InGroup) { Init(InOwner, InPart, InGroup); }

/** A health or resource bar's motion: a loss drops at once and leaves a white trail that shrinks; a gain grows. */
struct FBSBarMotion
{
	float Shown = 1.f;
	float TrailFrom = 1.f;
	double TrailStart = -1000.0;
	float GrowFrom = 1.f;
	double GrowStart = -1000.0;
	bool bStarted = false;

	/** Take the new fraction; returns the fraction to draw now. OutTrail is the white trail's right end and its alpha. */
	float Update(float Fraction, double Now, float& OutTrailEnd, float& OutTrailAlpha);
};

/**
 * One group of the HUD: a leaf widget that paints its group of the layout sheet in design pixels.
 * It takes the mouse only where it is solid (its plate), so the world behind the rest can still be clicked.
 */
class SBSHudPart : public SLeafWidget
{
public:
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	FName GetPartName() const { return Part; }
	FName GetGroupName() const { return GroupName; }

	/** Is this desktop point on the part where it is solid (where a click is the HUD's)? The cursor asks (SBSHudEmotes.cpp). */
	bool IsSolidUnder(const FVector2f& Absolute) const;

	/** Where the part draws on this frame, in its group's own design pixels (none when it draws nothing): the room a
	 *  speech bubble keeps out of (SBSWorldLayer::LayOut). The whole group unless a part knows better. */
	virtual void Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const;

protected:
	void Init(UBSUISubsystem* InOwner, FName InPart, FName InGroup);

	/** Draw the group. Local is the pointer in the group's design pixels (far away when the pointer is elsewhere). */
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const = 0;

	/** False skips painting altogether (no target, no cast). */
	virtual bool WantsPaint(const FBSUIModel& Model) const { return true; }

	/** True where a click belongs to the HUD and must not reach the world. */
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const;

	/** A click on a solid point. */
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) {}

	TWeakObjectPtr<UBSUISubsystem> Owner;
	FName Part;
	FName GroupName;
};

/** The player's unit frame (hud.player) and the target's (hud.target). */
class SBSUnitFrame : public SBSHudPart
{
	BS_HUD_PART(SBSUnitFrame)
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
private:
	bool IsTargetFrame() const;
	mutable FBSBarMotion HealthMotion;
	mutable FString LastUnitName;
};

/**
 * The action bar: twelve slots with their keys, the experience bar, the two stars. A click uses a place when the left
 * button is let go over the place it was pressed on; pressed and moved more than BarDragPixels, the place is dragged
 * instead (onto another place, or off the bar to clear it), and nothing is used (BSUIActionBar.cpp).
 */
class SBSActionBar : public SBSHudPart
{
	BS_HUD_PART(SBSActionBar)
public:
	/** Draws one slot of any size: empty, or icon with cooldown, key, count and state. Shared with the small bar. */
	static void PaintSlot(FBSUIPaint& Paint, const FBox2f& Rect, const FBSUIActionSlot& Slot, bool bHover, double Now);
	/** A place's rectangle in the group's design pixels. */
	static FBox2f SlotRect(const FBSUIGroup& Group, int32 Index);
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
private:
	int32 PlaceAt(const FBSUIGroup& Group, const FVector2f& Local) const;
	/** The place the left button went down on (-1 none), where, and whether it became a drag. */
	int32 PressedPlace = INDEX_NONE;
	FVector2f PressedLocal = FVector2f::ZeroVector;
	bool bDragging = false;
};

/** The small bar: the mount (a working button) and the glider (not in the game yet). */
class SBSMountBar : public SBSHudPart
{
	BS_HUD_PART(SBSMountBar)
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
private:
	static FBox2f SlotRect(const FBSUIGroup& Group, int32 Index);
};

/** The cast bar: shown while a cast runs and for a moment after it ends. */
class SBSCastBar : public SBSHudPart
{
	BS_HUD_PART(SBSCastBar)
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override { return false; }
};

/** The minimap: the zone map through a disc, north up, the player's arrow, dots for other players, the zone's name, the clock. */
class SBSMinimap : public SBSHudPart
{
	BS_HUD_PART(SBSMinimap)
public:
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
};

/** Received mail, from the round button under the day's mark. There is no post yet: the plate says so. */
class SBSMailWindow : public SBSHudPart
{
	BS_HUD_PART(SBSMailWindow)
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
};

/** The banner in the upper middle: the zone and the place the player came into. */
class SBSBanner : public SBSHudPart
{
	BS_HUD_PART(SBSBanner)
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override { return false; }
};

/** The one line for "cannot do that". */
class SBSErrorLine : public SBSHudPart
{
	BS_HUD_PART(SBSErrorLine)
	virtual void Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override { return false; }
};

/** The party's frames under the player's own: portrait and level, name, class, health; a click makes the member the target. */
class SBSPartyFrames : public SBSHudPart
{
	BS_HUD_PART(SBSPartyFrames)
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
};

// Each frame has its own row. Their footprint is only the occupied cells.
class SBSBlessings : public SBSHudPart
{
	BS_HUD_PART(SBSBlessings)
public:
	static void PaintIcon(FBSUIPaint& Paint, const FBSUIStatus& One, const FBox2f& Rect, bool bHover);
	static float PartyShift(FBSUIStyle& Style, const FBSUIModel& Model);
	virtual void Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const override;
protected:
	const TArray<FBSUIStatus>& Effects(const FBSUIModel& Model) const;
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
};

/** One line of first-time help over the cast bar's place: it comes by itself and leaves by itself. */
class SBSHelpLine : public SBSHudPart
{
	BS_HUD_PART(SBSHelpLine)
	virtual void Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override { return false; }
};

/** True if the kit lists this piece and its picture loads (the imported texture or the kit's PNG file). It never adds an
 *  unknown id to the style, as FBSUIStyle::Piece does. */
bool BSUIPieceDrawable(class FBSUIStyle& Style, FName Id);

/** The piece a mark is drawn with on the minimap and the map (UBSUISettings::MapMarkPieces), or the model's own where
 *  the replacement is not drawable. BSUIMapPieceIn takes the replacements from Pieces (the check BSUIExpect mappiece). */
FName BSUIMapPiece(class FBSUIStyle& Style, FName Piece);
FName BSUIMapPieceIn(class FBSUIStyle& Style, FName Piece, const TMap<FName, FName>& Pieces);

/** A mark of the minimap or the map at a point: a quest's marker, a goal's pin, a vendor's disc, the trainer's sign. Fade
 *  below 1 draws it fainter (the other marks under the destinations on the map of a travel sign; travel-001). */
void BSUIPaintMapMark(FBSUIPaint& Paint, const struct FBSUIMapMark& Mark, const FVector2f& At, float Size, float Fade = 1.f);

/** A ground to hunt or gather in: a soft gold circle of Radius design pixels at At; with ClipRadius above 0 only its part
 *  inside that disc (the minimap), with ClipRect only its part inside that rectangle (the map's picture). Tall: how many
 *  times as far a centimetre reaches down the picture as across it (1 on the minimap, whose scale is one both ways; on
 *  the map the picture's own two scales, so a picture not of the plan's shape still draws the ground true). */
void BSUIPaintMapArea(FBSUIPaint& Paint, const FVector2f& At, float Radius, const FVector2f& ClipCentre = FVector2f::ZeroVector, float ClipRadius = 0.f, const FBox2f* ClipRect = nullptr,
	float Tall = 1.f);

/** A toast under the top of the screen: an icon, a title and a line of small news. */
class SBSToast : public SBSHudPart
{
	BS_HUD_PART(SBSToast)
	virtual void Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override { return false; }
};

/**
 * The round micromenu at the bottom right (WoW's): character, skills, quests, map, bag, admin and settings. Which
 * buttons there are, in which order, comes from data: Content/BrokenSky/Data/ui_menu.json, replaced by the player's
 * own Saved/UI/ui_menu.json when he has one; see FMenuButton in SBSHudWindows.cpp.
 */
class SBSMenuBar : public SBSHudPart
{
	BS_HUD_PART(SBSMenuBar)
	void ArrangeButtons(const FBSUIGroup& Group, FVector2f Design, TArrayView<FBox2f> Obstacles);
	FBox2f Bounds = FBox2f(ForceInit);
	float Pitch = 0.f;
	virtual void Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
private:
	FBox2f ButtonRect(int32 Index) const;
	int32 ButtonAt(const FVector2f& Local) const;
	int32 ButtonCount = 0;
};

/** Immutable presentation for a server snapshot. The grid is a layout, not a capacity claim. */
struct FBSBagReview
{
	TArray<FBSUIBagSlot> Slots;
	TArray<FName> Worn;
	FString Silver;
	int32 Used = 0;
};

/** The bag: five by four slots and the purse. A slot's tooltip says what it holds; a drag moves or stacks. */
class SBSBagWindow : public SBSHudPart
{
	BS_HUD_PART(SBSBagWindow)
public:
	static void PaintContents(FBSUIPaint& Paint, const FBSUIGroup& Group, const FBSUIBag& Bag,
		const FBSBagReview* Review, const UBSUISubsystem* Subsystem, const FBSUIModel* Model,
		const FVector2f& Pointer, int32 HeldSlot);
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
private:
	friend class SBSOdycerBag;
	static FBox2f WornRect(const FBox2f& Money, int32 Count, int32 Index);
	static FBox2f SlotRect(const FBSUIGroup& Group, int32 Index);
	static FBox2f CloseRect(const FBSUIGroup& Group);
	static int32 SlotAt(const FBSUIGroup& Group, const FVector2f& Local, int32 Count);
	/** The slot an item is being dragged from, -1 for none. */
	int32 DragFrom = INDEX_NONE;
	/** The slot the right button is held on at a trader (the sell hold, BSUIActionBar.cpp), -1 for none. */
	int32 RightFrom = INDEX_NONE;
public:
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
};

/**
 * The skills window (P) shows passives, one tab per class branch and the full list of actions.
 * Only learned actions can be dragged onto the bar.
 */
class SBSSkillsWindow : public SBSHudPart
{
	BS_HUD_PART(SBSSkillsWindow)
public:
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
private:
	int32 BookTab = 0;
	int32 BookPage = 0;
	/** Index in the original skill list, independent of the visible cell. */
	FName PressedSkill;
	int32 PressedRow = INDEX_NONE;
	FVector2f PressedLocal = FVector2f::ZeroVector;
	bool bDragging = false;
};

struct FBSVendorOffer;

/** Display values only. The caller owns prices, selection and transactions. */
struct FBSVendorSheet
{
	FString Name, Trade, Purse, Note;
	FName Selected;
	int32 Count = 1;
	bool bSingleUnit = false;
	bool bPending = false;
	bool bCanSell = false;
	FString Sale;
};

/** A vendor's window (win.left): the stock with its prices, the ware chosen and how many, the purse. A right click on a ware buys one. */
class SBSVendorWindow : public SBSHudPart
{
	BS_HUD_PART(SBSVendorWindow)
public:
	static void PaintStock(FBSUIPaint& Paint, const FBSUIGroup& Group, const FVector2f& Pointer,
		const FBSUIBag& Bag, const TArray<FBSVendorOffer>& Offers, const FBSVendorSheet& Sheet,
		const UBSUISubsystem* Subsystem, int32 FirstRow, TArray<FName>* OutPainted);
	static FBox2f StockRow(const FBSUIGroup& Group, int32 Index);
	static FBox2f BuyButton(const FBSUIGroup& Group);
	static FBox2f SellButton(const FBSUIGroup& Group);
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
private:
	/** A new opening (FBSUIModel::ShopOpenings) starts at the top of its list with no row painted yet. */
	void TakeOpening(const FBSUIModel& Model) const;
	/** The first ware shown (the mouse wheel moves it when there are more than the window holds). */
	mutable int32 Scroll = 0;
	/** Which opening the window painted is (FBSUIModel::ShopOpenings): a new one starts at the top of the list. */
	mutable int32 PaintedOpening = -1;
	/** The wares the last paint drew, row by row: a click acts on the ware it saw, not on what Scroll says now. */
	mutable TArray<FName> PaintedWares;
};

/**
 * A trainer's window (win.left): the class's four skills and its tree (task skills-001: the skills of slots 5 and 6,
 * the ranks and the talents, by level, each with its price), which are known, which he teaches now and which come
 * later. The two sides of the level 6 choice stand side by side in one row; once one is chosen a row at the foot
 * undoes it for silver. The mouse wheel moves the list when it is longer than the window.
 */
class SBSTrainerWindow : public SBSHudPart
{
	BS_HUD_PART(SBSTrainerWindow)
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
private:
	// What the last painting showed, for the clicks.
	mutable TArray<TPair<FName, FBox2f>> LearnRows;
	mutable FBox2f LearnAllButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f LeaveButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f UndoButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	/** The way the undo button drawn last stands for: a click on it undoes this way and no other. */
	mutable FName UndoBranchId;
	/** The first row shown. */
	mutable int32 Scroll = 0;
	/** Which opening the window painted is (FBSUIModel::ShopOpenings): a new one scrolls to what he can learn. */
	mutable int32 PaintedOpening = -1;
};

/** The zone's map over the whole picture: the map's painting, the names of its regions and landmarks, the hero's arrow. */
class SBSMapWindow : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBSMapWindow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UBSUISubsystem* InOwner) { Owner = InOwner; }

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override { return OnMouseButtonDown(MyGeometry, MouseEvent); }
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;

	/** The button "Whole map" in the picture's top right corner (shown only when zoomed in), in the window's design pixels. */
	static FBox2f WholeMapButton(const FBox2f& Picture);

private:
	/** The window's rectangle in this widget's design pixels: the sheet's size, centred. */
	FBox2f WindowRect(const FGeometry& Geometry) const;
	/** The map's picture (win.map's part "map") in this widget's design pixels. */
	FBox2f PictureRect(const FGeometry& Geometry) const;

	TWeakObjectPtr<UBSUISubsystem> Owner;
	/** The left button went down on the picture (where, and where the pointer was last), and whether it became a drag:
	 *  a press that moves less than UBSUISettings::MapDragPixels is a click on the release. */
	bool bPressed = false;
	bool bDragging = false;
	FVector2f PressedLocal = FVector2f::ZeroVector;
	FVector2f LastLocal = FVector2f::ZeroVector;
};

/** A window's close button (24 px, 14 in from the top right), and its plate with the title and the rule: shared by every window.
 *  TitleClearOf: what stands at the header's left ends there (FBSUIPaint::WindowHeader's ClearOf). */
FBox2f BSUIWindowCloseButton(const FBox2f& Frame);
void BSUIPaintWindowFrame(FBSUIPaint& Paint, const FBox2f& Frame, const FString& Title, const FVector2f& Pointer, float TitleClearOf = 0.f);

/**
 * An item's quality on its icon (task bag-001): the slot's inner edge in the quality's colour (FBSUIItem::QualityToken,
 * the tooltip name's colour), inside the slot's gold line and over the icon's outer few pixels. Common, and no token,
 * draw nothing: the plain gold line is common. Paint it after the icon and before the slot's line and any count, so
 * that the line, the hover and the numbers stay on top. Every place an item shows as an icon calls this.
 */
void BSUIPaintItemQuality(FBSUIPaint& Paint, const FBox2f& Slot, FName QualityToken);
/** The colour BSUIPaintItemQuality paints for a quality token; false for common, a quest's thing and none (no edge is painted). */
bool BSUIItemQualityColor(const FBSUIStyle& Style, FName QualityToken, FLinearColor& OutColor);

/** A button of the kit with its words (gold for the one that goes on, grey for one that answers nothing). */
void BSUIPaintButton(FBSUIPaint& Paint, const FBox2f& Rect, const FString& Words, const FVector2f& Pointer, bool bEnabled, bool bPrimary);

/** The quest tracker on the HUD (hud.tracker): text on the world over a shade, from the quests' own lines. */
class SBSQuestTracker : public SBSHudPart
{
	BS_HUD_PART(SBSQuestTracker)
	virtual void Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
	mutable TArray<TPair<FName, FBox2f>> QuestHits;
	/** How far down its rows reached on the last frame, in the group's design pixels. */
	mutable float DrawnBottom = 0.f;
};

/** The window a person opens (win.left): an offer, a reminder or a hand-in, with its buttons. */
class SBSQuestWindow : public SBSHudPart
{
	BS_HUD_PART(SBSQuestWindow)
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
public:
	virtual void Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const override;
private:
	/** How tall the window was drawn: it grows with the quest's words inside its group (win.quest). */
	mutable float ShownHeight = 0.f;
	/** The quest window's width as it was drawn (wider than win.left for a text that needs more rows than the screen has). */
	mutable float ShownWidth = 0.f;
	/** The widest the window has been for the talk that is open (ShownKey): it does not get narrower while it is open. */
	mutable float KeptWidth = 0.f;
	/** The reward clicked; none takes the one made for the hero's class. */
	mutable int32 Choice = INDEX_NONE;
	// What the last painting showed, for the clicks.
	mutable FName ShownKey;
	mutable int32 ShownKind = 0;
	mutable int32 ShownChoice = INDEX_NONE;
	mutable int32 ChoiceCount = 0;
	mutable TArray<FBox2f> ChoiceRects;
	mutable FBox2f FirstButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f SecondButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	/** The person also sells or teaches: a third button over the two opens that window. Empty for anyone else. */
	mutable FBox2f TradeButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FName ShownNpc;
	/** A person who asks for a thing of the bag (quests-002): what may be given, the one clicked, their slots. */
	mutable bool bShownGives = false;
	mutable TArray<FName> GiveIds;
	mutable int32 GiveChoice = 0;
	mutable int32 ShownGiveChoice = INDEX_NONE;
	mutable TArray<FBox2f> GiveRects;
	/** A thing's loot (the treasure's chest): "Take all" and "Leave it". */
	mutable bool bShownLoot = false;
	/** The person asks the hero to choose (quests-002: the swindler's table, his plea): a button an answer. */
	mutable bool bShownChoice = false;
	mutable int32 ShownChoices = 0;
};

/** The quest log (L, win.log): the list at the left, the open quest on its sheet at the right. */
class SBSQuestLog : public SBSHudPart
{
	BS_HUD_PART(SBSQuestLog)
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
private:
	mutable FName Selected;
	mutable TArray<TPair<FName, FBox2f>> Rows;
	mutable FBox2f RouteButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f AbandonButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	FName AbandonAsked;
	double AbandonAskedAt = -1000.0;
};

/**
 * The atlas, opened from the adventure guide. The quest log's place: a list of pages at the left (chronicle,
 * record, standing, trades, talents, the road) and the page on the sheet at the right.
 */
class SBSAtlasWindow : public SBSHudPart
{
	BS_HUD_PART(SBSAtlasWindow)
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyChar(const FGeometry&, const FCharacterEvent& Event) override;
	virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override;
	virtual void OnFocusLost(const FFocusEvent& Event) override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
private:
	mutable TArray<FBox2f> PageBoxes;
	void PaintAchievements(FBSUIPaint& Paint, const FBSUIModel& Model, const FBox2f& List, const FBox2f& Sheet, const FVector2f& Pointer) const;
	enum class ERecordAction : uint8 { Tab, Filter, Search, Clear, Previous, Next, Atlas };
	struct FRecordHit { FBox2f Rect; ERecordAction Action; int32 Index; };
	mutable TArray<FRecordHit> RecordHits;
	mutable double RecordOpened = -1.;
	mutable int32 RecordTab = 0;
	mutable int32 RecordFilter = 0;
	mutable int32 RecordOffset = 0;
	mutable FString RecordSearch;
	bool bSearching = false;
	mutable TArray<TPair<FName, FBox2f>> RoadRows;
	mutable FName RoadQuest;
};

/** The choice of a mount at the paddock gate (win.left): the design's six; the ones in the stable can be taken. */
class SBSMountWindow : public SBSHudPart
{
	BS_HUD_PART(SBSMountWindow)
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
private:
	mutable TArray<FBox2f> Rows;
	mutable FBox2f LeaveButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
};

/**
 * The guild ledger at the Bannerhouse (win.left): the guilds of the design, each with its colours, its motto and how
 * many are in it; a click chooses one and Join signs under it. Below them a field for the name of a guild of his own
 * (it takes the keys when clicked: letters and spaces) and Found. In a guild already, the window says which.
 */
class SBSGuildWindow : public SBSHudPart
{
	BS_HUD_PART(SBSGuildWindow)
public:
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnKeyChar(const FGeometry& MyGeometry, const FCharacterEvent& InCharacterEvent) override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual void OnFocusLost(const FFocusEvent& InFocusEvent) override;
protected:
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
private:
	mutable TArray<FBox2f> Rows;
	mutable FBox2f Field = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f FoundButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f JoinButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f LeaveButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	/** A member's "Leave guild" (LeaveButton above is the window's Close / Not now). */
	mutable FBox2f QuitGuildButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	/** The click just handled was on the name's field: the widget takes the keys. */
	bool bTakeKeys = false;
};

/**
 * A village's notice board (win.quest; board-001): three notices pinned on it, each with what it asks, the count,
 * where, whom to report to and what it pays, and Take; Take all beside Close (board-002). A notice taken stays in its
 * place, marked.
 */
class SBSBoardWindow : public SBSHudPart
{
	BS_HUD_PART(SBSBoardWindow)
protected:
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
private:
	mutable TArray<FBox2f> TakeButtons;
	/** The board's place of each button's notice. */
	mutable TArray<int32> TakePlaces;
	mutable FBox2f TakeAllButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f LeaveButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable float ShownHeight = 0.f;
};

/** quests-002: the pictures of a thing of the bag (the treasure map: the world's map with its cross, the hand-drawn sketch). */
class SBSPictureWindow : public SBSHudPart
{
	BS_HUD_PART(SBSPictureWindow)
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
private:
	/** The pictures' brushes and their textures, kept while the window lives (loaded when first shown). */
	mutable TMap<FSoftObjectPath, FSlateBrush> Brushes;
	mutable TArray<TStrongObjectPtr<UTexture2D>> Textures;
	mutable FBox2f Shown = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f CloseButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
};

/** The secret demon's pentagram (demon-001): a window of question marks only, and Close. */
class SBSDemonRiddleWindow : public SBSHudPart
{
	BS_HUD_PART(SBSDemonRiddleWindow)
protected:
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
private:
	mutable FBox2f Frame = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f LeaveButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
};

/** The demon's reward (demon-001): his weapon for the hero's class, or his necklace, each with its tooltip; no Close. */
class SBSDemonChoiceWindow : public SBSHudPart
{
	BS_HUD_PART(SBSDemonChoiceWindow)
protected:
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
	virtual void OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent) override;
private:
	mutable FBox2f Frame = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FBox2f Buttons[2] = { FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector), FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector) };
	mutable bool bChosen = false;
	/** When the choice was clicked: with no answer from the rules in 3 s (a give that failed, a word lost) the buttons
	 *  are offered again. */
	mutable double ChosenAt = 0.0;
};

/** The red notice when all is ready for the summoning (demon-001): big, red, in the middle above the hero, for a while. */
class SBSDemonOmen : public SBSHudPart
{
	BS_HUD_PART(SBSDemonOmen)
protected:
	virtual bool WantsPaint(const FBSUIModel& Model) const override;
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override { return false; }
};

/** The character window (C): who the hero is, what he carries, his numbers. */
class SBSCharacterWindow : public SBSHudPart
{
	BS_HUD_PART(SBSCharacterWindow)
public:
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
protected:
	virtual void PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const override;
	virtual bool IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const override;
public:
	static void PaintSheet(FBSUIPaint& Paint, const FBSUIGroup& Group, const FVector2f& Pointer,
		const FBSUICharacterSheet& Sheet, const FBSUIUnitState& Player, const FBSUIBag& Bag,
		const FString& Money, const UBSUISubsystem* Subsystem, int32 HeldIndex);
	/** Two columns in inventory order. */
	static FBox2f WornRect(const FBSUIGroup& Group, int32 Index, int32 SideCount = 0);
	static int32 WornAt(const FBSUIGroup& Group, const FVector2f& Local, int32 SideCount = 0);
private:
	/** Index of the dragged piece, or INDEX_NONE. */
	int32 DragFrom = INDEX_NONE;
};

/**
 * A spyglass's lens over the whole picture (UBSSpyglassSubsystem; Ilyra's glass on the Long Look): black outside a round
 * hole with a brass rim, a mark in the middle that fills while a sight is held there, the sight's line when it is found,
 * how many are found, and the keys. It takes no click: the mouse is the play camera's, which turns the glass.
 */
class SBSSpyglassLayer : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBSSpyglassLayer) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UBSUISubsystem* InOwner) { Owner = InOwner; }

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	TWeakObjectPtr<UBSUISubsystem> Owner;
};

/**
 * The menu (Escape) and the settings it opens, over the whole picture: a scrim and one window in the middle.
 * The settings have two tabs on the header's rule (UBSUISubsystem's model keeps which is open): General, the
 * sliders and tick boxes the window always had (the interface's size, the five volumes of the audio subsystem, the
 * game's three switches), and Graphics, the quality preset, its nine groups and the display (UBSGraphicsSubsystem).
 */
class SBSPauseLayer : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBSPauseLayer) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UBSUISubsystem* InOwner) { Owner = InOwner; }

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override { return OnMouseButtonDown(MyGeometry, MouseEvent); }
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	/** A drag that loses the mouse ends where it is (the judge's read, controls-001). */
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;

	/**
	 * For a test's click (BSKeysClick): the middle of an action's key button in the Controls tab, as a share of a
	 * settings window of this size, after the list is scrolled to show its row. False for an action with no row.
	 */
	static bool ControlsKeyShare(const FVector2f& WindowSize, EBSKey Key, int32 Place, FVector2f& OutShare);
	/** The middle of "Reset to defaults", the same way. */
	static FVector2f ControlsResetShare(const FVector2f& WindowSize);

private:
	double GuideOpenedFor = -1.;
	double LanguagesOpenedFor = -1.;
	FBox2f WindowRect(const FGeometry& Geometry) const;
	/** A setting as a share of its slider, 0 to 1. */
	float GetSetting(int32 Row) const;
	void ApplySetting(int32 Row, float Value, bool bFinal);

	// --- SBSHudControls.cpp: the settings' Controls tab (controls-001)
	void PaintControls(FBSUIPaint& Paint, FBSUIStyle& Style, const FBox2f& Window, const FVector2f& Pointer) const;
	FReply ControlsMouseDown(const FBox2f& Window, const FVector2f& Local, const FKey& Button);
	void ControlsMouseMove(const FBox2f& Window, const FVector2f& Local);
	/** True when it ended a drag of the mouse's speed. */
	bool ControlsMouseUp(const FBox2f& Window, const FVector2f& Local);
	void ControlsWheel(float Delta);
	/** When "Reset to defaults" was first clicked, and the opening of the window it was clicked in (the model's
	 *  MenuChanged): a second click counts only in the same opening, on the same tab, with no other click between. */
	double ResetAsked = -1000.0;
	double ResetAskedMenu = -1.0;
	bool IsResetAsked() const;
	/** The mouse's speed slider being dragged, and where its thumb is (0 to 1). */
	bool bDragSpeed = false;
	float DragSpeed = 0.f;

	TWeakObjectPtr<UBSUISubsystem> Owner;
	/** The slider being dragged, and where its thumb is. */
	int32 Dragging = INDEX_NONE;
	float DragValue = 0.f;
	/** When "Quit the game" was first clicked. */
	double QuitAsked = -1000.0;
};

/** The title and the new hero's page: one layer over the whole picture, under the settings. It has the keyboard while it is up. */
class SBSTitleLayer : public SLeafWidget
{
public:
	/** The same Login button used for drawing, clicks and scripted input, in design pixels. */
	static FBox2f LoginTarget(const UBSUISubsystem& UI, const FVector2f& Screen);

	SLATE_BEGIN_ARGS(SBSTitleLayer) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UBSUISubsystem* InOwner) { Owner = InOwner; }

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override { return FVector2D::ZeroVector; }
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override { return OnMouseButtonDown(MyGeometry, MouseEvent); }
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override { return FReply::Handled(); }
	virtual FReply OnKeyChar(const FGeometry& MyGeometry, const FCharacterEvent& InCharacterEvent) override;
	/** The new hero's page: a portrait the pointer rests on is told to the owner (UBSUISubsystem::HintStageBody). */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	enum class EReader : uint8 { Closed, News, Credits, Help };
	EReader Reader = EReader::Closed;
	struct FBulletin
	{
		FString Revision;
		FString Edition;
		FString Text;
	};
	TMap<FString, FBulletin> NewsByLanguage;
	FString NewsLanguage;
	uint64 NewsRequest = 0;
	void OpenNews();
	mutable int32 ReaderPage = 0;
	mutable int32 ReaderPages = 1;
	mutable FString ReaderRevision;
	mutable TArray<FString> ReaderLines;
	mutable float ReaderWidth = 0.f;
	mutable float ReaderScale = 0.f;
	void PaintReader(FBSUIPaint& Paint, const FBSAccountTitle& Account, const FVector2f& Screen, const FVector2f& Pointer) const;
	void CloseReader(UBSUISubsystem& UI);
	TWeakObjectPtr<UBSUISubsystem> Owner;
	/** The portrait under the pointer (race * 2 + row; none: INDEX_NONE) and since when, by the widget's clock. */
	int32 RestOn = INDEX_NONE;
	double RestSince = 0.0;
	bool bRestTold = false;
	double ServerAsked = -1000.0;
	bool bServerUp = false;
};

/** The tooltip, drawn over everything beside the pointer. */
class SBSTooltipLayer : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBSTooltipLayer) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UBSUISubsystem* InOwner) { Owner = InOwner; }

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	TWeakObjectPtr<UBSUISubsystem> Owner;
};

/**
 * The chat window: two tabs, eight rows of text with no plate, and the input line.
 * The backing shows while the pointer is over it or the input is open; lines fade with age. The mouse wheel scrolls.
 */
class SBSChatWindow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SBSChatWindow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UBSUISubsystem* InOwner);

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/** Put the caret in the input line. */
	void OpenInput(const FString& StartText);
	void CloseInput(bool bReturnFocus);
	bool IsInputOpen() const { return bInputOpen; }
	FString GetInputText() const;
	void SetInputText(const FString& Text);

	/** Scroll by rows: positive goes back in time. */
	void Scroll(int32 Rows);

	/** Rows drawn on the last paint, and how many of them were fully faded (for the state report). */
	int32 GetRowsDrawn() const { return RowsDrawn; }
	/** Rows not drawn on the last frame because an open window stands there, and how far the highest drawn row's
	 *  top is under the lowest such window's bottom edge (design pixels; negative: a row lies under a window).
	 *  False when no open window stands over the chat's rows. */
	bool GetWindowCheck(int32& OutRowsHeld, float& OutClear) const { OutRowsHeld = RowsHeld; OutClear = RowsClear; return bWindowOverRows; }

private:
	void HandleTextChanged(const FText& Text);
	void HandleTextCommitted(const FText& Text, ETextCommit::Type CommitType);
	FReply HandleKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent);
	FMargin GetInputPadding() const;
	FString ChannelLabel() const;

	TWeakObjectPtr<UBSUISubsystem> Owner;
	TSharedPtr<SEditableText> Input;
	FEditableTextStyle InputStyle;
	bool bInputOpen = false;
	bool bSettingText = false;
	mutable float LabelWidth = 0.f;
	mutable double LastHover = -1000.0;
	mutable int32 RowsDrawn = 0;
	mutable int32 TotalRows = 0;
	mutable int32 RowsHeld = 0;
	mutable float RowsClear = 0.f;
	mutable bool bWindowOverRows = false;
	mutable FBox2f TabRects[2];
};

/** Everything drawn over the world: name plates, chat bubbles, floating numbers. One widget for them all. */
class SBSWorldLayer : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBSWorldLayer) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UBSUISubsystem* InOwner);

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/** The name plate the left button went down on (the camera's chat, D029): the press goes on to the game, so that a
	 *  drag from a plate turns the camera like a drag from the world, and the play camera (FBSPlayCamera::TickPlate)
	 *  says at the release whether it was a click, which selects the plate's unit, or a drag, which selects nothing. */
	bool HasPressedPlate() const { return bPlatePressed; }
	AActor* GetPressedPlate() const { return PressedPlate.Get(); }
	double GetPressedPlateSeconds() const { return PressedPlateSeconds; }
	void ClearPressedPlate() { bPlatePressed = false; PressedPlate.Reset(); }

	int32 GetPlatesDrawn() const { return PlatesDrawn; }
	/** How many of the layer's own units one pixel of the picture is, as the last layout had it: for a check that
	 *  turns a plate's place on the screen back into the world's centimetres. */
	float GetPixelsToLocal() const { return LastPixelsToLocal; }

	/** The name plates' count since it was last begun (ResetPlateCheck): how many were drawn, moved up, left out, and
	 *  how often two that were drawn lay on each other; and what the work cost. */
	const FBSUIPlateCheck& GetPlateCheck() const { return Check; }
	void ResetPlateCheck() const;
	/** How much of a unit's plate shows on the last frame (0 to 1), why it does not (0 it does, 1 a bubble lies over it,
	 *  2 the title, 3 no room, 6 the player's body), and where. False when it has no plate in the picture. */
	bool GetPlateShown(const AActor* Unit, float& OutAlpha, int32& OutWhy, FBox2f& OutBox, FBox2f* OutNatural = nullptr) const;

	/** Since the game began: how many times a number over the hero was drawn on a number over somebody else (counted
	 *  each frame, a pair once a frame), and whether numbers of both were ever drawn in one frame. */
	int32 GetFloatsOnEachOther() const { return FloatsOnEachOther; }
	bool WereFloatsOfBothSeen() const { return bFloatsOfBothSeen; }
	int32 GetBubblesMovedInside() const { return BubblesMovedInside; }
	int32 GetBubblesAcrossTheEdge() const { return BubblesAcrossTheEdge; }
	/** Since the game began: how often a bubble was moved aside from a frame, a toast or a window (each frame counts),
	 *  how often one was drawn on such a part all the same, how often one was left out for want of room; and where the
	 *  first bubble of the last frame stands (0 at home, 1 left of the part it met, 2 right, 3 under, 4 over, 5 left out,
	 *  -1 no bubble) with the part's name. */
	int32 GetBubblesMovedAside() const { return BubblesMovedAside; }
	int32 GetBubblesOnFrames() const { return BubblesOnFrames; }
	int32 GetBubblesNoRoom() const { return BubblesNoRoom; }
	int32 GetBubbleSide(FName& OutPart) const { OutPart = FirstBubblePart; return FirstBubbleSide; }

	/** Where a unit's name plate was drawn on the last frame, in desktop pixels (tests click there). */
	bool GetPlateCentre(const AActor* Unit, FVector2f& OutAbsolute) const;

private:
	bool bPlatePressed = false;
	TWeakObjectPtr<AActor> PressedPlate;
	double PressedPlateSeconds = 0.0;

	struct FHit
	{
		FBox2f Rect;
		TWeakObjectPtr<AActor> Actor;
	};

	/** What a plate keeps from frame to frame. */
	struct FPlateSlot
	{
		double ClearSince = -1.0;
		bool bWaiting = false;
		float Room = 1.f;
		int32 UnitLevel = 0;
		FString LevelText;
		FString Guild;
		FString GuildLine;
		/** Its letters' height in design pixels (0: not chosen yet). */
		int32 Pixels = 0;
		int32 Why = 0;
		float Alpha = 0.f;
		FBox2f Box = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
		FBox2f Natural = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
		double Seen = -1000.0;
		double DrawnAt = -1000.0;
		/** Since when nearly all of it lies under the plates before it (-1: it does not). The check counts a name on a
		 *  name only after the fade's own time. */
		double UnderSince = -1.0;
	};
	/** A plate in the picture on this frame. */
	struct FPlateItem
	{
		int32 Plate = 0;
		uint32 Key = 0;
		FVector2f At = FVector2f::ZeroVector;
		float Alpha = 1.f;
		float Scale = 1.f;
		float SubScale = 1.f;
		float SubAlpha = 0.f;
		bool bHasSub = false;
		bool bHasBar = false;
		int32 StatusCount = 0;
		bool bNew = false;
		bool bRoom = false;
		bool bDrawn = false;
		bool bOverHero = false;
		float NameHeight = 0.f;
		float SubHeight = 0.f;
		float BarHeight = 0.f;
		float LevelWidth = 0.f;
		float NameWidth = 0.f;
		float Width = 0.f;
		float Top = 0.f;
		/** The side of the quest marker over the name, in design pixels; 0 for none. */
		float MarkerSize = 0.f;
		/** Its picture's side as a share of MarkerSize (UBSUISettings::MarkerPieceScale: the winged gold marks are larger). */
		float MarkerScale = 1.f;
		/** A service's line under the title (FBSUIPlate::ServiceLine): how much of it shows, and its row's height now. */
		float LineAlpha = 0.f;
		float LineHeight = 0.f;
		bool bHasLine = false;
		/** The service's glyph at the start of the line under the name, design pixels; 0 for none. */
		float GlyphSize = 0.f;
		FBox2f Natural = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
		FBox2f Box = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
		bool bAnchored = false;
		double Depth = 0.0;
		/** How much of its box lies under the plates that show before it (0 to 1), and how much of it shows for that
		 *  (1 all of it, 0 put away). A plate never moves out of another's way (task hud-001). */
		float Under = 0.f;
		float Cover = 1.f;
		int32 BubbleBox = INDEX_NONE;
	};
	/** A speech bubble in the picture on this frame. */
	struct FBubbleBox
	{
		int32 Bubble = 0;
		const AActor* Speaker = nullptr;
		float Alpha = 1.f;
		/** How far the speaker's head is from the camera: of two bubbles that meet, the farther one goes up. */
		float Depth = 0.f;
		FVector2f At = FVector2f::ZeroVector;
		FVector2f Size = FVector2f::ZeroVector;
		FString Text;
		FSlateFontInfo Font;
		float WrapWidth = 0.f, WrapScale = 0.f, LineHeight = 0.f;
		TArray<FString> Rows;
		FBox2f Box = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
		float Bottom = 0.f;
		float TailX = 0.f;
		bool bPlaced = false;
		bool bHasPlate = false;
		/** Moved aside from a frame, a toast or a window: to which side of the first part it met (1 left, 2 right,
		 *  3 under, 4 over; 0 at home), kept from frame to frame so that it does not hop between two sides. */
		int32 Side = 0;
		FName SidePart;
		bool bTail = true;
		/** Where its own speaker's quest marker stands (with bOwnMarker): the bubble is not put on it while there is
		 *  any other free place (the judge's look of 2 Dec 2026: a bubble moved down from the target's frame covered
		 *  the marker of the one who spoke). */
		FBox2f OwnMarker = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
		bool bOwnMarker = false;
	};

	/** What lies over plates: a bubble (1), the title in the middle (2) or an open window (7). The numbers are the
	 *  reasons of FPlateSlot::Why (3 no room, 4 the world, 5 none, 6 on the hero). */
	struct FCover
	{
		FBox2f Box = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
		int32 Kind = 0;
		const AActor* Speaker = nullptr;
	};

	/** Where every plate and bubble goes on this frame (SBSHudPlates.cpp). */
	void LayOut(FBSUIPaint& Paint, const FBSUIModel& Model, APlayerController* Controller, float PixelsToLocal, bool bPlates, bool bBubbles) const;
	void PaintPlates(FBSUIPaint& Paint, const FBSUIModel& Model) const;
	void PaintBubbles(FBSUIPaint& Paint, const FBSUIModel& Model) const;
	void PaintFloating(FBSUIPaint& Paint, const FBSUIModel& Model, APlayerController* Controller, float PixelsToLocal) const;

	TWeakObjectPtr<UBSUISubsystem> Owner;
	mutable TArray<FHit> Hits;
	mutable int32 PlatesDrawn = 0;
	struct FDrawnFloat
	{
		FBox2f Box;
		bool bOverHero = false;
	};
	mutable TArray<FDrawnFloat> FloatsDrawn;
	mutable int32 FloatsOnEachOther = 0;
	mutable bool bFloatsOfBothSeen = false;
	mutable int32 BubblesMovedInside = 0;
	mutable int32 BubblesAcrossTheEdge = 0;
	mutable int32 BubblesMovedAside = 0;
	mutable int32 BubblesOnFrames = 0;
	mutable int32 BubblesNoRoom = 0;
	mutable int32 FirstBubbleSide = -1;
	mutable FName FirstBubblePart;
	/** The parts of the interface a bubble keeps out of on this frame, each with its part's name, in design pixels. */
	mutable TArray<TPair<FName, FBox2f>> KeepOut;
	/** Move a bubble that would lie on a frame, a toast or a window aside; false when no place is free. */
	bool AvoidFrames(FBubbleBox& Made, const FVector2f& Screen, const FVector2f& Tail) const;
	mutable TMap<uint32, FPlateSlot> Slots;
	mutable TArray<FPlateItem> PlateItems;
	mutable TArray<FBubbleBox> BubbleBoxes;
	mutable TArray<FCover> Covers;
	/** The boxes of the plates that show on this frame, the pinned ones and then the nearest first. */
	mutable TArray<FBox2f> ShownBoxes;
	mutable TArray<FBox2f> BannerBoxes;
	mutable TArray<FBox2f> WindowBoxes;
	mutable double LaidOutAt = -1.0;
	mutable float LastPixelsToLocal = 1.f;
	mutable FBSUIPlateCheck Check;
	mutable bool bMeasurePlates = false;
};

/** Where the words of the title in the middle of the picture stand now (the small line, the large line), in design
 *  pixels of a picture of this size; none when no title shows. Name plates under them are not drawn. */
void BSUIBannerBoxes(const FBSUIPaint& Paint, const FBSUIModel& Model, const FVector2f& Screen, TArray<FBox2f>& OutBoxes);

/**
 * The root of the interface on the game's picture: works out the scale from the picture's size and the player's
 * setting, and lays every group out by its anchor, offset and size from the layout sheet.
 */
class SBSHudRoot : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SBSHudRoot) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UBSUISubsystem* InOwner);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	TSharedPtr<SBSChatWindow> GetChat() const { return ChatWindow; }
	TSharedPtr<SBSWorldLayer> GetWorldLayer() const { return WorldLayer; }

	struct FPartRect
	{
		FName Part;
		FName Group;
		/** In pixels of the game's picture, from the layout sheet. */
		FBox2f Sheet;
		/** Pitch of the fitted menu buttons in picture pixels, for scripted pointer events. */
		float MenuPitch = 0.f;
		/** In pixels of the game's picture, where the widget really is; invalid while it is hidden. */
		FBox2f Widget;
		bool bVisible = false;
	};

	/** A point of the game's picture, in its pixels, as a point of the desktop (for a test's click). */
	FVector2f PictureToAbsolute(const FVector2f& Pixel) const { return RootOrigin + Pixel; }
	FVector2f AbsoluteToPicture(const FVector2f& Absolute) const { return Absolute - RootOrigin; }
	/** Give the keyboard to the title's layer (while the title is up nothing else has it). */
	void FocusTitle();
	TSharedPtr<SWidget> TitleLayer;

	/** Where every group is, for the state report. */
	void GetPartRects(TArray<FPartRect>& Out) const;

	/** Is this desktop point over the HUD where it takes the mouse: a part's solid plate, a window, the chat, or a
	 *  layer that fills the picture (the map, the menu, the emote wheel)? OutPart names it (SBSHudEmotes.cpp). */
	bool IsPointerOverHud(const FVector2f& Absolute, FName& OutPart) const;

	/** Where the parts that show draw on this frame (frames, bars, news, windows, the chat), each with its part's
	 *  name, in design pixels of the picture: the room a speech bubble keeps out of. */
	void GetKeepOut(const FBSUIPaint& Paint, const FBSUIModel& Model, TArray<TPair<FName, FBox2f>>& Out) const;

	/** The same for the open windows only (the groups "win.*"): a name plate that would lie under one is not drawn. */
	void GetWindowBoxes(const FBSUIPaint& Paint, const FBSUIModel& Model, TArray<FBox2f>& Out) const;

private:
	void AddPart(const TSharedRef<SWidget>& Widget, FName Part, FName Group, int32 ZOrder);
	float GetInnerScale() const { return InnerScale; }

	TWeakObjectPtr<UBSUISubsystem> Owner;
	TSharedPtr<SConstraintCanvas> Canvas;
	TSharedPtr<SBSMenuBar> MenuBar;
	TSharedPtr<SBSChatWindow> ChatWindow;
	TSharedPtr<SBSWorldLayer> WorldLayer;
	TArray<TTuple<FName, FName, TSharedPtr<SWidget>>> Parts;
	/** The places in Parts of the windows' parts (a group named "win. ..."), kept when they are added. */
	TArray<int32> WindowParts;
	/** GetWindowBoxes' own buffer for one window's footprint, kept between frames. */
	mutable TArray<FBox2f> FootprintBoxes;
	/** The parts that are a group's painter, by their part's name (not the chat, nor the layers that fill the picture). */
	TMap<FName, SBSHudPart*> HudParts;
	float InnerScale = 1.f;
	float Scale = 1.f;
	FVector2f ViewportSize = FVector2f(1920.f, 1080.f);
	FVector2f RootOrigin = FVector2f::ZeroVector;
};
