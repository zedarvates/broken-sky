// The skills window (key P) and the action bar's mouse. The layout they change is
// BSUIActionBar.cpp's.
//
// The bar: a click uses a place when the left button is let go over the place it went down on, so that a drag
// never fires a skill. Pressed and moved more than BarDragPixels, the place is dragged instead: let go on another
// place, the two swap (or it moves to an empty one); let go on nothing, the place is cleared. Nothing is dragged
// while a cast runs.

#include "SBSHud.h"
#include "BSText.h"
#include "BSUISettings.h"
#include "BSCombatComponent.h"
#include "GameFramework/Character.h"
#include "Framework/Application/SlateApplication.h"

namespace
{
	bool SkillsInBox(const FBox2f& Rect, const FVector2f& Point)
	{
		return Point.X >= Rect.Min.X && Point.X < Rect.Max.X && Point.Y >= Rect.Min.Y && Point.Y < Rect.Max.Y;
	}

	float SkillsDragPixels()
	{
		return FMath::Max(UBSUISettings::Get()->BarDragPixels, 1.f);
	}
}

// ---------------------------------------------------------------------------------------------- the action bar's mouse

int32 SBSActionBar::PlaceAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	const int32 Count = Subsystem ? FMath::Min(Group.RepeatCount, Subsystem->GetModel().Slots.Num()) : 0;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (SkillsInBox(SlotRect(Group, Index), Local))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

FReply SBSActionBar::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !WantsPaint(Subsystem->GetModel()))
	{
		return FReply::Unhandled();
	}
	const FBSUIGroup& Group = Subsystem->GetStyle().Group(GroupName);
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	if (!IsSolidAt(Group, Local))
	{
		return FReply::Unhandled();
	}
	const int32 Place = MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton ? PlaceAt(Group, Local) : INDEX_NONE;
	if (Place != INDEX_NONE)
	{
		// Nothing is used yet: the release decides between a click and a drag.
		PressedPlace = Place;
		PressedLocal = Local;
		bDragging = false;
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}
	// A click on the bar never reaches the world.
	return FReply::Handled();
}

FReply SBSActionBar::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || PressedPlace == INDEX_NONE)
	{
		return FReply::Unhandled();
	}
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	if (!bDragging && FVector2f::Distance(Local, PressedLocal) > SkillsDragPixels())
	{
		// A drag from here on, even when it is refused (an empty place, a cast running): the release uses nothing.
		bDragging = true;
		Subsystem->BeginBarDrag(PressedPlace);
	}
	if (bDragging)
	{
		Subsystem->MoveBarDrag(FVector2f(MouseEvent.GetScreenSpacePosition()));
	}
	return FReply::Handled();
}

FReply SBSActionBar::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || PressedPlace == INDEX_NONE || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return SBSHudPart::OnMouseButtonUp(MyGeometry, MouseEvent);
	}
	const FBSUIGroup& Group = Subsystem->GetStyle().Group(GroupName);
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	const int32 From = PressedPlace;
	const bool bWasDrag = bDragging;
	PressedPlace = INDEX_NONE;
	bDragging = false;
	if (bWasDrag)
	{
		if (Subsystem->GetModel().BarDragFrom == From)
		{
			Subsystem->EndBarDrag(FVector2f(MouseEvent.GetScreenSpacePosition()));
		}
	}
	else if (PlaceAt(Group, Local) == From)
	{
		// A click: the place is used on the release.
		Subsystem->PressSlot(From, false);
	}
	return FReply::Handled().ReleaseMouseCapture();
}

void SBSActionBar::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	SBSHudPart::OnMouseCaptureLost(CaptureLostEvent);
	if (PressedPlace != INDEX_NONE)
	{
		PressedPlace = INDEX_NONE;
		bDragging = false;
		if (UBSUISubsystem* Subsystem = Owner.Get())
		{
			Subsystem->CancelBarDrag();
		}
	}
}

// ---------------------------------------------------------------------------------------------- the skills window

