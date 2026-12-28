#include "BSUIStyle.h"
#include "BSPartyQuestion.h"
#include "BSUISettings.h"
#include "BrokenSky.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "Fonts/CompositeFont.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/CoreStyle.h"
#include "TextureResource.h"

namespace
{
#include "BSCjkCoverage.inl"

	TSharedPtr<FJsonObject> ReadJson(const FString& Path)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Interface: cannot read %s"), *Path);
			return nullptr;
		}
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Interface: %s is not valid JSON"), *Path);
			return nullptr;
		}
		return Root;
	}

	bool ReadNumbers(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, TArray<float>& Out)
	{
		Out.Reset();
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Object.IsValid() || !Object->TryGetArrayField(Field, Values) || !Values)
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			double Number = 0.0;
			if (!Value.IsValid() || !Value->TryGetNumber(Number))
			{
				return false;
			}
			Out.Add(static_cast<float>(Number));
		}
		return true;
	}

	/** Average four pixels into one, weighting colour by alpha so a see-through edge does not turn dark. */
	void HalveImage(const TArray<FColor>& Source, int32 Width, int32 Height, TArray<FColor>& Out, int32& OutWidth, int32& OutHeight)
	{
		OutWidth = FMath::Max(Width / 2, 1);
		OutHeight = FMath::Max(Height / 2, 1);
		Out.SetNumUninitialized(OutWidth * OutHeight);
		for (int32 Y = 0; Y < OutHeight; ++Y)
		{
			const int32 Y0 = FMath::Min(Y * 2, Height - 1);
			const int32 Y1 = FMath::Min(Y * 2 + 1, Height - 1);
			for (int32 X = 0; X < OutWidth; ++X)
			{
				const int32 X0 = FMath::Min(X * 2, Width - 1);
				const int32 X1 = FMath::Min(X * 2 + 1, Width - 1);
				const FColor Samples[4] = { Source[Y0 * Width + X0], Source[Y0 * Width + X1], Source[Y1 * Width + X0], Source[Y1 * Width + X1] };
				uint32 R = 0, G = 0, B = 0, A = 0;
				for (const FColor& Sample : Samples)
				{
					R += Sample.R * Sample.A;
					G += Sample.G * Sample.A;
					B += Sample.B * Sample.A;
					A += Sample.A;
				}
				FColor Result(0, 0, 0, 0);
				if (A > 0)
				{
					Result.R = static_cast<uint8>((R + A / 2) / A);
					Result.G = static_cast<uint8>((G + A / 2) / A);
					Result.B = static_cast<uint8>((B + A / 2) / A);
					Result.A = static_cast<uint8>((A + 2) / 4);
				}
				Out[Y * OutWidth + X] = Result;
			}
		}
	}
}

FBox2f FBSUIGroup::Part(FName Name) const
{
	if (const FBox2f* Found = Parts.Find(Name))
	{
		return *Found;
	}
	return FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
}

FBSUIStyle::FBSUIStyle()
{
	FallbackType.Font = FCoreStyle::GetDefaultFontStyle("Regular", 12);
	FallbackType.ShadowFont = FallbackType.Font;
}

FBSUIStyle::~FBSUIStyle()
{
}

void FBSUIStyle::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObjects(Textures);
	Collector.AddReferencedObjects(FontAssets);
}

void FBSUIStyle::Load(bool bInPretendMissing)
{
	bPretendMissing = bInPretendMissing;
	Colors.Reset();
	Opacities.Reset();
	Types.Reset();
	Groups.Reset();
	Pieces.Reset();
	ItemCells.Reset();
	for (auto& Cache : HeroFaces)
	{
		Cache.Reset();
	}
	Faces.Reset();
	Families.Reset();
	Textures.Reset();
	FontAssets.Reset();
	Complained.Reset();
	bSaidMissing = false;

	{
		TArray64<uint8> Pixels;
		Pixels.Init(255, 4 * 4 * 4);
		UTexture2D* White = UTexture2D::CreateTransient(4, 4, PF_B8G8R8A8, MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), TEXT("T_UI_White")), Pixels);
		WhiteBrush = FSlateBrush();
		WhiteBrush.DrawAs = ESlateBrushDrawType::Image;
		WhiteBrush.ImageSize = FVector2D(4.0, 4.0);
		if (White)
		{
			White->SRGB = true;
			White->NeverStream = true;
			Textures.Add(White);
			WhiteBrush.SetResourceObject(White);
		}
	}

	const UBSUISettings* Settings = UBSUISettings::Get();
	KitDir = Settings->KitSourceDir.IsEmpty()
		? FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../assets/ui/kit")))
		: Settings->KitSourceDir;

	const FString Data = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data"));
	LoadKit(FPaths::Combine(Data, TEXT("ui_kit.json")));
	LoadPortraits(Data);
	// The small paintings travel with the game's data, like the loading illustrations. Use the usual
	// brush cache and texture lifetime. Register them before any widget (including the loading thread) paints.
	for (const TCHAR* Name : { TEXT("parcel"), TEXT("shards"), TEXT("grass"), TEXT("boar"), TEXT("driftstone"),
		TEXT("lizard"), TEXT("strider"), TEXT("wyrm"), TEXT("rimcutter") })
	{
		const FName Id(*(FString(TEXT("notice_")) + Name));
		FBSUIPiece& Card = Pieces.Add(Id);
		Card.Id = Id;
		Card.Group = TEXT("notice");
		Card.File = FString(TEXT("Notices/")) + Name + TEXT(".jpg");
		Card.Size = FVector2f(384.f, 384.f);
		Card.bMips = true;
	}
	// item_atlas.mjs packs the colour-independent artwork and a single white light mask.
	TArray<FString> Names;
	if (FFileHelper::LoadFileToStringArray(Names, *FPaths::Combine(Data, TEXT("item_icons.txt"))))
	{
		const FName Id(TEXT("item_icons"));
		FBSUIPiece& Atlas = Pieces.Add(Id);
		Atlas.Id = Id;
		Atlas.Group = TEXT("items");
		Atlas.File = TEXT("item_icons.png");
		Atlas.Size = FVector2f(2048.f, 2048.f);
		Atlas.bMips = true;
		for (int32 Index = 0; Index < Names.Num() && Index < 255; ++Index)
		{
			ItemCells.Add(FName(*Names[Index]), Index);
		}
	}
	BuildFonts();
	LoadTokens(FPaths::Combine(Data, TEXT("ui_tokens.json")));
	// Secondary words (a class's second line, an empty place's label, a hint) have a tone of their own, one step
	// brighter than the faint one, which is kept for what cannot be chosen. The tokens have no such tone yet: unless
	// they bring one of this name, it is half way between the faint and the dim (in sRGB, as the tokens are written).
	static const FName SoftName(TEXT("ivory.soft"));
	if (!Colors.Contains(SoftName) && Colors.Contains(TEXT("ivory.faint")) && Colors.Contains(TEXT("ivory.dim")))
	{
		const FColor Faint = Colors[TEXT("ivory.faint")].ToFColorSRGB();
		const FColor Dim = Colors[TEXT("ivory.dim")].ToFColorSRGB();
		Colors.Add(SoftName, FLinearColor::FromSRGBColor(FColor((Faint.R + Dim.R) / 2, (Faint.G + Dim.G) / 2, (Faint.B + Dim.B) / 2, 255)));
	}
	LoadLayout(FPaths::Combine(Data, TEXT("ui_layout.json")));
	bLoaded = Colors.Num() > 0 && Groups.Num() > 0;

	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the kit has %d pieces, %d colours, %d type styles, %d groups; fonts from %s%s"),
		Pieces.Num(), Colors.Num(), Types.Num(), Groups.Num(), *DescribeFonts(),
		bPretendMissing ? TEXT(" (pretending the kit is missing)") : TEXT(""));
	if (!bLoaded)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Interface: the tokens or the layout sheet are missing in %s; run python Tools/UI/sync_kit.py"), *Data);
	}
}

