// The adventure guide and the character's record share the quest log's frame.
#include "SBSHud.h"
#include "BSCombatComponent.h"
#include "BSNetGuild.h"
#include "BSQuestSubsystem.h"
#include "BSText.h"
#include "BrokenSky.h"
#include "GameFramework/Character.h"
#include "Framework/Application/SlateApplication.h"

namespace
{
	bool AtlasInBox(const FBox2f& Rect, const FVector2f& Point)
	{
		return Point.X >= Rect.Min.X && Point.X < Rect.Max.X && Point.Y >= Rect.Min.Y && Point.Y < Rect.Max.Y;
	}

	FString AtlasRegionWords(FName Region)
	{
		static const TMap<FName, FString> Names = {
			{ TEXT("dawnglade"), BSLOC("Dawnglade") }, { TEXT("riftway"), BSLOC("The Riftway") },
			{ TEXT("skysteps"), BSLOC("The Skysteps") }, { TEXT("highcrown"), BSLOC("Highcrown") },
			{ TEXT("board"), BSLOC("Notice boards") } };
		const FString* Name = Names.Find(Region);
		return Name ? *Name : Region.ToString();
	}

	const TCHAR* AtlasPageLabel(int32 Page)
	{
		switch (Page)
		{
		case 1: return BSLOC("Achievements");
		case 2: return BSLOC("Standing");
		case 3: return BSLOC("Trades");
		case 4: return BSLOC("Talents");
		case 5: return BSLOC("Road");
		default: return BSLOC("Chronicle");
		}
	}

	float AtlasDrawWrapped(FBSUIPaint& Paint, const FString& Source, const FBSUITypeStyle& Type, float Left, float Right, float Y, float Bottom, const FLinearColor& Color)
	{
		if (Source.IsEmpty() || Y >= Bottom - 4.f)
		{
			return Y;
		}
		const int32 Rows = FMath::Max(FMath::FloorToInt((Bottom - Y) / FMath::Max(Type.LinePx, 1.f)), 0);
		if (Rows <= 0)
		{
			return Y;
		}
		TArray<FString> Wrapped;
		FBSUIPaint::WrapText(Source, Type.Font, FMath::Max(Right - Left, 8.f), Paint.GetScale(), Rows, Wrapped);
		for (const FString& Row : Wrapped)
		{
			Paint.Text(Row, Type, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Type.LinePx)), Color, EBSUIAlign::Left, false);
			Y += Type.LinePx;
			if (Y >= Bottom)
			{
				break;
			}
		}
		return Y;
	}

	void AtlasDrawBar(FBSUIPaint& Paint, FBSUIStyle& Style, float Left, float Right, float Y, float Share)
	{
		const FBox2f Track(FVector2f(Left, Y), FVector2f(Right, Y + 10.f));
		Paint.Fill(Track, Style.Color(TEXT("stone.400"), 0.9f));
		const float Width = Track.GetSize().X * FMath::Clamp(Share, 0.f, 1.f);
		if (Width > 1.f)
		{
			Paint.Fill(FBox2f(Track.Min, FVector2f(Track.Min.X + Width, Track.Max.Y)), Style.Color(TEXT("xp")));
		}
	}

	void AtlasCountRegion(const UBSQuestSubsystem& Quests, FName Region, int32& OutDone, int32& OutTotal, int32& OutActive)
	{
		OutDone = 0;
		OutTotal = 0;
		OutActive = 0;
		for (const FBSQuestSpec& Quest : Quests.GetData().Quests)
		{
			if (Quest.Region != Region)
			{
				continue;
			}
			++OutTotal;
			const EBSQuestState State = Quests.GetQuestState(Quest.Id);
			if (State == EBSQuestState::Done)
			{
				++OutDone;
			}
			else if (State == EBSQuestState::Active || State == EBSQuestState::ReadyToTurnIn)
			{
				++OutActive;
			}
		}
	}

	FName AtlasCurrentRegion(const UBSQuestSubsystem& Quests, const FString& RegionName)
	{
		static const FName Order[] = { TEXT("dawnglade"), TEXT("riftway"), TEXT("skysteps"), TEXT("highcrown"), TEXT("board") };
		if (!RegionName.IsEmpty())
		{
			for (const FName Region : Order)
			{
				if (RegionName.Equals(AtlasRegionWords(Region), ESearchCase::IgnoreCase))
				{
					return Region;
				}
			}
		}
		FName Best = TEXT("dawnglade");
		int32 BestActive = -1;
		for (const FName Region : Order)
		{
			int32 Done = 0, Total = 0, Active = 0;
			AtlasCountRegion(Quests, Region, Done, Total, Active);
			if (Active > BestActive)
			{
				BestActive = Active;
				Best = Region;
			}
		}
		return Best;
	}

	FString AtlasStateWord(EBSQuestState State)
	{
		switch (State)
		{
		case EBSQuestState::Done: return BSLOC("Finished");
		case EBSQuestState::ReadyToTurnIn: return BSLOC("Done: hand it in");
		case EBSQuestState::Active: return BSLOC("In progress");
		case EBSQuestState::Unavailable: return BSLOC("Not offered");
		default: return BSLOC("Not yet");
		}
	}
}