namespace
{
	FString RacialEffect(const FBSRaceSpec& Race)
	{
		if (Race.TraitCritChance > 0.f)
		{
			return BSFMT("Critical chance +{N}%", { TEXT("N"), FMath::RoundToInt(100.f * Race.TraitCritChance) });
		}
		if (Race.TraitHoldsShorter > 0.f)
		{
			return BSFMT("Control duration −{N}%", { TEXT("N"), FMath::RoundToInt(100.f * Race.TraitHoldsShorter) });
		}
		if (Race.TraitHealingTaken > 0.f)
		{
			return BSFMT("Healing received +{N}%", { TEXT("N"), FMath::RoundToInt(100.f * Race.TraitHealingTaken) });
		}
		if (Race.TraitHealth > 0.f)
		{
			return BSFMT("Max health +{N}%", { TEXT("N"), FMath::RoundToInt(100.f * Race.TraitHealth) });
		}
		if (Race.TraitDamageTakenLess > 0.f)
		{
			return BSFMT("Damage taken −{N}%", { TEXT("N"), FMath::RoundToInt(100.f * Race.TraitDamageTakenLess) });
		}
		if (Race.TraitRegen > 0.f)
		{
			return BSFMT("Out-of-combat regen +{N}%", { TEXT("N"), FMath::RoundToInt(100.f * Race.TraitRegen) });
		}
		return Race.TraitDoes;
	}

	struct FBookEntry
	{
		FName Id;
		FString Name;
		FName Icon;
		bool bKnown;
		int32 Level;
		FString Detail;
		int32 SkillIndex = INDEX_NONE;
		FString Effect = FString();
		bool bSpellbook = false;
	};

	struct FSkillBook
	{
		static constexpr int32 PageSize = 10;
		struct FTab
		{
			FString Name;
			FName Icon;
		};
		TArray<FTab> Tabs;
		TArray<FBookEntry> Entries;
		int32 Tab;
		int32 Page;
		int32 Pages;
		FVector2f Size;

		FSkillBook(const UBSUISubsystem& UI, FVector2f InSize, int32 WantedTab, int32 WantedPage)
			: Size(InSize)
		{
			const ACharacter* Hero = UI.GetHero();
			const UBSCombatComponent* Combat = Hero ? Hero->FindComponentByClass<UBSCombatComponent>() : nullptr;
			const FBSSkillTree* Tree = Combat ? Combat->GetTree() : nullptr;
			const auto& Icons = UBSUISettings::Get()->SkillIcons;
			Tabs.Add(FTab{BSLOC("Passives"), TEXT("icon_ui_character")});
			if (Tree)
			{
				for (const auto& Branch : Tree->Branches)
				{
					const FName Key(*(Tree->ClassId.ToString() + TEXT(".") + Branch.Key.ToString()));
					const FName* Icon = Icons.Find(Key);
					Tabs.Add(FTab{Branch.Value, Icon ? *Icon : FName(TEXT("icon_ui_trainer"))});
				}
			}
			Tabs.Add(FTab{BSLOC("General"), TEXT("icon_ui_book")});
			Tab = Tabs.IsValidIndex(WantedTab) ? WantedTab : 0;
			const bool bGeneral = Tab == Tabs.Num() - 1;
			const FName Branch = Tab && !bGeneral ? Tree->Branches[Tab - 1].Key : NAME_None;
			const FBSRaceSpec* Race = Tab == 0 && Combat ? Combat->GetRace() : nullptr;
			if (Race && !Race->TraitName.IsEmpty())
			{
				const FName* TraitIcon = Icons.Find(Race->TraitId);
				Entries.Add(FBookEntry{Race->TraitId, Race->TraitName, TraitIcon ? *TraitIcon : FName(TEXT("icon_ui_character")), true, 1, Race->TraitDoes, INDEX_NONE, RacialEffect(*Race)});
			}

			// A talent may modify a shared button, or link two buttons in a combo.
			TSet<FName> Related;
			if (Tree && !bGeneral)
			{
				for (const FBSTreeNode& Node : Tree->Nodes)
				{
					if (!Tab ? Node.Kind != EBSTreeNodeKind::Talent : Node.Branch != Branch)
					{
						continue;
					}
					if (Node.Kind == EBSTreeNodeKind::Skill)
					{
						Related.Add(Node.Id);
						continue;
					}
					const FName* TalentIcon = Icons.Find(Node.Id);
					Entries.Add(FBookEntry{Node.Id, Node.Name, TalentIcon ? *TalentIcon : FName(TEXT("icon_ui_trainer")), Combat->HoldsNode(Node.Id), Node.Level, Node.Does});
					if (!Tab)
					{
						continue;
					}
					Related.Add(Node.Of);
					for (FName Required : Node.Requires)
					{
						Related.Add(Required);
					}
					for (const FBSSkillChange& Change : Node.Changes)
					{
						Related.Add(Change.SkillId);
					}
					for (const FBSEmpowerRule& Rule : Node.Empowers)
					{
						Related.Add(Rule.After);
						Related.Add(Rule.Next);
					}
				}
			}
			const auto& Rows = UI.GetModel().SkillRows;
			for (int32 Index = 0; Tab && Index < Rows.Num(); ++Index)
			{
				const FBSUISkillRow& Row = Rows[Index];
				if (bGeneral || Related.Contains(Row.SkillId))
				{
					const FBSTreeNode* Node = Tree ? Tree->FindNode(Row.SkillId) : nullptr;
					const bool bBook = Node && !Node->bInGame && Node->Kind == EBSTreeNodeKind::Skill && Node->CostSilver > 0;
					Entries.Add(FBookEntry{Row.SkillId, Row.Name, Row.Icon, Row.bKnown, Row.Level, FString(), Index, FString(), bBook});
				}
			}
			if (Tree && bGeneral)
			{
				for (const FBSTreeNode& Node : Tree->Nodes)
				{
					if (Node.Kind == EBSTreeNodeKind::Rank && Node.Branch.IsNone())
					{
						Entries.Add(FBookEntry{Node.Id, Node.Name, TEXT("icon_ui_book"), Combat->HoldsNode(Node.Id), Node.Level, Node.Does});
					}
				}
			}
			Pages = FMath::Max(1, FMath::DivideAndRoundUp(Entries.Num(), PageSize));
			Page = FMath::Clamp(WantedPage, 0, Pages - 1);
		}

