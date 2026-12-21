#pragma once

#include "CoreMinimal.h"
#include "Internationalization/Text.h"

/**
 * The game's texts in the player's language.
 *
 * The game writes its texts in English, in code and in its data files, as plain strings, and draws every one of
 * them through FBSUIPaint. Unreal's localization holds the other languages: the culture files under
 * Content/Localization/Game (a manifest of every text, an archive of translations for each language, compiled to
 * .locres by the engine's own commandlet; Tools/Loc does the gather, the check and the compile). A text's identity
 * there is the namespace "BS" and a key made from the English text itself, so the same words are one entry wherever
 * they are written, and a text in a data file needs no id of its own.
 *
 * Three ways a text reaches the player in his language:
 *
 *   BSLOC("Resume")                      a whole text, drawn as it is. The macro changes nothing in the code: it only
 *                                        marks the words for the gather. FBSUIPaint looks every string up when it
 *                                        measures and draws it, so the words change the moment the language does.
 *                                        Texts of the data files are found by the gather itself and need no mark.
 *
 *   BSFMT("{Name} is level {Level}",     a text put together from pieces: a pattern with named arguments, so that
 *         { TEXT("Name"), Who },         another language can order them its own way. The pattern is looked up,
 *         { TEXT("Level"), 7 })          then filled (FText::Format). A string argument is looked up too, so the
 *                                        name of an item or a place arrives in the player's language. Plural forms
 *                                        are Unreal's: "{Count} {Count}|plural(one=boar,other=boars)".
 *
 *   FBSText::Tr(Words)                   a whole text looked up now, for the few places where the result is joined to
 *                                        something else by hand.
 *
 * Never join translated words with "+" or FString::Printf: use BSFMT. Never translate what is compared, saved, sent
 * or logged: ids, keys of data, console commands, log lines stay as they are.
 *
 * New work: translation of new texts is paused, and a new text may be English only. A text
 * without a mark or without a translation is shown in English in every language. `python Tools/Loc/loc.py check`
 * lists what has no translation and reports only: it holds nobody up.
 */
struct BROKENSKY_API FBSArg
{
	const TCHAR* Name;
	FFormatArgumentValue Value;
	/** A string argument is looked up as a text of the game (a name from the data); FBSArg::Plain puts one in as it is. */
	FString Words;
	bool bWords = false;
	/** The words are somebody's name: looked up among the names of the game's own people only. */
	bool bName = false;

	FBSArg(const TCHAR* InName, const FString& InWords) : Name(InName), Words(InWords), bWords(true) {}
	FBSArg(const TCHAR* InName, const TCHAR* InWords) : Name(InName), Words(InWords), bWords(true) {}
	FBSArg(const TCHAR* InName, const FName& InWords) : Name(InName), Words(InWords.ToString()), bWords(true) {}
	FBSArg(const TCHAR* InName, const FText& InText) : Name(InName), Value(InText) {}
	/** A whole number, written as "%d" writes it (no grouping of digits, in every language). */
	FBSArg(const TCHAR* InName, int32 Number) : Name(InName), Value(FText::AsNumber(Number, &FNumberFormattingOptions::DefaultNoGrouping())) {}
	FBSArg(const TCHAR* InName, uint32 Number) : Name(InName), Value(FText::AsNumber(Number, &FNumberFormattingOptions::DefaultNoGrouping())) {}
	FBSArg(const TCHAR* InName, int64 Number) : Name(InName), Value(FText::AsNumber(Number, &FNumberFormattingOptions::DefaultNoGrouping())) {}
	/** A number with so many decimals, as "%.1f" writes it (the decimal sign is the language's own). */
	FBSArg(const TCHAR* InName, float Number, int32 Decimals) : Name(InName), Value(AsFixed(Number, Decimals)) {}
	FBSArg(const TCHAR* InName, double Number, int32 Decimals) : Name(InName), Value(AsFixed(Number, Decimals)) {}

