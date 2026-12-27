#include "BSUIPaint.h"
#include "BSUICost.h"
#include "BSText.h"
#include "BSPrice.h"
#include "Fonts/FontCache.h"
#include "Fonts/FontMeasure.h"
#include "Hash/CityHash.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Textures/SlateShaderResource.h"

namespace
{
	constexpr int32 DiscSegments = 56;

	// MakeText draws isolated glyphs. Arabic needs contextual forms and bidirectional ordering,
	// including when a line contains a Latin game name or a date.
	bool NeedsArabicShaping(const FString& Words)
	{
		for (const TCHAR Ch : Words)
		{
			if (Ch >= 0x0600 && Ch <= 0x06ff) return true;
		}
		return false;
	}

	FShapedGlyphSequenceRef ShapeArabic(const FString& Words, FSlateFontInfo Font, float Scale)
	{
		Font.LetterSpacing = 0;
		return FSlateApplication::Get().GetRenderer()->GetFontCache()->ShapeBidirectionalText(
			Words, Font, Scale, TextBiDi::ComputeBaseDirection(Words), ETextShapingMethod::FullShaping);
	}

	/**
	 * The widths measured lately (piece TT). A frame asks for some 160 widths, nearly all of them the same texts in the
	 * same type as the frame before; the engine's own table costs a microsecond an answer. An answer is asked for anew
	 * after 20 to 35 frames, each at a frame of its own, and all of them at once when the engine throws its own font
	 * cache away (a font that came in late, another language). Game thread only.
	 */
	struct FBSUIWidth
	{
		FString Text;
		FSlateFontInfo Font;
		float Scale = 0.f;
		float Width = 0.f;
		uint64 Until = 0;
	};
	using FBSUIWidths = TMap<uint64, FBSUIWidth>;
	FBSUIWidths KnownWidths;
	FBSUIWidths KnownHeights;      // (a type's glyph height: no text)
	constexpr int32 KnownMost = 2048;

	uint64 FontKey(const FSlateFontInfo& Font, float Scale)
	{
		uint32 Bits;
		FMemory::Memcpy(&Bits, &Scale, sizeof(Bits));
		return (static_cast<uint64>(GetTypeHash(Font)) << 32) ^ (static_cast<uint64>(Bits) * 0x9E3779B97F4A7C15ull);
	}

	uint64 KnownUntil(uint64 Key)
	{
		return GFrameCounter + 20 + ((Key * 0x9E3779B97F4A7C15ull) >> 60);
	}

	/** The answer kept for just this text in just this type and size, while it is fresh. */
	const FBSUIWidth* KnownAnswer(const FBSUIWidths& Answers, uint64 Key, const FString& Text, const FSlateFontInfo& Font, float Scale)
	{
		// (The word may come on the drawing thread: it only counts.)
		static std::atomic<uint32> FontsThrownAway = 0;
		static uint32 Seen = 0;
		static const FDelegateHandle Told = FSlateApplication::Get().GetRenderer()->GetFontServices()->OnReleaseResources().AddLambda(
			[](const FSlateFontCache&) { ++FontsThrownAway; });
		if (const uint32 Now = FontsThrownAway.load(std::memory_order_relaxed); Now != Seen)
		{
			Seen = Now;
			KnownWidths.Reset();
			KnownHeights.Reset();
			return nullptr;
		}
		const FBSUIWidth* Known = Answers.Find(Key);
		return Known && Known->Until > GFrameCounter && Known->Scale == Scale && Known->Text.Equals(Text, ESearchCase::CaseSensitive) && Known->Font.IsIdenticalTo(Font)
			? Known : nullptr;
	}

	/** Keeps an answer; with a full table the old ones go first. */
	void KeepAnswer(FBSUIWidths& Answers, uint64 Key, FBSUIWidth&& Answer)
	{
		if (Answers.Num() >= KnownMost && !Answers.Contains(Key))
		{
			for (FBSUIWidths::TIterator Each(Answers); Each; ++Each)
			{
				if (Each.Value().Until <= GFrameCounter)
				{
					Each.RemoveCurrent();
				}
			}
			if (Answers.Num() >= KnownMost)
			{
				Answers.Reset();
			}
		}
		Answers.Add(Key, MoveTemp(Answer));
	}
	// Reserve the same space for the price in measuring, fitting, wrapping and painting.
	constexpr const TCHAR* PriceSpace = TEXT("     ");
}

FBSUIPaint::FBSUIPaint(FBSUIStyle& InStyle, const FGeometry& InGeometry, FSlateWindowElementList& InElements, int32 InLayer, float InAlpha)
	: Style(InStyle)
	, Alpha(InAlpha)
	, Geometry(InGeometry)
	, Elements(InElements)
	, Layer(InLayer)
	, Scale(FMath::Max(InGeometry.Scale, 0.01f))
	, Transform(InGeometry.GetAccumulatedRenderTransform())
{
}

FColor FBSUIPaint::Pack(const FLinearColor& Color) const
{
	// Slate's RHI renderer takes vertex colours in sRGB.
	return FLinearColor(Color.R, Color.G, Color.B, FMath::Clamp(Color.A * Alpha, 0.f, 1.f)).ToFColor(true);
}

FSlateVertex FBSUIPaint::Vertex(const FVector2f& Position, const FVector2f& UV, const FColor& Color, bool bSnap) const
{
	return bSnap
		? FSlateVertex::Make<ESlateVertexRounding::Enabled>(Transform, Position + Origin, UV, Color)
		: FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, Position + Origin, UV, Color);
}

FBSUIPaint::FTextureRef FBSUIPaint::White()
{
	FTextureRef Ref;
	const FSlateResourceHandle& Handle = Style.GetWhiteBrush().GetRenderingResource();
	if (Handle.IsValid())
	{
		Ref.Handle = &Handle;
		Ref.bReady = true;
		if (const FSlateShaderResourceProxy* Proxy = Handle.GetResourceProxy())
		{
			Ref.StartUV = Proxy->StartUV;
			Ref.SizeUV = Proxy->SizeUV;
		}
	}
	return Ref;
}

FBSUIPaint::FTextureRef FBSUIPaint::Resolve(FName Id)
{
	FBSUIPiece& Piece = Style.Piece(Id);
	if (Piece.Source == EBSUIPieceSource::Missing)
	{
		FTextureRef Ref = White();
		Ref.bPlain = true;
		Ref.Fallback = Piece.Brush.TintColor.GetSpecifiedColor();
		return Ref;
	}
	FTextureRef Ref;
	const FSlateResourceHandle& Handle = Piece.Brush.GetRenderingResource();
	if (Handle.IsValid())
	{
		Ref.Handle = &Handle;
		Ref.bReady = true;
		if (const FSlateShaderResourceProxy* Proxy = Handle.GetResourceProxy())
		{
			Ref.StartUV = Proxy->StartUV;
			Ref.SizeUV = Proxy->SizeUV;
		}
	}
	return Ref;
}

void FBSUIPaint::Emit(const FTextureRef& Texture, const TArray<FSlateVertex>& Vertices, const TArray<SlateIndex>& Indices)
{
	BSUI_COST("shapes handed over");
	if (!Texture.bReady || !Texture.Handle || Vertices.Num() == 0)
	{
		return;
	}
	FSlateDrawElement::MakeCustomVerts(Elements, Layer, *Texture.Handle, Vertices, Indices, nullptr, 0, 0);
	++Layer;
}