bool SBSAtlasWindow::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return AtlasInBox(FBox2f(FVector2f::ZeroVector, Group.Size), Local);
}

void SBSAtlasWindow::PaintAchievements(FBSUIPaint& Paint, const FBSUIModel& Model, const FBox2f& List, const FBox2f& Sheet, const FVector2f& Pointer) const
{
	const UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(Owner.Get());
	const int32 Done = Quests ? Quests->GetCompletedCount() : 0;
	int32 Known = 0;
	for (const FBSUISkillRow& Skill : Model.SkillRows)
	{
		Known += Skill.bKnown ? 1 : 0;
	}

	const TCHAR* Categories[] = { BSLOC("Summary"), BSLOC("Character"), BSLOC("Quests"), BSLOC("Skills"), BSLOC("Regions"), BSLOC("Secrets") };
	const TCHAR* Metals[] = { BSLOC("All trophies"), BSLOC("Bronze"), BSLOC("Silver"), BSLOC("Gold"), BSLOC("Platinum"), BSLOC("Legendary") };
	const int32 Values[] = { 0, 5, 10, 20, 40, 80 };
	const FLinearColor Tints[] = { FLinearColor::White, FLinearColor(.8f,.34f,.13f), FLinearColor(.76f,.83f,.92f),
		FLinearColor(1.f,.72f,.18f), FLinearColor(.42f,.96f,1.f), FLinearColor(.95f,.48f,1.f) };
	struct FFeat
	{
		FString Name, Detail;
		int32 Category, Tier, Count, Target;
		bool Earned() const { return Count >= Target; }
	};
	TArray<FFeat, TInlineAllocator<17>> Feats;
	int32 Counts[6] = {}, Totals[6] = {}, Score = 0, Maximum = 0;
	auto Add = [&](int32 Category, int32 Tier, FString Name, FString Detail, int32 Count, int32 Target)
	{
		Feats.Add(FFeat{ MoveTemp(Name), MoveTemp(Detail), Category, Tier, Count, Target });
		const int32 Filter = RecordTab == 1 ? Tier : Category;
		++Totals[0];
		++Totals[Filter];
		Maximum += Values[Tier];
		if (Count >= Target)
		{
			++Counts[0];
			++Counts[Filter];
			Score += Values[Tier];
		}
	};
	const int32 Levels[] = { 2, 5, 10, 25 };
	const int32 Missions[] = { 1, 5, 15, 30 };
	const FName Regions[] = { TEXT("skysteps"), TEXT("highcrown"), TEXT("dawnglade"), TEXT("riftway") };
	const TCHAR* LevelNames[] = { BSLOC("First ascent"), BSLOC("Trailblazer"), BSLOC("Veteran"), BSLOC("At the summit") };
	const TCHAR* QuestNames[] = { BSLOC("A promise kept"), BSLOC("Helping hands"), BSLOC("Oathkeeper"), BSLOC("Hero of the valley") };
	const TCHAR* SkillNames[] = { BSLOC("First lesson"), BSLOC("Apprentice"), BSLOC("Adept"), BSLOC("Master of arms") };
	int32 Visited = 0;
	for (int32 I = 0; I < 4; ++I)
	{
		Add(1, I + 1, LevelNames[I], BSFMT("Reach level {Level}", { TEXT("Level"), Levels[I] }), Model.Player.Level, Levels[I]);
		Add(2, I + 1, QuestNames[I], BSLOC("Quests done"), Done, Missions[I]);
		Add(3, I + 1, SkillNames[I], BSLOC("Skills learned"), Known, I + 1);
		int32 Finished = 0, Total = 0, Active = 0;
		if (Quests)
		{
			AtlasCountRegion(*Quests, Regions[I], Finished, Total, Active);
		}
		Visited += Finished > 0 ? 1 : 0;
		if (Total > 0)
		{
			Add(4, I + 1, AtlasRegionWords(Regions[I]), BSLOC("Finish every quest in this region"), Finished, Total);
		}
	}
	const bool bSecret = Visited == 4;
	Add(5, 5, bSecret ? BSLOC("Four winds") : BSLOC("Secret achievement"),
		bSecret ? BSLOC("Complete a quest in each region") : BSLOC("Explore the valley to reveal this feat"), bSecret ? 1 : 0, 1);

	auto Box = [](float X, float Y, float W, float H) { return FBox2f(FVector2f(X,Y), FVector2f(X+W,Y+H)); };
	FBSUIStyle& Style = Paint.Style;
	const auto& Bold = Style.Type(TEXT("body.bold"));
	const auto& Small = Style.Type(TEXT("small"));
	const auto Ink = Style.Color(TEXT("ink"));
	const auto Gold = Style.Color(TEXT("ink.gold"));
	const auto Dim = Style.Color(TEXT("ink.dim"));
	const auto Light = Style.Color(TEXT("thread.400"));
	auto Button = [&](FBox2f R, FString Label, ERecordAction Action, int32 Index, bool bSelected)
	{
		RecordHits.Add(FRecordHit{ R, Action, Index });
		Paint.Button(R, Label, AtlasInBox(R, Pointer), false, true, bSelected, true);
	};
	const float X = List.Min.X + 12.f, W = List.GetSize().X - 24.f, Y = List.Min.Y;
	const float L = Sheet.Min.X + 16.f, Width = Sheet.GetSize().X - 32.f, R = L + Width;
	const TCHAR* Tabs[] = { BSLOC("Achievements"), BSLOC("Trophies"), BSLOC("Guild"), BSLOC("Statistics") };
	const float TabW = (Sheet.Max.X - List.Min.X - 24.f) / 4.f;
	for (int32 I = 0; I < 4; ++I)
	{
		Button(Box(List.Min.X + I * (TabW + 8.f), Sheet.Max.Y + 9.f, TabW, 39.f), Tabs[I], ERecordAction::Tab, I, I == RecordTab);
	}
	Paint.Piece(TEXT("orn_star"), Box(X + 6.f, Y + 18.f, 26.f, 26.f));
	Paint.Text(BSFMT("{Score} / {Max} pts", { TEXT("Score"), Score }, { TEXT("Max"), Maximum }), Bold, Box(X+32,Y+10,W-64,40), Light, EBSUIAlign::Centre);
	Paint.Piece(TEXT("orn_star"), Box(X+W-32,Y+18,26,26));
	const FBox2f Field = Box(X,Y+55,W-44,38);
	Paint.Piece(TEXT("plate_stone"), Field);
	const bool bEditing = bSearching && HasKeyboardFocus();
	Paint.Text(RecordSearch.IsEmpty() && !bEditing ? FString(BSLOC("Search")) : RecordSearch + (bEditing ? TEXT("|") : TEXT("")),
		Small, Field.ExpandBy(-7.f), bEditing ? Ink : Dim);
	RecordHits.Add(FRecordHit{ Field, ERecordAction::Search, 0 });
	Button(Box(X+W-40,Y+55,40,38), TEXT("×"), ERecordAction::Clear, 0, false);
	for (int32 I = 0; I < 6; ++I)
	{
		Button(Box(X,Y+106+I*46,W,39), RecordTab == 1 ? Metals[I] : Categories[I], ERecordAction::Filter, I, RecordTab < 2 && RecordFilter == I);
	}
	Button(Box(X,List.Max.Y-56,W,40), BSLOC("Chronicle"), ERecordAction::Atlas, 0, false);
	if (RecordTab >= 2)
	{
		return; // The existing guild and character records use the same sheet.
	}

	const bool bSummary = RecordTab == 0 && RecordFilter == 0 && RecordSearch.IsEmpty();
	TArray<int32, TInlineAllocator<17>> Rows;
	for (int32 I = 0; I < Feats.Num(); ++I)
	{
		const FFeat& F = Feats[I];
		if (RecordFilter && RecordFilter != (RecordTab == 1 ? F.Tier : F.Category)) continue;
		if (!RecordSearch.IsEmpty() && !FBSText::Tr(F.Name).Contains(RecordSearch) && !FBSText::Tr(F.Detail).Contains(RecordSearch)
			&& !FBSText::Tr(Metals[F.Tier]).Contains(RecordSearch) && !FBSText::Tr(Categories[F.Category]).Contains(RecordSearch)) continue;
		Rows.Add(I);
	}
	Rows.StableSort([&](int32 A, int32 B)
	{
		if (Feats[A].Earned() != Feats[B].Earned()) return Feats[A].Earned();
		return Feats[A].Earned() ? Feats[A].Tier > Feats[B].Tier : Feats[A].Tier < Feats[B].Tier;
	});
	const int32 Limit = bSummary ? 3 : 5;
	if (RecordOffset >= Rows.Num()) RecordOffset = 0;
	Paint.Text(RecordTab == 1 ? Metals[RecordFilter] : Categories[RecordFilter], Bold, Box(L,Y+9,Width-110,28), Ink);
	Paint.Text(FString::Printf(TEXT("%d / %d"), Counts[RecordFilter], Totals[RecordFilter]), Bold, Box(R-108,Y+9,108,28), Gold, EBSUIAlign::Right);
	AtlasDrawBar(Paint, Style, L,R,Y+41, float(Counts[RecordFilter]) / FMath::Max(1, Totals[RecordFilter]));
	if (Rows.IsEmpty()) Paint.Text(BSLOC("No matching achievements"), Bold, Box(L,Y+84,Width,36), Dim, EBSUIAlign::Centre);
	for (int32 I = 0; I < Limit && Rows.IsValidIndex(I + RecordOffset); ++I)
	{
		const FFeat& F = Feats[Rows[I + RecordOffset]];
		const float Top = Y + 63 + I * 68;
		Paint.Fill(Box(L,Top,Width,62), Style.Color(F.Earned() ? TEXT("ink.gold") : TEXT("stone.400"), .16f));
		Paint.Piece(TEXT("badge_level"), Box(L+4,Top+6,50,50));
		Paint.Piece(F.Earned() ? TEXT("orn_star") : TEXT("icon_lock"), Box(L+16,Top+18,26,26), Tints[F.Tier]);
		Paint.Text(F.Name, Bold, Box(L+60,Top+3,Width-187,25), Ink);
		Paint.Text(F.Detail, Small, Box(L+60,Top+29,Width-166,24), Dim);
		Paint.Text(BSFMT("{Metal}  {Points} pts", { TEXT("Metal"), Metals[F.Tier] }, { TEXT("Points"), Values[F.Tier] }),
			Small, Box(R-132,Top+4,123,24), Gold, EBSUIAlign::Right);
		Paint.Text(F.Earned() ? FString(BSLOC("Earned")) : FString::Printf(TEXT("%d / %d"), F.Count, F.Target),
			Small, Box(R-101,Top+29,92,24), F.Earned() ? Style.Color(TEXT("ok")) : Ink, EBSUIAlign::Right);
	}
	if (bSummary)
	{
		const float Half = (Width-20.f)*.5f;
		for (int32 I=1; I<=5; ++I)
		{
			const float A = L + ((I-1)%2)*(Half+20.f), B = Y+276+((I-1)/2)*54;
			const FBox2f Hit = Box(A,B,Half,46);
			RecordHits.Add(FRecordHit{ Hit, ERecordAction::Filter, I });
			Paint.Text(Categories[I], Bold, Box(A,B,Half-58,26), AtlasInBox(Hit,Pointer) ? Gold : Ink);
			Paint.Text(FString::Printf(TEXT("%d / %d"), Counts[I], Totals[I]), Small, Box(A+Half-58,B,58,26), Dim, EBSUIAlign::Right);
			AtlasDrawBar(Paint, Style, A,A+Half,B+29,float(Counts[I])/FMath::Max(1,Totals[I]));
		}
	}
	else if (Rows.Num() > Limit)
	{
		if (RecordOffset > 0) Button(Box(L,Y+413,74,35), TEXT("<"), ERecordAction::Previous, 0, false);
		if (RecordOffset+Limit < Rows.Num()) Button(Box(R-74,Y+413,74,35), TEXT(">"), ERecordAction::Next, 0, false);
		Paint.Text(FString::Printf(TEXT("%d / %d"), RecordOffset/Limit+1, FMath::DivideAndRoundUp(Rows.Num(),Limit)), Small,
			Box(L+80,Y+413,Width-160,35), Ink, EBSUIAlign::Centre);
	}
}

