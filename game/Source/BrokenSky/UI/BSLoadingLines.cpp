// The loading screen's words: the tips of its settings and lines taken from the game's own data in
// Content/BrokenSky/Data (what people say, what the signs say, what the places, creatures, classes and things are).

#include "BSLoadingSubsystem.h"
#include "BSLoadingSettings.h"
#include "BrokenSky.h"
#include "BSText.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "BSKeyMap.h"

/** The language (FBSText::Serial) the lines were last gathered in: a line put together from pieces is composed in it (PickLook gathers again when it has changed). */
int32 GBSLoadingLinesLanguage = -1;
/** The key map's count of changes when the lines were gathered: a tip names the player's keys. */
int32 GBSLoadingLinesKeys = -1;

namespace
{
	TSharedPtr<FJsonObject> ReadData(const TCHAR* File)
	{
		FString Text;
		TSharedPtr<FJsonObject> Root;
		const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data"), File);
		if (FFileHelper::LoadFileToString(Text, *Path))
		{
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root);
		}
		return Root;
	}

	const TArray<TSharedPtr<FJsonValue>>& List(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		static const TArray<TSharedPtr<FJsonValue>> None;
		const TArray<TSharedPtr<FJsonValue>>* Found = nullptr;
		return Object.IsValid() && Object->TryGetArrayField(Field, Found) && Found ? *Found : None;
	}

	FString Word(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		FString Value;
		if (Object.IsValid())
		{
			Object->TryGetStringField(Field, Value);
		}
		return Value;
	}

	FString Capital(const FString& Text)
	{
		return Text.IsEmpty() ? Text : FBSText::Upper(Text.Left(1)) + Text.Mid(1);
	}

	/** The design's notes to the builders are not for a player's eyes: a text with any of these words is left out. */
	bool IsForPlayers(const FString& Text)
	{
		static const TCHAR* const Notes[] = { TEXT("hero"), TEXT("player"), TEXT("zone plan"), TEXT("proposal"), TEXT("spawn"), TEXT("quest"), TEXT("camera"), TEXT("viewpoint"),
			TEXT("stand-in"), TEXT("placeholder"), TEXT("the game"), TEXT("this build"), TEXT("scenery"), TEXT("nothing to do"), TEXT("read as"), TEXT("skeleton"), TEXT("mesh"), TEXT("clip"), TEXT(" ai "), TEXT("("), TEXT("{"), TEXT("level ") };
		const FString Lower = TEXT(" ") + Text.ToLower() + TEXT(" ");
		for (const TCHAR* Note : Notes)
		{
			if (Lower.Contains(Note))
			{
				return false;
			}
		}
		return true;
	}
}