		FBox2f TabRect(int32 Index) const
		{
			const float Pitch = FMath::Min(56.f, (Size.Y - 120.f) / Tabs.Num());
			const FVector2f Min(Size.X - 58.f, 66.f + Index * Pitch);
			return FBox2f(Min, Min + FVector2f(42.f, Pitch - 6.f));
		}

		FBox2f Cell(int32 Index) const
		{
			const float Width = (Size.X - 86.f) * 0.5f;
			const float Height = (Size.Y - 172.f) / 5.f;
			const FVector2f Min(18.f + (Index % 2) * Width, 98.f + (Index / 2) * Height);
			return FBox2f(Min, Min + FVector2f(Width - 4.f, Height - 4.f));
		}

		FBox2f Arrow(int32 Direction) const
		{
			const FVector2f Centre(Size.X * 0.5f - 22.f + Direction * 62.f, Size.Y - 59.f);
			const FVector2f Half(16.f, 14.f);
			return FBox2f(Centre - Half, Centre + Half);
		}

		int32 Count() const { return FMath::Min(PageSize, Entries.Num() - Page * PageSize); }
		const FBookEntry& Entry(int32 Index) const { return Entries[Page * PageSize + Index]; }
	};
}

bool SBSSkillsWindow::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return SkillsInBox(FBox2f(FVector2f::ZeroVector, Group.Size), Local);
}

