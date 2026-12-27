#pragma once

#include "CoreMinimal.h"
#include "BSUIStyle.h"
#include "Layout/Geometry.h"
#include "Rendering/RenderingCommon.h"

class FSlateWindowElementList;

enum class EBSUIAlign : uint8
{
	Left,
	Centre,
	Right
};

/**
 * Draws the kit: pieces, bars, text, discs and wedges, in the design pixels of the widget being painted.
 *
 * Everything but text goes out as plain triangles (FSlateDrawElement::MakeCustomVerts), because Slate's own box
 * draws a nine-slice border at the texture's pixel size whatever the interface scale; here a border is its
 * design size times the scale, so a plate looks the same at 1280 x 720 and at 3840 x 2160. The same path draws
 * a picture through a disc (the minimap, a portrait) and the cooldown's wedge with no material.
 *
 * Each call draws above the one before it. Alpha multiplies everything drawn.
 */
class FBSUIPaint
{
public:
	FBSUIPaint(FBSUIStyle& InStyle, const FGeometry& InGeometry, FSlateWindowElementList& InElements, int32 InLayer, float InAlpha = 1.f);

	FBSUIStyle& Style;
	// Actual frame of the painted header, including variable-height dialogs.
	FBox2f HeaderFrame = FBox2f(ForceInit);
	float Alpha = 1.f;

	/** Added to every position: paint a part at another place without rewriting its rectangles. */
	FVector2f Origin = FVector2f::ZeroVector;

	int32 GetLayer() const { return Layer; }

	/** A rectangle of this painter in the pixels of the window being painted (for a tooltip that stands beside it). */
	FBox2f ToAbsolute(const FBox2f& Rect) const;

	/** A plain rectangle. */
	void Fill(const FBox2f& Rect, const FLinearColor& Color);

	/** A rectangle whose four corners have their own colours (a shade that fades); bSnap puts its edges on whole screen pixels (a thin line). */
	void Gradient(const FBox2f& Rect, const FLinearColor& TopLeft, const FLinearColor& TopRight, const FLinearColor& BottomLeft, const FLinearColor& BottomRight, bool bSnap = false);

	/** A soft ellipse: Inner at the centre, Outer at the rim. */
	void Glow(const FVector2f& Centre, const FVector2f& Radius, const FLinearColor& Inner, const FLinearColor& Outer);
	/**
	 * A soft dark plate behind words: Core in the colour, fading to nothing over Feather on every side. bCore false
	 * draws only the fading ring outside the core (a shadow round a panel that is not opaque).
	 */
	void SoftPlate(const FBox2f& Core, const FVector2f& Feather, const FLinearColor& Color, bool bCore = true);

	/** Several plain rectangles in one draw, snapped to whole screen pixels like Fill. */
	void Boxes(TConstArrayView<FBox2f> Rects, const FLinearColor& Color);

	/** A rectangle's outline, Thickness design pixels wide, inside the rectangle. */
	void Outline(const FBox2f& Rect, float Thickness, const FLinearColor& Color);

	/**
	 * A band round the inside of a rectangle whose corners are cut (the kit's slot shape), Width design pixels wide,
	 * the corners cut by Chamfer; both edges smoothed over one screen pixel. One draw.
	 */
	void ChamferBand(const FBox2f& Rect, float Chamfer, float Width, const FLinearColor& Color);

	/** A convex polygon, its points in order round it; its edge is smoothed over one screen pixel (Slate draws no anti-aliasing). */
	void Polygon(TConstArrayView<FVector2f> Points, const FLinearColor& Color);

	/** One of several polygons drawn together: Count points of the list from First on, in this colour. */
	struct FPart
	{
		int32 First = 0;
		int32 Count = 0;
		FLinearColor Color = FLinearColor::White;
	};
	/** Several convex polygons over one another in their order, in one draw (a sign of the maps, icons-001). */
	void Polygons(TConstArrayView<FVector2f> Points, TConstArrayView<FPart> Parts);

	/** A straight stroke from A to B, Width design pixels thick, with smoothed edges. */
	void Line(const FVector2f& A, const FVector2f& B, float Width, const FLinearColor& Color);

