#include "BSUINews.h"
#include "BSText.h"
#include "BSUIPaint.h"
#include "BSUISettings.h"
#include "BSUISubsystem.h"
#include "BrokenSky.h"
#include "SBSHud.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

namespace
{
	/** The words as they are drawn: in the player's language, in capitals for a style in capitals. */
	FString ShownWords(const FString& Words, bool bUpper)
	{
		const FString Said = FBSText::Tr(Words);
		return bUpper ? FBSText::Upper(Said) : Said;
	}

	/**
	 * The last steps of a fit: font sizes are not drawn exactly in proportion, so the tries in proportion can stop a
	 * pixel or two too wide, and FBSUIPaint::Text would end the line in an ellipsis (9 Dec 2026: "The Cross on the Map"
	 * measured 237 px in its 236 at 83 percent and was drawn "THE CROSS ON THE M..."). From there a hundredth of the
	 * size smaller at a time, never under Smallest, until WidthOf the style fits Room.
	 */
	template <typename FWidthOf>
	void ShrinkToRoom(const FBSUIStyle& Style, const FBSUITypeStyle& Base, float Room, float Smallest, const FWidthOf& WidthOf, FBSUITypeStyle& Fitted, float& Width, float& Share)
	{
		while (Width > Room && Share > Smallest)
		{
			Share = FMath::Max(Share - 0.01f, Smallest);
			Fitted = Style.Scaled(Base, Share);
			Width = WidthOf(Fitted);
		}
	}

	/**
	 * A line's style made to fit Room design pixels: drawn smaller, down to Smallest of its own size, while it is wider.
	 * Font sizes are not drawn exactly in proportion, so it tries again from what it measured. OutWidth: as measured.
	 */
	FBSUITypeStyle FitLine(const FBSUIStyle& Style, const FBSUITypeStyle& Type, const FString& Shown, float Room, float Smallest, float Scale, float& OutWidth, float& OutShare)
	{
		FBSUITypeStyle Fitted = Type;
		OutShare = 1.f;
		OutWidth = FBSUIPaint::MeasureRaw(Shown, Fitted.Font, Scale);
		for (int32 Try = 0; Try < 4 && OutWidth > Room && OutWidth > 0.f && OutShare > Smallest; ++Try)
		{
			OutShare = FMath::Max(OutShare * Room / OutWidth, Smallest);
			Fitted = Style.Scaled(Type, OutShare);
			OutWidth = FBSUIPaint::MeasureRaw(Shown, Fitted.Font, Scale);
		}
		ShrinkToRoom(Style, Type, Room, Smallest, [&Shown, Scale](const FBSUITypeStyle& Made) { return FBSUIPaint::MeasureRaw(Shown, Made.Font, Scale); }, Fitted, OutWidth, OutShare);
		return Fitted;
	}

	/** The width a line is drawn at in Room: FBSUIPaint::Text ends a line too wide for its rectangle in an ellipsis,
	 *  letter by letter, as here; bCut says it did. Measured at the paint's scale, as Text measures. */
	float DrawnWidth(const FString& Shown, const FBSUITypeStyle& Type, float Room, float Scale, float Width, bool& bCut)
	{
		bCut = Room > 0.f && Width > Room;
		if (!bCut)
		{
			return Width;
		}
		static const FString Dots(TEXT("\u2026"));
		FString Left = Shown;
		while (Left.Len() > 1 && Width > Room)
		{
			Left.LeftChopInline(1);
			Left.TrimEndInline();
			Width = FBSUIPaint::MeasureRaw(Left + Dots, Type.Font, Scale);
		}
		return Width;
	}