void FBSUIStyle::LoadKit(const FString& Path)
{
	const TSharedPtr<FJsonObject> Root = ReadJson(Path);
	if (!Root.IsValid())
	{
		return;
	}
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (Root->TryGetArrayField(TEXT("pieces"), List) && List)
	{
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object)
			{
				continue;
			}
			FBSUIPiece Piece;
			Piece.Id = FName(*(*Object)->GetStringField(TEXT("id")));
			Piece.Group = FName(*(*Object)->GetStringField(TEXT("group")));
			Piece.File = (*Object)->GetStringField(TEXT("file"));
			Piece.Asset = FSoftObjectPath((*Object)->GetStringField(TEXT("asset")) + TEXT(".") + FPaths::GetBaseFilename((*Object)->GetStringField(TEXT("asset"))));
			TArray<float> Numbers;
			if (ReadNumbers(*Object, TEXT("size"), Numbers) && Numbers.Num() == 2)
			{
				Piece.Size = FVector2f(Numbers[0], Numbers[1]);
			}
			if (ReadNumbers(*Object, TEXT("slice_uv"), Numbers) && Numbers.Num() == 4)
			{
				Piece.SliceUV = FMargin(Numbers[0], Numbers[1], Numbers[2], Numbers[3]);
				Piece.bSlice = true;
			}
			(*Object)->TryGetBoolField(TEXT("tint"), Piece.bTint);
			(*Object)->TryGetBoolField(TEXT("mips"), Piece.bMips);
			Pieces.Add(Piece.Id, MoveTemp(Piece));
		}
	}
	if (Root->TryGetArrayField(TEXT("fonts"), List) && List)
	{
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object)
			{
				continue;
			}
			FFontFace Face;
			Face.Id = FName(*(*Object)->GetStringField(TEXT("id")));
			Face.Family = FName(*(*Object)->GetStringField(TEXT("family")));
			Face.Weight = static_cast<int32>((*Object)->GetNumberField(TEXT("weight")));
			(*Object)->TryGetBoolField(TEXT("italic"), Face.bItalic);
			Face.File = (*Object)->GetStringField(TEXT("file"));
			const FString Asset = (*Object)->GetStringField(TEXT("asset"));
			Face.Asset = FSoftObjectPath(Asset + TEXT(".") + FPaths::GetBaseFilename(Asset));
			Faces.Add(MoveTemp(Face));
		}
	}
}