void SBSSkillsWindow::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	FBSUIStyle& Style = Paint.Style;

	// It comes up in a sixth of a second, as the other windows do: fading in, rising twelve pixels.
	const float Opening = FMath::Clamp(static_cast<float>(Model.Now - Model.SkillsChanged) / 0.16f, 0.f, 1.f);
	const float Inverse = 1.f - Opening;
	Paint.Alpha *= Opening;
	Paint.Origin = FVector2f(0.f, 12.f * Inverse * Inverse * Inverse);

	const FBox2f Frame(FVector2f::ZeroVector, Group.Size);
	BSUIPaintWindowFrame(Paint, Frame, BSLOC("Skills"), Pointer);

	const FSkillBook Book(*Subsystem, Group.Size, BookTab, BookPage);
	const auto& Small = Style.Type(TEXT("small"));
	const auto& Bold = Style.Type(TEXT("body.bold"));
	const auto Gold = Style.Color(TEXT("thread.400"));
	const auto Ink = Style.Color(TEXT("ivory"));
	const auto Dim = Style.Color(TEXT("ivory.dim"));

	for (int32 Index = 0; Index < Book.Tabs.Num(); ++Index)
	{
		const FBox2f Rect = Book.TabRect(Index);
		const bool bHover = !bDragging && SkillsInBox(Rect, Pointer);
		if (bHover)
		{
			FBSUITooltip Tip;
			Tip.Key = FName(*Book.Tabs[Index].Name);
			Tip.Title = Book.Tabs[Index].Name;
			Tip.Anchor = Paint.ToAbsolute(Rect);
			Tip.Side = 2;
			Subsystem->OfferTooltip(Tip);
		}
		Paint.Piece(TEXT("slot_normal"), Rect);
		if (Index == Book.Tab)
		{
			Paint.Fill(Rect, Style.Color(TEXT("thread.400"), 0.28f));
		}
		Paint.Piece(Index == Book.Tab || bHover ? TEXT("slot_line_hover") : TEXT("slot_line"), Rect);
		const float Brightness = Index == Book.Tab || bHover ? 1.f : 0.72f;
		Paint.Piece(Book.Tabs[Index].Icon, Rect.ExpandBy(-4.f), FLinearColor(Brightness, Brightness, Brightness));
	}
	Paint.Text(Book.Tabs[Book.Tab].Name, Bold, FBox2f(FVector2f(18.f, 60.f), FVector2f(Group.Size.X - 68.f, 94.f)), Gold, EBSUIAlign::Centre, true);
	for (int32 Index = 0; Index < Book.Count(); ++Index)
	{
		const auto& Entry = Book.Entry(Index);
		const FBox2f Rect = Book.Cell(Index);
		const bool bHover = !bDragging && SkillsInBox(Rect, Pointer);
		Paint.Fill(Rect, Style.Color(TEXT("thread.400"), bHover ? 0.14f : 0.035f));
		const FVector2f Start(Rect.Min.X + 4.f, Rect.GetCenter().Y - 19.f);
		const FBox2f Icon(Start, Start + FVector2f(38.f, 38.f));
		Paint.Piece(TEXT("slot_normal"), Icon);
		const float Alpha = bDragging && Entry.Id == PressedSkill ? 0.35f : 1.f;
		Paint.Piece(Entry.Icon, Icon.ExpandBy(-3.f), Entry.bKnown ? FLinearColor(1.f, 1.f, 1.f, Alpha) : FLinearColor(0.35f, 0.35f, 0.38f));
		if (!Entry.bKnown)
		{
			Paint.Piece(TEXT("icon_lock"), Icon.ExpandBy(-9.f));
		}
		Paint.Piece(bHover ? TEXT("slot_line_hover") : TEXT("slot_line"), Icon);
		const float X = Icon.Max.X + 5.f;
		const float Y = Rect.GetCenter().Y;
		TArray<FString> Lines;
		FBSUIPaint::WrapText(Entry.Name, Small.Font, Rect.Max.X - X, Paint.GetScale(), 2, Lines);
		TArray<FString> StatusLines;
		if (!Entry.Effect.IsEmpty())
		{
			FBSUIPaint::WrapText(Entry.Effect, Small.Font, Rect.Max.X - X, Paint.GetScale(), 2, StatusLines);
		}
		else
		{
			StatusLines.Add(Entry.bKnown ? FString(BSLOC("Learned")) : BSFMT("Level {Level}", { TEXT("Level"), Entry.Level }));
		}
		float Top = Y - (Lines.Num() + StatusLines.Num()) * Small.LinePx * 0.5f;
		for (const FString& Line : Lines)
		{
			Paint.Text(Line, Small, FBox2f(FVector2f(X, Top), FVector2f(Rect.Max.X, Top + Small.LinePx)), Entry.bKnown ? Ink : Dim, EBSUIAlign::Left, true);
			Top += Small.LinePx;
		}
		for (const FString& Status : StatusLines)
		{
			Paint.Text(Status, Small, FBox2f(FVector2f(X, Top), FVector2f(Rect.Max.X, Top + Small.LinePx)), Entry.bKnown ? Style.Color(TEXT("ok")) : Dim, EBSUIAlign::Left, true);
			Top += Small.LinePx;
		}
		if (bHover)
		{
			FBSUITooltip Tip;
			if (Entry.SkillIndex == INDEX_NONE || !Subsystem->BuildSkillTooltip(Entry.Id, Tip))
			{
				Tip.Key = Entry.Id;
				Tip.Title = Entry.Name;
				Tip.Add(Entry.Detail);
			}
			if (!Entry.bKnown)
			{
				Tip.Add(BSFMT("Level {Level}, at your class trainer", { TEXT("Level"), Entry.Level }));
				if (Entry.bSpellbook)
				{
					Tip.Add(BSLOC("Buy this book from your class trainer to learn the spell immediately."));
				}
			}
			Tip.Side = 2;
			Tip.Anchor = Paint.ToAbsolute(FBox2f(FVector2f(0.f, Rect.Min.Y), FVector2f(Group.Size.X, Rect.Max.Y)));
			Subsystem->OfferTooltip(Tip);
		}
	}
	if (Book.Pages > 1)
	{
		for (int32 Direction : {-1, 1})
		{
			const FBox2f Rect = Book.Arrow(Direction);
			Paint.Piece(TEXT("slot_line"), Rect);
			Paint.Text(Direction < 0 ? TEXT("<") : TEXT(">"), Bold, Rect, Book.Page + Direction >= 0 && Book.Page + Direction < Book.Pages ? Gold : Dim, EBSUIAlign::Centre);
		}
		Paint.Text(FString::Printf(TEXT("%d / %d"), Book.Page + 1, Book.Pages), Small, FBox2f(Book.Arrow(-1).Max - FVector2f(0.f, 28.f), Book.Arrow(1).Min + FVector2f(0.f, 28.f)), Ink, EBSUIAlign::Centre);
	}
	if (Book.Tab)
	{
		Paint.Text(BSLOC("Drag a learned skill onto the action bar."), Small, FBox2f(FVector2f(18.f, Group.Size.Y - 40.f), Group.Size - FVector2f(18.f, 12.f)), Dim, EBSUIAlign::Centre, true);
	}

	// The skill being dragged follows the pointer, as a thing from the bag does.
	if (bDragging && Model.SkillRows.IsValidIndex(PressedRow))
	{
		const FVector2f Half(20.f, 20.f);
		Paint.Origin = FVector2f::ZeroVector;
		Paint.Piece(Model.SkillRows[PressedRow].Icon, FBox2f(Pointer - Half, Pointer + Half));
	}
}

