#include "BSOdycerHUD.h"
#include "BSProfessions.h"
#include "GameFramework/PlayerController.h"
#include "BSOdycerMode.h"
#include "BSOdycerMarket.h"
#include "UI/BSWestInput.h"
#include "BSText.h"
#include "AIPlayers/BSAIPlayerData.h"
#include "Dom/JsonObject.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
#include "BSOdycerDragProbe.inl"
#endif

namespace
{
	// The Odycer client has no local movement subsystem. Read the map label
	// and footprint once, then use only the last position acknowledged by Zig.
	FString OdycerHewnwoodLabel(const FVector& WorldFeet)
	{
		struct FHamlet
		{
			FString Name;
			FVector2D Centre = FVector2D::ZeroVector;
			double Radius = 0.;
		};
		static const FHamlet Hamlet = []() -> FHamlet
		{
			FString Error;
			const auto Root = BSAIPlayerDataIO::LoadJsonObject(BSAIPlayerDataIO::DataPath(TEXT("places.json")), Error);
			const TArray<TSharedPtr<FJsonValue>>* Places = nullptr;
			if (Root && Root->TryGetArrayField(TEXT("places"), Places))
			{
				for (const auto& Value : *Places)
				{
					const TSharedPtr<FJsonObject>* Row = nullptr;
					const TArray<TSharedPtr<FJsonValue>>* Point = nullptr;
					FString Id;
					FHamlet Place;
					if (Value->TryGetObject(Row) && (*Row)->TryGetStringField(TEXT("id"), Id) && Id == TEXT("pl_hewnwood") &&
						(*Row)->TryGetStringField(TEXT("name"), Place.Name) && !Place.Name.IsEmpty() &&
						(*Row)->TryGetArrayField(TEXT("cm"), Point) && Point->Num() == 2 &&
						(*Point)[0]->TryGetNumber(Place.Centre.X) && (*Point)[1]->TryGetNumber(Place.Centre.Y) &&
						(*Row)->TryGetNumberField(TEXT("radius_cm"), Place.Radius) && Place.Radius > 0.) return Place;
				}
			}
			UE_LOG(LogTemp, Warning, TEXT("Odycer HUD: missing or invalid pl_hewnwood in places.json"));
			return {};
		}();
		if (Hamlet.Radius > 0. && FVector2D::DistSquared(FVector2D(WorldFeet), Hamlet.Centre) <= FMath::Square(Hamlet.Radius))
			return FBSText::Tr(Hamlet.Name);
		return TEXT("Dawnglade");
	}
}

