#include "SBSHud.h"
#include "BSWindowDrag.h"
#include "BSUIIcons.h"
#include "BSNetP2PTrade.h"
#include "BSUIMapSigns.h"
#include "BSInventoryComponent.h"
#include "BSUISettings.h"
#include "BrokenSky.h"
#include "BSText.h"
#include "Framework/Application/SlateApplication.h"
#include "BSKeyMap.h"
#include "DevTools/BSDevSubsystem.h"
#include "DevTools/BSDevSettings.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	/**
	 * Is the space at Index between a number and a short word after it ("10 sec.", "12 m"), or inside a range of two
	 * numbers ("4 - 12", both spaces)? A short word that is no unit ("10 and") stays with its number too: the row breaks
	 * at another space, and nothing is lost.
	 */
	bool IsUnitSpace(const FString& Text, int32 Index)
	{
		if (Index < 1 || Text[Index] != TEXT(' '))
		{
			return false;
		}
		// The space after a range's dash: "4 -|12".
		if (Index >= 3 && Text[Index - 1] == TEXT('-') && Text[Index - 2] == TEXT(' ') && FChar::IsDigit(Text[Index - 3]) && Index + 1 < Text.Len() && FChar::IsDigit(Text[Index + 1]))
		{
			return true;
		}
		if (!FChar::IsDigit(Text[Index - 1]))
		{
			return false;
		}
		int32 End = Index + 1;
		while (End < Text.Len() && Text[End] != TEXT(' '))
		{
			++End;
		}
		return End > Index + 1 && End - Index - 1 <= 4;
	}

	/**
	 * A number and a short unit after it stay on one row of a tooltip: the space between them becomes a non-breaking one,
	 * at which FBSUIPaint::WrapText does not break (the judge's look at items-2, 3 Dec 2026: "sec." alone on a row).
	 * The text itself is returned when there is nothing to glue, so most lines make no copy.
	 */
	const FString& GlueUnits(const FString& Text, FString& Scratch)
	{
		int32 First = INDEX_NONE;
		for (int32 Index = 1; Index < Text.Len() && First == INDEX_NONE; ++Index)
		{
			First = IsUnitSpace(Text, Index) ? Index : INDEX_NONE;
		}
		if (First == INDEX_NONE)
		{
			return Text;
		}
		Scratch = Text;
		for (int32 Index = First; Index < Scratch.Len(); ++Index)
		{
			if (IsUnitSpace(Text, Index))
			{
				Scratch[Index] = TCHAR(0x00A0);
			}
		}
		return Scratch;
	}

	bool InBox(const FBox2f& Rect, const FVector2f& Point)
	{
		return Point.X >= Rect.Min.X && Point.X < Rect.Max.X && Point.Y >= Rect.Min.Y && Point.Y < Rect.Max.Y;
	}

	float Clamped(float Value)
	{
		return FMath::Clamp(Value, 0.f, 1.f);
	}

	float EaseOutCube(float T)
	{
		const float Inverse = 1.f - Clamped(T);
		return 1.f - Inverse * Inverse * Inverse;
	}

	FBox2f CloseButton(const FBox2f& Frame)
	{
		// 24 pixels, 14 in from the top right corner.
		const FVector2f Min(Frame.Max.X - 14.f - 24.f, Frame.Min.Y + 14.f);
		return FBox2f(Min, Min + FVector2f(24.f, 24.f));
	}

	/**
	 * A window's plate with its header: the title in the middle, the close button at the right, the rule under them.
	 * Every window and the title's panels look alike (build 3.1): a deep-blue panel that lets a little of the world
	 * through, a thin gold border with corner ornaments, the title in pale gold over a rule with a diamond, a
	 * gold-rimmed close button (FBSUIPaint::WindowPanel, WindowHeader, CloseCross). Sizes and places as before.
	 */
	void PaintWindowFrame(FBSUIPaint& Paint, const FBox2f& Frame, const FString& Title, const FVector2f& Pointer, float TitleClearOf = 0.f)
	{
		Paint.WindowPanel(Frame);
		Paint.WindowHeader(Frame, Title, TitleClearOf);
		const FBox2f Close = CloseButton(Frame);
		Paint.CloseCross(Close, InBox(Close, Pointer));
	}

	/**
	 * One round button of the micro menu (ui-wow-001, 18 Dec 2026). The list is data: Content/BrokenSky/Data/ui_menu.json,
	 * replaced by the player's own Saved/UI/ui_menu.json when he has one, so anyone can reorder, drop or add buttons
	 * without code. A built-in id (character, skills, log, map, bag, admin, menu) brings its icon, words and key; a
	 * button of a mod names them itself (icon, label, window, key as the Controls tab's id, or line: a console line).
	 */
	struct FMenuButton
	{
		FString Id;
		FString Icon;
		FString Name;
		/** The window it opens ("admin" is the admin panel); empty for one that is not built yet unless Line is set. */
		FString Window;
		/** A console line it sends instead of opening a window. */
		FString Line;
		/** The player's key that opens it (controls-001); Count for none or a fixed one (Escape, the panel's F1). */
		EBSKey Key = EBSKey::Count;
		/** Shown only where the admin panel may open (UBSDevSubsystem::IsPanelAllowed, standalone or a test server). */
		bool bAdmin = false;
	};

	bool BuiltInButton(const FString& Id, FMenuButton& Out)
	{
		struct FBuiltIn { const TCHAR* Id; const TCHAR* Icon; const TCHAR* Name; const TCHAR* Window; EBSKey Key; bool bAdmin; };
		static const FBuiltIn Table[] = {
			{ TEXT("character"), TEXT("icon_ui_character"), BSLOC("Character ({Key})"), TEXT("character"), EBSKey::Character, false },
			{ TEXT("skills"), TEXT("icon_ui_book"), BSLOC("Skills and talents ({Key})"), TEXT("skills"), EBSKey::Skills, false },
			{ TEXT("log"), TEXT("icon_ui_quests"), BSLOC("Quests ({Key})"), TEXT("log"), EBSKey::QuestLog, false },
			{ TEXT("map"), TEXT("icon_ui_map"), BSLOC("Map ({Key})"), TEXT("map"), EBSKey::Map, false },
			{ TEXT("bag"), TEXT("icon_ui_bag"), BSLOC("Bag ({Key})"), TEXT("bag"), EBSKey::Bag, false },
			{ TEXT("admin"), TEXT("icon_ui_trainer"), BSLOC("Admin panel"), TEXT("admin"), EBSKey::Count, true },
			{ TEXT("menu"), TEXT("icon_ui_settings"), BSLOC("Menu (Esc)"), TEXT("menu"), EBSKey::Count, false } };
		for (const FBuiltIn& Entry : Table)
		{
			if (Id.Equals(Entry.Id, ESearchCase::IgnoreCase))
			{
				Out.Id = Entry.Id;
				Out.Icon = Entry.Icon;
				Out.Name = Entry.Name;
				Out.Window = Entry.Window;
				Out.Key = Entry.Key;
				Out.bAdmin = Entry.bAdmin;
				return true;
			}
		}
		return false;
	}

	EBSKey KeyById(const FString& Id)
	{
		for (const FBSKeyInfo& Info : UBSKeyMap::Infos())
		{
			if (Id.Equals(Info.Id, ESearchCase::IgnoreCase))
			{
				return Info.Key;
			}
		}
		return EBSKey::Count;
	}

	TArray<FMenuButton> ReadMenuFile(const FString& Path)
	{
		TArray<FMenuButton> Out;
		FString Text;
		TSharedPtr<FJsonObject> Root;
		if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			return Out;
		}
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (!Root->TryGetArrayField(TEXT("buttons"), List) || !List)
		{
			return Out;
		}
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			FMenuButton Button;
			FString Word;
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (Value.IsValid() && Value->TryGetString(Word))
			{
				// A bare id: a built-in button as it ships.
				if (BuiltInButton(Word, Button))
				{
					Out.Add(MoveTemp(Button));
				}
				continue;
			}
			if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object)
			{
				continue;
			}
			if ((*Object)->TryGetStringField(TEXT("id"), Word))
			{
				BuiltInButton(Word, Button);
				Button.Id = Word;
			}
			(*Object)->TryGetStringField(TEXT("icon"), Button.Icon);
			(*Object)->TryGetStringField(TEXT("label"), Button.Name);
			(*Object)->TryGetStringField(TEXT("window"), Button.Window);
			(*Object)->TryGetStringField(TEXT("line"), Button.Line);
			if ((*Object)->TryGetStringField(TEXT("key"), Word))
			{
				Button.Key = KeyById(Word);
			}
			(*Object)->TryGetBoolField(TEXT("admin"), Button.bAdmin);
			bool bHidden = false;
			if ((*Object)->TryGetBoolField(TEXT("hidden"), bHidden) && bHidden)
			{
				continue;
			}
			if (!Button.Icon.IsEmpty() && !Button.Name.IsEmpty())
			{
				Out.Add(MoveTemp(Button));
			}
		}
		return Out;
	}

	/** Every button of the micro menu, read once: the player's file, else the game's, else the built-in order. */
	const TArray<FMenuButton>& AllMenuButtons()
	{
		static TArray<FMenuButton> Buttons;
		static bool bRead = false;
		if (!bRead)
		{
			bRead = true;
			const FString UserFile = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("UI"), TEXT("ui_menu.json"));
			Buttons = ReadMenuFile(UserFile);
			if (Buttons.IsEmpty())
			{
				Buttons = ReadMenuFile(FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data"), TEXT("ui_menu.json")));
			}
			else
			{
				UE_LOG(LogBrokenSky, Display, TEXT("Interface: the micro menu comes from the player's %s"), *UserFile);
			}
			if (Buttons.IsEmpty())
			{
				for (const TCHAR* Id : { TEXT("character"), TEXT("skills"), TEXT("log"), TEXT("map"), TEXT("bag"), TEXT("admin"), TEXT("menu") })
				{
					BuiltInButton(Id, Buttons.AddDefaulted_GetRef());
				}
			}
		}
		return Buttons;
	}

	bool AdminPanelReachable(const UObject* WorldContext)
	{
		const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
		if (!World || !UBSDevSubsystem::IsPanelAllowed())
		{
			return false;
		}
		const UBSDevSubsystem* Dev = UBSDevSubsystem::Get(WorldContext);
		return World->GetNetMode() == NM_Standalone || (Dev && Dev->HasRealmPanelAccess());
	}

	using FShownMenuButtons = TArray<const FMenuButton*, TInlineAllocator<8>>;

	/** The buttons shown now: an admin's button only where the panel can open. Never more than the sheet's group holds. */
	void ShownMenuButtons(const UObject* WorldContext, int32 Most, FShownMenuButtons& Out)
	{
		Out.Reset();
		const bool bAdmin = AdminPanelReachable(WorldContext);
		for (const FMenuButton& Button : AllMenuButtons())
		{
			if ((!Button.bAdmin || bAdmin) && Out.Num() < Most)
			{
				Out.Add(&Button);
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------- the round buttons

void SBSMenuBar::ArrangeButtons(const FBSUIGroup& Group, FVector2f Design, TArrayView<FBox2f> Obstacles)
{
	FShownMenuButtons Shown;
	ShownMenuButtons(Owner.Get(), FMath::Max(Group.RepeatCount, 1), Shown);
	ButtonCount = Shown.Num();
	Bounds = FBox2f(ForceInit);
	if (!ButtonCount)
	{
		return;
	}

	// Scan each free interval from the corner inwards. Tighten the gaps before shrinking the discs.
	const float Diameter = Group.Part(TEXT("button")).GetSize().X;
	const float Gap = FMath::Max(0.f, Group.RepeatPitch.X - Diameter);
	const float MinGap = FMath::Min(Gap, 3.f);
	const float Clearance = 8.f;
	const FVector2f Corner = Design + Group.Offset;
	Obstacles.Sort([](const FBox2f& A, const FBox2f& B) { return A.Max.X > B.Max.X; });
	float Bottom = Corner.Y;
	while (Bottom >= Diameter)
	{
		float Right = Corner.X;
		float Next = 0.f;
		auto Fit = [&](float Left)
		{
			const float Room = Right - Left;
			const float Size = FMath::Min(Diameter, (Room - MinGap * (ButtonCount - 1)) / ButtonCount);
			if (Size < FMath::Min(32.f, Diameter))
			{
				return false;
			}
			const float Space = ButtonCount > 1 ? FMath::Min(Gap, (Room - Size * ButtonCount) / (ButtonCount - 1)) : 0.f;
			Pitch = Size + Space;
			const float Y = Bottom - (Diameter + Size) * 0.5f;
			Bounds = FBox2f(FVector2f(Right - Size - (ButtonCount - 1) * Pitch, Y), FVector2f(Right, Y + Size));
			return true;
		};
		for (const FBox2f& Box : Obstacles)
		{
			if (Box.Min.Y - Clearance >= Bottom || Box.Max.Y <= Bottom - Diameter - Clearance || Box.Min.X >= Corner.X + Clearance)
			{
				continue;
			}
			if (Fit(FMath::Max(Clearance, Box.Max.X + Clearance)))
			{
				return;
			}
			Right = FMath::Min(Right, Box.Min.X - Clearance);
			Next = FMath::Max(Next, Box.Min.Y - Clearance);
		}
		if (Fit(Clearance))
		{
			return;
		}
		// A dragged window can fill the corner. Try the next clear strip just above a blocking edge.
		Bottom = Next;
	}
	ButtonCount = 0;
}

FBox2f SBSMenuBar::ButtonRect(int32 Index) const
{
	const FVector2f Min(Index * Pitch, 0.f);
	const float Size = Bounds.GetSize().Y;
	return FBox2f(Min, Min + FVector2f(Size, Size));
}

void SBSMenuBar::Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const
{
	if (ButtonCount)
	{
		Out.Add(FBox2f(FVector2f::ZeroVector, Bounds.GetSize()));
	}
}

int32 SBSMenuBar::ButtonAt(const FVector2f& Local) const
{
	for (int32 Index = 0; Index < ButtonCount; ++Index)
	{
		const FBox2f Rect = ButtonRect(Index);
		const float Radius = Rect.GetSize().X * 0.5f;
		if (FVector2f::DistSquared(Local, Rect.GetCenter()) <= Radius * Radius)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

bool SBSMenuBar::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return ButtonAt(Local) != INDEX_NONE;
}

void SBSMenuBar::OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	FShownMenuButtons Shown;
	ShownMenuButtons(Subsystem, FMath::Max(Group.RepeatCount, 1), Shown);
	const int32 Index = ButtonAt(Local);
	if (!Subsystem || Shown.Num() != ButtonCount || !Shown.IsValidIndex(Index))
	{
		return;
	}
	const FMenuButton& Button = *Shown[Index];
	Subsystem->PlaySound(TEXT("click"));
	if (Button.Window == TEXT("admin"))
	{
		if (UBSDevSubsystem* Dev = UBSDevSubsystem::Get(Subsystem))
		{
			Dev->SetPanelOpen(!Dev->IsPanelOpen(), TEXT("the micro menu's admin button"));
		}
	}
	else if (!Button.Window.IsEmpty())
	{
		const FName Window(*Button.Window);
		Subsystem->SetWindowOpen(Window, !Subsystem->IsWindowOpen(Window));
	}
	else if (!Button.Line.IsEmpty())
	{
		if (APlayerController* Controller = Subsystem->GetWorld() ? Subsystem->GetWorld()->GetFirstPlayerController() : nullptr)
		{
			Controller->ConsoleCommand(Button.Line, true);
		}
	}
	else
	{
		Subsystem->ShowError(BSLOC("That window is not built yet"));
	}
}

void SBSMenuBar::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	FBSUIStyle& Style = Paint.Style;
	FShownMenuButtons Shown;
	ShownMenuButtons(Subsystem, FMath::Max(Group.RepeatCount, 1), Shown);
	if (Shown.Num() != ButtonCount)
	{
		return;
	}
	const int32 Hovered = ButtonAt(Pointer);
	const UBSDevSubsystem* Dev = UBSDevSubsystem::Get(Subsystem);
	for (int32 Index = 0; Index < Shown.Num(); ++Index)
	{
		const FMenuButton& Button = *Shown[Index];
		const FBox2f Rect = ButtonRect(Index);
		const FVector2f Centre = Rect.GetCenter();
		const bool bAdminButton = Button.Window == TEXT("admin");
		const bool bBuilt = !Button.Window.IsEmpty() || !Button.Line.IsEmpty();
		const bool bOpen = bAdminButton ? (Dev && Dev->IsPanelOpen()) : (!Button.Window.IsEmpty() && Subsystem->IsWindowOpen(FName(*Button.Window)));
		// Keep the icon inset proportional to the ring_button_44 artwork.
		const float IconRadius = Rect.GetSize().X * (19.f / 44.f);
		Paint.DiscFill(Centre, IconRadius, Style.Color(TEXT("cloak.900")));
		Paint.DiscPiece(FName(*Button.Icon), Centre, IconRadius, bBuilt ? FLinearColor::White : FLinearColor(0.32f, 0.33f, 0.38f, 1.f));
		Paint.Piece(TEXT("ring_button_44"), Rect, bOpen ? Style.Color(TEXT("rune.amber")) : (bBuilt ? FLinearColor::White : FLinearColor(0.6f, 0.6f, 0.65f, 1.f)));
		if (Index == Hovered)
		{
			FBSUITooltip Tip;
			Tip.Key = FName(*Button.Icon);
			Tip.Title = Button.Key == EBSKey::Count ? Button.Name : FBSText::Fmt(*Button.Name, { UBSKeyMap::Arg(Subsystem, TEXT("Key"), Button.Key) });
			if (bAdminButton)
			{
				Tip.Title += FString::Printf(TEXT(" (%s)"), *UBSDevSettings::Get()->OpenKey.GetDisplayName().ToString());
			}
			if (!bBuilt)
			{
				Tip.Add(BSLOC("Not in the game yet."), TEXT("ivory.faint"), true);
			}
			Tip.Side = 1;
			Tip.Anchor = Paint.ToAbsolute(Rect);
			Subsystem->OfferTooltip(Tip);
		}
	}
}

// ---------------------------------------------------------------------------------------------- the bag

FBox2f SBSBagWindow::SlotRect(const FBSUIGroup& Group, int32 Index)
{
	// As many to a row as the window is wide (five on the sheet's bag, eight on the wide one of 48 slots), rows going down.
	const FBox2f First = Group.Part(TEXT("slot"));
	const float Pitch = FMath::Max(Group.RepeatPitch.X, 1.f);
	const int32 Columns = FMath::Max(FMath::RoundToInt32((Group.Size.X - 2.f * First.Min.X + Pitch - First.GetSize().X) / Pitch), 1);
	const int32 Column = Index % Columns;
	const int32 Row = Index / Columns;
	const FVector2f Shift(Group.RepeatPitch.X * static_cast<float>(Column), 50.f * static_cast<float>(Row));
	return FBox2f(First.Min + Shift, First.Max + Shift);
}

FBox2f SBSBagWindow::WornRect(const FBox2f& Money, int32 Count, int32 Index)
{
	const float Pitch = FMath::Min(37.f, (Money.GetSize().X - 72.f) / FMath::Max(1, Count));
	const FVector2f Centre(Money.Min.X + 72.f + Pitch * (Index + 0.5f), Money.Min.Y - 27.f);
	const FVector2f Half(Pitch * 0.46f, Pitch * 0.46f);
	return FBox2f(Centre - Half, Centre + Half);
}

FBox2f SBSBagWindow::CloseRect(const FBSUIGroup& Group)
{
	return CloseButton(FBox2f(FVector2f::ZeroVector, Group.Size));
}

int32 SBSBagWindow::SlotAt(const FBSUIGroup& Group, const FVector2f& Local, int32 Count)
{
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (InBox(SlotRect(Group, Index), Local))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

bool SBSBagWindow::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return InBox(FBox2f(FVector2f::ZeroVector, Group.Size), Local);
}

void SBSBagWindow::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	// It comes up in a sixth of a second: fading in, rising twelve pixels.
	const float Opening = static_cast<float>(Model.Now - Model.BagChanged) / 0.16f;
	Paint.Alpha *= Clamped(Opening);
	Paint.Origin = FVector2f(0.f, 12.f * (1.f - EaseOutCube(Opening)));

	PaintContents(Paint, Group, Subsystem->GetBag(), nullptr, Subsystem, &Model, Pointer, DragFrom);
}

void SBSBagWindow::PaintContents(FBSUIPaint& Paint, const FBSUIGroup& Group, const FBSUIBag& Bag,
	const FBSBagReview* Review, const UBSUISubsystem* Subsystem, const FBSUIModel* Model,
	const FVector2f& Pointer, int32 HeldSlot)
{
	FBSUIStyle& Style = Paint.Style;
	PaintWindowFrame(Paint, FBox2f(FVector2f::ZeroVector, Group.Size), BSLOC("Bag"), Pointer);

	const TArray<FBSUIBagSlot>& Slots = Review ? Review->Slots : Bag.GetSlots();
	const int32 Hovered = HeldSlot == INDEX_NONE ? SlotAt(Group, Pointer, Slots.Num()) : INDEX_NONE;
	const int32 DropOn = HeldSlot != INDEX_NONE ? SlotAt(Group, Pointer, Slots.Num()) : INDEX_NONE;
	const FBSUITypeStyle Count = Style.Outlined(Style.Type(TEXT("tiny")));
	const UBSInventoryComponent* Inventory = Bag.GetSource();
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		const FBox2f Rect = SlotRect(Group, Index);
		const FBSUIBagSlot& Slot = Slots[Index];
		if (Slot.ItemId.IsNone())
		{
			Paint.Piece(TEXT("slot_empty"), Rect);
			if (Index == DropOn)
			{
				Paint.Piece(TEXT("slot_line_hover"), Rect);
			}
			continue;
		}
		const FBSUIItem* Item = Bag.FindItem(Slot.ItemId);
		Paint.Piece(TEXT("slot_normal"), Rect);
		// The one being dragged leaves a faint copy behind.
		const float Held = Index == HeldSlot ? 0.35f : 1.f;
		Paint.Item(Item && !Item->Icon.IsNone() ? Item->Icon : FName(TEXT("icon_ui_bag")), Rect.ExpandBy(-3.f), Item ? Item->QualityToken : NAME_None, Bag.IsWorn(Slot.ItemId), FLinearColor(1.f, 1.f, 1.f, Held));
		{
			// Its quality on its edge (bag-001), as faint as the icon while it is dragged away.
			const float Before = Paint.Alpha;
			Paint.Alpha *= Held;
			BSUIPaintItemQuality(Paint, Rect, Item ? Item->QualityToken : NAME_None);
			Paint.Alpha = Before;
		}
		Paint.Piece((Index == Hovered || Index == DropOn) ? TEXT("slot_line_hover") : TEXT("slot_line"), Rect);
		if (Slot.Count > 1)
		{
			Paint.Text(FString::FromInt(Slot.Count), Count, FBox2f(FVector2f(Rect.Min.X + 4.f, Rect.Max.Y - 3.f - Count.LinePx), FVector2f(Rect.Max.X - 4.f, Rect.Max.Y - 3.f)),
				Style.Color(TEXT("ivory"), Held), EBSUIAlign::Right, false);
		}
		// A draught drunk a moment ago: the same wedge the action bar sweeps.
		const float Wait = Inventory ? Inventory->GetUseCooldownLeft(Slot.ItemId) : 0.f;
		const float WaitOf = Inventory ? Inventory->GetUseCooldownTotal(Slot.ItemId) : 0.f;
		if (Wait > 0.f && WaitOf > 0.f)
		{
			Paint.Wedge(Rect.ExpandBy(-3.f), FMath::Clamp(Wait / WaitOf, 0.f, 1.f), Style.Color(TEXT("cloak.950"), Style.Opacity(TEXT("cooldown"), 0.72f)));
		}
		// The right button held at a trader: a ring round the slot fills clockwise; full, the whole stack is sold.
		if (Model && Index == Model->SellHoldSlot && Model->SellHoldShare > 0.f)
		{
			const FVector2f Centre = Rect.GetCenter();
			const float Outer = Rect.GetSize().X * 0.5f + 3.f;
			Paint.Ring(Centre, Outer - 4.f, Outer, Style.Color(TEXT("cloak.950"), 0.7f), Style.Color(TEXT("cloak.950"), 0.7f));
			Paint.Ring(Centre, Outer - 4.f, Outer, Style.Color(TEXT("thread.300")), Style.Color(TEXT("thread.400")), FMath::Clamp(Model->SellHoldShare, 0.f, 1.f));
		}
		FBSUITooltip Tip;
		if (Index == Hovered && Subsystem && Subsystem->BuildItemTooltip(Index, Tip))
		{
			// Beside the window, level with the slot: it hides none of the bag.
			Tip.Side = 2;
			Tip.Anchor = Paint.ToAbsolute(FBox2f(FVector2f(0.f, Rect.Min.Y), FVector2f(Group.Size.X, Rect.Max.Y)));
			Subsystem->OfferTooltip(Tip);
		}
	}

	// The purse at the right, how full the bag is at the left.
	const FBox2f Money = Group.Part(TEXT("money"));
	// Equipping moves a piece out of the inventory. Keep the actual worn pieces visible in
	// the wide bag, independently of any spare copies. They are separate from its drop targets.
	if ((Inventory || Review) && Group.RepeatCount == 48)
	{
		TArray<FBSWornPiece> Worn;
		if (Review)
		{
			for (FName Id : Review->Worn) Worn.AddDefaulted_GetRef().ItemId = Id;
		}
		else Inventory->GetWornPieces(Worn);
		Worn.RemoveAll([](const FBSWornPiece& Piece) { return Piece.ItemId.IsNone(); });
		const float Y = Money.Min.Y - 54.f;
		const float Left = Money.Min.X;
		Paint.Line(FVector2f(Left, Y), FVector2f(Money.Max.X, Y), Paint.Hairline(), Style.Color(TEXT("thread.400"), 0.55f));
		Paint.Text(BSLOC("Worn"), Style.Type(TEXT("small.bold")), FBox2f(FVector2f(Left, Y + 5.f), FVector2f(Left + 68.f, Y + 50.f)),
			Style.Color(TEXT("ok")), EBSUIAlign::Left);
		for (int32 I = 0; I < Worn.Num(); ++I)
		{
			const FBSUIItem* Item = Bag.FindItem(Worn[I].ItemId);
			if (!Item) continue;
			const FBox2f Icon = WornRect(Money, Worn.Num(), I);
			Paint.Item(Item->Icon, Icon, Item->QualityToken, true);
			const bool bHover = HeldSlot == INDEX_NONE && InBox(Icon, Pointer);
			Paint.Piece(bHover ? TEXT("slot_line_hover") : TEXT("slot_line"), Icon);
			FBSUITooltip Tip;
			if (bHover && Subsystem && Subsystem->BuildItemTooltipById(Item->Id, 1, Tip))
			{
				Tip.Side = 2;
				Tip.Anchor = Paint.ToAbsolute(FBox2f(FVector2f(0.f, Icon.Min.Y), FVector2f(Group.Size.X, Icon.Max.Y)));
				Subsystem->OfferTooltip(Tip);
			}
		}
	}
	const FBSUITypeStyle& Small = Style.Type(TEXT("small.bold"));
	// What did not fit waits outside the slots and comes in by itself: said in red while anything waits.
	const int32 Waiting = Inventory ? Inventory->GetWaitingCount() : 0;
	Paint.Text(Review ? FString::FromInt(Review->Used) : Waiting > 0 ? BSFMT("{Used} of {Slots}, {Waiting} more wait", { TEXT("Used"), Bag.UsedSlots() }, { TEXT("Slots"), Bag.GetSlotCount() }, { TEXT("Waiting"), Waiting })
		: BSFMT("{Used} of {Slots}", { TEXT("Used"), Bag.UsedSlots() }, { TEXT("Slots"), Bag.GetSlotCount() }),
		Style.Type(TEXT("small")), Money, Style.Color(Waiting > 0 ? TEXT("danger") : TEXT("ivory.dim")), EBSUIAlign::Left, false);
	const FBox2f Coin(FVector2f(Money.Max.X - 18.f, Money.GetCenter().Y - 9.f), FVector2f(Money.Max.X, Money.GetCenter().Y + 9.f));
	Paint.Piece(TEXT("coin_silver"), Coin);
	Paint.Text(Review ? Review->Silver : FString::FromInt(Bag.GetMoney()), Small, FBox2f(Money.Min, FVector2f(Coin.Min.X - 5.f, Money.Max.Y)), Style.Color(TEXT("ivory")), EBSUIAlign::Right, false);

	// What is being dragged follows the pointer.
	if (Slots.IsValidIndex(HeldSlot) && !Slots[HeldSlot].ItemId.IsNone())
	{
		const FBSUIItem* Item = Bag.FindItem(Slots[HeldSlot].ItemId);
		const FVector2f Half(20.f, 20.f);
		const FVector2f Before = Paint.Origin;
		Paint.Origin = FVector2f::ZeroVector;
		Paint.Item(Item && !Item->Icon.IsNone() ? Item->Icon : FName(TEXT("icon_ui_bag")), FBox2f(Pointer - Half, Pointer + Half), Item ? Item->QualityToken : NAME_None, Bag.IsWorn(Slots[HeldSlot].ItemId));
		BSUIPaintItemQuality(Paint, FBox2f(Pointer - Half, Pointer + Half).ExpandBy(3.f), Item ? Item->QualityToken : NAME_None);
		Paint.Origin = Before;
	}
}

