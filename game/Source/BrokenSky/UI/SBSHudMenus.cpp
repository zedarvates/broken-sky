// The character window (C), and the layer that holds the menu (Escape) and the settings.

#include "SBSHud.h"
#include "BSWindowDrag.h"
#include "BSProfessions.h"
#include "BSAudioSubsystem.h"
#include "BSEffectsSubsystem.h"
#include "BSGraphics.h"
#include "BSQuitWindow.h"
#include "BSUINews.h"
#include "BSUISettings.h"
#include "BrokenSky.h"
#include "DevTools/BSDevSubsystem.h"
#include "BSText.h"
#include "Return/BSReturnSubsystem.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Character.h"
#include "InputCoreTypes.h"

namespace
{
	bool MenuInBox(const FBox2f& Rect, const FVector2f& Point)
	{
		return Point.X >= Rect.Min.X && Point.X < Rect.Max.X && Point.Y >= Rect.Min.Y && Point.Y < Rect.Max.Y;
	}

	float MenuEase(float T)
	{
		const float Inverse = 1.f - FMath::Clamp(T, 0.f, 1.f);
		return 1.f - Inverse * Inverse * Inverse;
	}

	/**
	 * A button with its words; a disabled one is dim and answers nothing. The look is the painter's (build 3.1,
	 * FBSUIPaint::Button): dark blue with a thin gold rim, a warm glow under the pointer, darker while the left button
	 * is held on it; the main button gold with dark words.
	 */
	void PaintButton(FBSUIPaint& Paint, const FBox2f& Rect, const FString& Words, const FVector2f& Pointer, bool bEnabled, bool bPrimary = false)
	{
		const bool bHover = bEnabled && MenuInBox(Rect, Pointer);
		const bool bPressed = bHover && FSlateApplication::IsInitialized() && FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
		Paint.Button(Rect, Words, bHover, bPressed, bEnabled, bPrimary);
	}

	// The menu: its buttons from the top down. "Return to the village" (4 Dec 2026, hud-001) stands under "Return to
	// the game"; the original rows keep their click targets. The guide fits just above the footer.
	enum EMenuButton { MenuReturn, MenuVillage, MenuSettings, MenuTitle, MenuQuit, MenuGuide, MenuButtonCount };

	struct FGuideEntry
	{
		const TCHAR* Label;
		const TCHAR* Window;
		int32 AtlasPage;
	};

	const FGuideEntry GuideEntries[] = {
		{ BSLOC("Character"), TEXT("character"), -1 }, { BSLOC("Bag"), TEXT("bag"), -1 },
		{ BSLOC("Skills"), TEXT("skills"), -1 }, { BSLOC("Quest log"), TEXT("log"), -1 },
		{ BSLOC("Map"), TEXT("map"), -1 }, { BSLOC("Settings"), TEXT("settings"), -1 },
		{ BSLOC("Achievements"), TEXT("atlas"), 1 }, { BSLOC("Collections"), nullptr, -1 },
		{ BSLOC("Group finder"), nullptr, -1 }, { BSLOC("Calendar"), nullptr, -1 },
		{ BSLOC("Friends"), nullptr, -1 }, { BSLOC("Raid roster"), nullptr, -1 },
		{ BSLOC("Professions"), TEXT("atlas"), 3 }, { BSLOC("Add-ons"), nullptr, -1 },
	};

	FBox2f GuideRect(const FBox2f& Window, int32 I)
	{
		const float W = (Window.GetSize().X - 72.f) * .5f;
		const FVector2f P = Window.Min + FVector2f(30.f + (W + 12.f) * (I % 2), 68.f + 46.f * (I / 2) + (I >= 6 ? 16.f : 0.f));
		return FBox2f(P, P + FVector2f(W, 39.f));
	}

	FBox2f GuideBack(const FBox2f& Window)
	{
		const FVector2f P(Window.GetCenter().X - 100.f, Window.Max.Y - 62.f);
		return FBox2f(P, P + FVector2f(200.f, 40.f));
	}

	/** The village's row is taller than the others: a small line under its words says why it is dim, or when it is ready. */
	const float MenuVillageExtra = 14.f;

	FBox2f MenuButtonRect(const FBox2f& Window, int32 Index)
	{
		// The sheet: buttons of 300 x 44 (the village's 300 x 58), 10 apart, under the header; 300 wide leaves room for
		// longer words than English's.
		const float Top = Window.Min.Y + 78.f + 54.f * static_cast<float>(Index) + (Index > MenuVillage ? MenuVillageExtra : 0.f);
		const FVector2f Min(Window.GetCenter().X - 150.f, Top);
		return FBox2f(Min, Min + FVector2f(300.f, Index == MenuVillage ? 44.f + MenuVillageExtra : 44.f));
	}

	/** The village's row as the player's hero stands now: may he use it, and the small line (empty for none). */
	bool VillageRowState(const UBSUISubsystem* Subsystem, FString& OutReason)
	{
		OutReason.Reset();
		ACharacter* Hero = Subsystem ? Subsystem->GetHero() : nullptr;
		const UBSReturnSubsystem* Return = UBSReturnSubsystem::Get(Subsystem);
		if (!Hero || !Return)
		{
			return false;
		}
		float Left = 0.f;
		const EBSReturnRefusal Refusal = Return->Evaluate(Hero, &Left);
		OutReason = UBSReturnSubsystem::ReasonText(Refusal, Left);
		return Refusal == EBSReturnRefusal::None;
	}

	// The settings: one row a slider, or a tick box.
	struct FSettingRow
	{
		const TCHAR* Label;
		/** -1 the interface's size; else a class of sound. */
		int32 SoundClass;
		/** 0 a slider; a tick box: of the effects on hits (the vfx lane's switches) 1 the camera's tremble, 2 the hold of a blow; 3 first-time help, 4 painted portraits. */
		int32 Check;
	};
	const FSettingRow SettingRows[] = {
		{ BSLOC("Interface size"), -1, 0 },
		{ BSLOC("Master volume"), static_cast<int32>(EBSAudioClass::Master), 0 },
		{ BSLOC("Music"), static_cast<int32>(EBSAudioClass::Music), 0 },
		{ BSLOC("Ambience"), static_cast<int32>(EBSAudioClass::Ambience), 0 },
		{ BSLOC("Effects"), static_cast<int32>(EBSAudioClass::Effects), 0 },
		{ BSLOC("Interface sounds"), static_cast<int32>(EBSAudioClass::Interface), 0 },
		{ BSLOC("Camera shake"), -1, 1 },
		{ BSLOC("Hit pause"), -1, 2 },
		{ BSLOC("First-time help"), -1, 3 },
		{ BSLOC("Painted portraits"), -1, 4 } };
	const int32 SettingRowCount = UE_ARRAY_COUNT(SettingRows);
	/** The first row under each heading: "Interface", "Sound", "Game". */
	const int32 FirstSoundRow = 1;
	const int32 FirstGameRow = 6;

	/** A row of the settings: 44 high; each heading takes 56 more above its first row. */
	FBox2f SettingRowRect(const FBox2f& Window, int32 Index)
	{
		const float Top = Window.Min.Y + 108.f + 44.f * static_cast<float>(Index) + (Index >= FirstSoundRow ? 56.f : 0.f) + (Index >= FirstGameRow ? 56.f : 0.f);
		return FBox2f(FVector2f(Window.Min.X + 40.f, Top), FVector2f(Window.Max.X - 40.f, Top + 44.f));
	}

	// The language selector shares the Interface heading, above the first slider.
	FBox2f SettingsLanguageRect(const FBox2f& Window)
	{
		const FVector2f Start(Window.Max.X - 340.f, Window.Min.Y + 62.f);
		return FBox2f(Start, Start + FVector2f(300.f, 36.f));
	}

	FBox2f LanguageChoiceRect(const FBox2f& Window, int32 Index)
	{
		const float Width = (Window.GetSize().X - 140.f) * 0.5f;
		const FVector2f Start = Window.Min + FVector2f(60.f + (Index % 2) * (Width + 20.f), 130.f + (Index / 2) * 68.f);
		return FBox2f(Start, Start + FVector2f(Width, 54.f));
	}

	/** A tick box's switch as it stands. */
	bool SettingCheckOn(int32 Check)
	{
		if (Check == 4)
		{
			return UBSUIUserSettings::Get()->bPaintedPortraits;
		}
		return Check == 1 ? UBSEffectsSubsystem::IsCameraShakeOn() : Check == 2 ? UBSEffectsSubsystem::IsHitHoldOn() : UBSUIUserSettings::Get()->bFirstTimeHelp;
	}

	// The character window's worn places: six rows at the left, six at the right, from 208 down. Since the swap of the
	// heroes (armour-swap-light-001) a hero wears armour on the chest, legs and feet too: eleven places have something
	// worn in them, and with five rows a side Legs, Feet and Ring fell off the end. The rows are 39 apart with a slot
	// of 37 (46 and 44 before, from 212), so that six end where five did and the numbers stay where they were.
	const int32 WornPlaces = 12;
	const int32 WornRowsLeft = 6;
	const float WornTop = 208.f;
	const float WornPitch = 39.f;
	const float WornSlot = 37.f;

	/** The slider of a row: 260 wide at the right. */
	FBox2f SettingSliderRect(const FBox2f& Row)
	{
		return FBox2f(FVector2f(Row.Max.X - 260.f, Row.Min.Y), Row.Max);
	}

	FBox2f SettingsBackRect(const FBox2f& Window)
	{
		const FVector2f Max(Window.Max.X - 40.f, Window.Max.Y - 28.f);
		return FBox2f(Max - FVector2f(138.f, 40.f), Max);
	}

