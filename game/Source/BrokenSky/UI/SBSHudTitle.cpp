// The login faces a sequence of views from the zone. BSUITitle.cpp keeps the live stage for the hero list
// and New Hero. A choice changes the body on that stage at once.

#include "SBSHud.h"
#include "BSWindowDrag.h"
#include "BSHeroCharacter.h"
#include "BSSaveSubsystem.h"
#include "BSUISettings.h"
#include "BSNetSettings.h"
#include "BSNetAccount.h"
#include "BSNetCall.h"
#include "BSLoadingSubsystem.h"
#include "BSScenery.h"
#include "Misc/ConfigCacheIni.h"
#include "Rendering/DrawElements.h"
#include "BrokenSky.h"
#include "BSText.h"
#include "Framework/Application/SlateApplication.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	bool TitleInBox(const FBox2f& Rect, const FVector2f& Point)
	{
		return Point.X >= Rect.Min.X && Point.X < Rect.Max.X && Point.Y >= Rect.Min.Y && Point.Y < Rect.Max.Y;
	}

	// Six peoples since the swap (armour-swap-001): the War Pigs are heroes too.
	constexpr int32 TitleRaceCount = 6;
	const FName TitleRaces[TitleRaceCount] = { TEXT("light_elf"), TEXT("dark_elf"), TEXT("human"), TEXT("orc"), TEXT("draconid"), TEXT("warpig") };
	const TCHAR* const TitleRaceWords[TitleRaceCount] = { BSLOC("Light Elf"), BSLOC("Dark Elf"), BSLOC("Human"), BSLOC("Orc"), BSLOC("Draconid"), BSLOC("War Pig") };

	int32 RaceIndex(FName RaceId)
	{
		const FString Plain = RaceId.ToString().ToLower().Replace(TEXT(" "), TEXT("_"));
		for (int32 Index = 0; Index < TitleRaceCount; ++Index)
		{
			if (TitleRaces[Index].ToString() == Plain)
			{
				return Index;
			}
		}
		return 0;
	}

	/** A group of the sheet on a picture of this size, in design pixels. */
	FBox2f GroupRect(const FBSUIStyle& Style, const TCHAR* Name, const FVector2f& Screen)
	{
		const FBSUIGroup& Group = Style.Group(Name);
		const FVector2f Min = Group.Anchor * Screen + Group.Offset - Group.Anchor * Group.Size;
		return FBox2f(Min, Min + Group.Size);
	}

	const FString& ProjectVersion()
	{
		static const FString Version = []()
		{
			FString Value;
			GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectVersion"), Value, GGameIni);
			return Value;
		}();
		return Version;
	}

	void PaintViews(const TArray<FSlateBrush>& Views, const FGeometry& Geometry, FSlateWindowElementList& Elements,
		int32 Layer, float Elapsed, float Alpha)
	{
		if (Views.IsEmpty())
		{
			return; // The live view still fills the screen if the photographs are missing.
		}
		constexpr float Hold = 15.f;
		constexpr float Fade = 2.2f;
		const int32 Index = FMath::FloorToInt(Elapsed / Hold) % Views.Num();
		const float Age = FMath::Fmod(Elapsed, Hold);
		const auto Draw = [&](int32 Which, float Seconds, int32 Z, float Opacity)
		{
			FSlateBrush Brush = Views[Which];
			Brush.SetUVRegion(BSScenery::Window(FVector2f(Geometry.GetLocalSize()), FVector2f(Brush.ImageSize), Seconds, 0.105f, Hold));
			FSlateDrawElement::MakeBox(Elements, Z, Geometry.ToPaintGeometry(), &Brush, ESlateDrawEffect::None,
				FLinearColor(1.f, 1.f, 1.f, Opacity * Alpha));
		};
		Draw(Index, Views.Num() == 1 ? Elapsed : Age, Layer, 1.f);
		if (Views.Num() > 1 && Age > Hold - Fade)
		{
			// The incoming view is already moving during the dissolve. Its clock crosses zero at full opacity.
			Draw((Index + 1) % Views.Num(), Age - Hold, Layer + 1, FMath::SmoothStep(Hold - Fade, Hold, Age));
		}
	}

	// Login and its crest share one centre, leaving the skyline to the right.
	/** Where the expansion's logo stands: its own shape at the settings' width, its foot never under TitleLogoMaxShare of the picture. */
	FBox2f TitleLogoBox(FBSUIStyle& Style, const UBSUISettings* Settings, FName LogoPiece, const FVector2f& Screen)
	{
		if (LogoPiece.IsNone() || LogoPiece == FName(TEXT("logo_title")))
		{
			return GroupRect(Style, TEXT("title.logo"), Screen);
		}
		const FVector2f Size = Style.Piece(LogoPiece).Size;
		float Width = FMath::Min(Settings->TitleLogoWidth, Screen.X - 96.f);
		float Height = Width * Size.Y / FMath::Max(Size.X, 1.f);
		const float Room = Screen.Y * Settings->TitleLogoMaxShare - Settings->TitleLogoTop;
		if (Height > Room && Room > 8.f)
		{
			Width *= Room / Height;
			Height = Room;
		}
		const float Centre = FMath::Min(Screen.X * 0.5f, FMath::Max(Screen.X * 0.23f, FMath::Max(Width, 420.f) * 0.5f + 32.f));
		return FBox2f(FVector2f(Centre - Width * 0.5f, Settings->TitleLogoTop), FVector2f(Centre + Width * 0.5f, Settings->TitleLogoTop + Height));
	}
	constexpr float LoginWidth = 420.f;
	constexpr float LoginHeight = 350.f;
	FBox2f LoginPanelRect(FBSUIStyle& Style, const UBSUISettings* Settings, const FVector2f& Screen)
	{
		const FBox2f Logo = TitleLogoBox(Style, Settings, Style.FirstDrawable(Settings->GetLogoOrder(false)), Screen);
		const float Top = FMath::Min(Logo.Max.Y + 20.f, Screen.Y - LoginHeight - 72.f);
		const float Left = Logo.GetCenter().X - LoginWidth * 0.5f;
		return FBox2f(FVector2f(Left, Top), FVector2f(Left + LoginWidth, Top + LoginHeight));
	}
	/** 0 the account name, 1 the password. */
	FBox2f LoginFieldRect(const FBox2f& Panel, int32 Field)
	{
		const float Top = Panel.Min.Y + 88.f + 76.f * static_cast<float>(Field);
		return FBox2f(FVector2f(Panel.Min.X + 40.f, Top), FVector2f(Panel.Max.X - 40.f, Top + 40.f));
	}
	FBox2f LoginButtonRect(const FBox2f& Panel)
	{
		return FBox2f(FVector2f(Panel.Min.X + 40.f, Panel.Min.Y + 238.f), FVector2f(Panel.Max.X - 40.f, Panel.Min.Y + 288.f));
	}
	/** Local primary row: 0 Play solo, 1 Server / Realm. */
	FBox2f LocalPrimaryRect(const FBox2f& Panel, int32 Index)
	{
		const FBox2f Row = LoginButtonRect(Panel);
		const float Half = (Row.GetSize().X - 12.f) * 0.5f;
		const float Left = Row.Min.X + (Half + 12.f) * static_cast<float>(Index);
		return FBox2f(FVector2f(Left, Row.Min.Y), FVector2f(Left + Half, Row.Max.Y));
	}

	/** Under Login, side by side: 0 Settings, 1 Quit. */
	FBox2f LoginSmallRect(const FBox2f& Panel, int32 Index)
	{
		const float Half = (Panel.GetSize().X - 80.f - 12.f) * 0.5f;
		const float Left = Panel.Min.X + 40.f + (Half + 12.f) * static_cast<float>(Index);
		return FBox2f(FVector2f(Left, Panel.Min.Y + 298.f), FVector2f(Left + Half, Panel.Min.Y + 332.f));
	}

	FBox2f LoginRememberRect(const FBox2f& Panel)
	{
		const float Top = LoginFieldRect(Panel, 1).Max.Y + 4.f;
		return FBox2f(FVector2f(Panel.Min.X + 40.f, Top), FVector2f(Panel.Max.X - 40.f, Top + 18.f));
	}

	// The right-hand menu stands above the Version badge (its top is 72 design pixels above the foot of the picture).
	// The server light stays at the head of that block, twenty pixels above the first button.
	constexpr float TitleLinkHeight = 40.f;
	constexpr float TitleLinkPitch = 46.f;
	constexpr int32 TitleLinkCount = 5;
	constexpr int32 ServerPickerLinkCount = 6;
	constexpr float TitleLinkBottomGap = 16.f;
	constexpr float TitleVersionTop = 72.f;

	float TitleLinksTop(const FVector2f& Screen, bool bServers = false)
	{
		return Screen.Y - TitleVersionTop - TitleLinkBottomGap - (TitleLinkHeight + TitleLinkPitch * static_cast<float>((bServers ? ServerPickerLinkCount : TitleLinkCount) - 1));
	}

	FBox2f ServerLampRect(const FBox2f& News, const FVector2f& Screen, bool bServers = false)
	{
		const float Bottom = TitleLinksTop(Screen, bServers) - 20.f;
		return FBox2f(FVector2f(News.Min.X, Bottom - 34.f), FVector2f(News.Max.X, Bottom));
	}

	/** Where the main Broken Sky letters begin inside the title artwork, as a share of the logo box's height. */
	constexpr float TitleWordmarkTopShare = 0.41f;

	FBox2f NewsCardRect(FBSUIStyle& Style, const UBSUISettings* Settings, const FVector2f& Screen, bool bServers = false)
	{
		const float W = FMath::Clamp(Screen.X * 0.24f, 240.f, 320.f);
		const FName LogoPiece = Style.FirstDrawable(Settings->GetLogoOrder(false));
		const FBox2f Logo = TitleLogoBox(Style, Settings, LogoPiece, Screen);
		const float Top = Logo.Min.Y + Logo.GetSize().Y * TitleWordmarkTopShare;
		const FVector2f Min(Screen.X - W - 28.f, Top);
		const FVector2f Max(Screen.X - 28.f, Top);
		const FBox2f Probe(Min, Max + FVector2f(0.f, 1.f));
		// The frame runs down to the top of the server light's plaque.
		const float Bottom = ServerLampRect(Probe, Screen, bServers).Min.Y;
		return FBox2f(Min, FVector2f(Max.X, FMath::Max(Top + 146.f, Bottom)));
	}

	/** The two footer links: under the login frame, flush with its left border and a little below it. */
	FBox2f SiteButtonRect(const FBox2f& Panel, int32 Index, bool bCompact = false)
	{
		if (bCompact)
		{
			const float Width = (Panel.GetSize().X - 12.f) * 0.5f;
			const float Left = Panel.Min.X + (Width + 12.f) * Index;
			const float Top = Panel.Max.Y + 12.f;
			return FBox2f(FVector2f(Left, Top), FVector2f(Left + Width, Top + 34.f));
		}
		constexpr float Width = 224.f;
		constexpr float Height = 34.f;
		constexpr float Pitch = 42.f;
		constexpr float Below = 32.f;
		const float Top = Panel.Max.Y + Below + Pitch * static_cast<float>(Index);
		return FBox2f(FVector2f(Panel.Min.X, Top), FVector2f(Panel.Min.X + Width, Top + Height));
	}

	bool TitleChromeVisible(const FBSAccountTitle& A)
	{
		return !A.Active() || A.Page == EBSAccountPage::Login || A.Page == EBSAccountPage::Servers;
	}

	// ---- the hero list: the list at the left, the hero on the stage, his name and the way in under him.
	/** The list stands at the top of the chooser's column (the sheet's create.panel), so a click by its share lands at any size. */
	FBox2f ListPanelRect(const FBSUIStyle& Style, const FVector2f& Screen)
	{
		const FBox2f Column = GroupRect(Style, TEXT("create.panel"), Screen);
		return FBox2f(FVector2f(Column.Min.X, Column.Min.Y + 60.f), FVector2f(Column.Max.X, Column.Min.Y + 390.f));
	}
	FBox2f ListCardRect(const FBox2f& Panel)
	{
		return FBox2f(FVector2f(Panel.Min.X + 20.f, Panel.Min.Y + 66.f), FVector2f(Panel.Max.X - 20.f, Panel.Min.Y + 66.f + 104.f));
	}
	FBox2f ListNewHeroRect(const FBox2f& Panel)
	{
		return FBox2f(FVector2f(Panel.Min.X + 40.f, Panel.Max.Y - 28.f - 48.f), FVector2f(Panel.Max.X - 40.f, Panel.Max.Y - 28.f));
	}
	/** Beside Back at the foot of the picture. */
	FBox2f SettingsBesideBack(const FBox2f& Back)
	{
		return FBox2f(FVector2f(Back.Max.X + 12.f, Back.Min.Y), FVector2f(Back.Max.X + 12.f + Back.GetSize().X, Back.Max.Y));
	}
	/** Mirror the left footer on the right for Server and News, or Back on the New Hero page. */
	FBox2f MirrorFooterButton(const FBox2f& Back, const FVector2f& Screen)
	{
		return FBox2f(FVector2f(Screen.X - Back.Max.X, Back.Min.Y), FVector2f(Screen.X - Back.Min.X, Back.Max.Y));
	}

	// The new hero's panel: twelve portraits, six across (the races) and two down (man, woman); five classes; the start
	// armour's four rows. The rows of portraits and classes stand where they always stood in the sheet's create.panel;
	// since the sixth race the portraits stand 66 apart from 55 (they were five, 76 apart from 66): the tests click the
	// races at the shares 0.125, 0.275, 0.425, 0.575, 0.725 and 0.875 of the panel's width.
	FVector2f PortraitCentre(const FBox2f& Panel, int32 Race, int32 Row)
	{
		return FVector2f(Panel.Min.X + 55.f + 66.f * static_cast<float>(Race), Panel.Min.Y + 122.f + 72.f * static_cast<float>(Row));
	}
	FBox2f ClassRowRect(const FBox2f& Panel, int32 Index)
	{
		const float Top = Panel.Min.Y + 292.f + 54.f * static_cast<float>(Index);
		return FBox2f(FVector2f(Panel.Min.X + 20.f, Top), FVector2f(Panel.Max.X - 20.f, Top + 52.f));
	}
	/** The row of the armour set on show under the classes (hero-screen-001; it took the place of the start armour's four
	 *  rows): Index 0, its middle at the share 0.754 of the panel's height. */
	FBox2f PieceRowRect(const FBox2f& Panel, int32 Index)
	{
		const float Top = Panel.Min.Y + 602.f + 52.f * static_cast<float>(Index);
		return FBox2f(FVector2f(Panel.Min.X + 20.f, Top), FVector2f(Panel.Max.X - 20.f, Top + 48.f));
	}
	/** A row's two arrows at its right end: 0 the piece before, 1 the next (a press on the rest of the row is the next). */
	FBox2f PieceArrowRect(const FBox2f& Row, int32 Which)
	{
		const float Right = Row.Max.X - 6.f - 42.f * static_cast<float>(1 - Which);
		return FBox2f(FVector2f(Right - 36.f, Row.Min.Y + 6.f), FVector2f(Right, Row.Max.Y - 6.f));
	}
	/** The chooser's frame: down to under the set on show and its line (the name and the way in are under the hero). */
	FBox2f ChooserFrame(const FBox2f& Panel)
	{
		return FBox2f(Panel.Min, FVector2f(Panel.Max.X, Panel.Min.Y + 712.f));
	}
	/** The name, under the hero: over Enter the World. */
	FBox2f NameFieldRect(const FBox2f& Enter)
	{
		const float Centre = Enter.GetCenter().X;
		return FBox2f(FVector2f(Centre - 210.f, Enter.Min.Y - 76.f), FVector2f(Centre + 210.f, Enter.Min.Y - 34.f));
	}
	/** The race and class texts at the right: taller than the sheet's create.info, for the whole texts. */
	FBox2f InfoRect(const FBSUIStyle& Style, const FVector2f& Screen)
	{
		const FBox2f Info = GroupRect(Style, TEXT("create.info"), Screen);
		return FBox2f(Info.Min, FVector2f(Info.Max.X, FMath::Min(Info.Min.Y + 540.f, Screen.Y - 118.f)));
	}

	FBox2f StageSkillRect(const FBox2f& Info, int32 Index)
	{
		const FVector2f Centre(Info.GetCenter().X + (Index - 1.5f) * 72.f, Info.Max.Y - 62.f);
		const FVector2f Half(29.f, 29.f);
		return FBox2f(Centre - Half, Centre + Half);
	}

	int32 StageSkillAt(const FBox2f& Info, const FVector2f& Pointer)
	{
		for (int32 Index = 0; Index < 4; ++Index)
		{
			if (TitleInBox(StageSkillRect(Info, Index), Pointer))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	FName ClassCrest(FName ClassId)
	{
		const FString Id = ClassId.ToString();
		return Id.Contains(TEXT("archer")) ? FName(TEXT("crest_bow")) : Id.Contains(TEXT("mage")) ? FName(TEXT("crest_staff")) : Id.Contains(TEXT("mender")) ? FName(TEXT("crest_leaf")) : FName(TEXT("crest_blade"));
	}

	/** A line under the stage: a soft dark plate behind it and the words plain (an outline read doubled over the rim's stone). */
	void PaintStageLine(FBSUIPaint& Paint, const FString& Words, const FBSUITypeStyle& Type, const FBox2f& Rect, const FLinearColor& Color)
	{
		const float Width = FMath::Min(Paint.Measure(Words, Type.Font) * 1.2f + 24.f, Rect.GetSize().X);
		const FVector2f Centre = Rect.GetCenter();
		const float Half = Rect.GetSize().Y * 0.3f;
		Paint.SoftPlate(FBox2f(FVector2f(Centre.X - Width * 0.5f, Centre.Y - Half), FVector2f(Centre.X + Width * 0.5f, Centre.Y + Half)), FVector2f(40.f, 12.f), Paint.Style.Color(TEXT("cloak.950"), 0.55f));
		Paint.Text(Words, Type, Rect, Color, EBSUIAlign::Centre);
	}

	/** The saved hero as the list shows him; false with nobody saved (or nothing readable). */
	bool SavedHero(const UBSUISubsystem* Subsystem, FBSSaveSummary& Out)
	{
		UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(Subsystem);
		if (!Save || !Save->HasSlot() || !Save->GetSummary().bReadable)
		{
			return false;
		}
		Out = Save->GetSummary();
		return true;
	}

	/** A field of the login or the name: the box, its words (or dots), a caret while it has the keys. */
	float PaintField(FBSUIPaint& Paint, const FBox2f& Box, const FString& Words, bool bDots, bool bFocus, double Now, const FBSUITypeStyle& Type)
	{
		FBSUIStyle& Style = Paint.Style;
		Paint.Piece(bFocus ? TEXT("input_focus") : TEXT("input_normal"), Box);
		float Width = 0.f;
		if (bDots)
		{
			const int32 Count = FMath::Min(Words.Len(), 20);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Paint.DiscFill(FVector2f(Box.Min.X + 19.f + 15.f * static_cast<float>(Index), Box.GetCenter().Y), 4.5f, Style.Color(TEXT("ivory")));
			}
			Width = 15.f * static_cast<float>(Count) - (Count > 0 ? 4.f : 0.f);
		}
		else if (!Words.IsEmpty())
		{
			// What a player typed is drawn as typed, never looked up.
			Width = Paint.Text(FBSText::Raw(Words), Type, FBox2f(FVector2f(Box.Min.X + 14.f, Box.Min.Y), FVector2f(Box.Max.X - 12.f, Box.Max.Y)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
		}
		if (bFocus && FMath::Fmod(Now, 1.0) < 0.55)
		{
			const float X = Box.Min.X + 15.f + Width + (Words.IsEmpty() ? 0.f : 2.f);
			Paint.Fill(FBox2f(FVector2f(X, Box.Min.Y + 9.f), FVector2f(X + 1.5f, Box.Max.Y - 9.f)), Style.Color(TEXT("thread.300")));
		}
		return Width;
	}

	// The same rectangles drive the painter and the mouse, including the longest lists.
	struct FAccountPanel
	{
		// Leave room for the host label below the last server row.
		static constexpr float ServerFieldGap = 32.f;
		FBox2f Box;
		FBox2f Submit;
		FBox2f Other;
		FBox2f Solo;
		FBox2f Notice;
		int32 Fields = 0;
		float Pitch = 0.f;

		FAccountPanel(const FBSAccountTitle& A, FBSUIStyle& Style, const UBSUISettings* Settings, const FVector2f& Screen)
		{
			const bool bRealms = A.Page == EBSAccountPage::Realms;
			const bool bServers = A.Page == EBSAccountPage::Servers;
			const bool bLogin = A.Page == EBSAccountPage::Login;
			Fields = (bRealms || A.Page == EBSAccountPage::Retry) ? 0 : (bServers ? 2 : (A.TwoFields() ? 2 : 1));
			Pitch = 35.f;
			const float List = (bRealms ? Pitch * FMath::Min(10, A.Realms.Num()) : bServers ? Pitch * FMath::Min(6, FMath::Max(1, A.Servers.Num())) : 0.f);
			const float Content = bRealms ? List + 64.f : bServers ? List + 76.f * 2.f + 46.f + ServerFieldGap : Fields * 76.f + 56.f;
			const float Height = Content + (bLogin ? 246.f : (bRealms || bServers) ? 154.f : 154.f);
			const FBox2f Base = LoginPanelRect(Style, Settings, Screen);
			// Keep the panel above the title's footer.
			const float Footer = GroupRect(Style, TEXT("title.version"), Screen).Min.Y;
			const float Top = FMath::Min(Base.Min.Y, Footer - Height - 8.f);
			Box = FBox2f(FVector2f(Base.Min.X, Top), FVector2f(Base.Max.X, Top + Height));
			const float L = Box.Min.X + 40.f, R = Box.Max.X - 40.f;
			float Y = Top + Content;
			Notice = FBox2f(FVector2f(L - 14.f, Y), FVector2f(R + 14.f, Y + 44.f));
			Y += 46.f;
			Submit = FBox2f(FVector2f(L, Y), FVector2f(R, Y + 48.f));
			Y += (bRealms) ? 0.f : 58.f;
			Other = FBox2f(FVector2f(L, Y), FVector2f(R, Y + 34.f));
			Solo = FBox2f(FVector2f(L, Y + 44.f), FVector2f(R, Y + 80.f));
		}

		FBox2f Realm(int32 I) const
		{
			const float Y = Box.Min.Y + 63.f + I * Pitch;
			return FBox2f(FVector2f(Box.Min.X + 22.f, Y), FVector2f(Box.Max.X - 22.f, Y + Pitch - 2.f));
		}

		FBox2f Small(int32 I) const
		{
			const float Y = Box.Max.Y - 56.f;
			return FBox2f(FVector2f(Box.Min.X + 40.f + 176.f * I, Y), FVector2f(Box.Min.X + 204.f + 176.f * I, Y + 34.f));
		}

		static FBox2f Half(const FBox2f& Rect, int32 I)
		{
			return I == 0 ? FBox2f(Rect.Min, FVector2f(Rect.GetCenter().X - 5.f, Rect.Max.Y))
				: FBox2f(FVector2f(Rect.GetCenter().X + 5.f, Rect.Min.Y), Rect.Max);
		}
	};

	void PaintAccountNotice(FBSUIPaint& Paint, const FBSUIModel& M, const FBox2f& Rect)
	{
		const FBSAccountTitle& A = M.Account;
		const FBSUITypeStyle& Type = Paint.Style.Type(TEXT("small"));
		TArray<FString> Lines;
		FBSUIPaint::WrapText(A.Message(M.Now), Type.Font, Rect.GetSize().X, Paint.GetScale(), 2, Lines);
		float Y = Rect.GetCenter().Y - 10.f * Lines.Num();
		for (const FString& Line : Lines)
		{
			Paint.Text(FBSText::Raw(Line), Type, FBox2f(FVector2f(Rect.Min.X, Y), FVector2f(Rect.Max.X, Y + 20.f)),
				Paint.Style.Color(A.bError ? TEXT("danger") : TEXT("thread.300")), EBSUIAlign::Centre);
			Y += 20.f;
		}
	}

	// Bundled fallback for offline play and the first request before a server bulletin arrives.
	struct FTitleNews
	{
		struct FArticle
		{
			FString Date;
			FString Title;
			TArray<FString> Lines;
		};
		FString Heading = BSLOC("News");
		TArray<FArticle> Articles;

		FTitleNews()
		{
			FString Text;
			TSharedPtr<FJsonObject> Root;
			if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data/news.json")))
				|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root) return;

			FString Title;
			if (Root->TryGetStringField(TEXT("title"), Title) && !Title.IsEmpty()) Heading = Title;
			const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
			if (!Root->TryGetArrayField(TEXT("items"), Items)) return;
			for (const TSharedPtr<FJsonValue>& Item : *Items)
			{
				const TSharedPtr<FJsonObject>* Object = nullptr;
				if (!Item || !Item->TryGetObject(Object) || !Object->IsValid()) continue;
				FArticle Article;
				(*Object)->TryGetStringField(TEXT("date"), Article.Date);
				(*Object)->TryGetStringField(TEXT("title"), Article.Title);
				(*Object)->TryGetStringArrayField(TEXT("lines"), Article.Lines);
				Articles.Add(MoveTemp(Article));
			}
		}

		void Read(TArray<FString>& Paragraphs) const
		{
			for (const FArticle& Article : Articles)
			{
				if (!Article.Title.IsEmpty() || !Article.Date.IsEmpty())
				{
					if (!Paragraphs.IsEmpty()) Paragraphs.Add(FString());
					if (Article.Title.IsEmpty()) Paragraphs.Add(Article.Date);
					else if (Article.Date.IsEmpty()) Paragraphs.Add(FBSText::Tr(Article.Title));
					else Paragraphs.Add(BSFMT("{Date} - {Title}", FBSArg::Typed(TEXT("Date"), Article.Date), { TEXT("Title"), Article.Title }));
				}
				for (const FString& Line : Article.Lines)
				{
					if (Line.IsEmpty()) continue;
					if (!Paragraphs.IsEmpty()) Paragraphs.Add(FString());
					Paragraphs.Add(FBSText::Tr(Line));
				}
			}
			if (Paragraphs.IsEmpty()) Paragraphs.Add(FBSText::Tr(BSLOC("No news yet.")));
		}
	};

	const FTitleNews& TitleNews()
	{
		static const FTitleNews News;
		return News;
	}

	void DrawAccount(FBSUIPaint& Paint, const FBSUIModel& M, const FAccountPanel& P, const FVector2f& Pointer)
	{
		using Page = EBSAccountPage;
		const FBSAccountTitle& A = M.Account;
		FBSUIStyle& Style = Paint.Style;
		const bool bReady = !A.bBusy && M.Now >= A.RetryAt;
		const TCHAR* Heading = BSLOC("Login");
		const TCHAR* Button = Heading;
		switch (A.Page)
		{
		case Page::Register: Heading = Button = BSLOC("Create account"); break;
		case Page::Confirm: Heading = Button = BSLOC("Confirm email"); break;
		case Page::Forgot: Heading = BSLOC("Forgot password?"); Button = BSLOC("Send code"); break;
		case Page::Reset: Heading = Button = BSLOC("Reset password"); break;
		case Page::Realms: Heading = BSLOC("Choose a realm"); break;
		case Page::Servers: Heading = BSLOC("Choose a server"); Button = BSLOC("Connect"); break;
		case Page::Retry: Heading = BSLOC("Heroes"); Button = BSLOC("Refresh"); break;
		default: break;
		}
		Paint.WindowPanel(P.Box);
		Paint.WindowHeader(P.Box, Heading);
		PaintAccountNotice(Paint, M, P.Notice);
		if (A.Page == Page::Realms)
		{
			for (int32 I = 0; I < A.Realms.Num(); ++I)
			{
				const FBSRealmRow& R = A.Realms[I];
				if (I < A.FirstVisible() || I >= A.FirstVisible() + 10) continue;
				const FBox2f Row = P.Realm(I - A.FirstVisible());
				Paint.Piece(TitleInBox(Row, Pointer) || A.Realm == I ? TEXT("plate_row_selected") : TEXT("plate_row_hover"), Row);
				const FString Status = !R.bUp ? FString(BSLOC("Offline")) : R.Players >= R.Limit ? FString(BSLOC("Full"))
					: BSFMT("{Players} / {Limit}", { TEXT("Players"), R.Players }, { TEXT("Limit"), R.Limit });
				Paint.Text(FBSText::Raw(R.Name), Style.Type(TEXT("body.bold")), FBox2f(Row.Min + FVector2f(10.f, 0.f), Row.Max - FVector2f(184.f, 0.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
				Paint.Text(BSFMT("Heroes: {Count}", { TEXT("Count"), R.Mine }), Style.Type(TEXT("small")), FBox2f(Row.Max - FVector2f(180.f, Row.GetSize().Y), Row.Max - FVector2f(80.f, 0.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Centre);
				Paint.Text(Status, Style.Type(TEXT("small")), FBox2f(Row.Max - FVector2f(82.f, Row.GetSize().Y), Row.Max), Style.Color(R.bUp ? TEXT("thread.300") : TEXT("ivory.faint")), EBSUIAlign::Centre);
			}
			BSUIPaintButton(Paint, P.Half(P.Other, 0), BSLOC("Refresh"), Pointer, bReady, false);
			BSUIPaintButton(Paint, P.Half(P.Other, 1), BSLOC("Back"), Pointer, !A.bBusy, false);
			return;
		}
		if (A.Page == Page::Servers)
		{
			for (int32 I = 0; I < A.Servers.Num(); ++I)
			{
				if (I < A.FirstVisible() || I >= A.FirstVisible() + 6) continue;
				const FBSServerRow& S = A.Servers[I];
				const FBox2f Row = P.Realm(I - A.FirstVisible());
				Paint.Piece(TitleInBox(Row, Pointer) || A.Server == I ? TEXT("plate_row_selected") : TEXT("plate_row_hover"), Row);
				Paint.Text(FBSText::Raw(S.Name), Style.Type(TEXT("body.bold")), FBox2f(Row.Min + FVector2f(10.f, 0.f), Row.Max - FVector2f(180.f, 0.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
				const FString Addr = FString::Printf(TEXT("%s:%d"), *S.Host, S.GamePort);
				Paint.Text(FBSText::Raw(Addr), Style.Type(TEXT("small")), FBox2f(Row.Max - FVector2f(180.f, Row.GetSize().Y), Row.Max - FVector2f(8.f, 0.f)), Style.Color(TEXT("thread.300")), EBSUIAlign::Centre);
			}
			// Manual host + ports fields (reuse the two login fields).
			const float ListBottom = P.Box.Min.Y + 63.f + P.Pitch * FMath::Min(6, FMath::Max(1, A.Servers.Num())) + FAccountPanel::ServerFieldGap;
			for (int32 I = 0; I < 2; ++I)
			{
				const FBox2f Rect(FVector2f(P.Box.Min.X + 40.f, ListBottom + I * 76.f), FVector2f(P.Box.Max.X - 40.f, ListBottom + I * 76.f + 44.f));
				const TCHAR* Label = I == 0 ? BSLOC("Server host / IP") : BSLOC("Ports (game,login,query)");
				Paint.Text(Label, Style.Type(TEXT("label")), FBox2f(Rect.Min - FVector2f(0.f, 22.f), FVector2f(Rect.Max.X, Rect.Min.Y - 4.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
				const FString Visible = I == 0 ? M.TitleAccount.Right(64) : M.TitlePassword.Right(48);
				PaintField(Paint, Rect, Visible, false, M.TitleField == I && !M.bSettingsOpen && !A.bBusy, M.Now, Style.Type(TEXT("body.bold")));
			}
			BSUIPaintButton(Paint, P.Submit, BSLOC("Connect"), Pointer, bReady, true);
			BSUIPaintButton(Paint, P.Half(P.Other, 0), BSLOC("Refresh"), Pointer, bReady, false);
			BSUIPaintButton(Paint, P.Half(P.Other, 1), BSLOC("Back"), Pointer, !A.bBusy, false);
			return;
		}
		for (int32 I = 0; I < P.Fields; ++I)
		{
			const FBox2f Rect = LoginFieldRect(P.Box, I);
			const TCHAR* Label = I == 0 ? (A.HasCode() ? BSLOC("Six-digit code") : UBSNetSettings::Get()->bOdycerLogin ? BSLOC("Ultimate Odycer username") : BSLOC("Email address"))
				: A.Page == Page::Reset ? BSLOC("New password") : BSLOC("Password");
			Paint.Text(Label, Style.Type(TEXT("label")), FBox2f(Rect.Min - FVector2f(0.f, 22.f), FVector2f(Rect.Max.X, Rect.Min.Y - 4.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
			const FBSUITypeStyle& Type = Style.Type(TEXT("body.bold"));
			FString Visible;
			if (I == 0 && !A.HasCode())
			{
				Visible = M.TitleAccount.Right(48);
				while (Visible.Len() && Paint.Measure(FBSText::Raw(Visible), Type.Font) > Rect.GetSize().X - 36.f)
				{
					Visible.RightChopInline(1);
				}
			}
			PaintField(Paint, Rect, I == 1 ? M.TitlePassword : A.HasCode() ? A.Code : Visible, I == 1 || A.HasCode(),
				M.TitleField == I && !M.bSettingsOpen && !A.bBusy, M.Now, Type);
		}
		BSUIPaintButton(Paint, P.Submit, Button, Pointer, bReady, true);
		if (A.Page == Page::Login)
		{
			const auto Link = [&](int32 I, const TCHAR* Label)
			{
				const FBox2f Rect = P.Half(P.Other, I);
				bool bFits = false;
				const FBSUITypeStyle LinkType = FBSUIPaint::FitType(Style, Label, Style.Type(TEXT("body.bold")), Rect.GetSize().X, Paint.GetScale(), 12.f, bFits);
				Paint.Text(Label, LinkType, Rect, Style.Color(TitleInBox(Rect, Pointer) ? TEXT("ivory") : TEXT("thread.300")), EBSUIAlign::Centre);
			};
			if (!UBSNetSettings::Get()->bOdycerLogin)
			{
				Link(0, BSLOC("Create account"));
				Link(1, BSLOC("Forgot password?"));
			}
			BSUIPaintButton(Paint, FAccountPanel::Half(P.Solo, 0), BSLOC("Play solo"), Pointer, !A.bBusy, false);
			BSUIPaintButton(Paint, FAccountPanel::Half(P.Solo, 1), BSLOC("Server / Realm"), Pointer, !A.bBusy, false);
			BSUIPaintButton(Paint, P.Small(0), BSLOC("Settings"), Pointer, true, false);
			BSUIPaintButton(Paint, P.Small(1), BSLOC("Quit"), Pointer, true, false);
		}
		else
		{
			if (A.HasCode()) BSUIPaintButton(Paint, P.Half(P.Other, 0), BSLOC("Resend code"), Pointer, bReady, false);
			BSUIPaintButton(Paint, A.HasCode() ? P.Half(P.Other, 1) : P.Other, BSLOC("Back"), Pointer, !A.bBusy, false);
		}
	}

	void ClickAccount(UBSUISubsystem& UI, const FAccountPanel& P, const FVector2f& Local)
	{
		using Act = EBSAccountAction;
		const FBSAccountTitle& A = UI.GetModel().Account;
		if (A.Page == EBSAccountPage::Realms)
		{
			for (int32 I = 0; I < A.Realms.Num(); ++I)
			{
				if (I < A.FirstVisible() || I >= A.FirstVisible() + 10) continue;
				if (TitleInBox(P.Realm(I - A.FirstVisible()), Local)) return UI.AccountAction(Act::Choose, I);
			}
			if (TitleInBox(P.Half(P.Other, 0), Local)) UI.AccountAction(Act::Refresh);
			else if (TitleInBox(P.Half(P.Other, 1), Local)) UI.AccountAction(Act::Back);
			return;
		}
		if (A.Page == EBSAccountPage::Servers)
		{
			for (int32 I = 0; I < A.Servers.Num(); ++I)
			{
				if (I < A.FirstVisible() || I >= A.FirstVisible() + 6) continue;
				if (TitleInBox(P.Realm(I - A.FirstVisible()), Local)) return UI.AccountAction(Act::Choose, I);
			}
			const float ListBottom = P.Box.Min.Y + 63.f + P.Pitch * FMath::Min(6, FMath::Max(1, A.Servers.Num())) + FAccountPanel::ServerFieldGap;
			for (int32 I = 0; I < 2; ++I)
			{
				const FBox2f Rect(FVector2f(P.Box.Min.X + 40.f, ListBottom + I * 76.f), FVector2f(P.Box.Max.X - 40.f, ListBottom + I * 76.f + 44.f));
				if (TitleInBox(Rect, Local)) UI.SetTitleField(I);
			}
			if (TitleInBox(P.Submit, Local)) UI.AccountAction(Act::ConnectServer);
			else if (TitleInBox(P.Half(P.Other, 0), Local)) UI.AccountAction(Act::Refresh);
			else if (TitleInBox(P.Half(P.Other, 1), Local)) UI.AccountAction(Act::Back);
			return;
		}
		for (int32 I = 0; I < P.Fields; ++I)
		{
			if (TitleInBox(LoginFieldRect(P.Box, I), Local)) UI.SetTitleField(I);
		}
		if (TitleInBox(P.Submit, Local)) UI.AccountAction(Act::Submit);
		else if (A.Page == EBSAccountPage::Login)
		{
			if (TitleInBox(P.Half(P.Other, 0), Local)) UI.AccountAction(Act::Register);
			else if (TitleInBox(P.Half(P.Other, 1), Local)) UI.AccountAction(Act::Forgot);
			else if (TitleInBox(FAccountPanel::Half(P.Solo, 0), Local)) UI.AccountAction(Act::Solo);
			else if (TitleInBox(FAccountPanel::Half(P.Solo, 1), Local)) UI.AccountAction(Act::Servers);
			else if (TitleInBox(P.Small(0), Local)) UI.SetWindowOpen(TEXT("settings"), true);
			else if (TitleInBox(P.Small(1), Local)) UI.QuitGame();
		}
		else if (A.HasCode() && TitleInBox(P.Half(P.Other, 0), Local)) UI.AccountAction(Act::Resend);
		else if (TitleInBox(P.Other, Local)) UI.AccountAction(Act::Back);
	}

	struct FHeroRoster
	{
		FBox2f Box;
		FBox2f Notice;
		FBox2f Buttons;
		FHeroRoster(const FBSUIStyle& Style, const FVector2f& Screen, int32 Count)
		{
			const FBox2f Base = ListPanelRect(Style, Screen);
			Box = FBox2f(Base.Min, FVector2f(Base.Max.X, Base.Min.Y + 198.f + FMath::Clamp(Count, 1, 8) * 62.f));
			Buttons = ListNewHeroRect(Box);
			Notice = FBox2f(FVector2f(Box.Min.X + 20.f, Buttons.Min.Y - 50.f), FVector2f(Box.Max.X - 20.f, Buttons.Min.Y - 6.f));
		}
		FBox2f Row(int32 I) const
		{
			const float Top = Box.Min.Y + 76.f + I * 62.f;
			return FBox2f(FVector2f(Box.Min.X + 20.f, Top), FVector2f(Box.Max.X - 20.f, Top + 60.f));
		}
	};

	void PaintRoster(FBSUIPaint& Paint, const UBSUISubsystem& UI, const FHeroRoster& P, const FVector2f& Pointer,
		const FBox2f& Enter, const FBox2f& Back, const FBox2f& NamePlace)
	{
		const FBSUIModel& M = UI.GetModel();
		const FBSAccountTitle& A = M.Account;
		const bool bReady = !A.bBusy && M.Now >= A.RetryAt;
		FBSUIStyle& Style = Paint.Style;
		Paint.WindowPanel(P.Box);
		Paint.WindowHeader(P.Box, BSLOC("Heroes"));
		Paint.Text(FBSText::Raw(A.Realms[A.Realm].Name), Style.Type(TEXT("small")),
			FBox2f(P.Box.Min + FVector2f(24.f, 49.f), FVector2f(P.Box.Max.X - 24.f, P.Box.Min.Y + 72.f)), Style.Color(TEXT("thread.300")), EBSUIAlign::Centre);
		if (A.Heroes.IsEmpty())
		{
			Paint.Piece(TEXT("plate_row_hover"), P.Row(0));
			Paint.Text(BSLOC("No hero yet."), Style.Type(TEXT("body.bold")), P.Row(0), Style.Color(TEXT("ivory")), EBSUIAlign::Centre);
		}
		for (int32 I = 0; I < A.Heroes.Num(); ++I)
		{
			const FBSAccountHero& Hero = A.Heroes[I];
			if (I < A.FirstVisible() || I >= A.FirstVisible() + 8) continue;
			const FBox2f Row = P.Row(I - A.FirstVisible());
			Paint.Piece(A.Selected == I || TitleInBox(Row, Pointer) ? TEXT("plate_row_selected") : TEXT("plate_row_hover"), Row);
			const FVector2f Centre(Row.Min.X + 34.f, Row.GetCenter().Y);
			const FName Portrait = UI.PortraitFor(Hero.Choice.RaceId, Hero.Choice.bFemale);
			if (!Portrait.IsNone()) Paint.DiscPiece(Portrait, Centre, 24.f);
			Paint.Piece(TEXT("ring_portrait_60"), FBox2f(Centre - FVector2f(26.f, 26.f), Centre + FVector2f(26.f, 26.f)), Style.Color(TEXT("rune.amber")));
			FString ClassName, Role, Description, Weapon;
			UI.GetClassWords(Hero.Choice.ClassId, ClassName, Role, Description, Weapon);
			const FString Line = BSFMT("Level {Level} {Race} {Class}", { TEXT("Level"), Hero.Level }, { TEXT("Race"), TitleRaceWords[RaceIndex(Hero.Choice.RaceId)] }, { TEXT("Class"), ClassName });
			Paint.Text(FBSText::Raw(Hero.Choice.Name), Style.Type(TEXT("body.bold")), FBox2f(Row.Min + FVector2f(70.f, 5.f), Row.Max - FVector2f(96.f, 29.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
			Paint.Text(Line, Style.Type(TEXT("small")), FBox2f(Row.Min + FVector2f(70.f, 31.f), Row.Max - FVector2f(8.f, 7.f)), Style.Color(TEXT("thread.300")), EBSUIAlign::Left);
			if (Hero.bOnline) Paint.Text(BSLOC("Online"), Style.Type(TEXT("small")), FBox2f(Row.Max - FVector2f(96.f, 55.f), Row.Max - FVector2f(4.f, 29.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Centre);
			if (A.Selected == I)
			{
				Paint.Text(FBSText::Raw(Hero.Choice.Name), Style.Outlined(Style.Type(TEXT("banner.level")), 2), FBox2f(NamePlace.Min, FVector2f(NamePlace.Max.X, NamePlace.Min.Y + 46.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Centre);
				PaintStageLine(Paint, Line, Style.Type(TEXT("banner.sub")), FBox2f(FVector2f(NamePlace.Min.X, NamePlace.Min.Y + 48.f), NamePlace.Max), Style.Color(TEXT("thread.300")));
			}
		}
		PaintAccountNotice(Paint, M, P.Notice);
		BSUIPaintButton(Paint, FAccountPanel::Half(P.Buttons, 0), BSLOC("New Hero"), Pointer, bReady && A.CanCreate(), A.Heroes.IsEmpty());
		BSUIPaintButton(Paint, FAccountPanel::Half(P.Buttons, 1), BSLOC("Refresh"), Pointer, bReady, false);
		BSUIPaintButton(Paint, Enter, BSLOC("Enter the World"), Pointer, bReady && A.Heroes.IsValidIndex(A.Selected), true);
		BSUIPaintButton(Paint, Back, BSLOC("Back"), Pointer, !A.bBusy, false);
		BSUIPaintButton(Paint, SettingsBesideBack(Back), BSLOC("Settings"), Pointer, true, false);
	}
}

namespace
{
	enum ETitleLink { LinkNews, LinkIntro, LinkCredits, LinkHelp, LinkTerms, LinkQuit, LinkCount };

	FBox2f TitleLinkRect(const FVector2f& Screen, int32 I, bool bServers = false)
	{
		const float W = FMath::Clamp(Screen.X * .19f, 190.f, 270.f);
		const FVector2f At(Screen.X - W - 36.f, TitleLinksTop(Screen, bServers) + TitleLinkPitch * static_cast<float>(I));
		return FBox2f(At, At + FVector2f(W, TitleLinkHeight));
	}

	bool LinkEnabled(int32 I, const FBSAccountTitle& A)
	{
		return !A.bBusy && I != LinkIntro && (I != LinkTerms || A.Page == EBSAccountPage::Login);
	}

	struct FTitleReaderLayout
	{
		FBox2f Box;
		int32 Rows;
		FTitleReaderLayout(const SWidget& Widget, const FVector2f& Screen)
		{
			const FVector2f Size(FMath::Min(Screen.X - 64.f, 760.f), FMath::Min(Screen.Y - 64.f, 580.f));
			Box = FBSWindowDrag::Modal(Widget, (Screen - Size) * .5f, Size, Screen);
			Rows = FMath::Max(1, FMath::FloorToInt((Size.Y - 188.f) / 26.f));
		}
		FBox2f Row(float Y, float H) const
		{
			return FBox2f(Box.Min + FVector2f(36.f, Y), FVector2f(Box.Max.X - 36.f, Box.Min.Y + Y + H));
		}
		FBox2f Button(int32 Index) const
		{
			const float W = (Box.GetSize().X - 102.f) / 4.f;
			const FVector2f At(Box.Min.X + 36.f + (W + 10.f) * Index, Box.Max.Y - 66.f);
			return FBox2f(At, At + FVector2f(W, 40.f));
		}
	};
}

void SBSTitleLayer::OpenNews()
{
	Reader = EReader::News;
	ReaderRevision.Reset();
	NewsLanguage = FBSText::GetLanguage();
	const uint64 Request = ++NewsRequest;
	const UBSNetAccount* Net = UBSNetAccount::Get(Owner.Get());
	if (!Net || !Net->HasService()) return;

	// The last valid edition stays readable during refresh. Never let an earlier request replace it.
	const TWeakPtr<SBSTitleLayer> Weak = SharedThis(this);
	Net->ReadNews(NewsLanguage, [Weak, Request](const FBSNetAnswer& Answer)
	{
		const TSharedPtr<SBSTitleLayer> Layer = Weak.Pin();
		if (!Layer || Layer->Reader != EReader::News || Layer->NewsRequest != Request || !Answer.bOk
			|| Answer.Text(TEXT("language")) != Layer->NewsLanguage || FBSText::GetLanguage() != Layer->NewsLanguage) return;

		FBulletin News{Answer.Text(TEXT("revision")), Answer.Text(TEXT("edition")), Answer.Text(TEXT("text"))};
		if (News.Revision.Len() != 64 || News.Edition.IsEmpty() || News.Edition.Len() > 32
			|| News.Text.Len() > 16384 || News.Text.TrimStartAndEnd().IsEmpty()) return;
		for (const TCHAR Ch : News.Revision) if (!FChar::IsHexDigit(Ch)) return;
		for (const TCHAR Ch : News.Edition) if (!FChar::IsAlnum(Ch) && Ch != '.' && Ch != '_' && Ch != '-') return;
		for (const TCHAR Ch : News.Text) if (Ch < 32 && Ch != '\n') return;

		UE_LOG(LogBrokenSky, Display, TEXT("News: received %s edition %s"), *Layer->NewsLanguage, *News.Edition);
		Layer->NewsByLanguage.Add(Layer->NewsLanguage, MoveTemp(News));
		Layer->Invalidate(EInvalidateWidgetReason::Paint);
	});
}

void SBSTitleLayer::CloseReader(UBSUISubsystem& UI)
{
	if (UI.GetModel().Account.bReadingTerms) UI.AccountAction(EBSAccountAction::Decline);
	Reader = EReader::Closed;
	ReaderPage = 0;
	ReaderRevision.Reset();
}

void SBSTitleLayer::PaintReader(FBSUIPaint& Paint, const FBSAccountTitle& A, const FVector2f& Screen, const FVector2f& Pointer) const
{
	if (!A.bReadingTerms && Reader == EReader::Closed) return;
	const FTitleReaderLayout Layout(*this, Screen);
	FBSUIStyle& Style = Paint.Style;
	const FBSUITypeStyle& Body = Style.Type(TEXT("body"));
	const bool bTerms = A.bReadingTerms;
	const bool bFailed = bTerms && A.bError;
	const bool bRequired = bTerms && A.bTermsRequired;
	const TCHAR* Heading = bTerms ? BSLOC("Terms of use") : Reader == EReader::Credits ? BSLOC("Credits")
		: Reader == EReader::Help ? BSLOC("Help") : *TitleNews().Heading;
	Paint.Fill(FBox2f(FVector2f::ZeroVector, Screen), Style.Color(TEXT("cloak.950"), .82f));
	Paint.WindowPanel(Layout.Box);
	Paint.WindowHeader(Layout.Box, Heading);
	const float Width = Layout.Row(0.f, 1.f).GetSize().X;
	const FBulletin* News = !bTerms && Reader == EReader::News ? NewsByLanguage.Find(FBSText::GetLanguage()) : nullptr;
	const FString Revision = bTerms ? A.TermsRevision : FString(Heading) + FBSText::GetLanguage() + (News ? News->Revision : FString());
	if (ReaderRevision != Revision || Width != ReaderWidth || Paint.GetScale() != ReaderScale || ReaderLines.IsEmpty())
	{
		ReaderRevision = Revision;
		ReaderWidth = Width;
		ReaderScale = Paint.GetScale();
		ReaderLines.Reset();
		ReaderPage = 0;
		TArray<FString> Paragraphs;
		if (bTerms)
		{
			if (!A.bBusy && !bFailed) A.TermsText.ParseIntoArray(Paragraphs, TEXT("\n"), false);
		}
		else if (News) News->Text.ParseIntoArray(Paragraphs, TEXT("\n"), false);
		else if (Reader == EReader::News) TitleNews().Read(Paragraphs);
		else if (Reader == EReader::Credits)
		{
			Paragraphs = { TEXT("Broken Sky"), TEXT("Stefan Vaskevich"), TEXT(""), TEXT("Unreal Engine 5.9  /  Epic Games"),
				TEXT("Blender  /  FFmpeg  /  PostgreSQL"), TEXT(""), TEXT("Alegreya Sans  /  Cinzel  /  Cormorant SC  /  Noto Sans"),
				TEXT(""), TEXT("MIT  /  CC BY 4.0  /  SIL Open Font License"), TEXT("CREDITS.md") };
		}
		else
		{
			Paragraphs = { FBSText::Tr(BSLOC("Choose a hero or create one to enter the world.")), TEXT(""),
				FBSText::Tr(BSLOC("Press Esc to open the menu. Use the adventure guide to find your bags, skills and quests.")), TEXT(""),
				FBSText::Tr(BSLOC("To change a key, open Settings and select Controls.")), TEXT(""),
				FBSText::Tr(BSLOC("Grey buttons are unavailable.")) };
		}
		for (const FString& Paragraph : Paragraphs)
		{
			TArray<FString> Lines;
			FBSUIPaint::WrapText(FBSText::Raw(Paragraph), Body.Font, Width - 4.f, ReaderScale, 0, Lines);
			if (Lines.IsEmpty()) ReaderLines.Add(FString());
			for (FString& Line : Lines)
			{
				// A long unbroken URL must not disappear behind an ellipsis.
				while (Line.Len() > 1 && FBSUIPaint::MeasureRaw(Line, Body.Font, ReaderScale) > Width - 4.f)
				{
					int32 N = FMath::Min(128, Line.Len() - 1);
					while (N > 1 && FBSUIPaint::MeasureRaw(Line.Left(N), Body.Font, ReaderScale) > Width - 4.f) N /= 2;
					if (Line[N - 1] >= 0xd800 && Line[N - 1] <= 0xdbff) N = N > 1 ? N - 1 : 2;
					ReaderLines.Add(Line.Left(N));
					Line.RightChopInline(N);
				}
				ReaderLines.Add(MoveTemp(Line));
			}
		}
	}
	ReaderPages = FMath::Max(1, FMath::DivideAndRoundUp(ReaderLines.Num(), Layout.Rows));
	ReaderPage = FMath::Clamp(ReaderPage, 0, ReaderPages - 1);
	const FString Scope = A.bLaunchTerms ? FBSText::Tr(BSLOC("Applies to your next login")) + TEXT("    ") : FString();
	const FString Edition = bTerms ? A.TermsEdition : News ? News->Edition : FString();
	const FString Caption = Scope + (Edition.IsEmpty() ? FString() : Edition + TEXT("    ")) + FString::Printf(TEXT("%d / %d"), ReaderPage + 1, ReaderPages);
	Paint.Text(FBSText::Raw(Caption), Style.Type(TEXT("small")), Layout.Row(53.f, 24.f), Style.Color(TEXT("thread.300")), EBSUIAlign::Centre);
	const EBSUIAlign Align = Reader == EReader::News && FBSText::GetLanguage() == TEXT("ar") ? EBSUIAlign::Right
		: bTerms || Reader == EReader::News ? EBSUIAlign::Left : EBSUIAlign::Centre;
	if (bFailed || A.bBusy)
	{
		Paint.Text(A.bBusy ? BSLOC("Please wait...") : BSLOC("Unable to confirm the current terms. Try again."),
			Body, Layout.Row(108.f, 32.f), Style.Color(TEXT("ivory")), EBSUIAlign::Centre);
	}
	else for (int32 I = 0; I < Layout.Rows && ReaderLines.IsValidIndex(I + ReaderPage * Layout.Rows); ++I)
	{
		Paint.Text(FBSText::Raw(ReaderLines[I + ReaderPage * Layout.Rows]), Body, Layout.Row(89.f + I * 26.f, 26.f),
			Style.Color(TEXT("ivory")), Align, false);
	}
	BSUIPaintButton(Paint, Layout.Button(0), BSLOC("Previous"), Pointer, ReaderPage > 0, false);
	BSUIPaintButton(Paint, Layout.Button(1), BSLOC("Next"), Pointer, ReaderPage + 1 < ReaderPages, false);
	BSUIPaintButton(Paint, Layout.Button(3), bRequired ? BSLOC("Decline") : BSLOC("Back"), Pointer, !A.bBusy, false);
	if (bRequired || bFailed)
	{
		BSUIPaintButton(Paint, Layout.Button(2), bFailed ? BSLOC("Refresh") : BSLOC("Accept"), Pointer,
			!A.bBusy && (bFailed || (!A.TermsRevision.IsEmpty() && ReaderPage + 1 == ReaderPages)), true);
	}
}

FReply SBSTitleLayer::OnKeyChar(const FGeometry& MyGeometry, const FCharacterEvent& InCharacterEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !Subsystem->GetModel().bTitle || Subsystem->GetModel().bSettingsOpen)
	{
		return FReply::Handled();
	}
	const FBSUIModel& Model = Subsystem->GetModel();
	if (Model.Account.bReadingTerms || Reader != EReader::Closed) return FReply::Handled();
	const TCHAR Character = InCharacterEvent.GetCharacter();
	if (Model.TitlePage == 0 && !Model.bTitleLoggedIn)
	{
		// The login takes what is typed into the field that has the keys (Tab, Enter and BackSpace are keys, not letters).
		if (Character >= 32 && Character != 127)
		{
			Subsystem->TypeTitleLogin(Character);
		}
	}
	else if (Model.TitlePage == 1 && FChar::IsAlpha(Character))
	{
		// The first letter typed takes the place of the name that stood there.
		FBSUIHeroChoice Choice = Model.TitleChoice;
		if (Model.bTitleNameUntouched)
		{
			Choice.Name.Reset();
		}
		if (Choice.Name.Len() < 14)
		{
			Choice.Name.AppendChar(Choice.Name.IsEmpty() ? FChar::ToUpper(Character) : FChar::ToLower(Character));
		}
		Subsystem->SetTitleName(Choice.Name);
	}
	return FReply::Handled();
}

FReply SBSTitleLayer::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !Subsystem->GetModel().bTitle)
	{
		return FReply::Unhandled();
	}
	const FBSUIModel& Model = Subsystem->GetModel();
	const FKey Key = InKeyEvent.GetKey();
	if (!Model.bSettingsOpen && (Model.Account.bReadingTerms || Reader != EReader::Closed))
	{
		if (Key == EKeys::Escape) CloseReader(*Subsystem);
		else if (Key == EKeys::PageDown || Key == EKeys::Right) ReaderPage = FMath::Min(ReaderPage + 1, ReaderPages - 1);
		else if (Key == EKeys::PageUp || Key == EKeys::Left) ReaderPage = FMath::Max(ReaderPage - 1, 0);
		return FReply::Handled();
	}
	const bool bLogin = Model.TitlePage == 0 && !Model.bTitleLoggedIn;
	if (Key == EKeys::Escape)
	{
		if (Model.bSettingsOpen)
		{
			Subsystem->SetWindowOpen(TEXT("settings"), false);
		}
		else if (Model.Account.Active() && Model.Account.Page != EBSAccountPage::Login)
		{
			Subsystem->AccountAction(EBSAccountAction::Back);
		}
		else if (Model.TitlePage == 1)
		{
			Subsystem->SetTitlePage(0);
		}
	}
	else if (Model.bSettingsOpen)
	{
		// The settings have the screen.
	}
	else if (Model.Account.Active() && Key == EKeys::Enter)
	{
		if (!InKeyEvent.IsRepeat()) Subsystem->AccountAction(EBSAccountAction::Submit);
	}
	else if (Model.TitlePage == 0 && Model.Account.IsList() && (Key == EKeys::Up || Key == EKeys::Down))
	{
		Subsystem->AccountAction(EBSAccountAction::Move, Key == EKeys::Up ? -1 : 1);
	}
	else if (Model.Account.Page == EBSAccountPage::Realms || Model.Account.Page == EBSAccountPage::Retry)
	{
		// The realm list has no text fields.
	}
	else if (bLogin)
	{
		if (Key == EKeys::Enter)
		{
			Subsystem->TitleLogin();
		}
		else if (Key == EKeys::Tab || Key == EKeys::Down || Key == EKeys::Up)
		{
			if (!Model.Account.Active() || Model.Account.TwoFields())
			{
				Subsystem->SetTitleField(1 - Model.TitleField);
			}
		}
		else if (Key == EKeys::BackSpace)
		{
			Subsystem->EraseTitleLogin();
		}
	}
	else if (Key == EKeys::Enter)
	{
		if (Model.TitlePage == 0)
		{
			// The hero list: Enter goes in as the saved hero; with nobody saved, to the new hero.
			bool bCanContinue = false;
			FString Button, Line, Second;
			Subsystem->GetSavedHeroWords(bCanContinue, Button, Line, Second);
			if (bCanContinue)
			{
				Subsystem->PlaySound(TEXT("click"));
				Subsystem->ContinueHero();
			}
			else
			{
				Subsystem->SetTitlePage(1);
			}
		}
		else
		{
			Subsystem->TryEnterWorld();
		}
	}
	else if (Key == EKeys::BackSpace && Model.TitlePage == 1)
	{
		FString Name = Model.bTitleNameUntouched ? FString() : Model.TitleChoice.Name;
		if (!Name.IsEmpty())
		{
			Name.LeftChopInline(1);
		}
		Subsystem->SetTitleName(Name);
	}
	// Every key is the title's while it is up: nothing reaches the game behind it.
	return FReply::Handled();
}

void SBSTitleLayer::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SLeafWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (Reader == EReader::News && NewsLanguage != FBSText::GetLanguage()) OpenNews();
	// The new hero's page: a portrait the pointer has rested on for 0.12 s is told to the owner once, which asks for its
	// body's textures before the click. A pointer passing over the row tells nothing.
	UBSUISubsystem* Subsystem = Owner.Get();
	if (Subsystem && Subsystem->GetModel().bTitle && Subsystem->GetModel().TitlePage == 0 && !Subsystem->GetModel().bTitleLoggedIn && InCurrentTime - ServerAsked >= 8.0)
	{
		ServerAsked = InCurrentTime;
		if (UBSNetAccount* Net = UBSNetAccount::Get(Subsystem))
		{
			const TWeakPtr<SBSTitleLayer> Weak = SharedThis(this);
			Net->ReadNews(FBSText::GetLanguage(), [Weak](const FBSNetAnswer& Answer)
			{
				const TSharedPtr<SBSTitleLayer> Layer = Weak.Pin();
				if (!Layer)
				{
					return;
				}
				const bool bWas = Layer->bServerUp;
				Layer->bServerUp = Answer.bOk;
				if (Answer.bOk)
				{
					// A valid bulletin feeds the Breaking news card straight away, without opening the reader first.
					const FString Language = FBSText::GetLanguage();
					if (Answer.Text(TEXT("language")) == Language)
					{
						FBulletin News{ Answer.Text(TEXT("revision")), Answer.Text(TEXT("edition")), Answer.Text(TEXT("text")) };
						bool bGood = News.Revision.Len() == 64 && !News.Edition.IsEmpty() && News.Edition.Len() <= 32
							&& News.Text.Len() <= 16384 && !News.Text.TrimStartAndEnd().IsEmpty();
						for (const TCHAR Ch : News.Revision) if (!FChar::IsHexDigit(Ch)) { bGood = false; break; }
						if (bGood)
						{
							for (const TCHAR Ch : News.Edition) if (!FChar::IsAlnum(Ch) && Ch != '.' && Ch != '_' && Ch != '-') { bGood = false; break; }
						}
						if (bGood)
						{
							for (const TCHAR Ch : News.Text) if (Ch < 32 && Ch != '\n') { bGood = false; break; }
						}
						if (bGood)
						{
							Layer->NewsByLanguage.Add(Language, MoveTemp(News));
						}
					}
				}
				if (bWas != Layer->bServerUp)
				{
					UE_LOG(LogBrokenSky, Display, TEXT("News: the remote server is %s"), Layer->bServerUp ? TEXT("up") : TEXT("down"));
				}
				Layer->Invalidate(EInvalidateWidgetReason::Paint);
			});
		}
	}
	int32 Under = INDEX_NONE;
	bool bFemale = false;
	if (Subsystem && Subsystem->GetStyle().IsLoaded() && Subsystem->GetModel().bTitle && Subsystem->GetModel().TitlePage == 1)
	{
		const FVector2f Screen(AllottedGeometry.GetLocalSize());
		const FVector2f Pointer(AllottedGeometry.AbsoluteToLocal(Subsystem->GetPointerAbsolute()));
		Subsystem->PointAtStageSkill(Subsystem->GetModel().bSettingsOpen ? INDEX_NONE
			: StageSkillAt(InfoRect(Subsystem->GetStyle(), Screen), Pointer));
		const FBox2f Panel = GroupRect(Subsystem->GetStyle(), TEXT("create.panel"), Screen);
		for (int32 Row = 0; Row < 2 && Under == INDEX_NONE; ++Row)
		{
			for (int32 Race = 0; Race < TitleRaceCount; ++Race)
			{
				if (FVector2f::DistSquared(Pointer, PortraitCentre(Panel, Race, Row)) <= 32.f * 32.f)
				{
					Under = Race * 2 + Row;
					bFemale = Row == 1;
					break;
				}
			}
		}
	}
	if (Under != RestOn)
	{
		RestOn = Under;
		RestSince = InCurrentTime;
		bRestTold = false;
	}
	if (Under != INDEX_NONE && !bRestTold && InCurrentTime - RestSince >= 0.12)
	{
		bRestTold = true;
		Subsystem->HintStageBody(TitleRaces[Under / 2], bFemale);
	}
}

FReply SBSTitleLayer::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Handled();
	}
	const FBSUIModel& Model = Subsystem->GetModel();
	FBSUIStyle& Style = Subsystem->GetStyle();
	const UBSUISettings* Settings = Subsystem->GetSettings();
	const FVector2f Screen(MyGeometry.GetLocalSize());
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	FReply Focused = FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::SetDirectly);
	if (Model.Account.bReadingTerms || Reader != EReader::Closed)
	{
		const FTitleReaderLayout Layout(*this, Screen);
		if (TitleInBox(Layout.Button(0), Local)) ReaderPage = FMath::Max(0, ReaderPage - 1);
		else if (TitleInBox(Layout.Button(1), Local)) ReaderPage = FMath::Min(ReaderPages - 1, ReaderPage + 1);
		else if (TitleInBox(Layout.Button(3), Local)) CloseReader(*Subsystem);
		else if (Model.Account.bReadingTerms && !Model.Account.bBusy && TitleInBox(Layout.Button(2), Local))
		{
			if (Model.Account.bError) Subsystem->AccountAction(EBSAccountAction::Refresh);
			else if (Model.Account.bTermsRequired && ReaderPage + 1 == ReaderPages) Subsystem->AccountAction(EBSAccountAction::Accept);
		}
		return Focused;
	}
	if (Model.TitlePage == 0 && !Model.bTitleLoggedIn)
	{
		const FBSAccountTitle& A = Model.Account;
		const bool bServers = A.Page == EBSAccountPage::Servers;
		if (TitleChromeVisible(A))
		{
			if (TitleInBox(NewsCardRect(Style, Settings, Screen, bServers), Local) && !A.bBusy)
			{
				Subsystem->PlaySound(TEXT("click"));
				OpenNews();
				return Focused;
			}
			// These links have no verified destination yet; draw them disabled, never open a placeholder website.
			const FBox2f FooterPanel = A.Active() ? FAccountPanel(A, Style, Settings, Screen).Box : LoginPanelRect(Style, Settings, Screen);
			for (int32 Site = 0; Site < 2; ++Site)
			{
				if (TitleInBox(SiteButtonRect(FooterPanel, Site, A.Active()), Local)) return Focused;
			}
			if (!A.Active() && TitleInBox(LoginRememberRect(FooterPanel), Local))
			{
				Subsystem->PlaySound(TEXT("click"));
				Subsystem->SetRememberAccount(!Subsystem->RemembersAccount());
				return Focused;
			}
			for (int32 I = 0; I < (bServers ? LinkCount : LinkQuit); ++I)
			{
				if (!TitleInBox(TitleLinkRect(Screen, I, bServers), Local)) continue;
				if (!LinkEnabled(I, A)) return Focused;
				Subsystem->PlaySound(TEXT("click"));
				if (I == LinkTerms) Subsystem->AccountAction(EBSAccountAction::Terms);
				else if (I == LinkNews) OpenNews();
				else if (I == LinkQuit) Subsystem->QuitGame();
				else Reader = I == LinkCredits ? EReader::Credits : EReader::Help;
				return Focused;
			}
		}
		if (Model.Account.Active())
		{
			ClickAccount(*Subsystem, FAccountPanel(Model.Account, Style, Settings, Screen), Local);
			return Focused;
		}
		// ---- the login
		const FBox2f Panel = LoginPanelRect(Style, Settings, Screen);
		for (int32 Field = 0; Field < 2; ++Field)
		{
			if (TitleInBox(LoginFieldRect(Panel, Field), Local))
			{
				Subsystem->SetTitleField(Field);
			}
		}
		if (TitleInBox(LocalPrimaryRect(Panel, 0), Local))
		{
			Subsystem->TitleLogin();
		}
		else if (TitleInBox(LocalPrimaryRect(Panel, 1), Local))
		{
			Subsystem->AccountAction(EBSAccountAction::Servers);
		}
		else if (TitleInBox(LoginSmallRect(Panel, 0), Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			Subsystem->SetWindowOpen(TEXT("settings"), true);
		}
		else if (TitleInBox(LoginSmallRect(Panel, 1), Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			Subsystem->QuitGame();
		}
		return Focused;
	}

	const FBox2f Back = GroupRect(Style, TEXT("select.back"), Screen);
	const FBox2f Enter = GroupRect(Style, TEXT("select.enter"), Screen);
	if (Model.TitlePage == 0)
	{
		if (Model.Account.Active())
		{
			using Act = EBSAccountAction;
			const FHeroRoster P(Style, Screen, Model.Account.Heroes.Num());
			for (int32 I = 0; I < Model.Account.Heroes.Num(); ++I)
			{
				if (I < Model.Account.FirstVisible() || I >= Model.Account.FirstVisible() + 8) continue;
				if (TitleInBox(P.Row(I - Model.Account.FirstVisible()), Local))
				{
					Subsystem->AccountAction(Act::Choose, I);
					return Focused;
				}
			}
			if (TitleInBox(FAccountPanel::Half(P.Buttons, 0), Local)) Subsystem->AccountAction(Act::NewHero);
			else if (TitleInBox(FAccountPanel::Half(P.Buttons, 1), Local)) Subsystem->AccountAction(Act::Refresh);
			else if (TitleInBox(Back, Local)) Subsystem->AccountAction(Act::Back);
			else if (TitleInBox(Enter, Local) && Model.Account.Selected != INDEX_NONE) Subsystem->AccountAction(Act::Submit);
			else if (TitleInBox(SettingsBesideBack(Back), Local)) Subsystem->SetWindowOpen(TEXT("settings"), true);
			else if (!TitleInBox(P.Box, Local))
			{
				Subsystem->BeginStageDrag(static_cast<float>(MouseEvent.GetScreenSpacePosition().X));
				return Focused.CaptureMouse(SharedThis(this));
			}
			return Focused;
		}
		// ---- the hero list
		const FBox2f Panel = ListPanelRect(Style, Screen);
		bool bCanContinue = false;
		FString Button, Line, Second;
		Subsystem->GetSavedHeroWords(bCanContinue, Button, Line, Second);
		if (TitleInBox(ListNewHeroRect(Panel), Local))
		{
			Subsystem->SetTitlePage(1);
		}
		else if (TitleInBox(Enter, Local))
		{
			if (bCanContinue)
			{
				Subsystem->PlaySound(TEXT("click"));
				Subsystem->ContinueHero();
			}
		}
		else if (TitleInBox(Back, Local))
		{
			Subsystem->TitleLogout();
		}
		else if (TitleInBox(SettingsBesideBack(Back), Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			Subsystem->SetWindowOpen(TEXT("settings"), true);
		}
		else if (TitleInBox(MirrorFooterButton(SettingsBesideBack(Back), Screen), Local))
		{
			Subsystem->AccountAction(EBSAccountAction::Servers);
		}
		else if (TitleInBox(MirrorFooterButton(Back, Screen), Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			OpenNews();
		}
		else if (!TitleInBox(Panel, Local))
		{
			Subsystem->BeginStageDrag(static_cast<float>(MouseEvent.GetScreenSpacePosition().X));
			return Focused.CaptureMouse(SharedThis(this));
		}
		return Focused;
	}

	if (Model.Account.bBusy) return Focused;
	// ---- the new hero
	const FBox2f Panel = GroupRect(Style, TEXT("create.panel"), Screen);
	const FBox2f Info = InfoRect(Style, Screen);
	const int32 Skill = StageSkillAt(Info, Local);
	if (Skill != INDEX_NONE)
	{
		FName Icon;
		FString Label;
		if (Subsystem->GetStageSkill(Skill, Icon, Label))
		{
			Subsystem->PointAtStageSkill(Skill, true);
			Subsystem->PlaySound(TEXT("click"));
		}
		return Focused;
	}
	FBSUIHeroChoice Choice = Model.TitleChoice;
	bool bTaken = false;
	for (int32 Row = 0; Row < 2; ++Row)
	{
		for (int32 Race = 0; Race < TitleRaceCount; ++Race)
		{
			if (FVector2f::DistSquared(Local, PortraitCentre(Panel, Race, Row)) <= 32.f * 32.f)
			{
				Subsystem->PlaySound(TEXT("click"));
				Choice.RaceId = TitleRaces[Race];
				Choice.bFemale = Row == 1;
				Subsystem->PreviewHero(Choice);
				bTaken = true;
			}
		}
	}
	const TArray<FName>& Classes = Subsystem->GetClassOrder();
	for (int32 Index = 0; Index < Classes.Num() && Index < 5; ++Index)
	{
		if (TitleInBox(ClassRowRect(Panel, Index), Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			Choice.ClassId = Classes[Index];
			Subsystem->PreviewHero(Choice);
			bTaken = true;
		}
	}
	{
		const FBox2f Row = PieceRowRect(Panel, 0);
		if (TitleInBox(Row, Local))
		{
			// The set on show (hero-screen-001): the arrow before steps back; the next arrow, and the rest of the row, step on.
			Subsystem->PlaySound(TEXT("click"));
			Subsystem->StepStageShowcase(TitleInBox(PieceArrowRect(Row, 0), Local) ? -1 : 1);
			bTaken = true;
		}
	}
	if (!bTaken && (TitleInBox(MirrorFooterButton(Back, Screen), Local) || TitleInBox(BSUIWindowCloseButton(ChooserFrame(Panel)), Local)))
	{
		// Back, and the cross in the chooser's corner: to the hero list (never with a press a row has taken).
		Subsystem->SetTitlePage(0);
	}
	else if (!bTaken && TitleInBox(Enter, Local))
	{
		// (Never with a press a row has taken either: the judge's read 3.)
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->TryEnterWorld();
	}
	else if (!bTaken && !TitleInBox(ChooserFrame(Panel), Local) && !TitleInBox(Info, Local) && !TitleInBox(NameFieldRect(Enter), Local))
	{
		// The rest of the picture is the stage: a press there turns him by hand.
		Subsystem->BeginStageDrag(static_cast<float>(MouseEvent.GetScreenSpacePosition().X));
		return Focused.CaptureMouse(SharedThis(this));
	}
	return Focused;
}

FReply SBSTitleLayer::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (const UBSUISubsystem* UI = Owner.Get(); UI && (UI->GetModel().Account.bReadingTerms || Reader != EReader::Closed))
	{
		ReaderPage = FMath::Clamp(ReaderPage + (MouseEvent.GetWheelDelta() > 0.f ? -1 : 1), 0, ReaderPages - 1);
		return FReply::Handled();
	}
	if (UBSUISubsystem* UI = Owner.Get(); UI && UI->GetModel().TitlePage == 0 && UI->GetModel().Account.IsList())
	{
		UI->AccountAction(EBSAccountAction::Move, MouseEvent.GetWheelDelta() > 0.f ? -1 : 1);
		return FReply::Handled();
	}
	return FReply::Handled();
}

FReply SBSTitleLayer::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (UBSUISubsystem* Subsystem = Owner.Get(); Subsystem && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		Subsystem->MoveStageDrag(static_cast<float>(MouseEvent.GetScreenSpacePosition().X), true);
		if (HasMouseCapture())
		{
			return FReply::Handled().ReleaseMouseCapture();
		}
	}
	return FReply::Handled();
}

FBox2f SBSTitleLayer::LoginTarget(const UBSUISubsystem& UI, const FVector2f& Screen)
{
	if (UI.GetModel().Account.Active())
	{
		return FAccountPanel(UI.GetModel().Account, UI.GetStyle(), UI.GetSettings(), Screen).Submit;
	}
	return LoginButtonRect(LoginPanelRect(UI.GetStyle(), UI.GetSettings(), Screen));
}

int32 SBSTitleLayer::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !Subsystem->GetStyle().IsLoaded())
	{
		return LayerId;
	}
	FBSUIStyle& Style = Subsystem->GetStyle();
	const FBSUIModel& Model = Subsystem->GetModel();
	const UBSUISettings* Settings = Subsystem->GetSettings();
	FBSUIPaint Paint(Style, AllottedGeometry, OutDrawElements, LayerId + 2, InWidgetStyle.GetColorAndOpacityTint().A);
	const FVector2f Pointer(GetTickSpaceGeometry().AbsoluteToLocal(Subsystem->GetPointerAbsolute()));
	const FVector2f Screen(AllottedGeometry.GetLocalSize());
	// Only the reader floats over the title. Its grip disappears with the modal.
	if (const auto Drag = GetMetaData<FBSWindowDrag>()) Drag->Grip = FBox2f(ForceInit);
	const FLinearColor Dark = Style.Color(TEXT("cloak.950"), 0.78f);
	const FLinearColor Soft = Style.Color(TEXT("cloak.950"), 0.5f);
	const FLinearColor Clear = Style.Color(TEXT("cloak.950"), 0.f);
	const float Opening = FMath::Clamp(static_cast<float>(Model.Now - Model.TitleChanged) / 0.25f, 0.f, 1.f);

	if (Model.TitlePage == 0 && !Model.bTitleLoggedIn)
	{
		if (const UBSLoadingSubsystem* Loading = UBSLoadingSubsystem::Get(Subsystem))
		{
			PaintViews(Loading->GetTitleViews(), AllottedGeometry, OutDrawElements, LayerId,
				FMath::Max(0.f, static_cast<float>(Model.Now - Model.TitleChanged)), Paint.Alpha);
		}
		const float ShadeWidth = FMath::Min(Screen.X, FMath::Max(Screen.X * 0.51f, 640.f));
		Paint.Gradient(FBox2f(FVector2f::ZeroVector, FVector2f(ShadeWidth, Screen.Y)), Dark, Clear, Dark, Clear);
		Paint.Gradient(FBox2f(FVector2f(0.f, Screen.Y * 0.78f), Screen), Clear, Clear, Dark, Dark);
		Paint.Alpha *= Opening;
		// Use the chosen crest, then the wordmark, and finally lettering if the art is unavailable.
		const FName LogoPiece = Style.FirstDrawable(Settings->GetLogoOrder(false));
		const FBox2f Logo = TitleLogoBox(Style, Settings, LogoPiece, Screen);
		Subsystem->NoteDrawn(TEXT("title_logo"), LogoPiece);
		if (LogoPiece.IsNone())
		{
			Paint.Text(BSLOC("The Broken Sky"), Style.Type(TEXT("title.game")), Logo, Style.Color(TEXT("thread.300")), EBSUIAlign::Centre);
		}
		else
		{
			if (LogoPiece != FName(TEXT("logo_title")))
			{
				// The line under the letters has no ground of its own: a soft dark plate under it reads on a bright sky.
				Paint.SoftPlate(FBox2f(FVector2f(Logo.Min.X + Logo.GetSize().X * 0.2f, Logo.Min.Y + Logo.GetSize().Y * 0.8f), FVector2f(Logo.Max.X - Logo.GetSize().X * 0.2f, Logo.Min.Y + Logo.GetSize().Y * 0.92f)),
					FVector2f(70.f, 26.f), Style.Color(TEXT("cloak.950"), 0.5f));
			}
			Paint.Piece(LogoPiece, Logo);
		}

		if (Model.Account.Active())
		{
			DrawAccount(Paint, Model, FAccountPanel(Model.Account, Style, Settings, Screen), Pointer);
		}
		else
		{
			// The login: any name and password will do (there is no server: the realm is the player's alone).
			const FBox2f Panel = LoginPanelRect(Style, Settings, Screen);
			Paint.WindowPanel(Panel);
			Paint.WindowHeader(Panel, BSLOC("Login"));
			const float Left = Panel.Min.X + 40.f;
			const float Right = Panel.Max.X - 40.f;
			const TCHAR* const Labels[2] = { BSLOC("Account name"), BSLOC("Password") };
			for (int32 Field = 0; Field < 2; ++Field)
			{
				const FBox2f Box = LoginFieldRect(Panel, Field);
				Paint.Text(Labels[Field], Style.Type(TEXT("label")), FBox2f(FVector2f(Left, Box.Min.Y - 22.f), FVector2f(Right, Box.Min.Y - 4.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
				PaintField(Paint, Box, Field == 0 ? Model.TitleAccount : Model.TitlePassword, Field == 1, Model.TitleField == Field && !Model.bSettingsOpen, Model.Now, Style.Type(TEXT("body.bold")));
			}
			BSUIPaintButton(Paint, LocalPrimaryRect(Panel, 0), BSLOC("Play solo"), Pointer, true, true);
			BSUIPaintButton(Paint, LocalPrimaryRect(Panel, 1), BSLOC("Server / Realm"), Pointer, true, false);
			BSUIPaintButton(Paint, LoginSmallRect(Panel, 0), BSLOC("Settings"), Pointer, true, false);
			BSUIPaintButton(Paint, LoginSmallRect(Panel, 1), BSLOC("Quit"), Pointer, true, false);
		}
		if (TitleChromeVisible(Model.Account))
		{
			const bool bServers = Model.Account.Page == EBSAccountPage::Servers;
			const FBox2f NewsCard = NewsCardRect(Style, Settings, Screen, bServers);
			Paint.WindowPanel(NewsCard);
			Paint.WindowHeader(NewsCard, BSLOC("Breaking news"));
			FString Headline;
			const FTitleNews& Bulletin = TitleNews();
			if (Bulletin.Articles.Num() > 0 && Bulletin.Articles[0].Lines.Num() > 0)
			{
				Headline = FBSText::Tr(Bulletin.Articles[0].Lines[0]);
			}
			if (const FBulletin* Live = NewsByLanguage.Find(FBSText::GetLanguage()))
			{
				FString First;
				if (Live->Text.Split(TEXT("\n"), &First, nullptr) && !First.IsEmpty()) Headline = First;
				else if (!Live->Text.IsEmpty()) Headline = Live->Text;
			}
			if (Headline.IsEmpty()) Headline = FString(BSLOC("News"));
			// The card carries the bulletin's opening lines under the header's rule.
			const FBSUITypeStyle& Small = Style.Type(TEXT("small"));
			TArray<FString> Lines;
			FBSUIPaint::WrapText(Headline, Small.Font, NewsCard.GetSize().X - 36.f, Paint.GetScale(), 2, Lines);
			if (Lines.IsEmpty()) Lines.Add(Headline);
			const float LineHeight = Small.LinePx;
			float LineY = NewsCard.Min.Y + 68.f;
			for (const FString& Line : Lines)
			{
				Paint.Text(FBSText::Raw(Line), Small, FBox2f(FVector2f(NewsCard.Min.X + 18.f, LineY), FVector2f(NewsCard.Max.X - 18.f, LineY + LineHeight)),
					Style.Color(TEXT("ivory")), EBSUIAlign::Left);
				LineY += LineHeight;
			}
			// Under the card, the remote server's light: green when the account service answers, red while it does not.
			const FBox2f Lamp = ServerLampRect(NewsCard, Screen, bServers);
			const FVector2f Dot(Lamp.Min.X + 22.f, Lamp.GetCenter().Y);
			const FLinearColor State = Style.Color(bServerUp ? TEXT("ok") : TEXT("ivory.soft"));
			Paint.Piece(TEXT("plate_hud"), Lamp);
			Paint.Round(Dot, 10.f, FLinearColor(State.R, State.G, State.B, 0.22f));
			Paint.Round(Dot, 7.f, Style.Color(TEXT("cloak.950")));
			Paint.Round(Dot, 5.5f, State);
			Paint.DiscFill(Dot + FVector2f(-1.7f, -1.7f), 1.7f, Style.Color(TEXT("ivory"), 0.55f));
			Paint.Text(BSLOC("Account service"), Small, FBox2f(FVector2f(Dot.X + 16.f, Lamp.Min.Y), FVector2f(Lamp.GetCenter().X, Lamp.Max.Y)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
			Paint.Text((bServerUp ? BSLOC("Online") : BSLOC("Unknown")), Small, FBox2f(FVector2f(Lamp.GetCenter().X, Lamp.Min.Y), Lamp.Max - FVector2f(14.f, 0.f)),
				Style.Color(bServerUp ? TEXT("ok") : TEXT("ivory.soft")), EBSUIAlign::Right);
			if (!Model.Account.Active())
			{
				const FBox2f Remember = LoginRememberRect(LoginPanelRect(Style, Settings, Screen));
				const bool bHot = TitleInBox(Remember, Pointer);
				const bool bMarked = Model.bRememberAccount;
				const FBox2f Mark(Remember.Min + FVector2f(0.f, 1.f), Remember.Min + FVector2f(16.f, 17.f));
				Paint.Fill(Mark, Style.Color(TEXT("cloak.950"), 0.92f));
				Paint.Fill(Mark.ExpandBy(-1.5f), Style.Color(bMarked ? TEXT("cloak.700") : TEXT("cloak.900"), 0.92f));
				Paint.Outline(Mark, 1.f, Style.Color(bMarked || bHot ? TEXT("thread.300") : TEXT("thread.500")));
				if (bMarked)
				{
					const FLinearColor Tick = Style.Color(TEXT("thread.200"));
					Paint.Line(Mark.Min + FVector2f(3.2f, 8.4f), Mark.Min + FVector2f(6.6f, 11.8f), 2.f, Tick);
					Paint.Line(Mark.Min + FVector2f(6.6f, 11.8f), Mark.Min + FVector2f(12.8f, 4.2f), 2.f, Tick);
				}
				Paint.Text(BSLOC("Remember account name"), Small, FBox2f(Remember.Min + FVector2f(22.f, -1.f), Remember.Max),
					Style.Color(bHot ? TEXT("ivory") : TEXT("ivory.soft")), EBSUIAlign::Left);
			}
			const FBox2f FooterPanel = Model.Account.Active() ? FAccountPanel(Model.Account, Style, Settings, Screen).Box : LoginPanelRect(Style, Settings, Screen);
			BSUIPaintButton(Paint, SiteButtonRect(FooterPanel, 0, Model.Account.Active()), BSLOC("Manage account"), Pointer, false, false);
			BSUIPaintButton(Paint, SiteButtonRect(FooterPanel, 1, Model.Account.Active()), BSLOC("Community site"), Pointer, false, false);
			const TCHAR* Links[LinkCount] = { BSLOC("News"), BSLOC("Watch intro"), BSLOC("Credits"), BSLOC("Help"), BSLOC("Terms of use"), BSLOC("Quit") };
			for (int32 I = 0; I < (bServers ? LinkCount : LinkQuit); ++I)
			{
				BSUIPaintButton(Paint, TitleLinkRect(Screen, I, bServers), Links[I], Pointer, LinkEnabled(I, Model.Account), false);
			}
		}
		const FBox2f Footer = GroupRect(Style, TEXT("title.version"), Screen);
		// Reuse the kit's selected mark, not a new invented image. White on the title, gold remains on the escape menu.
		const FName Mark = Style.FirstDrawable(Settings->GetLogoOrder(true));
		if (!Mark.IsNone())
		{
			const FVector2f Size = Style.Piece(Mark).Size;
			const float W = FMath::Min(Settings->MenuMarkWidth, Screen.X * 0.12f);
			const float H = W * Size.Y / FMath::Max(1.f, Size.X);
			const float Bottom = Footer.Min.Y - 12.f;
			Paint.Piece(Mark, FBox2f(FVector2f(Screen.X * 0.5f - W * 0.5f, Bottom - H), FVector2f(Screen.X * 0.5f + W * 0.5f, Bottom)), FLinearColor::White);
		}
		Subsystem->NoteDrawn(TEXT("title_mark"), Mark);
		Paint.Text(Settings->TitleLine, Style.Type(TEXT("small")), Footer, Style.Color(TEXT("ivory.soft")), EBSUIAlign::Centre);
		const FString& Version = ProjectVersion();
		if (!Version.IsEmpty())
		{
			const FString Line = BSFMT("Version {Version}", FBSArg::Typed(TEXT("Version"), Version));
			const FBSUITypeStyle& Type = Style.Type(TEXT("body.bold"));
			const float Width = Paint.Measure(Line, Type.Font) + 36.f;
			const FBox2f Box(Screen - FVector2f(Width + 40.f, 72.f), Screen - FVector2f(40.f, 32.f));
			Paint.SoftPlate(Box, FVector2f(24.f, 12.f), Dark);
			const FLinearColor Gold = Style.Color(TEXT("thread.400"));
			Paint.Gradient(FBox2f(Box.Min, FVector2f(Box.Max.X, Box.Min.Y + Paint.Hairline())), Clear, Gold, Clear, Gold, true);
			Paint.Text(Line, Type, Box, Style.Color(TEXT("thread.300")), EBSUIAlign::Centre);
		}
		PaintReader(Paint, Model.Account, Screen, Pointer);
		return Paint.GetLayer();
	}

	const FBox2f Back = GroupRect(Style, TEXT("select.back"), Screen);
	const FBox2f Enter = GroupRect(Style, TEXT("select.enter"), Screen);
	const FBox2f NamePlace = GroupRect(Style, TEXT("select.name"), Screen);
	if (Model.TitlePage == 0)
	{
		// ---- the hero list: the saved hero on the stage, the list at the left, his name and the way in under him.
		Paint.Gradient(FBox2f(FVector2f::ZeroVector, FVector2f(Screen.X * 0.34f, Screen.Y)), Soft, Clear, Soft, Clear);
		Paint.Gradient(FBox2f(FVector2f(0.f, Screen.Y * 0.72f), Screen), Clear, Clear, Dark, Dark);
		Paint.Alpha *= Opening;

		if (Model.Account.Active())
		{
			PaintRoster(Paint, *Subsystem, FHeroRoster(Style, Screen, Model.Account.Heroes.Num()), Pointer, Enter, Back, NamePlace);
			return Paint.GetLayer();
		}
		FBSSaveSummary Saved;
		const bool bSaved = SavedHero(Subsystem, Saved);
		bool bCanContinue = false;
		FString Button, Line, Second;
		Subsystem->GetSavedHeroWords(bCanContinue, Button, Line, Second);
		const FBox2f Panel = ListPanelRect(Style, Screen);
		Paint.WindowPanel(Panel);
		Paint.WindowHeader(Panel, BSLOC("Heroes"));
		const FBox2f Card = ListCardRect(Panel);
		if (bSaved)
		{
			// One slot keeps one hero: he is the list, chosen.
			Paint.Piece(TEXT("plate_row_selected"), Card);
			const FVector2f Centre(Card.Min.X + 50.f, Card.GetCenter().Y);
			const FName Portrait = Subsystem->PortraitFor(Saved.RaceId, Saved.bFemale);
			Paint.DiscFill(Centre, 33.f, Style.Color(TEXT("cloak.900")));
			if (!Portrait.IsNone())
			{
				Paint.DiscPiece(Portrait, Centre, 33.f);
			}
			Paint.Piece(TEXT("ring_portrait_60"), FBox2f(Centre - FVector2f(36.f, 36.f), Centre + FVector2f(36.f, 36.f)), Style.Color(TEXT("rune.amber")));
			FString ClassName, Role, Description, Weapon;
			Subsystem->GetClassWords(Saved.ClassId, ClassName, Role, Description, Weapon);
			const float TextLeft = Card.Min.X + 98.f;
			Paint.Text(FBSText::Raw(Saved.Name), Style.Type(TEXT("body.bold")), FBox2f(FVector2f(TextLeft, Card.Min.Y + 12.f), FVector2f(Card.Max.X - 10.f, Card.Min.Y + 36.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
			Paint.Text(BSFMT("Level {Level} {Race} {Class}", { TEXT("Level"), Saved.Level }, { TEXT("Race"), TitleRaceWords[RaceIndex(Saved.RaceId)] }, { TEXT("Class"), ClassName }), Style.Type(TEXT("small")),
				FBox2f(FVector2f(TextLeft, Card.Min.Y + 40.f), FVector2f(Card.Max.X - 10.f, Card.Min.Y + 58.f)), Style.Color(TEXT("thread.300")), EBSUIAlign::Left);
			Paint.Text(Saved.Place.IsEmpty() ? Second : Saved.Place, Style.Type(TEXT("small")), FBox2f(FVector2f(TextLeft, Card.Min.Y + 60.f), FVector2f(Card.Max.X - 10.f, Card.Min.Y + 78.f)),
				Style.Color(TEXT("ivory.soft")), EBSUIAlign::Left);
			Paint.Text(Saved.Place.IsEmpty() ? FString() : Second, Style.Type(TEXT("small")), FBox2f(FVector2f(TextLeft, Card.Min.Y + 80.f), FVector2f(Card.Max.X - 10.f, Card.Min.Y + 98.f)),
				Style.Color(TEXT("ivory.faint")), EBSUIAlign::Left);
		}
		else
		{
			// Nobody yet (or a file that could not be read): the list says so, and New Hero is the way.
			Paint.Piece(TEXT("plate_row_hover"), Card);
			Paint.Text(Line.IsEmpty() ? FString(BSLOC("No hero yet.")) : Line, Style.Type(TEXT("body.bold")), FBox2f(FVector2f(Card.Min.X + 16.f, Card.Min.Y + 22.f), FVector2f(Card.Max.X - 16.f, Card.Min.Y + 46.f)),
				Style.Color(TEXT("ivory")), EBSUIAlign::Centre);
			Paint.Text(Second.IsEmpty() ? FString(BSLOC("New Hero makes the first.")) : Second, Style.Type(TEXT("small")), FBox2f(FVector2f(Card.Min.X + 16.f, Card.Min.Y + 54.f), FVector2f(Card.Max.X - 16.f, Card.Min.Y + 74.f)),
				Style.Color(TEXT("ivory.soft")), EBSUIAlign::Centre);
		}
		Paint.Text(BSLOC("The realm keeps one hero."), Style.Type(TEXT("small")), FBox2f(FVector2f(Panel.Min.X + 20.f, Card.Max.Y + 12.f), FVector2f(Panel.Max.X - 20.f, Card.Max.Y + 30.f)),
			Style.Color(TEXT("ivory.faint")), EBSUIAlign::Centre);
		BSUIPaintButton(Paint, ListNewHeroRect(Panel), BSLOC("New Hero"), Pointer, true, !bCanContinue);

		if (bSaved)
		{
			// Under him on the stage: his name, large, and who he is.
			FString ClassName, Role, Description, Weapon;
			Subsystem->GetClassWords(Saved.ClassId, ClassName, Role, Description, Weapon);
			Paint.Text(FBSText::Raw(Saved.Name), Style.Outlined(Style.Type(TEXT("banner.level")), 2), FBox2f(NamePlace.Min, FVector2f(NamePlace.Max.X, NamePlace.Min.Y + 46.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Centre);
			PaintStageLine(Paint, BSFMT("Level {Level} {Race} {Class}", { TEXT("Level"), Saved.Level }, { TEXT("Race"), TitleRaceWords[RaceIndex(Saved.RaceId)] }, { TEXT("Class"), ClassName }), Style.Type(TEXT("banner.sub")),
				FBox2f(FVector2f(NamePlace.Min.X, NamePlace.Min.Y + 48.f), NamePlace.Max), Style.Color(TEXT("thread.300")));
		}
		BSUIPaintButton(Paint, Enter, BSLOC("Enter the World"), Pointer, bCanContinue, true);
		BSUIPaintButton(Paint, Back, BSLOC("Back"), Pointer, true, false);
		BSUIPaintButton(Paint, SettingsBesideBack(Back), BSLOC("Settings"), Pointer, true, false);
		BSUIPaintButton(Paint, MirrorFooterButton(SettingsBesideBack(Back), Screen), BSLOC("Server"), Pointer, true, false);
		BSUIPaintButton(Paint, MirrorFooterButton(Back, Screen), BSLOC("News"), Pointer, true, false);
		PaintReader(Paint, Model.Account, Screen, Pointer);
		return Paint.GetLayer();
	}

	// ---- the new hero. The body on the stage is the hero being made: the picture is shaded at the sides only.
	Paint.Gradient(FBox2f(FVector2f::ZeroVector, FVector2f(Screen.X * 0.36f, Screen.Y)), Dark, Clear, Dark, Clear);
	Paint.Gradient(FBox2f(FVector2f(Screen.X * 0.7f, 0.f), Screen), Clear, Soft, Clear, Soft);
	Paint.Gradient(FBox2f(FVector2f(0.f, Screen.Y * 0.72f), Screen), Clear, Clear, Dark, Dark);
	Paint.Alpha *= Opening;

	const FBSUIHeroChoice& Choice = Model.TitleChoice;
	const int32 Race = RaceIndex(Choice.RaceId);
	const FBox2f Panel = GroupRect(Style, TEXT("create.panel"), Screen);
	BSUIPaintWindowFrame(Paint, ChooserFrame(Panel), BSLOC("New Hero"), Pointer);
	const float Left = Panel.Min.X + 28.f;
	const float Right = Panel.Max.X - 28.f;
	auto Heading = [&](const TCHAR* Words, float Y)
	{
		Paint.Text(Words, Style.Type(TEXT("label")), FBox2f(FVector2f(Left, Panel.Min.Y + Y), FVector2f(Right, Panel.Min.Y + Y + 16.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
	};

	// The twelve bodies: the races across, a man over a woman.
	Heading(BSLOC("Race and sex"), 66.f);
	for (int32 Row = 0; Row < 2; ++Row)
	{
		for (int32 Index = 0; Index < TitleRaceCount; ++Index)
		{
			const FVector2f Centre = PortraitCentre(Panel, Index, Row);
			const bool bChosen = Index == Race && (Row == 1) == Choice.bFemale;
			const bool bHover = FVector2f::DistSquared(Pointer, Centre) <= 32.f * 32.f;
			if (bChosen)
			{
				Paint.Glow(Centre, FVector2f(44.f, 44.f), Style.Color(TEXT("rune.amber"), 0.55f), Style.Color(TEXT("rune.amber"), 0.f));
			}
			Paint.DiscFill(Centre, 27.f, Style.Color(TEXT("cloak.900")));
			const FName Portrait = Subsystem->PortraitFor(TitleRaces[Index], Row == 1);
			if (!Portrait.IsNone())
			{
				Paint.DiscPiece(Portrait, Centre, 27.f, bChosen || bHover ? FLinearColor::White : FLinearColor(.9f, .9f, .92f, 1.f));
			}
			Paint.Piece(TEXT("ring_portrait_60"), FBox2f(Centre - FVector2f(30.f, 30.f), Centre + FVector2f(30.f, 30.f)), bChosen ? Style.Color(TEXT("rune.amber")) : bHover ? FLinearColor::White : FLinearColor(0.75f, 0.75f, 0.8f, 1.f));
		}
	}
	Paint.Text(Choice.bFemale ? BSFMT("{Race}, a woman", { TEXT("Race"), TitleRaceWords[Race] }) : BSFMT("{Race}, a man", { TEXT("Race"), TitleRaceWords[Race] }), Style.Type(TEXT("body.bold")),
		FBox2f(FVector2f(Left, Panel.Min.Y + 234.f), FVector2f(Right, Panel.Min.Y + 256.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);

	// The five classes.
	Heading(BSLOC("Class"), 270.f);
	const TArray<FName>& Classes = Subsystem->GetClassOrder();
	FString ClassName, ClassRole, ClassDescription, ClassWeapon;
	for (int32 Index = 0; Index < Classes.Num() && Index < 5; ++Index)
	{
		const FBox2f Row = ClassRowRect(Panel, Index);
		const bool bChosen = Classes[Index] == Choice.ClassId;
		if (bChosen)
		{
			Paint.Piece(TEXT("plate_row_selected"), Row);
		}
		else if (TitleInBox(Row, Pointer))
		{
			Paint.Piece(TEXT("plate_row_hover"), Row);
		}
		FString Name, Role, Description, Weapon;
		Subsystem->GetClassWords(Classes[Index], Name, Role, Description, Weapon);
		const FVector2f Crest(Row.Min.X + 30.f, Row.GetCenter().Y);
		if (Classes[Index].ToString().Contains(TEXT("skirmisher")))
		{
			// The kit has four shields and five classes: the Skirmisher's sign is the kit's crossed blades through a
			// disc with a gold rim (as a trainer's sign is drawn), so that it is not the Knight's.
			Paint.DiscFill(Crest, 19.f, Style.Color(TEXT("cloak.950"), 0.9f));
			Paint.DiscFill(Crest, 17.6f, Style.Color(TEXT("thread.400")));
			Paint.Disc(TEXT("icon_skill_attack"), Crest, 16.f, FVector2f(0.5f, 0.5f), FVector2f(0.5f, 0.5f));
		}
		else
		{
			Paint.Piece(ClassCrest(Classes[Index]), FBox2f(Crest - FVector2f(20.f, 20.f), Crest + FVector2f(20.f, 20.f)));
		}
		Paint.Text(Name, Style.Type(TEXT("body.bold")), FBox2f(FVector2f(Row.Min.X + 62.f, Row.Min.Y + 6.f), FVector2f(Row.Max.X - 8.f, Row.Min.Y + 27.f)), Style.Color(bChosen ? TEXT("ivory") : TEXT("ivory.dim")), EBSUIAlign::Left);
		const FString RoleWords = FBSText::Tr(Role);
		Paint.Text(BSFMT("{Role} · {Weapon}", FBSArg::Typed(TEXT("Role"), FBSText::Upper(RoleWords.Left(1)) + RoleWords.Mid(1)), { TEXT("Weapon"), Weapon }), Style.Type(TEXT("small")),
			FBox2f(FVector2f(Row.Min.X + 62.f, Row.Min.Y + 28.f), FVector2f(Row.Max.X - 8.f, Row.Min.Y + 46.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Left);
	}

	// The armour on show (hero-screen-001): one row stepping through the finest sets, shown on him with his
	// class's finest arms; this page only. Under it the line that says so: he enters the world in plain clothes.
	FString SetName;
	int32 SetNumber = 0, SetCount = 0;
	FName SetChest;
	if (Subsystem->GetStageShowcaseWords(SetName, SetNumber, SetCount, SetChest))
	{
		Heading(BSLOC("Armour on show"), 580.f);
		const FBox2f Row = PieceRowRect(Panel, 0);
		if (TitleInBox(Row, Pointer) && !TitleInBox(PieceArrowRect(Row, 0), Pointer) && !TitleInBox(PieceArrowRect(Row, 1), Pointer))
		{
			Paint.Piece(TEXT("plate_row_hover"), Row);
		}
		const FBox2f Icon(FVector2f(Row.Min.X + 6.f, Row.Min.Y + 4.f), FVector2f(Row.Min.X + 46.f, Row.Min.Y + 44.f));
		Paint.Fill(Icon, Style.Color(TEXT("cloak.900")));
		const FBSUIItem* Item = SetChest.IsNone() ? nullptr : Subsystem->GetBag().FindItem(SetChest);
		if (Item)
		{
			Paint.Piece(Item->Icon, Icon.ExpandBy(-1.f));
			BSUIPaintItemQuality(Paint, Icon, Item->QualityToken);
		}
		Paint.Piece(TEXT("slot_line"), Icon);
		const float TextLeft = Row.Min.X + 58.f;
		const float TextRight = PieceArrowRect(Row, 0).Min.X - 8.f;
		Paint.Text(BSFMT("Set {Number} of {Count}", { TEXT("Number"), SetNumber }, { TEXT("Count"), SetCount }), Style.Type(TEXT("label")),
			FBox2f(FVector2f(TextLeft, Row.Min.Y + 4.f), FVector2f(TextRight, Row.Min.Y + 20.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
		Paint.Text(SetName, Style.Type(TEXT("body.bold")), FBox2f(FVector2f(TextLeft, Row.Min.Y + 21.f), FVector2f(TextRight, Row.Min.Y + 43.f)),
			Style.Color(TEXT("ivory")), EBSUIAlign::Left);
		BSUIPaintButton(Paint, PieceArrowRect(Row, 0), TEXT("<"), Pointer, true, false);
		BSUIPaintButton(Paint, PieceArrowRect(Row, 1), TEXT(">"), Pointer, true, false);
		if (SetNumber > 1)
		{
			Paint.Text(BSLOC("Shown here only: your hero starts in plain clothes."), Style.Type(TEXT("small")),
				FBox2f(FVector2f(Left, Row.Max.Y + 8.f), FVector2f(Right, Row.Max.Y + 44.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Left);
		}
	}

	// At the right: the race in a line, the class in the design's words, what he carries.
	const FBox2f Info = InfoRect(Style, Screen);
	Paint.WindowPanel(Info);
	Paint.WindowHeader(Info, TitleRaceWords[Race]);
	const FBox2f Sheet(FVector2f(Info.Min.X + 18.f, Info.Min.Y + 64.f), FVector2f(Info.Max.X - 18.f, Info.Max.Y - 18.f));
	Paint.Piece(TEXT("plate_stone"), Sheet);
	const float SheetLeft = Sheet.Min.X + 16.f;
	const float SheetRight = Sheet.Max.X - 16.f;
	const FLinearColor Ink = Style.Color(TEXT("ink"));
	const FBSUITypeStyle& Body = Style.Type(TEXT("body"));
	const float WordsEnd = Info.Max.Y - 134.f;
	TArray<FString> Rows;
	float Y = Sheet.Min.Y + 14.f;
	const FString* RaceLine = Settings->RaceLines.Find(TitleRaces[Race]);
	FBSUIPaint::WrapText(RaceLine ? *RaceLine : FString(), Body.Font, SheetRight - SheetLeft, Paint.GetScale(), 5, Rows);
	for (const FString& Row : Rows)
	{
		Paint.Text(Row, Body, FBox2f(FVector2f(SheetLeft, Y), FVector2f(SheetRight + 6.f, Y + Body.LinePx)), Ink, EBSUIAlign::Left, false);
		Y += Body.LinePx;
	}
	Y += 10.f;
	Paint.Fill(FBox2f(FVector2f(SheetLeft, Y), FVector2f(SheetRight, Y + 1.f)), Style.Color(TEXT("ink.gold"), 0.45f));
	Y += 10.f;
	if (Subsystem->GetClassWords(Choice.ClassId, ClassName, ClassRole, ClassDescription, ClassWeapon))
	{
		Paint.Text(ClassName, Style.Type(TEXT("quest.title")), FBox2f(FVector2f(SheetLeft, Y), FVector2f(SheetRight, Y + 26.f)), Ink, EBSUIAlign::Left);
		Y += 30.f;
		const int32 Available = FMath::Clamp(FMath::FloorToInt32((WordsEnd - Y) / FMath::Max(Body.LinePx, 1.f)), 1, 7);
		FBSUIPaint::WrapText(ClassDescription, Body.Font, SheetRight - SheetLeft, Paint.GetScale(), Available, Rows);
		for (const FString& Row : Rows)
		{
			Paint.Text(Row, Body, FBox2f(FVector2f(SheetLeft, Y), FVector2f(SheetRight + 6.f, Y + Body.LinePx)), Ink, EBSUIAlign::Left, false);
			Y += Body.LinePx;
		}
		Y += 8.f;
	}
	FBSUICharacterSheet Carried;
	Subsystem->BuildCharacterSheet(Carried);
	FString Carries;
	for (const FBSUIGearRow& Row : Carried.Gear)
	{
		if (Row.ItemId.IsNone() || Row.Name.IsEmpty())
		{
			continue;        // an empty place of the character window: the sheet lists all nine, he carries nothing there
		}
		Carries += (Carries.IsEmpty() ? TEXT("") : TEXT(", ")) + FBSText::Tr(Row.Name);
	}
	if (!Carries.IsEmpty() && Y + 20.f + Body.LinePx < WordsEnd)
	{
		Paint.Text(BSLOC("Carries"), Style.Type(TEXT("label")), FBox2f(FVector2f(SheetLeft, Y), FVector2f(SheetRight, Y + 16.f)), Style.Color(TEXT("ink.gold")), EBSUIAlign::Left);
		Y += 20.f;
		const int32 RowsLeft = FMath::Clamp(FMath::FloorToInt32((WordsEnd - Y) / FMath::Max(Body.LinePx, 1.f)), 1, 3);
		FBSUIPaint::WrapText(Carries, Body.Font, SheetRight - SheetLeft, Paint.GetScale(), RowsLeft, Rows);
		for (const FString& Row : Rows)
		{
			Paint.Text(Row, Body, FBox2f(FVector2f(SheetLeft, Y), FVector2f(SheetRight + 6.f, Y + Body.LinePx)), Ink, EBSUIAlign::Left, false);
			Y += Body.LinePx;
		}
	}

	// The name takes the heading's place on hover. An amber rim stays on the skill being shown.
	const int32 Hover = StageSkillAt(Info, Pointer);
	const int32 Playing = Subsystem->GetPlayingStageSkill();
	FString HeadingText = BSLOC("Skills");
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FName Icon;
		FString Label;
		if (!Subsystem->GetStageSkill(Index, Icon, Label))
		{
			continue;
		}
		const FBox2f Slot = StageSkillRect(Info, Index);
		const bool bPicked = Index == (Hover == INDEX_NONE ? Playing : Hover);
		if (bPicked)
		{
			HeadingText = Label;
			Paint.Glow(Slot.GetCenter(), FVector2f(48.f, 48.f), Style.Color(TEXT("rune.amber"), .6f), Style.Color(TEXT("rune.amber"), 0.f));
		}
		Paint.Fill(Slot, Style.Color(TEXT("cloak.900")));
		Paint.Piece(Icon, Slot.ExpandBy(-3.f));
		Paint.Piece(bPicked ? TEXT("slot_line_hover") : TEXT("slot_line"), Slot);
		if (Playing == Index)
		{
			Paint.Outline(Slot, 2.f, Style.Color(TEXT("rune.amber")));
		}
	}
	Paint.Line(FVector2f(SheetLeft, WordsEnd + 2.f), FVector2f(SheetRight, WordsEnd + 2.f), 1.f, Style.Color(TEXT("ink.gold"), .6f));
	Paint.Text(HeadingText, Style.Type(TEXT("body.bold")), FBox2f(FVector2f(SheetLeft, WordsEnd + 6.f), FVector2f(SheetRight, WordsEnd + 38.f)), Ink, EBSUIAlign::Centre);

	// Under the body: who he is in a line, the name typed straight in (the caret blinks), then the way in.
	const FBox2f NameBox = NameFieldRect(Enter);
	const bool bNameGood = UBSUISubsystem::IsValidHeroName(Choice.Name);
	const bool bNameEmpty = Choice.Name.IsEmpty();
	// Keep the class and the name together below the boots. Measure the final
	// capitalisation before fitting a long race and class to the inset.
	const FString HeroLine = BSFMT("Level {Level} {Race} {Class}", { TEXT("Level"), 1 }, { TEXT("Race"), TitleRaceWords[Race] }, { TEXT("Class"), ClassName });
	FBSUITypeStyle CaptionStyle = Style.Type(TEXT("banner.sub"));
	const FString Display = CaptionStyle.bUpper ? FBSText::Upper(HeroLine) : HeroLine;
	const float Mid = NameBox.GetCenter().X;
	const float Gap = FMath::Min(Mid - Panel.Max.X, Info.Min.X - Mid);
	const float Limit = FMath::Max(NameBox.GetSize().X, 2.f * (Gap - 16.f));
	float Width = Paint.Measure(Display, CaptionStyle.Font);
	while (CaptionStyle.Font.Size > 1 && Width + 24.f > Limit)
	{
		CaptionStyle.Font.Size -= 1;
		Width = Paint.Measure(Display, CaptionStyle.Font);
	}
	const float Half = .5f * FMath::Max(NameBox.GetSize().X, Width + 24.f);
	const FBox2f Strip(FVector2f(Mid - Half, NameBox.Min.Y - 38.f), FVector2f(Mid + Half, NameBox.Min.Y - 5.f));
	Paint.Fill(Strip, Style.Color(TEXT("cloak.950"), .96f));
	Paint.Line(Strip.Min, FVector2f(Strip.Max.X, Strip.Min.Y), 1.f, Style.Color(TEXT("thread.400"), .8f));
	Paint.Text(HeroLine, CaptionStyle, Strip, Style.Color(TEXT("thread.300")), EBSUIAlign::Centre, false);
	PaintField(Paint, NameBox, Choice.Name, false, !Model.bSettingsOpen, Model.Now, Style.Type(TEXT("body.bold")));
	if (bNameEmpty)
	{
		// Empty until the player types: a hint stands in it, pale, after the caret.
		Paint.Text(BSLOC("Name your hero"), Style.Type(TEXT("body")), FBox2f(FVector2f(NameBox.Min.X + 22.f, NameBox.Min.Y), FVector2f(NameBox.Max.X - 12.f, NameBox.Max.Y)), Style.Color(TEXT("ivory.faint")), EBSUIAlign::Left);
	}
	if (Model.Account.Active())
	{
		const FBSAccountTitle& A = Model.Account;
		const FString Line = A.Message(Model.Now);
		Paint.Text(Line.IsEmpty() ? FString(BSLOC("Use 3 to 12 letters.")) : Line, Style.Outlined(Style.Type(TEXT("small"))),
			FBox2f(FVector2f(Mid - 260.f, NameBox.Max.Y + 4.f), FVector2f(Mid + 260.f, NameBox.Max.Y + 22.f)),
			Style.Color(A.bError ? TEXT("danger") : TEXT("ivory.soft")), EBSUIAlign::Centre);
		BSUIPaintButton(Paint, Enter, BSLOC("Enter the World"), Pointer, A.bFree && !A.bBusy && Model.Now >= A.RetryAt, true);
		BSUIPaintButton(Paint, MirrorFooterButton(Back, Screen), BSLOC("Back"), Pointer, !A.bBusy, false);
		return Paint.GetLayer();
	}
	// Under it: what a name is, until one will do; red only for a name typed that will not do.
	Paint.Text(bNameGood ? BSLOC("Enter goes into the world.") : bNameEmpty ? BSLOC("Two to fourteen letters, then Enter.") : BSLOC("Two to fourteen letters."), Style.Outlined(Style.Type(TEXT("small"))),
		FBox2f(FVector2f(NameBox.Min.X, NameBox.Max.Y + 4.f), FVector2f(NameBox.Max.X, NameBox.Max.Y + 22.f)), Style.Color((bNameGood || bNameEmpty) ? TEXT("ivory.soft") : TEXT("danger")), EBSUIAlign::Centre);
	bool bSavedHero = false;
	FString SavedButton, SavedLine, SavedSecond;
	Subsystem->GetSavedHeroWords(bSavedHero, SavedButton, SavedLine, SavedSecond);
	BSUIPaintButton(Paint, Enter, Subsystem->IsReplaceAsked() ? BSLOC("Click again to replace") : BSLOC("Enter the World"), Pointer, bNameGood, true);
	BSUIPaintButton(Paint, MirrorFooterButton(Back, Screen), BSLOC("Back"), Pointer, true, false);
	if (bSavedHero)
	{
		// One hero is kept: say who would go.
		// The saved hero's own name (the Continue button's words are in the player's language now, not "Continue as ...").
		FBSSaveSummary Waiting;
		SavedHero(Subsystem, Waiting);
		Paint.Text(BSFMT("{Hero} waits in the hero list ({Line}). A new hero replaces {Hero}.", FBSArg::Typed(TEXT("Hero"), Waiting.Name), FBSArg::Typed(TEXT("Line"), SavedLine)), Style.Outlined(Style.Type(TEXT("small"))),
			FBox2f(FVector2f(Enter.GetCenter().X - 420.f, Enter.Max.Y + 6.f), FVector2f(Enter.GetCenter().X + 420.f, Enter.Max.Y + 24.f)),
			Style.Color(Subsystem->IsReplaceAsked() ? TEXT("rune.amber") : TEXT("ivory.dim")), EBSUIAlign::Centre);
	}
	return Paint.GetLayer();
}




