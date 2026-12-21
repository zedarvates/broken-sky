// The loading screen's picture. Everything here only reads the look it was given: it is drawn by the engine's
// loading thread while a level loads and by the game's own picture afterwards.

#include "SBSLoadingScreen.h"
#include "BSUIPaint.h"
#include "BSScenery.h"
#include "BSText.h"
#include "HAL/PlatformTime.h"
#include "Rendering/DrawElements.h"

namespace
{
	float Smooth(float Value)
	{
		const float T = FMath::Clamp(Value, 0.f, 1.f);
		return T * T * (3.f - 2.f * T);
	}

	// The eight points and the orbit are drawn by Slate, even when the game thread is loading.
	void DrawCompass(FBSUIPaint& Paint, const FVector2f& P, float Phase, FLinearColor Gold, FLinearColor Ink)
	{
		Paint.DiscFill(P, 21.f, Ink);
		Paint.Ring(P, 19.f, 20.5f, Gold, Gold);
		Paint.Ring(P, 15.f, 16.f, Gold * 0.6f, Gold * 0.6f);
		for (int32 K = 0; K < 8; ++K)
		{
			const float Angle = K * (UE_PI * 0.25f);
			const FVector2f Axis(FMath::Cos(Angle), FMath::Sin(Angle));
			const FVector2f Perp(-Axis.Y, Axis.X);
			const FVector2f Tip = P + Axis * (K % 2 ? 13.f : 26.f);
			const FVector2f Base = P + Axis * 4.f;
			Paint.Line(Base + Perp * 3.f, Tip, 1.6f, Gold);
			Paint.Line(Base - Perp * 3.f, Tip, 1.6f, Gold);
		}
		Paint.DiscFill(P, 4.5f, Gold);
		const FVector2f Light = P + FVector2f(FMath::Sin(Phase), -FMath::Cos(Phase)) * 20.f;
		Paint.Glow(Light, FVector2f(10.f, 10.f), Gold, FLinearColor(1.f, 0.55f, 0.1f, 0.f));
		Paint.DiscFill(Light, 2.5f, FLinearColor::White);
	}
}

float FBSLoadingLook::AlphaAt(double Now) const
{
	const float Dark = DarkSeconds.load();
	const float Come = Dark > 0.f ? Dark : FadeInSeconds;
	const float In = Come > 0.f ? Smooth(static_cast<float>((Now - FadeInStart) / Come)) : 1.f;
	const float Out = FadeOutStart < 0.0 ? 1.f : 1.f - Smooth(static_cast<float>((Now - FadeOutStart) / FMath::Max(FadeOutSeconds, 0.01f)));
	return In * Out;
}

float FBSLoadingLook::ArtAlphaAt(double Now) const
{
	const float Dark = DarkSeconds.load();
	if (Dark <= 0.f)
	{
		return AlphaAt(Now);
	}
	const double Since = Now - FadeInStart.load() - Dark;
	const float In = FadeInSeconds > 0.f ? Smooth(static_cast<float>(Since / FadeInSeconds)) : (Since >= 0.0 ? 1.f : 0.f);
	const float Out = FadeOutStart < 0.0 ? 1.f : 1.f - Smooth(static_cast<float>((Now - FadeOutStart) / FMath::Max(FadeOutSeconds, 0.01f)));
	return In * Out;
}

float FBSLoadingLook::BarAt(double Now) const
{
	float Value = BarFloor.load(std::memory_order_relaxed);
	const double From = LoadFrom.load(std::memory_order_relaxed);
	if (From >= 0.0)
	{
		// While a level loads nothing says how far it is: the bar goes on the clock towards LoadShare, slower and slower,
		// at 86 percent of it after LoadSeconds, never all the way.
		const float T = static_cast<float>((Now - From) / FMath::Max(LoadSeconds, 1.f));
		Value = FMath::Max(Value, LoadShare * (1.f - FMath::Exp(-2.f * T)));
	}
	return FMath::Clamp(Value, 0.f, 1.f);
}