void ABSOdycerHUD::DrawHUD()
{
	Super::DrawHUD();
	ABSOdycerMode* Mode = GetWorld()->GetAuthGameMode<ABSOdycerMode>();
	if (!Mode || Mode->ActorHasTag(TEXT("CaldeiraView")) || !Mode->Zone.bLoaded || !Canvas || !GEngine) return;
	const float U = FMath::Clamp(Canvas->SizeY / 800.f, .75f, 2.f);
	const FLinearColor Ink(.009f, .021f, .037f, .90f);
	const FLinearColor Gold(1.f, .71f, .28f);
	const FLinearColor Mist(.62f, .86f, .95f);
	const FLinearColor White(.99f, .96f, .84f);
	const float Left = 25 * U;
	auto Label = [&](const FString& Text, float X, float Y, float Size, FLinearColor Color)
	{
		DrawText(Text, Color, X, Y, GEngine->GetMediumFont(), Size * U, false);
	};
	auto FitLabel = [&](const FString& Text, float X, float Y, float Size, float Width, FLinearColor Color)
	{
		float Measured, Height;
		GetTextSize(Text, Measured, Height, GEngine->GetMediumFont(), 1.f);
		Label(Text, X, Y, FMath::Min(Size, Width / FMath::Max(1.f, Measured)), Color);
	};
	const bool bReady = !Mode->ActorId.IsEmpty() && !Mode->bDone;
	const bool bFrenchCrypt = FBSText::GetLanguage() == TEXT("fr");
	if (bReady && !Mode->CryptCopy.IsEmpty())
	{
		const float W = 450 * U, L = (Canvas->SizeX - W) / 2.f;
		DrawRect(Ink,L,14*U,W,82*U);
		DrawRect(Gold,L,14*U,W,2*U);
		const auto& Dawn = Mode->Dawn;
		const bool TwoRooms = !Dawn.Phase.IsEmpty();
		FitLabel(TwoRooms ? Dawn.Title(bFrenchCrypt) : FString(bFrenchCrypt ? TEXT("CRYPTE DE L’AUBE") : TEXT("DAWN CRYPT")),
			L+16*U,24*U,1.15f,W-32*U,Gold);
		if (TwoRooms)
		{
			for (const auto& Pair : Mode->CryptUnits)
			{
				const auto& Hero = Pair.Value;
				if (Hero.Kind) continue;
				const FVector P = Project(Mode->Zone.Project(Hero.Feet)+FVector(0,0,205));
				if (P.Z <= 0) continue;
				const bool Mine = Pair.Key == Mode->ActorId;
				const FLinearColor Tint = Hero.Protection ? Gold : (Mine ? FLinearColor(.35f,1.f,.68f) : Mist);
				DrawRect(Ink,P.X-34*U,P.Y,68*U,8*U);
				DrawRect(Tint,P.X-32*U,P.Y+2*U,64*U*Hero.HP/100.f,4*U);
				if (!Hero.HP)
					Label(bFrenchCrypt ? TEXT("[R] Relever") : TEXT("[R] Revive"),P.X-36*U,P.Y-21*U,.86f,Gold);
				else if (Hero.Channel)
					DrawRect(Gold,P.X-32*U,P.Y+9*U,64*U*FMath::Min(1.f,Hero.Held/(Hero.Channel>2 ? 40.f : 50.f)),4*U);
				else if (Pair.Key==FBSOdycerDawn::CompanionId()) Label(TEXT("Hegga"),P.X-19*U,P.Y-20*U,.85f,Gold);
				else if (Mine) Label(bFrenchCrypt ? TEXT("Vous") : TEXT("You"),P.X-16*U,P.Y-20*U,.85f,Tint);
			}
			if (Dawn.Phase == TEXT("shield"))
			{
				for (int32 Side : {-1,1})
				{
					const FVector P = Project(Mode->Zone.Project(FVector(0,0,12000))+FVector(Side*350,0,150));
					const bool Lit = (Dawn.Lit & (Side>0 ? 1 : 2)) != 0;
					DrawRect(Ink,P.X-37*U,P.Y-3*U,74*U,24*U);
					Label(Lit ? (bFrenchCrypt ? TEXT("Allumé") : TEXT("Lit")) : TEXT("[E]"),P.X-22*U,P.Y,.95f,Lit ? Gold : Mist);
				}
			}
		}
		const auto* Target = Mode->CryptUnits.Find(Mode->CryptTarget);
		if (TwoRooms && !Target && !Dawn.bPaid)
		{
			const TCHAR* State = Mode->bCryptWon ? (bFrenchCrypt ? TEXT("Victoire") : TEXT("Victory")) :
				Dawn.Phase == TEXT("shield") ? (bFrenchCrypt ? TEXT("Bouclier actif") : TEXT("Shield active")) :
				Dawn.Phase == TEXT("gate") ? (bFrenchCrypt ? TEXT("Porte ouverte") : TEXT("Gate open")) :
				(bFrenchCrypt ? TEXT("Rassemblement") : TEXT("Assembling"));
			Label(State,L+16*U,56*U,1.f,Mist);
		}
		else if (Mode->bCryptWon)
		{
			Label(FString::Printf(TEXT("%s    +%d %s    +%d XP"), bFrenchCrypt ? TEXT("Victoire") : TEXT("Victory"),
				Mode->CryptGold,bFrenchCrypt ? TEXT("or") : TEXT("gold"),Mode->CryptXP),L+16*U,56*U,1.14f,Mist);
		}
		else if (Target)
		{
			const TCHAR* Name = Target->Kind == 2 ? (bFrenchCrypt ? TEXT("Gardien de l’aube") : TEXT("Dawn Keeper")) :
				(bFrenchCrypt ? TEXT("Sentinelle") : TEXT("Watchman"));
			Label(FString::Printf(TEXT("%s      %d / %d"), Name,Target->HP,Target->MaxHP),L+16*U,51*U,1.f,White);
			DrawRect(FLinearColor(.22f,.055f,.04f),L+16*U,78*U,W-32*U,7*U);
			DrawRect(FLinearColor(.95f,.25f,.095f),L+16*U,78*U,(W-32*U)*Target->HP/Target->MaxHP,7*U);
		}
		const float Y = Canvas->SizeY - 58*U;
		DrawRect(Ink,L,Y,W,40*U);
		const FString Hint = Mode->bCryptWon ? (bFrenchCrypt ? TEXT("Approchez du portail · [Y] Retour") : TEXT("Approach the portal · [Y] Return")) :
			(bFrenchCrypt ? TEXT("Flèches    [1] Compétence    [K] Sortir") : TEXT("Arrows    [1] Skill    [K] Leave"));
		FitLabel(Mode->CryptError.IsEmpty() ? (TwoRooms ? Dawn.Hint(bFrenchCrypt) : Hint) : Mode->CryptError,
			L+16*U,Y+10*U,1.f,W-32*U,Gold);
		return;
	}
	if (bReady && !Mode->bBagOpen && !BSProfessions::IsOpen(GetWorld()))
    {
        const int32 Nearby=Mode->NearbyRecipe();
        for (const auto& Site : Mode->ResourceSites)
        {
            const double M=FVector::Dist2D(Mode->Confirmed,Site.Point)/100.;
            if (M>22.) continue;
            const FVector Screen=Project(Mode->Zone.Project(Site.Point)+FVector(0,0,110));
            if (Screen.Z<=0 || Screen.X<75*U || Screen.X>Canvas->SizeX-75*U || Screen.Y<50*U || Screen.Y>Canvas->SizeY-75*U) continue;
            const bool Active=Site.Recipe==Nearby;
            const FLinearColor Tint=Site.Recipe<4 ? Gold : FLinearColor(.49f,1.f,.63f);
            const FString Title=FString::Printf(TEXT("%s%s  %.0f m"),Active?(bFrenchCrypt ? TEXT("[Maj+J] ") : TEXT("[Shift+J] ")):TEXT(""),Site.Label,M);
            float Width=0,Height=0;
            GetTextSize(Title,Width,Height,GEngine->GetMediumFont(),U);
            DrawRect(Ink,Screen.X-Width*.5f-6*U,Screen.Y-3*U,Width+12*U,Height+6*U);
            Label(Title,Screen.X-Width*.5f,Screen.Y,1.f,Tint);
        }
    }
	if (bReady && PlayerOwner && PlayerOwner->PlayerCameraManager)
	{
		// Project the same terrain-adjusted origin used by the local and remote models.
		TArray<FBox2f, TInlineAllocator<12>> Placed;
		auto Banner = [&](const FVector& Relative, const FString& Title, bool Local)
		{
			const FVector Head = Mode->Zone.Project(Relative) + FVector(0.,0.,208.);
			const FVector Point = Project(Head);
			if (Point.Z <= 0. || Point.Y < 36*U || Point.Y > Canvas->SizeY-85*U ||
				Point.X < 0. || Point.X >= Canvas->SizeX) return;
			const FVector Eye = PlayerOwner->PlayerCameraManager->GetCameraLocation();
			if (FVector::DistSquared(Eye, Head) > FMath::Square(3100.) ||
				GetWorld()->LineTraceTestByChannel(Eye, Head, ECC_Visibility)) return;
			float W, H;
			GetTextSize(Title, W, H, GEngine->GetMediumFont(), 1.f);
			const float Scale = FMath::Min(1.05f, 226.f / FMath::Max(W, 1.f)) * U;
			const float Width = W*Scale + 26*U, Height = H*Scale + 8*U;
			float X = Point.X - Width*.5f, Y = Point.Y - Height;
			if (X < 0 || X+Width > Canvas->SizeX) return;
			for (int32 N = 0; N < 4; ++N, Y -= Height+3*U)
			{
				if (Y < 12*U) return;
				const FBox2f Box(FVector2f(X,Y), FVector2f(X+Width,Y+Height));
				if (Placed.ContainsByPredicate([&](const FBox2f& Other){ return Other.Intersect(Box); })) continue;
				Placed.Add(Box);
				const FLinearColor Hue = Local ? Gold : Mist;
				DrawRect(Ink,X,Y,Width,Height);
				DrawRect(Hue,X+6*U,Y+Height-1*U,Width-12*U,1*U);
				DrawText(Title,Hue,X+13*U,Y+3*U,GEngine->GetMediumFont(),Scale,false);
				break;
			}
		};
		const int32 ActiveIndex = Mode->TitleIds.IndexOfByKey(Mode->ActiveTitle);
		if (Mode->TitleNames.IsValidIndex(ActiveIndex)) Banner(Mode->Display, Mode->TitleNames[ActiveIndex], true);
		for (const auto& Entry : Mode->PeerTitles)
			if (const FVector* Location = Mode->Peers.Find(Entry.Key)) Banner(*Location, Entry.Value, false);
	}
	const FString LocationName = bReady && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerHewnwood"))
		? OdycerHewnwoodLabel(Mode->Zone.Project(Mode->Confirmed)) : FString(TEXT("Dawnglade"));
	const FString Status = Mode->bDone ? BSLOCX("Connection closed", "west") : !bReady ? BSLOCX("Joining Dawnglade...", "west") :
		FString::Printf(TEXT("%s    /    %s  %d"), *LocationName, *BSLOCX("Nearby", "west"), Mode->Peers.Num());
	DrawRect(Ink, Left, Left, U * 238, U * 39);
	DrawRect(Mist, Left, Left, U * 3, U * 39);
	FitLabel(Status, Left + 14 * U, Left + 9 * U, 1.1f, 210.f, White);
	if (bReady && Mode->PlayerMaxHP)
	{
		const float W = 238 * U;
		const float L = (Canvas->SizeX - W) * .5f;
		const bool bHurt = FPlatformTime::Seconds() < Mode->HurtUntil;
		const FLinearColor Red(1.f, .28f, .18f);
		const bool bProgress = Mode->HeroLevelCap != 0;
		DrawRect(Ink, L, Left, W, (bProgress ? 82 : 45) * U);
		const FString Vitals = Mode->IsFallen() ? BSLOCX("Fallen  /  Returning to Dawnglade", "west") :
			FString::Printf(TEXT("%s     %u / %u"), *FBSText::Tr(BSLOC("Health")), Mode->PlayerHP, Mode->PlayerMaxHP);
		Label(Vitals, L + 12 * U, Left + 6 * U, Mode->IsFallen() ? .85f : 1.f, bHurt ? Red : White);
		DrawRect(Ink, L + 12 * U, Left + 31 * U, 214 * U, 6 * U);
		DrawRect(bHurt ? Red : FLinearColor(.19f, .83f, .58f), L + 12 * U, Left + 31 * U,
			214 * U * float(Mode->PlayerHP) / Mode->PlayerMaxHP, 6 * U);
		if (bProgress)
		{
			const bool bCapped = Mode->HeroLevel == Mode->HeroLevelCap;
			const FString Level = BSFMT("Level {Level}", { TEXT("Level"), int32(Mode->HeroLevel) });
			const FString Progress = bCapped
				? FString::Printf(TEXT("%s  /  %s"), *Level, *BSLOCX("Max level", "west"))
				: FString::Printf(TEXT("%s  /  %u / %u XP"), *Level, Mode->HeroXP, Mode->HeroNextXP);
			Label(Progress, L + 12 * U, Left + 43 * U, .94f, Gold);
			const float Fraction = bCapped ? 1.f : float(Mode->HeroXP) / Mode->HeroNextXP;
			DrawRect(Ink, L + 12 * U, Left + 68 * U, 214 * U, 5 * U);
			DrawRect(Gold, L + 12 * U, Left + 68 * U, 214 * U * Fraction, 5 * U);
		}
	}
	bool bOverlay = Mode->MarketWidget.IsValid() || Mode->bWorkshopWasOpen;
	bool bInspecting = false;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	bOverlay |= Mode->RulesPanel.IsValid();
	bInspecting = Mode->Inspector.IsValid();
#endif
	APlayerController* PC = GetOwningPlayerController();
	const bool bPanels = bReady && !Mode->TestDirection && (Mode->bBagOpen || Mode->bShopOpen || Mode->bPartyOpen || Mode->bFactionOpen || bInspecting);
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (bReady && !bOverlay && !bPanels && !Mode->bSheetOpen && !Mode->bFeatsOpen &&
		!Mode->FriendsPanel && !Mode->EveningPanel && !Mode->IsFallen() && Mode->CryptCopy.IsEmpty())
		Mode->Zone.Transit.Draw(*this, Canvas->SizeX, Canvas->SizeY, U);
#endif
	if (PC && !bOverlay)
	{
		if (bPanels && !PC->bShowMouseCursor)
		{
			PC->SetShowMouseCursor(true);
			PC->SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
			bPanelCursor = true;
		}
		else if (!bPanels && bPanelCursor)
		{
			PC->SetShowMouseCursor(false);
			PC->SetInputMode(FInputModeGameOnly());
			bPanelCursor = false;
		}
	}
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	static const bool bProbe = FParse::Param(FCommandLine::Get(), TEXT("BSOdycerDragTest")) &&
		FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) && FParse::Param(FCommandLine::Get(), TEXT("unattended"));
	if (bProbe && PC)
	{
		ProbeDrag(*Mode, *PC);
		PaintedPanels.Reset();
	}