void FBSUIStyle::BuildFonts()
{
	if (bPretendMissing)
	{
		return;
	}
	for (FFontFace& Face : Faces)
	{
		TSharedPtr<FCompositeFont>& Family = Families.FindOrAdd(Face.Family);
		if (!Family.IsValid())
		{
			Family = MakeShared<FStandaloneCompositeFont>();
		}
		// The imported font face asset first.
		if (FPackageName::DoesPackageExist(Face.Asset.GetLongPackageName()))
		{
			if (UObject* Asset = Face.Asset.TryLoad())
			{
				FontAssets.Add(Asset);
				FTypefaceEntry& Entry = Family->DefaultTypeface.Fonts.Emplace_GetRef(Face.Id);
				Entry.Font = FFontData(Asset);
				Face.Source = 1;
				continue;
			}
		}
		// Else the TTF file in the repository (not there in a packaged build).
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), Face.File));
		if (FPaths::FileExists(File) && IFileManager::Get().FileSize(*File) > 1024)
		{
			Family->DefaultTypeface.AppendFont(Face.Id, File, EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
			Face.Source = 2;
			continue;
		}
		UE_LOG(LogBrokenSky, Warning, TEXT("Interface: font face %s has neither its asset %s nor its file %s; the engine's font is used"),
			*Face.Id.ToString(), *Face.Asset.GetLongPackageName(), *File);
	}
	// A family whose font cannot draw another alphabet gets a companion face for those letters, of a like style and
	// under a free licence (lang-001, 1 Dec 2026). Cinzel, the display face, has Latin letters only: Cormorant SC
	// (SIL OFL 1.1, SourceArt/UI/Fonts/CormorantSC-OFL.txt) draws the second alphabet's ranges in its place, a little larger,
	// because its capitals stand lower than Cinzel's. The text face (Alegreya Sans) has the letters itself, and both
	// have every accented letter of Spanish and Portuguese.
	// Chinese (Simplified) and Japanese (lang-002, 9 Dec 2026): Noto Sans SC and Noto Sans JP (SIL OFL 1.1,
	// SourceArt/UI/Fonts/NotoSansCJK-OFL.txt), cut to the characters of GB 2312 and JIS X 0208 with CJK punctuation,
	// full-width forms and kana (Tools/Lang/subset_cjk.py), in every family, so the Latin letters keep their faces.
	// Korean and Arabic (lang-003, 19 Dec 2026): Noto Sans KR and Noto Sans Arabic (SIL OFL 1.1,
	// SourceArt/UI/Fonts/NotoSansKR-OFL.txt and NotoSansArabic-OFL.txt), cut to Hangul and Arabic with punctuation
	// (Tools/Lang/subset_scripts.py). Slate shapes and orders Arabic with HarfBuzz.
	// A sub-font that names its cultures is favoured by them and ignored by the others (Slate's FCompositeSubFont):
	// the Japanese one draws the shared ideographs in Japanese shapes for Japanese, the Chinese one in Chinese shapes
	// for Chinese, the Korean one draws Hangul and its punctuation for Korean, the Arabic one draws Arabic letters for
	// Arabic, and the ones without a culture draw the languages' own names in the menus of every other language
	// ("简体中文", "日本語", "한국어", "العربية"). The bold face goes to the family's faces of weight 600 and more.
	struct FCodeRange
	{
		int32 From;
		int32 To;
	};
	struct FCompanion
	{
		const TCHAR* Family;      // nullptr: every family
		const TCHAR* Asset;
		const TCHAR* File;
		const TCHAR* BoldAsset;   // nullptr: the face above for every weight
		const TCHAR* BoldFile;
		const TCHAR* Cultures;    // empty: every language
		float Scale;
		TArray<FCodeRange> Ranges;
	};
	// Chat history and names can retain the previous language. Only claim ideographs
	// the face actually supports. Japanese overrides the default for shared characters.
	auto WithHan = [](TArray<FCodeRange> Ranges, TConstArrayView<uint16> Boundaries, bool bJapanese)
	{
		int32 First = 0x4E00;
		bool bUseJP = false;
		for (uint16 Boundary : Boundaries)
		{
			if (bUseJP == bJapanese && First < Boundary) Ranges.Add(FCodeRange{ First, Boundary - 1 });
			First = Boundary;
			bUseJP = !bUseJP;
		}
		if (bUseJP == bJapanese) Ranges.Add(FCodeRange{ First, 0x9FFF });
		return Ranges;
	};
	static const FCodeRange IdeographsA{ 0x3400, 0x4DBF }, CjkPunctuation{ 0x3000, 0x303F },
		Kana{ 0x3040, 0x30FF }, KanaSmall{ 0x31F0, 0x31FF }, FullWidth{ 0xFF00, 0xFF65 }, HalfKana{ 0xFF66, 0xFF9F },
		HalfWidth{ 0xFFA0, 0xFFEF },   // half-width katakana goes with the kana (to the Japanese face), the other forms with the ideographs
		Hangul{ 0xAC00, 0xD7A3 }, HangulJamo{ 0x1100, 0x11FF }, HangulCompat{ 0x3130, 0x318F },
		HangulExtA{ 0xA960, 0xA97F }, HangulExtB{ 0xD7B0, 0xD7FF },
		Arabic{ 0x0600, 0x06FF }, ArabicSupp{ 0x0750, 0x077F }, ArabicExtB{ 0x0870, 0x089F }, ArabicExtA{ 0x08A0, 0x08FF },
		ArabicPresA{ 0xFB50, 0xFDFF }, ArabicPresB{ 0xFE70, 0xFEFF }, GeneralPunctuation{ 0x2000, 0x206F };
	static const TCHAR* SC = TEXT("/Game/BrokenSky/UI/Fonts/F_UI_NotoSansSC_Regular");
	static const TCHAR* SCBold = TEXT("/Game/BrokenSky/UI/Fonts/F_UI_NotoSansSC_Bold");
	static const TCHAR* JP = TEXT("/Game/BrokenSky/UI/Fonts/F_UI_NotoSansJP_Regular");
	static const TCHAR* JPBold = TEXT("/Game/BrokenSky/UI/Fonts/F_UI_NotoSansJP_Bold");
	static const TCHAR* KR = TEXT("/Game/BrokenSky/UI/Fonts/F_UI_NotoSansKR_Regular");
	static const TCHAR* KRBold = TEXT("/Game/BrokenSky/UI/Fonts/F_UI_NotoSansKR_Bold");
	static const TCHAR* AR = TEXT("/Game/BrokenSky/UI/Fonts/F_UI_NotoSansArabic_Regular");
	static const TCHAR* ARBold = TEXT("/Game/BrokenSky/UI/Fonts/F_UI_NotoSansArabic_Bold");
	static const TCHAR* SCFile = TEXT("SourceArt/UI/Fonts/NotoSansSC-Regular-Subset.otf");
	static const TCHAR* SCBoldFile = TEXT("SourceArt/UI/Fonts/NotoSansSC-Bold-Subset.otf");
	static const TCHAR* JPFile = TEXT("SourceArt/UI/Fonts/NotoSansJP-Regular-Subset.otf");
	static const TCHAR* JPBoldFile = TEXT("SourceArt/UI/Fonts/NotoSansJP-Bold-Subset.otf");
	static const TCHAR* KRFile = TEXT("SourceArt/UI/Fonts/NotoSansKR-Regular-Subset.ttf");
	static const TCHAR* KRBoldFile = TEXT("SourceArt/UI/Fonts/NotoSansKR-Bold-Subset.ttf");
	static const TCHAR* ARFile = TEXT("SourceArt/UI/Fonts/NotoSansArabic-Regular-Subset.ttf");
	static const TCHAR* ARBoldFile = TEXT("SourceArt/UI/Fonts/NotoSansArabic-Bold-Subset.ttf");
	static const FCompanion Companions[] = {
		{ TEXT("display"), TEXT("/Game/BrokenSky/UI/Fonts/F_UI_CormorantSC_Bold"), TEXT("SourceArt/UI/Fonts/CormorantSC-Bold.ttf"), nullptr, nullptr, TEXT(""), 1.12f, { { 0x0400, 0x052F } } },
		{ nullptr, JP, JPFile, JPBold, JPBoldFile, TEXT("ja"), 1.0f, WithHan({ IdeographsA, CjkPunctuation, Kana, KanaSmall, FullWidth, HalfKana, HalfWidth }, JapaneseHan, true) },
		{ nullptr, KR, KRFile, KRBold, KRBoldFile, TEXT("ko"), 1.0f, { Hangul, HangulJamo, HangulCompat, HangulExtA, HangulExtB, CjkPunctuation, FullWidth, HalfWidth, GeneralPunctuation } },
		{ nullptr, AR, ARFile, ARBold, ARBoldFile, TEXT("ar"), 1.0f, { Arabic, ArabicSupp, ArabicExtB, ArabicExtA, ArabicPresA, ArabicPresB, GeneralPunctuation } },
		{ nullptr, SC, SCFile, SCBold, SCBoldFile, TEXT(""), 1.0f, WithHan({ IdeographsA, CjkPunctuation, FullWidth, HalfWidth }, DefaultHan, false) },
		{ nullptr, JP, JPFile, JPBold, JPBoldFile, TEXT(""), 1.0f, WithHan({ Kana, KanaSmall, HalfKana }, DefaultHan, true) },
		{ nullptr, KR, KRFile, KRBold, KRBoldFile, TEXT(""), 1.0f, { Hangul, HangulJamo, HangulCompat, HangulExtA, HangulExtB } },
		{ nullptr, AR, ARFile, ARBold, ARBoldFile, TEXT(""), 1.0f, { Arabic, ArabicSupp, ArabicExtB, ArabicExtA, ArabicPresA, ArabicPresB } },
	};
	auto LoadFace = [this](const TCHAR* AssetPath, const TCHAR* FilePath, UObject*& OutAsset, FString& OutFile)
	{
		OutAsset = nullptr;
		OutFile.Reset();
		if (!AssetPath)
		{
			return false;
		}
		OutAsset = FPackageName::DoesPackageExist(AssetPath) ? FSoftObjectPath(FString(AssetPath) + TEXT(".") + FPaths::GetBaseFilename(AssetPath)).TryLoad() : nullptr;
		if (OutAsset)
		{
			FontAssets.AddUnique(OutAsset);
			return true;
		}
		OutFile = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), FilePath));
		return FPaths::FileExists(OutFile);
	};
	for (const FCompanion& Companion : Companions)
	{
		UObject* Asset = nullptr;
		FString File;
		if (!LoadFace(Companion.Asset, Companion.File, Asset, File))
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Interface: the companion face %s has neither its asset nor its file %s: those letters fall to the engine's font"), Companion.Asset, *File);
			continue;
		}
		UObject* BoldAsset = nullptr;
		FString BoldFile;
		const bool bBold = LoadFace(Companion.BoldAsset, Companion.BoldFile, BoldAsset, BoldFile);
		for (TPair<FName, TSharedPtr<FCompositeFont>>& Pair : Families)
		{
			if ((Companion.Family && Pair.Key != FName(Companion.Family)) || !Pair.Value.IsValid())
			{
				continue;
			}
			FCompositeSubFont& Sub = Pair.Value->SubTypefaces.AddDefaulted_GetRef();
			for (const FCodeRange& Range : Companion.Ranges)
			{
				Sub.CharacterRanges.Add(FInt32Range(FInt32RangeBound::Inclusive(Range.From), FInt32RangeBound::Inclusive(Range.To)));
			}
			Sub.ScalingFactor = Companion.Scale;
			Sub.Cultures = Companion.Cultures;
			// One entry for each face of the family, under the face's own name, so that every weight finds it.
			for (const FFontFace& Face : Faces)
			{
				if (Face.Family != Pair.Key || Face.Source == 0)
				{
					continue;
				}
				const bool bUseBold = bBold && Face.Weight >= 600;
				UObject* UseAsset = bUseBold ? BoldAsset : Asset;
				const FString& UseFile = bUseBold ? BoldFile : File;
				if (UseAsset)
				{
					FTypefaceEntry& Entry = Sub.Typeface.Fonts.Emplace_GetRef(Face.Id);
					Entry.Font = FFontData(UseAsset);
				}
				else
				{
					Sub.Typeface.AppendFont(Face.Id, UseFile, EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
				}
			}
		}
	}
}

