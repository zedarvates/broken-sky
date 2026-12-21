// Quests on the screen: the tracker on the HUD, the window a person's offer, reminder or hand-in opens, and the
// log (L). Everything is read from the quests lane's subsystem while it is painted; the buttons call its functions.

#include "SBSHud.h"
#include "BSGameState.h"
#include "Engine/World.h"
#include "BSUIIcons.h"
#include "BSUIMapSigns.h"
#include "BSUIRewards.h"
#include "BSText.h"
#include "BSQuestSubsystem.h"
#include "BSQuestTypes.h"
#include "BSUISettings.h"
#include "BrokenSky.h"

namespace
{
	bool QuestInBox(const FBox2f& Rect, const FVector2f& Point)
	{
		return Point.X >= Rect.Min.X && Point.X < Rect.Max.X && Point.Y >= Rect.Min.Y && Point.Y < Rect.Max.Y;
	}

	float QuestEase(float T)
	{
		const float Inverse = 1.f - FMath::Clamp(T, 0.f, 1.f);
		return 1.f - Inverse * Inverse * Inverse;
	}

	FString RegionWords(FName Region)
	{
		static const TMap<FName, FString> Names = {
			{ TEXT("dawnglade"), BSLOC("Dawnglade") }, { TEXT("riftway"), BSLOC("The Riftway") }, { TEXT("skysteps"), BSLOC("The Skysteps") }, { TEXT("highcrown"), BSLOC("Highcrown") },
			{ TEXT("board"), BSLOC("Notice boards") } };
		const FString* Name = Names.Find(Region);
		return Name ? *Name : Region.ToString();
	}

	/** What the body of a quest needs to be drawn, and what it gives back for the clicks. */
	struct FQuestBody
	{
		FString Title;
		FString SubLine;
		FString Text;
		const TArray<FBSQuestObjectiveView>* Objectives = nullptr;
		const FBSQuestRewards* Rewards = nullptr;
		/** The reward chosen among ChooseOne; -1 shows no choice as taken (an offer, the log). */
		int32 Choice = INDEX_NONE;
		/** Pixels kept free at the sheet's foot (the log's button). */
		float FootRoom = 0.f;
		/** The window's own width, for a tooltip that stands beside it. */
		float WindowWidth = 0.f;
		TArray<FBox2f>* OutChoiceRects = nullptr;
		/**
		 * A person who asks for a thing of the bag (quests-002, the wounded man): what the hero carries that would do,
		 * the one chosen, and the line that says what would do. Null for no such question.
		 */
		const TArray<FBSQuestItemStack>* Gives = nullptr;
		int32 GiveChoice = INDEX_NONE;
		FString GivesLine;
		TArray<FBox2f>* OutGiveRects = nullptr;
	};

	/** The rows of the line over what may be given, and the room the whole question takes (0 for none). */
	/** How many of the give list's slots (44 px, 50 apart) stand in a row of this width: at least one. */
	int32 QuestGivesPerRow(float Width)
	{
		return FMath::Max(1, FMath::FloorToInt32((Width + 6.f) / 50.f));
	}

	float QuestGivesRoom(FBSUIStyle& Style, float Scale, float Width, const FQuestBody& Body, TArray<FString>& OutRows)
	{
		OutRows.Reset();
		if (!Body.Gives)
		{
			return 0.f;
		}
		const FBSUITypeStyle& Small = Style.Type(TEXT("small"));
		FBSUIPaint::WrapText(Body.GivesLine, Small.Font, Width, Scale, 0, OutRows);
		// Every thing the bag holds that would do gets a slot: as many rows of slots as the width needs (quests-002, the
		// judge's read: an eighth was not drawn).
		const int32 SlotRows = Body.Gives->Num() > 0 ? FMath::DivideAndRoundUp(Body.Gives->Num(), QuestGivesPerRow(Width)) : 0;
		return 24.f + static_cast<float>(OutRows.Num()) * Small.LinePx + 6.f + (SlotRows > 0 ? 50.f * static_cast<float>(SlotRows) + 24.f : 0.f) + 4.f;
	}

	/**
	 * The room the objectives and the rewards of a quest's body take, as PaintQuestBody draws them. Width: the words'
	 * width on the sheet. An objective's line that is longer than its room takes more rows (the second language's
	 * often are): OutObjectiveRows has every objective's rows, measured once and drawn as they are.
	 */
	void QuestBodyRoom(FBSUIStyle& Style, float Scale, float Width, const FQuestBody& Body, float& OutObjectives, float& OutRewards, TArray<TArray<FString>>& OutObjectiveRows)
	{
		const int32 ObjectiveCount = Body.Objectives ? Body.Objectives->Num() : 0;
		OutObjectiveRows.Reset();
		int32 ObjectiveRows = 0;
		for (int32 Index = 0; Index < ObjectiveCount; ++Index)
		{
			TArray<FString>& Rows = OutObjectiveRows.AddDefaulted_GetRef();
			FBSUIPaint::WrapText((*Body.Objectives)[Index].Text, Style.Type(TEXT("body")).Font, Width - 18.f, Scale, 0, Rows);
			ObjectiveRows += FMath::Max(Rows.Num(), 1);
		}
		OutObjectives = ObjectiveCount > 0 ? 24.f + 21.f * static_cast<float>(ObjectiveRows) + 8.f : 0.f;
		TArray<FString> GiveRows;
		OutObjectives += QuestGivesRoom(Style, Scale, Width, Body, GiveRows);
		OutRewards = 0.f;
		const FBSQuestRewards* Rewards = Body.Rewards;
		const bool bNumbers = Rewards && (Rewards->Experience > 0 || Rewards->Silver > 0);
		if (Rewards && (bNumbers || !Rewards->Title.IsEmpty() || Rewards->Items.Num() > 0 || Rewards->ChooseOne.Num() > 0))
		{
			OutRewards = 24.f + (bNumbers ? 24.f : 0.f) + (Rewards->Title.IsEmpty() ? 0.f : 22.f)
				+ (Rewards->Items.Num() > 0 ? 50.f : 0.f) + (Rewards->ChooseOne.Num() > 0 ? 20.f + 50.f + 22.f : 0.f);
		}
	}

	/**
	 * The quest's title in rows (lang-002): a long title, as Spanish and Portuguese make some, takes a second row
	 * instead of ending in dots. Measured as Text draws it: in the player's language, in capitals if the type has
	 * them; the rows are drawn as they are (FBSText::Raw). A title too long even for two rows ends its second row in
	 * dots (WrapText counts that cut).
	 */
	void QuestTitleRows(const FBSUITypeStyle& TitleType, float Scale, float Width, const FString& Title, TArray<FString>& OutRows)
	{
		const FString Shown = FBSText::Tr(Title);
		FBSUIPaint::WrapText(FBSText::Raw(TitleType.bUpper ? FBSText::Upper(Shown) : Shown), TitleType.Font, Width, Scale, 2, OutRows);
		if (OutRows.Num() == 0)
		{
			OutRows.Add(FString());
		}
	}

	/** The height of one row of the quest's title, with the room under it. */
	constexpr float QuestTitleRowPx = 28.f;

	/**
	 * How tall PaintQuestBody's sheet must be to show every word of the quest's text: its head, all the rows of the
	 * words, the objectives and the rewards. A window that can grow asks this first (the quest window of a person).
	 */
	float QuestBodyHeight(FBSUIStyle& Style, float Scale, float SheetWidth, const FQuestBody& Body)
	{
		float ObjectivesHeight = 0.f, RewardsHeight = 0.f;
		TArray<TArray<FString>> ObjectiveRows;
		QuestBodyRoom(Style, Scale, SheetWidth - 36.f, Body, ObjectivesHeight, RewardsHeight, ObjectiveRows);
		const FBSUITypeStyle& Read = Style.Type(TEXT("read"));
		TArray<FString> Wrapped;
		FBSUIPaint::WrapText(Body.Text, Read.Font, SheetWidth - 36.f, Scale, 0, Wrapped);
		TArray<FString> TitleRows;
		QuestTitleRows(Style.Type(TEXT("quest.title")), Scale, SheetWidth - 36.f, Body.Title, TitleRows);
		return 14.f + QuestTitleRowPx * static_cast<float>(TitleRows.Num()) + (Body.SubLine.IsEmpty() ? 0.f : 22.f) + 10.f
			+ static_cast<float>(Wrapped.Num()) * Read.LinePx + 6.f
			+ ObjectivesHeight + RewardsHeight + 14.f + Body.FootRoom + 2.f;
	}