	// ---------------------------------------------------------------------------------------------- the settings' tabs
	// Three tabs stand on the header's rule at its left: General (the interface, the sound, the game: the window as it
	// always was, not a pixel moved), Graphics (task server-007, 1 Dec 2026) and Controls (every key, controls-001,
	// 5 Dec 2026: SBSHudControls.cpp).
	enum ESettingsTab { TabGeneral, TabGraphics, TabControls, SettingsTabCount };

	FBox2f SettingsTabRect(const FBox2f& Window, int32 Tab)
	{
		const FVector2f Min(Window.Min.X + 40.f + 116.f * static_cast<float>(Tab), Window.Min.Y + 24.f);
		return FBox2f(Min, Min + FVector2f(112.f, 28.f));
	}

	void PaintSettingsTabs(FBSUIPaint& Paint, FBSUIStyle& Style, const FBox2f& Window, const FVector2f& Pointer, int32 Open)
	{
		const FBSUITypeStyle& TabType = Style.Type(TEXT("button"));
		for (int32 Tab = 0; Tab < SettingsTabCount; ++Tab)
		{
			const FBox2f Rect = SettingsTabRect(Window, Tab);
			const bool bOpen = Tab == Open;
			Paint.Piece(bOpen ? TEXT("tab_selected") : (MenuInBox(Rect, Pointer) ? TEXT("tab_hover") : TEXT("tab_normal")), Rect);
			Paint.Text(Tab == TabGeneral ? BSLOC("General") : Tab == TabGraphics ? BSLOC("Graphics") : BSLOC("Controls"), TabType, FBox2f(FVector2f(Rect.Min.X, Rect.Min.Y + 3.f), Rect.Max),
				Style.Color(bOpen ? FName(TEXT("thread.300")) : FName(TEXT("ivory.dim"))), EBSUIAlign::Centre, false);
		}
	}

	// ---------------------------------------------------------------------------------------------- the graphics tab
	// The preset's four buttons across the top, then two columns of rows: the nine quality groups at the left, the
	// display at the right. A row is a choice stepped through with its two arrows, or a tick box. Everything is
	// UBSGraphicsSubsystem's: a click changes the setting at once, and it is saved.
	enum class EGraphicsKind : uint8 { Group, Window, Resolution, Scale, VSync, Cap };
	struct FGraphicsRow
	{
		EGraphicsKind Kind;
		/** The group's name for the graphics subsystem; none for the display's rows. */
		FName Group;
		/** 0 the left column, 1 the right; and the row's place in it from the top. */
		int32 Column;
		int32 Index;
	};
	typedef TArray<FGraphicsRow, TInlineAllocator<16>> FGraphicsRows;
	const int32 GraphicsFrameCaps[] = { 0, 30, 60, 90, 120, 144 };
	const int32 GraphicsScales[] = { 0, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100 };

	void GraphicsRowList(FGraphicsRows& Out)
	{
		int32 Index = 0;
		for (const FName Group : UBSGraphicsSubsystem::Groups())
		{
			Out.Add({ EGraphicsKind::Group, Group, 0, Index++ });
		}
		Out.Add({ EGraphicsKind::Window, NAME_None, 1, 0 });
		Out.Add({ EGraphicsKind::Resolution, NAME_None, 1, 1 });
		Out.Add({ EGraphicsKind::Scale, NAME_None, 1, 2 });
		Out.Add({ EGraphicsKind::VSync, NAME_None, 1, 3 });
		Out.Add({ EGraphicsKind::Cap, NAME_None, 1, 4 });
	}

	FBox2f GraphicsPresetRowRect(const FBox2f& Window)
	{
		return FBox2f(FVector2f(Window.Min.X + 40.f, Window.Min.Y + 108.f), FVector2f(Window.Max.X - 40.f, Window.Min.Y + 152.f));
	}

	/** The preset's buttons: Low, Medium, High, Epic, 110 wide and 6 apart, after the row's label. */
	FBox2f GraphicsPresetButtonRect(const FBox2f& Window, int32 Level)
	{
		const FVector2f Min(Window.Min.X + 240.f + 116.f * static_cast<float>(Level), Window.Min.Y + 112.f);
		return FBox2f(Min, Min + FVector2f(110.f, 36.f));
	}

	/** A row: 392 wide and 44 high, in its column, under the column's heading. */
	FBox2f GraphicsRowRect(const FBox2f& Window, const FGraphicsRow& Row)
	{
		const float Left = Window.Min.X + (Row.Column == 0 ? 40.f : 468.f);
		const float Top = Window.Min.Y + 208.f + 44.f * static_cast<float>(Row.Index);
		return FBox2f(FVector2f(Left, Top), FVector2f(Left + 392.f, Top + 44.f));
	}

	/** A row's control: 200 wide at the right. The arrows are its two ends, the value's words stand between them. */
	FBox2f GraphicsControlRect(const FBox2f& Row)
	{
		const float Middle = Row.GetCenter().Y;
		return FBox2f(FVector2f(Row.Max.X - 200.f, Middle - 16.f), FVector2f(Row.Max.X, Middle + 16.f));
	}
	FBox2f GraphicsPrevRect(const FBox2f& Control)
	{
		return FBox2f(Control.Min, FVector2f(Control.Min.X + 32.f, Control.Max.Y));
	}
	FBox2f GraphicsNextRect(const FBox2f& Control)
	{
		return FBox2f(FVector2f(Control.Max.X - 32.f, Control.Min.Y), Control.Max);
	}

	/** "Reset graphics", under the display's column. */
	FBox2f GraphicsResetRect(const FBox2f& Window)
	{
		const FVector2f Min(Window.Min.X + 468.f, Window.Min.Y + 564.f);
		return FBox2f(Min, Min + FVector2f(240.f, 40.f));
	}

	FString GraphicsLabel(const FGraphicsRow& Row)
	{
		switch (Row.Kind)
		{
		case EGraphicsKind::Group: return UBSGraphicsSubsystem::GroupName(Row.Group);
		case EGraphicsKind::Window: return BSLOC("Window");
		case EGraphicsKind::Resolution: return BSLOC("Resolution");
		case EGraphicsKind::Scale: return BSLOC("Resolution scale");
		case EGraphicsKind::VSync: return BSLOC("V-sync");
		default: return BSLOC("Frame cap");
		}
	}

	/**
	 * Where a step goes from a value among rising choices: the next choice in that direction, also from a value that
	 * is not one of them (a frame cap of 75 from the settings file goes down to 60 and up to 90). INDEX_NONE at an end.
	 */
	template <typename ValueType, typename LessType>
	int32 GraphicsStepAmong(TConstArrayView<ValueType> Choices, const ValueType& Value, int32 Step, LessType Less)
	{
		if (Step > 0)
		{
			for (int32 Index = 0; Index < Choices.Num(); ++Index)
			{
				if (Less(Value, Choices[Index]))
				{
					return Index;
				}
			}
			return INDEX_NONE;
		}
		for (int32 Index = Choices.Num() - 1; Index >= 0; --Index)
		{
			if (Less(Choices[Index], Value))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	/** A window without borders always has the screen's own size: its size cannot be chosen. */
	bool GraphicsRowEnabled(const UBSGraphicsSubsystem& Graphics, const FGraphicsRow& Row)
	{
		return Row.Kind != EGraphicsKind::Resolution || Graphics.GetWindowMode() != 1;
	}

	FString GraphicsWords(UBSGraphicsSubsystem& Graphics, const FGraphicsRow& Row)
	{
		switch (Row.Kind)
		{
		case EGraphicsKind::Group:
			// (A level over Epic, set by hand in the console or the file, is none of the window's four.)
			return UBSGraphicsSubsystem::LevelName(Graphics.GetGroupRaw(Row.Group));
		case EGraphicsKind::Window:
		{
			const int32 Mode = Graphics.GetWindowMode();
			return Mode == 0 ? BSLOC("Full screen") : Mode == 1 ? BSLOC("Borderless") : BSLOC("Windowed");
		}
		case EGraphicsKind::Resolution:
		{
			const FIntPoint Size = Graphics.GetResolution();
			return FBSText::Raw(FString::Printf(TEXT("%d x %d"), Size.X, Size.Y));
		}
		case EGraphicsKind::Scale:
		{
			const int32 Percent = Graphics.GetResolutionPercent();
			return Percent <= 0 ? FString(BSLOC("Automatic")) : FBSText::Raw(FString::Printf(TEXT("%d%%"), Percent));
		}
		case EGraphicsKind::Cap:
		{
			const int32 Cap = Graphics.GetFrameCap();
			return Cap <= 0 ? FString(BSLOC("Unlimited")) : FBSText::Raw(FString::FromInt(Cap));
		}
		default:
			return FString();
		}
	}

	/**
	 * One step of a row's choice, down (-1) or up (1). True if there is a choice in that direction (and the row can be
	 * changed at all); with bApply it is taken. The arrows, their sound and the click all ask this one function.
	 */
	bool GraphicsStep(UBSGraphicsSubsystem& Graphics, const FGraphicsRow& Row, int32 Step, bool bApply)
	{
		if (!GraphicsRowEnabled(Graphics, Row))
		{
			return false;
		}
		const auto LessInt = [](int32 A, int32 B) { return A < B; };
		switch (Row.Kind)
		{
		case EGraphicsKind::Group:
		{
			// From the level as the engine has it: down from a level over Epic (set by hand) is Epic, not High.
			const int32 Raw = Graphics.GetGroupRaw(Row.Group);
			const int32 Next = Step > 0 ? Raw + 1 : FMath::Min(Raw, 4) - 1;
			if (Next < 0 || Next > 3)
			{
				return false;
			}
			if (bApply)
			{
				Graphics.SetGroup(Row.Group, Next);
			}
			return true;
		}
		case EGraphicsKind::Window:
		{
			const int32 Next = Graphics.GetWindowMode() + Step;
			if (Next < 0 || Next > 2)
			{
				return false;
			}
			if (bApply)
			{
				Graphics.SetWindowMode(Next);
			}
			return true;
		}
		case EGraphicsKind::Resolution:
		{
			// The list has the largest first; a step up goes to the next larger size, by width and then by height, as
			// the list is ordered. A size that is not in it (a window pulled to a size of its own) steps to its neighbours.
			const TArray<FIntPoint>& Sizes = Graphics.GetResolutions();
			const FIntPoint Now = Graphics.GetResolution();
			const auto Less = [](const FIntPoint& A, const FIntPoint& B) { return A.X != B.X ? A.X < B.X : A.Y < B.Y; };
			int32 Next = INDEX_NONE;
			if (Step > 0)
			{
				// The smallest size that is larger than this one: the list is searched from its small end.
				for (int32 Index = Sizes.Num() - 1; Index >= 0 && Next == INDEX_NONE; --Index)
				{
					Next = Less(Now, Sizes[Index]) ? Index : INDEX_NONE;
				}
			}
			else
			{
				// The largest size that is smaller than this one: from its large end.
				for (int32 Index = 0; Index < Sizes.Num() && Next == INDEX_NONE; ++Index)
				{
					Next = Less(Sizes[Index], Now) ? Index : INDEX_NONE;
				}
			}
			if (Next == INDEX_NONE)
			{
				return false;
			}
			if (bApply)
			{
				Graphics.SetResolution(Sizes[Next]);
			}
			return true;
		}
		case EGraphicsKind::Scale:
		{
			const int32 Next = GraphicsStepAmong<int32>(MakeArrayView(GraphicsScales), Graphics.GetResolutionPercent(), Step, LessInt);
			if (Next == INDEX_NONE)
			{
				return false;
			}
			if (bApply)
			{
				Graphics.SetResolutionPercent(GraphicsScales[Next]);
			}
			return true;
		}
		case EGraphicsKind::Cap:
		{
			// (By the cap as the engine has it: from 59.94, written by hand, a step up is 60.)
			const float Exact = Graphics.GetFrameCapExact();
			int32 Next = INDEX_NONE;
			if (Step > 0)
			{
				for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(GraphicsFrameCaps)) && Next == INDEX_NONE; ++Index)
				{
					Next = static_cast<float>(GraphicsFrameCaps[Index]) > Exact + KINDA_SMALL_NUMBER ? Index : INDEX_NONE;
				}
			}
			else
			{
				for (int32 Index = static_cast<int32>(UE_ARRAY_COUNT(GraphicsFrameCaps)) - 1; Index >= 0 && Next == INDEX_NONE; --Index)
				{
					Next = static_cast<float>(GraphicsFrameCaps[Index]) < Exact - KINDA_SMALL_NUMBER ? Index : INDEX_NONE;
				}
			}
			if (Next == INDEX_NONE)
			{
				return false;
			}
			if (bApply)
			{
				Graphics.SetFrameCap(GraphicsFrameCaps[Next]);
			}
			return true;
		}
		default:
			return false;
		}
	}