FString FBSUIStyle::DescribeFonts() const
{
	int32 Assets = 0, Files = 0, None = 0;
	for (const FFontFace& Face : Faces)
	{
		Assets += Face.Source == 1 ? 1 : 0;
		Files += Face.Source == 2 ? 1 : 0;
		None += Face.Source == 0 ? 1 : 0;
	}
	return FString::Printf(TEXT("%d assets, %d files, %d missing (the engine's font)"), Assets, Files, None);
}

FSlateFontInfo FBSUIStyle::MakeFont(FName Family, int32 Weight, bool bItalic, float SizePx) const
{
	// Slate sizes are points at 96 dpi: a font of 16 design pixels is 12 points.
	const float Points = SizePx * 0.75f;

	const FFontFace* Best = nullptr;
	int32 BestScore = TNumericLimits<int32>::Max();
	for (const FFontFace& Face : Faces)
	{
		if (Face.Family != Family || Face.Source == 0)
		{
			continue;
		}
		const int32 Score = FMath::Abs(Face.Weight - Weight) + (Face.bItalic == bItalic ? 0 : 1000);
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = &Face;
		}
	}
	const TSharedPtr<FCompositeFont>* Composite = Families.Find(Family);
	if (Best && Composite && Composite->IsValid())
	{
		return FSlateFontInfo(*Composite, Points, Best->Id);
	}
	FSlateFontInfo Engine = FCoreStyle::GetDefaultFontStyle(bItalic ? "Italic" : (Weight >= 600 ? "Bold" : "Regular"), 12);
	Engine.Size = Points;
	return Engine;
}