void FBSUIPaint::Quad(const FTextureRef& Texture, const FBox2f& Rect, const FColor& Color)
{
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	Vertices.Reserve(4);
	const FVector2f U0 = Texture.StartUV;
	const FVector2f U1 = Texture.StartUV + Texture.SizeUV;
	Vertices.Add(Vertex(FVector2f(Rect.Min.X, Rect.Min.Y), FVector2f(U0.X, U0.Y), Color, true));
	Vertices.Add(Vertex(FVector2f(Rect.Max.X, Rect.Min.Y), FVector2f(U1.X, U0.Y), Color, true));
	Vertices.Add(Vertex(FVector2f(Rect.Min.X, Rect.Max.Y), FVector2f(U0.X, U1.Y), Color, true));
	Vertices.Add(Vertex(FVector2f(Rect.Max.X, Rect.Max.Y), FVector2f(U1.X, U1.Y), Color, true));
	Indices = { 0, 1, 2, 2, 1, 3 };
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::Picture(const FSlateBrush& Brush, const FBox2f& Rect, const FLinearColor& Tint)
{
	const FSlateResourceHandle& Handle = Brush.GetRenderingResource();
	if (!Handle.IsValid())
	{
		return;
	}
	FTextureRef Ref;
	Ref.Handle = &Handle;
	Ref.bReady = true;
	if (const FSlateShaderResourceProxy* Proxy = Handle.GetResourceProxy())
	{
		Ref.StartUV = Proxy->StartUV;
		Ref.SizeUV = Proxy->SizeUV;
	}
	Quad(Ref, Rect, Pack(Tint));
}

void FBSUIPaint::Fill(const FBox2f& Rect, const FLinearColor& Color)
{
	Quad(White(), Rect, Pack(Color));
}

void FBSUIPaint::Gradient(const FBox2f& Rect, const FLinearColor& TopLeft, const FLinearColor& TopRight, const FLinearColor& BottomLeft, const FLinearColor& BottomRight, bool bSnap)
{
	const FTextureRef Texture = White();
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	const FVector2f UV = Texture.StartUV + Texture.SizeUV * 0.5f;
	Vertices.Add(Vertex(FVector2f(Rect.Min.X, Rect.Min.Y), UV, Pack(TopLeft), bSnap));
	Vertices.Add(Vertex(FVector2f(Rect.Max.X, Rect.Min.Y), UV, Pack(TopRight), bSnap));
	Vertices.Add(Vertex(FVector2f(Rect.Min.X, Rect.Max.Y), UV, Pack(BottomLeft), bSnap));
	Vertices.Add(Vertex(FVector2f(Rect.Max.X, Rect.Max.Y), UV, Pack(BottomRight), bSnap));
	Indices = { 0, 1, 2, 2, 1, 3 };
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::Glow(const FVector2f& Centre, const FVector2f& Radius, const FLinearColor& Inner, const FLinearColor& Outer)
{
	const FTextureRef Texture = White();
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	Vertices.Reserve(DiscSegments + 1);
	Indices.Reserve(DiscSegments * 3);
	const FVector2f UV = Texture.StartUV + Texture.SizeUV * 0.5f;
	const FColor OuterColor = Pack(Outer);
	Vertices.Add(Vertex(Centre, UV, Pack(Inner), false));
	for (int32 Index = 0; Index < DiscSegments; ++Index)
	{
		const float Angle = 2.f * UE_PI * static_cast<float>(Index) / DiscSegments;
		Vertices.Add(Vertex(Centre + FVector2f(FMath::Cos(Angle) * Radius.X, FMath::Sin(Angle) * Radius.Y), UV, OuterColor, false));
	}
	for (int32 Index = 0; Index < DiscSegments; ++Index)
	{
		Indices.Add(0);
		Indices.Add(static_cast<SlateIndex>(1 + Index));
		Indices.Add(static_cast<SlateIndex>(1 + (Index + 1) % DiscSegments));
	}
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::SoftPlate(const FBox2f& Core, const FVector2f& Feather, const FLinearColor& Color, bool bCore)
{
	const FTextureRef Texture = White();
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	const FVector2f UV = Texture.StartUV + Texture.SizeUV * 0.5f;
	// Rings round the core, each the core grown with round corners, the colour falling off smoothly to nothing at the
	// last: no edge and no corner shows on a sky.
	const int32 Rings = 6;
	const int32 Arc = 6;   // steps round each corner
	const int32 PerRing = 4 * (Arc + 1);
	const FVector2f Corners[4] = { FVector2f(Core.Max.X, Core.Min.Y), FVector2f(Core.Max.X, Core.Max.Y), FVector2f(Core.Min.X, Core.Max.Y), FVector2f(Core.Min.X, Core.Min.Y) };
	for (int32 Ring = 0; Ring < Rings; ++Ring)
	{
		const float Out = static_cast<float>(Ring) / static_cast<float>(Rings - 1);
		const float In = 1.f - Out;
		const FColor Packed = Pack(FLinearColor(Color.R, Color.G, Color.B, Color.A * In * In * (3.f - 2.f * In)));
		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			// The top right corner's arc runs from straight up to straight right, and so on round.
			const float Begin = -0.5f * UE_PI + 0.5f * UE_PI * static_cast<float>(Corner);
			for (int32 Step = 0; Step <= Arc; ++Step)
			{
				const float Angle = Begin + 0.5f * UE_PI * static_cast<float>(Step) / static_cast<float>(Arc);
				Vertices.Add(Vertex(Corners[Corner] + FVector2f(FMath::Cos(Angle) * Feather.X * Out, FMath::Sin(Angle) * Feather.Y * Out), UV, Packed, false));
			}
		}
	}
	// The core: a fan over the first ring (its corners' points lie on each other, which draws nothing).
	for (int32 Index = 1; bCore && Index + 1 < PerRing; ++Index)
	{
		Indices.Add(0);
		Indices.Add(static_cast<SlateIndex>(Index));
		Indices.Add(static_cast<SlateIndex>(Index + 1));
	}
	for (int32 Ring = 0; Ring + 1 < Rings; ++Ring)
	{
		const int32 Inner = Ring * PerRing;
		const int32 Outer = Inner + PerRing;
		for (int32 Index = 0; Index < PerRing; ++Index)
		{
			const int32 Next = (Index + 1) % PerRing;
			Indices.Add(static_cast<SlateIndex>(Inner + Index));
			Indices.Add(static_cast<SlateIndex>(Outer + Index));
			Indices.Add(static_cast<SlateIndex>(Outer + Next));
			Indices.Add(static_cast<SlateIndex>(Inner + Index));
			Indices.Add(static_cast<SlateIndex>(Outer + Next));
			Indices.Add(static_cast<SlateIndex>(Inner + Next));
		}
	}
	Emit(Texture, Vertices, Indices);
}

// ---------------------------------------------------------------------------------------------- shapes

float FBSUIPaint::Hairline(float Design) const
{
	return FMath::Max(1.f, FMath::RoundToFloat(Design * Scale)) / Scale;
}

void FBSUIPaint::Boxes(TConstArrayView<FBox2f> Rects, const FLinearColor& Color)
{
	const FTextureRef Texture = White();
	const FColor Packed = Pack(Color);
	const FVector2f UV = Texture.StartUV + Texture.SizeUV * 0.5f;
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	Vertices.Reserve(Rects.Num() * 4);
	Indices.Reserve(Rects.Num() * 6);
	for (const FBox2f& Rect : Rects)
	{
		if (Rect.Max.X <= Rect.Min.X || Rect.Max.Y <= Rect.Min.Y)
		{
			continue;
		}
		const SlateIndex A = static_cast<SlateIndex>(Vertices.Num());
		const SlateIndex B = A + 1;
		const SlateIndex C = A + 2;
		const SlateIndex D = A + 3;
		Vertices.Add(Vertex(Rect.Min, UV, Packed, true));
		Vertices.Add(Vertex(FVector2f(Rect.Max.X, Rect.Min.Y), UV, Packed, true));
		Vertices.Add(Vertex(FVector2f(Rect.Min.X, Rect.Max.Y), UV, Packed, true));
		Vertices.Add(Vertex(Rect.Max, UV, Packed, true));
		Indices.Append({ A, B, C, C, B, D });
	}
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::Outline(const FBox2f& Rect, float Thickness, const FLinearColor& Color)
{
	const FVector2f Size = Rect.GetSize();
	const float T = FMath::Min(Thickness, 0.5f * FMath::Min(Size.X, Size.Y));
	if (T <= 0.f)
	{
		return;
	}
	const FBox2f Sides[4] = {
		FBox2f(Rect.Min, FVector2f(Rect.Max.X, Rect.Min.Y + T)),
		FBox2f(FVector2f(Rect.Min.X, Rect.Max.Y - T), Rect.Max),
		FBox2f(FVector2f(Rect.Min.X, Rect.Min.Y + T), FVector2f(Rect.Min.X + T, Rect.Max.Y - T)),
		FBox2f(FVector2f(Rect.Max.X - T, Rect.Min.Y + T), FVector2f(Rect.Max.X, Rect.Max.Y - T)) };
	Boxes(MakeArrayView(Sides), Color);
}

void FBSUIPaint::AppendPolygon(TArray<FSlateVertex>& Vertices, TArray<SlateIndex>& Indices, TConstArrayView<FVector2f> Points, const FLinearColor& Color, const FVector2f& UV) const
{
	const int32 Count = Points.Num();
	if (Count < 3)
	{
		return;
	}
	// Clockwise on the screen (y down) gives a positive area; the outward normal of an edge D is then (D.Y, -D.X).
	float Area = 0.f;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FVector2f& A = Points[Index];
		const FVector2f& B = Points[(Index + 1) % Count];
		Area += A.X * B.Y - B.X * A.Y;
	}
	const float Side = Area >= 0.f ? 1.f : -1.f;
	// The edge fades over one screen pixel, half of it inside the outline given and half outside.
	const float Half = 0.5f / Scale;
	const FColor Solid = Pack(Color);
	const FColor Clear = Pack(FLinearColor(Color.R, Color.G, Color.B, 0.f));
	const int32 Base = Vertices.Num();
	TArray<FVector2f, TInlineAllocator<16>> Offsets;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FVector2f Here = Points[Index];
		const FVector2f Before = (Here - Points[(Index + Count - 1) % Count]).GetSafeNormal();
		const FVector2f After = (Points[(Index + 1) % Count] - Here).GetSafeNormal();
		const FVector2f NormalBefore = FVector2f(Before.Y, -Before.X) * Side;
		const FVector2f NormalAfter = FVector2f(After.Y, -After.X) * Side;
		const FVector2f Mitre = (NormalBefore + NormalAfter).GetSafeNormal();
		const float Cosine = FMath::Max(FVector2f::DotProduct(Mitre, NormalBefore), 0.35f);
		Offsets.Add(Mitre * (Half / Cosine));
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Vertices.Add(Vertex(Points[Index] - Offsets[Index], UV, Solid, false));
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Vertices.Add(Vertex(Points[Index] + Offsets[Index], UV, Clear, false));
	}
	for (int32 Index = 1; Index + 1 < Count; ++Index)
	{
		Indices.Add(static_cast<SlateIndex>(Base));
		Indices.Add(static_cast<SlateIndex>(Base + Index));
		Indices.Add(static_cast<SlateIndex>(Base + Index + 1));
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int32 Next = (Index + 1) % Count;
		const SlateIndex InA = static_cast<SlateIndex>(Base + Index);
		const SlateIndex InB = static_cast<SlateIndex>(Base + Next);
		const SlateIndex OutA = static_cast<SlateIndex>(Base + Count + Index);
		const SlateIndex OutB = static_cast<SlateIndex>(Base + Count + Next);
		Indices.Append({ InA, OutA, OutB, InA, OutB, InB });
	}
}

void FBSUIPaint::ChamferBand(const FBox2f& Rect, float Chamfer, float Width, const FLinearColor& Color)
{
	const FVector2f Size = Rect.GetSize();
	const float Most = 0.5f * FMath::Min(Size.X, Size.Y);
	Width = FMath::Min(Width, Most);
	if (Width <= 0.f)
	{
		return;
	}
	// Four rings of eight points, each the outline moved in by its depth: outside the band (clear), its outer edge
	// (solid), its inner edge (solid), inside it (clear). The edges fade over one screen pixel, less on a band thinner
	// than two. An outline moved in by a depth keeps its shape: its sides come in by the depth and each cut corner gets
	// shorter by (2 - sqrt 2) of it, down to a square corner (two points on one place) and never past it. So no ring
	// folds over itself, however small the slot and the scale are (the judge's read, bag-001: a trader's row at 0.8).
	const float Half = FMath::Min(0.5f / Scale, 0.25f * Width);
	const float Depths[4] = { -Half, Half, Width - Half, FMath::Min(Width + Half, Most) };
	const FTextureRef Texture = White();
	const FVector2f UV = Texture.StartUV + Texture.SizeUV * 0.5f;
	const FColor Solid = Pack(Color);
	const FColor Clear = Pack(FLinearColor(Color.R, Color.G, Color.B, 0.f));
	FVector2f Rings[4][8];
	for (int32 Ring = 0; Ring < 4; ++Ring)
	{
		const FBox2f Box = Rect.ExpandBy(-Depths[Ring]);
		const float Cut = FMath::Clamp(Chamfer - (2.f - UE_SQRT_2) * Depths[Ring], 0.f, 0.5f * FMath::Min(Box.GetSize().X, Box.GetSize().Y));
		FVector2f* Out = Rings[Ring];
		Out[0] = FVector2f(Box.Min.X + Cut, Box.Min.Y);
		Out[1] = FVector2f(Box.Max.X - Cut, Box.Min.Y);
		Out[2] = FVector2f(Box.Max.X, Box.Min.Y + Cut);
		Out[3] = FVector2f(Box.Max.X, Box.Max.Y - Cut);
		Out[4] = FVector2f(Box.Max.X - Cut, Box.Max.Y);
		Out[5] = FVector2f(Box.Min.X + Cut, Box.Max.Y);
		Out[6] = FVector2f(Box.Min.X, Box.Max.Y - Cut);
		Out[7] = FVector2f(Box.Min.X, Box.Min.Y + Cut);
	}
	TArray<FSlateVertex> Vertices;
	Vertices.Reserve(32);
	for (int32 Index = 0; Index < 8; ++Index)
	{
		for (int32 Ring = 0; Ring < 4; ++Ring)
		{
			Vertices.Add(Vertex(Rings[Ring][Index], UV, (Ring == 1 || Ring == 2) ? Solid : Clear, false));
		}
	}
	// The same 144 indices for every band (clockwise on the screen, as AppendPolygon): made once.
	static const TArray<SlateIndex> Indices = []()
	{
		TArray<SlateIndex> Made;
		Made.Reserve(144);
		for (int32 Index = 0; Index < 8; ++Index)
		{
			const SlateIndex Here = static_cast<SlateIndex>(Index * 4);
			const SlateIndex Next = static_cast<SlateIndex>(((Index + 1) % 8) * 4);
			for (SlateIndex Ring = 0; Ring < 3; ++Ring)
			{
				Made.Append({ static_cast<SlateIndex>(Here + Ring), static_cast<SlateIndex>(Next + Ring), static_cast<SlateIndex>(Next + Ring + 1),
					static_cast<SlateIndex>(Here + Ring), static_cast<SlateIndex>(Next + Ring + 1), static_cast<SlateIndex>(Here + Ring + 1) });
			}
		}
		return Made;
	}();
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::Polygon(TConstArrayView<FVector2f> Points, const FLinearColor& Color)
{
	const FTextureRef Texture = White();
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	AppendPolygon(Vertices, Indices, Points, Color, Texture.StartUV + Texture.SizeUV * 0.5f);
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::Polygons(TConstArrayView<FVector2f> Points, TConstArrayView<FPart> Parts)
{
	const FTextureRef Texture = White();
	const FVector2f UV = Texture.StartUV + Texture.SizeUV * 0.5f;
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	Vertices.Reserve(Points.Num() * 2);
	for (const FPart& Each : Parts)
	{
		AppendPolygon(Vertices, Indices, Points.Slice(Each.First, Each.Count), Each.Color, UV);
	}
	if (Indices.Num() > 0)
	{
		Emit(Texture, Vertices, Indices);
	}
}

void FBSUIPaint::Line(const FVector2f& A, const FVector2f& B, float Width, const FLinearColor& Color)
{
	const FVector2f Along = (B - A).GetSafeNormal();
	if (Along.IsNearlyZero())
	{
		return;
	}
	const FVector2f Across = FVector2f(-Along.Y, Along.X) * (0.5f * Width);
	const FVector2f Points[4] = { A + Across, B + Across, B - Across, A - Across };
	Polygon(MakeArrayView(Points), Color);
}

void FBSUIPaint::Diamonds(TConstArrayView<FVector2f> Centres, const FVector2f& Radius, const FLinearColor& Color)
{
	const FTextureRef Texture = White();
	const FVector2f UV = Texture.StartUV + Texture.SizeUV * 0.5f;
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	for (const FVector2f& Centre : Centres)
	{
		const FVector2f Points[4] = { Centre + FVector2f(0.f, -Radius.Y), Centre + FVector2f(Radius.X, 0.f), Centre + FVector2f(0.f, Radius.Y), Centre + FVector2f(-Radius.X, 0.f) };
		AppendPolygon(Vertices, Indices, MakeArrayView(Points), Color, UV);
	}
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::Round(const FVector2f& Centre, float Radius, const FLinearColor& Color)
{
	const int32 Steps = FMath::Clamp(FMath::RoundToInt32(Radius * Scale * 1.5f), 16, 64);
	TArray<FVector2f, TInlineAllocator<64>> Points;
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		const float Angle = 2.f * UE_PI * static_cast<float>(Index) / static_cast<float>(Steps);
		Points.Add(Centre + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
	}
	Polygon(Points, Color);
}

void FBSUIPaint::Ring(const FVector2f& Centre, float InnerRadius, float OuterRadius, const FLinearColor& Inner, const FLinearColor& Outer, float Share)
{
	Share = FMath::Clamp(Share, 0.f, 1.f);
	InnerRadius = FMath::Max(InnerRadius, 0.f);
	if (Share <= 0.f || OuterRadius <= InnerRadius)
	{
		return;
	}
	const FTextureRef Texture = White();
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	const FVector2f UV = Texture.StartUV + Texture.SizeUV * 0.5f;
	const FColor InnerColor = Pack(Inner);
	const FColor OuterColor = Pack(Outer);
	// Steps by the outer rim's length on the screen, so a lens that fills the picture is round and a small mark is cheap.
	const int32 Steps = FMath::Clamp(FMath::RoundToInt32(FMath::Min(OuterRadius, 1200.f) * Scale * 0.5f * Share), 12, 192);
	for (int32 Index = 0; Index <= Steps; ++Index)
	{
		// From 12 o'clock, clockwise (the picture's y runs down).
		const float Angle = -0.5f * UE_PI + 2.f * UE_PI * Share * static_cast<float>(Index) / static_cast<float>(Steps);
		const FVector2f Out(FMath::Cos(Angle), FMath::Sin(Angle));
		Vertices.Add(Vertex(Centre + Out * InnerRadius, UV, InnerColor, false));
		Vertices.Add(Vertex(Centre + Out * OuterRadius, UV, OuterColor, false));
	}
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		const SlateIndex At = static_cast<SlateIndex>(Index * 2);
		Indices.Add(At);
		Indices.Add(At + 1);
		Indices.Add(At + 3);
		Indices.Add(At);
		Indices.Add(At + 3);
		Indices.Add(At + 2);
	}
	Emit(Texture, Vertices, Indices);
}

// ---------------------------------------------------------------------------------------------- the windows' look

void FBSUIPaint::WindowPanel(const FBox2f& Frame)
{
	const FVector2f Size = Frame.GetSize();
	if (Size.X < 24.f || Size.Y < 24.f)
	{
		return;
	}
	const FLinearColor Ink = Style.Color(TEXT("cloak.950"));
	const auto Inked = [&Ink](float A) { return FLinearColor(Ink.R, Ink.G, Ink.B, A); };
	const float Body = FMath::Clamp(Style.Opacity(TEXT("window.panel"), 0.84f), 0.f, 1.f);

	// A soft shadow round the outside only: nothing under the panel, so the world shows through it evenly.
	SoftPlate(Frame, FVector2f(22.f, 22.f), Inked(0.5f), false);

	// The body: deep blue, lighter at the top than at the foot, with a faint light high in the middle.
	const FLinearColor Top = Style.Color(TEXT("cloak.700"), Body);
	const FLinearColor Foot = Style.Color(TEXT("cloak.900"), Body);
	Gradient(Frame, Top, Top, Foot, Foot);
	const FLinearColor Light = Style.Color(TEXT("cloak.500"));
	Glow(FVector2f(Frame.GetCenter().X, Frame.Min.Y + 0.34f * Size.Y), FVector2f(0.48f * Size.X, 0.32f * Size.Y),
		FLinearColor(Light.R, Light.G, Light.B, 0.16f), FLinearColor(Light.R, Light.G, Light.B, 0.f));

	// The vignette: darker towards every edge.
	const float Depth = FMath::Min(46.f, 0.25f * FMath::Min(Size.X, Size.Y));
	const FLinearColor Dark = Inked(0.5f);
	const FLinearColor Clear = Inked(0.f);
	Gradient(FBox2f(Frame.Min, FVector2f(Frame.Max.X, Frame.Min.Y + Depth)), Dark, Dark, Clear, Clear);
	Gradient(FBox2f(FVector2f(Frame.Min.X, Frame.Max.Y - Depth), Frame.Max), Clear, Clear, Dark, Dark);
	Gradient(FBox2f(Frame.Min, FVector2f(Frame.Min.X + Depth, Frame.Max.Y)), Dark, Clear, Dark, Clear);
	Gradient(FBox2f(FVector2f(Frame.Max.X - Depth, Frame.Min.Y), Frame.Max), Clear, Dark, Clear, Dark);

	// The border: a dark hairline outside it, two pixels of gold (the darker outside, the brighter inside) and a faint
	// gold line six pixels in.
	const float One = Hairline(1.f);
	Outline(Frame.ExpandBy(One), One, Inked(0.8f));
	Outline(Frame, One, Style.Color(TEXT("thread.600")));
	Outline(Frame.ExpandBy(-One), One, Style.Color(TEXT("thread.400")));
	Outline(Frame.ExpandBy(-6.f), One, Style.Color(TEXT("thread.400"), 0.22f));

	// The corners: the inner line runs bright and doubled for a short arm each way and ends in a small diamond; on the
	// corner itself sits a gold diamond with a lapis heart.
	const float Arm = FMath::Min(30.f, 0.2f * FMath::Min(Size.X, Size.Y));
	const float Two = Hairline(2.f);
	FBox2f Arms[8];
	FVector2f Ends[8];
	FVector2f Studs[4];
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		const bool bRight = Corner == 1 || Corner == 2;
		const bool bFoot = Corner >= 2;
		const FVector2f Point(bRight ? Frame.Max.X : Frame.Min.X, bFoot ? Frame.Max.Y : Frame.Min.Y);
		const FVector2f In(bRight ? -1.f : 1.f, bFoot ? -1.f : 1.f);
		const FVector2f Knee = Point + In * 6.f;
		const FVector2f Across = Knee + FVector2f(In.X * Arm, In.Y * Two);
		const FVector2f Down = Knee + FVector2f(In.X * Two, In.Y * Arm);
		Arms[Corner * 2] = FBox2f(Knee.ComponentMin(Across), Knee.ComponentMax(Across));
		Arms[Corner * 2 + 1] = FBox2f(Knee.ComponentMin(Down), Knee.ComponentMax(Down));
		Ends[Corner * 2] = Knee + FVector2f(In.X * (Arm + 3.5f), In.Y * Two * 0.5f);
		Ends[Corner * 2 + 1] = Knee + FVector2f(In.X * Two * 0.5f, In.Y * (Arm + 3.5f));
		Studs[Corner] = Point + In * One;
	}
	Boxes(MakeArrayView(Arms), Style.Color(TEXT("thread.400")));
	Diamonds(MakeArrayView(Ends), FVector2f(2.8f, 2.8f), Style.Color(TEXT("thread.400")));
	Diamonds(MakeArrayView(Studs), FVector2f(8.5f, 8.5f), Inked(0.7f));
	Diamonds(MakeArrayView(Studs), FVector2f(7.f, 7.f), Style.Color(TEXT("thread.600")));
	Diamonds(MakeArrayView(Studs), FVector2f(5.5f, 5.5f), Style.Color(TEXT("thread.400")));
	Diamonds(MakeArrayView(Studs), FVector2f(2.6f, 2.6f), Style.Color(TEXT("cloak.500")));
}

void FBSUIPaint::WindowHeader(const FBox2f& Frame, const FString& Title, float ClearOf)
{
	HeaderFrame = Frame;
	const FVector2f Size = Frame.GetSize();
	if (Size.X < 120.f || Size.Y < 70.f)
	{
		return;
	}
	const FLinearColor Ink = Style.Color(TEXT("cloak.950"));
	const auto Inked = [&Ink](float A) { return FLinearColor(Ink.R, Ink.G, Ink.B, A); };
	const float One = Hairline(1.f);
	const float RuleY = Frame.Min.Y + 52.f;

	// Where the title stands: centred on the window, or, when its words would reach what stands at the header's left
	// (ClearOf), centred in the room right of it. Only the words are weighed, so a title whose words cleared it before
	// stands where it always stood (the English settings' side diamond has always met the tabs' end). A title too wide
	// even for that room ends in dots there (Text counts the cut) and loses its side diamonds, so it never runs into
	// the tabs. The title is looked up once; the shadow and the face draw those words.
	const FBSUITypeStyle& Type = Style.Type(TEXT("heading"));
	const FString Words = FBSText::Tr(Title);
	FBox2f TitleRect(FVector2f(Frame.Min.X + 44.f, Frame.Min.Y + 14.f), FVector2f(Frame.Max.X - 44.f, Frame.Min.Y + 38.f));
	if (ClearOf > 0.f && ClearOf > TitleRect.Min.X && ClearOf < TitleRect.Max.X)
	{
		const float Half = 0.5f * MeasureRaw(Type.bUpper ? FBSText::Upper(Words) : Words, Type.Font, Scale);
		if (Frame.GetCenter().X - Half < ClearOf)
		{
			TitleRect.Min.X = ClearOf;
		}
	}
	const float CentreX = TitleRect.GetCenter().X;

	// The band: a shade darker than the panel from inside the corners' brackets down to the rule, a warm light behind
	// the title.
	const FBox2f Band(FVector2f(Frame.Min.X + 9.f, Frame.Min.Y + 9.f), FVector2f(Frame.Max.X - 9.f, RuleY));
	Gradient(Band, Inked(0.3f), Inked(0.3f), Inked(0.08f), Inked(0.08f));
	const FLinearColor Warm = Style.Color(TEXT("thread.500"));
	Glow(FVector2f(CentreX, Frame.Min.Y + 27.f), FVector2f(FMath::Min(0.38f * Size.X, 210.f), 22.f),
		FLinearColor(Warm.R, Warm.G, Warm.B, 0.12f), FLinearColor(Warm.R, Warm.G, Warm.B, 0.f));

	// The title: pale gold serif capitals with a dark drop under them.
	const FVector2f Drop(0.f, 1.5f);
	Text(FBSText::Raw(Words), Type, FBox2f(TitleRect.Min + Drop, TitleRect.Max + Drop), Inked(0.85f), EBSUIAlign::Centre);
	const float Drawn = Text(FBSText::Raw(Words), Type, TitleRect, Style.Color(TEXT("thread.300")), EBSUIAlign::Centre);

	// Either side of the title a small diamond and a short line fading outwards, where there is room before the close
	// button.
	const FLinearColor Gold = Style.Color(TEXT("thread.400"));
	const float TitleY = TitleRect.GetCenter().Y;
	const float Reach = 0.5f * TitleRect.GetSize().X;
	const float Near = 0.5f * Drawn + 14.f;
	if (Drawn > 0.f && Reach - Near > 4.f)
	{
		const FVector2f Sides[2] = { FVector2f(CentreX - Near, TitleY), FVector2f(CentreX + Near, TitleY) };
		Diamonds(MakeArrayView(Sides), FVector2f(3.2f, 3.2f), Gold);
		const float Length = FMath::Min(38.f, Reach - Near - 6.f);
		if (Length > 6.f)
		{
			const FLinearColor Lit(Gold.R, Gold.G, Gold.B, 0.75f);
			const FLinearColor Gone(Gold.R, Gold.G, Gold.B, 0.f);
			const float LineTop = TitleY - 0.5f * One;
			Gradient(FBox2f(FVector2f(CentreX - Near - 6.f - Length, LineTop), FVector2f(CentreX - Near - 6.f, LineTop + One)), Gone, Lit, Gone, Lit, true);
			Gradient(FBox2f(FVector2f(CentreX + Near + 6.f, LineTop), FVector2f(CentreX + Near + 6.f + Length, LineTop + One)), Lit, Gone, Lit, Gone, true);
		}
	}

	// The rule: gold fading at both ends, an engraved shade under it, a diamond with a lapis heart at its middle.
	const float Left = Frame.Min.X + 20.f;
	const float Right = Frame.Max.X - 20.f;
	const float Fade = 0.28f * (Right - Left);
	const FLinearColor Rule = Style.Color(TEXT("thread.500"), 0.9f);
	const FLinearColor RuleGone = Style.Color(TEXT("thread.500"), 0.f);
	Gradient(FBox2f(FVector2f(Left, RuleY), FVector2f(Left + Fade, RuleY + One)), RuleGone, Rule, RuleGone, Rule, true);
	Gradient(FBox2f(FVector2f(Left + Fade, RuleY), FVector2f(Right - Fade, RuleY + One)), Rule, Rule, Rule, Rule, true);
	Gradient(FBox2f(FVector2f(Right - Fade, RuleY), FVector2f(Right, RuleY + One)), Rule, RuleGone, Rule, RuleGone, true);
	Gradient(FBox2f(FVector2f(Left + Fade * 0.5f, RuleY + One), FVector2f(Right - Fade * 0.5f, RuleY + 2.f * One)), Inked(0.f), Inked(0.4f), Inked(0.f), Inked(0.4f), true);
	const FVector2f Middle[1] = { FVector2f(Frame.GetCenter().X, RuleY + 0.5f * One) };
	Diamonds(MakeArrayView(Middle), FVector2f(6.5f, 6.5f), Inked(0.7f));
	Diamonds(MakeArrayView(Middle), FVector2f(5.f, 5.f), Style.Color(TEXT("thread.600")));
	Diamonds(MakeArrayView(Middle), FVector2f(3.8f, 3.8f), Style.Color(TEXT("thread.400")));
	Diamonds(MakeArrayView(Middle), FVector2f(1.7f, 1.7f), Style.Color(TEXT("cloak.500")));
}

void FBSUIPaint::CloseCross(const FBox2f& Rect, bool bHover)
{
	const FVector2f Centre = Rect.GetCenter();
	const float Radius = 0.5f * FMath::Min(Rect.GetSize().X, Rect.GetSize().Y) - 1.5f;
	if (Radius <= 3.f)
	{
		return;
	}
	Round(Centre, Radius + 1.2f, Style.Color(TEXT("cloak.950"), 0.75f));
	Round(Centre, Radius, Style.Color(bHover ? TEXT("thread.300") : TEXT("thread.500")));
	Round(Centre, Radius - 1.6f, Style.Color(bHover ? TEXT("cloak.700") : TEXT("cloak.900")));
	if (bHover)
	{
		const FLinearColor Warm = Style.Color(TEXT("thread.500"));
		Glow(Centre, FVector2f(Radius - 1.6f, Radius - 1.6f), FLinearColor(Warm.R, Warm.G, Warm.B, 0.4f), FLinearColor(Warm.R, Warm.G, Warm.B, 0.f));
	}
	const float Arm = 0.4f * Radius;
	const FLinearColor Cross = Style.Color(bHover ? TEXT("ivory") : TEXT("thread.300"));
	Line(Centre - FVector2f(Arm, Arm), Centre + FVector2f(Arm, Arm), 2.f, Cross);
	Line(Centre + FVector2f(-Arm, Arm), Centre + FVector2f(Arm, -Arm), 2.f, Cross);
}

void FBSUIPaint::Button(const FBox2f& Rect, const FString& Words, bool bHover, bool bPressed, bool bEnabled, bool bPrimary, bool bShrink)
{
	const FVector2f Size = Rect.GetSize();
	if (Size.X <= 4.f || Size.Y <= 4.f)
	{
		return;
	}
	const FLinearColor Ink = Style.Color(TEXT("cloak.950"));
	const auto Inked = [&Ink](float A) { return FLinearColor(Ink.R, Ink.G, Ink.B, A); };
	const bool bDown = bEnabled && bPressed;
	const bool bLit = bEnabled && bHover && !bDown;
	FLinearColor Top, Foot, Rim, Label;
	if (bPrimary)
	{
		Top = !bEnabled ? Style.Color(TEXT("thread.600"), 0.55f) : bDown ? Style.Color(TEXT("thread.500")) : bLit ? Style.Color(TEXT("thread.300")) : Style.Color(TEXT("thread.400"));
		Foot = !bEnabled ? Style.Color(TEXT("thread.700"), 0.55f) : bDown ? Style.Color(TEXT("thread.600")) : bLit ? Style.Color(TEXT("thread.400")) : Style.Color(TEXT("thread.500"));
		Rim = !bEnabled ? Style.Color(TEXT("thread.600"), 0.6f) : bDown ? Style.Color(TEXT("thread.300")) : Style.Color(TEXT("thread.200"));
		Label = Inked(bEnabled ? 1.f : 0.8f);
	}
	else
	{
		// A shade lighter than the panel at the top, so a button stands off the cloth behind it.
		Top = !bEnabled ? Style.Color(TEXT("cloak.800"), 0.6f) : bDown ? Style.Color(TEXT("cloak.900"), 0.95f) : bLit ? Style.Color(TEXT("cloak.500"), 0.95f) : Style.Color(TEXT("cloak.600"), 0.92f);
		Foot = !bEnabled ? Style.Color(TEXT("cloak.900"), 0.6f) : bDown ? Style.Color(TEXT("cloak.950"), 0.95f) : bLit ? Style.Color(TEXT("cloak.700"), 0.95f) : Style.Color(TEXT("cloak.800"), 0.92f);
		Rim = !bEnabled ? Style.Color(TEXT("thread.700"), 0.6f) : bDown ? Style.Color(TEXT("thread.400")) : bLit ? Style.Color(TEXT("thread.300")) : Style.Color(TEXT("thread.500"), 0.9f);
		Label = !bEnabled ? Style.Color(TEXT("ivory.faint"), 0.75f) : bLit ? Style.Color(TEXT("thread.200")) : Style.Color(TEXT("thread.300"));
	}
	const float One = Hairline(1.f);
	const FLinearColor Warm = Style.Color(bPrimary ? TEXT("thread.400") : TEXT("thread.500"));

	// Under the pointer a warm glow round the button.
	if (bLit)
	{
		SoftPlate(Rect, FVector2f(8.f, 8.f), FLinearColor(Warm.R, Warm.G, Warm.B, bPrimary ? 0.34f : 0.26f), false);
	}
	Outline(Rect.ExpandBy(One), One, Inked(bEnabled ? 0.7f : 0.45f));
	Gradient(Rect, Top, Top, Foot, Foot);
	// ... and inside it.
	if (bLit)
	{
		const FLinearColor Core = Style.Color(bPrimary ? TEXT("rune.core") : TEXT("thread.500"));
		Glow(Rect.GetCenter(), 0.5f * Size, FLinearColor(Core.R, Core.G, Core.B, bPrimary ? 0.45f : 0.3f), FLinearColor(Core.R, Core.G, Core.B, 0.f));
	}
	// A light line along the top inside, a shade along the foot: the face stands a little proud.
	const FLinearColor Shine = bPrimary ? Style.Color(TEXT("thread.200"), bEnabled ? 0.6f : 0.25f) : Style.Color(TEXT("ivory"), bEnabled ? 0.08f : 0.04f);
	Fill(FBox2f(FVector2f(Rect.Min.X + One, Rect.Min.Y + One), FVector2f(Rect.Max.X - One, Rect.Min.Y + 2.f * One)), Shine);
	Fill(FBox2f(FVector2f(Rect.Min.X + One, Rect.Max.Y - 2.f * One), FVector2f(Rect.Max.X - One, Rect.Max.Y - One)), Inked(bPrimary ? 0.22f : 0.3f));
	Outline(Rect, One, Rim);
	if (bLit && !bPrimary)
	{
		Outline(Rect.ExpandBy(-2.f * One), One, Style.Color(TEXT("thread.400"), 0.3f));
	}
	// A wide button wears a small diamond at each end of its rim.
	if (Size.X >= 120.f)
	{
		const float MiddleY = Rect.GetCenter().Y;
		const FVector2f Ends[2] = { FVector2f(Rect.Min.X, MiddleY), FVector2f(Rect.Max.X, MiddleY) };
		Diamonds(MakeArrayView(Ends), FVector2f(4.6f, 4.6f), Inked(bEnabled ? 0.7f : 0.4f));
		Diamonds(MakeArrayView(Ends), FVector2f(3.4f, 3.4f), Rim);
	}
	const float Sink = bDown ? 1.f : 0.f;
	FBSUITypeStyle Type = Style.Type(TEXT("button"));
	if (bShrink)
	{
		const FString Said = FBSText::Tr(Words);
		const float Wide = MeasureRaw(Type.bUpper ? FBSText::Upper(Said) : Said, Type.Font, Scale);
		const float Room = Size.X - 20.f;
		if (Wide > Room && Wide > 0.f)
		{
			Type = Style.Scaled(Type, FMath::Max(0.75f, Room / Wide));
		}
	}
	Text(Words, Type, FBox2f(FVector2f(Rect.Min.X + 10.f, Rect.Min.Y + Sink), FVector2f(Rect.Max.X - 10.f, Rect.Max.Y + Sink)), Label, EBSUIAlign::Centre);
}

void FBSUIPaint::Piece(FName Id, const FBox2f& Rect, const FLinearColor& Tint)
{
	const FTextureRef Texture = Resolve(Id);
	if (Texture.bPlain)
	{
		// No picture: a plain box. A white piece keeps its tint (a bar's fill), anything else its fallback colour.
		const FBSUIPiece& Plain = Style.Piece(Id);
		Quad(Texture, Rect, Pack(Plain.bTint ? Tint : FLinearColor(Texture.Fallback.R, Texture.Fallback.G, Texture.Fallback.B, Texture.Fallback.A * Tint.A)));
		return;
	}
	const FBSUIPiece& Info = Style.Piece(Id);
	const FColor Color = Pack(Tint);
	if (!Info.bSlice)
	{
		Quad(Texture, Rect, Color);
		return;
	}

	// Nine-slice: the borders keep their design size, the middle stretches.
	float Left = Info.SliceUV.Left * Info.Size.X;
	float Right = Info.SliceUV.Right * Info.Size.X;
	float Top = Info.SliceUV.Top * Info.Size.Y;
	float Bottom = Info.SliceUV.Bottom * Info.Size.Y;
	const FVector2f Size = Rect.GetSize();
	if (Left + Right > Size.X && Left + Right > 0.f)
	{
		const float Squeeze = Size.X / (Left + Right);
		Left *= Squeeze;
		Right *= Squeeze;
	}
	if (Top + Bottom > Size.Y && Top + Bottom > 0.f)
	{
		const float Squeeze = Size.Y / (Top + Bottom);
		Top *= Squeeze;
		Bottom *= Squeeze;
	}
	const float Xs[4] = { Rect.Min.X, Rect.Min.X + Left, Rect.Max.X - Right, Rect.Max.X };
	const float Ys[4] = { Rect.Min.Y, Rect.Min.Y + Top, Rect.Max.Y - Bottom, Rect.Max.Y };
	const float Us[4] = { 0.f, Info.SliceUV.Left, 1.f - Info.SliceUV.Right, 1.f };
	const float Vs[4] = { 0.f, Info.SliceUV.Top, 1.f - Info.SliceUV.Bottom, 1.f };

	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	Vertices.Reserve(16);
	Indices.Reserve(54);
	for (int32 Row = 0; Row < 4; ++Row)
	{
		for (int32 Column = 0; Column < 4; ++Column)
		{
			const FVector2f UV = Texture.StartUV + FVector2f(Us[Column], Vs[Row]) * Texture.SizeUV;
			Vertices.Add(Vertex(FVector2f(Xs[Column], Ys[Row]), UV, Color, true));
		}
	}
	for (int32 Row = 0; Row < 3; ++Row)
	{
		if (Ys[Row + 1] - Ys[Row] <= 0.f)
		{
			continue;
		}
		for (int32 Column = 0; Column < 3; ++Column)
		{
			if (Xs[Column + 1] - Xs[Column] <= 0.f)
			{
				continue;
			}
			const SlateIndex A = static_cast<SlateIndex>(Row * 4 + Column);
			const SlateIndex B = A + 1;
			const SlateIndex C = A + 4;
			const SlateIndex D = A + 5;
			Indices.Append({ A, B, C, C, B, D });
		}
	}
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::Item(FName Icon, const FBox2f& Rect, FName Quality, bool bWorn, const FLinearColor& Tint)
{
	static const FName Atlas(TEXT("item_icons"));
	const int32* Cell = Quality.IsNone() ? nullptr : Style.FindItemCell(Icon);
	if (Cell && Style.IsDrawable(Atlas))
	{
		// Inset the UVs from both sides so a neighbour cannot bleed in at small sizes.
		auto Tile = [&](int32 Index, const FBox2f& Box, FLinearColor Color)
		{
			const FVector2f Start((Index % 16) * 128.f, (Index / 16) * 128.f);
			PieceUV(Atlas, Box, (Start + FVector2f(2.f, 2.f)) / 2048.f, (Start + FVector2f(126.f, 126.f)) / 2048.f, Color);
		};
		FLinearColor Light = Style.Color(Quality);
		if (Quality == TEXT("item.common"))
		{
			Light = FLinearColor(0.78f, 0.8f, 0.82f);
		}
		else
		{
			// The name colours are pale enough for type. Deepen them on the larger pool of light.
			Light.R *= FMath::Sqrt(Light.R);
			Light.G *= FMath::Sqrt(Light.G);
			Light.B *= FMath::Sqrt(Light.B);
		}
		Tile(255, Rect, Light * Tint);
		const FVector2f Offset(0.f, Rect.GetSize().Y * 0.027f);
		Tile(*Cell, FBox2f(Rect.Min + Offset, Rect.Max + Offset), FLinearColor(0.f, 0.f, 0.f, Tint.A * 0.65f));
		Tile(*Cell, Rect, Tint);
	}
	else
	{
		Piece(Icon, Rect, Tint);
	}
	if (bWorn)
	{
		WornTick(Rect);
	}
}

void FBSUIPaint::WornTick(const FBox2f& Rect)
{
	const float R = FMath::Clamp(Rect.GetSize().X * 0.22f, 5.f, 13.f);
	const FVector2f C(Rect.Max.X - R, Rect.Min.Y + R);
	Round(C, R, FLinearColor(0.006f, 0.032f, 0.015f, 0.96f));
	const FLinearColor Green(0.18f, 1.f, 0.26f);
	const FVector2f Bend = C + FVector2f(-0.16f, 0.4f) * R;
	Line(C + FVector2f(-0.55f, -0.01f) * R, Bend, R * 0.33f, Green);
	Line(Bend, C + FVector2f(0.56f, -0.45f) * R, R * 0.33f, Green);
}

void FBSUIPaint::PieceUV(FName Id, const FBox2f& Rect, const FVector2f& UVMin, const FVector2f& UVMax, const FLinearColor& Tint)
{
	const FTextureRef Texture = Resolve(Id);
	const FColor Color = Pack(Texture.bPlain ? FLinearColor(Texture.Fallback.R, Texture.Fallback.G, Texture.Fallback.B, Texture.Fallback.A * Tint.A) : Tint);
	// The shares of the piece's picture, inside the place the piece has in its texture (an atlas keeps several).
	const FVector2f U0 = Texture.StartUV + UVMin * Texture.SizeUV;
	const FVector2f U1 = Texture.StartUV + UVMax * Texture.SizeUV;
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	Vertices.Reserve(4);
	Vertices.Add(Vertex(FVector2f(Rect.Min.X, Rect.Min.Y), FVector2f(U0.X, U0.Y), Color, true));
	Vertices.Add(Vertex(FVector2f(Rect.Max.X, Rect.Min.Y), FVector2f(U1.X, U0.Y), Color, true));
	Vertices.Add(Vertex(FVector2f(Rect.Min.X, Rect.Max.Y), FVector2f(U0.X, U1.Y), Color, true));
	Vertices.Add(Vertex(FVector2f(Rect.Max.X, Rect.Max.Y), FVector2f(U1.X, U1.Y), Color, true));
	Indices = { 0, 1, 2, 2, 1, 3 };
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::PushClip(const FBox2f& Rect)
{
	const FBox2f Absolute = ToAbsolute(Rect);
	Elements.PushClip(FSlateClippingZone(FSlateRect(Absolute.Min.X, Absolute.Min.Y, Absolute.Max.X, Absolute.Max.Y)));
}

void FBSUIPaint::PopClip()
{
	Elements.PopClip();
}

void FBSUIPaint::PieceAt(FName Id, const FVector2f& Centre, const FLinearColor& Tint, float InScale)
{
	const FVector2f Half = Style.Piece(Id).Size * (0.5f * InScale);
	Piece(Id, FBox2f(Centre - Half, Centre + Half), Tint);
}

void FBSUIPaint::PieceRotated(FName Id, const FVector2f& Centre, const FVector2f& Size, float Degrees, const FLinearColor& Tint)
{
	const FTextureRef Texture = Resolve(Id);
	const FColor Color = Pack(Texture.bPlain ? FLinearColor(Texture.Fallback.R, Texture.Fallback.G, Texture.Fallback.B, Texture.Fallback.A * Tint.A) : Tint);
	float Sine = 0.f, Cosine = 1.f;
	FMath::SinCos(&Sine, &Cosine, FMath::DegreesToRadians(Degrees));
	const FVector2f Half = Size * 0.5f;
	const FVector2f Corners[4] = { FVector2f(-Half.X, -Half.Y), FVector2f(Half.X, -Half.Y), FVector2f(-Half.X, Half.Y), FVector2f(Half.X, Half.Y) };
	const FVector2f UVs[4] = { FVector2f(0.f, 0.f), FVector2f(1.f, 0.f), FVector2f(0.f, 1.f), FVector2f(1.f, 1.f) };
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const FVector2f Turned(Corners[Index].X * Cosine - Corners[Index].Y * Sine, Corners[Index].X * Sine + Corners[Index].Y * Cosine);
		Vertices.Add(Vertex(Centre + Turned, Texture.StartUV + UVs[Index] * Texture.SizeUV, Color, false));
	}
	Indices = { 0, 1, 2, 2, 1, 3 };
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::Disc(FName Id, const FVector2f& Centre, float Radius, const FVector2f& UVCentre, const FVector2f& UVRadius, const FLinearColor& Tint)
{
	if (Radius <= 0.f)
	{
		return;
	}
	const FTextureRef Texture = Resolve(Id);
	const FColor Color = Pack(Texture.bPlain ? FLinearColor(Texture.Fallback.R, Texture.Fallback.G, Texture.Fallback.B, Texture.Fallback.A * Tint.A) : Tint);
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	const FVector2f Reach(FMath::Abs(UVRadius.X), FMath::Abs(UVRadius.Y));
	if (UVCentre.X - Reach.X >= 0.f && UVCentre.X + Reach.X <= 1.f && UVCentre.Y - Reach.Y >= 0.f && UVCentre.Y + Reach.Y <= 1.f)
	{
		// Wholly inside the picture: a fan from the centre, as always.
		Vertices.Reserve(DiscSegments + 1);
		Indices.Reserve(DiscSegments * 3);
		Vertices.Add(Vertex(Centre, Texture.StartUV + UVCentre * Texture.SizeUV, Color, false));
		for (int32 Index = 0; Index < DiscSegments; ++Index)
		{
			const float Angle = 2.f * UE_PI * static_cast<float>(Index) / DiscSegments;
			const FVector2f Direction(FMath::Cos(Angle), FMath::Sin(Angle));
			Vertices.Add(Vertex(Centre + Direction * Radius, Texture.StartUV + (UVCentre + Direction * UVRadius) * Texture.SizeUV, Color, false));
		}
		for (int32 Index = 0; Index < DiscSegments; ++Index)
		{
			Indices.Add(0);
			Indices.Add(static_cast<SlateIndex>(1 + Index));
			Indices.Add(static_cast<SlateIndex>(1 + (Index + 1) % DiscSegments));
		}
		Emit(Texture, Vertices, Indices);
		return;
	}
	// Reaching past the picture's edge (the minimap at the world's edge, light-009): the disc is cut to the picture (0 to 1
	// each way in its UVs) and draws only the picture's part; what lies beyond shows what is under it, never the picture's
	// last row of pixels stretched outward. Each corner keeps its screen point and its UV together, and a cut point takes
	// both from the same share of its edge (Sutherland-Hodgman against u >= 0, u <= 1, v >= 0, v <= 1).
	struct FCorner { FVector2f Screen; FVector2f UV; };
	TArray<FCorner> Ring;
	Ring.Reserve(DiscSegments);
	for (int32 Index = 0; Index < DiscSegments; ++Index)
	{
		const float Angle = 2.f * UE_PI * static_cast<float>(Index) / DiscSegments;
		const FVector2f Direction(FMath::Cos(Angle), FMath::Sin(Angle));
		Ring.Add({Centre + Direction * Radius, UVCentre + Direction * UVRadius});
	}
	for (int32 Side = 0; Side < 4 && Ring.Num() > 0; ++Side)
	{
		const int32 Axis = Side / 2;
		const float Limit = (Side % 2 == 0) ? 0.f : 1.f;
		auto Inside = [Axis, Limit, Side](const FVector2f& P) { return (Side % 2 == 0) ? P[Axis] >= Limit : P[Axis] <= Limit; };
		TArray<FCorner> Kept;
		Kept.Reserve(Ring.Num() + 4);
		for (int32 Index = 0; Index < Ring.Num(); ++Index)
		{
			const FCorner& A = Ring[Index];
			const FCorner& B = Ring[(Index + 1) % Ring.Num()];
			const bool bA = Inside(A.UV);
			const bool bB = Inside(B.UV);
			if (bA)
			{
				Kept.Add(A);
			}
			if (bA != bB)
			{
				const float Share = (Limit - A.UV[Axis]) / (B.UV[Axis] - A.UV[Axis]);
				Kept.Add({A.Screen + (B.Screen - A.Screen) * Share, A.UV + (B.UV - A.UV) * Share});
			}
		}
		Ring = MoveTemp(Kept);
	}
	if (Ring.Num() < 3)
	{
		return;
	}
	Vertices.Reserve(Ring.Num());
	Indices.Reserve((Ring.Num() - 2) * 3);
	for (const FCorner& Corner : Ring)
	{
		Vertices.Add(Vertex(Corner.Screen, Texture.StartUV + Corner.UV * Texture.SizeUV, Color, false));
	}
	// The cut disc is convex: a fan from its first corner.
	for (int32 Index = 1; Index + 1 < Ring.Num(); ++Index)
	{
		Indices.Add(0);
		Indices.Add(static_cast<SlateIndex>(Index));
		Indices.Add(static_cast<SlateIndex>(Index + 1));
	}
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::DiscPiece(FName Id, const FVector2f& Centre, float Radius, const FLinearColor& Tint)
{
	Disc(Id, Centre, Radius, FVector2f(0.5f, 0.5f), FVector2f(0.5f, 0.5f), Tint);
}

void FBSUIPaint::DiscFill(const FVector2f& Centre, float Radius, const FLinearColor& Color)
{
	Glow(Centre, FVector2f(Radius, Radius), Color, Color);
}

void FBSUIPaint::Wedge(const FBox2f& Rect, float Fraction, const FLinearColor& Color)
{
	Fraction = FMath::Clamp(Fraction, 0.f, 1.f);
	if (Fraction <= 0.f)
	{
		return;
	}
	if (Fraction >= 1.f)
	{
		Fill(Rect, Color);
		return;
	}
	const FTextureRef Texture = White();
	const FColor Packed = Pack(Color);
	const FVector2f UV = Texture.StartUV + Texture.SizeUV * 0.5f;
	const FVector2f Centre = Rect.GetCenter();
	const FVector2f Half = Rect.GetSize() * 0.5f;

	// A point on the square's edge at an angle clockwise from 12 o'clock.
	auto EdgePoint = [&](float Degrees)
	{
		float Sine = 0.f, Cosine = 1.f;
		FMath::SinCos(&Sine, &Cosine, FMath::DegreesToRadians(Degrees));
		const FVector2f Direction(Sine, -Cosine);
		const float Reach = 1.f / FMath::Max(FMath::Abs(Direction.X), FMath::Abs(Direction.Y));
		return Centre + FVector2f(Direction.X * Reach * Half.X, Direction.Y * Reach * Half.Y);
	};

	// The covered part runs from the moving edge round to 12 o'clock.
	const float Start = (1.f - Fraction) * 360.f;
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;
	Vertices.Add(Vertex(Centre, UV, Packed, false));
	Vertices.Add(Vertex(EdgePoint(Start), UV, Packed, false));
	for (float Corner : { 45.f, 135.f, 225.f, 315.f })
	{
		if (Corner > Start)
		{
			Vertices.Add(Vertex(EdgePoint(Corner), UV, Packed, false));
		}
	}
	Vertices.Add(Vertex(EdgePoint(360.f), UV, Packed, false));
	for (int32 Index = 1; Index + 1 < Vertices.Num(); ++Index)
	{
		Indices.Add(0);
		Indices.Add(static_cast<SlateIndex>(Index));
		Indices.Add(static_cast<SlateIndex>(Index + 1));
	}
	Emit(Texture, Vertices, Indices);
}

void FBSUIPaint::Bar(FName TrackPiece, FName FillPiece, const FBox2f& Rect, float Fraction, const FLinearColor& FillColor)
{
	Piece(TrackPiece, Rect);
	BarFill(FillPiece, Rect, Fraction, FillColor);
}

void FBSUIPaint::BarFill(FName FillPiece, const FBox2f& Rect, float Fraction, const FLinearColor& FillColor)
{
	Fraction = FMath::Clamp(Fraction, 0.f, 1.f);
	if (Fraction <= 0.f)
	{
		return;
	}
	const FBox2f Inner(Rect.Min + FVector2f(2.f, 2.f), Rect.Max - FVector2f(2.f, 2.f));
	const float Width = FMath::Max(Inner.GetSize().X * Fraction, FMath::Min(Inner.GetSize().Y, Inner.GetSize().X));
	Piece(FillPiece, FBox2f(Inner.Min, FVector2f(Inner.Min.X + Width, Inner.Max.Y)), FillColor);
}

float FBSUIPaint::MeasureAtScale(const FString& InText, const FSlateFontInfo& Font, float InScale)
{
	// Every text is measured and drawn in the player's language (FBSText): what is measured is what will be drawn.
	return MeasureRaw(FBSText::Tr(InText), Font, InScale);
}

float FBSUIPaint::MeasureRaw(const FString& InText, const FSlateFontInfo& Font, float InScale)
{
	BSUI_COST("texts measured");
	if (InText.IsEmpty() || !FSlateApplication::IsInitialized())
	{
		return 0.f;
	}
	// (The loading screen paints on a thread of its own.)
	if (!IsInGameThread())
	{
		return MeasureAnew(InText, Font, InScale);
	}
	const uint64 Key = FontKey(Font, InScale) ^ CityHash64(reinterpret_cast<const char*>(*InText), InText.Len() * sizeof(TCHAR));
	if (const FBSUIWidth* Known = KnownAnswer(KnownWidths, Key, InText, Font, InScale))
	{
		if (FBSUICost::IsChecked())
		{
			static const FName What(TEXT("widths of texts"));
			FBSUICost::Compare(What, FMath::Abs(Known->Width - MeasureAnew(InText, Font, InScale)));
		}
		return Known->Width;
	}
	const float Width = MeasureAnew(InText, Font, InScale);
	KeepAnswer(KnownWidths, Key, FBSUIWidth{ InText, Font, InScale, Width, KnownUntil(Key) });
	return Width;
}

float FBSUIPaint::MeasureAnew(const FString& InText, const FSlateFontInfo& Font, float InScale)
{
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	int32 CoinIndex;
	if (InText.FindChar(FBSPrice::Coin, CoinIndex))
	{
		const FString Spaces = InText.Replace(*FString::Chr(FBSPrice::Coin), PriceSpace, ESearchCase::CaseSensitive);
		return Measure->Measure(Spaces, Font, InScale).X / InScale;
	}
	if (NeedsArabicShaping(InText))
	{
		return ShapeArabic(InText, Font, InScale)->GetMeasuredWidth() / InScale;
	}
	const FVector2f Size = Measure->Measure(InText, Font, InScale);
	return Size.X / InScale;
}

FBSUITypeStyle FBSUIPaint::FitType(const FBSUIStyle& InStyle, const FString& InText, const FBSUITypeStyle& Type, float Width, float InScale, float MinPx, bool& OutFits)
{
	const FString Words = FBSText::Tr(InText);
	const FString Shown = Type.bUpper ? FBSText::Upper(Words) : Words;
	FBSUITypeStyle Made = Type;
	OutFits = Shown.IsEmpty() || MeasureRaw(Shown, Made.Font, InScale) <= Width;
	// One pixel at a time from the whole pixel under its size (15.5 tries 15 first): the largest size that fits, then
	// MinPx itself, never under it.
	for (float Px = FMath::CeilToFloat(Type.SizePx) - 1.f; !OutFits && Px > MinPx + 0.01f && Type.SizePx > 0.f; Px -= 1.f)
	{
		Made = InStyle.Scaled(Type, Px / Type.SizePx);
		OutFits = MeasureRaw(Shown, Made.Font, InScale) <= Width;
	}
	if (!OutFits && Type.SizePx > MinPx && MinPx > 0.f)
	{
		Made = InStyle.Scaled(Type, MinPx / Type.SizePx);
		OutFits = MeasureRaw(Shown, Made.Font, InScale) <= Width;
	}
	return Made;
}

FBSUITargetNameFit BSUIFitTargetName(const FBSUIStyle& Style, const FBSUIGroup& Group, const FString& Name, const FString& Kind, float LevelWidth, float InScale, float MinPx)
{
	FBSUITargetNameFit Fit;
	const FBox2f NameRect = Group.Part(TEXT("name"));
	const FBox2f LevelRect = Group.Part(TEXT("level"));
	const FBSUITypeStyle& NameType = Style.Type(TEXT("unit.name"));
	// The row ends at the level's number (or the level's place, with none).
	const float RowRight = LevelRect.Max.X - LevelWidth - (LevelWidth > 0.f ? 6.f : 0.f);
	Fit.NameRect = NameRect;
	if (!Kind.IsEmpty())
	{
		const FBSUITypeStyle& Small = Style.Type(TEXT("small"));
		const float KindWidth = FBSUIPaint::MeasureAtScale(Kind, Small.Font, InScale);
		Fit.KindRect = FBox2f(FVector2f(NameRect.Min.X, LevelRect.Min.Y), FVector2f(RowRight, LevelRect.Max.Y));
		Fit.NameRect.Max.X = FMath::Min(NameRect.Max.X + 30.f, RowRight - KindWidth - 8.f);
		Fit.NameType = FBSUIPaint::FitType(Style, Name, NameType, Fit.NameRect.GetSize().X, InScale, MinPx, Fit.bFits);
		if (Fit.bFits)
		{
			Fit.bKind = true;
			return Fit;
		}
	}
	// No kind, or no room beside it: the name has the row up to the level, never into a wide level's number.
	Fit.NameRect.Max.X = FMath::Max(NameRect.Min.X + 1.f, RowRight);
	Fit.NameType = FBSUIPaint::FitType(Style, Name, NameType, Fit.NameRect.GetSize().X, InScale, MinPx, Fit.bFits);
	return Fit;
}

float FBSUIPaint::GlyphHeight(const FSlateFontInfo& Font, float InScale)
{
	if (!FSlateApplication::IsInitialized())
	{
		return Font.Size / 0.75f;
	}
	auto Anew = [&Font, InScale]()
	{
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		return static_cast<float>(Measure->GetMaxCharacterHeight(Font, InScale)) / InScale;
	};
	if (!IsInGameThread())
	{
		return Anew();
	}
	const uint64 Key = FontKey(Font, InScale);
	if (const FBSUIWidth* Known = KnownAnswer(KnownHeights, Key, FString(), Font, InScale))
	{
		if (FBSUICost::IsChecked())
		{
			static const FName What(TEXT("heights of fonts"));
			FBSUICost::Compare(What, FMath::Abs(Known->Width - Anew()));
		}
		return Known->Width;
	}
	const float Height = Anew();
	KeepAnswer(KnownHeights, Key, FBSUIWidth{ FString(), Font, InScale, Height, KnownUntil(Key) });
	return Height;
}

float FBSUIPaint::Measure(const FString& InText, const FSlateFontInfo& Font) const
{
	return MeasureAtScale(InText, Font, Scale);
}

void FBSUIPaint::TextAt(const FString& InSource, const FBSUITypeStyle& Type, const FVector2f& Position, const FLinearColor& Color)
{
	FString InText = FBSText::Tr(InSource);
	if (InText.IsEmpty() || Color.A * Alpha <= 0.003f)
	{
		return;
	}
	int32 CoinIndex;
	if (InText.FindChar(FBSPrice::Coin, CoinIndex))
	{
		const float Space = MeasureRaw(PriceSpace, Type.Font, Scale);
		const float Diameter = FMath::Min(Type.LinePx, Space - 1.f);
		do
		{
			const FVector2f At(Position.X + MeasureRaw(InText.Left(CoinIndex), Type.Font, Scale) + (Space - Diameter) * 0.5f,
				Position.Y + (Type.LinePx - Diameter) * 0.5f);
			Piece(TEXT("coin_silver"), FBox2f(At, At + FVector2f(Diameter, Diameter)), FLinearColor(1.f, 1.f, 1.f, Color.A));
			InText.RemoveAt(CoinIndex, 1, EAllowShrinking::No);
			InText.InsertAt(CoinIndex, PriceSpace);
		}
		while (InText.FindChar(FBSPrice::Coin, CoinIndex));
	}
	BSUI_COST("texts handed over");
	const float Opacity = FMath::Clamp(Color.A * Alpha, 0.f, 1.f);
	const FVector2f At = Position + Origin;
	const FVector2f Box(4000.f, Type.LinePx + 8.f);
	const bool bShape = NeedsArabicShaping(InText);
	const auto DrawLine = [&](const FVector2f& Point, const FSlateFontInfo& LineFont, const FLinearColor& Tint)
	{
		const FPaintGeometry LineGeometry = Geometry.ToPaintGeometry(Box, FSlateLayoutTransform(Point));
		if (bShape)
		{
			FSlateDrawElement::MakeShapedText(Elements, Layer, LineGeometry, ShapeArabic(InText, LineFont, Scale),
				ESlateDrawEffect::None, Tint, LineFont.OutlineSettings.OutlineColor);
		}
		else
		{
			FSlateDrawElement::MakeText(Elements, Layer, LineGeometry, InText, LineFont, ESlateDrawEffect::None, Tint);
		}
	};

	if (Type.Shadow > 0 && Type.ShadowAlpha > 0.f)
	{
		// The shadow: the bare letters in the ink colour, a little lower. Slate has no blur, so it is drawn lighter
		// than the kit's soft shadow. An outlined text is drawn shifted right by its outline; the shadow follows.
		const float ShadowOpacity = Opacity * Type.ShadowAlpha * 0.75f;
		const FLinearColor InkColor = Type.Font.OutlineSettings.OutlineColor;
		const FVector2f Shift(static_cast<float>(Type.Font.OutlineSettings.OutlineSize), 0.f);
		DrawLine(At + Type.ShadowOffset + Shift, Type.ShadowFont, FLinearColor(InkColor.R, InkColor.G, InkColor.B, ShadowOpacity));
		Layer += 1;
	}

	FSlateFontInfo Font = Type.Font;
	Font.OutlineSettings.OutlineColor.A *= Opacity;
	DrawLine(At, Font, FLinearColor(Color.R, Color.G, Color.B, Opacity));
	Layer += 2;
}

float FBSUIPaint::Text(const FString& InSource, const FBSUITypeStyle& Type, const FBox2f& Rect, const FLinearColor& Color, EBSUIAlign Align, bool bEllipsis)
{
	const FString InText = FBSText::Tr(InSource);
	if (InText.IsEmpty())
	{
		return 0.f;
	}
	FString Shown = Type.bUpper ? FBSText::Upper(InText) : InText;
	float Width = MeasureRaw(Shown, Type.Font, Scale);
	const float Room = Rect.GetSize().X;
	if (bEllipsis && Room > 0.f && Width > Room)
	{
		NoteCut(InText, false);
		static const FString Dots(TEXT("\u2026"));
		while (Shown.Len() > 1 && Width > Room)
		{
			Shown.LeftChopInline(1);
			Shown.TrimEndInline();
			Width = MeasureRaw(Shown + Dots, Type.Font, Scale);
		}
		Shown += Dots;
	}
	// Tracking adds space after the last letter too; half of it is taken back so centred capitals sit in the middle.
	const float Trailing = Type.Font.LetterSpacing * 0.001f * Type.SizePx;
	float X = Rect.Min.X;
	if (Align == EBSUIAlign::Centre)
	{
		X = Rect.Min.X + (Room - Width + Trailing) * 0.5f;
	}
	else if (Align == EBSUIAlign::Right)
	{
		X = Rect.Max.X - Width + Trailing;
	}
	// Slate draws an outlined text shifted right by its outline; take that back.
	X -= static_cast<float>(Type.Font.OutlineSettings.OutlineSize);
	const float Y = Rect.Min.Y + (Rect.GetSize().Y - GlyphHeight(Type.Font, Scale)) * 0.5f;
	TextAt(Shown, Type, FVector2f(X, Y), Color);
	return Width;
}

namespace
{
	/** A character of Chinese or Japanese (or Korean) writing, or the first half of a pair of UTF-16 halves: a row may
	 *  break before and after it with no space (lang-002). */
	bool IsCjkChar(const TCHAR C)
	{
		// Full-width Latin letters and digits are letters of a word: a run of them stays together.
		const bool bWideWord = (C >= 0xFF10 && C <= 0xFF19) || (C >= 0xFF21 && C <= 0xFF3A) || (C >= 0xFF41 && C <= 0xFF5A);
		return !bWideWord && ((C >= 0x2E80 && C <= 0x9FFF) || (C >= 0xAC00 && C <= 0xD7AF) || (C >= 0xF900 && C <= 0xFAFF)
			|| (C >= 0xFE30 && C <= 0xFE4F) || (C >= 0xFF00 && C <= 0xFFEF) || (C >= 0xD800 && C <= 0xDBFF));
	}

	/** The wave dash of a range (6〜8): held to the characters on both sides, so a range is never cut. */
	bool IsRangeDash(const TCHAR C)
	{
		return C == 0x301C || C == 0xFF5E;
	}

	/** A mark that may not begin a row: stops, commas and colons, closing brackets and quotes, the ellipsis and the
	 *  dash, the iteration marks, the small kana and the long vowel mark. */
	bool MayNotBeginRow(const TCHAR C)
	{
		static const TCHAR* const Marks =
			TEXT("!),.:;?]}%\u2014\u2019\u201D\u2025\u2026\u3001\u3002\u3005\u3009\u300B\u300D\u300F\u3011\u3015\u3017\u3019\u301B\u301E\u301F\u303B")
			TEXT("\u3041\u3043\u3045\u3047\u3049\u3063\u3083\u3085\u3087\u308E\u3095\u3096\u309D\u309E")
			TEXT("\u30A1\u30A3\u30A5\u30A7\u30A9\u30C3\u30E3\u30E5\u30E7\u30EE\u30F5\u30F6\u30FB\u30FC\u30FD\u30FE")
			TEXT("\uFF01\uFF05\uFF09\uFF0C\uFF0E\uFF1A\uFF1B\uFF1F\uFF3D\uFF5D\uFF61\uFF63\uFF64");
		// '>' closes a guild's name (<{Guild}>), as a bracket does.
		return C != 0 && (FCString::Strchr(Marks, C) != nullptr || IsRangeDash(C) || C == TEXT('>'));
	}

	/** A mark that may not end a row: opening brackets and quotes. */
	bool MayNotEndRow(const TCHAR C)
	{
		static const TCHAR* const Marks = TEXT("([{\u2018\u201C\u3008\u300A\u300C\u300E\u3010\u3014\u3016\uFF08\uFF3B\uFF5B");
		// '<' opens a guild's name (<{Guild}>), as a bracket does.
		return C != 0 && (FCString::Strchr(Marks, C) != nullptr || IsRangeDash(C) || C == TEXT('<'));
	}
}

void FBSUIPaint::BreakPieces(const FString& InText, TArray<FString>& OutPieces, TArray<bool>& OutSpaced)
{
	OutPieces.Reset();
	OutSpaced.Reset();
	FString Piece;
	bool bPieceSpaced = false;   // a space stood before the piece being built
	bool bSpaceSeen = false;     // a space since the last piece (spaces before the first piece are dropped, as before)
	bool bLastCjk = false;       // the piece being built ends in a CJK character
	bool bHoldNext = false;      // the piece being built ends in a mark that may not end a row
	const int32 Length = InText.Len();
	for (int32 Index = 0; Index < Length; ++Index)
	{
		const TCHAR C = InText[Index];
		if (C == TEXT(' '))
		{
			if (!Piece.IsEmpty())
			{
				OutPieces.Add(MoveTemp(Piece));
				OutSpaced.Add(bPieceSpaced);
				Piece.Reset();
			}
			bSpaceSeen = OutPieces.Num() > 0;
			bHoldNext = false;
			continue;
		}
		const bool bCjk = IsCjkChar(C);
		// Letters of one word stay together; a CJK character starts a piece of its own unless the mark before it may not
		// end a row or it may not begin one.
		const bool bJoin = !Piece.IsEmpty() && (bHoldNext || MayNotBeginRow(C) || (!bCjk && !bLastCjk));
		if (!Piece.IsEmpty() && !bJoin)
		{
			OutPieces.Add(MoveTemp(Piece));
			OutSpaced.Add(bPieceSpaced);
			Piece.Reset();
		}
		if (Piece.IsEmpty())
		{
			bPieceSpaced = bSpaceSeen;
			bSpaceSeen = false;
		}
		Piece.AppendChar(C);
		// A pair of UTF-16 halves is one character: never split it.
		if (C >= 0xD800 && C <= 0xDBFF && Index + 1 < Length && InText[Index + 1] >= 0xDC00 && InText[Index + 1] <= 0xDFFF)
		{
			Piece.AppendChar(InText[++Index]);
		}
		bLastCjk = bCjk;
		bHoldNext = MayNotEndRow(C);
	}
	if (!Piece.IsEmpty())
	{
		OutPieces.Add(MoveTemp(Piece));
		OutSpaced.Add(bPieceSpaced);
	}
}

void FBSUIPaint::WrapText(const FString& InSource, const FSlateFontInfo& Font, float Width, float InScale, int32 MaxRows, TArray<FString>& OutRows)
{
	// The whole text is put into the player's language first, then broken into rows (the rows are drawn as they are).
	const FString InText = FBSText::Tr(InSource);
	OutRows.Reset();
	TArray<FString> Words;
	TArray<bool> Spaced;
	BreakPieces(InText, Words, Spaced);
	FString Row;
	for (int32 Index = 0; Index < Words.Num(); ++Index)
	{
		const FString Try = Row.IsEmpty() ? Words[Index] : Row + (Spaced[Index] ? TEXT(" ") : TEXT("")) + Words[Index];
		if (Row.IsEmpty() || MeasureRaw(Try, Font, InScale) <= Width)
		{
			Row = Try;
			continue;
		}
		if (MaxRows > 0 && OutRows.Num() + 1 >= MaxRows)
		{
			Row += TEXT("\u2026");
			NoteCut(InText, true);
			break;
		}
		OutRows.Add(Row);
		Row = Words[Index];
	}
	if (!Row.IsEmpty())
	{
		OutRows.Add(Row);
	}
}

namespace
{
	bool GCountCuts = false;
	/** The texts cut since counting began, and how: bit 1 it lost rows, bit 2 one line of it was shortened (a text
	 *  may be cut both ways in two places: both are kept). */
	TMap<FString, uint8> GCutTexts;
}

void FBSUIPaint::CountCuts(bool bOn)
{
	GCountCuts = bOn;
	if (bOn)
	{
		// Forgotten only when counting begins: what was counted can still be read after "stop".
		GCutTexts.Reset();
	}
}

void FBSUIPaint::NoteCut(const FString& Whole, bool bRows)
{
	if (GCountCuts)
	{
		GCutTexts.FindOrAdd(Whole) |= bRows ? 1 : 2;
	}
}

int32 FBSUIPaint::GetCuts(bool bRows, TArray<FString>* OutTexts)
{
	int32 Count = 0;
	for (const TPair<FString, uint8>& Cut : GCutTexts)
	{
		if ((Cut.Value & (bRows ? 1 : 2)) != 0)
		{
			++Count;
			if (OutTexts)
			{
				OutTexts->Add(Cut.Key);
			}
		}
	}
	return Count;
}

FBox2f FBSUIPaint::ToAbsolute(const FBox2f& Rect) const
{
	return FBox2f(FVector2f(Geometry.LocalToAbsolute(FVector2D(Rect.Min + Origin))), FVector2f(Geometry.LocalToAbsolute(FVector2D(Rect.Max + Origin))));
}