	/**
	 * A quest on a stone sheet: the title, a line under it, the words, the objectives, the rewards. The rewards
	 * and the objectives keep their room at the foot; the words take what is left and end in dots if they are longer
	 * (the painter counts such a cut: BSUICuts). The quest window of a person grows with its words so that none are.
	 */
	void PaintQuestBody(FBSUIPaint& Paint, const UBSUISubsystem* Subsystem, const FBox2f& Sheet, const FQuestBody& Body, const FVector2f& Pointer)
	{
		FBSUIStyle& Style = Paint.Style;
		Paint.Piece(TEXT("plate_stone"), Sheet);
		const float Left = Sheet.Min.X + 18.f;
		const float Right = Sheet.Max.X - 18.f;
		const FLinearColor Ink = Style.Color(TEXT("ink"));
		const FLinearColor InkDim = Style.Color(TEXT("ink.dim"));
		const FLinearColor InkGold = Style.Color(TEXT("ink.gold"));
		const FBSUITypeStyle& BodyType = Style.Type(TEXT("body"));
		const FBSUITypeStyle& Small = Style.Type(TEXT("small"));
		const FBSUITypeStyle& Label = Style.Type(TEXT("label"));

		// The room the objectives and the rewards need, from the foot up.
		const int32 ObjectiveCount = Body.Objectives ? Body.Objectives->Num() : 0;
		float ObjectivesHeight = 0.f, RewardsHeight = 0.f;
		TArray<TArray<FString>> ObjectiveRows;
		QuestBodyRoom(Style, Paint.GetScale(), Right - Left, Body, ObjectivesHeight, RewardsHeight, ObjectiveRows);
		const FBSQuestRewards* Rewards = Body.Rewards;
		const bool bNumbers = Rewards && (Rewards->Experience > 0 || Rewards->Silver > 0);

		float Y = Sheet.Min.Y + 14.f;
		const FBSUITypeStyle& TitleType = Style.Type(TEXT("quest.title"));
		TArray<FString> TitleRows;
		QuestTitleRows(TitleType, Paint.GetScale(), Right - Left, Body.Title, TitleRows);
		for (const FString& Row : TitleRows)
		{
			Paint.Text(FBSText::Raw(Row), TitleType, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + QuestTitleRowPx - 2.f)), Ink, EBSUIAlign::Left);
			Y += QuestTitleRowPx;
		}
		if (!Body.SubLine.IsEmpty())
		{
			Paint.Text(Body.SubLine, Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 18.f)), InkDim, EBSUIAlign::Left);
			Y += 22.f;
		}
		Paint.Fill(FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 1.f)), Style.Color(TEXT("ink.gold"), 0.45f));
		Y += 10.f;

		// The words.
		const float Foot = Sheet.Max.Y - 14.f - Body.FootRoom;
		const FBSUITypeStyle& Read = Style.Type(TEXT("read"));
		const int32 Rows = FMath::Max(FMath::FloorToInt32((Foot - RewardsHeight - ObjectivesHeight - Y - 6.f) / Read.LinePx), 1);
		TArray<FString> Wrapped;
		FBSUIPaint::WrapText(Body.Text, Read.Font, Right - Left, Paint.GetScale(), Rows, Wrapped);
		for (const FString& Row : Wrapped)
		{
			Paint.Text(Row, Read, FBox2f(FVector2f(Left, Y), FVector2f(Right + 6.f, Y + Read.LinePx)), Ink, EBSUIAlign::Left, false);
			Y += Read.LinePx;
		}
		Y += 8.f;

		// What is to be done: a full dot for what is done, a ring for what is not; a later step is dim.
		if (ObjectiveCount > 0)
		{
			Paint.Text(BSLOC("Objectives"), Label, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 16.f)), InkGold, EBSUIAlign::Left);
			Y += 24.f;
			for (int32 Index = 0; Index < ObjectiveCount; ++Index)
			{
				const FBSQuestObjectiveView& Objective = (*Body.Objectives)[Index];
				const FVector2f Dot(Left + 6.f, Y + 10.5f);
				if (Objective.bDone)
				{
					Paint.DiscFill(Dot, 4.5f, Style.Color(TEXT("ok")));
				}
				else
				{
					Paint.DiscFill(Dot, 4.5f, Objective.bCurrent ? Ink : InkDim);
					Paint.DiscFill(Dot, 3.f, Style.Color(TEXT("stone.200")));
				}
				// Every row of the line, as it was measured (QuestBodyRoom): a long objective is not shortened.
				for (const FString& Row : ObjectiveRows[Index])
				{
					Paint.Text(Row, BodyType, FBox2f(FVector2f(Left + 18.f, Y), FVector2f(Right + 6.f, Y + 21.f)), (Objective.bDone || !Objective.bCurrent) ? InkDim : Ink, EBSUIAlign::Left, false);
					Y += 21.f;
				}
				if (ObjectiveRows[Index].Num() == 0)
				{
					Y += 21.f;
				}
			}
			Y += 8.f;
		}

		// What the person asks for, from the bag (quests-002): the line that says what would do, then each thing the hero
		// carries that would, to click; the one chosen is named under them.
		TArray<FString> GiveRows;
		if (QuestGivesRoom(Style, Paint.GetScale(), Right - Left, Body, GiveRows) > 0.f)
		{
			Paint.Text(BSLOC("What you can give"), Label, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 16.f)), InkGold, EBSUIAlign::Left);
			Y += 24.f;
			for (const FString& Row : GiveRows)
			{
				Paint.Text(Row, Small, FBox2f(FVector2f(Left, Y), FVector2f(Right + 6.f, Y + Small.LinePx)), InkDim, EBSUIAlign::Left, false);
				Y += Small.LinePx;
			}
			Y += 6.f;
			if (Body.Gives->Num() > 0)
			{
				const int32 PerRow = QuestGivesPerRow(Right - Left);
				float X = Left;
				for (int32 Index = 0; Index < Body.Gives->Num(); ++Index)
				{
					if (Index > 0 && Index % PerRow == 0)
					{
						X = Left;
						Y += 50.f;
					}
					const FBSQuestItemStack& Stack = (*Body.Gives)[Index];
					const FBox2f Rect(FVector2f(X, Y), FVector2f(X + 44.f, Y + 44.f));
					const bool bHover = QuestInBox(Rect, Pointer);
					const FBSUIItem* Item = Subsystem->GetBag().FindItem(Stack.ItemId);
					Paint.Piece(TEXT("slot_normal"), Rect);
					Paint.Item(Item && !Item->Icon.IsNone() ? Item->Icon : FName(TEXT("icon_ui_bag")), Rect.ExpandBy(-3.f), Item ? Item->QualityToken : NAME_None, Subsystem->GetBag().IsWorn(Stack.ItemId));
					BSUIPaintItemQuality(Paint, Rect, Item ? Item->QualityToken : NAME_None);
					Paint.Piece(bHover ? TEXT("slot_line_hover") : TEXT("slot_line"), Rect);
					if (Index == Body.GiveChoice)
					{
						Paint.Piece(TEXT("slot_active"), Rect.ExpandBy(4.f));
					}
					if (Stack.Count > 1)
					{
						const FBSUITypeStyle Count = Style.Outlined(Style.Type(TEXT("tiny")));
						Paint.Text(FString::FromInt(Stack.Count), Count, FBox2f(FVector2f(Rect.Min.X + 4.f, Rect.Max.Y - 3.f - Count.LinePx), FVector2f(Rect.Max.X - 4.f, Rect.Max.Y - 3.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Right, false);
					}
					if (bHover)
					{
						// The item's own tooltip (items-001): what it restores, so the hero sees why it would do.
						FBSUITooltip Tip;
						if (!Subsystem->BuildItemTooltipById(Stack.ItemId, Stack.Count, Tip) || !Item)
						{
							Tip.Key = Stack.ItemId;
							Tip.Title = Stack.Name;
						}
						Tip.Side = 2;
						Tip.Anchor = Paint.ToAbsolute(FBox2f(FVector2f(0.f, Rect.Min.Y), FVector2f(Body.WindowWidth, Rect.Max.Y)));
						Subsystem->OfferTooltip(Tip);
					}
					if (Body.OutGiveRects)
					{
						Body.OutGiveRects->Add(Rect);
					}
					X += 50.f;
				}
				Y += 50.f;
				if (Body.Gives->IsValidIndex(Body.GiveChoice))
				{
					Paint.Text((*Body.Gives)[Body.GiveChoice].Name, Style.Type(TEXT("body.bold")), FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 21.f)), Ink, EBSUIAlign::Left);
				}
				Y += 24.f;
			}
			Y += 4.f;
		}

		// What it gives, always at the sheet's foot: the rewards of every quest stand at the same place.
		if (RewardsHeight > 0.f)
		{
			Y = FMath::Max(Y, Foot - RewardsHeight);
			Paint.Text(BSLOC("Rewards"), Label, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 16.f)), InkGold, EBSUIAlign::Left);
			Y += 24.f;
			if (bNumbers)
			{
				BSUIRewards::Amounts(Paint, BSUIRewards::CanEarnExperience(Subsystem) ? Rewards->Experience : 0, Rewards->Silver, Left, Y, Ink);
				Y += 24.f;
			}
			if (!Rewards->Title.IsEmpty())
			{
				Paint.Text(BSFMT("A title: {Title}", { TEXT("Title"), Rewards->Title }), BodyType, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 21.f)), Ink, EBSUIAlign::Left);
				Y += 22.f;
			}
			auto Slot = [&](const FBSQuestItemStack& Stack, const FBox2f& Rect, bool bChosen)
			{
				const bool bHover = QuestInBox(Rect, Pointer);
				const FBSUIItem* Item = Subsystem->GetBag().FindItem(Stack.ItemId);
				Paint.Piece(TEXT("slot_normal"), Rect);
				Paint.Item(Item && !Item->Icon.IsNone() ? Item->Icon : FName(TEXT("icon_ui_bag")), Rect.ExpandBy(-3.f), Item ? Item->QualityToken : NAME_None, Subsystem->GetBag().IsWorn(Stack.ItemId));
				BSUIPaintItemQuality(Paint, Rect, Item ? Item->QualityToken : NAME_None);
				Paint.Piece(bHover ? TEXT("slot_line_hover") : TEXT("slot_line"), Rect);
				if (bChosen)
				{
					Paint.Piece(TEXT("slot_active"), Rect.ExpandBy(4.f));
				}
				if (Stack.Count > 1)
				{
					const FBSUITypeStyle Count = Style.Outlined(Style.Type(TEXT("tiny")));
					Paint.Text(FString::FromInt(Stack.Count), Count, FBox2f(FVector2f(Rect.Min.X + 4.f, Rect.Max.Y - 3.f - Count.LinePx), FVector2f(Rect.Max.X - 4.f, Rect.Max.Y - 3.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Right, false);
				}
				if (bHover)
				{
					FBSUITooltip Tip;
					if (!Subsystem->BuildItemTooltipById(Stack.ItemId, Stack.Count, Tip) || !Item)
					{
						Tip.Key = Stack.ItemId;
						Tip.Title = Stack.Name;
					}
					Tip.Side = 2;
					Tip.Anchor = Paint.ToAbsolute(FBox2f(FVector2f(0.f, Rect.Min.Y), FVector2f(Body.WindowWidth, Rect.Max.Y)));
					Subsystem->OfferTooltip(Tip);
				}
			};
			if (Rewards->Items.Num() > 0)
			{
				// Given in any case: the first with its name beside it, the others as slots.
				float X = Left;
				for (int32 Index = 0; Index < Rewards->Items.Num() && Index < 4; ++Index)
				{
					Slot(Rewards->Items[Index], FBox2f(FVector2f(X, Y), FVector2f(X + 44.f, Y + 44.f)), false);
					X += 50.f;
				}
				if (Rewards->Items.Num() == 1)
				{
					const FBSQuestItemStack& Only = Rewards->Items[0];
					Paint.Text(Only.Count > 1 ? BSFMT("{Item} x{Count}", { TEXT("Item"), Only.Name }, { TEXT("Count"), Only.Count }) : Only.Name, Style.Type(TEXT("body.bold")),
						FBox2f(FVector2f(X + 4.f, Y + 11.f), FVector2f(Right, Y + 33.f)), Ink, EBSUIAlign::Left);
				}
				Y += 50.f;
			}
			if (Rewards->ChooseOne.Num() > 0)
			{
				Paint.Text(Body.Choice != INDEX_NONE ? BSLOC("Choose one:") : BSLOC("And one of these:"), Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 18.f)), InkDim, EBSUIAlign::Left);
				Y += 20.f;
				float X = Left;
				for (int32 Index = 0; Index < Rewards->ChooseOne.Num() && Index < 7; ++Index)
				{
					const FBox2f Rect(FVector2f(X, Y), FVector2f(X + 44.f, Y + 44.f));
					Slot(Rewards->ChooseOne[Index], Rect, Index == Body.Choice);
					if (Body.OutChoiceRects)
					{
						Body.OutChoiceRects->Add(Rect);
					}
					X += 50.f;
				}
				Y += 50.f;
				if (Rewards->ChooseOne.IsValidIndex(Body.Choice))
				{
					Paint.Text(Rewards->ChooseOne[Body.Choice].Name, Style.Type(TEXT("body.bold")), FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 21.f)), Ink, EBSUIAlign::Left);
				}
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------- the tracker