	/**
	 * The one break that makes two rows of Shown with the wider row narrowest, between the pieces FBSUIPaint::BreakPieces
	 * gives (a word, or a Chinese or Japanese character with its marks; never inside a word). Measured in Font at Scale.
	 * False when Shown is one piece and cannot break.
	 */
	bool SplitTwoRows(const FString& Shown, const FSlateFontInfo& Font, float Scale, FString& OutFirst, FString& OutSecond, float& OutWidest)
	{
		TArray<FString> Pieces;
		TArray<bool> Spaced;
		FBSUIPaint::BreakPieces(Shown, Pieces, Spaced);
		bool bFound = false;
		OutWidest = TNumericLimits<float>::Max();
		for (int32 Break = 1; Break < Pieces.Num(); ++Break)
		{
			FString First;
			FString Second;
			for (int32 Index = 0; Index < Pieces.Num(); ++Index)
			{
				FString& Row = Index < Break ? First : Second;
				if (!Row.IsEmpty() && Spaced[Index])
				{
					Row += TEXT(" ");
				}
				Row += Pieces[Index];
			}
			const float Widest = FMath::Max(FBSUIPaint::MeasureRaw(First, Font, Scale), FBSUIPaint::MeasureRaw(Second, Font, Scale));
			if (Widest < OutWidest)
			{
				OutWidest = Widest;
				OutFirst = MoveTemp(First);
				OutSecond = MoveTemp(Second);
				bFound = true;
			}
		}
		return bFound;
	}

	/** Two rows in Type made to fit Room: at the largest share of Base's size from Largest down to Smallest at which the
	 *  wider row fits (measured again at each try, as FitLine does). OutWidth: the wider row as measured. */
	FBSUITypeStyle FitRows(const FBSUIStyle& Style, const FBSUITypeStyle& Base, const FString& First, const FString& Second, float Room, float Largest, float Smallest,
		float Scale, float& OutWidth, float& OutShare)
	{
		auto Wider = [&First, &Second, Scale](const FBSUITypeStyle& Type)
		{
			return FMath::Max(FBSUIPaint::MeasureRaw(First, Type.Font, Scale), FBSUIPaint::MeasureRaw(Second, Type.Font, Scale));
		};
		const float AtFull = Wider(Base);
		OutShare = FMath::Clamp(AtFull > 0.f ? Room / AtFull : Largest, Smallest, Largest);
		FBSUITypeStyle Fitted = OutShare < 1.f ? Style.Scaled(Base, OutShare) : Base;
		OutWidth = Wider(Fitted);
		for (int32 Try = 0; Try < 4 && OutWidth > Room && OutWidth > 0.f && OutShare > Smallest; ++Try)
		{
			OutShare = FMath::Max(OutShare * Room / OutWidth, Smallest);
			Fitted = Style.Scaled(Base, OutShare);
			OutWidth = Wider(Fitted);
		}
		ShrinkToRoom(Style, Base, Room, Smallest, Wider, Fitted, OutWidth, OutShare);
		return Fitted;
	}

	FString DescribeBox(const FBox2f& Box)
	{
		return FString::Printf(TEXT("%.0f,%.0f to %.0f,%.0f"), Box.Min.X, Box.Min.Y, Box.Max.X, Box.Max.Y);
	}

	bool Overlaps(const FBox2f& A, const FBox2f& B)
	{
		return A.Min.X < B.Max.X && B.Min.X < A.Max.X && A.Min.Y < B.Max.Y && B.Min.Y < A.Max.Y;
	}
}

FVector2f BSUIBannerMin(const FBSUIStyle& Style, const FVector2f& Design)
{
	const FBSUIGroup& Group = Style.Group(TEXT("hud.banner"));
	return Group.Anchor * Design + Group.Offset - Group.Anchor * Group.Size;
}