void FBSUIStyle::LoadTokens(const FString& Path)
{
	const TSharedPtr<FJsonObject> Root = ReadJson(Path);
	if (!Root.IsValid())
	{
		return;
	}
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (Root->TryGetObjectField(TEXT("color"), Object) && Object)
	{
		for (const auto& Pair : (*Object)->Values)
		{
			FString Hex;
			if (Pair.Value.IsValid() && Pair.Value->TryGetString(Hex))
			{
				Colors.Add(FName(*Pair.Key), FLinearColor::FromSRGBColor(FColor::FromHex(Hex)));
			}
		}
	}
	if (Root->TryGetObjectField(TEXT("opacity"), Object) && Object)
	{
		for (const auto& Pair : (*Object)->Values)
		{
			double Number = 1.0;
			if (Pair.Value.IsValid() && Pair.Value->TryGetNumber(Number))
			{
				Opacities.Add(FName(*Pair.Key), static_cast<float>(Number));
			}
		}
	}
	const FLinearColor Ink = Color(TEXT("cloak.950"));
	if (Root->TryGetObjectField(TEXT("type"), Object) && Object)
	{
		for (const auto& Pair : (*Object)->Values)
		{
			const TSharedPtr<FJsonObject>* Style = nullptr;
			if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(Style) || !Style)
			{
				continue;
			}
			FTypeToken Token;
			Token.Family = FName(*(*Style)->GetStringField(TEXT("font")));
			Token.Size = static_cast<float>((*Style)->GetNumberField(TEXT("size")));
			Token.Line = static_cast<float>((*Style)->GetNumberField(TEXT("line")));
			Token.Weight = static_cast<int32>((*Style)->GetNumberField(TEXT("weight")));
			double Tracking = 0.0;
			(*Style)->TryGetNumberField(TEXT("tracking"), Tracking);
			Token.Tracking = static_cast<float>(Tracking);
			FString Word;
			Token.bUpper = (*Style)->TryGetStringField(TEXT("case"), Word) && Word == TEXT("upper");
			Token.bItalic = (*Style)->TryGetStringField(TEXT("style"), Word) && Word == TEXT("italic");
			if ((*Style)->TryGetStringField(TEXT("shadow"), Word))
			{
				Token.Shadow = Word == TEXT("outline.heavy") ? 2 : 1;
			}

			FBSUITypeStyle Made;
			Made.SizePx = Token.Size;
			Made.LinePx = Token.Line;
			Made.bUpper = Token.bUpper;
			Made.Shadow = Token.Shadow;
			Made.Font = MakeFont(Token.Family, Token.Weight, Token.bItalic, Token.Size);
			// Tracking is in em; Slate's letter spacing is in thousandths of an em.
			Made.Font.LetterSpacing = FMath::RoundToInt32(Token.Tracking * 1000.f);
			if (Token.Shadow > 0)
			{
				Made.Font.OutlineSettings = FFontOutlineSettings(Token.Shadow, Ink);
				Made.ShadowOffset = FVector2f(0.f, Token.Shadow == 2 ? 3.f : 2.f);
				Made.ShadowAlpha = Token.Shadow == 2 ? 0.8f : 0.7f;
			}
			Made.ShadowFont = Made.Font;
			Made.ShadowFont.OutlineSettings = FFontOutlineSettings::NoOutline;
			Types.Add(FName(*Pair.Key), MoveTemp(Made));
		}
	}
}

FBSUITypeStyle FBSUIStyle::Scaled(const FBSUITypeStyle& Style, float Factor) const
{
	FBSUITypeStyle Made = Style;
	Made.SizePx = Style.SizePx * Factor;
	Made.LinePx = Style.LinePx * Factor;
	Made.Font.Size = Style.Font.Size * Factor;
	Made.ShadowFont.Size = Style.ShadowFont.Size * Factor;
	return Made;
}

FBSUITypeStyle FBSUIStyle::Outlined(const FBSUITypeStyle& Style, int32 OutlineSize) const
{
	FBSUITypeStyle Made = Style;
	const FLinearColor Ink = Colors.Contains(TEXT("cloak.950")) ? Color(TEXT("cloak.950")) : FLinearColor::Black;
	Made.Shadow = OutlineSize >= 2 ? 2 : 1;
	Made.Font.OutlineSettings = FFontOutlineSettings(OutlineSize, Ink);
	Made.ShadowOffset = FVector2f(0.f, OutlineSize >= 2 ? 3.f : 2.f);
	Made.ShadowAlpha = OutlineSize >= 2 ? 0.8f : 0.7f;
	Made.ShadowFont = Made.Font;
	Made.ShadowFont.OutlineSettings = FFontOutlineSettings::NoOutline;
	return Made;
}

FBSUITypeStyle FBSUIStyle::Faced(const FBSUITypeStyle& Style, FName Family, int32 Weight, bool bItalic) const
{
	FBSUITypeStyle Made = Style;
	const FSlateFontInfo Face = MakeFont(Family, Weight, bItalic, Style.SizePx);
	Made.Font.CompositeFont = Face.CompositeFont;
	Made.Font.FontObject = Face.FontObject;
	Made.Font.TypefaceFontName = Face.TypefaceFontName;
	Made.ShadowFont.CompositeFont = Face.CompositeFont;
	Made.ShadowFont.FontObject = Face.FontObject;
	Made.ShadowFont.TypefaceFontName = Face.TypefaceFontName;
	return Made;
}