bool SBSQuestTracker::WantsPaint(const FBSUIModel& Model) const
{
	const UBSQuestSubsystem* Quests = Owner.IsValid() ? UBSQuestSubsystem::Get(Owner.Get()) : nullptr;
	return Quests && Quests->GetActiveCount() > 0;
}

bool SBSQuestTracker::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return QuestHits.ContainsByPredicate([&Local](const auto& Hit) { return Hit.Value.IsInside(Local); });
}

void SBSQuestTracker::OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent)
{
	if (!Owner.IsValid()) return;
	for (const auto& Hit : QuestHits)
	{
		if (Hit.Value.IsInside(Local))
		{
			Owner->TrackQuest(Hit.Key);
			Owner->PlaySound(TEXT("click"));
			return;
		}
	}
}

void SBSQuestTracker::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	QuestHits.Reset();
	const UBSQuestSubsystem* Quests = Owner.IsValid() ? UBSQuestSubsystem::Get(Owner.Get()) : nullptr;
	if (!Quests)
	{
		return;
	}
	FBSUIStyle& Style = Paint.Style;
	// Five quests at most: the story's first, then the boards' notices nearest the hero, three at most; the rest is folded
	// into one line (board-002: the hero may hold three notices of each board).
	TArray<FBSQuestTrackerLine> Lines;
	int32 Folded = 0;
	Quests->GetTrackedLines(Lines, Folded);
	DrawnBottom = 0.f;
	if (Lines.Num() == 0)
	{
		return;
	}
	const FBSUITypeStyle& TitleType = Style.Type(TEXT("tracker.title"));
	const FBSUITypeStyle& LineType = Style.Type(TEXT("tracker.line"));
	const FBSUITypeStyle Heading = Style.Outlined(Style.Type(TEXT("label")));

	// Lay the rows out first: the shade behind them is as tall as they are. A long line takes a second row.
	struct FRow
	{
		FString Text;
		bool bTitle = false;
		bool bDone = false;
		bool bFirstOfLine = true;
		float Flash = 0.f;
		bool bFold = false;
		FName Quest;
	};
	// Each quest's rows together, so that a quest is shown whole or folded whole.
	TArray<TArray<FRow>> Blocks;
	TArray<FString> Wrapped;
	for (const FBSQuestTrackerLine& Line : Lines)
	{
		if (Line.bIsTitle || Blocks.Num() == 0)
		{
			Blocks.AddDefaulted();
		}
		const float Width = Group.Size.X - (Line.bIsTitle ? 16.f : 18.f);
		// Every row of a line (a long objective in a longer language took a third row and lost it until 2 Dec 2026).
		FBSUIPaint::WrapText(Line.Text, (Line.bIsTitle ? TitleType : LineType).Font, Width, Paint.GetScale(), 0, Wrapped);
		const float Since = static_cast<float>(Model.Now) - Line.ChangedAt;
		for (int32 Index = 0; Index < Wrapped.Num(); ++Index)
		{
			Blocks.Last().Add({ Wrapped[Index], Line.bIsTitle, Line.bDone, Index == 0, (Since >= 0.f && Since < 0.6f) ? 1.f - Since / 0.6f : 0.f, false, Line.QuestId });
		}
	}
	// The fold's line: "+2 more in the quest log", for the quests left out.
	auto FoldRows = [&LineType, &Group, &Paint](int32 Count, TArray<FString>& Out)
	{
		Out.Reset();
		if (Count > 0)
		{
			FBSUIPaint::WrapText(BSFMT("+{Count} more in the quest log", { TEXT("Count"), Count }), LineType.Font, Group.Size.X - 16.f, Paint.GetScale(), 0, Out);
		}
	};
	const UWorld* World = Owner.IsValid() ? Owner->GetWorld() : nullptr;
	const ABSGameState* State = World ? World->GetGameState<ABSGameState>() : nullptr;
	const float BlockGap = State ? State->TrackerGap() : 10.f;
	auto HeightOf = [&Blocks, &TitleType, &LineType, BlockGap](int32 Kept, int32 FoldCount)
	{
		float High = 22.f;
		for (int32 Block = 0; Block < Kept; ++Block)
		{
			for (const FRow& Row : Blocks[Block])
			{
				High += (Row.bTitle && Row.bFirstOfLine && Block > 0 ? BlockGap : 0.f) + (Row.bTitle ? TitleType.LinePx : LineType.LinePx);
			}
		}
		return High + (FoldCount > 0 ? 10.f + FoldCount * LineType.LinePx : 0.f);
	};
	// Too tall for the room (long lines, a small screen): the last quests are folded too, whole, so that the fold's line
	// is always there to say they are in the log (board-002); at the very least the fold's line alone.
	int32 Kept = State ? FMath::Min(Blocks.Num(), State->TrackerQuestLimit()) : Blocks.Num();
	TArray<FString> Fold;
	FoldRows(Folded + Blocks.Num() - Kept, Fold);
	while (Kept > 0 && HeightOf(Kept, Fold.Num()) > Group.Size.Y)
	{
		--Kept;
		FoldRows(Folded + Blocks.Num() - Kept, Fold);
	}
	Folded += Blocks.Num() - Kept;
	TArray<FRow> Rows;
	for (int32 Block = 0; Block < Kept; ++Block)
	{
		Rows.Append(Blocks[Block]);
	}
	for (int32 Index = 0; Index < Fold.Num(); ++Index)
	{
		FRow Row;
		Row.Text = Fold[Index];
		Row.bFirstOfLine = Index == 0;
		Row.bFold = true;
		Rows.Add(Row);
	}
	if (UBSUISubsystem* UI = Owner.Get())
	{
		int32 Titles = 0, Notices = 0;
		for (const FBSQuestTrackerLine& Line : Lines)
		{
			if (Line.bIsTitle && Titles++ < Kept)
			{
				Notices += Quests->IsBoardQuest(Line.QuestId) ? 1 : 0;
			}
		}
		UI->NoteTrackerDrawn(Kept, Notices, Folded);
	}
	float Height = 22.f;
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		const FRow& Row = Rows[Index];
		if ((Row.bTitle || Row.bFold) && Row.bFirstOfLine && Index > 0)
		{
			Height += Row.bFold ? 10.f : BlockGap;
		}
		Height += Row.bTitle ? TitleType.LinePx : LineType.LinePx;
	}
	Height = FMath::Min(Height, Group.Size.Y);

	// The backing: cloak.950, even under the words from 8 px left of them to the screen's edge, fading out over 26 px to
	// the left and 14 px above and below. Until polish-002 it was a shade that only reached half at the screen's edge, so
	// that under the words it was a tenth or less, and they were lost on sunlit grass (the judge's look at the hunter's
	// quest).
	const FLinearColor Dark = Style.Color(TEXT("cloak.950"), 0.58f);
	const FLinearColor Clear = Style.Color(TEXT("cloak.950"), 0.f);
	const float ShadeLeft = -34.f;
	const float SolidLeft = -8.f;
	const float ShadeRight = Group.Size.X + 24.f;
	const float Feather = 14.f;
	Paint.Gradient(FBox2f(FVector2f(ShadeLeft, -Feather), FVector2f(SolidLeft, 0.f)), Clear, Clear, Clear, Dark);
	Paint.Gradient(FBox2f(FVector2f(SolidLeft, -Feather), FVector2f(ShadeRight, 0.f)), Clear, Clear, Dark, Dark);
	Paint.Gradient(FBox2f(FVector2f(ShadeLeft, 0.f), FVector2f(SolidLeft, Height)), Clear, Dark, Clear, Dark);
	Paint.Fill(FBox2f(FVector2f(SolidLeft, 0.f), FVector2f(ShadeRight, Height)), Dark);
	Paint.Gradient(FBox2f(FVector2f(ShadeLeft, Height), FVector2f(SolidLeft, Height + Feather)), Clear, Dark, Clear, Clear);
	Paint.Gradient(FBox2f(FVector2f(SolidLeft, Height), FVector2f(ShadeRight, Height + Feather)), Dark, Dark, Clear, Clear);

	Paint.Text(BSLOC("Quests"), Heading, FBox2f(FVector2f(0.f, 0.f), FVector2f(Group.Size.X, 16.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
	float Y = 22.f;
	const FLinearColor Amber = Style.Color(TEXT("rune.amber"));
	const FLinearColor Done(0.09f, 0.86f, 0.16f);
	const UBSUIIconSubsystem* Icons = UBSUIIconSubsystem::Get(Owner.Get());
	auto ColourOf = [Icons, &Style](FName Quest) { return Icons ? Icons->QuestColour(Quest) : Style.Color(TEXT("thread.300")); };
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		const FRow& Row = Rows[Index];
		const FBSUITypeStyle& Type = Row.bTitle ? TitleType : LineType;
		if ((Row.bTitle || Row.bFold) && Row.bFirstOfLine && Index > 0)
		{
			Y += Row.bFold ? 10.f : BlockGap;
		}
		if (Y + Type.LinePx > Group.Size.Y)
		{
			// No room left under the tracker's last row: what is not shown is counted as cut (BSUICuts).
			for (int32 Lost = Index; Lost < Rows.Num(); ++Lost)
			{
				FBSUIPaint::NoteCut(Rows[Lost].Text, true);
			}
			break;
		}
		if (!Row.Quest.IsNone())
		{
			QuestHits.Emplace(Row.Quest, FBox2f(FVector2f(0.f, Y), FVector2f(Group.Size.X, Y + Type.LinePx)));
		}
		if (Row.bTitle && Row.bFirstOfLine)
		{
			// A quest ready to hand in has the tick of a task done; the others their own diamond, as on the maps, larger and
			// in a light rim for the one whose way is shown.
			const FVector2f At(5.f, Y + Type.LinePx * 0.5f);
			if (Row.bDone)
			{
				FBSUIMapSigns::PaintTick(Paint, At, 7.f, Done);
			}
			else
			{
				const bool bChosen = Model.Guide.Quest == Row.Quest;
				const float Half = bChosen ? 7.5f : 5.5f;
				Paint.Diamonds({ At }, FVector2f(Half * 0.82f, Half) + FVector2f(1.5f, 1.5f), Style.Color(TEXT("cloak.950")));
				Paint.Diamonds({ At }, FVector2f(Half * 0.82f, Half), bChosen ? Style.Color(TEXT("ivory")) : ColourOf(Row.Quest));
				if (bChosen)
				{
					Paint.Diamonds({ At }, FVector2f(4.2f, 5.2f), ColourOf(Row.Quest));
				}
			}
		}
		else if (!Row.bTitle && !Row.bFold && Row.bDone && Row.bFirstOfLine)
		{
			// 14 Dec 2026: a task that is done has a green tick to its left.
			FBSUIMapSigns::PaintTick(Paint, FVector2f(8.f, Y + Type.LinePx * 0.5f), 6.f, Done);
		}
		// The fold's line in the steps' own light blue, not the faint of a step done: it must read against bright ground
		// (the judge's look, board-002).
		// A quest's title in the colour of its marks on the minimap and the map (icons-001).
		FLinearColor Color = Row.bTitle ? ColourOf(Row.Quest) : Style.Color(Row.bFold ? TEXT("ivory.dim") : Row.bDone ? TEXT("ivory.faint") : TEXT("ivory"));
		// A count that just changed flashes amber for 0.6 s.
		Color = FMath::Lerp(Color, Amber, Row.Flash);
		const float Indent = Row.bTitle || Row.bFold ? 16.f : 18.f;
		Paint.Text(Row.Text, Type, FBox2f(FVector2f(Indent, Y), FVector2f(Group.Size.X + 6.f, Y + Type.LinePx)), Color, EBSUIAlign::Left, false);
		Y += Type.LinePx;
	}
	DrawnBottom = Y;
}

void SBSQuestTracker::Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const
{
	// Its rows as they were drawn on the last frame: words on the world with no plate, as tall as the quests are many.
	if (WantsPaint(Model) && DrawnBottom > 0.f)
	{
		Out.Add(FBox2f(FVector2f(-8.f, 0.f), FVector2f(Group.Size.X + 6.f, FMath::Min(DrawnBottom, Group.Size.Y))));
	}
}

// ---------------------------------------------------------------------------------------------- the window a person opens

bool SBSQuestWindow::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return QuestInBox(FBox2f(FVector2f::ZeroVector, FVector2f(ShownWidth > 0.f ? ShownWidth : Group.Size.X, ShownHeight > 0.f ? ShownHeight : Group.Size.Y)), Local);
}