void FBSLoadingLook::NoteBar(float Value, bool bByLoadingThread)
{
	const float Before = BarLast.exchange(Value, std::memory_order_relaxed);
	if (BarPaints.fetch_add(1, std::memory_order_relaxed) == 0 || Before < 0.f)
	{
		BarFirst.store(Value, std::memory_order_relaxed);
	}
	else if (Value > Before + 0.0005f)
	{
		BarRises.fetch_add(1, std::memory_order_relaxed);
		if (bByLoadingThread)
		{
			BarMovieRises.fetch_add(1, std::memory_order_relaxed);
		}
	}
	else if (Value < Before - 0.0005f)
	{
		BarFalls.fetch_add(1, std::memory_order_relaxed);
	}
}

void FBSLoadingLook::ResetBarCount()
{
	BarPaints = 0;
	BarRises = 0;
	BarFalls = 0;
	BarMovieRises = 0;
	BarFirst = -1.f;
	BarLast = -1.f;
}

void SBSLoadingScreen::Construct(const FArguments& InArgs, const TSharedRef<FBSLoadingLook, ESPMode::ThreadSafe>& InLook, bool bInMovie)
{
	Look = InLook;
	bMovie = bInMovie;
	// On the game's picture the guard (UBSLoadingSubsystem::BlockInput) holds every key and click while the screen is
	// up and lets them go as it begins to lift: the pointer passes this widget, so that a click in the fade-out reaches
	// what lies under it. The engine's loading thread draws the other one in a window of its own, where it takes them.
	SetVisibility(bMovie ? EVisibility::Visible : EVisibility::HitTestInvisible);
}

float SBSLoadingScreen::ScaleFor(const FBSLoadingLook& Look, const FVector2f& Pixels)
{
	// The interface's own rule (SBSHudRoot::Tick), so the logo stands where the title's does.
	const float Fit = FMath::Min(Pixels.X / FMath::Max(Look.ReferenceSize.X, 1.f), Pixels.Y / FMath::Max(Look.ReferenceSize.Y, 1.f));
	const float Room = FMath::Min(Pixels.X / FMath::Max(Look.MinSheetSize.X, 1.f), Pixels.Y / FMath::Max(Look.MinSheetSize.Y, 1.f));
	return FMath::Max(FMath::Min(FMath::Clamp(Fit, Look.MinScale, Look.MaxScale) * Look.Boost, Room), 0.05f);
}

FBox2f SBSLoadingScreen::PlateRect(const FBSLoadingLook& Look, const FVector2f& Screen, int32 Rows)
{
	const float Width = FMath::Min(Look.PlateSize.X, Screen.X - 96.f);
	const FVector2f Min((Screen.X - Width) * 0.5f, Screen.Y - Look.PlateFromFoot - Look.PlateSize.Y);
	return FBox2f(Min, Min + FVector2f(Width, Look.PlateSize.Y));
}