void FBSUIStyle::LoadLayout(const FString& Path)
{
	const TSharedPtr<FJsonObject> Root = ReadJson(Path);
	if (!Root.IsValid())
	{
		return;
	}
	TMap<FString, FVector2f> Anchors;
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (Root->TryGetObjectField(TEXT("anchors"), Object) && Object)
	{
		for (const auto& Pair : (*Object)->Values)
		{
			const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
			if (Pair.Value.IsValid() && Pair.Value->TryGetArray(Values) && Values && Values->Num() == 2)
			{
				Anchors.Add(FString(*Pair.Key), FVector2f(static_cast<float>((*Values)[0]->AsNumber()), static_cast<float>((*Values)[1]->AsNumber())));
			}
		}
	}
	if (!Root->TryGetObjectField(TEXT("groups"), Object) || !Object)
	{
		return;
	}
	for (const auto& Pair : (*Object)->Values)
	{
		const TSharedPtr<FJsonObject>* Source = nullptr;
		if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(Source) || !Source)
		{
			continue;
		}
		FBSUIGroup Group;
		Group.bValid = true;
		FString AnchorName;
		if ((*Source)->TryGetStringField(TEXT("anchor"), AnchorName))
		{
			if (const FVector2f* Anchor = Anchors.Find(AnchorName))
			{
				Group.Anchor = *Anchor;
			}
		}
		TArray<float> Numbers;
		if (ReadNumbers(*Source, TEXT("offset"), Numbers) && Numbers.Num() == 2)
		{
			Group.Offset = FVector2f(Numbers[0], Numbers[1]);
		}
		if (ReadNumbers(*Source, TEXT("size"), Numbers) && Numbers.Num() == 2)
		{
			Group.Size = FVector2f(Numbers[0], Numbers[1]);
		}
		const TSharedPtr<FJsonObject>* Parts = nullptr;
		if ((*Source)->TryGetObjectField(TEXT("parts"), Parts) && Parts)
		{
			for (const auto& Part : (*Parts)->Values)
			{
				const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
				if (Part.Value.IsValid() && Part.Value->TryGetArray(Values) && Values && Values->Num() == 4)
				{
					const FVector2f Min(static_cast<float>((*Values)[0]->AsNumber()), static_cast<float>((*Values)[1]->AsNumber()));
					const FVector2f Size(static_cast<float>((*Values)[2]->AsNumber()), static_cast<float>((*Values)[3]->AsNumber()));
					Group.Parts.Add(FName(*Part.Key), FBox2f(Min, Min + Size));
				}
			}
		}
		const TSharedPtr<FJsonObject>* Repeat = nullptr;
		if ((*Source)->TryGetObjectField(TEXT("repeat"), Repeat) && Repeat)
		{
			FString PartName;
			if ((*Repeat)->TryGetStringField(TEXT("part"), PartName))
			{
				Group.RepeatPart = FName(*PartName);
			}
			double Count = 1.0;
			(*Repeat)->TryGetNumberField(TEXT("count"), Count);
			Group.RepeatCount = static_cast<int32>(Count);
			if (ReadNumbers(*Repeat, TEXT("pitch"), Numbers) && Numbers.Num() == 2)
			{
				Group.RepeatPitch = FVector2f(Numbers[0], Numbers[1]);
			}
		}
		Groups.Add(FName(*Pair.Key), MoveTemp(Group));
	}
	// Keep the existing wide window id for saved layouts and input. Its two extra rows keep
	// the original tile size. Equipped pieces sit between the last row and the purse.
	static const FName BagName(TEXT("win.bag"));
	static const FName WideBagName(TEXT("win.bag32"));
	if (FBSUIGroup* SheetBag = Groups.Find(BagName))
	{
		auto Grow = [](FBSUIGroup& Bag, float X, float Y)
		{
			Bag.Size += FVector2f(X, Y);
			if (FBox2f* Money = Bag.Parts.Find(TEXT("money")))
			{
				Money->Min.Y += Y;
				Money->Max += FVector2f(X, Y);
			}
		};
		FBSUIGroup Wide = *SheetBag;
		Grow(Wide, 3.f * Wide.RepeatPitch.X, 156.f);
		Wide.RepeatCount = 48;
		Groups.Add(WideBagName, MoveTemp(Wide));
	}
	// The party's frames: the sheet draws one (hud.party) and says four stand under each other; the widget's own
	// group is all four. Online a group has one more, and the frames a group of their own with room for him (hud.party5):
	// what stands clear of the frames in single player keeps to the same room as before.
	static const FName PartyName(TEXT("hud.party"));
	static const FName PartyAllName(TEXT("hud.party4"));
	static const FName PartyOnlineName(TEXT("hud.party5"));
	const FBSUIGroup* OneFrame = Groups.Find(PartyName);
	if (OneFrame && (!Groups.Contains(PartyAllName) || !Groups.Contains(PartyOnlineName)))
	{
		FBSUIGroup All = *OneFrame;
		All.Size += OneFrame->RepeatPitch * static_cast<float>(FMath::Max(OneFrame->RepeatCount, 1) - 1);
		// Room for the frames to stand lower while the blessings' row shows above them (runes-001: SBSBlessings::PartyShift).
		if (const FBSUIGroup* Row = Groups.Find(FName(TEXT("hud.buffs"))))
		{
			All.Size.Y += FMath::Max(Row->Offset.Y + Row->Size.Y + 4.f - OneFrame->Offset.Y, 0.f);
		}
		FBSUIGroup Online = All;
		Online.RepeatCount = FMath::Max(OneFrame->RepeatCount, FBSPartyRules::MostOnline - 1);
		Online.Size += OneFrame->RepeatPitch * static_cast<float>(Online.RepeatCount - FMath::Max(OneFrame->RepeatCount, 1));
		// (Either may be the sheet's own.)
		Groups.FindOrAdd(PartyOnlineName, MoveTemp(Online));
		Groups.FindOrAdd(PartyAllName, MoveTemp(All));
	}
	// Who invites the player, or asks to be let into his group (SBSGroupAsk): a window in the middle, a little above it, so
	// that he sees his hero. The sheet has none: unless it brings one of this name, this is it.
	static const FName GroupAskName(TEXT("win.group.ask"));
	if (!Groups.Contains(GroupAskName))
	{
		FBSUIGroup GroupAsk;
		GroupAsk.bValid = true;
		GroupAsk.Anchor = FVector2f(0.5f, 0.5f);
		GroupAsk.Offset = FVector2f(0.f, -110.f);
		GroupAsk.Size = FVector2f(440.f, 230.f);
		Groups.Add(GroupAskName, MoveTemp(GroupAsk));
	}
	// First-time help and painted portraits add two 44 px rows to the eight on the sheet.
	static const FName SettingsName(TEXT("win.settings"));
	if (FBSUIGroup* SettingsWindow = Groups.Find(SettingsName))
	{
		SettingsWindow->Size.Y = FMath::Max(SettingsWindow->Size.Y, 728.f);
	}
	// One line of first-time help stands over the cast bar's place, in the lower middle. The sheet has no group for
	// it: unless it brings one of this name, this is it.
	static const FName HelpName(TEXT("hud.help"));
	if (!Groups.Contains(HelpName))
	{
		FBSUIGroup Help;
		Help.bValid = true;
		Help.Anchor = FVector2f(0.5f, 1.f);
		Help.Offset = FVector2f(0.f, -176.f);
		Help.Size = FVector2f(720.f, 34.f);
		Groups.Add(HelpName, MoveTemp(Help));
	}
	// The skills window (key P, 3 Dec 2026) stands where the person's windows and the character window do (win.left),
	// as wide, and as tall as a class's skills need. The sheet has no group for it: unless it brings one, this is it.
	static const FName SkillsName(TEXT("win.skills"));
	static const FName LeftName(TEXT("win.left"));
	if (!Groups.Contains(SkillsName))
	{
		FBSUIGroup Skills;
		Skills.bValid = true;
		Skills.Anchor = FVector2f(0.f, 0.f);
		Skills.Offset = FVector2f(248.f, 132.f);
		Skills.Size = FVector2f(440.f, 560.f);
		if (const FBSUIGroup* Left = Groups.Find(LeftName))
		{
			Skills.Anchor = Left->Anchor;
			Skills.Offset = Left->Offset;
			Skills.Size.X = Left->Size.X;
		}
		Groups.Add(SkillsName, MoveTemp(Skills));
	}
	// Received mail, from the round button under the day's mark. The sheet has no group for it.
	static const FName MailName(TEXT("win.mail"));
	if (!Groups.Contains(MailName))
	{
		FBSUIGroup Mail;
		Mail.bValid = true;
		Mail.Anchor = FVector2f(1.f, 0.f);
		Mail.Offset = FVector2f(-240.f, 36.f);
		Mail.Size = FVector2f(260.f, 96.f);
		Groups.Add(MailName, MoveTemp(Mail));
	}
}