FReply SBSSkillsWindow::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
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
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Handled();
	}
	if (SkillsInBox(BSUIWindowCloseButton(FBox2f(FVector2f::ZeroVector, Group.Size)), Local))
	{
		Subsystem->SetWindowOpen(TEXT("skills"), false);
		return FReply::Handled();
	}
	const FSkillBook Book(*Subsystem, Group.Size, BookTab, BookPage);
	for (int32 Index = 0; Index < Book.Tabs.Num(); ++Index)
	{
		if (SkillsInBox(Book.TabRect(Index), Local))
		{
			BookTab = Index;
			BookPage = 0;
			return FReply::Handled();
		}
	}
	for (int32 Direction : {-1, 1})
	{
		if (Book.Pages > 1 && SkillsInBox(Book.Arrow(Direction), Local))
		{
			BookPage = FMath::Clamp(Book.Page + Direction, 0, Book.Pages - 1);
			return FReply::Handled();
		}
	}
	for (int32 Index = 0; Index < Book.Count(); ++Index)
	{
		const auto& Entry = Book.Entry(Index);
		if (SkillsInBox(Book.Cell(Index), Local) && Entry.SkillIndex != INDEX_NONE && Entry.bKnown)
		{
			PressedRow = Entry.SkillIndex;
			PressedSkill = Entry.Id;
			PressedLocal = Local;
			bDragging = false;
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
	}
	return FReply::Handled();
}

FReply SBSSkillsWindow::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (PressedRow == INDEX_NONE)
	{
		return FReply::Unhandled();
	}
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	if (!bDragging && FVector2f::Distance(Local, PressedLocal) > SkillsDragPixels())
	{
		bDragging = true;
	}
	return FReply::Handled();
}

FReply SBSSkillsWindow::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || PressedRow == INDEX_NONE || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return SBSHudPart::OnMouseButtonUp(MyGeometry, MouseEvent);
	}
	const int32 Row = PressedRow;
	const bool bWasDrag = bDragging;
	PressedRow = INDEX_NONE;
	bDragging = false;
	const TArray<FBSUISkillRow>& Rows = Subsystem->GetModel().SkillRows;
	if (bWasDrag && Rows.IsValidIndex(Row) && Rows[Row].SkillId == PressedSkill && Rows[Row].bKnown)
	{
		// Let go on a place of the bar: the skill goes there (what was there goes away; the bar shows a skill twice
		// if the player wants it twice).
		const int32 Place = Subsystem->BarPlaceAtAbsolute(FVector2f(MouseEvent.GetScreenSpacePosition()));
		if (Place != INDEX_NONE)
		{
			Subsystem->PutSkillOnBar(Rows[Row].SkillId, Place);
		}
	}
	return FReply::Handled().ReleaseMouseCapture();
}

void SBSSkillsWindow::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	SBSHudPart::OnMouseCaptureLost(CaptureLostEvent);
	PressedRow = INDEX_NONE;
	bDragging = false;
}
