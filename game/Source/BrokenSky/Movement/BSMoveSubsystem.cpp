#include "BSMoveSubsystem.h"
#include "Net/BSOdycerIsolation.h"
#include "BSHeroCharacter.h"
#include "BSCameraCheats.h"
#include "BSMoveCheats.h"
#include "BSNpcSettings.h"
#include "BSNpcSubsystem.h"
#include "BrokenSky.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

UBSMoveSubsystem* UBSMoveSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSMoveSubsystem>() : nullptr;
}

bool UBSMoveSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UBSMoveSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	UBSMoveCheats::RegisterWithCheatManagers(&InWorld);
	UBSCameraCheats::RegisterWithCheatManagers(&InWorld);
	// A dedicated server reads the zone's waters before anybody comes: the first hero's first look for water read them in
	// his tick, 55 ms in which the whole realm stood still (online piece T). A player's own game reads them as before.
	if (IsRunningDedicatedServer())
	{
		EnsureWaters();
	}
}

void UBSMoveSubsystem::EnsurePlaces() const
{
	if (bPlacesLoaded)
	{
		return;
	}
	bPlacesLoaded = true;

	// The same file the people read (places.json of the design, copied into the game's data folder).
	const UBSNpcSettings* Settings = UBSNpcSettings::Get();
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), Settings->DataFolder, Settings->PlacesFile);
	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Glide: no places from %s: a glide's report names no place"), *Path);
		return;
	}
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (!Root->TryGetArrayField(TEXT("places"), List))
	{
		return;
	}
	for (const TSharedPtr<FJsonValue>& Value : *List)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Point = nullptr;
		if (!Value->TryGetObject(Object) || !(*Object)->TryGetArrayField(TEXT("cm"), Point) || Point->Num() < 2)
		{
			continue;
		}
		FPlace Place;
		Place.Id = FName(*(*Object)->GetStringField(TEXT("id")).ToLower());
		(*Object)->TryGetStringField(TEXT("name"), Place.Name);
		Place.Pos = FVector2D((*Point)[0]->AsNumber(), (*Point)[1]->AsNumber());
		double Radius = 0.0;
		(*Object)->TryGetNumberField(TEXT("radius_cm"), Radius);
		Place.Radius = static_cast<float>(Radius);
		if (!Place.Id.IsNone() && Place.Radius > 0.f)
		{
			Places.Add(Place);
		}
	}
}

FName UBSMoveSubsystem::PlaceAt(const FVector& LevelPoint, FString* OutName) const
{
	EnsurePlaces();
	// The design's points are the zone's own; on a test level the people's fit says where each place was drawn.
	const UBSNpcSubsystem* People = UBSNpcSubsystem::Get(this);
	const FVector2D Point(LevelPoint.X, LevelPoint.Y);
	const FPlace* Best = nullptr;
	double BestDistance = 0.0;
	for (const FPlace& Place : Places)
	{
		const FVector2D At = People ? People->DesignToLevel(Place.Pos) : Place.Pos;
		const double Distance = FVector2D::Distance(At, Point);
		if (Distance <= Place.Radius && (!Best || Distance < BestDistance))
		{
			Best = &Place;
			BestDistance = Distance;
		}
	}
	if (OutName)
	{
		*OutName = Best ? Best->Name : FString();
	}
	return Best ? Best->Id : FName();
}

void UBSMoveSubsystem::NotifyGlideBegan(ACharacter* Hero, const FVector& Location, FName PlaceId)
{
	++GlidesBegun;
	// The player's own glides are always in the log; the crowd's only on request.
	if (Hero && Hero->IsPlayerControlled())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Glide began: %s at x=%.0f y=%.0f z=%.0f place=%s"), *IBSHeroPawn::NameOf(Hero),
			Location.X, Location.Y, Location.Z, PlaceId.IsNone() ? TEXT("none") : *PlaceId.ToString());
	}
	OnGlideBegan.Broadcast(Hero, Location, PlaceId);
}

void UBSMoveSubsystem::NotifyGlideEnded(const FBSGlideReport& Report)
{
	++GlidesEnded;
	if (Report.Reason == EBSGlideEnd::Landed)
	{
		++GlidesLanded;
	}
	if (Report.Hero && Report.Hero->IsPlayerControlled())
	{
		const float Metres = Report.TrackLength / 100.f;
		const float Down = Report.Drop / 100.f;
		UE_LOG(LogBrokenSky, Display,
			TEXT("Glide ended: %s %s at x=%.0f y=%.0f z=%.0f place=%s | from x=%.0f y=%.0f z=%.0f place=%s | %.1f s, %.0f m over the ground, %.1f m down, ratio %.1f to 1, mean sink %.2f m/s, mean speed %.1f m/s"),
			*IBSHeroPawn::NameOf(Report.Hero), UBSGlideComponent::EndWord(Report.Reason), Report.EndLocation.X, Report.EndLocation.Y, Report.EndLocation.Z,
			Report.EndPlace.IsNone() ? TEXT("none") : *Report.EndPlace.ToString(),
			Report.StartLocation.X, Report.StartLocation.Y, Report.StartLocation.Z,
			Report.StartPlace.IsNone() ? TEXT("none") : *Report.StartPlace.ToString(),
			Report.Seconds, Metres, Down, Down > 0.01f ? Metres / Down : 0.f,
			Report.Seconds > 0.01f ? Down / Report.Seconds : 0.f, Report.Seconds > 0.01f ? Metres / Report.Seconds : 0.f);
	}
	OnGlideEnded.Broadcast(Report);
}