int32 SBSLoadingScreen::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	if (!Look.IsValid() || !Look->Style.IsValid() || !Look->Style->IsLoaded())
	{
		return LayerId;
	}
	const FBSLoadingLook& Is = *Look;
	const double Now = FPlatformTime::Seconds();
	const float Alpha = Is.AlphaAt(Now);
	(bMovie ? Look->MoviePaints : Look->GamePaints).fetch_add(1, std::memory_order_relaxed);
	if (Alpha <= 0.002f)
	{
		return LayerId;
	}

	// The picture in design pixels: this widget is laid out in real pixels, the kit is drawn at the interface's scale.
	const float Outer = FMath::Max(AllottedGeometry.Scale, 0.01f);
	const FVector2f Pixels = FVector2f(AllottedGeometry.GetLocalSize()) * Outer;
	if (Pixels.X < 8.f || Pixels.Y < 8.f)
	{
		return LayerId;
	}
	const float Scale = ScaleFor(Is, Pixels);
	const FVector2f Screen = Pixels / Scale;
	const FGeometry Design = AllottedGeometry.MakeChild(FVector2D(Screen), FSlateLayoutTransform(Scale / Outer));
	FBSUIStyle& Style = *Is.Style;
	const FBox2f Whole(FVector2f::ZeroVector, Screen);
	const float Seconds = FMath::Max(static_cast<float>(Now - Is.FadeInStart.load() - Is.DarkSeconds.load()), 0.f);

	FBSUIPaint Paint(Style, Design, OutDrawElements, LayerId + 1, Alpha);
	// The cloth under everything: nothing of the world shows through a screen that is whole.
	Paint.Fill(Whole, Style.Color(TEXT("cloak.950")));
	int32 Layer = Paint.GetLayer() + 1;
	// Everything over it: with the cloth, or (a screen that goes dark first) after it.
	const float Art = Is.ArtAlphaAt(Now);
	if (Art <= 0.002f)
	{
		return Layer;
	}

	if (Is.bHasStill)
	{
		DrawBrush = Is.Still;
		DrawBrush.SetUVRegion(BSScenery::Window(Screen, Is.StillSize, Seconds, Is.StillDrift, Is.StillDriftSeconds));
		const float Bright = FMath::Clamp(Is.StillBrightness, 0.f, 1.f);
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, Design.ToPaintGeometry(), &DrawBrush, ESlateDrawEffect::None, FLinearColor(Bright, Bright, Bright, Art));
		++Layer;
	}

	FBSUIPaint Over(Style, Design, OutDrawElements, Layer, Art);
	// Darker at the top where the name stands and at the foot where the words are, as the title has it.
	const FLinearColor Dark = Style.Color(TEXT("cloak.950"), 0.92f);
	const FLinearColor Clear = Style.Color(TEXT("cloak.950"), 0.f);
	Over.Gradient(FBox2f(FVector2f::ZeroVector, FVector2f(Screen.X * 0.35f, Screen.Y * 0.37f)), Dark, Clear, Clear, Clear);
	Over.Gradient(FBox2f(FVector2f(0.f, Screen.Y * 0.52f), Screen), Clear, Clear, Dark, Dark);

	// The logo: the first of its pieces that could be drawn when the screen came (FBSLoadingLook::LogoPick); the
	// expansion's in the top left corner, clear of the still's middle; the old wordmark where the title has it; none: the
	// title's name in letters there.
	const int32 Pick = Is.LogoPick.load();
	const bool bPicked = Pick >= 0 && Pick < Is.NumLogos;
	const bool bCorner = bPicked && Is.bLogoCorner[Pick];
	FBox2f Logo(FVector2f((Screen.X - 760.f) * 0.5f, 52.f), FVector2f((Screen.X + 760.f) * 0.5f, 242.f));
	if (bCorner)
	{
		// Fitted to the picture's width and to its height (never more than a third of it), its shape kept.
		float Width = FMath::Min(Is.LogoWidth, Screen.X * 0.4f);
		float Height = Width * Is.LogoSizes[Pick].Y / FMath::Max(Is.LogoSizes[Pick].X, 1.f);
		const float Room = Screen.Y * 0.34f;
		if (Height > Room && Room > 8.f)
		{
			Width *= Room / Height;
			Height = Room;
		}
		Logo = FBox2f(FVector2f(Is.LogoInset, Is.LogoInset), FVector2f(Is.LogoInset + Width, Is.LogoInset + Height));
	}
	else
	{
		const FBSUIGroup& LogoGroup = Style.Group(TEXT("title.logo"));
		if (LogoGroup.bValid)
		{
			const FVector2f Min = LogoGroup.Anchor * Screen + LogoGroup.Offset - LogoGroup.Anchor * LogoGroup.Size;
			Logo = FBox2f(Min, Min + LogoGroup.Size);
		}
	}
	if (bPicked)
	{
		if (bCorner)
		{
			// The line under the letters ("BROKEN SKY", gold, thin) has no ground of its own: a soft dark plate under it
			// reads on a bright still (22 Nov 2026, the comb: it was faint over Highcrown's pale walls).
			const FVector2f Size = Logo.GetSize();
			Over.SoftPlate(FBox2f(FVector2f(Logo.Min.X + Size.X * 0.2f, Logo.Min.Y + Size.Y * 0.8f), FVector2f(Logo.Max.X - Size.X * 0.2f, Logo.Min.Y + Size.Y * 0.92f)),
				FVector2f(56.f, 22.f), Style.Color(TEXT("cloak.950"), 0.6f));
		}
		Over.Piece(Is.LogoPieces[Pick], Logo);
	}
	else
	{
		Over.Text(BSLOC("The Broken Sky"), Style.Type(TEXT("title.game")), Logo, Style.Color(TEXT("thread.300")), EBSUIAlign::Centre);
	}

	// Leave the painted paper visible to either side. A band of ink falls away at the edges and behind the heading.
	const FBox2f Plate = PlateRect(Is, Screen, 0);
	const float Middle = Screen.X * 0.5f;
	const float Span = Plate.GetSize().X * 0.5f;
	const FLinearColor Gold = Style.Color(TEXT("thread.300"));
	const FLinearColor Light = Style.Color(TEXT("thread.200"));
	const FLinearColor Bronze = Style.Color(TEXT("thread.400"), 0.7f);
	const FLinearColor Ink(0.008f, 0.023f, 0.044f, 0.96f);
	const FLinearColor Mist(0.016f, 0.084f, 0.132f, 0.f);
	const float RuleY = Plate.Min.Y + 6.f;
	const FVector2f Seal(Middle, RuleY);
	Over.SoftPlate(FBox2f(Plate.Min + FVector2f(12.f, 10.f), Plate.Max + FVector2f(-12.f, 32.f)),
		FVector2f(Span * 0.46f, 112.f), Ink);
	Over.Glow(Seal, FVector2f(Span, 125.f), FLinearColor(0.027f, 0.116f, 0.169f, 0.62f), Mist);
	for (float Side : { -1.f, 1.f })
	{
		const FVector2f A = Seal + FVector2f(Side * 32.f, 0.f);
		const FVector2f B = Seal + FVector2f(Side * (Span - 14.f), 0.f);
		const FVector2f Down(0.f, 4.f);
		Over.Line(A, B, Over.Hairline(1.5f), Gold);
		Over.Line(A + FVector2f(Side * 14.f, 0.f) + Down, B - FVector2f(Side * 26.f, 0.f) + Down, Over.Hairline(), Bronze);
		const FVector2f Gems[] = { B, A };
		Over.Diamonds(Gems, FVector2f(5.f, 4.f), Light);
	}
	const float Cycle = FMath::Max(Is.ThreadDrawSeconds + Is.ThreadRestSeconds + Is.ThreadFadeSeconds, 0.5f);
	DrawCompass(Over, Seal, FMath::Fmod(Seconds, Cycle) * (2.f * UE_PI / Cycle), Light, Ink);

	// The type is large enough to read across the room. Wrap once for each line, resolution and scale.
	const float TextWidth = Plate.GetSize().X - 24.f;
	const FBSUITypeStyle Words = Style.Scaled(Style.Type(TEXT("tip")), 1.18f);
	const FBSUITypeStyle Label = Style.Scaled(Style.Type(TEXT("body.bold")), 1.18f);
	if (WrappedSerial != Is.Serial || !FMath::IsNearlyEqual(WrappedWidth, TextWidth) || !FMath::IsNearlyEqual(WrappedScale, Scale, 0.001f))
	{
		WrappedSerial = Is.Serial;
		WrappedScale = Scale;
		WrappedWidth = TextWidth;
		FBSUIPaint::WrapText(Is.Line, Words.Font, TextWidth, Scale, 3, Rows);
	}
	const float Height = Words.LinePx * static_cast<float>(Rows.Num()) + Label.LinePx + 7.f;
	float Y = RuleY + 30.f + FMath::Max((Plate.Max.Y - RuleY - 26.f - Height) * 0.5f, 0.f);
	auto RowBox = [&](float LineHeight)
	{
		return FBox2f(FVector2f(Plate.Min.X + 12.f, Y), FVector2f(Plate.Max.X - 12.f, Y + LineHeight));
	};
	Over.Text(Is.Label, Label, RowBox(Label.LinePx), Gold, EBSUIAlign::Centre);
	Y += Label.LinePx + 7.f;
	for (const FString& Row : Rows)
	{
		Over.Text(Row, Words, RowBox(Words.LinePx), Style.Color(TEXT("ivory")), EBSUIAlign::Centre, false);
		Y += Words.LinePx;
	}
	Layer = Over.GetLayer() + 1;

	// The destination sits on the painting. Leave room between the name and the needle of the compass.
	if (!bMovie && !Is.Place.IsEmpty() && Is.PlaceFrom >= 0.0)
	{
		const float NameAlpha = Smooth(static_cast<float>((Now - Is.PlaceFrom) / FMath::Max(Is.PlaceFadeSeconds, 0.01f)));
		if (NameAlpha > 0.002f)
		{
			FBSUIPaint Name(Style, Design, OutDrawElements, Layer, Art * NameAlpha);
			const float Foot = RuleY - 24.f - Is.PlaceGap;
			auto Heading = [&](const FString& Text, FBSUITypeStyle Type, float Bottom, FLinearColor Tint)
			{
				const FString Shown = FBSText::Tr(Text);
				const float Width = Name.Measure(Type.bUpper ? FBSText::Upper(Shown) : Shown, Type.Font);
				if (Width > Screen.X - 112.f)
				{
					Type = Style.Scaled(Type, (Screen.X - 112.f) / Width);
				}
				const FBox2f Row(FVector2f(48.f, Bottom - Type.LinePx), FVector2f(Screen.X - 48.f, Bottom));
				const FVector2f Radius(FMath::Min(Width * 0.5f + 160.f, Screen.X * 0.55f), Type.LinePx + 38.f);
				Name.Glow(Row.GetCenter(), Radius, Dark, Clear);
				Name.Text(Text, Type, Row, Tint, EBSUIAlign::Centre, false);
				return Row.Min.Y;
			};
			const float Top = Heading(Is.Place, Style.Outlined(Style.Type(TEXT("banner.zone")), 2), Foot, Style.Color(TEXT("ivory")));
			if (!Is.Region.IsEmpty() && !Is.Region.Equals(Is.Place, ESearchCase::IgnoreCase))
			{
				Heading(Is.Region, Style.Outlined(Style.Type(TEXT("banner.sub")), 2), Top, Light);
			}
			Layer = Name.GetLayer() + 1;
		}
	}

	// The real progress value is independent of the compass. The bright leading jewel stays on its exact value.
	if (Is.bBar)
	{
		const float Value = Is.BarAt(Now);
		Look->NoteBar(Value, bMovie);
		const FBox2f Track(FVector2f(Plate.Min.X + 38.f, Plate.Max.Y + 23.f), FVector2f(Plate.Max.X - 38.f, Plate.Max.Y + 35.f));
		FBSUIPaint Bar(Style, Design, OutDrawElements, Layer, Art);
		const float Axis = Track.GetCenter().Y;
		Bar.Fill(Track.ExpandBy(4.f), Ink);
		Bar.ChamferBand(Track.ExpandBy(4.f), 5.f, 1.5f, Bronze);
		const FVector2f Ends[] = { FVector2f(Track.Min.X - 15.f, Axis), FVector2f(Track.Max.X + 15.f, Axis) };
		Bar.Diamonds(Ends, FVector2f(12.f, 12.f), Gold);
		Bar.Diamonds(Ends, FVector2f(9.f, 9.f), Ink);
		Bar.Diamonds(Ends, FVector2f(4.f, 4.f), Light);
		if (Value > 0.002f)
		{
			const float HeadX = FMath::Lerp(Track.Min.X, Track.Max.X, Value);
			const FLinearColor Amber(0.84f, 0.30f, 0.032f);
			Bar.Gradient(FBox2f(Track.Min, FVector2f(HeadX, Track.Max.Y)), Gold, Light, Amber, Gold);
			Bar.Line(Track.Min + FVector2f(0.f, 2.f), FVector2f(HeadX, Track.Min.Y + 2.f), 1.5f, Light);
			const FVector2f Head[] = { FVector2f(HeadX, Axis) };
			Bar.Glow(Head[0], FVector2f(40.f, 23.f), Style.Color(TEXT("rune.amber"), 0.86f), Style.Color(TEXT("rune.amber"), 0.f));
			Bar.Diamonds(Head, FVector2f(7.f, 12.f), Light);
			Bar.Diamonds(Head, FVector2f(4.f, 7.f), FLinearColor::White);
		}
		Layer = Bar.GetLayer() + 1;
	}
	return Layer;
}
