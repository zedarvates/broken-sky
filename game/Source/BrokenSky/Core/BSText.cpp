#include "BSText.h"

#include "BrokenSky.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/LocKeyFuncs.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/SecureHash.h"

namespace
{
	const TCHAR* TextNamespace = TEXT("BS");
	const TCHAR* ConfigSection = TEXT("BrokenSky.Language");
	const TCHAR* ConfigKey = TEXT("Culture");

	// The texts looked up so far in the language now. The loading screen is drawn by the engine's loading thread, so
	// the map has a lock. It is emptied when the language changes, and when it grows too large (texts with changing
	// numbers in them are never found and would fill it).
	FCriticalSection CacheLock;
	// (Keys are compared letter for letter: "Back" and "back" are two texts. A plain FString key is not.)
	TMap<FString, FString, FDefaultSetAllocator, FLocKeyMapFuncs<FString>> Cache;
	TSet<FString, FLocKeySetFuncs> Protected;
	// What marks words the painter must not look up (FBSText::Raw): a character no text holds.
	constexpr TCHAR RawMark = TEXT('\x1E');
	FString CacheCulture = TEXT("en");
	std::atomic<bool> bEnglish{ true };
	std::atomic<int32> LanguageSerial{ 0 };
	constexpr int32 CacheMost = 30000;

	bool bLogUntranslated = false;
	TSet<FString, FLocKeySetFuncs> Untranslated;
	constexpr int32 UntranslatedMost = 20000;

	bool HasLatinLetter(const FString& Words)
	{
		for (const TCHAR Character : Words)
		{
			if ((Character >= TEXT('a') && Character <= TEXT('z')) || (Character >= TEXT('A') && Character <= TEXT('Z')))
			{
				return true;
			}
		}
		return false;
	}
}