	/** Diamonds (squares stood on a point) of the same size and colour at these centres, in one draw. */
	void Diamonds(TConstArrayView<FVector2f> Centres, const FVector2f& Radius, const FLinearColor& Color);

	/** A disc with a smoothed edge (DiscFill's edge is stepped). */
	void Round(const FVector2f& Centre, float Radius, const FLinearColor& Color);

	/**
	 * A ring between two radii, Inner at the inner rim and Outer at the outer (a mask with a round hole, a lens's rim,
	 * a soft edge that fades). Share less than 1 draws that much of it, clockwise from 12 o'clock (a clock that fills).
	 */
	void Ring(const FVector2f& Centre, float InnerRadius, float OuterRadius, const FLinearColor& Inner, const FLinearColor& Outer, float Share = 1.f);

	/** A thickness of so many design pixels as whole screen pixels, never less than one: a line that neither blurs nor vanishes at any scale. */
	float Hairline(float Design = 1.f) const;

	// The windows' and buttons' look (build 3.1, the same in every window and on the title): a deep-blue panel that
	// lets a little of the world through, a thin gold border with corner ornaments, a header band, gold-rimmed
	// buttons that glow under the pointer. Procedural: no texture.

	/**
	 * A panel with no header: deep blue at about 84 percent (the opacity token window.panel), lighter high in the
	 * middle and darker towards every edge, a soft shadow round it, a thin gold border with a faint inner line, and
	 * at each corner a gold diamond with a lapis heart and a short gold bracket. Every window's frame starts with it;
	 * a plate with no title (the title's menu, a side panel) can use it alone.
	 */
	void WindowPanel(const FBox2f& Frame);

	/**
	 * A window's header over its panel: a band down to the rule 52 pixels below the top, the title in pale gold serif
	 * capitals in the rectangle from 44 in and 14 down to 38 down, small diamonds and fading lines either side of it,
	 * and the gold rule with a diamond at its middle. ClearOf: the x where something stands at the header's left (the
	 * settings' tabs); a title that would reach it when centred is centred in the room right of it (lang-002: the
	 * Portuguese settings' title ran into the tabs). 0 or less: nothing stands there.
	 */
	void WindowHeader(const FBox2f& Frame, const FString& Title, float ClearOf = 0.f);

	/** The close button: a small gold-rimmed disc with an X; the rim and the X brighten under the pointer. */
	void CloseCross(const FBox2f& Rect, bool bHover);

	/**
	 * A button with its words: dark blue with a thin gold rim; under the pointer a warm glow inside and round it and
	 * the words brighter; pressed a little darker with the words a pixel lower; disabled dim. The main button
	 * (bPrimary) is gold with dark words and a brighter rim. bShrink: words wider than the button (a longer language's)
	 * are drawn smaller, down to three quarters of the size, before they are shortened.
	 */
	void Button(const FBox2f& Rect, const FString& Words, bool bHover, bool bPressed, bool bEnabled, bool bPrimary, bool bShrink = false);

	/** A kit piece filling Rect: nine-sliced if the piece has margins, else stretched. */
	void Piece(FName Id, const FBox2f& Rect, const FLinearColor& Tint = FLinearColor::White);

	/** Item artwork on its rarity light. Non-items (for example, a skill in an action slot) keep their own art. */
	void Item(FName Icon, const FBox2f& Rect, FName Quality, bool bWorn = false, const FLinearColor& Tint = FLinearColor::White);
	void WornTick(const FBox2f& Rect);

	/** A picture that is no piece of the kit (quests-002: a treasure map's), stretched over Rect. The caller keeps the brush and its texture alive. */
	void Picture(const FSlateBrush& Brush, const FBox2f& Rect, const FLinearColor& Tint = FLinearColor::White);

	/** A part of a kit piece's picture filling Rect, stretched: UVMin to UVMax are shares of the picture (the zoomed map). */
	void PieceUV(FName Id, const FBox2f& Rect, const FVector2f& UVMin, const FVector2f& UVMax, const FLinearColor& Tint = FLinearColor::White);