#endif
	FVector2f Mouse;
	const bool bPointer = PC && !bOverlay && !bInspecting && PC->bShowMouseCursor && PC->GetMousePosition(Mouse.X, Mouse.Y);
	const bool bPress = bPointer && PC->WasInputKeyJustPressed(EKeys::LeftMouseButton);
	if (!bPointer || !PC->IsInputKeyDown(EKeys::LeftMouseButton) || bPress) HeldPanel = EPanel::None;
	if (Mode->MarketWidget) return;

	auto PanelOrigin = [&](EPanel Id, float X, float Y, float W, float H)
	{
		FVector2f Origin(X, Y);
		if (const auto* Saved = Positions.Find(Id)) Origin = *Saved * U;
		if (bPress && FBox2f(Origin, Origin + FVector2f(W, 32.f * U)).IsInside(Mouse))
		{
			HeldPanel = Id;
			Grab = Mouse - Origin;
		}
		if (HeldPanel == Id) Origin = Mouse - Grab;
		Origin.X = FMath::Clamp(Origin.X, 0.f, FMath::Max(0.f, Canvas->SizeX - W));
		Origin.Y = FMath::Clamp(Origin.Y, 0.f, FMath::Max(0.f, Canvas->SizeY - H));
		if (HeldPanel == Id) Positions.Add(Id, Origin / U);
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
		if (bProbe) PaintedPanels.Add(Id, Origin);
#endif
		return Origin;
	};
	if (bReady && !Mode->bBagOpen)
	{
		const bool bWest = FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField"));
		const bool bEntry = Mode->bPartyOpen && Mode->PartyIds.Num() == 4 && (FParse::Param(FCommandLine::Get(), TEXT("BSOdycerCrypt")) || FParse::Param(FCommandLine::Get(), TEXT("BSOdycerDawn")));
		const FString Hint = !bWest ? TEXT("[I] Inventory") : bFrenchCrypt
			? (bEntry ? TEXT("[I] Sac   [J] Hauts faits   [K] Crypte   [H] Marché") : TEXT("[I] Sac   [J] Hauts faits   [K] Métiers   [H] Marché"))
			: (bEntry ? TEXT("[I] Bag   [J] Achievements   [K] Crypt   [H] Market") : TEXT("[I] Bag   [J] Achievements   [K] Professions   [H] Market"));
		DrawRect(Ink, Left, Left + 44 * U, 405 * U, 32 * U);
		FitLabel(Hint, Left + 14 * U, Left + 50 * U, .94f, 377.f, Mist);
	}
	bool bReview = false;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	bReview = Mode->BagPanel.IsValid();
