#include "BSNetChat.h"
#include "BSChatSubsystem.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSNet.h"
#include "BSNetCrowdChat.h"
#include "BSPartyQuestion.h"
#include "BSNetPlayerComponent.h"
#include "BSNetRequests.h"
#include "BSNetSettings.h"
#include "BSNetTools.h"
#include "BSPlayerKeys.h"
#include "BSText.h"
#include "BSUISubsystem.h"
#include "BSUITypes.h"
#include "BrokenSky.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// A named namespace, not an anonymous one: in a unity build the anonymous namespaces of several files are one, and
// helpers of one name there clash (gotcha 233).
namespace BSNetChatLocal
{
	const FName KindSay(TEXT("chat.say"));
	const FName NoticeLine(TEXT("chat.line"));
	const FName NoticeRefused(TEXT("chat.refused"));
	const FName NoticeEnd(TEXT("chat.server_ends"));

	/** Why the server refused a line (the notice's number). */
	enum class ERefusal : int32
	{
		NoHero = 1,
		Form,
		Channel,
		Empty,
		Long,
		Fast,
		/** The requests' own limit dropped his line before the chat saw it (sent at most once a second). */
		OverLimit,
		/** (Piece M) A whisper to a name no player's hero has on this server (the name comes back in the notice's text). */
		NoSuchName,
		/** A whisper to his own name. */
		WhisperSelf,
		/** Party with no party. */
		NoParty,
		/** Guild with no guild. */
		NoGuild,
		/** An administrator muted him (wave 1b). */
		Muted,
	};

	/** The longest hero name a whisper may name or a refusal may carry back. */
	constexpr int32 MostNameLength = 32;
	/** The longest command word of an emote of the list. */
	constexpr int32 MostEmoteWord = 24;

	/** On a client: whom his last emotes of the list were aimed at (the name his target's frame showed then), by the
	 *  number each was sent with. The server sends the number back in his own line, and his client names them there: a
	 *  person of the world stands on each client by itself, so the server could not send her back, and one who has gone
	 *  since is still named. */
	struct FAimedEmote
	{
		int32 Number = 0;
		FString Name;
	};
	constexpr int32 MostAimedEmotes = 16;
	int32 LastEmoteNumber = 0;
	TArray<FAimedEmote> AimedEmotes;

	const TCHAR* RefusalWord(ERefusal Why)
	{
		switch (Why)
		{
		case ERefusal::NoHero: return TEXT("no_hero");
		case ERefusal::Form: return TEXT("form");
		case ERefusal::Channel: return TEXT("channel");
		case ERefusal::Empty: return TEXT("empty");
		case ERefusal::Long: return TEXT("long");
		case ERefusal::Fast: return TEXT("fast");
		case ERefusal::OverLimit: return TEXT("over_limit");
		case ERefusal::NoSuchName: return TEXT("no_such_name");
		case ERefusal::WhisperSelf: return TEXT("whisper_self");
		case ERefusal::NoParty: return TEXT("no_party");
		case ERefusal::NoGuild: return TEXT("no_guild");
		case ERefusal::Muted: return TEXT("muted");
		default: return TEXT("unknown");
		}
	}

	/** What his red line says of a refusal (Name: the name a whisper went to, for NoSuchName). */
	FString RefusalText(ERefusal Why, const FString& Name = FString())
	{
		switch (Why)
		{
		case ERefusal::NoSuchName: return BSFMT("No player named {Name} is in the zone.", FBSArg::Typed(TEXT("Name"), Name));
		case ERefusal::WhisperSelf: return BSLOC("You cannot whisper to yourself.");
		case ERefusal::NoParty: return BSLOC("You are not in a group.");
		case ERefusal::NoGuild: return BSLOC("You are not in a guild.");
		case ERefusal::Muted: return TEXT("You are muted by an administrator.");
		case ERefusal::Long: return BSLOC("That message is too long.");
		case ERefusal::Fast:
		case ERefusal::OverLimit: return BSLOC("You are speaking too quickly. Wait a moment.");
		case ERefusal::Channel: return BSLOC("You cannot speak in that channel.");
		default: return BSLOC("Your message was not sent.");
		}
	}

	bool IsSay(int32 Channel) { return Channel == static_cast<int32>(EBSChatChannel::Say); }
	bool IsZone(int32 Channel) { return Channel == static_cast<int32>(EBSChatChannel::Zone); }
	bool IsWhisper(int32 Channel) { return Channel == static_cast<int32>(EBSChatChannel::Whisper); }
	bool IsParty(int32 Channel) { return Channel == static_cast<int32>(EBSChatChannel::Party); }
	bool IsGuild(int32 Channel) { return Channel == static_cast<int32>(EBSChatChannel::Guild); }
	bool IsEmote(int32 Channel) { return Channel == static_cast<int32>(EBSChatChannel::Emote); }
	/** A channel a player speaks in (never System). */
	bool IsSpoken(int32 Channel)
	{
		return IsSay(Channel) || IsZone(Channel) || IsWhisper(Channel) || IsParty(Channel) || IsGuild(Channel) || IsEmote(Channel);
	}

	/** The channel's word in counts and tests. */
	const TCHAR* ChannelWord(int32 Channel)
	{
		return IsSay(Channel) ? TEXT("say") : IsZone(Channel) ? TEXT("zone") : IsWhisper(Channel) ? TEXT("whisper")
			: IsParty(Channel) ? TEXT("party") : IsGuild(Channel) ? TEXT("guild") : IsEmote(Channel) ? TEXT("emote") : TEXT("none");
	}

	bool ChannelOfWord(const FString& Word, EBSChatChannel& OutChannel)
	{
		for (const EBSChatChannel Each : {EBSChatChannel::Say, EBSChatChannel::Zone, EBSChatChannel::Whisper, EBSChatChannel::Party,
			EBSChatChannel::Guild, EBSChatChannel::Emote})
		{
			if (Word == ChannelWord(static_cast<int32>(Each)))
			{
				OutChannel = Each;
				return true;
			}
		}
		return false;
	}