void SBSAtlasWindow::OnFocusLost(const FFocusEvent& Event)
{
	bSearching = false;
	SBSHudPart::OnFocusLost(Event);
}

FReply SBSAtlasWindow::OnKeyChar(const FGeometry&, const FCharacterEvent& Event)
{
	if (!bSearching || !Owner.IsValid() || !Owner->GetModel().bAtlasOpen) return FReply::Unhandled();
	const TCHAR Ch = Event.GetCharacter();
	if (Ch >= TEXT(' ') && RecordSearch.Len() < 32)
	{
		RecordSearch.AppendChar(Ch);
		RecordOffset = 0;
	}
	return FReply::Handled();
}

FReply SBSAtlasWindow::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
{
	if (!bSearching || !Owner.IsValid() || !Owner->GetModel().bAtlasOpen) return FReply::Unhandled();
	if (Event.GetKey() == EKeys::BackSpace && !RecordSearch.IsEmpty())
	{
		RecordSearch.LeftChopInline(1);
		RecordOffset = 0;
	}
	if (Event.GetKey() == EKeys::Escape || Event.GetKey() == EKeys::Enter)
	{
		bSearching = false;
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
	return FReply::Handled();
}

void SBSAtlasWindow::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	FBSUIStyle& Style = Paint.Style;
	const float Opening = FMath::Clamp(static_cast<float>(Model.Now - Model.AtlasChanged) / 0.16f, 0.f, 1.f);
	const float Inverse = 1.f - Opening;
	Paint.Alpha *= Opening;
	Paint.Origin = FVector2f(0.f, 12.f * Inverse * Inverse * Inverse);

	const FBox2f Frame(FVector2f::ZeroVector, Group.Size);
	int32 Page = FMath::Clamp(Model.AtlasPage, 0, 5);
	BSUIPaintWindowFrame(Paint, Frame, AtlasPageLabel(Page), Pointer);

	FBox2f List = Group.Part(TEXT("list"));
	FBox2f Sheet = Group.Part(TEXT("sheet"));
	if (List.GetSize().X < 20.f || Sheet.GetSize().X < 20.f)
	{
		List = FBox2f(FVector2f(20.f, 64.f), FVector2f(300.f, FMath::Min(Group.Size.Y - 24.f, 560.f)));
		Sheet = FBox2f(FVector2f(316.f, 64.f), FVector2f(Group.Size.X - 20.f, List.Max.Y));
	}
	RecordHits.Reset();
	if (Page == 1)
	{
		if (RecordOpened != Model.AtlasChanged)
		{
			RecordOpened = Model.AtlasChanged;
			RecordTab = RecordFilter = RecordOffset = 0;
			RecordSearch.Reset();
		}
		List.Max.Y -= 52.f;
		Sheet.Max.Y -= 52.f;
	}
	else
	{
		RecordOpened = -1.;
	}
	Paint.Piece(TEXT("plate_inset"), List);
	Paint.Piece(TEXT("plate_stone"), Sheet);

	PageBoxes.Reset();
	RoadRows.Reset();
	if (Page == 1)
	{
		PaintAchievements(Paint, Model, List, Sheet, Pointer);
		if (RecordTab < 2) return;
		Page = RecordTab == 2 ? 2 : 1;
	}
	else
	{
		const float ButtonW = List.GetSize().X - 24.f;
		for (int32 Index = 0; Index < 6; ++Index)
		{
			const FVector2f Min(List.Min.X + 12.f, List.Min.Y + 12.f + 46.f * static_cast<float>(Index));
			const FBox2f Rect(Min, Min + FVector2f(ButtonW, 40.f));
			PageBoxes.Add(Rect);
			const bool bHover = AtlasInBox(Rect, Pointer);
			const bool bPressed = bHover && FSlateApplication::IsInitialized() && FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
			Paint.Button(Rect, AtlasPageLabel(Index), bHover, bPressed, true, Index == Page);
		}
	}

	const float Left = Sheet.Min.X + 18.f;
	const float Right = Sheet.Max.X - 18.f;
	const float Bottom = Sheet.Max.Y - 16.f;
	float Y = Sheet.Min.Y + 16.f;
	const FBSUITypeStyle& Title = Style.Type(TEXT("body.bold"));
	const FBSUITypeStyle& Body = Style.Type(TEXT("read"));
	const FBSUITypeStyle& Small = Style.Type(TEXT("small"));
	const FLinearColor Ink = Style.Color(TEXT("ink"));
	const FLinearColor Dim = Style.Color(TEXT("ink.dim"));
	const FLinearColor Gold = Style.Color(TEXT("ink.gold"));
	const UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(Subsystem);

	if (Page == 0)
	{
		const FName Region = Quests ? AtlasCurrentRegion(*Quests, Model.RegionName) : FName(TEXT("dawnglade"));
		const FString RegionShown = AtlasRegionWords(Region);
		Paint.Text(RegionShown, Title, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Title.LinePx)), Ink, EBSUIAlign::Left);
		Y += Title.LinePx + 2.f;
		if (!Model.PlaceName.IsEmpty())
		{
			Paint.Text(Model.PlaceName, Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Dim, EBSUIAlign::Left);
			Y += Small.LinePx + 4.f;
		}
		Paint.Text(BSFMT("Your road through {Region}.", { TEXT("Region"), RegionShown }), Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Gold, EBSUIAlign::Left);
		Y += Small.LinePx + 8.f;
		int32 Done = 0, Total = 0, Active = 0;
		if (Quests)
		{
			AtlasCountRegion(*Quests, Region, Done, Total, Active);
		}
		AtlasDrawBar(Paint, Style, Left, Right, Y, Total > 0 ? static_cast<float>(Done) / static_cast<float>(Total) : 0.f);
		Y += 14.f;