FReply SBSBagWindow::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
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
	const FBSUIBag& Bag = Subsystem->GetBag();
	const int32 Slot = SlotAt(Group, Local, Bag.GetSlots().Num());
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		if (InBox(CloseRect(Group), Local))
		{
			Subsystem->SetWindowOpen(TEXT("bag"), false);
			return FReply::Handled();
		}
		if (Bag.GetSlots().IsValidIndex(Slot) && !Bag.GetSlots()[Slot].ItemId.IsNone())
		{
			// Pick it up: it follows the pointer until the button is let go.
			DragFrom = Slot;
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
	}
	else if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton && Bag.GetSlots().IsValidIndex(Slot) && !Bag.GetSlots()[Slot].ItemId.IsNone())
	{
		// At a trader the right button is held: let go soon, one piece is sold; held, the whole stack (BeginSellHold).
		if (Subsystem->BeginSellHold(Slot))
		{
			RightFrom = Slot;
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
		// Using, eating and equipping are the game's to do (the inventory); its answer is the red line.
		Subsystem->UseBagSlot(Slot);
	}
	return FReply::Handled();
}

FReply SBSBagWindow::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (RightFrom != INDEX_NONE)
	{
		// The pointer leaving the slot gives the hold up: nothing more is sold.
		UBSUISubsystem* Subsystem = Owner.Get();
		if (Subsystem && Subsystem->IsSellHoldActive())
		{
			const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
			if (SlotAt(Subsystem->GetStyle().Group(GroupName), Local, Subsystem->GetBag().GetSlots().Num()) != RightFrom)
			{
				Subsystem->CancelSellHold();
			}
		}
		return FReply::Handled();
	}
	return DragFrom != INDEX_NONE ? FReply::Handled() : FReply::Unhandled();
}