void BSUILayBanner(const FBSUIStyle& Style, float Scale, const FBSUIModel& Model, const FVector2f& Min, FBSUIBannerLayout& Out)
{
	Out = FBSUIBannerLayout();
	const UBSUISettings* Config = UBSUISettings::Get();
	const float Elapsed = static_cast<float>(Model.Now - Model.BannerStart);
	if (Model.BannerName.IsEmpty() || Elapsed < 0.f || Elapsed >= Config->BannerSeconds)
	{
		return;
	}
	Out.bShown = true;
	Out.Elapsed = Elapsed;
	const float MeasureScale = FMath::Max(Scale, 0.01f);
	const FBSUIGroup& Group = Style.Group(TEXT("hud.banner"));
	auto Moved = [&Min](const FBox2f& Part) { return FBox2f(Part.Min + Min, Part.Max + Min); };
	Out.SubRect = Moved(Group.Part(TEXT("sub")));
	Out.NameRect = Moved(Group.Part(TEXT("name")));
	Out.RuleRect = Moved(Group.Part(TEXT("rule")));

	// The words' boxes: as wide as the words, 6 px round them; the soft plate reaches its feather past them.
	const FVector2f Feather(static_cast<float>(Config->BannerPlateFeather.X), static_cast<float>(Config->BannerPlateFeather.Y));
	auto WordsBox = [](const FBox2f& Rect, float Width, float SizePx)
	{
		const FVector2f Centre = Rect.GetCenter();
		return FBox2f(FVector2f(Centre.X - Width * 0.5f - 6.f, Centre.Y - SizePx * 0.5f - 2.f), FVector2f(Centre.X + Width * 0.5f + 6.f, Centre.Y + SizePx * 0.5f + 2.f));
	};
	auto Grown = [&Feather](const FBox2f& Box) { return FBox2f(Box.Min - Feather, Box.Max + Feather); };

	// The small line: the region, or "Level up" (none for a place that carries its region's own name).
	if (!Model.BannerSub.IsEmpty())
	{
		const FBSUITypeStyle Sub = Style.Outlined(Style.Type(TEXT("banner.top.sub")), 1);
		const float Room = Out.SubRect.GetSize().X;
		const FString SubShown = ShownWords(Model.BannerSub, Sub.bUpper);
		float Width = 0.f;
		float Share = 1.f;
		Out.SubType = FitLine(Style, Sub, SubShown, Room, Config->BannerSmallestName, MeasureScale, Width, Share);
		Out.bSub = true;
		Out.SubFullWidth = Width;
		Out.SubWidth = DrawnWidth(SubShown, Out.SubType, Room, MeasureScale, Width, Out.bSubCut);
		Out.SubRoom = Room;
		// The box is as wide as the words are drawn (cut with an ellipsis when even the smallest size is too wide).
		Out.SubWords = WordsBox(Out.SubRect, Out.SubWidth, Out.SubType.SizePx);
		Out.SubPlate = Grown(Out.SubWords);
	}

	// The large line: the place or the level, smaller if it is too wide (a long name, a longer language).
	const FBSUITypeStyle Name = Style.Outlined(Style.Type(TEXT("banner.top.name")), Config->BannerOutline);
	const FString Shown = ShownWords(Model.BannerName, Name.bUpper);
	const float Room = Out.NameRect.GetSize().X;
	float Width = 0.f;
	Out.NameType = FitLine(Style, Name, Shown, Room, Config->BannerSmallestName, MeasureScale, Width, Out.NameShare);
	Out.NameRows = { Shown };
	Out.NameRowRects = { Out.NameRect };
	// Too wide even at the smallest size: two rows rather than an ellipsis (a long place name in Spanish or Portuguese,
	// 9 Dec 2026), each a row of the name's place at the rows' share of its height; the rule moves down by the second.
	// A name that fits one row is laid out exactly as before.
	FString First;
	FString Second;
	float SplitWidest = 0.f;
	const bool bSplit = Width > Room && SplitTwoRows(Shown, Name.Font, MeasureScale, First, Second, SplitWidest);
	if (Width > Room && !bSplit)
	{
		// One word with no place to break, too wide even at BannerSmallestName: smaller in its one row, down to the
		// two rows' smallest (the judge's read placenames-001; no place's name is one such word on 9 Dec 2026).
		Out.NameType = FitLine(Style, Name, Shown, Room, Config->BannerTwoRowsSmallest, MeasureScale, Width, Out.NameShare);
	}
	if (bSplit)
	{
		Out.NameType = FitRows(Style, Name, First, Second, Room, Config->BannerTwoRowsLargest, Config->BannerTwoRowsSmallest, MeasureScale, Width, Out.NameShare);
		const float Pitch = Out.NameRect.GetSize().Y * Out.NameShare;
		const FBox2f Upper(Out.NameRect.Min, FVector2f(Out.NameRect.Max.X, Out.NameRect.Min.Y + Pitch));
		const FBox2f Lower(FVector2f(Upper.Min.X, Upper.Max.Y), FVector2f(Upper.Max.X, Upper.Max.Y + Pitch));
		Out.Drop = FMath::Max(Lower.Max.Y - Out.NameRect.Max.Y, 0.f);
		Out.NameRows = { First, Second };
		Out.NameRowRects = { Upper, Lower };
		Out.NameRect.Max.Y = Lower.Max.Y;
		Out.RuleRect = Out.RuleRect.ShiftBy(FVector2f(0.f, Out.Drop));
	}
	Out.NameSizePx = Out.NameType.SizePx;
	Out.SettledTracking = Out.NameType.Font.LetterSpacing;
	// The longest row (by its letters) and the widest (as measured): one row is the whole name.
	int32 Letters = 1;
	for (const FString& Row : Out.NameRows)
	{
		Letters = FMath::Max(Letters, Row.Len());
	}
	// Letter spacing adds the same after every letter (the last too, BSUIPaint::Text): the letters come in no further
	// apart than leaves the name inside its place.
	const float PerUnit = 0.001f * Out.NameSizePx * static_cast<float>(Letters);
	const float Spare = FMath::Max(Room - Width, 0.f);
	Out.OpenTracking = Out.SettledTracking + FMath::Min(Config->BannerOpenTracking, FMath::FloorToInt32(Spare / PerUnit));
	Out.NameFullWidth = Width;
	Out.NameWidth = 0.f;
	Out.bNameCut = false;
	for (const FString& Row : Out.NameRows)
	{
		bool bRowCut = false;
		const float RowWidth = Out.NameRows.Num() == 1 ? Width : FBSUIPaint::MeasureRaw(Row, Out.NameType.Font, MeasureScale);
		Out.NameWidth = FMath::Max(Out.NameWidth, DrawnWidth(Row, Out.NameType, Room, MeasureScale, RowWidth, bRowCut));
		Out.bNameCut |= bRowCut;
	}
	Out.NameRoom = Room;
	// As wide as the words are drawn at their widest (the letters coming in; cut with an ellipsis when even the
	// smallest size is too wide): the boxes are what is drawn, so the check against the edges and the frames is true.
	const float Widest = FMath::Max(Out.NameWidth, FMath::Min(Out.NameWidth + PerUnit * static_cast<float>(Out.OpenTracking - Out.SettledTracking), Room));
	Out.NameWords = WordsBox(Out.NameRect, Widest, Out.NameSizePx);
	if (Out.NameRows.Num() > 1)
	{
		// From the first row's words to the last's.
		Out.NameWords.Min.Y = WordsBox(Out.NameRowRects[0], Widest, Out.NameSizePx).Min.Y;
		Out.NameWords.Max.Y = WordsBox(Out.NameRowRects.Last(), Widest, Out.NameSizePx).Max.Y;
	}
	Out.NamePlate = Grown(Out.NameWords);
}