Paint.Text(BSFMT("{Done} of {Total}", FBSArg(TEXT("Done"), Done), FBSArg(TEXT("Total"), Total)), Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Dim, EBSUIAlign::Left);
		Y += Small.LinePx + 10.f;
		TArray<const FBSQuestSpec*> Written;
		if (Quests)
		{
			for (const FBSQuestSpec& Quest : Quests->GetData().Quests)
			{
				if (Quest.Region == Region)
				{
					Written.Add(&Quest);
				}
			}
			Written.Sort([](const FBSQuestSpec& A, const FBSQuestSpec& B)
			{
				return A.Order != B.Order ? A.Order < B.Order : A.Title < B.Title;
			});
		}
		if (Written.Num() == 0)
		{
			AtlasDrawWrapped(Paint, BSLOC("No quest has been written in this region yet."), Body, Left, Right, Y, Bottom, Ink);
		}
		else
		{
			const float Room = FMath::Max(Bottom - Y, 1.f);
			const float Pitch = FMath::Min(Small.LinePx, Room / static_cast<float>(Written.Num()));
			for (const FBSQuestSpec* Quest : Written)
			{
				const EBSQuestState RowState = Quests->GetQuestState(Quest->Id);
				const FString Line = Quest->Title + TEXT(" - ") + AtlasStateWord(RowState);
				const FLinearColor Color = RowState == EBSQuestState::Done ? Style.Color(TEXT("ok"))
					: RowState == EBSQuestState::Unavailable ? Style.Color(TEXT("ivory.faint")) : Dim;
				Paint.Text(Line, Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Pitch)), Color, EBSUIAlign::Left, true);
				Y += Pitch;
			}
		}
	}
	else if (Page == 1)
	{
		const FString Who = Model.Player.Name.IsEmpty() ? FString(BSLOC("Record")) : Model.Player.Name;
		Paint.Text(Who, Title, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Title.LinePx)), Ink, EBSUIAlign::Left, true);
		Y += Title.LinePx + 2.f;
		if (!Model.Player.ClassName.IsEmpty())
		{
			Paint.Text(Model.Player.ClassName, Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Gold, EBSUIAlign::Left);
			Y += Small.LinePx + 2.f;
		}
		Paint.Text(BSFMT("Level {Level}", { TEXT("Level"), Model.Player.Level }), Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Dim, EBSUIAlign::Left);
		Y += Small.LinePx + 14.f;
		int32 Known = 0;
		for (const FBSUISkillRow& Skill : Model.SkillRows)
		{
			Known += Skill.bKnown ? 1 : 0;
		}
		const int32 Done = Quests ? Quests->GetCompletedCount() : 0;
		const int32 Hand = Quests ? Quests->GetActiveCount() : 0;
		int32 Story = 0;
		int32 StoryDone = 0;
		if (Quests)
		{
			for (const FBSQuestSpec& Quest : Quests->GetData().Quests)
			{
				++Story;
				StoryDone += Quests->GetQuestState(Quest.Id) == EBSQuestState::Done ? 1 : 0;
			}
		}
		auto Row = [&](const FString& Label, int32 Count)
		{
			Paint.Text(Label, Body, FBox2f(FVector2f(Left, Y), FVector2f(Right - 64.f, Y + Body.LinePx)), Ink, EBSUIAlign::Left, true);
			Paint.Text(FString::FromInt(Count), Title, FBox2f(FVector2f(Right - 60.f, Y), FVector2f(Right, Y + Title.LinePx)), Gold, EBSUIAlign::Right);
			Y += FMath::Max(Body.LinePx, Title.LinePx) + 8.f;
		};
		Row(BSLOC("Quests done"), Done);
		Row(BSLOC("Quests in hand"), Hand);
		Row(BSLOC("Skills learned"), Known);
		Y += 6.f;
		AtlasDrawBar(Paint, Style, Left, Right, Y, Story > 0 ? static_cast<float>(StoryDone) / static_cast<float>(Story) : 0.f);
		Y += 16.f;