#endif
	if (bReady && Mode->bBagOpen && !bReview)
	{
		const float Top = Left + 46 * U;
		const int32 Size = ABSOdycerMode::BagPageSize;
		const int32 Start = Mode->BagPage * Size;
		const int32 Count = FMath::Clamp(Mode->BagRows.Num() - Start, 0, Size);
		const int32 Pages = FMath::Max(1, FMath::DivideAndRoundUp(Mode->BagRows.Num(), Size));
		const float Footer = Top + (54 + 27 * FMath::Max(Count, 1)) * U;
		DrawRect(Ink, Left, Top, 320 * U, Footer - Top + 60 * U);
		DrawRect(Gold, Left, Top, 320 * U, 2 * U);
		Label(FBSText::Upper(FBSText::Tr(BSLOC("Bag"))), Left + 15 * U, Top + 14 * U, 1.05f, Gold);
		if (!Mode->BagSilver.IsEmpty())
			Label(Mode->BagSilver + TEXT(" ") + FBSText::Tr(BSLOC("silver")), Left + 153 * U, Top + 15 * U, .92f, White);
		if (!Count)
			Label(Mode->BagSilver.IsEmpty() ? FString(BSLOCX("Loading...", "west")) : FBSText::Tr(BSLOC("Empty!")), Left + 15 * U, Top + 49 * U, 1.f, Mist);
		for (int32 Row = 0; Row < Count; ++Row)
		{
			const float RowY = Top + (45 + Row * 27) * U;
			const bool bSelected = Start + Row == Mode->BagCursor;
			if (bSelected)
			{
				DrawRect(FLinearColor(.26f, .15f, .04f, .9f), Left + 8 * U, RowY, 304 * U, 26 * U);
				DrawRect(Gold, Left + 8 * U, RowY, 3 * U, 26 * U);
			}
			else if (Row % 2 == 0) DrawRect(FLinearColor(.08f, .22f, .27f, .4f), Left + 8 * U, RowY, 304 * U, 26 * U);
			const FString& Item = Mode->BagRows[Start + Row];
			float Width, Height;
			GetTextSize(Item, Width, Height, GEngine->GetMediumFont(), 1.f);
			Label(Item, Left + 15 * U, RowY + 3 * U, FMath::Min(1.f, 288.f / FMath::Max(1.f, Width)), bSelected ? Gold : White);
		}
		if (Count)
		{
			const FString Action = Mode->BagConsumable[Mode->BagCursor] ? BSLOCX("Use", "west") :
				Mode->BagWorn[Mode->BagCursor] ? BSLOCX("Unequip", "west") : BSLOCX("Equip", "west");
			FitLabel(FString::Printf(TEXT("%s / %s   ·   [%s] %s   ·   [I] %s"),
				*FBSText::Tr(BSLOC("Up")), *FBSText::Tr(BSLOC("Down")), *FBSText::Tr(BSLOC("Enter")),
				*Action, *FBSText::Tr(BSLOC("Close"))), Left + 15 * U, Footer, .88f, 290.f, Mist);
			FitLabel(Mode->GearResult.IsEmpty() ? TEXT("* ") + FBSText::Tr(BSLOC("Worn")) : Mode->GearResult, Left + 15 * U, Footer + 23 * U, .88f, Pages > 1 ? 197 : 290.f, Gold);
			if (Pages > 1)
				Label(FString::Printf(TEXT("PgUp/Dn  %d/%d"), Mode->BagPage + 1, Pages), Left + 218 * U, Footer + 23 * U, .75f, Mist);
		}
	}
	bool bSlateVendor = false;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	bSlateVendor = Mode->HasVendorPanel();