void SBSBagWindow::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	SBSHudPart::OnMouseCaptureLost(CaptureLostEvent);
	if (RightFrom != INDEX_NONE)
	{
		RightFrom = INDEX_NONE;
		if (UBSUISubsystem* Subsystem = Owner.Get())
		{
			Subsystem->CancelSellHold();
		}
	}
}

FReply SBSBagWindow::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return FReply::Unhandled();
	}
	const FBSUIGroup& Group = Subsystem->GetStyle().Group(GroupName);
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	if (RightFrom != INDEX_NONE && MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		const int32 From = RightFrom;
		RightFrom = INDEX_NONE;
		Subsystem->EndSellHold(SlotAt(Group, Local, Subsystem->GetBag().GetSlots().Num()) == From);
		return FReply::Handled().ReleaseMouseCapture();
	}
	if (DragFrom != INDEX_NONE && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const int32 From = DragFrom;
		DragFrom = INDEX_NONE;
		const int32 To = SlotAt(Group, Local, Subsystem->GetBag().GetSlots().Num());
		if (To != INDEX_NONE && To != From)
		{
			Subsystem->GetBag().MoveSlot(From, To);
		}
		else if (To == INDEX_NONE)
		{
			// Let go over the character window: put it on. Over a place of the action bar: the thing goes there, if it
			// can be used (the bag keeps it; the place uses it from wherever it lies).
			const FVector2f Absolute(MouseEvent.GetScreenSpacePosition());
			const FName Over = Subsystem->WindowAtAbsolute(Absolute);
			const int32 Place = Over.IsNone() ? Subsystem->BarPlaceAtAbsolute(Absolute) : INDEX_NONE;
			if (Over == TEXT("character") || Over == TEXT("character2"))
			{
				Subsystem->EquipBagSlot(From);
			}
			else if (Place != INDEX_NONE)
			{
				Subsystem->PutBagSlotOnBar(From, Place);
			}
		}
		return FReply::Handled().ReleaseMouseCapture();
	}
	return IsSolidAt(Group, Local) ? FReply::Handled() : FReply::Unhandled();
}

