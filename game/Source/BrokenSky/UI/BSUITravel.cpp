// Fast travel in the interface (task travel-001): the signs on the map, the map opened at a sign with every destination
#include "Engine/World.h"
#include "BSGameState.h"
// on it, and the click that travels. The rules are UBSTravelSubsystem's; the prompt "Fast travel" is offered in
// GatherReach (BSUIQuests.cpp) and F opens this map (Interact, BSUIInteract.cpp).

#include "BSUISubsystem.h"
#include "BSHandWork.h"
#include "BSTravelSettings.h"
#include "BSTravelSubsystem.h"
#include "BSText.h"
#include "BSUISettings.h"
#include "BSUIStyle.h"
#include "BrokenSky.h"
#include "GameFramework/Character.h"

namespace
{
	/** The piece when UBSUISettings::ServiceMarkerPieces has none for UITravelService (it names it, for the map's legend). */
	const FName UITravelMarkPiece(TEXT("marker_service_travel"));
	const FName UITravelService(TEXT("travel"));
	const FName UITravelMapWindow(TEXT("map"));
}

bool UBSUISubsystem::IsTravelMark(const FBSUIMapMark& Mark)
{
	return Mark.Kind == 2 && Mark.Service == UITravelService;
}

void UBSUISubsystem::ShowTravelRefusal(const FString& Text)
{
	Model.TravelRefusal = Text;
	Model.TravelRefusalAt = Model.Now;
	ShowError(Text);
}

const FBSUIStyle* UBSUISubsystem::FindStyle() const
{
	return Style.IsValid() && Style->IsLoaded() ? Style.Get() : nullptr;
}

void UBSUISubsystem::GatherTravelMarks()
{
	ACharacter* Hero = GetHero();
	const UBSTravelSubsystem* Travel = Hero ? UBSTravelSubsystem::Get(Hero) : nullptr;
	// The map opened at a sign stays while he stands by it, alive; it closes when he walks away (the reach and some
	// slack), dies, or the sign is gone.
	if (!Model.TravelSign.IsNone())
	{
		const FBSTravelDestination* At = Travel ? Travel->SignInReach(Hero, nullptr, UBSTravelSettings::Get()->LeaveSlack) : nullptr;
		if (!Model.bMapOpen || !At || At->Id != Model.TravelSign || Model.Player.bDead)
		{
			if (Settings && Settings->bDebugLog)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("Interface: the map of the sign %s closes: %s"), *Model.TravelSign.ToString(),
					!Model.bMapOpen ? TEXT("the map was closed") : Model.Player.bDead ? TEXT("the hero died") : TEXT("the hero walked away from the sign"));
			}
			CloseTravelMap();
		}
	}
	if (!Travel)
	{
		return;
	}
	const bool bEvery = !Model.TravelSign.IsNone();
	const FName* Configured = UBSUISettings::Get()->ServiceMarkerPieces.Find(UITravelService);
	const FName Piece = Configured ? *Configured : UITravelMarkPiece;
	const bool bBossMark = ABSGameState::Rule(this, TEXT("wb_map"), 0) && ABSGameState::Rule(this, TEXT("wb_enabled"), 0);
	const bool bTerritory = ABSGameState::Rule(this, TEXT("capture"), 0) != 0;
	if (bBossMark || bTerritory)
	{
		// Fixed encounter location from places.json. This never implies a live spawn.
		FBSUIMapMark Boss;
		Boss.World = FVector2f(-33750.f, 15000.f);
		Boss.Kind = 2;
		Boss.Sign = EBSUIMapSign::Service;
		Boss.Piece = Piece;
		Boss.Key = TEXT("pl_grounded_rock");
		Boss.Name = bBossMark ? TEXT("Cragback") : TEXT("The Grounded Rock");
		Boss.Line = bBossMark ? BSLOC("World boss encounter at the Grounded Rock") : BSLOC("Guild territory");
		if (const auto* GS = Hero->GetWorld()->GetGameState<ABSGameState>(); bTerritory && GS)
		{
			Boss.More = GS->TerritoryOwner.IsEmpty() ? TEXT("Unclaimed") : GS->TerritoryOwner;
			if (ABSGameState::Rule(this, TEXT("territory_fund"), 0))
				Boss.More += FString::Printf(TEXT("  |  %lld silver"), GS->TerritorySilver);
		}
		Model.Marks.Add(MoveTemp(Boss));
	}
	for (const FBSTravelDestination& Destination : UBSTravelSubsystem::GetData().Destinations)
	{
		if (!Travel->IsSignHere(Destination.Id))
		{
			continue;
		}
		const bool bOpen = Travel->IsUnlocked(Hero, Destination.Id);
		if (!bOpen && !bEvery)
		{
			continue;
		}
		// A sign: a small marker as a service's, named by its place; on the map of a sign the ones he has not reached are
		// there too, faded, and the note says what a click does.
		FBSUIMapMark Mark;
		Mark.World = FVector2f(static_cast<float>(Destination.Sign.X), static_cast<float>(Destination.Sign.Y));
		Mark.Kind = 2;
		Mark.Sign = EBSUIMapSign::Service;
		Mark.Piece = Piece;
		Mark.Service = UITravelService;
		Mark.Key = Destination.Id;
		Mark.Name = Destination.Name;
		Mark.bDim = !bOpen;
		if (!bEvery)
		{
			Mark.Line = BSLOC("A signpost: fast travel from here to the places you have reached");
		}
		else if (Destination.Id == Model.TravelSign)
		{
			Mark.Line = BSLOC("You are here");
		}
		else if (bOpen)
		{
			Mark.Line = BSLOC("Click to travel here");
			if (Travel->Fare()) Mark.Line += FString::Printf(TEXT(" (%d silver)"), Travel->Fare());
		}
		else
		{
			Mark.Line = BSLOC("Not reached yet: walk to its signpost first");
		}
		Mark.More = Destination.Region.IsNone() ? FString() : RegionDisplayName(Destination.Region);
		Model.Marks.Add(MoveTemp(Mark));
	}
}