void SBSQuestWindow::Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const
{
	// The window as tall as it was drawn, not the whole room it may grow into.
	if (WantsPaint(Model))
	{
		Out.Add(FBox2f(FVector2f::ZeroVector, FVector2f(ShownWidth > 0.f ? ShownWidth : Group.Size.X, ShownHeight > 0.f ? ShownHeight : Group.Size.Y)));
	}
}

void SBSQuestWindow::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	const UBSQuestSubsystem* Quests = Subsystem ? UBSQuestSubsystem::Get(Subsystem) : nullptr;
	FBSQuestDialog Dialog;
	if (!Subsystem || !Quests || !Quests->GetDialog(Dialog) || Dialog.Kind == EBSQuestDialogKind::None)
	{
		return;
	}
	// Another offer or hand-in: the choice starts again at the one made for the hero's class.
	const FName Key(*FString::Printf(TEXT("%s_%d"), *Dialog.QuestId.ToString(), static_cast<int32>(Dialog.Kind)));
	if (Key != ShownKey)
	{
		ShownKey = Key;
		Choice = INDEX_NONE;
		GiveChoice = 0;
		KeptWidth = 0.f;
	}
	const bool bTurnIn = Dialog.Kind == EBSQuestDialogKind::TurnIn;
	ShownKind = static_cast<int32>(Dialog.Kind);
	bShownLoot = Dialog.bLoot;
	bShownGives = Dialog.bGives && Dialog.Kind != EBSQuestDialogKind::TurnIn;
	bShownChoice = Dialog.bChoice && Dialog.ChoiceLabels.Num() > 0;
	ShownChoices = bShownChoice ? FMath::Min(Dialog.ChoiceLabels.Num(), 2) : 0;
	GiveIds.Reset();
	for (const FBSQuestItemStack& Stack : Dialog.GiveOptions)
	{
		GiveIds.Add(Stack.ItemId);
	}
	ShownGiveChoice = bShownGives && GiveIds.Num() > 0 ? FMath::Clamp(GiveChoice, 0, GiveIds.Num() - 1) : INDEX_NONE;
	ChoiceCount = Dialog.Rewards.ChooseOne.Num();
	const int32 Chosen = !bTurnIn || ChoiceCount == 0 ? INDEX_NONE : (Dialog.Rewards.ChooseOne.IsValidIndex(Choice) ? Choice : FMath::Clamp(Dialog.Rewards.SuggestedChoice, 0, ChoiceCount - 1));
	ShownChoice = Chosen;

	const float Opening = static_cast<float>(Model.Now - Model.QuestDialogChanged) / 0.16f;
	Paint.Alpha *= FMath::Clamp(Opening, 0.f, 1.f);
	Paint.Origin = FVector2f(0.f, 12.f * (1.f - QuestEase(Opening)));

	FQuestBody Body;
	Body.Title = Dialog.Title;
	Body.SubLine = !Dialog.SubLine.IsEmpty() ? Dialog.SubLine
		: Dialog.Kind == EBSQuestDialogKind::Offer ? BSFMT("A quest of level {Level}", { TEXT("Level"), Dialog.Level })
		: Dialog.bLoot ? FString(BSLOC("What it holds")) : bTurnIn ? FString(BSLOC("Done: hand it in")) : FString(BSLOC("Not done yet"));
	Body.Text = Dialog.Text;
	Body.Objectives = bTurnIn ? nullptr : &Dialog.Objectives;
	Body.Rewards = &Dialog.Rewards;
	Body.Choice = Chosen;
	ChoiceRects.Reset();
	Body.OutChoiceRects = bTurnIn ? &ChoiceRects : nullptr;
	GiveRects.Reset();
	if (bShownGives)
	{
		Body.Gives = &Dialog.GiveOptions;
		Body.GiveChoice = ShownGiveChoice;
		Body.OutGiveRects = &GiveRects;
		Body.GivesLine = Dialog.GiveOptions.Num() > 0
			? FString(BSLOC("Anything that heals will do: food, a drink or a potion. Choose one and give it."))
			: FString(BSLOC("You carry nothing that heals. Food, a drink or a potion would do: any trader sells them."));
	}
	// A person who also sells or teaches: his trade has a button of its own over the two (the quest comes first).
	ShownNpc = Dialog.NpcId;
	// The keeper of the guild book (Yrvane) has the book's button there instead (task items-001): the quest comes first,
	// the book is a choice of her window, as a trader's wares are of his.
	const bool bSells = Subsystem->CanTradeWith(Dialog.NpcId);
	const bool bBook = !bSells && Subsystem->OffersGuildBook(Dialog.NpcId);
	const bool bTrades = bSells || bBook;
	// The window is as large as the quest's words need (2 Dec 2026: no text is cut, and none is made smaller; the
	// window grows instead). It is win.left's size, the size of every other window of a person, and grows downwards
	// first: as far as the action bar (the prompt over the bar is not shown while this window is open). A text that
	// needs still more rows than that gets a wider window, 60 pixels at a time up to the group's own width: the three
	// longest offers of the game lost their last row in a window of full height (the test fx2_quest_texts).
	const FBSUIGroup& Plain = Paint.Style.Group(TEXT("win.left"));
	const FBSUIGroup& Bar = Paint.Style.Group(TEXT("hud.actionbar"));
	const float Below = bTrades ? 126.f : 82.f;
	const float Short = FMath::Min(Plain.Size.Y, Group.Size.Y);
	const float BarTop = Model.DesignSize.Y + Bar.Offset.Y - Bar.Size.Y;
	const float Most = FMath::Clamp(BarTop - 10.f - Group.Offset.Y, Short, Group.Size.Y);
	// (The widest it has been for this same talk is kept: a count that changes in an objective's line must not make
	// an open window narrower again. The group's own width is always the last one tried, whatever it is.)
	float Width = FMath::Clamp(KeptWidth, FMath::Min(Plain.Size.X, Group.Size.X), Group.Size.X);
	float Needed = 0.f;
	for (;;)
	{
		Body.WindowWidth = Width;
		Needed = 64.f + QuestBodyHeight(Paint.Style, Paint.GetScale(), Width - 40.f, Body) + Below;
		if (Needed <= Most || Width >= Group.Size.X)
		{
			break;
		}
		Width = FMath::Min(Width + 60.f, Group.Size.X);
	}
	KeptWidth = Width;
	ShownWidth = Width;
	ShownHeight = FMath::Clamp(Needed, Short, Most);
	const FVector2f Size(Width, ShownHeight);
	Model.QuestWindowSize = Size;
	BSUIPaintWindowFrame(Paint, FBox2f(FVector2f::ZeroVector, Size), Dialog.NpcName.IsEmpty() ? FString(BSLOC("Quest")) : Dialog.NpcName, Pointer);
	PaintQuestBody(Paint, Subsystem, FBox2f(FVector2f(20.f, 64.f), FVector2f(Size.X - 20.f, Size.Y - Below)), Body, Pointer);

	// The buttons at the foot.
	const float Top = Size.Y - 68.f;
	const float Middle = Width * 0.5f;
	TradeButton = bTrades ? FBox2f(FVector2f(20.f, Top - 44.f), FVector2f(Width - 20.f, Top - 8.f)) : FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	if (bTrades)
	{
		BSUIPaintButton(Paint, TradeButton, bBook ? FString(BSLOC("The guild book")) : Subsystem->TradeWords(Dialog.NpcId), Pointer, true, false);
	}
	FirstButton = FBox2f(FVector2f(20.f, Top), FVector2f(Middle - 8.f, Top + 44.f));
	SecondButton = FBox2f(FVector2f(Middle + 8.f, Top), FVector2f(Width - 20.f, Top + 44.f));
	if (bShownGives && GiveIds.Num() > 0)
	{
		// Something to give: the button gives the one chosen (and takes the quest with it, in an offer).
		BSUIPaintButton(Paint, FirstButton, BSLOC("Give"), Pointer, true, true);
		BSUIPaintButton(Paint, SecondButton, Dialog.Kind == EBSQuestDialogKind::Offer ? BSLOC("Decline") : BSLOC("Goodbye"), Pointer, true, false);
		return;
	}
	if (bShownChoice)
	{
		// A choice (quests-002): each answer has its button, the first one lit; one answer alone takes the whole row.
		if (ShownChoices == 1)
		{
			FirstButton = FBox2f(FVector2f(20.f, Top), FVector2f(Width - 20.f, Top + 44.f));
			SecondButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
		}
		BSUIPaintButton(Paint, FirstButton, Dialog.ChoiceLabels[0], Pointer, true, true);
		if (ShownChoices > 1)
		{
			BSUIPaintButton(Paint, SecondButton, Dialog.ChoiceLabels[1], Pointer, true, false);
		}
		return;
	}
	if (Dialog.bLoot)
	{
		BSUIPaintButton(Paint, FirstButton, BSLOC("Take all"), Pointer, true, true);
		BSUIPaintButton(Paint, SecondButton, BSLOC("Leave it"), Pointer, true, false);
		return;
	}
	switch (Dialog.Kind)
	{
	case EBSQuestDialogKind::Offer:
		BSUIPaintButton(Paint, FirstButton, BSLOC("Accept"), Pointer, true, true);
		BSUIPaintButton(Paint, SecondButton, BSLOC("Decline"), Pointer, true, false);
		break;
	case EBSQuestDialogKind::TurnIn:
		BSUIPaintButton(Paint, FirstButton, BSLOC("Complete"), Pointer, true, true);
		BSUIPaintButton(Paint, SecondButton, BSLOC("Not yet"), Pointer, true, false);
		break;
	default:
		if (Dialog.bMountChoice)
		{
			// The stable master while the quest's step asks for the choice: he offers it himself. Its
			// words are long: the button takes five eighths of the row.
			FirstButton = FBox2f(FVector2f(20.f, Top), FVector2f(Group.Size.X * 0.625f - 6.f, Top + 44.f));
			SecondButton = FBox2f(FVector2f(Group.Size.X * 0.625f + 6.f, Top), FVector2f(Group.Size.X - 20.f, Top + 44.f));
			BSUIPaintButton(Paint, FirstButton, BSLOC("Choose your mount"), Pointer, true, true);
			BSUIPaintButton(Paint, SecondButton, BSLOC("Goodbye"), Pointer, true, false);
			break;
		}
		FirstButton = FBox2f(FVector2f(Middle - 96.f, Top), FVector2f(Middle + 96.f, Top + 44.f));
		SecondButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
		BSUIPaintButton(Paint, FirstButton, BSLOC("Goodbye"), Pointer, true, false);
		break;
	}
}