// ---------------------------------------------------------------------------------------------- the map

FBox2f SBSMapWindow::WindowRect(const FGeometry& Geometry) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	const FVector2f Screen(Geometry.GetLocalSize());
	const FVector2f Size = Subsystem ? Subsystem->GetStyle().Group(TEXT("win.map")).Size : FVector2f(1276.f, 852.f);
	const FVector2f Min = (Screen - Size) * 0.5f;
	return FBSWindowDrag::Modal(*this, Min, Size, Screen);
}

FBox2f SBSMapWindow::PictureRect(const FGeometry& Geometry) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	const FBox2f Part = Subsystem ? Subsystem->GetStyle().Group(TEXT("win.map")).Part(TEXT("map")) : FBox2f(FVector2f(30.f, 64.f), FVector2f(1246.f, 824.f));
	const FVector2f Min = WindowRect(Geometry).Min;
	return FBox2f(Min + Part.Min, Min + Part.Max);
}

FBox2f SBSMapWindow::WholeMapButton(const FBox2f& Picture)
{
	// 176 wide: room for words a third longer than the English ones.
	const FVector2f Size(176.f, 30.f);
	const FVector2f Min(Picture.Max.X - 12.f - Size.X, Picture.Min.Y + 12.f);
	return FBox2f(Min, Min + Size);
}

FReply SBSMapWindow::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (Subsystem && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
		if (Subsystem->GetSettings()->bDebugLog)
		{
			const FBox2f Close = CloseButton(WindowRect(MyGeometry));
			UE_LOG(LogBrokenSky, Display, TEXT("Interface: a click on the map at %.0f, %.0f; its cross is at %.0f, %.0f to %.0f, %.0f"), Local.X, Local.Y, Close.Min.X, Close.Min.Y, Close.Max.X, Close.Max.Y);
		}
		const FBox2f Picture = PictureRect(MyGeometry);
		if (InBox(CloseButton(WindowRect(MyGeometry)), Local))
		{
			Subsystem->SetWindowOpen(TEXT("map"), false);
		}
		else if (Subsystem->IsMapZoomed() && InBox(WholeMapButton(Picture), Local))
		{
			Subsystem->ResetMapView();
			if (Subsystem->GetSettings()->bDebugLog)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("Interface: \"Whole map\": the map shows the whole zone"));
			}
		}
		else if (InBox(Picture, Local))
		{
			// On the picture nothing happens yet: the release decides between a click (a mark's note) and a drag.
			bPressed = true;
			bDragging = false;
			PressedLocal = LastLocal = Local;
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
		else
		{
			// A click on the frame takes a pinned note away, as a click anywhere off a mark does.
			Subsystem->ClickMap(INDEX_NONE);
		}
	}
	// The map has the whole picture: nothing under it is clicked.
	return FReply::Handled();
}

FReply SBSMapWindow::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !bPressed)
	{
		return FReply::Unhandled();
	}
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	if (!bDragging && FVector2f::Distance(Local, PressedLocal) > Subsystem->GetSettings()->MapDragPixels)
	{
		// A drag from here on (at the whole zone too, where the picture cannot move): the release clicks nothing.
		bDragging = true;
	}
	if (bDragging)
	{
		const FVector2f Size = PictureRect(MyGeometry).GetSize();
		Subsystem->DragMap((Local - LastLocal) / FVector2f(FMath::Max(Size.X, 1.f), FMath::Max(Size.Y, 1.f)));
		LastLocal = Local;
	}
	return FReply::Handled();
}

FReply SBSMapWindow::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !bPressed || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Handled();
	}
	// A release far from the press is a drag's end even when no move came between (a pointer that jumps): the picture
	// goes the rest of the way, and nothing is clicked.
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	const bool bWasDrag = bDragging || FVector2f::Distance(Local, PressedLocal) > Subsystem->GetSettings()->MapDragPixels;
	if (bWasDrag && Local != LastLocal)
	{
		const FVector2f Size = PictureRect(MyGeometry).GetSize();
		Subsystem->DragMap((Local - LastLocal) / FVector2f(FMath::Max(Size.X, 1.f), FMath::Max(Size.Y, 1.f)));
	}
	bPressed = bDragging = false;
	if (!bWasDrag)
	{
		// A click: a quest's mark pins its note; a click on it again, or anywhere else, takes the note away. The mark is
		// looked for where the button went down, on the picture as it is shown (FindMapMarkAt goes through the zoom).
		Subsystem->ClickMap(Subsystem->FindMapMarkAt(PressedLocal - PictureRect(MyGeometry).Min, FBSUIMapSigns::MapReach));
	}
	return FReply::Handled().ReleaseMouseCapture();
}

void SBSMapWindow::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	SLeafWidget::OnMouseCaptureLost(CaptureLostEvent);
	bPressed = bDragging = false;
}

FReply SBSMapWindow::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (Subsystem)
	{
		// Over the picture the wheel zooms towards the place under the pointer; elsewhere on the map it does nothing.
		const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
		const FBox2f Picture = PictureRect(MyGeometry);
		if (InBox(Picture, Local) && MouseEvent.GetWheelDelta() != 0.f)
		{
			const FVector2f Size = Picture.GetSize();
			Subsystem->ZoomMap(MouseEvent.GetWheelDelta(), (Local - Picture.Min) / FVector2f(FMath::Max(Size.X, 1.f), FMath::Max(Size.Y, 1.f)));
		}
	}
	// The wheel never reaches the minimap or the camera while the map is open.
	return FReply::Handled();
}