Paint.Text(BSFMT("{Done} of {Total}", FBSArg(TEXT("Done"), StoryDone), FBSArg(TEXT("Total"), Story)), Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Dim, EBSUIAlign::Left);
	}
	else if (Page == 2)
	{
		const UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(Subsystem);
		const bool bGuild = Guilds && Guilds->GetClientView().bInGuild && !Guilds->GetClientView().GuildName.IsEmpty();
		Paint.Text(BSLOC("Guild"), Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Gold, EBSUIAlign::Left);
		Y += Small.LinePx + 4.f;
		if (bGuild)
		{
			Paint.Text(Guilds->GetClientView().GuildName, Title, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Title.LinePx)), Ink, EBSUIAlign::Left, true);
			Y += Title.LinePx + 2.f;
			if (!Guilds->GetClientView().OwnRank.IsEmpty())
			{
				Paint.Text(Guilds->GetClientView().OwnRank, Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Dim, EBSUIAlign::Left, true);
				Y += Small.LinePx + 8.f;
			}
		}
		else
		{
			Y = AtlasDrawWrapped(Paint, BSLOC("No house keeps a tally yet."), Body, Left, Right, Y, Bottom, Ink);
			Y += 10.f;
		}
		static const FName Order[] = { TEXT("dawnglade"), TEXT("riftway"), TEXT("skysteps"), TEXT("highcrown"), TEXT("board") };
		for (const FName Region : Order)
		{
			int32 Done = 0, Total = 0, Active = 0;
			if (Quests)
			{
				AtlasCountRegion(*Quests, Region, Done, Total, Active);
			}
			if (Total <= 0 || Y + 36.f > Bottom)
			{
				continue;
			}
			Paint.Text(AtlasRegionWords(Region), Body, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Body.LinePx)), Ink, EBSUIAlign::Left, true);
			Y += Body.LinePx + 2.f;
			AtlasDrawBar(Paint, Style, Left, Right, Y, static_cast<float>(Done) / static_cast<float>(Total));
			Y += 12.f;