	/** Everything drawn from here until PopClip is cut at Rect (Slate's clipping; the zoomed map's picture). Pair each with PopClip. */
	void PushClip(const FBox2f& Rect);
	void PopClip();

	/** A kit piece at its own drawn size, centred on a point. */
	void PieceAt(FName Id, const FVector2f& Centre, const FLinearColor& Tint = FLinearColor::White, float Scale = 1.f);

	/** A kit piece of a size, turned about its centre; 0 degrees is as drawn, positive turns clockwise. */
	void PieceRotated(FName Id, const FVector2f& Centre, const FVector2f& Size, float Degrees, const FLinearColor& Tint = FLinearColor::White);

	/** A round window onto a picture: the disc at Centre shows the picture's ellipse at UVCentre with UVRadius (fractions of the picture). */
	void Disc(FName Id, const FVector2f& Centre, float Radius, const FVector2f& UVCentre, const FVector2f& UVRadius, const FLinearColor& Tint = FLinearColor::White);

	/** A whole square picture seen through a disc (a portrait). */
	void DiscPiece(FName Id, const FVector2f& Centre, float Radius, const FLinearColor& Tint = FLinearColor::White);

	/** A plain disc. */
	void DiscFill(const FVector2f& Centre, float Radius, const FLinearColor& Color);

	/**
	 * The cooldown's wedge over a square: Fraction 1 covers it all, 0 nothing; what is left uncovered grows
	 * clockwise from 12 o'clock.
	 */
	void Wedge(const FBox2f& Rect, float Fraction, const FLinearColor& Color);

	/** A bar: the track piece, and the white fill piece inset by two pixels, tinted, as wide as Fraction. */
	void Bar(FName TrackPiece, FName FillPiece, const FBox2f& Rect, float Fraction, const FLinearColor& FillColor);

	/** Only the fill of a bar (a white trail behind a loss, a flash). */
	void BarFill(FName FillPiece, const FBox2f& Rect, float Fraction, const FLinearColor& FillColor);

	/**
	 * One line of text in a rectangle: aligned across, centred down. Capitals, tracking, outline and shadow come
	 * with the type style. A text too wide for the rectangle ends in an ellipsis. Returns the width drawn.
	 */
	float Text(const FString& InText, const FBSUITypeStyle& Type, const FBox2f& Rect, const FLinearColor& Color, EBSUIAlign Align = EBSUIAlign::Left, bool bEllipsis = true);

	/** Text exactly as given at a point (the top left of its line), with the style's outline and shadow. No capitals, no fitting. */
	void TextAt(const FString& InText, const FBSUITypeStyle& Type, const FVector2f& Position, const FLinearColor& Color);

	/** Width of a text in design pixels. */
	float Measure(const FString& InText, const FSlateFontInfo& Font) const;

	/** The scale from design pixels to screen pixels at this widget. */
	float GetScale() const { return Scale; }

	/** Width of a text in design pixels, for a given scale to the screen (layout done outside a paint). */
	static float MeasureAtScale(const FString& InText, const FSlateFontInfo& Font, float InScale);
	/** The same for words that are in the player's language already (no lookup). */
	static float MeasureRaw(const FString& InText, const FSlateFontInfo& Font, float InScale);
	/** The same, asked of the engine and never of the widths kept from the last frames. */
	static float MeasureAnew(const FString& InText, const FSlateFontInfo& Font, float InScale);

	/**
	 * One line in a row Width design pixels wide (polish-002: the target's frame cut "Greater Driftsto..."): the type
	 * itself if the text fits, else the same face one pixel smaller at a time, down to MinPx. OutFits is false when it is
	 * too wide even then (Text cuts it, and counts the cut). The text is measured as Text draws it: in the player's
	 * language, in capitals if the type has them.
	 */
	static FBSUITypeStyle FitType(const FBSUIStyle& InStyle, const FString& InText, const FBSUITypeStyle& Type, float Width, float InScale, float MinPx, bool& OutFits);