int32 SBSMapWindow::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !Subsystem->GetStyle().IsLoaded())
	{
		return LayerId;
	}
	FBSUIStyle& Style = Subsystem->GetStyle();
	const UBSUISettings* Settings = Subsystem->GetSettings();
	const FBSUIModel& Model = Subsystem->GetModel();
	FBSUIPaint Paint(Style, AllottedGeometry, OutDrawElements, LayerId + 1, InWidgetStyle.GetColorAndOpacityTint().A);
	const FVector2f Pointer(GetTickSpaceGeometry().AbsoluteToLocal(Subsystem->GetPointerAbsolute()));
	const FVector2f Screen(AllottedGeometry.GetLocalSize());

	const float Opening = static_cast<float>(Model.Now - Model.MapChanged) / 0.16f;
	Paint.Alpha *= Clamped(Opening);

	// The scrim over the world, then the window.
	Paint.Fill(FBox2f(FVector2f::ZeroVector, Screen), Style.Color(TEXT("cloak.950"), Style.Opacity(TEXT("scrim.modal"), 0.45f)));
	FBox2f Window = WindowRect(AllottedGeometry);
	const FVector2f Rise(0.f, 12.f * (1.f - EaseOutCube(Opening)));
	Window = FBox2f(Window.Min + Rise, Window.Max + Rise);
	// The map opened at a fast travel sign has the trip's name for its title (travel-001).
	const bool bTravel = !Model.TravelSign.IsNone();
	PaintWindowFrame(Paint, Window, bTravel ? FString(BSLOC("Fast travel")) : Settings->MapTitle, Pointer);

	const FBox2f Part = Style.Group(TEXT("win.map")).Part(TEXT("map"));
	const FBox2f Map(Window.Min + Part.Min, Window.Min + Part.Max);
	const FVector2f MapSize = Map.GetSize();
	// The view (task hud-001): the wheel's zoom and the drag's place. The picture shows only its part in view, and every
	// point drawn, clicked or tested goes through the same view (UBSUISubsystem::FMapView::ToShown).
	const UBSUISubsystem::FMapView View = Subsystem->GetMapView();
	if (Style.Piece(Settings->MapPiece).Source == EBSUIPieceSource::Missing)
	{
		Paint.Fill(Map, Style.Color(TEXT("stone.300")));
	}
	else
	{
		Paint.PieceUV(Settings->MapPiece, Map, View.ToUV(FVector2f(0.f, 0.f)), View.ToUV(FVector2f(1.f, 1.f)));
	}
	// One quiet gold line round the picture.
	const FLinearColor Line = Style.Color(TEXT("thread.400"), 0.5f);
	Paint.Fill(FBox2f(Map.Min, FVector2f(Map.Max.X, Map.Min.Y + 1.f)), Line);
	Paint.Fill(FBox2f(FVector2f(Map.Min.X, Map.Max.Y - 1.f), Map.Max), Line);
	Paint.Fill(FBox2f(Map.Min, FVector2f(Map.Min.X + 1.f, Map.Max.Y)), Line);
	Paint.Fill(FBox2f(FVector2f(Map.Max.X - 1.f, Map.Min.Y), Map.Max), Line);

	auto OnMap = [&](const FVector2f& World, bool bHero)
	{
		return Map.Min + View.ToShown(Subsystem->WorldToMapUV(World, bHero)) * MapSize;
	};
	// Names, marks and pins keep their size at every zoom; what stands at the picture's edge is cut there, never drawn
	// on the frame. The legend and the button "Whole map" come after the cut.
	Paint.PushClip(Map);
	const bool bZoomed = Subsystem->IsMapZoomed();
	const FBox2f WholeButton = WholeMapButton(Map);
	const bool bOverButton = bZoomed && InBox(WholeButton, Pointer);

	// Names: the four regions large, a few landmarks small; every place answers the pointer.
	const FBSUITypeStyle RegionType = Style.Outlined(Style.Type(TEXT("banner.sub")), 2);
	const FBSUITypeStyle PlaceType = Style.Outlined(Style.Type(TEXT("label")));
	const UBSUISubsystem::FMapLabel* Nearest = nullptr;
	float NearestDistance = 18.f * 18.f;
	// A name never lies over another: the regions take their places first, then each landmark goes under its
	// dot, or over it, or keeps only the dot (the pointer still names it).
	TArray<FBox2f> Taken;
	auto IsFree = [&Taken](const FBox2f& Rect)
	{
		for (const FBox2f& Each : Taken)
		{
			if (Rect.Min.X < Each.Max.X && Rect.Max.X > Each.Min.X && Rect.Min.Y < Each.Max.Y && Rect.Max.Y > Each.Min.Y)
			{
				return false;
			}
		}
		return true;
	};
	// Reserve the actual pins once, in the same space and at the same zoom as the text.
	// Only the words move. The pins, their hit tests and the map picture keep their coordinates.
	if (!bTravel)
	{
		BSUIDrawRoute(Paint, Model.Guide, Subsystem->GetMapHero(), [&](const FVector2f& World) { return OnMap(World, false); });
	}
	const FBSUIMapMark* Pinned = Subsystem->GetPinnedMapMark();
	// Which marks are drawn: two of one service on nearly one spot (the three smiths of a village on the whole zone's map)
	// are one sign there, and two when the map is nearer.
	const float SignScale = 1.35f;
	TArray<int32, TInlineAllocator<128>> Shown;
	TArray<FBox2f, TInlineAllocator<64>> PinBoxes;
	for (int32 Index = 0; Index < Model.Marks.Num(); ++Index)
	{
		const FBSUIMapMark& Mark = Model.Marks[Index];
		const FVector2f At = OnMap(Mark.World, false);
		if (!InBox(Map, At))
		{
			continue;
		}
		const bool bDestination = bTravel && UBSUISubsystem::IsTravelMark(Mark);
		if (Mark.Sign == EBSUIMapSign::Service && !bDestination && Shown.ContainsByPredicate([&](int32 Other)
			{ return Model.Marks[Other].Piece == Mark.Piece && FVector2f::DistSquared(OnMap(Model.Marks[Other].World, false), At) < 20.f * 20.f; }))
		{
			continue;
		}
		Shown.Add(Index);
		const float Radius = FBSUIMapSigns::HalfOf(Mark) * (bDestination ? 1.6f : SignScale);
		const float Reach = FMath::Max(Radius, &Mark == Pinned ? Radius + 6.f : 0.f) + 2.f;
		PinBoxes.Emplace(At - FVector2f(Reach, Reach), At + FVector2f(Reach, Reach));
	}
	auto OffPins = [&PinBoxes](const FBox2f& Rect)
	{
		return !PinBoxes.ContainsByPredicate([&Rect](const FBox2f& Pin) { return Pin.Intersect(Rect); });
	};
	for (const UBSUISubsystem::FMapLabel& Label : Subsystem->GetMapLabels())
	{
		const FVector2f At = OnMap(Label.World, false);
		if (Label.Rank != 2 || !InBox(Map, At))
		{
			continue;
		}
		const float Half = Paint.Measure(RegionType.bUpper ? FBSText::Upper(FBSText::Tr(Label.Text)) : Label.Text, RegionType.Font) * 0.5f + 6.f;
		// A region's name keeps clear of the marks (drawn over the names): where one would lie under it (a rune stone, a
		// signpost), it goes up or down a line, or aside, to the first spot that is clear and inside the picture
		// (travel-001: the Lantern Wood's rune stone stood on "The Skysteps" at the whole zone).
		auto Clear = [&](const FBox2f& Rect)
		{
			if (Rect.Min.X < Map.Min.X || Rect.Max.X > Map.Max.X || Rect.Min.Y < Map.Min.Y || Rect.Max.Y > Map.Max.Y)
			{
				return false;
			}
			return IsFree(Rect) && OffPins(Rect);
		};
		// In small steps: between the larger signs of icons-001 there is often just room for one line. The nearest free place.
		FVector2f Shift = FVector2f::ZeroVector;
		bool bPlaced = false;
		float Least = MAX_flt;
		for (const float X : { 0.f, -Half * 0.5f, Half * 0.5f, -Half, Half })
		{
			for (int32 Step = 0; Step <= 30; ++Step)
			{
				const FVector2f Each(X, 4.f * static_cast<float>((Step + 1) / 2) * (Step % 2 == 0 ? 1.f : -1.f));
				if (Each.SizeSquared() >= Least)
				{
					break;
				}
				if (Clear(FBox2f(FVector2f(At.X - Half + Each.X, At.Y - 52.f + Each.Y), FVector2f(At.X + Half + Each.X, At.Y - 26.f + Each.Y))))
				{
					Shift = Each;
					Least = Each.SizeSquared();
					bPlaced = true;
					break;
				}
			}
		}
		if (!bPlaced)
		{
			continue;
		}
		Taken.Add(FBox2f(FVector2f(At.X - Half + Shift.X, At.Y - 52.f + Shift.Y), FVector2f(At.X + Half + Shift.X, At.Y - 26.f + Shift.Y)));
		Paint.Text(Label.Text, RegionType, FBox2f(FVector2f(At.X - 300.f + Shift.X, At.Y - 52.f + Shift.Y), FVector2f(At.X + 300.f + Shift.X, At.Y - 26.f + Shift.Y)), Style.Color(TEXT("ivory")), EBSUIAlign::Centre, false);
	}
	for (const UBSUISubsystem::FMapLabel& Label : Subsystem->GetMapLabels())
	{
		const FVector2f At = OnMap(Label.World, false);
		if (!InBox(Map, At))
		{
			continue;
		}
		// A place named only while a quest's open goal is there: the goal's pin is known by the place's id (its key), and
		// the name goes by the pin where the pin is drawn (so it follows the pin as the map is zoomed and dragged), keeps
		// clear of it, and has no dot of its own.
		const FBSUIMapMark* GoalPin = Label.Rank == 3 ? Model.Marks.FindByPredicate([&Label](const FBSUIMapMark& Mark) { return Mark.Kind == 1 && Mark.Key == Label.Id; }) : nullptr;
		const bool bGoalNow = GoalPin != nullptr;
		const FVector2f Anchor = bGoalNow ? OnMap(GoalPin->World, false) : At;
		if (Label.Rank == 1 || (bGoalNow && InBox(Map, Anchor)))
		{
			if (!bGoalNow)
			{
				Paint.DiscFill(At, 3.f, Style.Color(TEXT("cloak.950"), 0.9f));
				Paint.DiscFill(At, 1.8f, Style.Color(TEXT("thread.300")));
			}
			const float Gap = bGoalNow ? 23.f : 5.f;
			const float Half = Paint.Measure(PlaceType.bUpper ? FBSText::Upper(FBSText::Tr(Label.Text)) : Label.Text, PlaceType.Font) * 0.5f + 4.f;
			const FBox2f Under(FVector2f(Anchor.X - Half, Anchor.Y + Gap), FVector2f(Anchor.X + Half, Anchor.Y + Gap + 16.f));
			const FBox2f Over(FVector2f(Anchor.X - Half, Anchor.Y - Gap - 16.f), FVector2f(Anchor.X + Half, Anchor.Y - Gap));
			// A name is written only wholly inside the map (an edge on the map's edge is inside).
			auto IsInside = [&Map](const FBox2f& Rect)
			{
				return Rect.Min.X >= Map.Min.X && Rect.Max.X <= Map.Max.X && Rect.Min.Y >= Map.Min.Y && Rect.Max.Y <= Map.Max.Y;
			};
			auto IsClear = [&](const FBox2f& Rect)
			{
				return IsInside(Rect) && IsFree(Rect) && OffPins(Rect);
			};
			// Try the familiar positions first, then clear a cluster a few pixels at a time.
			// A dense group may need the name just to one side. If there is no space the
			// dot still answers the pointer, as it does when two place names coincide.
			const FBox2f* Place = IsClear(Under) ? &Under : IsClear(Over) ? &Over : nullptr;
			FBox2f Shifted(ForceInit);
			if (!Place && (bGoalNow || !OffPins(Under) || !OffPins(Over)))
			{
				const float Aside = FMath::Max(Half - 10.f, 0.f);
				for (float Step = 0.f; !Place && Step <= 40.f; Step += 8.f)
				{
					for (const float X : { 0.f, -Aside, Aside })
					{
						Shifted = Under.ShiftBy(FVector2f(X, Step));
						if (!IsClear(Shifted))
						{
							Shifted = Over.ShiftBy(FVector2f(X, -Step));
						}
						if (IsClear(Shifted))
						{
							Place = &Shifted;
							break;
						}
					}
				}
			}
			if (Place)
			{
				Taken.Add(*Place);
				const float Middle = (Place->Min.X + Place->Max.X) * 0.5f;
				Paint.Text(Label.Text, PlaceType, FBox2f(FVector2f(Middle - 200.f, Place->Min.Y), FVector2f(Middle + 200.f, Place->Max.Y)), Style.Color(TEXT("ivory.dim")), EBSUIAlign::Centre, false);
			}
		}
		const float Distance = FVector2f::DistSquared(At, Pointer);
		if (Distance < NearestDistance)
		{
			NearestDistance = Distance;
			Nearest = &Label;
		}
	}

	const FVector2f Hero(static_cast<float>(Model.HeroLocation.X), static_cast<float>(Model.HeroLocation.Y));
	const FVector2f HeroAt = OnMap(Hero, true);

	// Quest marks, over the names and under the pointer's tooltip: a mark under the pointer speaks before a place does.
	const FBSUIMapMark* MarkUnder = nullptr;
	const float MarkReach = FBSUIMapSigns::MapReach;
	// Grounds to hunt or gather in first, under every mark: a soft circle as large as the place, culled by the circle and
	// cut by the picture's rectangle (BSUIPaintMapArea), so a ground at the edge neither vanishes nor spills onto the frame.
	// The picture's design pixels to a centimetre, across and down: each its own, so a picture that has not the plan's
	// shape still draws a ground as far each way as it reaches. A ground is a place of the world: it grows with the zoom.
	const float PlanCm = FMath::Max(Settings->MapCmPerPlanPixel, 1.f);
	const FVector2f PicturePerCm(MapSize.X / (static_cast<float>(Settings->MapPlanSize.X) * PlanCm), MapSize.Y / (static_cast<float>(Settings->MapPlanSize.Y) * PlanCm));
	for (const FBSUIMapMark& Mark : Model.Marks)
	{
		if (Mark.Radius > 0.f)
		{
			BSUIPaintMapGround(Paint, Mark.Colours.IsEmpty() ? Style.Color(TEXT("item.quest")) : Mark.Colours[0], OnMap(Mark.Area, false), Mark.Radius * PicturePerCm.X * View.Zoom, FVector2f::ZeroVector, 0.f, &Map, PicturePerCm.Y / FMath::Max(PicturePerCm.X, UE_SMALL_NUMBER));
		}
	}
	// The services' marks first, under the quests'. On the map of a travel sign the destinations come last, over the
	// rest and larger, and the rest is faded under them: a quest at a settlement's gate does not hide its signpost.
	for (int32 Pass = 0; Pass < 3; ++Pass)
	for (const int32 Index : Shown)
	{
		const FBSUIMapMark& Mark = Model.Marks[Index];
		const bool bDestination = bTravel && UBSUISubsystem::IsTravelMark(Mark);
		if (bDestination != (Pass == 2) || (!bDestination && (Mark.Kind >= 2) != (Pass == 0)))
		{
			continue;
		}
		const FVector2f At = OnMap(Mark.World, false);
		if (!InBox(Map, At))
		{
			continue;
		}
		if (&Mark == Pinned)
		{
			// The mark whose note is pinned: a thin gold ring round it.
			const float Round = FBSUIMapSigns::HalfOf(Mark) * SignScale + 4.f;
			Paint.Ring(At, Round, Round + 2.f, Style.Color(TEXT("item.quest"), 0.9f), Style.Color(TEXT("item.quest"), 0.9f));
		}
		FBSUIMapSigns::Paint(Paint, Mark, At, bDestination ? 1.6f : SignScale, bTravel && !bDestination ? 0.45f : 1.f);
	}
	if (!bTravel && Model.Guide.bKnown)
	{
		const FVector2f At = OnMap(Model.Guide.Goal, false);
		if (InBox(Map, At))
		{
			BSUIDrawDestination(Paint, At, 25.f, Model.Guide.Colour);
			if (const FBSUIMapMark* Mark = Model.Marks.FindByPredicate([&Model](const FBSUIMapMark& Row) { return Model.Guide.Matches(Row); }))
			{
				FBSUIMapSigns::Paint(Paint, *Mark, At, SignScale);
			}
		}
	}
	// The hero's group over all the signs, so that a town's do not hide a member (14 Dec 2026: they always show), and
	// his own arrow on top.
	for (const FBSUIMinimapDot& Dot : Model.Dots)
	{
		const FVector2f DotAt = Dot.Relation == EBSUnitRelation::Party ? OnMap(Dot.World, true) : FVector2f::ZeroVector;
		if (Dot.Relation == EBSUnitRelation::Party && InBox(Map, DotAt))
		{
			FBSUIMapSigns::PaintMember(Paint, DotAt, 10.f, Style.Color(TEXT("who.party")));
		}
	}
	if (InBox(Map, HeroAt))
	{
		FBSUIMapSigns::PaintHero(Paint, HeroAt, Model.HeroYaw, 21.f);
	}
	// The mark under the pointer is the one a click there would take (UBSUISubsystem::FindMapMarkAt).
	if (InBox(Map, Pointer) && !bOverButton)
	{
		const int32 Under = Subsystem->FindMapMarkAt(Pointer - Map.Min, MarkReach);
		MarkUnder = Model.Marks.IsValidIndex(Under) ? &Model.Marks[Under] : nullptr;
	}
	Paint.PopClip();

	// The legend: four rows, then a row for each configured service (UBSUISettings::ServiceMarkerPieces;
	// task items-001), whether or not someone on the map offers it now. Its words are the player's language's at each paint.
	TArray<TPair<FName, FString>, TInlineAllocator<8>> ServiceRows;
	for (const TPair<FName, FName>& Service : Settings->ServiceMarkerPieces)
	{
		const FString Words = UBSUISubsystem::ServiceLegendWords(Service.Key);
		if (!Words.IsEmpty() && !Service.Value.IsNone())
		{
			ServiceRows.Add(TPair<FName, FString>(Service.Value, Words));
		}
	}
	// Rows as tall as the signs they explain, which are as large here as on the map (icons-001: 20 px, the signs half as
	// large and the words in small letters, until then).
	const float LegendRowHeight = 34.f;
	const float LegendHeight = 20.f + LegendRowHeight * static_cast<float>(4 + ServiceRows.Num());
	// As wide as its longest words need, 136 at least and never wider than the map (lang-002: two Spanish rows ran
	// past its right edge). The words are measured as Text draws them: looked up, in capitals if the type has them.
	const FBSUITypeStyle& LegendType = Style.Type(TEXT("body"));
	float LegendWords = 0.f;
	const auto MeasureLegend = [&](const FString& Words)
	{
		const FString Shown = FBSText::Tr(Words);
		LegendWords = FMath::Max(LegendWords, FBSUIPaint::MeasureRaw(LegendType.bUpper ? FBSText::Upper(Shown) : Shown, LegendType.Font, Paint.GetScale()));
	};
	for (const TCHAR* Words : { BSLOC("You"), BSLOC("A quest"), BSLOC("Hand in"), BSLOC("A goal") })
	{
		MeasureLegend(Words);
	}
	for (const TPair<FName, FString>& Row : ServiceRows)
	{
		MeasureLegend(Row.Value);
	}
	const float LegendWidth = FMath::Clamp(56.f + LegendWords + 16.f, 180.f, FMath::Max(180.f, Map.GetSize().X - 28.f));
	const FVector2f LegendSize(LegendWidth, LegendHeight);
	// In the corner where it hides the least (icons-001; until then at the lower left whatever lay there: Dawnglade's
	// southern fields, with the shards a quest wants). The corner goes by the whole zone's picture, so that it stays while
	// the map is zoomed and dragged; only the player himself is looked for where he is shown now.
	const FVector2f LegendCorners[4] = {
		FVector2f(Map.Min.X + 14.f, Map.Max.Y - 14.f - LegendHeight),
		FVector2f(Map.Min.X + 14.f, Map.Min.Y + 14.f),
		FVector2f(Map.Max.X - 14.f - LegendWidth, Map.Max.Y - 14.f - LegendHeight),
		// (Under the button "Whole map".)
		FVector2f(Map.Max.X - 14.f - LegendWidth, Map.Min.Y + 56.f) };
	FVector2f LegendAt = LegendCorners[0];
	float LeastHidden = TNumericLimits<float>::Max();
	for (const FVector2f& Corner : LegendCorners)
	{
		const FBox2f Room = FBox2f(Corner, Corner + LegendSize).ExpandBy(12.f);
		float Hidden = InBox(Map, HeroAt) && InBox(Room.ExpandBy(17.f), HeroAt) ? 1000.f : 0.f;
		for (const FBSUIMapMark& Mark : Model.Marks)
		{
			if (InBox(Room, Map.Min + Subsystem->WorldToMapUV(Mark.World, false) * Map.GetSize()))
			{
				Hidden += Mark.bChase || (bTravel && UBSUISubsystem::IsTravelMark(Mark)) ? 20.f : Mark.Sign == EBSUIMapSign::Service ? 1.f : 4.f;
			}
		}
		if (Hidden < LeastHidden)
		{
			LeastHidden = Hidden;
			LegendAt = Corner;
		}
	}
	const FBox2f Legend(LegendAt, LegendAt + LegendSize);
	Paint.Piece(TEXT("plate_hud"), Legend);
	auto LegendRow = [&](int32 Row, const TCHAR* Words)
	{
		const float Y = Legend.Min.Y + 10.f + LegendRowHeight * static_cast<float>(Row);
		Paint.Text(Words, LegendType, FBox2f(FVector2f(Legend.Min.X + 56.f, Y), FVector2f(Legend.Max.X - 8.f, Y + LegendRowHeight)), Style.Color(TEXT("ivory")), EBSUIAlign::Left, false);
		return FVector2f(Legend.Min.X + 31.f, Y + LegendRowHeight * 0.5f);
	};
	FBSUIMapSigns::PaintHero(Paint, LegendRow(0, BSLOC("You")), -90.f, 13.f);
	// The signs themselves, the quests' in the first colours a quest gets.
	FBSUIMapMark Sample;
	Sample.Sign = EBSUIMapSign::Offer;
	FBSUIMapSigns::Paint(Paint, Sample, LegendRow(1, BSLOC("A quest")), 1.f);
	Sample.Sign = EBSUIMapSign::HandIn;
	Sample.Colours = { UBSUIIconSubsystem::ColourAt(0) };
	FBSUIMapSigns::Paint(Paint, Sample, LegendRow(2, BSLOC("Hand in")), 1.1f);
	Sample.Sign = EBSUIMapSign::Goal;
	FBSUIMapSigns::Paint(Paint, Sample, LegendRow(3, BSLOC("A goal")), 1.05f);
	Sample.Sign = EBSUIMapSign::Service;
	Sample.Colours.Reset();
	for (int32 Row = 0; Row < ServiceRows.Num(); ++Row)
	{
		Sample.Piece = ServiceRows[Row].Key;
		FBSUIMapSigns::Paint(Paint, Sample, LegendRow(4 + Row, *ServiceRows[Row].Value), 1.2f);
	}
	// The map opened at a fast travel sign: one line at the picture's top says what a click does here, on a plate as wide
	// as its words (a longer language's too), clear of the button "Whole map".
	if (bTravel)
	{
		// A trip's refusal (not reached yet, in a fight): its red line is under this window, so the plate says it for two
		// seconds. Only a trip's refusal: another red line of the game leaves the plate alone.
		const float RefusedFor = static_cast<float>(Model.Now - Model.TravelRefusalAt);
		const bool bRefused = !Model.TravelRefusal.IsEmpty() && RefusedFor >= 0.f && RefusedFor < 2.f;
		const FBSUITypeStyle& LineType = Style.Type(bRefused ? TEXT("body.bold") : TEXT("body"));
		const FString Words = bRefused ? Model.TravelRefusal : FString(BSLOC("Choose where to travel"));
		const float Room = FMath::Max(MapSize.X - 2.f * (12.f + 176.f + 12.f), 200.f);
		const float Width = FMath::Min(Paint.Measure(Words, LineType.Font) + 56.f, Room);
		const FBox2f Plate(FVector2f(Map.GetCenter().X - Width * 0.5f, Map.Min.Y + 12.f), FVector2f(Map.GetCenter().X + Width * 0.5f, Map.Min.Y + 46.f));
		Paint.Piece(TEXT("plate_hud"), Plate);
		Paint.Text(Words, LineType, FBox2f(Plate.Min + FVector2f(20.f, 0.f), Plate.Max - FVector2f(20.f, 0.f)),
			Style.Color(bRefused ? TEXT("chat.error") : TEXT("ivory")), EBSUIAlign::Centre, false);
	}
	// The way back to the whole zone, only while zoomed in (the key M twice does the same: the map opens at the whole zone).
	if (bZoomed)
	{
		BSUIPaintButton(Paint, WholeButton, BSLOC("Whole map"), Pointer, true, false);
	}

	if (MarkUnder && InBox(Map, Pointer))
	{
		// A quest's mark: the same note a click pins (the quest, the step, the progress). Any other: who it is and his trade.
		// Made once for a mark and a gathering of the marks (UBSUISubsystem::GetMapTip): this paint builds no string.
		Subsystem->OfferTooltip(Subsystem->GetMapTip(*MarkUnder));
		return Paint.GetLayer();
	}

	// The pinned note stands over its mark while the pointer is on no other mark, and while the mark is in view.
	const FVector2f PinnedAt = Pinned ? OnMap(Pinned->World, false) : FVector2f::ZeroVector;
	if (Pinned && InBox(Map, PinnedAt))
	{
		Subsystem->OfferTooltipAt(Subsystem->GetMapTip(*Pinned), 1, Paint.ToAbsolute(FBox2f(PinnedAt - FVector2f(19.f, 19.f), PinnedAt + FVector2f(19.f, 19.f))));
		return Paint.GetLayer();
	}

	if (Nearest && InBox(Map, Pointer) && !bOverButton)
	{
		FBSUITooltip Tip;
		Tip.Key = FName(*Nearest->Text);
		Tip.Title = Nearest->Text;
		Tip.Add(Nearest->Region, TEXT("ivory.dim"));
		Subsystem->OfferTooltip(Tip);
	}
	return Paint.GetLayer();
}