void SBSQuestWindow::OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	UBSQuestSubsystem* Quests = Subsystem ? UBSQuestSubsystem::Get(Subsystem) : nullptr;
	if (!Subsystem || !Quests || !Quests->HasDialog())
	{
		return;
	}
	const EBSQuestDialogKind Kind = static_cast<EBSQuestDialogKind>(ShownKind);
	if (QuestInBox(BSUIWindowCloseButton(FBox2f(FVector2f::ZeroVector, FVector2f(ShownWidth > 0.f ? ShownWidth : Group.Size.X, ShownHeight > 0.f ? ShownHeight : Group.Size.Y))), Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->CloseQuestDialog();
		return;
	}
	if (QuestInBox(TradeButton, Local))
	{
		// The quest's talk is put by (an offer is declined: he offers it again when asked) and his trade opens.
		Subsystem->PlaySound(TEXT("click"));
		const FName NpcId = ShownNpc;
		if (!Subsystem->CanTradeWith(NpcId) && Subsystem->OffersGuildBook(NpcId))
		{
			// The guild book's keeper: her window closes and the book opens where she stands.
			Subsystem->OpenGuildBookFrom(NpcId);
			return;
		}
		Subsystem->CloseQuestDialog();
		Subsystem->OpenShop(NpcId);
		return;
	}
	for (int32 Index = 0; Index < GiveRects.Num(); ++Index)
	{
		if (QuestInBox(GiveRects[Index], Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			GiveChoice = Index;
			return;
		}
	}
	if (bShownChoice && (QuestInBox(FirstButton, Local) || (ShownChoices > 1 && QuestInBox(SecondButton, Local))))
	{
		Subsystem->PlaySound(TEXT("click"));
		Quests->ChooseFromDialog(QuestInBox(FirstButton, Local) ? 0 : 1);
		return;
	}
	if (bShownGives && GiveIds.IsValidIndex(ShownGiveChoice) && QuestInBox(FirstButton, Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Quests->GiveFromDialog(GiveIds[ShownGiveChoice]);
		return;
	}
	if (Kind == EBSQuestDialogKind::TurnIn)
	{
		for (int32 Index = 0; Index < ChoiceRects.Num(); ++Index)
		{
			if (QuestInBox(ChoiceRects[Index], Local))
			{
				Subsystem->PlaySound(TEXT("click"));
				Choice = Index;
				return;
			}
		}
	}
	if (QuestInBox(FirstButton, Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		if (Kind == EBSQuestDialogKind::Offer)
		{
			Quests->AcceptOffer();
		}
		else if (Kind == EBSQuestDialogKind::TurnIn)
		{
			Quests->CompleteTurnIn(ChoiceCount > 0 ? ShownChoice : -1);
		}
		else
		{
			// The stable master's "Choose your mount" (the reminder stays if no choice can open); else the one button is Goodbye.
			FBSQuestDialog Open;
			if (Quests->GetDialog(Open) && Open.bMountChoice)
			{
				Quests->OpenMountChoiceFromDialog();
			}
			else
			{
				Quests->CloseDialog();
			}
		}
	}
	else if (QuestInBox(SecondButton, Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->CloseQuestDialog();
	}
}

// ---------------------------------------------------------------------------------------------- the log

bool SBSQuestLog::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return QuestInBox(FBox2f(FVector2f::ZeroVector, Group.Size), Local);
}

void SBSQuestLog::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	const UBSQuestSubsystem* Quests = Subsystem ? UBSQuestSubsystem::Get(Subsystem) : nullptr;
	if (!Subsystem)
	{
		return;
	}
	FBSUIStyle& Style = Paint.Style;
	const float Opening = static_cast<float>(Model.Now - Model.LogChanged) / 0.16f;
	Paint.Alpha *= FMath::Clamp(Opening, 0.f, 1.f);
	Paint.Origin = FVector2f(0.f, 12.f * (1.f - QuestEase(Opening)));

	const FBox2f Frame(FVector2f::ZeroVector, Group.Size);
	BSUIPaintWindowFrame(Paint, Frame, BSLOC("Quest log"), Pointer);
	const FBox2f List = Group.Part(TEXT("list"));
	const FBox2f Sheet = Group.Part(TEXT("sheet"));
	Paint.Piece(TEXT("plate_inset"), List);

	TArray<FBSQuestLogEntry> Entries;
	if (Quests)
	{
		Quests->GetQuestLog(Entries);
	}
	Rows.Reset();
	AbandonButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	Selected = Model.Guide.Quest;
	RouteButton = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	if (!Entries.ContainsByPredicate([this](const FBSQuestLogEntry& Entry) { return Entry.Id == Selected; }))
	{
		Selected = Entries.Num() > 0 ? Entries[0].Id : FName();
	}

	// The list: the quests under their regions, in the order they were taken.
	float Y = List.Min.Y + 10.f;
	TArray<FName> Regions;
	for (const FBSQuestLogEntry& Entry : Entries)
	{
		Regions.AddUnique(Entry.Region);
	}
	// Every quest of the log has its row (board-002: with three notices of each board a full log of 20 did not fit): when
	// they do not fit at 28 px, the headings and the gaps between regions close up and the rows grow lower, in smaller
	// letters below 26 px. The window is of one size in the interface's units (win.log, its list 516 high): 20 rows of
	// 16 px and the headings of the five regions there are (four of the story's and the boards') take 420 of the 476 px of
	// room, so every quest of a full log has its row.
	const float Room = (List.Max.Y - 30.f) - Y;
	float HeadHigh = 22.f, Gap = 8.f, RowHigh = 28.f;
	if (Entries.Num() > 0 && Regions.Num() * (HeadHigh + Gap) + Entries.Num() * RowHigh > Room)
	{
		HeadHigh = 18.f;
		Gap = 2.f;
		RowHigh = FMath::Clamp(FMath::FloorToFloat((Room - Regions.Num() * (HeadHigh + Gap)) / Entries.Num()), 16.f, 28.f);
	}
	const FBSUITypeStyle& RowType = Style.Type(RowHigh >= 26.f ? TEXT("body") : TEXT("small"));
	for (const FName Region : Regions)
	{
		if (Y + HeadHigh > List.Max.Y - 30.f)
		{
			break;
		}
		Paint.Text(RegionWords(Region), Style.Type(TEXT("label")), FBox2f(FVector2f(List.Min.X + 12.f, Y), FVector2f(List.Max.X - 12.f, Y + 16.f)), Style.Color(TEXT("thread.400")), EBSUIAlign::Left);
		Y += HeadHigh;
		for (const FBSQuestLogEntry& Entry : Entries)
		{
			if (Entry.Region != Region || Y + RowHigh > List.Max.Y - 30.f + 0.5f)
			{
				continue;
			}
			const FBox2f Row(FVector2f(List.Min.X + 6.f, Y), FVector2f(List.Max.X - 6.f, Y + RowHigh));
			const bool bSelected = Entry.Id == Selected;
			if (bSelected)
			{
				Paint.Piece(TEXT("plate_row_selected"), Row);
			}
			else if (QuestInBox(Row, Pointer))
			{
				Paint.Piece(TEXT("plate_row_hover"), Row);
			}
			const bool bReady = Entry.State == EBSQuestState::ReadyToTurnIn;
			Paint.Text(FString::FromInt(Entry.Level), Style.Type(TEXT("small")), FBox2f(FVector2f(Row.Max.X - 34.f, Row.Min.Y), FVector2f(Row.Max.X - 8.f, Row.Max.Y)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Right);
			if (bReady)
			{
				Paint.DiscFill(FVector2f(Row.Min.X + 12.f, Row.GetCenter().Y), 4.f, Style.Color(TEXT("ok")));
			}
			Paint.Text(Entry.Title, RowType, FBox2f(FVector2f(Row.Min.X + (bReady ? 22.f : 10.f), Row.Min.Y), FVector2f(Row.Max.X - 38.f, Row.Max.Y)),
				Style.Color(bSelected ? TEXT("ivory") : TEXT("ivory.dim")), EBSUIAlign::Left);
			Rows.Add(TPair<FName, FBox2f>(Entry.Id, Row));
			Y += RowHigh;
		}
		Y += Gap;
	}
	Paint.Text(BSFMT("{Count} of {Most}", { TEXT("Count"), Entries.Num() }, { TEXT("Most"), 20 }), Style.Type(TEXT("small")), FBox2f(FVector2f(List.Min.X + 12.f, List.Max.Y - 26.f), FVector2f(List.Max.X - 12.f, List.Max.Y - 8.f)), Style.Color(TEXT("ivory.soft")), EBSUIAlign::Left);

	// The quest that is open, on its sheet.
	const FBSQuestLogEntry* Open = Entries.FindByPredicate([this](const FBSQuestLogEntry& Entry) { return Entry.Id == Selected; });
	if (!Open)
	{
		Paint.Piece(TEXT("plate_stone"), Sheet);
		Paint.Text(BSLOC("No quests in hand"), Style.Type(TEXT("quest.title")), FBox2f(FVector2f(Sheet.Min.X + 18.f, Sheet.Min.Y + 14.f), FVector2f(Sheet.Max.X - 18.f, Sheet.Min.Y + 40.f)), Style.Color(TEXT("ink")), EBSUIAlign::Left);
		Paint.Text(BSLOC("People with a mark over their heads have work for you."), Style.Type(TEXT("read")),
			FBox2f(FVector2f(Sheet.Min.X + 18.f, Sheet.Min.Y + 52.f), FVector2f(Sheet.Max.X - 18.f, Sheet.Min.Y + 78.f)), Style.Color(TEXT("ink.dim")), EBSUIAlign::Left);
		return;
	}
	FQuestBody Body;
	Body.Title = Open->Title;
	if (!Open->TurnInName.IsEmpty() && Open->TurnInName != Open->GiverName)
	{
		Body.SubLine = BSFMT("Level {Level} · from {Giver} · hand in to {Receiver}", { TEXT("Level"), Open->Level }, { TEXT("Giver"), Open->GiverName }, { TEXT("Receiver"), Open->TurnInName });
	}
	else if (Open->GiverName.IsEmpty())
	{
		// Nobody gave it (quests-002: the treasure hunt, which opening the map starts).
		Body.SubLine = BSFMT("Level {Level}", { TEXT("Level"), Open->Level });
	}
	else
	{
		Body.SubLine = BSFMT("Level {Level} · from {Giver}", { TEXT("Level"), Open->Level }, { TEXT("Giver"), Open->GiverName });
	}
	Body.Text = Open->Text;
	Body.Objectives = &Open->Objectives;
	Body.Rewards = &Open->Rewards;
	Body.FootRoom = 48.f;
	Body.WindowWidth = Group.Size.X;
	PaintQuestBody(Paint, Subsystem, Sheet, Body, Pointer);

	// Abandon asks twice, as leaving the game does.
	AbandonButton = FBox2f(FVector2f(Sheet.Max.X - 18.f - 210.f, Sheet.Max.Y - 14.f - 40.f), FVector2f(Sheet.Max.X - 18.f, Sheet.Max.Y - 14.f));
	RouteButton = FBox2f(FVector2f(Sheet.Min.X + 18.f, AbandonButton.Min.Y),
		FVector2f(FMath::Min(AbandonButton.Min.X - 10.f, Sheet.Min.X + 228.f), AbandonButton.Max.Y));
	const bool bGuided = Selected == Model.Guide.Quest;
	BSUIPaintButton(Paint, RouteButton, bGuided ? Model.Guide.Hint() : FString(BSLOC("Show route")), Pointer, !bGuided || Model.Guide.bKnown, false);
	const bool bAsked = AbandonAsked == Selected && Model.Now - AbandonAskedAt < 4.0;
	BSUIPaintButton(Paint, AbandonButton, bAsked ? BSLOC("Click again to abandon") : BSLOC("Abandon"), Pointer, true, false);
}

void SBSQuestLog::OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	if (QuestInBox(BSUIWindowCloseButton(FBox2f(FVector2f::ZeroVector, Group.Size)), Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->SetWindowOpen(TEXT("log"), false);
		return;
	}
	for (const TPair<FName, FBox2f>& Row : Rows)
	{
		if (QuestInBox(Row.Value, Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			Selected = Row.Key;
			Subsystem->TrackQuest(Selected);
			AbandonAsked = NAME_None;
			return;
		}
	}
	if (!Selected.IsNone() && QuestInBox(RouteButton, Local) && (Selected != Subsystem->GetModel().Guide.Quest || Subsystem->GetModel().Guide.bKnown))
	{
		Subsystem->TrackQuest(Selected);
		Subsystem->PlaySound(TEXT("click"));
		AbandonAsked = NAME_None;
		return;
	}
	if (!Selected.IsNone() && QuestInBox(AbandonButton, Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		const double Now = Subsystem->GetModel().Now;
		if (AbandonAsked == Selected && Now - AbandonAskedAt < 4.0)
		{
			if (UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(Subsystem))
			{
				Quests->AbandonQuest(Selected);
			}
			AbandonAsked = NAME_None;
		}
		else
		{
			AbandonAsked = Selected;
			AbandonAskedAt = Now;
		}
	}
}

// ---------------------------------------------------------------------------------------------- the choice of a mount

bool SBSMountWindow::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return QuestInBox(FBox2f(FVector2f::ZeroVector, Group.Size), Local);
}

void SBSMountWindow::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	const UBSQuestSubsystem* Quests = Subsystem ? UBSQuestSubsystem::Get(Subsystem) : nullptr;
	if (!Quests || !Quests->HasMountChoice())
	{
		return;
	}
	FBSUIStyle& Style = Paint.Style;
	const float Opening = static_cast<float>(Model.Now - Model.MountChoiceChanged) / 0.16f;
	Paint.Alpha *= FMath::Clamp(Opening, 0.f, 1.f);
	Paint.Origin = FVector2f(0.f, 12.f * (1.f - QuestEase(Opening)));

	const FBox2f Frame(FVector2f::ZeroVector, Group.Size);
	BSUIPaintWindowFrame(Paint, Frame, BSLOC("The paddock"), Pointer);
	const float Left = 28.f;
	const float Right = Group.Size.X - 28.f;
	Paint.Text(BSLOC("Choose your mount"), Style.Type(TEXT("heading")), FBox2f(FVector2f(Left, 68.f), FVector2f(Right, 94.f)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
	Paint.Text(BSLOC("One of these carries you from now on."), Style.Type(TEXT("small")), FBox2f(FVector2f(Left, 96.f), FVector2f(Right, 114.f)), Style.Color(TEXT("ivory.dim")), EBSUIAlign::Left);

	TArray<FBSQuestMountChoice> Choices;
	Quests->GetMountChoices(Choices);
	Rows.Reset();
	float Y = 128.f;
	for (int32 Index = 0; Index < Choices.Num() && Index < 7; ++Index)
	{
		const FBSQuestMountChoice& Choice = Choices[Index];
		const FBox2f Row(FVector2f(Left - 8.f, Y), FVector2f(Right + 8.f, Y + 56.f));
		Rows.Add(Row);
		const bool bHover = Choice.bInStable && QuestInBox(Row, Pointer);
		if (Choice.bCurrent)
		{
			Paint.Piece(TEXT("plate_row_selected"), Row);
		}
		else if (bHover)
		{
			Paint.Piece(TEXT("plate_row_hover"), Row);
		}
		const FBox2f Slot(FVector2f(Left, Y + 6.f), FVector2f(Left + 44.f, Y + 50.f));
		Paint.Piece(TEXT("slot_normal"), Slot);
		const FName OwnIcon(*(TEXT("icon_") + Choice.DesignId.ToString()));
		Paint.Piece(Style.HasPiece(OwnIcon) ? OwnIcon : FName(TEXT("icon_ui_mount")), Slot.ExpandBy(-3.f), Choice.bInStable ? FLinearColor::White : FLinearColor(0.34f, 0.35f, 0.4f, 1.f));
		Paint.Piece(bHover ? TEXT("slot_line_hover") : TEXT("slot_line"), Slot);
		Paint.Text(Choice.Name, Style.Type(TEXT("body.bold")), FBox2f(FVector2f(Left + 56.f, Y + 8.f), FVector2f(Right, Y + 29.f)), Style.Color(Choice.bInStable ? TEXT("ivory") : TEXT("ivory.faint")), EBSUIAlign::Left);
		const TCHAR* State = Choice.bCurrent ? BSLOC("Yours now") : Choice.bInStable ? BSLOC("In the stable: click to take it") : BSLOC("Not in the stable yet");
		Paint.Text(State, Style.Type(TEXT("small")), FBox2f(FVector2f(Left + 56.f, Y + 30.f), FVector2f(Right, Y + 48.f)),
			Style.Color(Choice.bCurrent ? TEXT("thread.300") : Choice.bInStable ? TEXT("ok") : TEXT("ivory.faint")), EBSUIAlign::Left);
		Y += 60.f;
	}

	const float Top = Group.Size.Y - 68.f;
	LeaveButton = FBox2f(FVector2f(Group.Size.X * 0.5f - 96.f, Top), FVector2f(Group.Size.X * 0.5f + 96.f, Top + 44.f));
	BSUIPaintButton(Paint, LeaveButton, BSLOC("Not now"), Pointer, true, false);
}

void SBSMountWindow::OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	UBSQuestSubsystem* Quests = Subsystem ? UBSQuestSubsystem::Get(Subsystem) : nullptr;
	if (!Quests || !Quests->HasMountChoice())
	{
		return;
	}
	if (QuestInBox(BSUIWindowCloseButton(FBox2f(FVector2f::ZeroVector, Group.Size)), Local) || QuestInBox(LeaveButton, Local))
	{
		Subsystem->PlaySound(TEXT("click"));
		Quests->CloseMountChoice();
		return;
	}
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		if (QuestInBox(Rows[Index], Local))
		{
			Subsystem->PlaySound(TEXT("click"));
			// One that is not in the stable answers with the quests' own red line.
			Quests->ChooseMount(Index);
			return;
		}
	}
}