FLinearColor FBSUIStyle::Color(FName Token, float Alpha) const
{
	if (const FLinearColor* Found = Colors.Find(Token))
	{
		return FLinearColor(Found->R, Found->G, Found->B, Alpha);
	}
	if (!Complained.Contains(Token))
	{
		Complained.Add(Token);
		UE_LOG(LogBrokenSky, Warning, TEXT("Interface: no colour token '%s'"), *Token.ToString());
	}
	return FLinearColor(1.f, 0.f, 1.f, Alpha);
}

float FBSUIStyle::Opacity(FName Token, float Default) const
{
	const float* Found = Opacities.Find(Token);
	return Found ? *Found : Default;
}

const FBSUITypeStyle& FBSUIStyle::Type(FName Name) const
{
	if (const FBSUITypeStyle* Found = Types.Find(Name))
	{
		return *Found;
	}
	if (!Complained.Contains(Name))
	{
		Complained.Add(Name);
		UE_LOG(LogBrokenSky, Warning, TEXT("Interface: no type style '%s'"), *Name.ToString());
	}
	return FallbackType;
}

const FBSUIGroup& FBSUIStyle::Group(FName Name) const
{
	if (const FBSUIGroup* Found = Groups.Find(Name))
	{
		return *Found;
	}
	if (!Complained.Contains(Name))
	{
		Complained.Add(Name);
		UE_LOG(LogBrokenSky, Warning, TEXT("Interface: the layout sheet has no group '%s'"), *Name.ToString());
	}
	return NoGroup;
}

FLinearColor FBSUIStyle::FallbackColor(const FBSUIPiece& Piece) const
{
	// A plain box in the kit's own colours, so a HUD without its pictures still reads.
	static const FName Bar(TEXT("bar"));
	static const FName Plate(TEXT("plate"));
	static const FName Slot(TEXT("slot"));
	static const FName Button(TEXT("button"));
	static const FName Control(TEXT("control"));
	static const FName List(TEXT("list"));
	if (Piece.bTint)
	{
		return FLinearColor::White;
	}
	if (Piece.Group == Bar)
	{
		return Colors.Contains(TEXT("cloak.950")) ? Color(TEXT("cloak.950"), 0.85f) : FLinearColor(0.f, 0.f, 0.02f, 0.85f);
	}
	if (Piece.Group == Plate || Piece.Group == Slot || Piece.Group == Button || Piece.Group == Control || Piece.Group == List)
	{
		return Colors.Contains(TEXT("cloak.800")) ? Color(TEXT("cloak.800"), 0.8f) : FLinearColor(0.01f, 0.02f, 0.05f, 0.8f);
	}
	return Colors.Contains(TEXT("thread.500")) ? Color(TEXT("thread.500"), 0.55f) : FLinearColor(0.6f, 0.4f, 0.1f, 0.55f);
}

bool FBSUIStyle::IsDrawable(FName Id)
{
	if (Id.IsNone() || !Pieces.Contains(Id))
	{
		return false;
	}
	FBSUIPiece& Found = Piece(Id);
	if (Found.Source != EBSUIPieceSource::Asset && Found.Source != EBSUIPieceSource::File)
	{
		return false;
	}
	UTexture* Texture = Cast<UTexture>(Found.Brush.GetResourceObject());
	if (!Texture || !Texture->GetResource())
	{
		return false;
	}
#if WITH_EDITOR
	if (Texture->IsDefaultTexture())
	{
		return false;
	}
#endif
	return Found.Brush.GetRenderingResource().IsValid();
}

void FBSUIStyle::LoadPortraits(const FString& Data)
{
	// One pair per distinct head or creature coat. Identical models may share an asset.
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *FPaths::Combine(Data, TEXT("portraits.txt"))))
	{
		return;
	}
	for (const FString& Line : Lines)
	{
		FString Key, Model;
		if (!Line.Split(TEXT(" "), &Key, &Model) || Key.IsEmpty() || Model.IsEmpty())
		{
			continue;
		}
		for (const TCHAR* Treatment : { TEXT("Painted_"), TEXT("Studio_") })
		{
			const FName Id(*(FString(Treatment) + Key));
			const FString Name = FString(TEXT("T_")) + Treatment + Model;
			FBSUIPiece& Face = Pieces.Add(Id);
			Face.Id = Id;
			Face.Group = TEXT("portrait");
			Face.Size = FVector2f(256.f, 256.f);
			Face.bMips = true;
			Face.Asset = FSoftObjectPath(FString(TEXT("/Game/BrokenSky/UI/Portraits/")) + Name + TEXT(".") + Name);
		}
	}
}

FName FBSUIStyle::HeroPortrait(FName RaceId, bool bFemale)
{
	auto& FaceCache = HeroFaces[(UBSUIUserSettings::Get()->bPaintedPortraits ? 2 : 0) + (bFemale ? 1 : 0)];
	if (const FName* Found = FaceCache.Find(RaceId))
	{
		return *Found;
	}
	const FName Kit(*FString::Printf(TEXT("portrait_%s_%s"), *RaceId.ToString().ToLower().Replace(TEXT(" "), TEXT("_")), bFemale ? TEXT("f") : TEXT("m")));
	return FaceCache.Add(RaceId, Portrait(Kit, HasPiece(Kit) ? Kit : FName(NAME_None)));
}

FName FBSUIStyle::Portrait(FName Identity, FName Fallback)
{
	if (!Identity.IsNone())
	{
		const FString Key = Identity.ToString();
		if (UBSUIUserSettings::Get()->bPaintedPortraits)
		{
			const FName Painted(*(FString(TEXT("Painted_")) + Key));
			if (HasPicture(Painted))
			{
				return Painted;
			}
		}
		const FName Studio(*(FString(TEXT("Studio_")) + Key));
		if (HasPicture(Studio))
		{
			return Studio;
		}
	}
	return Fallback;
}

bool FBSUIStyle::HasPicture(FName Id)
{
	if (Id.IsNone() || !Pieces.Contains(Id))
	{
		return false;
	}
	const FBSUIPiece& Found = Piece(Id);
	return Found.Source == EBSUIPieceSource::Asset || Found.Source == EBSUIPieceSource::File;
}

void FBSUIStyle::GetPieceIds(TArray<FName>& Out) const
{
	Pieces.GetKeys(Out);
}