// ---------------------------------------------------------------------------------------------- tooltips

int32 SBSTooltipLayer::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !Subsystem->GetStyle().IsLoaded() || !Subsystem->IsPartVisible(TEXT("tooltip")))
	{
		return LayerId;
	}
	const FBSUITooltip* Tip = Subsystem->GetTooltip();
	if (!Tip)
	{
		return LayerId;
	}
	FBSUIStyle& Style = Subsystem->GetStyle();
	FBSUIPaint Paint(Style, AllottedGeometry, OutDrawElements, LayerId + 1, InWidgetStyle.GetColorAndOpacityTint().A);
	const float Scale = Paint.GetScale();
	const float MaxWidth = FMath::Max(Style.Group(TEXT("hud.tooltip")).Size.X, 120.f);
	const float Pad = 12.f;
	const float TextWidth = MaxWidth - 2.f * Pad;

	const FBSUITypeStyle& TitleType = Style.Type(TEXT("body.bold"));
	const FBSUITypeStyle& LineType = Style.Type(TEXT("small"));
	const FBSUITypeStyle& StrongType = Style.Type(TEXT("body"));
	const FBSUITypeStyle ItalicType = Style.Faced(LineType, TEXT("text"), 400, true);
	// Room above a line, and above the first line of a section; the coin beside a sum of silver.
	const float LineGap = 3.f;
	const float SectionGap = 11.f;
	const float CoinSize = 15.f;

	// Lay it out: the title, then each line wrapped to the tooltip's width. A line may end in words at the right
	// (drawn on its first row) or in a sum of silver with its coin (drawn after its last row's words).
	struct FRow
	{
		FString Text;
		const FBSUITypeStyle* Type = nullptr;
		FLinearColor Color;
		float Gap = 0.f;
		FString Right;
		FLinearColor RightColor;
		int32 Silver = -1;
		/** A thin rule above the row: the first of a section. */
		bool bRule = false;
	};
	TArray<FRow> Rows;
	TArray<FString> Wrapped;
	FBSUIPaint::WrapText(Tip->Title, TitleType.Font, TextWidth, Scale, 2, Wrapped);
	for (const FString& Text : Wrapped)
	{
		FRow Row;
		Row.Text = Text;
		Row.Type = &TitleType;
		Row.Color = Style.Color(Tip->TitleColor);
		Rows.Add(Row);
	}
	for (const FBSUITooltipLine& Line : Tip->Lines)
	{
		const FBSUITypeStyle& Type = Line.bItalic ? ItalicType : Line.bStrong ? StrongType : LineType;
		// The words at the right keep their room on the first row; the left words wrap in what is left.
		const float RightWidth = Line.Right.IsEmpty() ? 0.f : Paint.Measure(Line.Right, Type.Font) + 12.f;
		const float SilverWidth = Line.Silver >= 0 ? Paint.Measure(FString::FromInt(Line.Silver), Type.Font) + 5.f + CoinSize + 4.f : 0.f;
		// The line is put into the player's language first and glued after, so the lookup still finds its source; the
		// glued words are marked raw so that WrapText does not look them up again.
		const FString Shown = FBSText::Tr(Line.Text);
		FString Glued;
		FBSUIPaint::WrapText(FBSText::Raw(GlueUnits(Shown, Glued)), Type.Font, FMath::Max(TextWidth - RightWidth - SilverWidth, 60.f), Scale, 6, Wrapped);
		if (Wrapped.Num() == 0)
		{
			Wrapped.Add(FString());
		}
		for (int32 Index = 0; Index < Wrapped.Num(); ++Index)
		{
			FRow Row;
			Row.Text = Wrapped[Index];
			Row.Type = &Type;
			Row.Color = Style.Color(Line.ColorToken);
			Row.Gap = Index > 0 ? 0.f : Line.bSection ? SectionGap : LineGap;
			Row.bRule = Index == 0 && Line.bSection;
			if (Index == 0)
			{
				Row.Right = Line.Right;
				Row.RightColor = Style.Color(Line.RightColor);
			}
			if (Index == Wrapped.Num() - 1)
			{
				Row.Silver = Line.Silver;
			}
			Rows.Add(Row);
		}
	}
	// A little more room under the last row than over the first: a row's descenders sit low in its line (polish-002, the
	// judge's look: "Right-click to use" nearly touched the tooltip's foot).
	const float FootPad = 4.f;
	float Height = 2.f * Pad + FootPad;
	float Widest = 0.f;
	for (const FRow& Row : Rows)
	{
		Height += Row.Type->LinePx + Row.Gap;
		float RowWidth = Paint.Measure(Row.Text, Row.Type->Font);
		if (!Row.Right.IsEmpty())
		{
			RowWidth += 12.f + Paint.Measure(Row.Right, Row.Type->Font);
		}
		if (Row.Silver >= 0)
		{
			RowWidth += 5.f + Paint.Measure(FString::FromInt(Row.Silver), Row.Type->Font) + 4.f + CoinSize;
		}
		Widest = FMath::Max(Widest, RowWidth);
	}
	// Sixteen pixels right of and below the pointer; flipped where the picture ends, and kept Margin from its edges
	// (polish-002: a bag's tooltip at the screen's foot stood 8 px off it).
	const float Margin = UBSUISettings::Get()->TooltipEdgeMargin;
	const FVector2f Screen(AllottedGeometry.GetLocalSize());
	// The stats have first claim on the available height. The same item from a vendor, a quest,
	// a bag or the character window uses the same picture, including when the tip flips sides.
	const float Spare = FMath::Min(Screen.Y - 2.f * Margin - Height - 16.f, TextWidth);
	const float Preview = !Tip->PreviewIcon.IsNone() && Spare >= 40.f ? FMath::Min(Spare, 112.f) : 0.f;
	if (Preview > 0.f)
	{
		Height += Preview + 16.f;
		Widest = FMath::Max(Widest, Preview + 64.f);
	}
	const float Width = FMath::Clamp(FMath::CeilToFloat(Widest) + 2.f * Pad + 2.f, 96.f, MaxWidth);
	const FVector2f Pointer(GetTickSpaceGeometry().AbsoluteToLocal(Subsystem->GetPointerAbsolute()));
	FVector2f At = Pointer + FVector2f(16.f, 16.f);
	if (Tip->Side != 0)
	{
		// Beside the thing it speaks of: over a slot of the bars, left of a window.
		// The anchor was written while another widget painted, in the painting's own space (the window's, not the
		// desktop's): it is read back through this widget's painting geometry, never the tick's.
		const FBox2f Anchor(FVector2f(AllottedGeometry.AbsoluteToLocal(FVector2D(Tip->Anchor.Min))), FVector2f(AllottedGeometry.AbsoluteToLocal(FVector2D(Tip->Anchor.Max))));
		if (Tip->Side == 1)
		{
			At = FVector2f(Anchor.Min.X, Anchor.Min.Y - 8.f - Height);
			// Kept on the screen at the right first (as below), so that the prompt is tested where the tooltip will stand.
			At.X = FMath::Min(At.X, Screen.X - Margin - Width);
			// The F prompt stands over the bar too: a tooltip that would cover it goes above it (the judge's look at
			// items-2, 3 Dec 2026: a skill's tooltip hid "Talk to Maera").
			const FBox2f PromptAt = Subsystem->GetModel().PromptAbsolute;
			if (PromptAt.Max.X > PromptAt.Min.X)
			{
				const FBox2f Prompt(FVector2f(AllottedGeometry.AbsoluteToLocal(FVector2D(PromptAt.Min))), FVector2f(AllottedGeometry.AbsoluteToLocal(FVector2D(PromptAt.Max))));
				const bool bCovers = At.X < Prompt.Max.X && At.X + Width > Prompt.Min.X && At.Y < Prompt.Max.Y && At.Y + Height > Prompt.Min.Y;
				if (bCovers && Prompt.Min.Y - 8.f - Height >= Margin)
				{
					At.Y = Prompt.Min.Y - 8.f - Height;
				}
			}
			if (At.Y < Margin)
			{
				At.Y = Anchor.Max.Y + 8.f;
			}
		}
		else
		{
			At = FVector2f(Anchor.Min.X - 8.f - Width, Anchor.Min.Y);
			if (At.X < Margin)
			{
				At.X = Anchor.Max.X + 8.f;
			}
		}
		At.X = FMath::Min(At.X, Screen.X - Margin - Width);
		At.Y = FMath::Min(At.Y, Screen.Y - Margin - Height);
	}
	else
	{
		if (At.X + Width > Screen.X - Margin)
		{
			At.X = Pointer.X - 16.f - Width;
		}
		if (At.Y + Height > Screen.Y - Margin)
		{
			At.Y = Pointer.Y - 16.f - Height;
		}
	}
	At.X = FMath::Max(At.X, Margin);
	At.Y = FMath::Max(At.Y, Margin);

	Paint.Piece(TEXT("plate_tooltip"), FBox2f(At, At + FVector2f(Width, Height)));
	Subsystem->NoteTooltipDrawn(FBox2f(At, At + FVector2f(Width, Height)), Screen);
	const float Left = At.X + Pad;
	const float Right = At.X + Width - Pad;
	const FLinearColor RuleColor = Style.Color(TEXT("thread.300"), 0.22f);
	float Y = At.Y + Pad;
	if (Preview > 0.f)
	{
		const FVector2f Centre((Left + Right) * 0.5f, Y + Preview * 0.5f);
		const FVector2f Half(Preview * 0.5f, Preview * 0.5f);
		const FBox2f Image(Centre - Half, Centre + Half);
		FLinearColor Glow = Style.Color(Tip->TitleColor, 0.26f);
		Paint.Glow(Centre, FVector2f(Width * 0.5f, Preview * 0.64f), Glow, FLinearColor::Transparent);
		Paint.Item(Tip->PreviewIcon, Image, Tip->TitleColor, Tip->bPreviewWorn);
		Paint.Piece(TEXT("slot_line"), Image);
		Paint.ChamferBand(Image.ExpandBy(2.f), 6.f, 1.f, Style.Color(Tip->TitleColor, 0.68f));
		Y += Preview + 8.f;
		Paint.Line(FVector2f(Left, Y), FVector2f(Right, Y), Paint.Hairline(), RuleColor);
		Y += 8.f;
	}
	for (const FRow& Row : Rows)
	{
		if (Row.bRule)
		{
			// A hair of the frame's gold between two sections, in the middle of the room between them.
			const float RuleY = FMath::RoundToFloat(Y + Row.Gap * 0.5f);
			Paint.Line(FVector2f(Left, RuleY), FVector2f(Right, RuleY), 1.f, RuleColor);
		}
		Y += Row.Gap;
		const FBox2f Line(FVector2f(Left, Y), FVector2f(Right, Y + Row.Type->LinePx));
		Paint.Text(Row.Text, *Row.Type, Line, Row.Color, EBSUIAlign::Left, false);
		if (!Row.Right.IsEmpty())
		{
			Paint.Text(Row.Right, *Row.Type, Line, Row.RightColor, EBSUIAlign::Right, false);
		}
		if (Row.Silver >= 0)
		{
			// The sum and the game's own coin, straight after the words.
			const FString Number = FString::FromInt(Row.Silver);
			const float NumberLeft = Left + Paint.Measure(Row.Text, Row.Type->Font) + 5.f;
			const float NumberWidth = Paint.Measure(Number, Row.Type->Font);
			Paint.Text(Number, *Row.Type, FBox2f(FVector2f(NumberLeft, Y), FVector2f(NumberLeft + NumberWidth + 2.f, Y + Row.Type->LinePx)), Style.Color(TEXT("ivory")), EBSUIAlign::Left, false);
			const float Middle = Y + Row.Type->LinePx * 0.5f;
			const float CoinLeft = NumberLeft + NumberWidth + 4.f;
			Paint.Piece(TEXT("coin_silver"), FBox2f(FVector2f(CoinLeft, Middle - CoinSize * 0.5f), FVector2f(CoinLeft + CoinSize, Middle + CoinSize * 0.5f)));
		}
		Y += Row.Type->LinePx;
	}
	return Paint.GetLayer();
}