void BSUILayZone(const FBSUIStyle& Style, float Scale, const FString& RegionName, FBSUIZoneLayout& Out)
{
	Out = FBSUIZoneLayout();
	const UBSUISettings* Config = UBSUISettings::Get();
	const FBSUIGroup& Group = Style.Group(TEXT("hud.minimap"));
	const float MeasureScale = FMath::Max(Scale, 0.01f);
	Out.Plate = Group.Part(TEXT("zone"));
	Out.Clock = Group.Part(TEXT("clock"));
	Out.Type = Style.Type(TEXT("label"));
	// The words' room: the plate less 8 px at each end (as before).
	const FBox2f Text(FVector2f(Out.Plate.Min.X + 8.f, Out.Plate.Min.Y), FVector2f(Out.Plate.Max.X - 8.f, Out.Plate.Max.Y));
	Out.Room = Text.GetSize().X;
	Out.RowRects = { Text };
	if (RegionName.IsEmpty())
	{
		return;
	}
	Out.bWords = true;
	const FString Shown = ShownWords(RegionName, Out.Type.bUpper);
	Out.Rows = { Shown };
	Out.Width = FBSUIPaint::MeasureRaw(Shown, Out.Type.Font, MeasureScale);
	FString First;
	FString Second;
	float SplitWidest = 0.f;
	if (Out.Width > Out.Room && !SplitTwoRows(Shown, Out.Type.Font, MeasureScale, First, Second, SplitWidest))
	{
		// One word with no place to break: smaller in its one row, down to ZoneNameSmallest (the judge's read
		// placenames-001; no zone's name is one such word on 9 Dec 2026).
		const FBSUITypeStyle Base = Out.Type;
		Out.Type = FitLine(Style, Base, Shown, Out.Room, Config->ZoneNameSmallest, MeasureScale, Out.Width, Out.Share);
	}
	else if (Out.Width > Out.Room)
	{
		// Two rows at the type's own size, smaller only while the wider is still too wide; each row as tall as the
		// type's line at that size, the pair where the one row's middle was, the plate grown down by the second row.
		const FBSUITypeStyle Base = Out.Type;
		Out.Type = FitRows(Style, Base, First, Second, Out.Room, 1.f, Config->ZoneNameSmallest, MeasureScale, Out.Width, Out.Share);
		const float Pitch = Out.Type.LinePx;
		const float Top = Text.GetCenter().Y - 0.5f * Pitch;
		Out.Rows = { First, Second };
		Out.RowRects = { FBox2f(FVector2f(Text.Min.X, Top), FVector2f(Text.Max.X, Top + Pitch)),
			FBox2f(FVector2f(Text.Min.X, Top + Pitch), FVector2f(Text.Max.X, Top + 2.f * Pitch)) };
		Out.Drop = Pitch;
		Out.Plate.Max.Y += Out.Drop;
		Out.Clock = Out.Clock.ShiftBy(FVector2f(0.f, Out.Drop));
	}
	for (const FString& Row : Out.Rows)
	{
		Out.bCut |= FBSUIPaint::MeasureRaw(Row, Out.Type.Font, MeasureScale) > Out.Room;
	}
}