void UBSLoadingSubsystem::GatherLines()
{
	const UBSLoadingSettings* Config = UBSLoadingSettings::Get();
	Lines.Reset();
	LineBag.Reset();
	GBSLoadingLinesLanguage = FBSText::Serial();
	const UBSKeyMap* KeyMap = UBSKeyMap::Get(this);
	GBSLoadingLinesKeys = KeyMap ? KeyMap->GetSerial() : -1;
	// Text is checked in English (its length, and that it is for players); Shown, when given, is what the screen shows: the
	// same line put together in the player's language.
	auto Add = [this, Config](const FString& Label, const FString& Text, FName Source, bool bCheck, const FString& Shown = FString())
	{
		const FString Clean = Text.TrimStartAndEnd();
		if (Clean.Len() < Config->LineMinLetters || Clean.Len() > Config->LineMaxLetters || (bCheck && !IsForPlayers(Clean)))
		{
			return;
		}
		FLine Line;
		Line.Label = Label;
		Line.Text = Shown.IsEmpty() ? Clean : Shown.TrimStartAndEnd();
		Line.Source = Source;
		Lines.Add(MoveTemp(Line));
	};
	// A tip names the player's own keys (controls-001): what it shows is put together now, gathered again when a key changes.
	for (const FString& Tip : Config->Tips)
	{
		Add(Config->TipLabel, Tip, TEXT("tip"), false, UBSKeyMap::FillKeys(this, Tip));
	}
	if (Config->bLinesFromData)
	{
		// People: who they are, then what they say to anyone at any time (a greeting, a call, a cry).
		TMap<FString, FString> People;
		const TSharedPtr<FJsonObject> Npcs = ReadData(TEXT("npcs.json"));
		for (const TSharedPtr<FJsonValue>& Value : List(Npcs, TEXT("npcs")))
		{
			const TSharedPtr<FJsonObject> Npc = Value->AsObject();
			const FString Title = Word(Npc, TEXT("title"));
			const FString Name = Word(Npc, TEXT("name"));
			People.Add(Word(Npc, TEXT("id")), Title.IsEmpty() ? Name : BSFMT("{Name}, {Title}", { TEXT("Name"), Name }, { TEXT("Title"), Title }));
		}
		const TSharedPtr<FJsonObject> Said = ReadData(TEXT("lines.json"));
		for (const TSharedPtr<FJsonValue>& Value : List(Said, TEXT("npc")))
		{
			const TSharedPtr<FJsonObject> Line = Value->AsObject();
			const FString Kind = Word(Line, TEXT("kind"));
			const FString When = Word(Line, TEXT("when"));
			const FString* Who = People.Find(Word(Line, TEXT("npc")));
			if (Who && (Kind == TEXT("greeting") || Kind == TEXT("bark") || Kind == TEXT("cry") || Kind == TEXT("idle")) && (When.IsEmpty() || When == TEXT("always")))
			{
				Add(*Who, Word(Line, TEXT("text")), TEXT("person"), true);
			}
		}
		// Places: what stands written there, and what the place is.
		const TSharedPtr<FJsonObject> Places = ReadData(TEXT("places.json"));
		TMap<FString, FString> PlaceNames;
		for (const TSharedPtr<FJsonValue>& Value : List(Places, TEXT("places")))
		{
			const TSharedPtr<FJsonObject> Place = Value->AsObject();
			PlaceNames.Add(Word(Place, TEXT("id")), Word(Place, TEXT("name")));
			Add(Word(Place, TEXT("name")), Word(Place, TEXT("what")), TEXT("place"), true);
		}
		for (const TSharedPtr<FJsonValue>& Value : List(Places, TEXT("signs")))
		{
			const TSharedPtr<FJsonObject> Sign = Value->AsObject();
			const FString* Where = PlaceNames.Find(Word(Sign, TEXT("place")));
			const FString Kind = Capital(FBSText::Tr(Word(Sign, TEXT("kind"))));
			const FString Label = Where ? BSFMT("{Kind}, {Place}", FBSArg::Plain(TEXT("Kind"), Kind), { TEXT("Place"), *Where }) : Kind;
			for (const TSharedPtr<FJsonValue>& Text : List(Sign, TEXT("text")))
			{
				Add(Label, Text->AsString(), TEXT("sign"), true);
			}
		}
		// Creatures: what one sees before it strikes, and what to do about it.
		const TSharedPtr<FJsonObject> Creatures = ReadData(TEXT("creatures.json"));
		for (const TSharedPtr<FJsonValue>& Value : List(Creatures, TEXT("abilities")))
		{
			const TSharedPtr<FJsonObject> Ability = Value->AsObject();
			const FString Tell = Word(Ability, TEXT("tell"));
			const FString Does = Word(Ability, TEXT("does"));
			const FString Answer = Word(Ability, TEXT("answer"));
			if (!Tell.IsEmpty() && !Does.IsEmpty() && !Answer.IsEmpty())
			{
				Add(Word(Ability, TEXT("name")), FString::Printf(TEXT("Before it: %s. Then: %s. %s."), *Tell, *Does, *Capital(Answer)), TEXT("creature"), true,
					BSFMT("Before it: {Tell}. Then: {Does}. {Answer}.", { TEXT("Tell"), Tell }, { TEXT("Does"), Does }, FBSArg::Plain(TEXT("Answer"), Capital(FBSText::Tr(Answer)))));
			}
		}
		for (const TSharedPtr<FJsonValue>& Value : List(Creatures, TEXT("creatures")))
		{
			const TSharedPtr<FJsonObject> Creature = Value->AsObject();
			Add(Word(Creature, TEXT("name")), Word(Creature, TEXT("look")), TEXT("creature"), true);
		}
		const TSharedPtr<FJsonObject> Classes = ReadData(TEXT("classes.json"));
		for (const TSharedPtr<FJsonValue>& Value : List(Classes, TEXT("classes")))
		{
			const TSharedPtr<FJsonObject> Class = Value->AsObject();
			Add(Word(Class, TEXT("name")), Word(Class, TEXT("description")), TEXT("class"), true);
		}
		const TSharedPtr<FJsonObject> Items = ReadData(TEXT("items.json"));
		for (const TSharedPtr<FJsonValue>& Value : List(Items, TEXT("items")))
		{
			const TSharedPtr<FJsonObject> Item = Value->AsObject();
			Add(Word(Item, TEXT("name")), Word(Item, TEXT("description")), TEXT("item"), true);
		}
	}
	TMap<FName, int32> Counts;
	for (const FLine& Line : Lines)
	{
		Counts.FindOrAdd(Line.Source) += 1;
	}
	FString By;
	for (const TPair<FName, int32>& Pair : Counts)
	{
		By += FString::Printf(TEXT("%s%d %s"), By.IsEmpty() ? TEXT("") : TEXT(", "), Pair.Value, *Pair.Key.ToString());
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Loading: %d lines for the screen (%s)"), Lines.Num(), *By);
}

void UBSLoadingSubsystem::LogLines() const
{
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSLoadingLines %d [%s] %s: %s"), Index + 1, *Lines[Index].Source.ToString(), *Lines[Index].Label, *Lines[Index].Text);
	}
}