	/** The emotes of the list by their command words, as the game's lines.json has them ("/wave": "wave"), read once.
	 *  Empty when the file cannot be read: then no emote of the list is taken, and the log says why. */
	const TSet<FString>& EmoteWords()
	{
		static TSet<FString> Words;
		static bool bRead = false;
		if (!bRead)
		{
			bRead = true;
			FString Text;
			TSharedPtr<FJsonObject> Root;
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
			if (FFileHelper::LoadFileToString(Text, *FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data/lines.json")))
				&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid()
				&& Root->TryGetArrayField(TEXT("emotes"), List) && List)
			{
				for (const TSharedPtr<FJsonValue>& Value : *List)
				{
					const TSharedPtr<FJsonObject>* Object = nullptr;
					FString Command;
					if (Value.IsValid() && Value->TryGetObject(Object) && Object && (*Object)->TryGetStringField(TEXT("command"), Command))
					{
						Command.RemoveFromStart(TEXT("/"));
						Words.Add(Command.ToLower());
					}
				}
			}
			if (Words.IsEmpty())
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSNetChat: the emotes' list cannot be read (Content/BrokenSky/Data/lines.json): every emote of the list is refused"));
			}
			else
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSNetChat: %d emotes of the list known to the chat"), Words.Num());
			}
		}
		return Words;
	}

	/** An emote's command word as a client of this game sends it: 1 to MostEmoteWord small letters or underscores, and
	 *  one of the list's. */
	bool IsEmoteWord(const FString& Word)
	{
		if (Word.IsEmpty() || Word.Len() > MostEmoteWord)
		{
			return false;
		}
		for (const TCHAR Letter : Word)
		{
			if (!((Letter >= TEXT('a') && Letter <= TEXT('z')) || Letter == TEXT('_')))
			{
				return false;
			}
		}
		return EmoteWords().Contains(Word);
	}

	/** A break of the line or of the paragraph: it becomes a space (one message must never read as several). */
	bool IsBreak(uint32 Code)
	{
		return Code == 0x09 || Code == 0x0A || Code == 0x0B || Code == 0x0C || Code == 0x0D || Code == 0x85
			|| Code == 0x2028 || Code == 0x2029;
	}

	/** A character no line carries: the control characters (C0, DEL, C1), the line and paragraph separators, and those
	 *  that turn the writing's direction or mark it unseen, with which a line could be made to read as another's. */
	bool IsBarred(TCHAR C)
	{
		const uint32 Code = static_cast<uint32>(C);
		return Code < 0x20 || (Code >= 0x7F && Code <= 0x9F) || Code == 0x061C || Code == 0x200E || Code == 0x200F
			|| Code == 0x2028 || Code == 0x2029 || (Code >= 0x202A && Code <= 0x202E) || (Code >= 0x2066 && Code <= 0x2069);
	}

	/** A space or a character that shows nothing by itself: Unicode's default-ignorable characters (zero-width ones,
	 *  fillers, variation selectors, the Mongolian ones, tags, the musical score's formatting) and the blank of Braille.
	 *  A line of these alone has no words. */
	bool IsBlankOrUnseen(uint32 Code)
	{
		return Code <= 0x20 || Code == 0x00A0 || Code == 0x00AD || Code == 0x034F || Code == 0x061C || Code == 0x115F
			|| Code == 0x1160 || Code == 0x1680 || Code == 0x17B4 || Code == 0x17B5 || (Code >= 0x180B && Code <= 0x180F)
			|| (Code >= 0x2000 && Code <= 0x200F) || (Code >= 0x2028 && Code <= 0x202F) || (Code >= 0x205F && Code <= 0x206F)
			|| Code == 0x2800 || Code == 0x3000 || Code == 0x3164 || (Code >= 0xFE00 && Code <= 0xFE0F) || Code == 0xFEFF
			|| Code == 0xFFA0 || (Code >= 0xFFF0 && Code <= 0xFFF8) || (Code >= 0x1BCA0 && Code <= 0x1BCA3)
			|| (Code >= 0x1D173 && Code <= 0x1D17A) || (Code >= 0xE0000 && Code <= 0xE0FFF);
	}

	bool IsHighHalf(uint32 Code) { return Code >= 0xD800 && Code <= 0xDBFF; }
	bool IsLowHalf(uint32 Code) { return Code >= 0xDC00 && Code <= 0xDFFF; }

	/** The text's characters one by one, each a Unicode scalar with where it begins and how many letters of the text
	 *  it takes: a pair of halves is one character; a half on its own is given as 0xFFFFFFFF (it is no character). */
	template <typename FEach>
	void ForEachCharacter(const FString& Text, FEach&& Each)
	{
		for (int32 Index = 0; Index < Text.Len(); ++Index)
		{
			const uint32 Code = static_cast<uint32>(Text[Index]);
			if (IsHighHalf(Code) && Index + 1 < Text.Len() && IsLowHalf(static_cast<uint32>(Text[Index + 1])))
			{
				Each(0x10000 + ((Code - 0xD800) << 10) + (static_cast<uint32>(Text[Index + 1]) - 0xDC00), Index, 2);
				++Index;
			}
			else
			{
				Each(IsHighHalf(Code) || IsLowHalf(Code) ? 0xFFFFFFFFu : Code, Index, 1);
			}
		}
	}

	/** How many characters a text has as a person counts them (a character beyond the first plane is one, not two). */
	int32 CharacterCount(const FString& Text)
	{
		int32 Count = 0;
		ForEachCharacter(Text, [&Count](uint32, int32, int32) { ++Count; });
		return Count;
	}

	/** The chat's limit as the server uses it, whatever a settings file says (its editor's limits do not hold there). */
	int32 MostCharacters() { return FMath::Clamp(UBSNetSettings::Get()->ChatMostCharacters, 1, 480); }

	void Refuse(APlayerController* From, const APawn* Hero, ERefusal Why, const FString& Name = FString())
	{
		FBSNetRequests::CountFor(*FString::Printf(TEXT("chat.refused_%s"), RefusalWord(Why)), Hero);
		FBSNetRequests::Refuse(Hero ? static_cast<const AActor*>(Hero) : From, KindSay, RefusalWord(Why), true);
		FBSNetArgs Notice;
		Notice.AddInt(static_cast<int32>(Why));
		// Only a whisper to no such name carries a text back: the name as he wrote it, its barred characters out (no break
		// can enter his red line), at most a name's length (longer ones are refused for their form before).
		if (Why == ERefusal::NoSuchName)
		{
			int32 TakenOut = 0;
			Notice.SetText(FBSNetChat::CleanWords(Name, TakenOut).Left(MostNameLength));
		}
		FBSNetRequests::Notify(From, NoticeRefused, Notice);
	}

	/** How long BSNetChatSeen waits for a line that should be there (a packet sent again can bring it a second late). */
	constexpr double SeenWaitMost = 6.0;
	/** How long a count that has reached its number must stay unchanged before it is judged: a line more from the same
	 *  burst would come within it. */
	constexpr double SeenSettle = 0.3;

	/** Judges now, or each frame until Judge says it is done (Judge returns true while it still waits); meanwhile this
	 *  machine's test script is held, so that no later line of it runs before the verdict. */
	void JudgeInTime(UWorld* World, TFunction<bool()> Judge, const FString& What)
	{
		if (!Judge())
		{
			return;
		}
		TSharedRef<bool> bDone = MakeShared<bool>(false);
		// A check the other client's script sent here: its sender is told when this verdict is written.
		TSharedPtr<FBSNetTools::FRemoteWord> Word = FBSNetTools::RemoteWord;
		if (Word)
		{
			++Word->Open;
		}
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Judge, bDone, Word](float)
		{
			if (Judge())
			{
				return true;
			}
			*bDone = true;
			if (Word)
			{
				--Word->Open;
				Word->EndIfJudged();
			}
			return false;
		}));
		if (IBSPlayerKeys* Keys = World ? Cast<IBSPlayerKeys>(World->GetFirstPlayerController()) : nullptr)
		{
			Keys->HoldTestUntil([bDone]() { return *bDone; }, 0.f, static_cast<float>(SeenWaitMost + SeenSettle + 1.0), What);
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSNetChat: %s cannot hold this machine's test script (no player controller of the game's own here)"), *What);
		}
	}

	/** The test word BSNetChatSeen <tag> <count> <say|zone> <speaker> <words ... | * | text: parts ...>: this client's
	 *  chat holds so many lines of that channel from that speaker with exactly these words (case and all; joined by
	 *  single spaces; * for any words; text: and then BSNetAsk's parts, t:, tn: and tc:, for a text that cannot be
	 *  written in a script line), and every one of them came from the server (typed: no line of this client's own shown
	 *  before it). A count of 0 is judged at once (asked in the frame a line is typed, it proves nothing showed before
	 *  the server's word); a count above 0 waits until the chat has that many and they stay so for SeenSettle, at most
	 *  SeenWaitMost, and is judged then, a NO if they have not stayed so (the script is held meanwhile).
	 *  <count>_clean: exactly so many on a clean line; where the line loses or unevenly delays packets on purpose, at
	 *  least so many (a packet sent again lets a credit grow). 0_clean is 0 everywhere.
	 *  size: <characters> <bytes> <code> in place of the words: lines whose words are exactly that many characters (a
	 *  character past U+FFFF, two halves in the text, counts as one), that many bytes in UTF-8, and every character
	 *  the one of that code; read from the line itself, not made by the parts that sent it. */
	bool ReadSize(const TArray<FString>& Args, int32& OutCharacters, int32& OutBytes, uint32& OutCode)
	{
		if (Args.Num() != 8)
		{
			return false;
		}
		for (int32 Index = 5; Index < 8; ++Index)
		{
			if (Args[Index].IsEmpty() || Args[Index].Len() > 7)
			{
				return false;
			}
			for (const TCHAR Letter : Args[Index])
			{
				if (!FChar::IsDigit(Letter))
				{
					return false;
				}
			}
		}
		OutCharacters = FCString::Atoi(*Args[5]);
		OutBytes = FCString::Atoi(*Args[6]);
		OutCode = static_cast<uint32>(FCString::Atoi(*Args[7]));
		return OutCharacters > 0 && OutCode > 0 && OutCode <= 0x10FFFF && (OutCode < 0xD800 || OutCode > 0xDFFF);
	}