#endif
	if (bReady && !bSlateVendor && !Mode->IsFallen() && !Mode->Vendor.Actor.IsEmpty())
	{
		const double DistanceCm = FVector::Dist2D(Mode->Confirmed, Mode->Vendor.Feet);
		const bool bInReach = BSOdycerMarket::InReach(DistanceCm);
		if (bInReach || Mode->QuestPhase == TEXT("completed"))
		{
			const FVector2f Vendor = PanelOrigin(EPanel::Vendor, Canvas->SizeX - 338 * U, 152 * U, 313 * U, (Mode->bShopOpen ? 194 : 43) * U);
			const float L = Vendor.X;
			const float T = Vendor.Y;
			DrawRect(Ink, L, T, 313 * U, (Mode->bShopOpen ? 194 : 43) * U);
			DrawRect(Gold, L, T, 313 * U, 2 * U);
			Label(FString::Printf(TEXT("%s%s    %.1f m"), bInReach ? TEXT("[B]  ") : TEXT(""),
				*Mode->Vendor.Name, DistanceCm / 100.), L + 15 * U, T + 11 * U, 1.05f, Gold);
			if (Mode->bShopOpen)
			{
				for (int32 I = 0; I < Mode->ShopRows.Num(); ++I)
					FitLabel(Mode->ShopRows[I], L + 15 * U, T + (45 + I * 26) * U, .98f, 283.f, White);
				FitLabel(TEXT("2 / 3 / 4   ") + FBSText::Tr(BSLOC("Buy")) + TEXT("     [X] ") + BSLOCX("Sell selected", "west"), L + 15 * U, T + 132 * U, .88f, 283.f, Mist);
				FitLabel(Mode->ShopResult, L + 15 * U, T + 159 * U, .88f, 283.f, Gold);
			}
		}
	}
	if (bReady && Mode->bPartyOpen)
	{
		const float W = 313 * U;
		const int32 Rows = Mode->PartyRows.Num();
		const float H = (62 + 26 * FMath::Max(Rows, 1) + 24) * U;
		const FVector2f Panel = PanelOrigin(EPanel::Party, Canvas->SizeX - W, Canvas->SizeY - H - 12 * U, W, H);
		const float L = Panel.X;
		const float T = Panel.Y;
		DrawRect(Ink, L, T, W, H);
		DrawRect(Gold, L, T, W, 2 * U);
		if (FParse::Param(FCommandLine::Get(),TEXT("BSOdycerDawn")))
			Label(bFrenchCrypt ? TEXT("[J] Butin en attente") : TEXT("[J] Pending loot"), L+140*U,T+11*U,.86f,Gold);
		Label(bFrenchCrypt ? TEXT("GROUPE") : TEXT("PARTY"), L + 15 * U, T + 11 * U, 1.05f, Gold);
		if (!Mode->PartyResult.IsEmpty())
			Label(Mode->PartyResult, L + 15 * U, T + 34 * U, .9f, FLinearColor(1.f, .28f, .18f));
		else if (!Rows)
			Label(Mode->bCryptInvited ? (bFrenchCrypt ? TEXT("Invitation reçue   [Y]") : TEXT("Invitation received   [Y]")) : (bFrenchCrypt ? TEXT("Aucun groupe") : TEXT("No party yet")), L + 15 * U, T + 34 * U, .98f, Mist);
		for (int32 I = 0; I < Rows; ++I)
			Label(Mode->PartyRows[I], L + 15 * U, T + (34 + I * 26) * U, .95f, White);
		const FString Prompt = Rows == 4 && (FParse::Param(FCommandLine::Get(),TEXT("BSOdycerCrypt")) || FParse::Param(FCommandLine::Get(),TEXT("BSOdycerDawn"))) ? (bFrenchCrypt ? TEXT("[K] Crypte de l’aube    [L] Quitter") : TEXT("[K] Dawn Crypt    [L] Leave")) :
			(bFrenchCrypt ? TEXT("Clic droit · [U] Inviter  [Y] Oui  [L] Quitter") : TEXT("Right-click · [U] Invite  [Y] Yes  [L] Leave"));
		FitLabel(Mode->CryptError.IsEmpty() ? Prompt : Mode->CryptError, L+15*U,T+(34+FMath::Max(1,Rows)*26)*U,.9f,W-25*U,Mist);
	}
	if (bReady && Mode->bFactionOpen)
	{
		const float W = 313 * U;
		const float H = 62 * U;
		const FVector2f Panel = PanelOrigin(EPanel::Faction, Canvas->SizeX - W, Canvas->SizeY - H - 12 * U, W, H);
		const float L = Panel.X;
		const float T = Panel.Y;
		DrawRect(Ink, L, T, W, H);
		DrawRect(Gold, L, T, W, 2 * U);
		Label(TEXT("[G]  FACTION"), L + 15 * U, T + 11 * U, 1.05f, Gold);
		if (!Mode->FactionResult.IsEmpty())
			Label(Mode->FactionResult, L + 15 * U, T + 34 * U, .9f, FLinearColor(1.f, .28f, .18f));
		else if (Mode->FactionId.IsEmpty())
			Label(TEXT("No faction data"), L + 15 * U, T + 34 * U, .98f, Mist);
		else
		{
			const FString Line = FString::Printf(TEXT("%s (%s)  standing %d"),
				*Mode->FactionId, *Mode->FactionName, Mode->FactionStanding);
			Label(Line, L + 15 * U, T + 34 * U, .98f, White);
		}
	}
	const auto* Mob = Mode->Zone.GetCreatures().Find(Mode->HewTarget);
	if (bReady && Mob)
	{
		const FVector Point = Project(Mode->Zone.CreatureViewPoint(Mode->HewTarget, Mob->Feet) + FVector(0., 0., 155.));
		if (Point.Z > 0. && Point.X > 12 * U && Point.X < Canvas->SizeX - 12 * U &&
			Point.Y > 12 * U && Point.Y < Canvas->SizeY - 112 * U)
		{
			for (int32 Side : {-1, 1})
			{
				const float EndX = Point.X + Side * 10 * U;
				DrawLine(Point.X, Point.Y, EndX, Point.Y - 9 * U, Ink, 7 * U);
				DrawLine(Point.X, Point.Y, EndX, Point.Y - 9 * U, Gold, 3 * U);
			}
		}
	}
	if (bReady && !Mode->IsFallen() && !Mode->LootTarget.IsEmpty() && !Mode->bPickup && !Mode->bLootPending)
	{
		const float X = Canvas->SizeX * .5f - 115 * U;
		const float Y = Canvas->SizeY - 151 * U;
		DrawRect(Ink, X, Y, 230 * U, 32 * U);
		const auto* Feet = Mode->LootPoints.Find(Mode->LootTarget);
		const FString Hint = Feet ? FString::Printf(TEXT("[F]  Loot Driftstone    %.1f m"),
			FVector::Dist(Mode->Confirmed, *Feet) / 100.) : TEXT("[F]  Loot Driftstone");
		Label(Hint, X + 12 * U, Y + 6 * U, .95f, Gold);
	}
	const bool bGuard = Mode->PrimarySkill == TEXT("sk_hew");
	const bool bSupport = (bGuard || Mode->PrimarySkill == TEXT("sk_dawn_spark")) && !Mode->bBagOpen && !Mode->bShopOpen &&
		!Mode->bSheetOpen && !Mode->bPartyOpen && !Mode->bFactionOpen && !Mode->bFeatsOpen &&
		!bOverlay && !Mode->FriendsPanel.IsValid() && !Mode->IsFallen() && !BSProfessions::IsOpen(GetWorld());
	const bool bSupporting = bSupport && !Mode->MendCast.IsEmpty();
	const auto* Patient = bSupport ? Mode->Peers.Find(bSupporting ? Mode->MendCast : Mode->MendTarget) : nullptr;
	if (bReady && Patient)
	{
		const FVector Point = Project(Mode->Zone.Project(*Patient) + FVector(0., 0., 158.));
		if (Point.Z > 0. && Point.X > 12 * U && Point.X < Canvas->SizeX - 12 * U &&
			Point.Y > 12 * U && Point.Y < Canvas->SizeY - 112 * U)
		{
			DrawRect(Ink, Point.X - 10 * U, Point.Y - 10 * U, 20 * U, 20 * U);
			if (bGuard)
			{
				DrawRect(Gold, Point.X - 7 * U, Point.Y - 7 * U, 14 * U, 10 * U);
				DrawRect(Gold, Point.X - 5 * U, Point.Y + 3 * U, 10 * U, 2 * U);
				DrawRect(Gold, Point.X - 2 * U, Point.Y + 5 * U, 4 * U, 2 * U);
			}
			else
			{
				const FLinearColor Heal(.36f, 1.f, .61f);
				DrawRect(Heal, Point.X - 7 * U, Point.Y - 2 * U, 14 * U, 4 * U);
				DrawRect(Heal, Point.X - 2 * U, Point.Y - 7 * U, 4 * U, 14 * U);
			}
		}
	}
	const bool bFeedback = Mode->bAwaitingBolt || FPlatformTime::Seconds() < Mode->FeedbackUntil;
	if (bReady && (Mob || bFeedback || bSupporting || Patient))
	{
		const float W = 328 * U;
		const float L = (Canvas->SizeX - W) * .5f;
		const float T = Canvas->SizeY - 112 * U;
		DrawRect(Ink, L, T, W, 90 * U);
		DrawRect(Gold, L, T, W, 2 * U);
		if (Mob)
		{
			const double Range = FVector::Dist(Mode->Confirmed, Mob->Feet) / 100.;
			Label(FString::Printf(TEXT("Driftstone   Lv %u     %.1f m     %u / %u HP"),
				uint32(Mob->Level), Range, Mob->Health, Mob->Maximum), L + 14 * U, T + 10 * U, 1.f, White);
			DrawRect(Ink, L + 14 * U, T + 35 * U, 300 * U, 6 * U);
			DrawRect(FLinearColor(.91f, .26f, .15f), L + 14 * U, T + 35 * U, 300 * U * float(Mob->Health) / Mob->Maximum, 6 * U);
			const FString Hint = Mode->PrimarySkill.IsEmpty() ? TEXT("[Tab] Target") :
				FString::Printf(TEXT("[Tab] Target     [1] %s"), Mode->PrimaryName());
			Label(Hint, L + 14 * U, T + 44 * U, .94f, Mist);
		}
		if (Mode->bAwaitingBolt)
		{
			const float Fraction = FMath::Clamp(float((FPlatformTime::Seconds() - Mode->BoltStart) / 1.5), 0.f, 1.f);
			const float Row = T + (Mob ? 65 : 35) * U;
			Label(Fraction < 1.f ? TEXT("Casting Rune Bolt") : TEXT("Awaiting impact"), L + 14 * U, Row, .98f, Gold);
			DrawRect(Ink, L + 175 * U, Row + 6 * U, 139 * U, 6 * U);
			DrawRect(Gold, L + 175 * U, Row + 6 * U, 139 * U * Fraction, 6 * U);
		}
		else if (bSupporting)
		{
			const float Row = T + (Mob ? 65 : 35) * U;
			const float Fraction = Mode->MendStarted > 0. ? FMath::Clamp(float((FPlatformTime::Seconds() - Mode->MendStarted) / (bGuard ? 3. : 2.)), 0.f, 1.f) : 0.f;
			const FString Action = bGuard ? (bFrenchCrypt ? TEXT("Garde · 3 m") : TEXT("Guard · 3 m")) : FBSText::Tr(TEXT("Mending Light"));
			FitLabel(Action, L + 14 * U, Row, .9f, 155.f, Gold);
			DrawRect(Mist, L + 175 * U, Row + 6 * U, 139 * U * (bGuard ? 1.f - Fraction : Fraction), 6 * U);
		}
		else if (bFeedback) FitLabel(Mode->HewResult, L + 14 * U, T + (Mob ? 65 : 35) * U, .98f, 300.f, Gold);
		else if (Patient)
		{
			const FString Action = bGuard ? (bFrenchCrypt ? TEXT("[T] Garde · 3 m") : TEXT("[T] Guard · 3 m")) :
				FString(TEXT("[2] ")) + FBSText::Tr(TEXT("Mending Light"));
			const FString Help = FString::Printf(TEXT("[V] %s    %s    %.1f m"),
				bFrenchCrypt ? TEXT("Cible") : TEXT("Target"), *Action,
				FVector::Dist(*Patient, Mode->Confirmed) / 100.);
			FitLabel(Help, L + 14 * U, T + (Mob ? 65 : 35) * U, .92f, 300.f, Mist);
		}
	}
	if (!bReady || !Mode->bWelcome || Mode->QuestPhase.IsEmpty()) return;
	const bool bComplete = Mode->QuestPhase == TEXT("completed");
	const bool bOffered = Mode->QuestPhase == TEXT("offered");
	const FVector2f Quest = PanelOrigin(EPanel::Quest, Canvas->SizeX - 338 * U, Left, 313 * U, 109 * U);
	const float X = Quest.X;
	const float Y = Quest.Y;
	DrawRect(Ink, X, Y, U * 313, U * 109);
	DrawRect(Gold, X, Y, U * 313, U * 2);
	const bool bHunt = bComplete && Mode->FirstVictory == TEXT("active");
	const bool bWon = bComplete && Mode->FirstVictory == TEXT("completed");
	const bool bField = bHunt || bWon;
	const FString Heading = bHunt ? FBSText::Tr(TEXT("The West Field")) :
		bComplete ? BSLOCX("Quest complete", "west") : FBSText::Tr(BSLOC("Quest"));
	FitLabel(FBSText::Upper(Heading), X + 16 * U, Y + 12 * U, .85f, 281.f, Gold);
	const FString Title = bField ? FBSText::Tr(TEXT("Driftstone")) + (bWon ? TEXT("   1/1") : TEXT("   0/1")) :
		FBSText::Tr(TEXT("The Reeve's Welcome"));
	FitLabel(Title, X + 16 * U, Y + 34 * U, 1.35f, 281.f, White);
	// Follow a confirmed live creature when in sight. Otherwise point back to the camp.
	FVector Delta = Mode->QuestPoint - Mode->Confirmed;
	if (bHunt)
	{
		if (Mob) Delta = Mob->Feet - Mode->Confirmed;
		else
		{
			double Nearest = TNumericLimits<double>::Max();
			for (const auto& Pair : Mode->Zone.GetCreatures())
			{
				const FVector Candidate = Pair.Value.Feet - Mode->Confirmed;
				if (Candidate.SizeSquared() < Nearest)
				{
					Nearest = Candidate.SizeSquared();
					Delta = Candidate;
				}
			}
		}
	}
	const double Distance = Delta.Size() / 100.;
	if (bComplete && !bHunt)
	{
		const FString Summary = bWon ? FBSText::Tr(BSLOC("Rewards")) + TEXT("  ·  ") + Mode->RewardSummary :
			Mode->RewardSummary;
		FitLabel(Summary, X + 16 * U, Y + 73 * U, .98f, 281.f, Mist);
	}
	else
	{
		if (bHunt)
		{
			const FString Help = Patient
				? (bGuard ? (bFrenchCrypt ? TEXT("Protégez un combattant, même sans groupe") : TEXT("Guard a fighter, even without a party")) :
					(bFrenchCrypt ? TEXT("Soignez un combattant blessé, même sans groupe") : TEXT("Heal a wounded fighter, even without a party")))
				: (bFrenchCrypt ? TEXT("Maera · Vaincre seul ou aider sans groupe") :
					FBSText::Tr(TEXT("Maera · Defeat it solo or help without a party")));
			FitLabel(Help, X + 16 * U, Y + 60 * U, .86f, 240.f, Mist);
			FString Hint = FString::Printf(TEXT("%.1f m"), Distance);
			if (!Mode->Zone.GetCreatures().IsEmpty())
				Hint += Patient ? (bGuard ? (bFrenchCrypt ? TEXT("    [V] Cible   [T] Garde") : TEXT("    [V] Target   [T] Guard")) :
					(bFrenchCrypt ? TEXT("    [V] Cible   [2] Soin") : TEXT("    [V] Target   [2] Heal"))) :
					(Mob && !Mode->PrimarySkill.IsEmpty() ? TEXT("    [1]") : TEXT("    [Tab]"));
			else if (Distance < 10.)
				Hint = bFrenchCrypt ? TEXT("Attendez son retour") : FBSText::Tr(TEXT("Wait for a Driftstone"));
			FitLabel(Hint, X + 16 * U, Y + 82 * U, .9f, 240.f, White);
		}
		else
		{
			const FString& Target = Mode->Contacts[bOffered ? 0 : 1].Name;
			if (Target.IsEmpty())
			{
				Label(TEXT("Contact unavailable"), X + 16 * U, Y + 73 * U, 1.f, Mist);
				return;
			}
			FString Hint = FString::Printf(TEXT("%s    %.1f m"), *Target, Distance);
			if (Distance <= 3.)
			{
				const auto* Drop = Mode->LootPoints.Find(Mode->LootTarget);
				const bool bWest = FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField"));
				const auto Action = BSWestInput::Resolve(bWest, false, Mode->bPickup || Mode->bLootPending || Mode->bInteract,
					Drop && FVector::DistSquared(*Drop, Mode->Confirmed) <= FMath::Square(250.),
					Mode->NearbyRecipe() != INDEX_NONE, Delta.SizeSquared2D() <= FMath::Square(250.));
				const TCHAR* Keys = Action == BSWestInput::EAction::Interact ? TEXT("[F/E]  ") : TEXT("[E]  ");
				Hint = Keys + BSFMT("Talk to {Name}", { TEXT("Name"), Target });
			}
			FitLabel(Hint, X + 16 * U, Y + 73 * U, 1.f, 240.f, Mist);
		}
		if (Distance > 3.f)
		{
			// Fixed north-facing camera. Project east to the right, south down.
			const FVector2D Axis = FVector2D(Delta.Y, Delta.X).GetSafeNormal();
			const FVector2D Across(-Axis.Y, Axis.X);
			const FVector2D Center(X + 278 * U, Y + 82 * U);
			const FVector2D Tip = Center + Axis * (12 * U);
			for (int32 Sign : {-1, 1})
			{
				const FVector2D Tail = Center - Axis * (9 * U) + Across * (9 * U * Sign);
				DrawLine(Tail.X, Tail.Y, Tip.X, Tip.Y, Gold, 2.5f * U);
			}
		}
	}
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (Mode->bResumeProbe && Captured == 0 && Mode->ReadyAt > 0. &&
		FPlatformTime::Seconds() - Mode->ReadyAt >= 10. && !FScreenshotRequest::IsScreenshotRequested())
	{
		const FString File = FPaths::Combine(FPaths::ScreenShotDir(), TEXT("Dawnglade-resumed.png"));
		FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(File), bReview, false);
		++Captured;
		UE_LOG(LogTemp, Display, TEXT("SkyClient resume frame requested"));
	}
	if (Mode->TestDirection == -1 && !Mode->Peers.IsEmpty() &&
		((Captured == 0 && Mode->Sequence >= 60) || (Captured == 1 && Mode->Sequence >= 1300)) &&
		FParse::Param(FCommandLine::Get(), TEXT("BSOdycerFrames")) && !FScreenshotRequest::IsScreenshotRequested())
	{
		const FString File = FPaths::Combine(FPaths::ScreenShotDir(), Captured == 0 ? TEXT("Dawnglade-peer.png") : TEXT("Dawnglade-peer-late.png"));
		FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(File), false, false);
		++Captured;
		UE_LOG(LogTemp, Display, TEXT("SkyClient peer frame requested at sequence %d"), Mode->Sequence);
	}
	if (Mode->TestDirection == 1 && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerFrames")) &&
		!FScreenshotRequest::IsScreenshotRequested() && Captured < 4)
	{
		const bool bRanged = Mode->IsRangedPrimary();
		const bool bMidpoint = Mode->bHewProbe ? Mob && Mob->Health < Mob->Maximum &&
			(!Mode->IsRuneBolt() || !Mode->bAwaitingBolt) &&
			(!Mode->IsTwinCut() || (Mode->NextHew > 0. && Mode->NextHew - FPlatformTime::Seconds() <= .7)) &&
			(!bRanged || Mode->FrameShotUntil - FPlatformTime::Seconds() <= .95) :
			FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField"))
			? Mode->Confirmed.X > 14400 && FMath::Abs(Mode->Confirmed.Y + 8125.) < 150.
			: Mode->Confirmed.Y > 6000;
		const bool bFrame = Captured == 0 ? Mode->Zone.PreviewStart > 0. && FPlatformTime::Seconds() - Mode->Zone.PreviewStart >= 12. && !Mode->Peers.IsEmpty() :
			Captured == 1 ? bMidpoint : Captured == 2 ? !bOffered && Distance < 2.85 :
			bComplete && Mode->bBagOpen && Mode->BagProofUntil > 0.;
		if (bFrame)
		{
			if (Captured == 1 && Mode->bHewProbe && Mob && bRanged)
			{
				const FVector Target = Project(Mode->Zone.CreatureViewPoint(Mode->HewTarget, Mob->Feet) + FVector(0., 0., 155.));
				if (Target.Z > 0. && Target.X > Canvas->SizeX * .25 && Target.X < Canvas->SizeX * .75 &&
					Target.Y > 85 * U && Target.Y < Canvas->SizeY - 112 * U)
					UE_LOG(LogTemp, Display, TEXT("SkyClient target framed %.1f %.1f"), Target.X, Target.Y);
			}
			const FString File = FPaths::Combine(FPaths::ScreenShotDir(), FString::Printf(TEXT("Dawnglade-%d.png"), ++Captured));
			FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(File), false, false);
			UE_LOG(LogTemp, Display, TEXT("SkyClient frame %d requested at sequence %d"), Captured, Mode->Sequence);
		}
	}
#endif
}