void UBSUISubsystem::OpenTravelMap(FName SignId)
{
	ACharacter* Hero = GetHero();
	const UBSTravelSubsystem* Travel = Hero ? UBSTravelSubsystem::Get(Hero) : nullptr;
	const FBSTravelDestination* At = Travel ? Travel->SignInReach(Hero) : nullptr;
	if (!Root.IsValid() || !At || At->Id != SignId)
	{
		return;
	}
	UBSHandWorkSubsystem::Do(Hero, TEXT("travel_sign"), FBSHandPlace(At->Sign, At->SignYaw));   // (his hand on the post: AN)
	if (!Model.bMapOpen)
	{
		SetWindowOpen(UITravelMapWindow, true);
	}
	else
	{
		// Open already (the M key): it becomes the map of the sign, at the whole zone.
		PinnedMapMark = NAME_None;
		ResetMapView();
		PlaySound(UBSTravelSettings::Get()->OpenSound);
	}
	Model.TravelSign = SignId;
	MarksGatheredAt = -1000.0;
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the map opens at the sign of %s (%s): every destination on it"), *SignId.ToString(), *At->Name);
}

void UBSUISubsystem::CloseTravelMap()
{
	if (Model.TravelSign.IsNone())
	{
		return;
	}
	if (Model.bMapOpen)
	{
		SetWindowOpen(UITravelMapWindow, false);
	}
	Model.TravelSign = NAME_None;
	MarksGatheredAt = -1000.0;
}

bool UBSUISubsystem::TravelToMark(const FBSUIMapMark& Mark)
{
	if (Model.TravelSign.IsNone() || !IsTravelMark(Mark) || !UBSTravelSubsystem::GetData().Find(Mark.Key))
	{
		return false;
	}
	ACharacter* Hero = GetHero();
	UBSTravelSubsystem* Travel = Hero ? UBSTravelSubsystem::Get(Hero) : nullptr;
	if (!Travel)
	{
		return false;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: a click on the map of the sign %s: travel to %s"), *Model.TravelSign.ToString(), *Mark.Key.ToString());
	// Refused (not reached yet, the sign he stands at, a fight): the red line says why and the map stays open.
	Travel->Travel(Hero, Mark.Key);
	return true;
}