#if !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD // piece L: no test words in a public build
	/** The text's characters (a pair of halves counts as one) and whether every one is Code. */
	int32 CountCharacters(const FString& Text, uint32 Code, bool& bAllCode)
	{
		int32 Count = 0;
		bAllCode = true;
		for (int32 Index = 0; Index < Text.Len(); ++Index)
		{
			uint32 Character = static_cast<uint32>(Text[Index]);
			if (Character >= 0xD800 && Character <= 0xDBFF && Index + 1 < Text.Len()
				&& static_cast<uint32>(Text[Index + 1]) >= 0xDC00 && static_cast<uint32>(Text[Index + 1]) <= 0xDFFF)
			{
				Character = 0x10000 + ((Character - 0xD800) << 10) + (static_cast<uint32>(Text[Index + 1]) - 0xDC00);
				++Index;
			}
			bAllCode &= Character == Code;
			++Count;
		}
		return Count;
	}

	void CommandSeen(const TArray<FString>& Args, UWorld* World)
	{
		const UBSChatSubsystem* Chat = UBSChatSubsystem::Get(World);
		// (The words, *, or text: are never left out: an empty text would match nothing and pass a count of 0.)
		EBSChatChannel Channel = EBSChatChannel::Say;
		const bool bChannel = Args.Num() >= 5 && ChannelOfWord(Args[2], Channel);
		FString CountWord = Args.Num() >= 2 ? Args[1] : FString();
		const bool bCleanOnly = CountWord.RemoveFromEnd(TEXT("_clean"));
		bool bCount = !CountWord.IsEmpty() && CountWord.Len() <= 6;
		for (const TCHAR Letter : CountWord)
		{
			bCount &= FChar::IsDigit(Letter);
		}
		if (!FBSNetTools::TestsAllowed() || !FBSNet::IsJoinedClient(World) || !Chat || !bChannel || !bCount)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSNetChatSeen: want <tag> <count, a whole number from 0, or with _clean> <say|zone|whisper|party|guild|emote> <speaker> <words ... | * | text: t:/tn:/tc: parts ... | size: <characters> <bytes> <code>>, on a client joined to a server started for tests"));
			return;
		}
		const FString& Tag = Args[0];
		const int32 Want = FCString::Atoi(*CountWord);
		// (At least so many where the line loses packets on purpose; exactly so many everywhere else.)
		const bool bAtLeast = bCleanOnly && Want > 0 && !FBSNetTools::IsLineClean();
		// A speaker of two words is written with an underscore (the console cuts at a space).
		const FString Speaker = Args[3].Replace(TEXT("_"), TEXT(" "));
		const bool bParts = Args[4] == TEXT("text:");
		const bool bSize = Args[4] == TEXT("size:");
		int32 SizeCharacters = 0;
		int32 SizeBytes = 0;
		uint32 SizeCode = 0;
		if (bSize && !ReadSize(Args, SizeCharacters, SizeBytes, SizeCode))
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSNetChatSeen %s: want size: <characters> <bytes> <code>, whole numbers, the code a character's"), *Args[0]);
			return;
		}
		FString Words;
		if (bSize)
		{
			Words = FString::Printf(TEXT("size %d %d %u"), SizeCharacters, SizeBytes, SizeCode);
		}
		else if (bParts)
		{
			for (int32 Index = 5; Index < Args.Num(); ++Index)
			{
				if (!FBSNetTools::AddTestText(Args[Index], Words))
				{
					UE_LOG(LogBrokenSky, Error, TEXT("BSNetChatSeen %s: '%s' is not a part of a text (t:, tn: or tc:)"), *Args[0], *Args[Index]);
					return;
				}
			}
		}
		else
		{
			TArray<FString> WordList;
			for (int32 Index = 4; Index < Args.Num(); ++Index)
			{
				WordList.Add(Args[Index]);
			}
			Words = FString::Join(WordList, TEXT(" "));
		}
		const bool bAny = !bParts && !bSize && Words == TEXT("*");
		if (Words.IsEmpty())
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSNetChatSeen %s: no words to look for"), *Args[0]);
			return;
		}
		const FString Here = FBSNetTools::Side(World);
		// (The last word is the value the run's reading holds to this check: count=N, or count_clean=N.)
		// (Words as the script wrote them; a text made of parts by those parts.)
		TArray<FString> Shown;
		for (int32 Index = 4; Index < Args.Num(); ++Index)
		{
			Shown.Add(Args[Index]);
		}
		const FString ShownWords = FString::Join(Shown, TEXT(" "));
		const FString What = FString::Printf(TEXT("chat %s from %s \"%s\" count%s=%d"), *Args[2], *Speaker,
			ShownWords.Len() <= 60 ? *ShownWords : *FString::Printf(TEXT("%s... (%d characters)"), *ShownWords.Left(40), Words.Len()),
			bCleanOnly ? TEXT("_clean") : TEXT(""), Want);
		const double Until = FPlatformTime::Seconds() + (Want > 0 ? SeenWaitMost : 0.0);
		const TWeakObjectPtr<UWorld> InWorld(World);
		TSharedRef<int32> LastIs = MakeShared<int32>(-1);
		TSharedRef<double> SameSince = MakeShared<double>(FPlatformTime::Seconds());
		// Judged now, or each frame until it holds and has settled, or the time is up (true: still waiting).
		// The words to look for: as given, any, or a line of the size asked for.
		auto Matches = [Words, bAny, bSize, SizeCharacters, SizeBytes, SizeCode](const FString& Text) -> bool
		{
			if (bSize)
			{
				bool bAllCode = false;
				return CountCharacters(Text, SizeCode, bAllCode) == SizeCharacters && bAllCode
					&& FTCHARToUTF8(*Text).Length() == SizeBytes;
			}
			return bAny || Text.Equals(Words, ESearchCase::CaseSensitive);
		};
		auto Judge = [InWorld, Channel, Speaker, Matches, Want, bAtLeast, Tag, Here, What, Until, LastIs, SameSince]() -> bool
		{
			const UBSChatSubsystem* Seen = UBSChatSubsystem::Get(InWorld.Get());
			int32 Is = 0;
			int32 Typed = 0;
			if (Seen)
			{
				for (const FBSChatMessage& Line : Seen->GetHistory())
				{
					if (Line.Channel == Channel && Line.Sender.Name.Equals(Speaker, ESearchCase::CaseSensitive) && Matches(Line.Text))
					{
						++Is;
						Typed += Line.bTyped ? 1 : 0;
					}
				}
			}
			const double Now = FPlatformTime::Seconds();
			if (Is != *LastIs)
			{
				*LastIs = Is;
				*SameSince = Now;
			}
			// Settled: the count has its number and has not changed for SeenSettle (a count of 0 is judged at once).
			const bool bSettled = Want == 0 || (Is >= Want && Now - *SameSince >= SeenSettle);
			if (Seen && Want > 0 && Now < Until && !bSettled)
			{
				return true;
			}
			if ((bAtLeast ? Is >= Want : Is == Want) && Typed == Is && bSettled)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSNetExpect %s %s %s: yes%s"), *Tag, *Here, *What,
					bAtLeast ? *FString::Printf(TEXT(" (at least, on this run's line: it is %d)"), Is) : TEXT(""));
			}
			else
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSNetExpect %s %s %s: NO (it is %d, %d of them from the server%s)"), *Tag, *Here, *What, Is, Typed,
					bSettled ? TEXT("") : TEXT("; still changing when the time was up"));
			}
			return false;
		};
		JudgeInTime(World, Judge, FString::Printf(TEXT("the chat's lines of the check %s"), *Tag));
	}

	FAutoConsoleCommandWithWorldAndArgs GBSNetChatSeen(TEXT("BSNetChatSeen"),
		TEXT("BSNetChatSeen <tag> <count>[_clean] <say|zone|whisper|party|guild|emote> <speaker> <words ... | * | text: t:/tn:/tc: parts | size: <characters> <bytes> <code>>: this client's chat holds so many lines of that channel from that player with these words, all from the server (tests)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandSeen));

	/** The test word BSNetBubbleSeen <tag> <hero|none> <words ...>: a bubble with exactly these words is up over that
	 *  hero (his identity's name, the one the line names), and only one; with none, no bubble with these words is up.
	 *  A hero's bubble is waited for, at most SeenWaitMost (the script is held meanwhile); none is judged at once. */
	void CommandBubble(const TArray<FString>& Args, UWorld* World)
	{
		if (!FBSNetTools::TestsAllowed() || !FBSNet::IsJoinedClient(World) || Args.Num() < 3 || Args[1].IsEmpty())
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSNetBubbleSeen: want <tag> <hero|none> <words ...>, on a client joined to a server started for tests"));
			return;
		}
		const FString Tag = Args[0];
		const FString Over = Args[1].Replace(TEXT("_"), TEXT(" "));
		const bool bNone = Over == TEXT("none");
		TArray<FString> WordList;
		for (int32 Index = 2; Index < Args.Num(); ++Index)
		{
			WordList.Add(Args[Index]);
		}
		const FString Words = FString::Join(WordList, TEXT(" "));
		const FString Here = FBSNetTools::Side(World);
		// (The last word is the value the run's reading holds to this check: over=<hero> or over=none.)
		const FString What = FString::Printf(TEXT("bubble \"%s\" over=%s"), *Words, *Args[1]);
		const double Until = FPlatformTime::Seconds() + (bNone ? 0.0 : SeenWaitMost);
		const TWeakObjectPtr<UWorld> InWorld(World);
		auto Judge = [InWorld, Tag, Here, What, Words, Over, bNone, Until]() -> bool
		{
			const UBSUISubsystem* Interface = UBSUISubsystem::Get(InWorld.Get());
			int32 Up = 0;
			TArray<FString> Whose;
			if (Interface)
			{
				for (const FBSUIBubble& Bubble : Interface->GetModel().Bubbles)
				{
					if (Bubble.Text.Equals(Words, ESearchCase::CaseSensitive))
					{
						++Up;
						const IBSNameplateUnit* Plate = Cast<IBSNameplateUnit>(Bubble.Speaker.Get());
						const FBSHeroIdentity* Who = Plate ? Plate->GetHeroIdentity() : nullptr;
						Whose.Add(Who ? Who->Name : TEXT("(no hero)"));
					}
				}
			}
			if (Interface && !bNone && Up == 0 && FPlatformTime::Seconds() < Until)
			{
				return true;
			}
			const bool bYes = Interface && (bNone ? Up == 0 : Up == 1 && Whose[0].Equals(Over, ESearchCase::CaseSensitive));
			if (bYes)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSNetExpect %s %s %s: yes"), *Tag, *Here, *What);
			}
			else
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSNetExpect %s %s %s: NO (it is %s)"), *Tag, *Here, *What,
					!Interface ? TEXT("no interface on this machine") : Up == 0 ? TEXT("no such bubble")
					: *FString::Printf(TEXT("%d such bubble(s), over %s"), Up, *FString::Join(Whose, TEXT(", "))));
			}
			return false;
		};
		JudgeInTime(World, Judge, FString::Printf(TEXT("the bubble of the check %s"), *Tag));
	}

	FAutoConsoleCommandWithWorldAndArgs GBSNetBubbleSeen(TEXT("BSNetBubbleSeen"),
		TEXT("BSNetBubbleSeen <tag> <hero|none> <words ...>: a chat bubble with these words is up over that hero, and only one; none: no such bubble (tests)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandBubble));
#endif
}

FString FBSNetChat::CleanWords(const FString& Sent, int32& OutTakenOut)
{
	using namespace BSNetChatLocal;   // (in the function only: a unity build joins this file to others)
	OutTakenOut = 0;
	FString Words;
	Words.Reserve(Sent.Len());
	ForEachCharacter(Sent, [&](uint32 Code, int32 At, int32 Units)
	{
		if (Code != 0xFFFFFFFFu && (Units == 2 || !IsBarred(Sent[At])))
		{
			Words.AppendChars(&Sent[At], Units);
			return;
		}
		// A barred character, or half of a pair on its own (no character at all).
		++OutTakenOut;
		if (IsBreak(Code))
		{
			Words.AppendChar(TEXT(' '));
		}
	});
	Words.TrimStartAndEndInline();
	return Words;
}

void FBSNetChat::TellOfEnd(APlayerController* Player, int32 Seconds)
{
	FBSNetRequests::Notify(Player, BSNetChatLocal::NoticeEnd, FBSNetArgs().AddInt(Seconds));
}

bool FBSNetChat::HasSeenCharacter(const FString& Words)
{
	using namespace BSNetChatLocal;
	bool bSeen = false;
	ForEachCharacter(Words, [&bSeen](uint32 Code, int32, int32)
	{
		bSeen |= Code != 0xFFFFFFFFu && !IsBlankOrUnseen(Code);
	});
	return bSeen;
}

bool FBSNetChat::SendLine(UWorld* World, EBSChatChannel Channel, const FString& Text, const FString& Recipient)
{
	using namespace BSNetChatLocal;
	const int32 Number = static_cast<int32>(Channel);
	if (!IsSpoken(Number) || IsEmote(Number) || !FBSNet::IsJoinedClient(World))
	{
		return false;
	}
	if (!FBSNetRequests::CanSend(World))
	{
		// Joined, but this player's controller is not here yet: the line goes nowhere, and he is told so.
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetChat: a line of %d characters not sent (no controller of this player yet)"), Text.Len());
		if (UBSUISubsystem* Interface = UBSUISubsystem::Get(World))
		{
			Interface->ShowError(RefusalText(ERefusal::NoHero));
		}
		return true;
	}
	if (IsWhisper(Number))
	{
		// The recipient's name, then the words, in one text; the second number is the name's length. (A name the server
		// does not know, or none, is its refusal to tell.)
		// (Never cut: a name cut short could be another hero's. The server refuses a name longer than a name may be.)
		const FString Name = Recipient.TrimStartAndEnd();
		FBSNetRequests::Send(World, KindSay, FBSNetArgs().AddInt(Number).AddInt(Name.Len()).SetText(Name + Text));
		return true;
	}
	FBSNetRequests::Send(World, KindSay, FBSNetArgs().AddInt(Number).SetText(Text));
	return true;
}

bool FBSNetChat::SendEmote(UWorld* World, bool bCommand, const FString& WordsOrCommand, const AActor* Target, const FString& TargetName)
{
	using namespace BSNetChatLocal;
	if (!FBSNet::IsJoinedClient(World))
	{
		return false;
	}
	if (!FBSNetRequests::CanSend(World))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetChat: an emote not sent (no controller of this player yet)"));
		if (UBSUISubsystem* Interface = UBSUISubsystem::Get(World))
		{
			Interface->ShowError(RefusalText(ERefusal::NoHero));
		}
		return true;
	}
	FBSNetArgs Args;
	Args.AddInt(static_cast<int32>(EBSChatChannel::Emote)).AddInt(bCommand ? 1 : 0).SetText(WordsOrCommand);
	if (bCommand && Target && !TargetName.IsEmpty())
	{
		// (A refused one's number is never sent back: the oldest kept falls out.)
		LastEmoteNumber = LastEmoteNumber < MAX_int32 ? LastEmoteNumber + 1 : 1;
		if (AimedEmotes.Num() >= MostAimedEmotes)
		{
			AimedEmotes.RemoveAt(0);
		}
		AimedEmotes.Add({LastEmoteNumber, TargetName});
		Args.AddInt(LastEmoteNumber);
		// (Only one who is the server's own goes to it: a person of the world, whom this client stands here by itself, is
		// nobody there.)
		if (Target->GetLocalRole() != ROLE_Authority)
		{
			Args.AddActor(const_cast<AActor*>(Target));
		}
	}
	else
	{
		Args.AddInt(0);
	}
	FBSNetRequests::Send(World, KindSay, Args);
	return true;
}