Paint.Text(BSFMT("{Done} of {Total}", FBSArg(TEXT("Done"), Done), FBSArg(TEXT("Total"), Total)), Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Dim, EBSUIAlign::Left);
			Y += Small.LinePx + 10.f;
		}
	}
	else if (Page == 3)
	{
		if (!Model.Player.ClassName.IsEmpty())
		{
			Paint.Text(Model.Player.ClassName, Title, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Title.LinePx)), Ink, EBSUIAlign::Left, true);
			Y += Title.LinePx + 6.f;
		}
		Y = AtlasDrawWrapped(Paint, BSLOC("This land has no crafting trade yet. These are the skills your class teaches."), Body, Left, Right, Y, Bottom, Ink);
		Y += 10.f;
		for (const FBSUISkillRow& Skill : Model.SkillRows)
		{
			if (Y + 28.f > Bottom)
			{
				break;
			}
			const FString Line = Skill.bKnown ? FString(BSLOC("Learned")) : BSFMT("Level {Level}", { TEXT("Level"), Skill.Level });
			Paint.Text(Skill.Name, Body, FBox2f(FVector2f(Left, Y), FVector2f(Right - 150.f, Y + Body.LinePx)), Skill.bKnown ? Ink : Dim, EBSUIAlign::Left, true);
			Paint.Text(Line, Small, FBox2f(FVector2f(Right - 146.f, Y), FVector2f(Right, Y + Small.LinePx)), Skill.bKnown ? Style.Color(TEXT("ok")) : Dim, EBSUIAlign::Right, true);
			Y += Body.LinePx + 6.f;
		}
	}
	else if (Page == 4)
	{
		const UBSCombatComponent* Combat = nullptr;
		if (ACharacter* Hero = Subsystem->GetHero())
		{
			Combat = Hero->FindComponentByClass<UBSCombatComponent>();
		}
		const FBSSkillTree* Tree = Combat ? Combat->GetTree() : nullptr;
		if (!Tree)
		{
			AtlasDrawWrapped(Paint, BSLOC("No class tree is open."), Body, Left, Right, Y, Bottom, Ink);
		}
		else
		{
			const FName Branch = Combat->GetBranch();
			if (!Branch.IsNone())
			{
				Paint.Text(BSFMT("Your way: {Name}.", { TEXT("Name"), Tree->BranchName(Branch) }), Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Gold, EBSUIAlign::Left, true);
				Y += Small.LinePx + 8.f;
			}
			FName ShownBranch = NAME_None;
			bool bShownShared = false;
			for (const FBSTreeNode& Node : Tree->Nodes)
			{
				if (Node.Kind == EBSTreeNodeKind::Skill || Y + Body.LinePx > Bottom)
				{
					continue;
				}
				if (Node.Branch.IsNone())
				{
					if (!bShownShared)
					{
						bShownShared = true;
					}
				}
				else if (Node.Branch != ShownBranch)
				{
					ShownBranch = Node.Branch;
					Paint.Text(Tree->BranchName(Node.Branch), Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Gold, EBSUIAlign::Left, true);
					Y += Small.LinePx + 4.f;
				}
				const bool bHeld = Combat->HoldsNode(Node.Id);
				Paint.Text(Node.Name, Body, FBox2f(FVector2f(Left, Y), FVector2f(Right - 120.f, Y + Body.LinePx)), bHeld ? Ink : Dim, EBSUIAlign::Left, true);
				Paint.Text(bHeld ? FString(BSLOC("Learned")) : FString(BSLOC("Not yet")), Small, FBox2f(FVector2f(Right - 116.f, Y), FVector2f(Right, Y + Small.LinePx)), bHeld ? Style.Color(TEXT("ok")) : Dim, EBSUIAlign::Right);
				Y += Body.LinePx + 2.f;
				if (!Node.Does.IsEmpty() && Y + Small.LinePx <= Bottom)
				{
					Paint.Text(Node.Does, Small, FBox2f(FVector2f(Left + 12.f, Y), FVector2f(Right, Y + Small.LinePx)), Dim, EBSUIAlign::Left, true);
					Y += Small.LinePx + 6.f;
				}
			}
		}
	}
	else
	{
		Paint.Text(BSLOC("On the road"), Title, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Title.LinePx)), Ink, EBSUIAlign::Left);
		Y += Title.LinePx + 8.f;
		TArray<FBSQuestLogEntry> Entries;
		if (Quests)
		{
			Quests->GetQuestLog(Entries);
		}
		if (Entries.Num() == 0)
		{
			AtlasDrawWrapped(Paint, BSLOC("Nothing is on the road."), Body, Left, Right, Y, Bottom, Ink);
		}
		else
		{
			if (RoadQuest.IsNone() || !Entries.ContainsByPredicate([this](const FBSQuestLogEntry& Entry) { return Entry.Id == RoadQuest; }))
			{
				RoadQuest = Entries[0].Id;
			}
			const FBSQuestLogEntry* Open = nullptr;
			for (const FBSQuestLogEntry& Entry : Entries)
			{
				if (Y + 36.f > Bottom - 80.f)
				{
					break;
				}
				const FBox2f Rect(FVector2f(Left, Y), FVector2f(Right, Y + 32.f));
				RoadRows.Add(TPair<FName, FBox2f>(Entry.Id, Rect));
				const bool bOn = Entry.Id == RoadQuest;
				const bool bHover = AtlasInBox(Rect, Pointer);
				const bool bPressed = bHover && FSlateApplication::IsInitialized() && FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
				Paint.Button(Rect, Entry.Title, bHover, bPressed, true, bOn, true);
				Y += 38.f;
				if (bOn)
				{
					Open = &Entry;
				}
			}
			if (!Open)
			{
				Open = Entries.FindByPredicate([this](const FBSQuestLogEntry& Entry) { return Entry.Id == RoadQuest; });
			}
			if (Open && Y < Bottom)
			{
				Y += 4.f;
				Paint.Fill(FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + 1.f)), Style.Color(TEXT("ink.gold"), 0.45f));
				Y += 8.f;
				Y = AtlasDrawWrapped(Paint, Open->Text, Body, Left, Right, Y, Bottom - 20.f, Ink);
				Y += 6.f;
				if (Open->Objectives.Num() > 0 && Y + 18.f < Bottom)
				{
					Paint.Text(BSLOC("Objectives"), Small, FBox2f(FVector2f(Left, Y), FVector2f(Right, Y + Small.LinePx)), Gold, EBSUIAlign::Left);
					Y += Small.LinePx + 4.f;
					for (const FBSQuestObjectiveView& Objective : Open->Objectives)
					{
						if (Y + Small.LinePx > Bottom)
						{
							break;
						}
						const FVector2f Dot(Left + 6.f, Y + Small.LinePx * 0.45f);
						Paint.DiscFill(Dot, 4.f, Objective.bDone ? Style.Color(TEXT("ok")) : Dim);
						Paint.Text(Objective.Text, Small, FBox2f(FVector2f(Left + 16.f, Y), FVector2f(Right, Y + Small.LinePx)), Objective.bDone ? Dim : Ink, EBSUIAlign::Left, true);
						Y += Small.LinePx + 3.f;
					}
				}
			}
		}
	}
}