FName FBSUIStyle::FirstDrawable(const TArray<FName>& Ids)
{
	for (const FName Id : Ids)
	{
		if (IsDrawable(Id))
		{
			return Id;
		}
	}
	return NAME_None;
}

FBSUIPiece& FBSUIStyle::Piece(FName Id)
{
	FBSUIPiece* Found = Pieces.Find(Id);
	if (!Found)
	{
		// Not in the manifest: remember it as a missing piece so it is said once and drawn as a box.
		FBSUIPiece Unknown;
		Unknown.Id = Id;
		Found = &Pieces.Add(Id, MoveTemp(Unknown));
	}
	if (Found->Source == EBSUIPieceSource::NotLoaded)
	{
		LoadPiece(*Found);
	}
	return *Found;
}

void FBSUIStyle::LoadPiece(FBSUIPiece& Piece)
{
	UTexture2D* Texture = nullptr;
	EBSUIPieceSource Source = EBSUIPieceSource::Missing;
	if (!bPretendMissing && (Piece.Asset.IsValid() || !Piece.File.IsEmpty()))
	{
		if (Piece.Asset.IsValid() && FPackageName::DoesPackageExist(Piece.Asset.GetLongPackageName()))
		{
			Texture = Cast<UTexture2D>(Piece.Asset.TryLoad());
			Source = EBSUIPieceSource::Asset;
		}
		if (!Texture && !Piece.File.IsEmpty())
		{
			const FString File = (Piece.Group == TEXT("notice") || Piece.Group == TEXT("items")) ? FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data"), Piece.File)
				: FPaths::Combine(KitDir, Piece.File);
			if (FPaths::FileExists(File))
			{
				Texture = LoadTextureFile(File, Piece.bMips, FName(*(FString(TEXT("T_UI_File_")) + Piece.Id.ToString())));
				Source = EBSUIPieceSource::File;
			}
		}
	}

	Piece.Brush = FSlateBrush();
	Piece.Brush.ImageSize = FVector2D(Piece.Size.X, Piece.Size.Y);
	Piece.Brush.DrawAs = ESlateBrushDrawType::Image;
	if (Texture)
	{
		Textures.Add(Texture);
		Piece.Brush.SetResourceObject(Texture);
		Piece.Source = Source;
		if (UBSUISettings::Get()->bDebugLog)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Interface: piece %s from %s"), *Piece.Id.ToString(), Source == EBSUIPieceSource::Asset ? TEXT("its asset") : TEXT("its file"));
		}
	}
	else
	{
		Piece.Source = EBSUIPieceSource::Missing;
		Piece.Brush.TintColor = FSlateColor(FallbackColor(Piece));
		if (!bSaidMissing)
		{
			// Said once: every other missing piece is in the state report (BSUIState).
			bSaidMissing = true;
			UE_LOG(LogBrokenSky, Warning, TEXT("Interface: no picture for piece '%s' (asset %s, file %s): it and any other missing piece is drawn as a plain box; BSUIState lists them"),
				*Piece.Id.ToString(), *Piece.Asset.GetLongPackageName(), *FPaths::Combine(KitDir, Piece.File));
		}
	}
}

FString FBSUIStyle::DescribeMissing() const
{
	FString Names;
	for (const auto& Pair : Pieces)
	{
		if (Pair.Value.Source == EBSUIPieceSource::Missing)
		{
			Names += (Names.IsEmpty() ? TEXT("") : TEXT(", ")) + Pair.Key.ToString();
		}
	}
	return Names;
}

UTexture2D* FBSUIStyle::LoadTextureFile(const FString& Path, bool bMips, FName Name)
{
	FImage Image;
	if (!FImageUtils::LoadImage(*Path, Image) || Image.SizeX <= 0 || Image.SizeY <= 0)
	{
		return nullptr;
	}
	Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);

	const int32 Width = Image.SizeX;
	const int32 Height = Image.SizeY;
	UTexture2D* Texture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8, MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), Name));
	if (!Texture)
	{
		return nullptr;
	}
	FTexturePlatformData* Platform = Texture->GetPlatformData();
	{
		FTexture2DMipMap& Mip = Platform->Mips[0];
		void* Target = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Target, Image.RawData.GetData(), static_cast<SIZE_T>(Width) * Height * 4);
		Mip.BulkData.Unlock();
	}
	if (bMips)
	{
		TArray<FColor> Level;
		Level.SetNumUninitialized(Width * Height);
		FMemory::Memcpy(Level.GetData(), Image.RawData.GetData(), static_cast<SIZE_T>(Width) * Height * 4);
		int32 LevelWidth = Width;
		int32 LevelHeight = Height;
		while (LevelWidth > 1 || LevelHeight > 1)
		{
			TArray<FColor> Next;
			int32 NextWidth = 0, NextHeight = 0;
			HalveImage(Level, LevelWidth, LevelHeight, Next, NextWidth, NextHeight);
			FTexture2DMipMap* Mip = new FTexture2DMipMap(NextWidth, NextHeight, 1);
			Platform->Mips.Add(Mip);
			Mip->BulkData.Lock(LOCK_READ_WRITE);
			void* Target = Mip->BulkData.Realloc(static_cast<int64>(NextWidth) * NextHeight * 4);
			FMemory::Memcpy(Target, Next.GetData(), static_cast<SIZE_T>(NextWidth) * NextHeight * 4);
			Mip->BulkData.Unlock();
			Level = MoveTemp(Next);
			LevelWidth = NextWidth;
			LevelHeight = NextHeight;
		}
	}
	Texture->SRGB = true;
	Texture->NeverStream = true;
	Texture->LODGroup = TEXTUREGROUP_UI;
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Clamp;
	Texture->Filter = bMips ? TF_Trilinear : TF_Bilinear;
	Texture->UpdateResource();
	return Texture;
}

void FBSUIStyle::CountPieces(int32& OutAssets, int32& OutFiles, int32& OutMissing, int32& OutNotLoaded) const
{
	OutAssets = OutFiles = OutMissing = OutNotLoaded = 0;
	for (const auto& Pair : Pieces)
	{
		switch (Pair.Value.Source)
		{
		case EBSUIPieceSource::Asset: ++OutAssets; break;
		case EBSUIPieceSource::File: ++OutFiles; break;
		case EBSUIPieceSource::Missing: ++OutMissing; break;
		default: ++OutNotLoaded; break;
		}
	}
}