int32 BSUICheckZone(const UBSUISubsystem& Subsystem, const FString& Expect)
{
	const TSharedPtr<SBSHudRoot> Root = Subsystem.GetRoot();
	if (!Root.IsValid())
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIZoneCheck: no HUD"));
		return 1;
	}
	const FBSUIModel& Model = Subsystem.GetModel();
	FBSUIStyle& Style = Subsystem.GetStyle();
	const float Scale = FMath::Max(Model.Scale, 0.01f);
	FBSUIZoneLayout Lay;
	BSUILayZone(Style, Scale, Model.RegionName, Lay);
	// Where the minimap stands on the picture (its part's rectangle), and what lies under it.
	FBox2f Minimap(ForceInit);
	FBox2f Tracker(ForceInit);
	TArray<SBSHudRoot::FPartRect> Rects;
	Root->GetPartRects(Rects);
	for (const SBSHudRoot::FPartRect& Rect : Rects)
	{
		if (Rect.Part == FName(TEXT("minimap")))
		{
			Minimap = FBox2f(Rect.Sheet.Min / Scale, Rect.Sheet.Max / Scale);
		}
		else if (Rect.Part == FName(TEXT("tracker")) && Rect.bVisible)
		{
			Tracker = FBox2f(Rect.Sheet.Min / Scale, Rect.Sheet.Max / Scale);
		}
	}
	if (!Minimap.bIsValid)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIZoneCheck: the minimap is not on the HUD"));
		return 1;
	}
	const FBox2f Plate = Lay.Plate.ShiftBy(Minimap.Min);
	FString Rows;
	for (int32 Index = 0; Index < Lay.Rows.Num(); ++Index)
	{
		Rows += FString::Printf(TEXT("%s'%s'"), Index ? TEXT(" / ") : TEXT(""), *Lay.Rows[Index]);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIZoneCheck '%s': %d row(s) %s at %.0f percent of its size, the widest %.1f px in %.0f; the plate %s, %.0f px lower than one row's, the clock's place %s; the tracker %s"),
		*Model.RegionName, Lay.Rows.Num(), *Rows, Lay.Share * 100.f, Lay.Width, Lay.Room, *DescribeBox(Plate), Lay.Drop, *DescribeBox(Lay.Clock.ShiftBy(Minimap.Min)),
		Tracker.bIsValid ? *DescribeBox(Tracker) : TEXT("not shown"));
	int32 Problems = 0;
	if (Model.RegionName.IsEmpty())
	{
		++Problems;
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIZoneCheck: the hero is in no region: the plate has no name to check"));
	}
	if (!Expect.IsEmpty() && !Model.RegionName.Equals(Expect, ESearchCase::IgnoreCase))
	{
		++Problems;
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIZoneCheck: the hero's region is '%s', not '%s'"), *Model.RegionName, *Expect);
	}
	if (!Expect.IsEmpty() && !Tracker.bIsValid)
	{
		++Problems;
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIZoneCheck: the quest tracker is not shown, so the plate is checked against nothing under it"));
	}
	if (Lay.bCut)
	{
		++Problems;
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIZoneCheck: the zone's name '%s' is cut: a row is %.1f px, wider than its %.0f px"), *Model.RegionName, Lay.Width, Lay.Room);
	}
	if (Tracker.bIsValid && Overlaps(Plate, Tracker))
	{
		++Problems;
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIZoneCheck: the zone's plate %s lies on the quest tracker %s"), *DescribeBox(Plate), *DescribeBox(Tracker));
	}
	// The clock (bShowClock, off by default) moves down with the plate: its place is checked as if it were shown.
	const FBox2f Clock = Lay.Clock.ShiftBy(Minimap.Min);
	if (Tracker.bIsValid && Overlaps(Clock, Tracker))
	{
		++Problems;
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIZoneCheck: the clock's place %s lies on the quest tracker %s"), *DescribeBox(Clock), *DescribeBox(Tracker));
	}
	const FBox2f Picture(FVector2f::ZeroVector, Model.DesignSize);
	if (!Picture.IsInsideOrOn(Plate.Min) || !Picture.IsInsideOrOn(Plate.Max))
	{
		++Problems;
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIZoneCheck: the zone's plate %s goes off the picture"), *DescribeBox(Plate));
	}
	if (!Picture.IsInsideOrOn(Clock.Min) || !Picture.IsInsideOrOn(Clock.Max))
	{
		++Problems;
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIZoneCheck: the clock's place %s goes off the picture"), *DescribeBox(Clock));
	}
	return Problems;
}