	/** Break a text into rows no wider than Width design pixels; at most MaxRows, the last ending in an ellipsis if
	 *  text is left over. MaxRows 0 or less: as many rows as the text needs, and nothing is cut. */
	static void WrapText(const FString& InText, const FSlateFontInfo& Font, float Width, float InScale, int32 MaxRows, TArray<FString>& OutRows);

	/**
	 * A text cut into the pieces a row may break between (lang-002): words at spaces, as before, and in Chinese and
	 * Japanese every character, which have no spaces. A mark that may not begin a row (the full stop and comma, closing
	 * brackets and quotes, the small kana) stays with the piece before it, and one that may not end a row (opening
	 * brackets and quotes) with the piece after it. OutSpaced[i]: a
	 * space stood before piece i, so a row joins it with a space; CJK pieces are joined with none. Every wrapper
	 * (WrapText, the speech bubbles' rows) breaks rows only between these pieces.
	 */
	static void BreakPieces(const FString& InText, TArray<FString>& OutPieces, TArray<bool>& OutSpaced);

	/**
	 * Texts that did not fit where they were drawn and ended in an ellipsis: counted while CountCuts is on (the
	 * command BSUICuts; off in play, so it costs nothing). bRows: a text of several rows lost rows (a bubble, a
	 * quest's words, a tooltip); otherwise one line was shortened (a name in a narrow column).
	 */
	static void CountCuts(bool bOn);
	static void NoteCut(const FString& Whole, bool bRows);
	static int32 GetCuts(bool bRows, TArray<FString>* OutTexts = nullptr);

	/** The height of the tallest glyph of a font, in design pixels. */
	static float GlyphHeight(const FSlateFontInfo& Font, float InScale);

private:
	struct FTextureRef
	{
		const FSlateResourceHandle* Handle = nullptr;
		FVector2f StartUV = FVector2f::ZeroVector;
		FVector2f SizeUV = FVector2f(1.f, 1.f);
		/** False: nothing to draw with this frame (a texture still on its way to the GPU). */
		bool bReady = false;
		/** True: the piece has no picture and is drawn as a plain box in Fallback. */
		bool bPlain = false;
		FLinearColor Fallback = FLinearColor::White;
	};

	FTextureRef Resolve(FName Id);
	FTextureRef White();
	FColor Pack(const FLinearColor& Color) const;
	FSlateVertex Vertex(const FVector2f& Position, const FVector2f& UV, const FColor& Color, bool bSnap) const;
	void Emit(const FTextureRef& Texture, const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices);
	void Quad(const FTextureRef& Texture, const FBox2f& Rect, const FColor& Color);
	/** Adds a convex polygon with a smoothed edge to a draw's vertices and indices. */
	void AppendPolygon(TArray<FSlateVertex>& Vertices, TArray<SlateIndex>& Indices, TConstArrayView<FVector2f> Points, const FLinearColor& Color, const FVector2f& UV) const;

	const FGeometry& Geometry;
	FSlateWindowElementList& Elements;
	int32 Layer = 0;
	float Scale = 1.f;
	FSlateRenderTransform Transform;
};

/** Where the target's frame puts a unit's name and its kind (polish-002): BSUIFitTargetName. */
struct FBSUITargetNameFit
{
	FBox2f NameRect;
	FBSUITypeStyle NameType;
	/** The kind (or class) is drawn at the row's right end in KindRect; false: it gave the name its room. */
	bool bKind = false;
	FBox2f KindRect;
	/** The name fits whole at NameType's size; false: even the smallest size cut it (counted by BSUICuts). */
	bool bFits = true;
};

/**
 * The target frame's name row (SBSUnitFrame, the test command BSUITargetNames): the name in unit.name beside the kind
 * if it fits; else a pixel smaller at a time, down to MinPx; else without the kind, from unit.name down again; else
 * cut at MinPx. LevelWidth is the level's number's width at the row's right end (0 with none).
 */
FBSUITargetNameFit BSUIFitTargetName(const FBSUIStyle& Style, const FBSUIGroup& Group, const FString& Name, const FString& Kind, float LevelWidth, float InScale, float MinPx);