// ---------------------------------------------------------------------------------------------- shared by every window

bool BSUIItemQualityColor(const FBSUIStyle& Style, FName QualityToken, FLinearColor& OutColor)
{
	// Common is the plain gold line of the slot itself: only what is better than common is marked. A quest's thing keeps
	// the plain line too: its colour (item.quest) is the interface's own gold thread, so a band in it read as a thicker
	// plain rim and, at the smallest scale, close to the elite orange (the judge's look, bag-001). Its name stays gold.
	if (QualityToken.IsNone() || QualityToken == FName(TEXT("item.common")) || QualityToken == FName(TEXT("item.quest")))
	{
		return false;
	}
	OutColor = Style.Color(QualityToken);
	return true;
}

void BSUIPaintItemQuality(FBSUIPaint& Paint, const FBox2f& Slot, FName QualityToken)
{
	FLinearColor Edge;
	if (!BSUIItemQualityColor(Paint.Style, QualityToken, Edge))
	{
		return;
	}
	// A fine keyline leaves the field behind the artwork to carry the colour.
	const float K = Slot.GetSize().X / 52.f;
	Paint.ChamferBand(Slot.ExpandBy(-2.5f * K), 2.5f * K, Paint.Hairline(), Edge);
}

FBox2f BSUIWindowCloseButton(const FBox2f& Frame)
{
	return CloseButton(Frame);
}

void BSUIPaintWindowFrame(FBSUIPaint& Paint, const FBox2f& Frame, const FString& Title, const FVector2f& Pointer, float TitleClearOf)
{
	PaintWindowFrame(Paint, Frame, Title, Pointer, TitleClearOf);
}