	/** A number that chooses a plural form in the pattern: "{Count} {Count}|plural(one=boar,other=boars)". */
	static FBSArg Count(const TCHAR* InName, int32 Number)
	{
		FBSArg Arg(InName, FText::GetEmpty());
		Arg.Value = FFormatArgumentValue(Number);
		return Arg;
	}
	/**
	 * A name of somebody (an AI player, a villager, the player's own hero) or other words that are not a sentence of the
	 * game: looked up among the names of the game's own people only (FBSText::Name), as the name plates write them. A player's
	 * own name is never changed, also when it is a word of the game (a hero called Settings).
	 */
	static FBSArg Plain(const TCHAR* InName, const FString& InWords)
	{
		FBSArg Arg(InName, InWords);
		Arg.bName = true;
		return Arg;
	}
	/** Words a player typed (a chat line, a command, a name asked for): put in as they are, never looked up. */
	static FBSArg Typed(const TCHAR* InName, const FString& InWords)
	{
		return FBSArg(InName, FText::FromString(InWords));
	}

private:
	static FText AsFixed(double Number, int32 Decimals)
	{
		FNumberFormattingOptions Options;
		Options.UseGrouping = false;
		Options.MinimumFractionalDigits = Decimals;
		Options.MaximumFractionalDigits = Decimals;
		return FText::AsNumber(Number, &Options);
	}
};

class BROKENSKY_API FBSText
{
public:
	/** A whole text in the player's language; the text itself when there is no translation (and always in English). */
	static FString Tr(const FString& Source);

	/**
	 * The same for a word that means two things in English and needs two translations ("Back": a button, and the
	 * place of a cloak): the context names which. Written as BSLOCX("Back", "equipment slot") where it is looked up;
	 * a translation file names it "Back||equipment slot". In English it is the word itself.
	 */
	static FString TrContext(const FString& Source, const TCHAR* Context);

	/**
	 * Somebody's name in the player's language: an AI player's or a villager's name as the culture files write it; any
	 * other name (a player's own) as it is. Never a word of the interface: names have their own entries (context "name").
	 */
	static FString Name(const FString& Source);

	/**
	 * Words that must be drawn exactly as they are (what a player typed, a word of a line that is in the player's
	 * language already): the painter does not look them up. The mark is taken off where the words are drawn.
	 */
	static FString Raw(const FString& Words);

	/** The player's own hero's name: the painter never changes it, wherever it is drawn (a name plate, a frame). */
	static void Protect(const FString& Name);

	/** A pattern with named arguments, looked up and filled. */
	static FString Fmt(const TCHAR* Pattern, std::initializer_list<FBSArg> Args);

	/** The key a text has in the culture files: 32 hex digits made from the English text (Tools/Loc makes the same). */
	static FString KeyOf(const FString& Source);

	/** The languages the game ships, as culture names ("en" first), and each one's own name for itself. */
	static const TArray<FString>& Languages();
	static FString LanguageName(const FString& Culture);
	/** The machine's own language as one of Languages(): English when the game does not ship it (lang-002). */
	static FString LanguageOfSystem();
	/** The language now, as one of Languages(). */
	static FString GetLanguage();
	/** The full stop the code puts after a text it was given (an item's use line), by the text's own last character: the
	 *  ideographic one after Chinese or Japanese, "." after anything else (an English line shown untranslated too), none
	 *  when the text already ends in a stop, a question or an exclamation mark. */
	static FString FullStopAfter(const FString& Text);
	/** The words in capitals, for the display face: ASCII and the accented Latin letters the shipped languages use
	 *  (FString::ToUpper turns ASCII only; "Clairière" is "CLAIRIÈRE", not "CLAIRIèRE"). */
	static FString Upper(const FString& Words);
	/** Change it now, for everything drawn from the next frame on; bRemember: for the next start too (a player's choice in a menu). False when the engine could not change. */
	static bool SetLanguage(const FString& Culture, bool bRemember = true);
	/** The next language of the list after the one now (the menus' "Language" row steps through them). */
	static void NextLanguage();
	/** At the game's start: the remembered language is put on (for a new player the machine's, if the game ships it, else English; a test starts in English unless -BSLanguage=xx). */
	static void Startup();

	/** Counts up each time the language changes: what keeps a composed text compares it to know its text is stale. */
	static int32 Serial();

	/**
	 * For the check that nothing on the screen is left in English: with -BSTextLog every string that is drawn in
	 * another language without a translation is written once to Saved/Loc/untranslated.txt (digits made "0").
	 */
	static void NoteUntranslated(const FString& Source);
};

/** Marks a whole text for the gather; the code is unchanged (the text is looked up where it is drawn). */
#define BSLOC(Literal) TEXT(Literal)
/** A whole text with a context, looked up now (FBSText::TrContext); the gather reads both. */
#define BSLOCX(Literal, Context) FBSText::TrContext(TEXT(Literal), TEXT(Context))
/** A pattern with named arguments, looked up and filled: BSFMT("{Count} of {Total}", { TEXT("Count"), 3 }, { TEXT("Total"), 8 }). */
#define BSFMT(Literal, ...) FBSText::Fmt(TEXT(Literal), { __VA_ARGS__ })