FString FBSText::KeyOf(const FString& Source)
{
	const FTCHARToUTF8 Utf8(*Source);
	return FMD5::HashBytes(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
}

FString FBSText::Tr(const FString& Source)
{
	if (Source.IsEmpty())
	{
		return Source;
	}
	if (Source[0] == RawMark)
	{
		return Source.RightChop(1);
	}
	if (bEnglish.load(std::memory_order_relaxed))
	{
		return Source;
	}
	int32 Generation = 0;
	{
		FScopeLock Lock(&CacheLock);
		if (const FString* Found = Cache.Find(Source))
		{
			return *Found;
		}
		if (Protected.Contains(Source))
		{
			return Source;
		}
		Generation = LanguageSerial.load(std::memory_order_relaxed);
	}
	FString Out = Source;
	bool bFound = false;
	// Words with no letter of the English alphabet are numbers, signs or already in the player's language.
	if (HasLatinLetter(Source))
	{
		FText Text;
		if (FText::FindTextInLiveTable_Advanced(TextNamespace, KeyOf(Source), Text, &Source))
		{
			Out = Text.ToString();
			bFound = !Out.Equals(Source, ESearchCase::CaseSensitive);
		}
		if (!bFound)
		{
			NoteUntranslated(Source);
		}
	}
	FScopeLock Lock(&CacheLock);
	// The language changed while this was looked up (the loading thread draws too): the result is not kept.
	if (Generation != LanguageSerial.load(std::memory_order_relaxed))
	{
		return Out;
	}
	// The player's name was protected while this was looked up: it stays as typed and is not kept translated.
	if (Protected.Contains(Source))
	{
		return Source;
	}
	if (Cache.Num() >= CacheMost)
	{
		Cache.Reset();
	}
	Cache.Add(Source, Out);
	return Out;
}

FString FBSText::TrContext(const FString& Source, const TCHAR* Context)
{
	if (bEnglish.load(std::memory_order_relaxed) || Source.IsEmpty())
	{
		return Source;
	}
	FText Text;
	if (FText::FindTextInLiveTable_Advanced(TextNamespace, KeyOf(Source + TEXT("\x1f") + Context), Text, &Source))
	{
		return Text.ToString();
	}
	return Tr(Source);
}

FString FBSText::Name(const FString& Source)
{
	if (bEnglish.load(std::memory_order_relaxed) || Source.IsEmpty())
	{
		return Source;
	}
	{
		// The player's own name stays as typed, also when one of the game's people has it too.
		FScopeLock Lock(&CacheLock);
		if (Protected.Contains(Source))
		{
			return Source;
		}
	}
	FText Text;
	if (FText::FindTextInLiveTable_Advanced(TextNamespace, KeyOf(Source + TEXT("\x1fname")), Text, &Source))
	{
		return Text.ToString();
	}
	return Source;
}

FString FBSText::Raw(const FString& Words)
{
	return Words.IsEmpty() || Words[0] == RawMark ? Words : FString::Chr(RawMark) + Words;
}

void FBSText::Protect(const FString& Name)
{
	if (Name.IsEmpty())
	{
		return;
	}
	FScopeLock Lock(&CacheLock);
	if (!Protected.Contains(Name))
	{
		// One player's name at a time: the name of a hero who was replaced is a word of the game again.
		Protected.Reset();
		Protected.Add(Name);
		Cache.Reset();
	}
}

FString FBSText::Fmt(const TCHAR* Pattern, std::initializer_list<FBSArg> Args)
{
	FFormatNamedArguments Named;
	for (const FBSArg& Arg : Args)
	{
		Named.Add(Arg.Name, Arg.bWords ? FFormatArgumentValue(FText::FromString(Arg.bName ? Name(Arg.Words) : Tr(Arg.Words))) : Arg.Value);
	}
	const int32 Generation = LanguageSerial.load(std::memory_order_relaxed);
	FString Made = FText::Format(FText::FromString(Tr(FString(Pattern))), Named).ToString();
	if (!bEnglish.load(std::memory_order_relaxed))
	{
		// The painter looks up what it draws: a text made here is finished, and is known to it as itself (so it is
		// not looked up a second time, not written to the untranslated list, and never changed twice).
		FScopeLock Lock(&CacheLock);
		// (Made while the language changed: it belongs to neither language's cache.)
		if (Generation == LanguageSerial.load(std::memory_order_relaxed))
		{
			if (Cache.Num() >= CacheMost)
			{
				Cache.Reset();
			}
			Cache.Add(Made, Made);
		}
	}
	return Made;
}

const TArray<FString>& FBSText::Languages()
{
	// English, the second language, then the four of lang-002, then the five of lang-003 (19 Dec 2026):
	// the same list as CULTURES in Tools/Loc/loc.py and CulturesToStage in Config/DefaultGame.ini.
	static const TArray<FString> List = { TEXT("en"), TEXT("ru"), TEXT("es-ES"), TEXT("pt-BR"), TEXT("zh-Hans"), TEXT("ja"),
		TEXT("fr"), TEXT("it"), TEXT("de"), TEXT("ko"), TEXT("ar") };
	return List;
}

FString FBSText::LanguageName(const FString& Culture)
{
	// Each language's own name for itself, in its own script, so a player who cannot read the language now still
	// finds his own (the interface's fonts draw each: FBSUIStyle::BuildFonts).
	if (Culture == TEXT("ru"))
	{
		return FString(TEXT("Русский"));
	}
	if (Culture == TEXT("es-ES"))
	{
		return FString(TEXT("Español"));
	}
	if (Culture == TEXT("pt-BR"))
	{
		return FString(TEXT("Português (Brasil)"));
	}
	if (Culture == TEXT("zh-Hans"))
	{
		return FString(TEXT("简体中文"));
	}
	if (Culture == TEXT("ja"))
	{
		return FString(TEXT("日本語"));
	}
	if (Culture == TEXT("fr"))
	{
		return FString(TEXT("Français"));
	}
	if (Culture == TEXT("it"))
	{
		return FString(TEXT("Italiano"));
	}
	if (Culture == TEXT("de"))
	{
		return FString(TEXT("Deutsch"));
	}
	if (Culture == TEXT("ko"))
	{
		return FString(TEXT("한국어"));
	}
	if (Culture == TEXT("ar"))
	{
		return FString(TEXT("العربية"));
	}
	return TEXT("English");
}

FString FBSText::LanguageOfSystem()
{
	// The machine's own language, when the game ships it: Spanish and Portuguese of any country, Chinese written in
	// simplified characters (zh-Hans, or a country that writes them: China, Singapore), Japanese, French, Italian,
	// German, Korean, Arabic, the second language and English; any other (Traditional Chinese among them) is English.
	FString Name = FInternationalization::Get().GetDefaultLanguage()->GetName();
	if (Name.IsEmpty())
	{
		Name = FPlatformMisc::GetDefaultLanguage();
	}
	Name.ReplaceInline(TEXT("_"), TEXT("-"));
	// A private-use part ("-x-...") says nothing of the language, its script or its region.
	const int32 Private = Name.Find(TEXT("-x-"), ESearchCase::IgnoreCase);
	if (Private != INDEX_NONE)
	{
		Name.LeftInline(Private);
	}
	TArray<FString> Parts;
	Name.ParseIntoArray(Parts, TEXT("-"));
	const FString Language = Parts.Num() ? Parts[0].ToLower() : FString();
	auto Has = [&Parts](const TCHAR* Part)
	{
		for (int32 Index = 1; Index < Parts.Num(); ++Index)
		{
			if (Parts[Index].Equals(Part, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	};
	if (Language == TEXT("es"))
	{
		return TEXT("es-ES");
	}
	if (Language == TEXT("pt"))
	{
		return TEXT("pt-BR");
	}
	if (Language == TEXT("zh"))
	{
		const bool bTraditional = Has(TEXT("Hant")) || Has(TEXT("TW")) || Has(TEXT("HK")) || Has(TEXT("MO"));
		return bTraditional ? TEXT("en") : TEXT("zh-Hans");
	}
	if (Language == TEXT("ja") || Language == TEXT("ru") || Language == TEXT("fr") || Language == TEXT("it")
		|| Language == TEXT("de") || Language == TEXT("ko") || Language == TEXT("ar"))
	{
		return Language;
	}
	return TEXT("en");
}

FString FBSText::GetLanguage()
{
	FScopeLock Lock(&CacheLock);
	return CacheCulture;
}

FString FBSText::FullStopAfter(const FString& Text)
{
	if (Text.IsEmpty())
	{
		return FString();
	}
	const TCHAR Last = Text[Text.Len() - 1];
	if (Last == TEXT('.') || Last == TEXT('!') || Last == TEXT('?') || Last == 0x061F || Last == 0x3002 || Last == 0xFF01 || Last == 0xFF1F || Last == 0xFF0E)
	{
		return FString();
	}
	const bool bCjk = (Last >= 0x3000 && Last <= 0x30FF) || (Last >= 0x3400 && Last <= 0x9FFF) || (Last >= 0xFF00 && Last <= 0xFFEF);
	return bCjk ? FString(TEXT("\x3002")) : FString(TEXT("."));
}

FString FBSText::Upper(const FString& Words)
{
	FString Out = Words.ToUpper();
	for (TCHAR& Ch : Out)
	{
		// Latin-1 small letters with their marks (à-þ, except ÷ and ß): their capitals are 0x20 lower.
		if (Ch >= 0x00E0 && Ch <= 0x00FE && Ch != 0x00F7 && Ch != 0x00DF)
		{
			Ch = static_cast<TCHAR>(Ch - 0x20);
		}
		else if (Ch == 0x00FF)
		{
			Ch = 0x0178;   // ÿ -> Ÿ
		}
		else if (Ch == 0x0153)
		{
			Ch = 0x0152;   // œ -> Œ
		}
	}
	return Out;
}

bool FBSText::SetLanguage(const FString& Culture, bool bRemember)
{
	if (bRemember && !Languages().Contains(Culture))
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Language: the game ships no language '%s'; it stays %s"), *Culture, *GetLanguage());
		return false;
	}
	// (A start with a saved or asked-for language the game no longer ships falls back to the first.)
	const FString Wanted = Languages().Contains(Culture) ? Culture : Languages()[0];
	FInternationalization& I18N = FInternationalization::Get();
	// The engine's own switch first: only a language it really took is put on, said and remembered.
	if (!I18N.SetCurrentCulture(Wanted) && I18N.GetCurrentLanguage()->GetTwoLetterISOLanguageName() != Wanted)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Language: the engine could not change to %s; it stays %s"), *Wanted, *GetLanguage());
		return false;
	}
	{
		FScopeLock Lock(&CacheLock);
		Cache.Reset();
		CacheCulture = Wanted;
		bEnglish = Wanted == TEXT("en");
		++LanguageSerial;
	}
	// Remembered with the player's other options when a player chose it; a test's language is its own and is not saved.
	if (bRemember && (!FApp::IsUnattended() || FParse::Param(FCommandLine::Get(), TEXT("BSUserSettings"))))
	{
		GConfig->SetString(ConfigSection, ConfigKey, *Wanted, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Language: %s (%s)"), *Wanted, *I18N.GetCurrentCulture()->GetName());
	return true;
}

void FBSText::NextLanguage()
{
	const TArray<FString>& List = Languages();
	const int32 Now = FMath::Max(List.IndexOfByKey(GetLanguage()), 0);
	SetLanguage(List[(Now + 1) % List.Num()]);
}

void FBSText::Startup()
{
	bLogUntranslated = FParse::Param(FCommandLine::Get(), TEXT("BSTextLog"));
	FString Wanted = Languages()[0];
	FString Asked;
	if (FParse::Value(FCommandLine::Get(), TEXT("-BSLanguage="), Asked))
	{
		Wanted = Asked;
	}
	else if (!FApp::IsUnattended() || FParse::Param(FCommandLine::Get(), TEXT("BSUserSettings")))
	{
		// A player's own choice, once made; before it (the first start), the machine's language if the game ships it.
		FString Saved;
		if (GConfig->GetString(ConfigSection, ConfigKey, Saved, GGameUserSettingsIni) && Languages().Contains(Saved))
		{
			Wanted = Saved;
		}
		else
		{
			// Nothing saved, or a language this game no longer ships (an old or hand-edited setting): as on a first start.
			Wanted = LanguageOfSystem();
			UE_LOG(LogBrokenSky, Display, TEXT("Language: none chosen yet; the machine's is %s, so %s"), *FInternationalization::Get().GetDefaultLanguage()->GetName(), *Wanted);
		}
	}
	// What the command line asks for is for this start only: the player's own choice stays as it was saved.
	SetLanguage(Wanted, false);
}

int32 FBSText::Serial()
{
	return LanguageSerial.load(std::memory_order_relaxed);
}

void FBSText::NoteUntranslated(const FString& Source)
{
	if (!bLogUntranslated)
	{
		return;
	}
	// One line for each text, numbers made alike ("12 of 20" and "13 of 20" are one finding).
	FString Line = Source.Replace(TEXT("\r"), TEXT(" ")).Replace(TEXT("\n"), TEXT("\\n"));
	for (TCHAR& Character : Line)
	{
		if (Character >= TEXT('0') && Character <= TEXT('9'))
		{
			Character = TEXT('0');
		}
	}
	// The game's thread and the loading screen's both come here: one writes at a time, and a line counts as written
	// only when the file took it.
	FScopeLock Lock(&CacheLock);
	if (Untranslated.Num() >= UntranslatedMost || Untranslated.Contains(Line))
	{
		return;
	}
	const FString File = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Loc"), TEXT("untranslated.txt"));
	if (FFileHelper::SaveStringToFile(Line + LINE_TERMINATOR, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append))
	{
		Untranslated.Add(Line);
	}
}