bool BSUIToastIconShown(FBSUIStyle& Style, FName Icon, const FString& Title)
{
	if (!Icon.IsNone() && Style.HasPicture(Icon))
	{
		return true;
	}
	if (Style.IsPretendingMissing())
	{
		return false;   // a test of the kit gone (BSUIKit none): no picture is there by design, nothing to say
	}
	// Said once for each title with no icon and each piece with no picture: the tests' digest shows the line.
	static TSet<FString> Said;
	const FString Key = Icon.IsNone() ? TEXT("title:") + Title : TEXT("piece:") + Icon.ToString();
	if (!Said.Contains(Key))
	{
		Said.Add(Key);
		if (Icon.IsNone())
		{
			UE_LOG(LogBrokenSky, Error, TEXT("Interface: the toast '%s' has no icon: it shows none and no frame. Give the notice a piece of the kit"), *Title);
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("Interface: the toast '%s' asks for the icon '%s', which the kit has no picture of: it shows none and no frame (BSUIIconCheck lists every such piece)"),
				*Title, *Icon.ToString());
		}
	}
	return false;
}

FName BSUIShownPortrait(FBSUIStyle& Style, FName Portrait)
{
	if (!Portrait.IsNone() && Style.HasPicture(Portrait))
	{
		return Portrait;
	}
	const FName Fallback = UBSUISettings::Get()->PortraitFallback;
	if (!Style.HasPicture(Fallback) && !Style.IsPretendingMissing())
	{
		// The fallback is the ring's last word: without its picture the ring is empty. Said once; BSUIIconCheck fails on it.
		static bool bSaid = false;
		if (!bSaid)
		{
			bSaid = true;
			UE_LOG(LogBrokenSky, Error, TEXT("Interface: the portrait fallback '%s' has no picture in the kit: a portrait the kit lacks shows an empty ring"), *Fallback.ToString());
		}
	}
	return Fallback;
}