void SBSAtlasWindow::OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return;
	}
	if (bSearching)
	{
		bSearching = false;
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
	for (const FRecordHit& Hit : RecordHits)
	{
		if (!AtlasInBox(Hit.Rect, Local)) continue;
		Subsystem->PlaySound(TEXT("click"));
		switch (Hit.Action)
		{
		case ERecordAction::Tab:
			RecordTab = Hit.Index;
			RecordFilter = 0;
			RecordSearch.Reset();
			break;
		case ERecordAction::Filter:
			if (RecordTab >= 2) RecordTab = 0;
			RecordFilter = Hit.Index;
			RecordSearch.Reset();
			break;
		case ERecordAction::Search:
			if (RecordTab >= 2) RecordTab = 0;
			bSearching = true;
			FSlateApplication::Get().SetKeyboardFocus(SharedThis(this), EFocusCause::Mouse);
			break;
		case ERecordAction::Clear:
			RecordSearch.Reset();
			break;
		case ERecordAction::Previous:
			RecordOffset = FMath::Max(0, RecordOffset - 5);
			return;
		case ERecordAction::Next:
			RecordOffset += 5;
			return;
		case ERecordAction::Atlas:
			Subsystem->OpenAtlas(0);
			return;
		}
		RecordOffset = 0;
		return;
	}
	if (AtlasInBox(BSUIWindowCloseButton(FBox2f(FVector2f::ZeroVector, Group.Size)), Local))
	{
		Subsystem->SetWindowOpen(TEXT("atlas"), false);
		return;
	}
	for (int32 Index = 0; Index < PageBoxes.Num(); ++Index)
	{
		if (!AtlasInBox(PageBoxes[Index], Local))
		{
			continue;
		}
		Subsystem->PlaySound(TEXT("click"));
		Subsystem->OpenAtlas(Index);
		return;
	}
	for (const TPair<FName, FBox2f>& Row : RoadRows)
	{
		if (!AtlasInBox(Row.Value, Local))
		{
			continue;
		}
		RoadQuest = Row.Key;
		Subsystem->PlaySound(TEXT("click"));
		return;
	}
}