	/** A click on the graphics tab; true if something there took it. */
	bool GraphicsClick(UBSUISubsystem* Subsystem, UBSGraphicsSubsystem* Graphics, const FBox2f& Window, const FVector2f& Local)
	{
		if (!Graphics)
		{
			return false;
		}
		for (int32 Level = 0; Level < 4; ++Level)
		{
			if (MenuInBox(GraphicsPresetButtonRect(Window, Level), Local))
			{
				Subsystem->PlaySound(TEXT("click"));
				Graphics->SetPreset(Level);
				return true;
			}
		}
		if (MenuInBox(GraphicsResetRect(Window), Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			Graphics->ResetToDefaults();
			return true;
		}
		FGraphicsRows Rows;
		GraphicsRowList(Rows);
		for (const FGraphicsRow& Row : Rows)
		{
			const FBox2f Rect = GraphicsRowRect(Window, Row);
			if (!MenuInBox(Rect, Local))
			{
				continue;
			}
			if (Row.Kind == EGraphicsKind::VSync)
			{
				// A click anywhere on the row turns the tick box over.
				Subsystem->PlaySound(TEXT("click"));
				Graphics->SetVSync(!Graphics->GetVSync());
				return true;
			}
			const FBox2f Control = GraphicsControlRect(Rect);
			const int32 Step = MenuInBox(GraphicsPrevRect(Control), Local) ? -1 : MenuInBox(GraphicsNextRect(Control), Local) ? 1 : 0;
			// An arrow at its end, and a row that cannot be changed, answer nothing: no sound either.
			if (Step != 0 && GraphicsStep(*Graphics, Row, Step, false))
			{
				Subsystem->PlaySound(TEXT("click"));
				GraphicsStep(*Graphics, Row, Step, true);
			}
			return true;
		}
		return false;
	}

	/** An arrow of a choice: a small button with the kit's arrow turned to the side. */
	void PaintGraphicsArrow(FBSUIPaint& Paint, const FBox2f& Rect, bool bNext, const FVector2f& Pointer, bool bEnabled)
	{
		PaintButton(Paint, Rect, FString(), Pointer, bEnabled);
		Paint.PieceRotated(TEXT("arrow_down"), Rect.GetCenter(), FVector2f(12.f, 8.f), bNext ? -90.f : 90.f, FLinearColor(1.f, 1.f, 1.f, bEnabled ? 1.f : 0.3f));
	}

	void PaintGraphics(FBSUIPaint& Paint, FBSUIStyle& Style, const FBox2f& Window, const FVector2f& Pointer, UBSGraphicsSubsystem* Graphics)
	{
		const FBSUITypeStyle& Label = Style.Type(TEXT("label"));
		const FBSUITypeStyle& Body = Style.Type(TEXT("body"));
		const FBSUITypeStyle& Bold = Style.Type(TEXT("body.bold"));
		const FBSUITypeStyle& Small = Style.Type(TEXT("small"));
		// A heading over a row's top, as the General tab's: gold small capitals and a thin rule.
		auto Heading = [&](const FString& Words, float Left, float Right, float RowTop)
		{
			Paint.Text(Words, Label, FBox2f(FVector2f(Left, RowTop - 28.f), FVector2f(Right, RowTop - 12.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
			Paint.Fill(FBox2f(FVector2f(Left, RowTop - 8.f), FVector2f(Right, RowTop - 7.f)), Style.Color(TEXT("thread.400"), 0.26f));
		};
		const FBox2f PresetRow = GraphicsPresetRowRect(Window);
		if (!Graphics)
		{
			Paint.Text(BSLOC("The graphics settings are not there in this run of the game."), Body, PresetRow, Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left);
			return;
		}

		// The preset: four buttons, the one in force gold; "Custom" beside them when the groups differ.
		Heading(BSLOC("Quality"), PresetRow.Min.X, PresetRow.Max.X, PresetRow.Min.Y);
		Paint.Text(BSLOC("Quality preset"), Body, FBox2f(PresetRow.Min, FVector2f(PresetRow.Min.X + 190.f, PresetRow.Max.Y)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
		const int32 Preset = Graphics->GetPreset();
		for (int32 Level = 0; Level < 4; ++Level)
		{
			PaintButton(Paint, GraphicsPresetButtonRect(Window, Level), UBSGraphicsSubsystem::LevelName(Level), Pointer, true, Level == Preset);
		}
		if (Preset < 0)
		{
			const FBox2f Last = GraphicsPresetButtonRect(Window, 3);
			Paint.Text(UBSGraphicsSubsystem::LevelName(INDEX_NONE), Bold, FBox2f(FVector2f(Last.Max.X + 20.f, PresetRow.Min.Y), PresetRow.Max), Style.Color(TEXT("thread.300")), EBSUIAlign::Left);
		}

		FGraphicsRows Rows;
		GraphicsRowList(Rows);
		float DisplayFoot = PresetRow.Max.Y;
		for (const FGraphicsRow& Row : Rows)
		{
			const FBox2f Rect = GraphicsRowRect(Window, Row);
			if (Row.Index == 0)
			{
				Heading(Row.Column == 0 ? BSLOC("Details") : BSLOC("Display"), Rect.Min.X, Rect.Max.X, Rect.Min.Y);
			}
			if (Row.Column == 1)
			{
				DisplayFoot = FMath::Max(DisplayFoot, Rect.Max.Y);
			}
			const bool bEnabled = GraphicsRowEnabled(*Graphics, Row);
			const FBox2f Control = GraphicsControlRect(Rect);
			// The row under the pointer lights up as the General tab's rows do (there too the whole row lights and
			// only its slider answers): a tick box always, a choice while one of its arrows has somewhere to go, and
			// not over an arrow that is at its end.
			const bool bTick = Row.Kind == EGraphicsKind::VSync;
			const bool bDown = !bTick && GraphicsStep(*Graphics, Row, -1, false);
			const bool bUp = !bTick && GraphicsStep(*Graphics, Row, 1, false);
			const bool bOverDeadArrow = (!bDown && MenuInBox(GraphicsPrevRect(Control), Pointer)) || (!bUp && MenuInBox(GraphicsNextRect(Control), Pointer));
			if (MenuInBox(Rect, Pointer) && (bTick || ((bDown || bUp) && !bOverDeadArrow)))
			{
				Paint.Piece(TEXT("plate_row_hover"), FBox2f(Rect.Min - FVector2f(10.f, 0.f), Rect.Max + FVector2f(10.f, 0.f)));
			}
			Paint.Text(GraphicsLabel(Row), Body, FBox2f(Rect.Min, FVector2f(Control.Min.X - 12.f, Rect.Max.Y)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
			if (Row.Kind == EGraphicsKind::VSync)
			{
				// A tick box at the control's left end, and its state in a word, as the General tab's.
				const bool bOn = Graphics->GetVSync();
				const FBox2f Box(FVector2f(Control.Min.X, Control.GetCenter().Y - 12.f), FVector2f(Control.Min.X + 24.f, Control.GetCenter().Y + 12.f));
				Paint.Piece(bOn ? TEXT("checkbox_on") : TEXT("checkbox_off"), Box);
				Paint.Text(bOn ? BSLOC("On") : BSLOC("Off"), Bold, FBox2f(FVector2f(Box.Max.X + 12.f, Rect.Min.Y), FVector2f(Control.Max.X, Rect.Max.Y)), Style.Color(bOn ? TEXT("ivory") : TEXT("ivory.dim")), EBSUIAlign::Left);
				continue;
			}
			PaintGraphicsArrow(Paint, GraphicsPrevRect(Control), false, Pointer, bDown);
			PaintGraphicsArrow(Paint, GraphicsNextRect(Control), true, Pointer, bUp);
			Paint.Text(GraphicsWords(*Graphics, Row), Bold, FBox2f(FVector2f(Control.Min.X + 36.f, Rect.Min.Y), FVector2f(Control.Max.X - 36.f, Rect.Max.Y)),
				Style.Color(bEnabled ? TEXT("ivory") : TEXT("ivory.dim")), EBSUIAlign::Centre);
		}

		// Under the display's rows: what the levels are, and that nothing here waits for a restart.
		const float NoteLeft = Window.Min.X + 468.f;
		const float NoteRight = Window.Max.X - 40.f;
		float NoteY = DisplayFoot + 18.f;
		auto Note = [&](const FString& Words)
		{
			TArray<FString> Lines;
			FBSUIPaint::WrapText(Words, Small.Font, NoteRight - NoteLeft, Paint.GetScale(), 3, Lines);
			for (const FString& Line : Lines)
			{
				Paint.Text(FBSText::Raw(Line), Small, FBox2f(FVector2f(NoteLeft, NoteY), FVector2f(NoteRight, NoteY + Small.LinePx)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Left, false);
				NoteY += Small.LinePx;
			}
			NoteY += 8.f;
		};
		Note(BSLOC("Epic is the game as it was made. A lower level draws less and runs faster."));
		Note(BSLOC("Every change is made at once. Nothing here needs a restart."));
		if (Graphics->GetWindowMode() == 1)
		{
			Note(BSLOC("A borderless window always has the screen's own size."));
		}
		PaintButton(Paint, GraphicsResetRect(Window), BSLOC("Reset graphics"), Pointer, true);
	}
}

// ---------------------------------------------------------------------------------------------- the character window

bool SBSCharacterWindow::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return MenuInBox(FBox2f(FVector2f::ZeroVector, Group.Size), Local);
}

FBox2f SBSCharacterWindow::WornRect(const FBSUIGroup& Group, int32 Index, int32 SideCount)
{
	if (SideCount > 0)
	{
		const bool Right = Index % 2 != 0;
		const int32 Rows = (SideCount + (Right ? 0 : 1)) / 2;
		const float Width = (Group.Size.X - 196.f) * .5f;
		const float Y = WornTop + 112.f + (Index / 2 - (Rows - 1) * .5f) * 55.f;
		const FVector2f Start(Right ? Group.Size.X - 24.f - Width : 24.f, Y - WornSlot * .5f);
		return FBox2f(Start, Start + FVector2f(Width, WornSlot));
	}
	// Two columns under the heading "Worn": six places at the left, six at the right, WornPitch apart.
	const float Column = (Group.Size.X - 56.f) * 0.5f;
	const FVector2f Min(28.f + (Index >= WornRowsLeft ? Column : 0.f), WornTop + WornPitch * static_cast<float>(Index >= WornRowsLeft ? Index - WornRowsLeft : Index));
	return FBox2f(Min, Min + FVector2f(Column - 6.f, WornSlot));
}

int32 SBSCharacterWindow::WornAt(const FBSUIGroup& Group, const FVector2f& Local, int32 SideCount)
{
	for (int32 Index = 0; Index < (SideCount > 0 ? SideCount : WornPlaces); ++Index)
	{
		if (MenuInBox(WornRect(Group, Index, SideCount), Local))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

FReply SBSCharacterWindow::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return FReply::Unhandled();
	}
	const FBSUIGroup& Group = Subsystem->GetStyle().Group(GroupName);
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	if (!IsSolidAt(Group, Local))
	{
		return FReply::Unhandled();
	}
	FBSUICharacterSheet Sheet;
	Subsystem->BuildCharacterSheet(Sheet);
	const int32 Index = WornAt(Group, Local);
	const bool bWorn = Sheet.Gear.IsValidIndex(Index) && !Sheet.Gear[Index].ItemId.IsNone();
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		if (MenuInBox(BSUIWindowCloseButton(FBox2f(FVector2f::ZeroVector, Group.Size)), Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			Subsystem->SetWindowOpen(TEXT("character"), false);
		}
		else if (bWorn)
		{
			// Pick it up: let go over the bag, it is taken off.
			DragFrom = Index;
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
	}
	else if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton && bWorn)
	{
		// A right click takes it off, into the first empty slot of the bag.
		Subsystem->UnequipWorn(Sheet.Gear[Index].WornSlot);
	}
	return FReply::Handled();
}

FReply SBSCharacterWindow::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return DragFrom != INDEX_NONE ? FReply::Handled() : FReply::Unhandled();
}

FReply SBSCharacterWindow::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return FReply::Unhandled();
	}
	if (DragFrom != INDEX_NONE && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const int32 From = DragFrom;
		DragFrom = INDEX_NONE;
		const FName Over = Subsystem->WindowAtAbsolute(FVector2f(MouseEvent.GetScreenSpacePosition()));
		FBSUICharacterSheet Sheet;
		Subsystem->BuildCharacterSheet(Sheet);
		if ((Over == TEXT("bag") || Over == TEXT("bag32")) && Sheet.Gear.IsValidIndex(From))
		{
			Subsystem->UnequipWorn(Sheet.Gear[From].WornSlot);
		}
		return FReply::Handled().ReleaseMouseCapture();
	}
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	return IsSolidAt(Subsystem->GetStyle().Group(GroupName), Local) ? FReply::Handled() : FReply::Unhandled();
}

void SBSCharacterWindow::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	FBSUICharacterSheet Sheet;
	Subsystem->BuildCharacterSheet(Sheet);

	const float Opening = static_cast<float>(Model.Now - Model.CharacterChanged) / 0.16f;
	Paint.Alpha *= FMath::Clamp(Opening, 0.f, 1.f);
	Paint.Origin = FVector2f(0.f, 12.f * (1.f - MenuEase(Opening)));

	PaintSheet(Paint, Group, Pointer, Sheet, Model.Player, Subsystem->GetBag(),
		FString::FromInt(Subsystem->GetBag().GetMoney()), Subsystem, DragFrom);
}

void SBSCharacterWindow::PaintSheet(FBSUIPaint& Paint, const FBSUIGroup& Group, const FVector2f& Pointer,
	const FBSUICharacterSheet& Sheet, const FBSUIUnitState& Player, const FBSUIBag& Bag,
	const FString& Money, const UBSUISubsystem* Subsystem, int32 HeldIndex)
{
	FBSUIStyle& Style = Paint.Style;
	const FBox2f Frame(FVector2f::ZeroVector, Group.Size);
	BSUIPaintWindowFrame(Paint, Frame, BSLOC("Character"), Pointer);
	const float Left = 28.f;
	const float Right = Group.Size.X - 28.f;

	// Who he is: the portrait in its ring, the name, one line of level, race and class, the class's role.
	const FVector2f Face(Left + 38.f, 116.f);
	Paint.DiscFill(Face, 34.f, Style.Color(TEXT("cloak.900")));
	// Never an empty ring (BSUIShownPortrait).
	Paint.DiscPiece(BSUIShownPortrait(Style, Sheet.Portrait), Face, 34.f);
	Paint.Piece(TEXT("ring_portrait_76"), FBox2f(Face - FVector2f(38.f, 38.f), Face + FVector2f(38.f, 38.f)));
	if (Player.Level > 0)
	{
		const FBox2f Badge(Face + FVector2f(9.f, 9.f), Face + FVector2f(43.f, 43.f));
		Paint.Piece(TEXT("badge_level"), Badge);
		Paint.Text(FString::FromInt(Player.Level), Style.Type(TEXT("small.bold")), Badge, Style.Color(TEXT("ivory")), EBSUIAlign::Centre, false);
	}
	const float TextLeft = Left + 92.f;
	Paint.Text(Sheet.Name, Style.Type(TEXT("heading")), FBox2f(FVector2f(TextLeft, 82.f), FVector2f(Right, 108.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
	Paint.Text(Sheet.Line, Style.Type(TEXT("body")), FBox2f(FVector2f(TextLeft, 112.f), FVector2f(Right, 132.f)), Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left);
	Paint.Text(Sheet.Role, Style.Type(TEXT("small")), FBox2f(FVector2f(TextLeft, 134.f), FVector2f(Right, 150.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Left);

	auto Rule = [&](float Y)
	{
		Paint.Fill(FBox2f(FVector2f(Left - 8.f, Y), FVector2f(Right + 8.f, Y + 1.f)), Style.Color(TEXT("thread.400"), 0.26f));
	};
	auto Heading = [&](const TCHAR* Words, float Y)
	{
		Paint.Text(Words, Style.Type(TEXT("label")), FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 16.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
	};

	// What he wears and wields: the places something can be worn in, each a slot with the piece's name and the place's.
	float Y = 172.f;
	Rule(Y);
	Y += 14.f;
	Heading(BSLOC("Worn"), Y);
	const FBSUITypeStyle& PieceType = Style.Type(TEXT("small.bold"));
	const FBSUITypeStyle& PlaceType = Style.Type(TEXT("small"));
	for (int32 Index = 0; Index < Sheet.Gear.Num() && Index < WornPlaces; ++Index)
	{
		const FBSUIGearRow& Row = Sheet.Gear[Index];
		const FBox2f Whole = WornRect(Group, Index, Subsystem ? 0 : Sheet.Gear.Num());
		const FBox2f Slot(Whole.Min, Whole.Min + FVector2f(WornSlot, WornSlot));
		const bool bEmpty = Row.ItemId.IsNone();
		const bool bHover = HeldIndex == INDEX_NONE && MenuInBox(Whole, Pointer);
		const float Held = Index == HeldIndex ? 0.35f : 1.f;
		Paint.Piece(bEmpty ? TEXT("slot_empty") : TEXT("slot_normal"), Slot);
		if (!bEmpty)
		{
			const FBSUIItem* Worn = Bag.FindItem(Row.ItemId);
			Paint.Item(Row.Icon.IsNone() ? FName(TEXT("icon_ui_bag")) : Row.Icon, Slot.ExpandBy(-3.f), Worn ? Worn->QualityToken : NAME_None, true, FLinearColor(1.f, 1.f, 1.f, Held));
			const float Before = Paint.Alpha;
			Paint.Alpha *= Held;
			BSUIPaintItemQuality(Paint, Slot, Worn ? Worn->QualityToken : NAME_None);
			Paint.Alpha = Before;
			Paint.Piece(bHover ? TEXT("slot_line_hover") : TEXT("slot_line"), Slot);
		}
		const float TextLeftX = Slot.Max.X + 8.f;
		if (bEmpty)
		{
			Paint.Text(Row.Slot, PlaceType, FBox2f(FVector2f(TextLeftX, Whole.Min.Y + 9.f), FVector2f(Whole.Max.X, Whole.Min.Y + 27.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Left);
			continue;
		}
		const FBSUIItem* Item = Bag.FindItem(Row.ItemId);
		Paint.Text(Row.Name, PieceType, FBox2f(FVector2f(TextLeftX, Whole.Min.Y + 1.f), FVector2f(Whole.Max.X, Whole.Min.Y + 19.f)), Style.Color(Item ? Item->QualityToken : FName(TEXT("ivory")), Held), EBSUIAlign::Left);
		Paint.Text(Row.Slot, PlaceType, FBox2f(FVector2f(TextLeftX, Whole.Min.Y + 19.f), FVector2f(Whole.Max.X, Whole.Min.Y + 36.f)), Style.Color(TEXT("ivory.dim"), Held), EBSUIAlign::Left);
		if (bHover && Subsystem)
		{
			FBSUITooltip Tip;
			if (Subsystem->BuildItemTooltipById(Row.ItemId, 1, Tip))
			{
				Tip.Key = FName(*FString::Printf(TEXT("worn_%d_%s"), Index, *Row.ItemId.ToString()));
				Tip.Section();
				Tip.Add(BSLOC("Right-click to take off"), TEXT("thread.300"));
				// Beside the window, level with the piece.
				Tip.Side = 2;
				Tip.Anchor = Paint.ToAbsolute(FBox2f(FVector2f(0.f, Whole.Min.Y), FVector2f(Group.Size.X, Whole.Max.Y)));
				Subsystem->OfferTooltip(Tip);
			}
		}
	}

	// Match the player's frame and keep the numbers legible even on an empty bar.
	Y = WornTop + WornPitch * static_cast<float>(WornRowsLeft) + 2.f;
	Rule(Y);
	Y += 14.f;
	Heading(BSLOC("Numbers"), Y);
	Paint.Piece(TEXT("coin_silver"), FBox2f(FVector2f(Right - 21.f, Y - 3.f), FVector2f(Right, Y + 18.f)));
	Paint.Text(Money, Style.Type(TEXT("body.bold")), FBox2f(FVector2f(Left + 145.f, Y - 4.f), FVector2f(Right - 27.f, Y + 19.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Right);
	Y += 24.f;
	for (const TPair<FString, FString>& Number : Sheet.Numbers)
	{
		if (Number.Key == TEXT("Silver"))
		{
			continue;
		}
		Paint.Text(Number.Key, Style.Type(TEXT("body")), FBox2f(FVector2f(Left, Y), FVector2f(Left + 160.f, Y + 22.f)), Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left);
		Paint.Text(Number.Value, Style.Type(TEXT("body.bold")), FBox2f(FVector2f(Left + 160.f, Y), FVector2f(Right, Y + 22.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Right);
		Y += 22.f;
		const bool bHealth = Number.Key == TEXT("Health");
		if (bHealth || Number.Key == TEXT("Experience"))
		{
			const float Share = bHealth ? FMath::Clamp(Player.Health / FMath::Max(Player.MaxHealth, 1.f), 0.f, 1.f) : Sheet.ExperienceShare;
			Paint.Bar(TEXT("bar_track_16"), TEXT("bar_fill_12_tint"), FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 16.f)), Share, Style.Color(bHealth ? TEXT("health") : TEXT("xp")));
			Y += 22.f;
		}
	}

	// The piece being dragged follows the pointer.
	if (Sheet.Gear.IsValidIndex(HeldIndex) && !Sheet.Gear[HeldIndex].ItemId.IsNone())
	{
		const FVector2f Half(20.f, 20.f);
		const FVector2f Before = Paint.Origin;
		Paint.Origin = FVector2f::ZeroVector;
		const FBSUIItem* Dragged = Bag.FindItem(Sheet.Gear[HeldIndex].ItemId);
		Paint.Item(Sheet.Gear[HeldIndex].Icon.IsNone() ? FName(TEXT("icon_ui_bag")) : Sheet.Gear[HeldIndex].Icon, FBox2f(Pointer - Half, Pointer + Half), Dragged ? Dragged->QualityToken : NAME_None, true);
		BSUIPaintItemQuality(Paint, FBox2f(Pointer - Half, Pointer + Half).ExpandBy(3.f), Dragged ? Dragged->QualityToken : NAME_None);
		Paint.Origin = Before;
	}

	// The class in the design's own words, at the foot.
	if (!Sheet.Description.IsEmpty())
	{
		const FBSUITypeStyle Italic = Style.Faced(Style.Type(TEXT("small")), TEXT("text"), 400, true);
		TArray<FString> Rows;
		FBSUIPaint::WrapText(Sheet.Description, Italic.Font, Right - Left, Paint.GetScale(), 3, Rows);
		float RowY = Group.Size.Y - 28.f - Italic.LinePx * static_cast<float>(Rows.Num());
		if (RowY > Y + 6.f)
		{
			Rule(RowY - 12.f);
			for (const FString& Row : Rows)
			{
				Paint.Text(Row, Italic, FBox2f(FVector2f(Left, RowY), FVector2f(Right, RowY + Italic.LinePx)), Style.Color(TEXT("thread.300")), EBSUIAlign::Left, false);
				RowY += Italic.LinePx;
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------- the question before leaving

namespace
{
	struct FQuitState
	{
		bool bAsks = false;
		/** When the window came, or went back to the menu (the machine's own clock: a new world counts from the start). */
		double Changed = 0.0;
		/** Where the click that opened it fell: the second one of a double click there is no answer. */
		FVector2f OpenedAt = FVector2f(-1000.f, -1000.f);
	};
	/** Each interface's own: an editor may have several games. */
	TMap<TObjectKey<UBSUISubsystem>, FQuitState> QuitStates;

	/** Its two buttons at its foot: Yes at the left, No at the right. */
	FBox2f QuitButtonRect(const FBox2f& Window, bool bYes)
	{
		const FVector2f Min(bYes ? Window.Min.X + 30.f : Window.Max.X - 30.f - 180.f, Window.Max.Y - 30.f - 44.f);
		return FBox2f(Min, Min + FVector2f(180.f, 44.f));
	}
}

bool BSQuitWindow::IsOpen(const UBSUISubsystem* UI)
{
	const FQuitState* State = UI ? QuitStates.Find(UI) : nullptr;
	return State && State->bAsks && UI->GetModel().bMenuOpen && !UI->GetModel().bSettingsOpen && !UI->GetModel().bTitle;
}

void BSQuitWindow::Open(UBSUISubsystem* UI, const FVector2f& ClickedAt)
{
	if (UI && UI->GetModel().bMenuOpen && !IsOpen(UI))
	{
		for (auto It = QuitStates.CreateIterator(); It; ++It)
		{
			if (!It.Key().ResolveObjectPtr())
			{
				It.RemoveCurrent();   // (a game that ended while it asked)
			}
		}
		QuitStates.Add(UI, { true, FPlatformTime::Seconds(), ClickedAt });
		UI->PlaySound(TEXT("window_open"));
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the menu asks whether to quit"));
	}
}

bool BSQuitWindow::IsSameClick(const UBSUISubsystem* UI, const FVector2f& ClickedAt)
{
	const FQuitState* State = UI ? QuitStates.Find(UI) : nullptr;
	return State && State->bAsks && FPlatformTime::Seconds() - State->Changed < 0.5 && FVector2f::Distance(State->OpenedAt, ClickedAt) < 8.f;
}

void BSQuitWindow::Close(UBSUISubsystem* UI)
{
	if (IsOpen(UI))
	{
		QuitStates.Add(UI, { false, FPlatformTime::Seconds() });
		UI->PlaySound(TEXT("window_close"));
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the player stays, the menu is there again"));
	}
}

void BSQuitWindow::Forget(const UBSUISubsystem* UI)
{
	QuitStates.Remove(UI);
}

float BSQuitWindow::Shown(const UBSUISubsystem* UI)
{
	const FQuitState* State = UI ? QuitStates.Find(UI) : nullptr;
	return State ? FMath::Clamp(static_cast<float>(FPlatformTime::Seconds() - State->Changed) / 0.16f, 0.f, 1.f) : 1.f;
}

// ---------------------------------------------------------------------------------------------- the menu and the settings

FBox2f SBSPauseLayer::WindowRect(const FGeometry& Geometry) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	const FVector2f Screen(Geometry.GetLocalSize());
	const bool bSettings = Subsystem && Subsystem->GetModel().bSettingsOpen;
	const bool bGuide = Subsystem && !bSettings && GuideOpenedFor == Subsystem->GetModel().MenuChanged;
	const FVector2f Size = BSQuitWindow::IsOpen(Subsystem) ? BSQuitWindow::Size
		: bGuide ? FVector2f(FMath::Min(600.f, Screen.X - 32.f), 510.f)
		: Subsystem ? Subsystem->GetStyle().Group(bSettings ? TEXT("win.settings") : TEXT("win.pause")).Size : FVector2f(360.f, 498.f);
	const FVector2f Min = (Screen - Size) * 0.5f;
	const FBox2f Placed = FBSWindowDrag::Modal(*this, Min, Size, Screen);
	if (bSettings)
	{
		if (const auto Drag = GetMetaData<FBSWindowDrag>())
		{
			Drag->Header(Placed, SettingsTabRect(Placed, SettingsTabCount - 1).Max.X + 6.f);
		}
	}
	return Placed;
}

float SBSPauseLayer::GetSetting(int32 Row) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || Row < 0 || Row >= SettingRowCount)
	{
		return 0.f;
	}
	if (Row == Dragging)
	{
		return DragValue;
	}
	if (SettingRows[Row].Check != 0)
	{
		return SettingCheckOn(SettingRows[Row].Check) ? 1.f : 0.f;
	}
	if (SettingRows[Row].SoundClass < 0)
	{
		const UBSUISettings* Settings = Subsystem->GetSettings();
		return (Subsystem->GetInterfaceScale() - Settings->MinInterfaceScale) / FMath::Max(Settings->MaxInterfaceScale - Settings->MinInterfaceScale, 0.01f);
	}
	const UBSAudioSubsystem* Audio = UBSAudioSubsystem::Get(Subsystem);
	return Audio ? Audio->GetUserVolume(static_cast<EBSAudioClass>(SettingRows[Row].SoundClass)) : 0.f;
}

void SBSPauseLayer::ApplySetting(int32 Row, float Value, bool bFinal)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || Row < 0 || Row >= SettingRowCount)
	{
		return;
	}
	Value = FMath::Clamp(Value, 0.f, 1.f);
	if (SettingRows[Row].Check != 0)
	{
		if (SettingRows[Row].Check == 4)
		{
			UBSUIUserSettings* User = UBSUIUserSettings::Get();
			User->bPaintedPortraits = Value > 0.5f;
			User->SaveConfig();
			return;
		}
		if (SettingRows[Row].Check == 3)
		{
			Subsystem->SetHelpOn(Value > 0.5f);
			return;
		}
		// A tick box: the switch is the vfx lane's, kept in the user's settings at once; the next blow obeys it.
		if (SettingRows[Row].Check == 1)
		{
			UBSEffectsSubsystem::SetCameraShakeOn(Value > 0.5f);
		}
		else
		{
			UBSEffectsSubsystem::SetHitHoldOn(Value > 0.5f);
		}
		UBSEffectsSubsystem::SaveUserSettings();
		return;
	}
	if (SettingRows[Row].SoundClass < 0)
	{
		// The size moves everything, the slider too: it changes when the button is let go, in steps of five percent.
		if (bFinal)
		{
			const UBSUISettings* Settings = Subsystem->GetSettings();
			const float Scale = FMath::Lerp(Settings->MinInterfaceScale, Settings->MaxInterfaceScale, Value);
			Subsystem->SetInterfaceScale(FMath::RoundToFloat(Scale * 20.f) / 20.f);
		}
		return;
	}
	if (UBSAudioSubsystem* Audio = UBSAudioSubsystem::Get(Subsystem))
	{
		// Sound follows the hand; it is written down when the button is let go.
		Audio->SetUserVolume(static_cast<EBSAudioClass>(SettingRows[Row].SoundClass), FMath::RoundToFloat(Value * 20.f) / 20.f);
		if (bFinal)
		{
			Audio->SaveUserVolumes();
		}
	}
}

FReply SBSPauseLayer::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (Subsystem && Subsystem->GetModel().bSettingsOpen && Subsystem->GetModel().SettingsTab == TabControls && MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		// The Controls tab: a right click on a key's button empties it.
		return ControlsMouseDown(WindowRect(MyGeometry), FVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition())), EKeys::RightMouseButton);
	}
	if (!Subsystem || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Handled();
	}
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	const FBox2f Window = WindowRect(MyGeometry);
	const bool bSettings = Subsystem->GetModel().bSettingsOpen;
	if (BSQuitWindow::IsOpen(Subsystem))
	{
		if (BSQuitWindow::IsSameClick(Subsystem, FVector2f(MouseEvent.GetScreenSpacePosition())))
		{
			return FReply::Handled();
		}
		if (MenuInBox(QuitButtonRect(Window, true), Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			Subsystem->QuitGame();
		}
		else if (MenuInBox(QuitButtonRect(Window, false), Local) || MenuInBox(BSUIWindowCloseButton(Window), Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			BSQuitWindow::Close(Subsystem);
		}
		return FReply::Handled();
	}
	if (!bSettings && GuideOpenedFor == Subsystem->GetModel().MenuChanged)
	{
		if (MenuInBox(GuideBack(Window), Local) || MenuInBox(BSUIWindowCloseButton(Window), Local))
		{
			GuideOpenedFor = -1.;
			Subsystem->PlaySound(TEXT("click"));
		}
		for (int32 I = 0; I < UE_ARRAY_COUNT(GuideEntries); ++I)
		{
			if (!MenuInBox(GuideRect(Window, I), Local)) continue;
			const bool bAddon = GuideEntries[I].Window == nullptr && FCString::Strcmp(GuideEntries[I].Label, TEXT("Add-ons")) == 0;
			if (!GuideEntries[I].Window && !(bAddon && UBSDevSubsystem::IsPanelAllowed())) continue;
			GuideOpenedFor = -1.;
			Subsystem->SetWindowOpen(TEXT("menu"), false);
			if (bAddon)
			{
				if (UBSDevSubsystem* Dev = UBSDevSubsystem::Get(Subsystem))
				{
					Dev->SetPanelOpen(true, TEXT("the adventure guide"));
				}
			}
			else if (FCString::Strcmp(GuideEntries[I].Window, TEXT("atlas")) == 0)
			{
				if (GuideEntries[I].AtlasPage != 3 || !BSProfessions::Open(Subsystem->GetWorld()))
					Subsystem->OpenAtlas(GuideEntries[I].AtlasPage);
			}
			else
			{
				Subsystem->SetWindowOpen(FName(GuideEntries[I].Window), true);
			}
			break;
		}
		return FReply::Handled();
	}
	if (MenuInBox(BSUIWindowCloseButton(Window), Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->SetWindowOpen(bSettings ? TEXT("settings") : TEXT("menu"), false);
		return FReply::Handled();
	}
	if (bSettings)
	{
		const FBSUIModel& Model = Subsystem->GetModel();
		const bool bLanguages = Model.SettingsTab == TabGeneral && LanguagesOpenedFor == Model.MenuChanged;
		if (MenuInBox(SettingsBackRect(Window), Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			if (bLanguages) LanguagesOpenedFor = -1.;
			else Subsystem->SetWindowOpen(TEXT("settings"), false);
			return FReply::Handled();
		}
		for (int32 Tab = 0; Tab < SettingsTabCount; ++Tab)
		{
			if (MenuInBox(SettingsTabRect(Window, Tab), Local))
			{
				Subsystem->PlaySound(TEXT("click"));
				LanguagesOpenedFor = -1.;
				Subsystem->SetSettingsTab(Tab);
				ResetAsked = -1000.0;
				return FReply::Handled();
			}
		}
		if (Subsystem->GetModel().SettingsTab == TabGraphics)
		{
			GraphicsClick(Subsystem, UBSGraphicsSubsystem::Get(Subsystem), Window, Local);
			return FReply::Handled();
		}
		if (Subsystem->GetModel().SettingsTab == TabControls)
		{
			return ControlsMouseDown(Window, Local, EKeys::LeftMouseButton);
		}
		if (bLanguages)
		{
			const TArray<FString>& Cultures = FBSText::Languages();
			for (int32 I = 0; I < Cultures.Num(); ++I)
			{
				if (!MenuInBox(LanguageChoiceRect(Window, I), Local)) continue;
				const bool bChanged = FBSText::SetLanguage(Cultures[I]);
				Subsystem->PlaySound(bChanged ? TEXT("click") : TEXT("error"));
				if (bChanged) LanguagesOpenedFor = -1.;
				break;
			}
			return FReply::Handled();
		}
		if (MenuInBox(SettingsLanguageRect(Window), Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			LanguagesOpenedFor = Model.MenuChanged;
			return FReply::Handled();
		}
		for (int32 Row = 0; Row < SettingRowCount; ++Row)
		{
			const FBox2f Slider = SettingSliderRect(SettingRowRect(Window, Row));
			if (SettingRows[Row].Check != 0)
			{
				// A click anywhere on the row turns the tick box over.
				if (MenuInBox(SettingRowRect(Window, Row), Local))
				{
					Subsystem->PlaySound(TEXT("click"));
					ApplySetting(Row, SettingCheckOn(SettingRows[Row].Check) ? 0.f : 1.f, true);
					return FReply::Handled();
				}
				continue;
			}
			if (MenuInBox(Slider.ExpandBy(FVector2f(10.f, 0.f)), Local))
			{
				Dragging = Row;
				DragValue = FMath::Clamp((Local.X - Slider.Min.X - 9.f) / FMath::Max(Slider.GetSize().X - 18.f, 1.f), 0.f, 1.f);
				ApplySetting(Row, DragValue, false);
				return FReply::Handled().CaptureMouse(SharedThis(this));
			}
		}
		return FReply::Handled();
	}
	for (int32 Index = 0; Index < MenuButtonCount; ++Index)
	{
		if (!MenuInBox(MenuButtonRect(Window, Index), Local))
		{
			continue;
		}
		// A dim row answers nothing but the sound of a refusal (its small line already says why).
		FString Reason;
		if (Index == MenuVillage && !VillageRowState(Subsystem, Reason))
		{
			Subsystem->PlaySound(TEXT("error"));
			break;
		}
		Subsystem->PlaySound(TEXT("click"));
		switch (Index)
		{
		case MenuGuide:
			GuideOpenedFor = Subsystem->GetModel().MenuChanged;
			break;
		case MenuReturn:
			Subsystem->SetWindowOpen(TEXT("menu"), false);
			break;
		case MenuVillage:
			// The menu closes and the wait begins (on a joined client the server decides; UBSReturnSubsystem).
			Subsystem->SetWindowOpen(TEXT("menu"), false);
			if (UBSReturnSubsystem* Return = UBSReturnSubsystem::Get(Subsystem))
			{
				Return->AskReturn(Subsystem->GetHero());
			}
			break;
		case MenuSettings:
			Subsystem->SetWindowOpen(TEXT("settings"), true);
			break;
		case MenuTitle:
			// Back to the title: the hero is saved first (ShowTitle does it).
			Subsystem->SetWindowOpen(TEXT("menu"), false);
			Subsystem->ShowTitle(true);
			break;
		case MenuQuit:
			// Once is a slip of the hand: the menu goes away and a window of its own asks.
			BSQuitWindow::Open(Subsystem, FVector2f(MouseEvent.GetScreenSpacePosition()));
			break;
		default:
			break;
		}
		break;
	}
	return FReply::Handled();
}

FReply SBSPauseLayer::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bDragSpeed)
	{
		ControlsMouseMove(WindowRect(MyGeometry), FVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition())));
		return FReply::Handled();
	}
	if (Dragging != INDEX_NONE)
	{
		const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
		const FBox2f Slider = SettingSliderRect(SettingRowRect(WindowRect(MyGeometry), Dragging));
		DragValue = FMath::Clamp((Local.X - Slider.Min.X - 9.f) / FMath::Max(Slider.GetSize().X - 18.f, 1.f), 0.f, 1.f);
		ApplySetting(Dragging, DragValue, false);
	}
	return FReply::Handled();
}

FReply SBSPauseLayer::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// The wheel scrolls the Controls tab's list; anywhere else on the menu it does nothing (it never zooms the camera
	// behind the window).
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (Subsystem && Subsystem->GetModel().bSettingsOpen && Subsystem->GetModel().SettingsTab == TabControls)
	{
		ControlsWheel(MouseEvent.GetWheelDelta());
	}
	return FReply::Handled();
}

FReply SBSPauseLayer::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bDragSpeed && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		ControlsMouseUp(WindowRect(MyGeometry), FVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition())));
		return FReply::Handled().ReleaseMouseCapture();
	}
	if (Dragging != INDEX_NONE && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const int32 Row = Dragging;
		const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
		const FBox2f Slider = SettingSliderRect(SettingRowRect(WindowRect(MyGeometry), Row));
		DragValue = FMath::Clamp((Local.X - Slider.Min.X - 9.f) / FMath::Max(Slider.GetSize().X - 18.f, 1.f), 0.f, 1.f);
		Dragging = INDEX_NONE;
		ApplySetting(Row, DragValue, true);
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Handled();
}

int32 SBSPauseLayer::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !Subsystem->GetStyle().IsLoaded())
	{
		return LayerId;
	}
	FBSUIStyle& Style = Subsystem->GetStyle();
	const FBSUIModel& Model = Subsystem->GetModel();
	FBSUIPaint Paint(Style, AllottedGeometry, OutDrawElements, LayerId + 1, InWidgetStyle.GetColorAndOpacityTint().A);
	const FVector2f Pointer(GetTickSpaceGeometry().AbsoluteToLocal(Subsystem->GetPointerAbsolute()));
	const FVector2f Screen(AllottedGeometry.GetLocalSize());

	const float Opening = static_cast<float>(Model.Now - Model.MenuChanged) / 0.16f;
	Paint.Alpha *= FMath::Clamp(Opening, 0.f, 1.f);
	Paint.Fill(FBox2f(FVector2f::ZeroVector, Screen), Style.Color(TEXT("cloak.950"), Style.Opacity(TEXT("scrim.modal"), 0.45f)));
	const FBox2f Window = WindowRect(AllottedGeometry);

	if (!Model.bSettingsOpen)
	{
		Paint.Alpha *= BSQuitWindow::Shown(Subsystem);
	}
	if (BSQuitWindow::IsOpen(Subsystem))
	{
		BSUIPaintWindowFrame(Paint, Window, BSLOC("Quit the game"), Pointer);
		Paint.Text(BSLOC("Really quit the game?"), Style.Type(TEXT("body.bold")),
			FBox2f(FVector2f(Window.Min.X + 24.f, Window.Min.Y + 78.f), FVector2f(Window.Max.X - 24.f, Window.Min.Y + 110.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Centre);
		PaintButton(Paint, QuitButtonRect(Window, true), BSLOC("Yes"), Pointer, true);
		PaintButton(Paint, QuitButtonRect(Window, false), BSLOC("No"), Pointer, true, true);
		return Paint.GetLayer();
	}
	if (!Model.bSettingsOpen)
	{
		if (GuideOpenedFor == Model.MenuChanged)
		{
			BSUIPaintWindowFrame(Paint, Window, BSLOC("Adventure guide"), Pointer);
			for (int32 I = 0; I < UE_ARRAY_COUNT(GuideEntries); ++I)
			{
				const bool bAddon = GuideEntries[I].Window == nullptr && FCString::Strcmp(GuideEntries[I].Label, TEXT("Add-ons")) == 0;
				const bool bEnabled = GuideEntries[I].Window != nullptr || (bAddon && UBSDevSubsystem::IsPanelAllowed());
				PaintButton(Paint, GuideRect(Window, I), GuideEntries[I].Label, Pointer, bEnabled);
			}
			Paint.Text(BSLOC("Grey buttons are unavailable."), Style.Type(TEXT("small")),
				FBox2f(Window.Min + FVector2f(24.f, 411.f), Window.Max - FVector2f(24.f, 73.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Centre);
			PaintButton(Paint, GuideBack(Window), BSLOC("Back"), Pointer, true, true);
			return Paint.GetLayer();
		}
		BSUIPaintWindowFrame(Paint, Window, BSLOC("Menu"), Pointer);
		PaintButton(Paint, MenuButtonRect(Window, MenuGuide), BSLOC("Adventure guide"), Pointer, true);
		PaintButton(Paint, MenuButtonRect(Window, MenuReturn), BSLOC("Return to the game"), Pointer, true, true);
		{
			// The way back to the village: dim while he may not use it, with a small line under its words that says why
			// ("Not during a fight") or when it is ready ("Ready in 2 min 10 s").
			FString Reason;
			const bool bEnabled = VillageRowState(Subsystem, Reason);
			const FBox2f Rect = MenuButtonRect(Window, MenuVillage);
			if (Reason.IsEmpty())
			{
				PaintButton(Paint, Rect, BSLOC("Return to the village"), Pointer, bEnabled);
			}
			else
			{
				PaintButton(Paint, Rect, FString(), Pointer, bEnabled);
				const bool bHover = bEnabled && MenuInBox(Rect, Pointer);
				const FLinearColor Words = !bEnabled ? Style.Color(TEXT("ivory.faint"), 0.75f) : bHover ? Style.Color(TEXT("thread.200")) : Style.Color(TEXT("thread.300"));
				Paint.Text(BSLOC("Return to the village"), Style.Type(TEXT("button")), FBox2f(FVector2f(Rect.Min.X + 10.f, Rect.Min.Y + 7.f), FVector2f(Rect.Max.X - 10.f, Rect.Min.Y + 31.f)),
					Words, EBSUIAlign::Centre);
				Paint.Text(Reason, Style.Type(TEXT("small")), FBox2f(FVector2f(Rect.Min.X + 10.f, Rect.Min.Y + 31.f), FVector2f(Rect.Max.X - 10.f, Rect.Max.Y - 6.f)),
					Style.Color(TEXT("ivory.soft")), EBSUIAlign::Centre);
			}
		}
		PaintButton(Paint, MenuButtonRect(Window, MenuSettings), BSLOC("Settings"), Pointer, true);
		PaintButton(Paint, MenuButtonRect(Window, MenuTitle), BSLOC("Title screen"), Pointer, true);
		PaintButton(Paint, MenuButtonRect(Window, MenuQuit), BSLOC("Quit the game"), Pointer, true);
		// The expansion's small mark (UBSUISettings::LogoChoice, D043), gold on the menu's own cloth between the last
		// button and the line at its foot. Over the window, on the scrim, the world's name plates and speech bubbles
		// showed through it (22 Nov 2026, the comb); with no room inside (a smaller window) it stands over the window.
		// The first of the marks that can be drawn now (the chosen, the other); none drawn is no mark, never an empty box.
		const UBSUISettings* Config = UBSUISettings::Get();
		// Fitted to the room's height as well as its width (the reviewer's read of 22 Nov 2026): with a little less
		// room than its height it is drawn smaller, its shape kept (down to six tenths); with less, over the window
		// only if it stands whole inside the picture there; else no mark.
		FName Mark = Style.FirstDrawable(Config->GetLogoOrder(true));
		if (!Mark.IsNone())
		{
			const FVector2f Size = Style.Piece(Mark).Size;
			float Width = FMath::Min(Config->MenuMarkWidth, Window.GetSize().X - 80.f);
			float Height = Width * Size.Y / FMath::Max(Size.X, 1.f);
			const float Above = MenuButtonRect(Window, MenuGuide).Max.Y;
			const float Below = Window.Max.Y - 50.f;
			const float Room = Below - Above - 2.f * Config->MenuMarkGap;
			float CentreY = (Above + Below) * 0.5f;
			if (Room < Height)
			{
				if (Room >= Height * 0.6f)
				{
					Width *= Room / Height;
					Height = Room;
				}
				else if (Window.Min.Y - Config->MenuMarkGap - Height >= 8.f)
				{
					CentreY = Window.Min.Y - Config->MenuMarkGap - Height * 0.5f;
				}
				else
				{
					Mark = NAME_None;
				}
			}
			if (!Mark.IsNone())
			{
				const FVector2f Centre(Window.GetCenter().X, CentreY);
				Paint.Piece(Mark, FBox2f(Centre - FVector2f(Width, Height) * 0.5f, Centre + FVector2f(Width, Height) * 0.5f), Config->MarkTint);
			}
		}
		Subsystem->NoteDrawn(TEXT("menu_mark"), Mark);
		Paint.Text(BSLOC("The world goes on while the menu is open."), Style.Type(TEXT("small")),
			FBox2f(FVector2f(Window.Min.X + 20.f, Window.Max.Y - 50.f), FVector2f(Window.Max.X - 20.f, Window.Max.Y - 32.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Centre);
		return Paint.GetLayer();
	}

	// The title keeps clear of the tabs at the header's left (lang-002: a long title, as in Portuguese, ran into them).
	BSUIPaintWindowFrame(Paint, Window, BSLOC("Settings"), Pointer, SettingsTabRect(Window, SettingsTabCount - 1).Max.X + 6.f);
	PaintSettingsTabs(Paint, Style, Window, Pointer, Model.SettingsTab);
	if (Model.SettingsTab == TabGraphics)
	{
		PaintGraphics(Paint, Style, Window, Pointer, UBSGraphicsSubsystem::Get(Subsystem));
		Paint.Text(BSLOC("Everything here is kept for the next time you play."), Style.Type(TEXT("small")),
			FBox2f(FVector2f(Window.Min.X + 40.f, Window.Max.Y - 62.f), FVector2f(Window.Min.X + 440.f, Window.Max.Y - 34.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Left);
		PaintButton(Paint, SettingsBackRect(Window), BSLOC("Back"), Pointer, true);
		return Paint.GetLayer();
	}
	if (Model.SettingsTab == TabControls)
	{
		PaintControls(Paint, Style, Window, Pointer);
		PaintButton(Paint, SettingsBackRect(Window), BSLOC("Back"), Pointer, true);
		return Paint.GetLayer();
	}
	const FString Culture = FBSText::GetLanguage();
	const FString Language = BSFMT("Language: {Language}", FBSArg::Typed(TEXT("Language"), FBSText::LanguageName(Culture)));
	if (LanguagesOpenedFor == Model.MenuChanged)
	{
		Paint.Text(Language, Style.Type(TEXT("body.bold")),
			FBox2f(Window.Min + FVector2f(40.f, 70.f), Window.Min + FVector2f(Window.GetSize().X - 40.f, 112.f)),
			Style.Color(TEXT("thread.300")), EBSUIAlign::Centre);
		const TArray<FString>& Cultures = FBSText::Languages();
		for (int32 I = 0; I < Cultures.Num(); ++I)
		{
			PaintButton(Paint, LanguageChoiceRect(Window, I), FBSText::Raw(FBSText::LanguageName(Cultures[I])), Pointer, true, Cultures[I] == Culture);
		}
		PaintButton(Paint, SettingsBackRect(Window), BSLOC("Back"), Pointer, true);
		return Paint.GetLayer();
	}
	PaintButton(Paint, SettingsLanguageRect(Window), Language, Pointer, true);
	const FBSUITypeStyle& Label = Style.Type(TEXT("label"));
	for (int32 Row = 0; Row < SettingRowCount; ++Row)
	{
		const FBox2f Rect = SettingRowRect(Window, Row);
		if (Row == 0 || Row == FirstSoundRow || Row == FirstGameRow)
		{
			// The three headings: the interface's own row, the sound's, the game's.
			Paint.Text(Row == 0 ? BSLOC("Interface") : Row == FirstSoundRow ? BSLOC("Sound") : BSLOC("Game"), Label, FBox2f(FVector2f(Rect.Min.X, Rect.Min.Y - 28.f), FVector2f(Rect.Max.X, Rect.Min.Y - 12.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
			Paint.Fill(FBox2f(FVector2f(Rect.Min.X, Rect.Min.Y - 8.f), FVector2f(Rect.Max.X, Rect.Min.Y - 7.f)), Style.Color(TEXT("thread.400"), 0.26f));
		}
		const FBox2f Slider = SettingSliderRect(Rect);
		const bool bHover = Dragging == Row || (Dragging == INDEX_NONE && MenuInBox(Rect, Pointer));
		if (bHover)
		{
			Paint.Piece(TEXT("plate_row_hover"), FBox2f(Rect.Min - FVector2f(10.f, 0.f), Rect.Max + FVector2f(10.f, 0.f)));
		}
		Paint.Text(SettingRows[Row].Label, Style.Type(TEXT("body")), FBox2f(Rect.Min, FVector2f(Slider.Min.X - 90.f, Rect.Max.Y)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
		if (SettingRows[Row].Check != 0)
		{
			// A tick box at the slider's left end, and its state in a word.
			const bool bOn = SettingCheckOn(SettingRows[Row].Check);
			const FBox2f Box(FVector2f(Slider.Min.X, Slider.GetCenter().Y - 12.f), FVector2f(Slider.Min.X + 24.f, Slider.GetCenter().Y + 12.f));
			Paint.Piece(bOn ? TEXT("checkbox_on") : TEXT("checkbox_off"), Box);
			Paint.Text(bOn ? BSLOC("On") : BSLOC("Off"), Style.Type(TEXT("body.bold")), FBox2f(FVector2f(Box.Max.X + 12.f, Rect.Min.Y), FVector2f(Slider.Max.X, Rect.Max.Y)), Style.Color(bOn ? TEXT("ivory") : TEXT("ivory.dim")), EBSUIAlign::Left);
			continue;
		}
		const float Value = FMath::Clamp(GetSetting(Row), 0.f, 1.f);
		FString Number;
		if (SettingRows[Row].SoundClass < 0)
		{
			const UBSUISettings* Settings = Subsystem->GetSettings();
			const float Scale = FMath::RoundToFloat(FMath::Lerp(Settings->MinInterfaceScale, Settings->MaxInterfaceScale, Value) * 20.f) / 20.f;
			Number = FString::Printf(TEXT("%d%%"), FMath::RoundToInt32(Scale * 100.f));
		}
		else
		{
			Number = FString::Printf(TEXT("%d%%"), FMath::RoundToInt32(Value * 20.f) * 5);
		}
		Paint.Text(Number, Style.Type(TEXT("body.bold")), FBox2f(FVector2f(Slider.Min.X - 80.f, Rect.Min.Y), FVector2f(Slider.Min.X - 16.f, Rect.Max.Y)), Style.Color(TEXT("ivory.dim")), EBSUIAlign::Right);
		// The track, what is filled of it, the thumb.
		const float Middle = Slider.GetCenter().Y;
		const FBox2f Track(FVector2f(Slider.Min.X, Middle - 3.f), FVector2f(Slider.Max.X, Middle + 3.f));
		const float ThumbX = Slider.Min.X + 9.f + (Slider.GetSize().X - 18.f) * Value;
		Paint.Piece(TEXT("slider_track"), Track);
		Paint.Piece(TEXT("slider_fill_tint"), FBox2f(FVector2f(Track.Min.X + 1.f, Track.Min.Y + 1.f), FVector2f(ThumbX, Track.Max.Y - 1.f)), Style.Color(TEXT("thread.400")));
		Paint.Piece(TEXT("slider_thumb"), FBox2f(FVector2f(ThumbX - 9.f, Middle - 12.f), FVector2f(ThumbX + 9.f, Middle + 12.f)));
	}
	Paint.Text(BSLOC("The size changes when you let the slider go. Everything here is kept for the next time you play."), Style.Type(TEXT("small")),
		FBox2f(FVector2f(Window.Min.X + 40.f, Window.Max.Y - 62.f), FVector2f(SettingsBackRect(Window).Min.X - 20.f, Window.Max.Y - 34.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Left);
	PaintButton(Paint, SettingsBackRect(Window), BSLOC("Back"), Pointer, true);
	return Paint.GetLayer();
}

// ---------------------------------------------------------------------------------------------- shared by every window

void BSUIPaintButton(FBSUIPaint& Paint, const FBox2f& Rect, const FString& Words, const FVector2f& Pointer, bool bEnabled, bool bPrimary)
{
	PaintButton(Paint, Rect, Words, Pointer, bEnabled, bPrimary);
}