void FBSNetChat::RegisterOnce()
{
	using namespace BSNetChatLocal;
	static bool bDone = false;
	if (bDone)
	{
		return;
	}
	bDone = true;
	FBSNetCrowdChat::RegisterOnce();

	FBSNetRequests::MayCountForHero({TEXT("chat.taken"), TEXT("chat.refused_no_hero"), TEXT("chat.refused_form"),
		TEXT("chat.refused_channel"), TEXT("chat.refused_empty"), TEXT("chat.refused_long"), TEXT("chat.refused_fast"),
		TEXT("chat.lines_cleaned"), TEXT("chat.refused_no_such_name"), TEXT("chat.refused_whisper_self"),
		TEXT("chat.refused_no_party"), TEXT("chat.refused_no_guild")});
	FBSNetRequests::MayCount({TEXT("chat.say_heard"), TEXT("chat.zone_heard"), TEXT("chat.say_lines"), TEXT("chat.zone_lines"),
		TEXT("chat.whisper_heard"), TEXT("chat.party_heard"), TEXT("chat.guild_heard"), TEXT("chat.emote_heard"),
		TEXT("chat.whisper_lines"), TEXT("chat.party_lines"), TEXT("chat.guild_lines"), TEXT("chat.emote_lines"),
		TEXT("chat.over_limit"), TEXT("chat.over_limit_told")});
	// The list of emotes is read as the server starts, so that no player's first emote waits for the file.
	if (IsRunningDedicatedServer())
	{
		EmoteWords();
	}

	// ---------------------------------------------------------------- the server

	FBSNetRequests::Handle(KindSay, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		// From is the controller whose connection sent the request (the engine takes a server call only from the
		// connection that owns it), and Hero the pawn the server itself has that controller playing.
		UWorld* World = From ? From->GetWorld() : nullptr;
		const IBSNameplateUnit* Plated = Cast<IBSNameplateUnit>(Hero);
		const FBSHeroIdentity* Who = Plated ? Plated->GetHeroIdentity() : nullptr;
		if (!World || !Hero || !Who || Who->Name.IsEmpty())
		{
			Refuse(From, Hero, ERefusal::NoHero);
			return;
		}
		// An administrator muted him (wave 1b): the server refuses every line until he is let speak again.
		const UBSCombatComponent* ChatUnit = UBSCombatSubsystem::GetCombatOf(Hero);
		if (ChatUnit && ChatUnit->IsAdminMuted())
		{
			Refuse(From, Hero, ERefusal::Muted);
			return;
		}
		// Exactly what a client of this game sends: the channel first, then for each channel its own form. Say, Zone,
		// Party and Guild: the channel and the text. Whisper: the channel, the recipient's name's length, and the name
		// with the words in the text. Emote: the channel, its kind (0: words, 1: an emote of the list, by its command
		// word in the text, with at most the one unit he aims at) and his client's own number for it (0 for words and for
		// an emote aimed at nobody, so a unit never comes with 0).
		if (Args.Ints.Num() < 1)
		{
			Refuse(From, Hero, ERefusal::Form);
			return;
		}
		const int32 Channel = Args.Ints[0];
		if (!IsSpoken(Channel))
		{
			Refuse(From, Hero, ERefusal::Channel);
			return;
		}
		const int32 NumbersWanted = IsEmote(Channel) ? 3 : IsWhisper(Channel) ? 2 : 1;
		const int32 EmoteKind = IsEmote(Channel) ? Args.Int(1, 0) : 0;
		const bool bEmoteOfList = IsEmote(Channel) && EmoteKind == 1;
		if (Args.Ints.Num() != NumbersWanted || Args.Names.Num() > 0 || Args.Floats.Num() > 0
			|| Args.Actors.Num() > (bEmoteOfList ? 1 : 0) || (IsEmote(Channel) && EmoteKind != 0 && EmoteKind != 1)
			|| (IsEmote(Channel) && (bEmoteOfList ? Args.Ints[2] < Args.Actors.Num() : Args.Ints[2] != 0)))
		{
			Refuse(From, Hero, ERefusal::Form);
			return;
		}
		// The whisper's recipient (as he wrote it; spaces alone are no name) and the words.
		FString Recipient;
		FString Sent = Args.Text;
		if (IsWhisper(Channel))
		{
			const int32 NameLength = Args.Ints[1];
			if (NameLength < 1 || NameLength > MostNameLength || NameLength >= Args.Text.Len())
			{
				Refuse(From, Hero, ERefusal::Form);
				return;
			}
			Recipient = Args.Text.Left(NameLength).TrimStartAndEnd();
			Sent = Args.Text.Mid(NameLength);
			if (Recipient.IsEmpty())
			{
				Refuse(From, Hero, ERefusal::Form);
				return;
			}
		}
		if (CharacterCount(Sent) > MostCharacters())
		{
			Refuse(From, Hero, ERefusal::Long);
			return;
		}
		int32 TakenOut = 0;
		FString Words;
		if (bEmoteOfList)
		{
			// The command word as it is: the hearers' clients look it up in their own list.
			if (!IsEmoteWord(Sent))
			{
				Refuse(From, Hero, ERefusal::Form);
				return;
			}
			Words = Sent;
		}
		else
		{
			Words = FBSNetChat::CleanWords(Sent, TakenOut);
			if (!FBSNetChat::HasSeenCharacter(Words))
			{
				Refuse(From, Hero, ERefusal::Empty);
				return;
			}
		}

		// Each of the four refusals before the credit, so that a line nobody may hear costs him nothing; then the credit;
		// then who hears it, by the server's own players, heroes, party and guild (a line refused for speed costs the
		// server no look over the players).
		const FVector Where = Hero->GetActorLocation();
		APlayerController* WhisperTo = nullptr;
		bool bToCrowd = false;   // a whisper to an AI player: he hears it, and no player does
		FString Second;   // a whisper's recipient: his hero's own name, as the server has it
		const AActor* Target = nullptr;
		if (IsWhisper(Channel))
		{
			// The hero of exactly that name wins; else the one hero of that name with capitals ignored (names are unique
			// so on a realm); none, or two that differ only in capitals, is no such name.
			int32 Loose = 0;
			APlayerController* LooseTo = nullptr;
			FString LooseName;
			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* To = It->Get();
				const IBSNameplateUnit* TheirPlate = To && !To->IsLocalController() ? Cast<IBSNameplateUnit>(To->GetPawn()) : nullptr;
				const FBSHeroIdentity* TheirWho = TheirPlate ? TheirPlate->GetHeroIdentity() : nullptr;
				if (!TheirWho || TheirWho->Name.IsEmpty() || !TheirWho->Name.Equals(Recipient, ESearchCase::IgnoreCase))
				{
					continue;
				}
				if (TheirWho->Name.Equals(Recipient, ESearchCase::CaseSensitive))
				{
					WhisperTo = To;
					Second = TheirWho->Name;
					break;
				}
				++Loose;
				LooseTo = To;
				LooseName = TheirWho->Name;
			}
			if (!WhisperTo && Loose == 1)
			{
				WhisperTo = LooseTo;
				Second = LooseName;
			}
			if (!WhisperTo && Loose == 0)
			{
				// No player has that name; one of the server's crowd may (piece S).
				const IBSCrowdEars* Crowd = FBSNetCrowdChat::EarsOf(World);
				Second = Crowd ? Crowd->NameInCrowd(Recipient) : FString();
				bToCrowd = !Second.IsEmpty();
			}
			if (!WhisperTo && !bToCrowd)
			{
				Refuse(From, Hero, ERefusal::NoSuchName, Recipient);
				return;
			}
			if (WhisperTo == From)
			{
				Refuse(From, Hero, ERefusal::WhisperSelf);
				return;
			}
		}
		TArray<AActor*> Mates;
		if (IsParty(Channel))
		{
			FBSPartyQuestion::MembersNear(World, From, Where, TNumericLimits<float>::Max(), Mates);
			if (!Mates.Contains(Hero))
			{
				Refuse(From, Hero, ERefusal::NoParty);
				return;
			}
		}
		if (IsGuild(Channel) && Who->Guild.IsEmpty())
		{
			Refuse(From, Hero, ERefusal::NoGuild);
			return;
		}
		// A Say's or an Emote's reach must be a real number: a place that is not a number (NaN) is near nobody (a
		// comparison with NaN is false either way, so the test is "within", never "not beyond").
		const double Reach = static_cast<double>(UBSChatSettings::Get()->SayRadius);
		const bool bReach = FMath::IsFinite(Reach) && Reach >= 0.0;
		auto IsNear = [&Where, Reach, bReach](const AActor* Other)
		{
			const double Apart = Other ? FVector::DistSquared(Other->GetActorLocation(), Where) : -1.0;
			return bReach && Apart >= 0.0 && Apart <= FMath::Square(Reach);
		};
		// An emote of the list aimed at another hero within the emote's own reach (as near as a hearer must be): he alone
		// is told that it is at him. Aimed at anyone else, it is a plain emote to all but him who made it.
		if (bEmoteOfList && Args.Actor(0) != Hero && IsNear(Args.Actor(0)))
		{
			Target = Args.Actor(0);
		}

		// The line sent on carries his name, a whisper's other name and the words in one text: it must fit what a notice
		// carries.
		const FString Carried = Who->Name + Second + Words;
		if (FTCHARToUTF8(*Carried).Length() > FBSNetArgs::MostTextBytes)
		{
			Refuse(From, Hero, ERefusal::Long);
			return;
		}
		// Last, so that a line refused for its text or its hearers costs him nothing of his chat's credit.
		UBSNetPlayerComponent* Part = From->FindComponentByClass<UBSNetPlayerComponent>();
		if (!Part || !Part->TakeChatLine())
		{
			Refuse(From, Hero, ERefusal::Fast);
			return;
		}

		TArray<APlayerController*> Hearers;
		if (IsWhisper(Channel))
		{
			Hearers = {From};
			if (!bToCrowd)
			{
				Hearers.Insert(WhisperTo, 0);
			}
		}
		else
		{
			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* To = It->Get();
				if (!To || To->IsLocalController())
				{
					continue;
				}
				const APawn* Theirs = To->GetPawn();
				const IBSNameplateUnit* TheirPlate = Cast<IBSNameplateUnit>(Theirs);
				const FBSHeroIdentity* TheirWho = TheirPlate ? TheirPlate->GetHeroIdentity() : nullptr;
				// Party: a hero of his party. Guild: a hero of his guild by the server's identity. Say and Emote: a hero
				// near him (a player with no hero, still joining, hears none). Zone: every player.
				const bool bHears = IsParty(Channel) ? Theirs && Mates.Contains(Theirs)
					: IsGuild(Channel) ? TheirWho && TheirWho->Guild.Equals(Who->Guild, ESearchCase::CaseSensitive)
					: IsZone(Channel) ? true
					: TheirWho && IsNear(Theirs);
				if (bHears)
				{
					Hearers.Add(To);
				}
			}
		}

		// (The server's own count of lines, for its log only: sent to the players, its gaps would tell them how much is
		// said where they do not hear it.)
		static uint32 LineNumber = 0;
		const uint32 Number = ++LineNumber;
		FBSNetArgs Line;
		// The channel, the name's length, his level, and a number set for each hearer below: 1 in the line that goes
		// back to its speaker (a Zone line names no hero, so his client could not tell his own line without it).
		Line.AddInt(Channel).AddInt(Who->Name.Len()).AddInt(Who->Level).AddInt(0);
		if (IsWhisper(Channel))
		{
			// The recipient's name's length (his hero's own name, as the server has it).
			Line.AddInt(Second.Len());
		}
		else if (IsEmote(Channel))
		{
			// The kind, and two numbers set for each hearer below: 1 for the one aimed at, and his own client's number for
			// the emote in the line that goes back to him who made it.
			Line.AddInt(EmoteKind).AddInt(0).AddInt(0);
		}
		Line.AddName(Who->RaceId).AddName(Who->ClassId);
		if (IsSay(Channel))
		{
			// Only a Say line says where he stands and names his hero (its hearers are near him anyway); no other line
			// tells anyone where he is.
			Line.AddFloat(Where.X).AddFloat(Where.Y).AddFloat(Where.Z);
			Line.AddActor(Hero);
		}
		Line.SetText(Carried);

		for (APlayerController* To : Hearers)
		{
			Line.Ints[3] = To == From ? 1 : 0;
			if (IsEmote(Channel))
			{
				// The one aimed at is told "at you"; he who aimed has his number back, by which his client names whom
				// ("You wave at Corin."); the others are told nothing of whom ("Saelis waves.").
				Line.Ints[5] = Target && To->GetPawn() == Target ? 1 : 0;
				Line.Ints[6] = To == From ? Args.Ints[2] : 0;
			}
			FBSNetRequests::Notify(To, NoticeLine, Line);
		}
		const int32 Heard = Hearers.Num();
		FBSNetRequests::CountFor(TEXT("chat.taken"), Hero);
		FBSNetRequests::Count(*FString::Printf(TEXT("chat.%s_heard"), ChannelWord(Channel)), Heard);
		// (The lines sent on, one each: a snapshot's count line holds the Zone lines, to be the same on every client.)
		FBSNetRequests::Count(*FString::Printf(TEXT("chat.%s_lines"), ChannelWord(Channel)));
		if (TakenOut > 0)
		{
			FBSNetRequests::CountFor(TEXT("chat.lines_cleaned"), Hero);
		}
		// What is said or done to an AI player goes on to the crowd, after the line is out: his answer comes behind it.
		if (IBSCrowdEars* Crowd = (bToCrowd || bEmoteOfList) ? FBSNetCrowdChat::EarsOf(World) : nullptr)
		{
			if (bToCrowd)
			{
				FBSNetRequests::Count(TEXT("chat.crowd_whispered_to"));
				Crowd->HearWhisper(*From, Second);
			}
			else
			{
				Crowd->SeeEmote(*Hero, FName(*Words), Target);
			}
		}
		// What a player said is written to the server's log only in a game started for tests.
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetChat: line %u, %s in %s, %d characters (%d taken out), to %d player(s)%s%s"), Number, *Who->Name,
			ChannelWord(Channel), CharacterCount(Words), TakenOut, Heard, FBSNetTools::TestsAllowed() ? TEXT(": ") : TEXT(""),
			FBSNetTools::TestsAllowed() ? *Words : TEXT(""));
	});

	// A line the requests' own limit dropped is not played. He is told, at most once a second: a flood must cost the
	// server next to nothing, and a player typing never comes near that limit.
	FBSNetRequests::HandleOverLimit(KindSay, [](APlayerController* From, APawn*, const FBSNetArgs&)
	{
		FBSNetRequests::Count(TEXT("chat.over_limit"));
		UBSNetPlayerComponent* Part = From ? From->FindComponentByClass<UBSNetPlayerComponent>() : nullptr;
		if (Part && Part->TakeChatOverNotice())
		{
			FBSNetRequests::Count(TEXT("chat.over_limit_told"));
			FBSNetRequests::Notify(From, NoticeRefused, FBSNetArgs().AddInt(static_cast<int32>(ERefusal::OverLimit)));
		}
	});

	// ---------------------------------------------------------------- every client

	FBSNetRequests::HandleNotice(NoticeLine, [](UWorld* World, const FBSNetArgs& Args)
	{
		UBSChatSubsystem* Chat = UBSChatSubsystem::Get(World);
		const int32 Channel = Args.Int(0, -1);
		const int32 NameLength = Args.Int(1, -1);
		// Exactly the form the server sends (four numbers, a whisper's fifth, an emote's fifth to seventh; the race and
		// the class; a Say's place and hero, nothing of the kind in any other line): anything else is not read, also a
		// line of another version of the notice.
		const int32 NumbersWanted = IsWhisper(Channel) ? 5 : IsEmote(Channel) ? 7 : 4;
		const int32 SecondLength = IsWhisper(Channel) ? Args.Int(4, -1) : 0;
		const int32 EmoteKind = IsEmote(Channel) ? Args.Int(4, -1) : 0;
		// (The lengths one by one, never added before each is known to be small: a sum of two large ones could wrap.)
		const bool bLengths = NameLength >= 1 && NameLength < Args.Text.Len() && SecondLength >= 0 && SecondLength <= MostNameLength
			&& SecondLength < Args.Text.Len() - NameLength;
		const bool bForm = Args.Ints.Num() == NumbersWanted && (Args.Int(3) == 0 || Args.Int(3) == 1) && Args.Names.Num() == 2
			&& (IsSay(Channel) ? Args.Floats.Num() == 3 && Args.Actors.Num() == 1 : Args.Floats.Num() == 0 && Args.Actors.Num() == 0)
			&& (!IsWhisper(Channel) || SecondLength >= 1)
			&& (!IsEmote(Channel) || ((EmoteKind == 0 || EmoteKind == 1) && (Args.Int(5) == 0 || Args.Int(5) == 1)
				&& (EmoteKind == 1 && Args.Int(3) == 1 ? Args.Int(6) >= 0 : Args.Int(6) == 0)));
		if (!Chat || !IsSpoken(Channel) || !bForm || !bLengths)
		{
			FBSNetRequests::Count(TEXT("heard.chat.bad_line"));
			UE_LOG(LogBrokenSky, Warning, TEXT("BSNetChat: a line from the server that cannot be read: %s"), *Args.Describe());
			return;
		}
		FBSChatMessage Line;
		Line.Channel = static_cast<EBSChatChannel>(Channel);
		Line.Sender.Name = Args.Text.Left(NameLength);
		Line.Sender.Level = Args.Int(2, 1);
		Line.Sender.RaceId = Args.Name(0);
		Line.Sender.ClassId = Args.Name(1);
		const FString Second = Args.Text.Mid(NameLength, SecondLength);
		Line.Text = Args.Text.Mid(NameLength + SecondLength);
		// His own line comes back to him as to everyone, and the server marks it so (the fourth number): a Zone line
		// names no hero.
		const bool bOwn = Args.Int(3) == 1;
		if (IsWhisper(Channel))
		{
			// The other side: whom he whispered to, on his own line; the hearer's own name on the line he hears.
			Line.Recipient = Second;
		}
		else if (IsEmote(Channel))
		{
			// An emote is a whole sentence: his name and his words, or an emote of the list told in this client's words (in
			// his own line with whom he aimed at, by the number he sent it with).
			const FAimedEmote* Aimed = bOwn && Args.Int(6) > 0 ? AimedEmotes.FindByPredicate([&Args](const FAimedEmote& Each) { return Each.Number == Args.Int(6); }) : nullptr;
			const UBSUISubsystem* Interface = UBSUISubsystem::Get(World);
			Line.Text = EmoteKind == 0 ? Line.Sender.Name + TEXT(" ") + Line.Text
				: Interface ? Interface->EmoteLineFor(Line.Text, bOwn, Args.Int(5) == 1, Line.Sender.Name, Aimed ? Aimed->Name : FString()) : FString();
			if (Line.Text.IsEmpty())
			{
				FBSNetRequests::Count(TEXT("heard.chat.bad_line"));
				UE_LOG(LogBrokenSky, Warning, TEXT("BSNetChat: an emote this client does not know: %s"), *Args.Describe());
				return;
			}
		}
		Line.bHasLocation = Args.Floats.Num() >= 3;
		Line.Location = Line.bHasLocation ? FVector(Args.Float(0), Args.Float(1), Args.Float(2)) : FVector::ZeroVector;
		Line.bTyped = true;
		Line.Speaker = Args.Actor(0);
		// A Say's hero must be the speaker's own (his identity's name is the line's): a bubble over another hero would
		// put the words in the wrong mouth, so such a hero is not kept and the line rises over nobody.
		const IBSNameplateUnit* SpeakerPlate = Cast<IBSNameplateUnit>(Line.Speaker.Get());
		const FBSHeroIdentity* SpeakerWho = SpeakerPlate ? SpeakerPlate->GetHeroIdentity() : nullptr;
		const bool bHeroHere = Line.Speaker.IsValid();
		const bool bHeroRight = bHeroHere && SpeakerWho && SpeakerWho->Name.Equals(Line.Sender.Name, ESearchCase::CaseSensitive);
		if (bHeroHere && !bHeroRight)
		{
			Line.Speaker = nullptr;
		}
		Line.Sender.bIsPlayer = bOwn;
		Chat->Post(Line);

		const TCHAR* Word = ChannelWord(Channel);
		FBSNetRequests::Count(*FString::Printf(TEXT("heard.chat.%s"), Word));
		if (bOwn)
		{
			FBSNetRequests::Count(TEXT("heard.chat.own"));
		}
		if (IsSay(Channel) && !bHeroHere)
		{
			FBSNetRequests::Count(TEXT("heard.chat.speaker_not_here"));
		}
		if (IsSay(Channel) && bHeroHere && !bHeroRight)
		{
			FBSNetRequests::Count(TEXT("heard.chat.say_hero_wrong"));
		}
		// A count for each speaker's name only in a game started for tests: a player meets countless names. There too:
		// a Say whose hero is the speaker's (the bubble rises over him), and the mark of his own line must fall on his
		// own name (names are unique in a test); a client that does not know its own hero yet, or knows it with no
		// name, is counted too, so that a check of the mark cannot pass for want of it.
		if (FBSNetTools::TestsAllowed())
		{
			if (IsSay(Channel) && bHeroRight)
			{
				FBSNetRequests::Count(TEXT("heard.chat.say_hero_right"));
			}
			const APlayerController* Mine = World ? World->GetFirstPlayerController() : nullptr;
			const IBSNameplateUnit* MyPlate = Mine ? Cast<IBSNameplateUnit>(Mine->GetPawn()) : nullptr;
			const FBSHeroIdentity* MyWho = MyPlate ? MyPlate->GetHeroIdentity() : nullptr;
			if (!MyWho || MyWho->Name.IsEmpty())
			{
				FBSNetRequests::Count(TEXT("heard.chat.own_unknown"));
			}
			else if (bOwn != MyWho->Name.Equals(Line.Sender.Name, ESearchCase::CaseSensitive))
			{
				FBSNetRequests::Count(TEXT("heard.chat.own_wrong"));
			}
			FBSNetRequests::Count(*FString::Printf(TEXT("heard.chat.%s_from_%s"), Word, *Line.Sender.Name.Replace(TEXT(" "), TEXT("_"))));
		}
	});

	FBSNetRequests::HandleNotice(TEXT("chat.realm_notice"), [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSUISubsystem* UI = UBSUISubsystem::Get(World); UI && !Args.Text.IsEmpty() && Args.Text.Len() <= 120)
		{
			const FString Line = TEXT("[Realm] ") + Args.Text;
			UI->AddChatLine(Line, TEXT("chat.system"), false);
			UI->ShowError(Line);
			UE_LOG(LogBrokenSky, Display, TEXT("RealmNotice received chars=%d"), Args.Text.Len());
		}
	});

	FBSNetRequests::HandleNotice(NoticeEnd, [](UWorld* World, const FBSNetArgs& Args)
	{
		const int32 Seconds = Args.Int(0, 0);
		UBSUISubsystem* Interface = UBSUISubsystem::Get(World);
		if (Seconds <= 0 || !Interface)
		{
			return;
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetChat: the server closes in %d s, it says"), Seconds);
		const FString Words = BSFMT("The server closes in {Time}. Your hero will be saved.", FBSArg::Plain(TEXT("Time"), FString::Printf(TEXT("%d:%02d"), Seconds / 60, Seconds % 60)));
		Interface->AddChatLine(Words, TEXT("chat.system"), false);
		if (Seconds <= 60)
		{
			Interface->ShowError(Words);   // (the last minute: over the action bar too)
		}
	});

	FBSNetRequests::HandleNotice(NoticeRefused, [](UWorld* World, const FBSNetArgs& Args)
	{
		// Exactly one known reason and nothing else, as the server sends it (a whisper to no such name with the name, of
		// a name's length at most); anything else is not shown.
		const int32 Reason = Args.Int(0, -1);
		const bool bNamed = Reason == static_cast<int32>(ERefusal::NoSuchName);
		if (Args.Ints.Num() != 1 || Reason < static_cast<int32>(ERefusal::NoHero) || Reason > static_cast<int32>(ERefusal::Muted)
			|| Args.Names.Num() > 0 || Args.Floats.Num() > 0 || Args.Actors.Num() > 0
			|| (bNamed ? Args.Text.Len() > MostNameLength : !Args.Text.IsEmpty()))
		{
			FBSNetRequests::Count(TEXT("heard.chat.bad_refusal"));
			UE_LOG(LogBrokenSky, Warning, TEXT("BSNetChat: a refusal from the server that cannot be read: %s"), *Args.Describe());
			return;
		}
		const ERefusal Why = static_cast<ERefusal>(Reason);
		FBSNetRequests::Count(*FString::Printf(TEXT("heard.chat.refused_%s"), RefusalWord(Why)));
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetChat: the server refused a line (%s)"), RefusalWord(Why));
		if (UBSUISubsystem* Interface = UBSUISubsystem::Get(World))
		{
			int32 TakenOut = 0;
			Interface->ShowError(RefusalText(Why, FBSNetChat::CleanWords(Args.Text, TakenOut)));
		}
	});
}

bool UBSNetPlayerComponent::TakeChatLine()
{
	const UBSNetSettings* Settings = UBSNetSettings::Get();
	const double Now = FPlatformTime::Seconds();
	const double Burst = static_cast<double>(FMath::Max(Settings->ChatBurstLines, 1));
	// (A settings file is not held to the editor's limits: a rate that is not a number, or below 0.05, is not used.)
	const double Rate = FMath::IsFinite(Settings->ChatLinesPerSecond) ? FMath::Max(static_cast<double>(Settings->ChatLinesPerSecond), 0.05) : 1.0;
	ChatCredit = ChatCredit < 0.0 ? Burst : FMath::Clamp(ChatCredit + FMath::Max(Now - ChatCreditAt, 0.0) * Rate, 0.0, Burst);
	ChatCreditAt = Now;
	if (ChatCredit < 1.0)
	{
		return false;
	}
	ChatCredit -= 1.0;
	return true;
}

bool UBSNetPlayerComponent::TakeChatOverNotice()
{
	const double Now = FPlatformTime::Seconds();
	if (Now - ChatOverToldAt < 1.0)
	{
		return false;
	}
	ChatOverToldAt = Now;
	return true;
}