int32 BSUICheckBanner(const UBSUISubsystem& Subsystem, bool bLoud)
{
	const TCHAR* Who = bLoud ? TEXT("BSUITitleCheck") : TEXT("BSUIState: title");
	const TSharedPtr<SBSHudRoot> Root = Subsystem.GetRoot();
	if (!Root.IsValid())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s: no HUD"), Who);
		return -1;
	}
	const FBSUIModel& Model = Subsystem.GetModel();
	FBSUIStyle& Style = Subsystem.GetStyle();
	const float Scale = FMath::Max(Model.Scale, 0.01f);
	FBSUIBannerLayout Lay;
	BSUILayBanner(Style, Scale, Model, BSUIBannerMin(Style, Model.DesignSize), Lay);
	if (!Lay.bShown)
	{
		if (bLoud)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("%s: no title shows: nothing to check (ask for it while a title stands, within %.1f s of it)"), Who, UBSUISettings::Get()->BannerSeconds);
		}
		else
		{
			UE_LOG(LogBrokenSky, Display, TEXT("%s none"), Who);
		}
		return -1;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("%s '%s' over '%s', %.2f s in; picture %.0f x %.0f, sheet %.0f x %.0f design px (scale %.3f); the name %.1f px (%.0f percent of its own), its letters closing from %d to %d; name %s, its plate %s%s%s"),
		Who, *Model.BannerName, *Model.BannerSub, Lay.Elapsed, Model.ViewportSize.X, Model.ViewportSize.Y, Model.DesignSize.X, Model.DesignSize.Y, Scale,
		Lay.NameSizePx, Lay.NameShare * 100.f, Lay.OpenTracking, Lay.SettledTracking, *DescribeBox(Lay.NameWords), *DescribeBox(Lay.NamePlate),
		Lay.bSub ? *FString::Printf(TEXT("; small line %s, its plate %s"), *DescribeBox(Lay.SubWords), *DescribeBox(Lay.SubPlate)) : TEXT(""),
		Lay.NameRows.Num() > 1 ? *FString::Printf(TEXT("; in two rows '%s' / '%s', the rule %.0f px lower"), *Lay.NameRows[0], *Lay.NameRows[1], Lay.Drop) : TEXT("; in one row"));

	// What is the title's: the words, the soft plates round them, the rule.
	TArray<TPair<FString, FBox2f>> Ours;
	if (Lay.bSub)
	{
		Ours.Emplace(TEXT("small line"), Lay.SubWords);
		Ours.Emplace(TEXT("small line's plate"), Lay.SubPlate);
	}
	Ours.Emplace(TEXT("name"), Lay.NameWords);
	Ours.Emplace(TEXT("name's plate"), Lay.NamePlate);
	Ours.Emplace(TEXT("rule"), Lay.RuleRect);

	// What it must not lie on: the frames, the minimap, the tracker, the toast, the hero.
	TArray<TPair<FString, FBox2f>> Others;
	static const TSet<FName> Frames = { TEXT("player"), TEXT("party"), TEXT("target"), TEXT("minimap"), TEXT("tracker") };
	TArray<SBSHudRoot::FPartRect> Rects;
	Root->GetPartRects(Rects);
	for (const SBSHudRoot::FPartRect& Rect : Rects)
	{
		if (Rect.bVisible && Frames.Contains(Rect.Part))
		{
			Others.Emplace(Rect.Part.ToString(), FBox2f(Rect.Sheet.Min / Scale, Rect.Sheet.Max / Scale));
		}
	}
	const float ToastElapsed = static_cast<float>(Model.Now - Model.ToastStart);
	if (!Model.ToastTitle.IsEmpty() && ToastElapsed >= 0.f && ToastElapsed < Model.ToastSeconds + 0.4f)
	{
		// Where it stands, and the sixteen pixels over it that it slides down through (SBSToast::Footprint).
		FBox2f Toast = Subsystem.GetToastBox();
		Toast.Min.Y -= 16.f;
		Others.Emplace(TEXT("toast"), Toast);
	}
	const UWorld* World = Subsystem.GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const APawn* Hero = Controller ? Controller->GetPawn() : nullptr;
	if (Hero)
	{
		// The hero's body on the screen: the corners of his bounds, projected.
		FVector Origin;
		FVector Extent;
		Hero->GetActorBounds(true, Origin, Extent);
		FBox2f Body(ForceInit);
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Point = Origin + FVector((Corner & 1) ? Extent.X : -Extent.X, (Corner & 2) ? Extent.Y : -Extent.Y, (Corner & 4) ? Extent.Z : -Extent.Z);
			FVector2D Pixel;
			if (Controller->ProjectWorldLocationToScreen(Point, Pixel, false))
			{
				Body += FVector2f(static_cast<float>(Pixel.X) / Scale, static_cast<float>(Pixel.Y) / Scale);
			}
		}
		if (Body.bIsValid)
		{
			Others.Emplace(TEXT("the hero"), Body);
		}
	}

	int32 Problems = 0;
	auto Say = [&Problems, bLoud, Who](const FString& Words)
	{
		++Problems;
		if (bLoud)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("%s: %s"), Who, *Words);
		}
		else
		{
			UE_LOG(LogBrokenSky, Display, TEXT("%s: %s"), Who, *Words);
		}
	};
	const FBox2f Picture(FVector2f::ZeroVector, Model.DesignSize);
	// The words as drawn must fit their places. A name too long even at the smallest size is cut with an ellipsis
	// (the design's rule, hud.banner); that is said, and is no fault.
	if (Lay.NameWidth > Lay.NameRoom + 0.5f)
	{
		Say(FString::Printf(TEXT("the name is drawn %.0f px wide at %.0f percent of its size, wider than its place's %.0f px"), Lay.NameWidth, Lay.NameShare * 100.f, Lay.NameRoom));
	}
	if (Lay.bSub && Lay.SubWidth > Lay.SubRoom + 0.5f)
	{
		Say(FString::Printf(TEXT("the small line is drawn %.0f px wide, wider than its place's %.0f px"), Lay.SubWidth, Lay.SubRoom));
	}
	if (bLoud && Lay.bNameCut)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUITitleCheck: the name is %.0f px at %.0f percent of its size, too wide for its place's %.0f px: drawn %.0f px wide, ending in an ellipsis"),
			Lay.NameFullWidth, Lay.NameShare * 100.f, Lay.NameRoom, Lay.NameWidth);
	}
	if (bLoud && Lay.bSub && Lay.bSubCut)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUITitleCheck: the small line is %.0f px, too wide for its place's %.0f px: drawn %.0f px wide, ending in an ellipsis"),
			Lay.SubFullWidth, Lay.SubRoom, Lay.SubWidth);
	}
	// Placement: at the top, in the middle. The name's centre on the picture's middle line,
	// and the whole title (both plates) within the top quarter of the picture.
	{
		FBox2f Whole = Lay.NamePlate;
		if (Lay.bSub)
		{
			Whole += Lay.SubPlate;
		}
		const float Middle = Picture.GetCenter().X;
		if (FMath::Abs(Lay.NameWords.GetCenter().X - Middle) > 1.f)
		{
			Say(FString::Printf(TEXT("the name's middle is at %.0f, not the picture's middle %.0f"), Lay.NameWords.GetCenter().X, Middle));
		}
		if (Whole.Max.Y > Picture.Max.Y * 0.25f)
		{
			Say(FString::Printf(TEXT("the title reaches down to %.0f, below the top quarter of the picture (%.0f)"), Whole.Max.Y, Picture.Max.Y * 0.25f));
		}
	}
	for (const TPair<FString, FBox2f>& Mine : Ours)
	{
		if (Mine.Value.Min.X < Picture.Min.X - 0.5f || Mine.Value.Min.Y < Picture.Min.Y - 0.5f || Mine.Value.Max.X > Picture.Max.X + 0.5f || Mine.Value.Max.Y > Picture.Max.Y + 0.5f)
		{
			Say(FString::Printf(TEXT("the title's %s (%s) goes off the picture"), *Mine.Key, *DescribeBox(Mine.Value)));
		}
		for (const TPair<FString, FBox2f>& Other : Others)
		{
			if (Overlaps(Mine.Value, Other.Value))
			{
				Say(FString::Printf(TEXT("the title's %s (%s) lies on %s (%s)"), *Mine.Key, *DescribeBox(Mine.Value), *Other.Key, *DescribeBox(Other.Value)));
			}
		}
	}
	FString Looked;
	for (const TPair<FString, FBox2f>& Other : Others)
	{
		Looked += (Looked.IsEmpty() ? TEXT("") : TEXT(", ")) + Other.Key + TEXT(" ") + DescribeBox(Other.Value);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("%s: %s, against %s"), Who, Problems == 0 ? TEXT("clear of everything") : *FString::Printf(TEXT("%d problems"), Problems),
		Looked.IsEmpty() ? TEXT("nothing") : *Looked);
	return Problems;
}
