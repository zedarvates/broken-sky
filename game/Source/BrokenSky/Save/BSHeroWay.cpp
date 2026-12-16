#include "BSHeroWay.h"
#include "Net/BSOdycerIsolation.h"
#include "BSAIPlayerData.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSGlideComponent.h"
#include "BSHeroMovementComponent.h"
#include "BSHeroPawn.h"
#include "BSNetRealm.h"
#include "BSNetRequests.h"
#include "BSSavePlace.h"
#include "BSSaveSubsystem.h"
#include "BSUISettings.h"
#include "BrokenSky.h"
#include "Return/BSReturnSubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	/** No level reaches so far from its middle (10 km): a place beyond is a fault, and too far to ask the world about. */
	constexpr double FarthestCm = 1.0e6;

	const FName WayFacingKind(TEXT("hero.way"));

	/** Behind Highcrown's shut stair gate (SM_Highcrown_StairGate at 99907.7, -40877.8, yaw 77.15; light-005, build
	 *  3.3: the city above is closed): the ground past the gate up to the spire. Nobody may appear there, for there is no
	 *  way out on foot. */
	bool IsBehindShutGate(const FVector& Feet)
	{
		const FVector2D Gate(99907.7, -40877.8);
		const FVector2D Past = FVector2D(Feet.X, Feet.Y) - Gate;
		const double Way = FMath::DegreesToRadians(77.15 - 90.0);
		return Feet.Z > 19500.0 && Past.SizeSquared() < FMath::Square(20000.0) && (Past | FVector2D(FMath::Cos(Way), FMath::Sin(Way))) > 0.0;
	}

	FString LevelOf(const UWorld* World)
	{
		return World ? UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()) : FString();
	}
}

bool UBSHeroWaySubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient()) return false;
	const UWorld* World = Cast<UWorld>(Outer);
	return Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld();
}

TStatId UBSHeroWaySubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSHeroWaySubsystem, STATGROUP_Tickables);
}

void UBSHeroWaySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	RegisterOnce();
}

void UBSHeroWaySubsystem::RegisterOnce()
{
	static bool bDone = false;
	if (bDone)
	{
		return;
	}
	bDone = true;
	// His client: he came back to where he left. The engine's correction puts him there; which way he and the camera look
	// is his own machine's to say, so it is told.
	FBSNetRequests::HandleNotice(WayFacingKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		APlayerController* Own = World ? World->GetFirstPlayerController() : nullptr;
		ACharacter* Hero = Own ? IBSHeroPawn::CharacterOf(Own->GetPawn()) : nullptr;
		if (!Hero || !FMath::IsFinite(Args.Float(0)))
		{
			return;
		}
		const float Yaw = FRotator::NormalizeAxis(Args.Float(0));
		Hero->SetActorRotation(FRotator(0.f, Yaw, 0.f));
		if (IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero))
		{
			Body->SetFacingYaw(Yaw);
		}
		Own->SetControlRotation(FRotator(Own->GetControlRotation().Pitch, Yaw, 0.f));
		UE_LOG(LogBrokenSky, Display, TEXT("Way: he is back where he left, facing %.0f"), Yaw);
	});
}

void UBSHeroWaySubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (UBSNetRealm* Realm = UBSNetRealm::Get(this))
	{
		bKeepsRecords = true;
		LoadPlaces();
		Realm->RegisterSection(this, this, 900);   // (the last: the villages he has found are read by then)
	}
}

void UBSHeroWaySubsystem::LoadPlaces()
{
	FString Text;
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!FFileHelper::LoadFileToString(Text, *BSAIPlayerDataIO::DataPath(TEXT("places.json"))) || !FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Root) || !Root.IsValid()
		|| !Root->TryGetArrayField(TEXT("places"), Items))
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Way: no places read: the list of a player's heroes names no place"));
		return;
	}
	for (const TSharedPtr<FJsonValue>& Item : *Items)
	{
		const TSharedPtr<FJsonObject>* One = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Centre = nullptr;
		FString Id;
		FString Kind;
		double Radius = 0.0;
		if (!Item.IsValid() || !Item->TryGetObject(One) || !(*One)->TryGetStringField(TEXT("id"), Id) || !(*One)->TryGetArrayField(TEXT("cm"), Centre) || Centre->Num() < 2)
		{
			continue;
		}
		const FVector2D Point((*Centre)[0]->AsNumber(), (*Centre)[1]->AsNumber());
		const FName PlaceId(*Id);
		if (PlaceId == UBSUISettings::Get()->StartPlace)
		{
			StartCentre = Point;
		}
		// The hero list omits quest areas and places too small for a banner.
		if ((*One)->TryGetNumberField(TEXT("radius_cm"), Radius) && Radius >= UBSUISettings::Get()->PlaceBannerMinRadius
			&& !((*One)->TryGetStringField(TEXT("kind"), Kind) && Kind == TEXT("area")))
		{
			Places.Add({ PlaceId, Point, Radius });
		}
	}
}

bool UBSHeroWaySubsystem::FindStart(const ACharacter* Shape, FVector& OutCentre) const
{
	if (!Shape || !StartCentre.IsSet())
	{
		return false;
	}
	const UCapsuleComponent* Capsule = Shape->GetCapsuleComponent();
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	const UBSUISettings* Config = UBSUISettings::Get();
	FVector Ground;
	float Away = 0.f;
	bool bOpen = false;
	// The title's New Hero search, before there is a body to ignore. Keep the player start's facing.
	if (!UBSSaveSubsystem::FindOpenGroundNear(GetWorld(), nullptr, StartCentre.GetValue() + Config->StartOffset,
		HalfHeight, Capsule->GetScaledCapsuleRadius(), 2400.f, Ground, Away, bOpen) || !bOpen)
	{
		return false;
	}
	OutCentre = Ground + FVector(0., 0., HalfHeight + 3.f);
	return true;
}

void UBSHeroWaySubsystem::Keep(const APawn* Hero, const TCHAR* Why)
{
	UBSNetRealm* Realm = UBSNetRealm::Get(Hero);
	if (const APlayerController* Player = Realm ? Cast<APlayerController>(Hero->GetController()) : nullptr)
	{
		Realm->RequestSave(Player, Why);
	}
}

bool UBSHeroWaySubsystem::HearsOfHero(const APlayerController* Player, const APawn* Hero)
{
	return Player && Hero && Player->AcknowledgedPawn == Hero;
}

FVector UBSHeroWaySubsystem::FeetOf(const ACharacter* Hero)
{
	return Hero->GetActorLocation() - FVector(0.0, 0.0, Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
}

void UBSHeroWaySubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (!bKeepsRecords)
	{
		return;
	}
	for (auto It = Ways.CreateIterator(); It; ++It)
	{
		const ACharacter* Hero = It->Key.Get();
		if (!Hero)
		{
			It.RemoveCurrent();
			continue;
		}
		FWay& Way = It->Value;
		// The last ground he stood on, for a record written while he is in the air.
		if (Hero->GetCharacterMovement()->IsMovingOnGround())
		{
			Way.Ground = FeetOf(Hero);
			Way.Yaw = Hero->GetActorRotation().Yaw;
		}
		if (Way.bTell && HearsOfHero(Cast<APlayerController>(Hero->GetController()), Hero))
		{
			Way.bTell = false;
			FBSNetRequests::NotifyHero(Hero, WayFacingKind, FBSNetArgs().AddFloat(Way.TellYaw));
		}
	}
}

// ---------------------------------------------------------------------------------------------- his record

bool UBSHeroWaySubsystem::IsReadyFor(const FBSNetHeroRef& Hero) const
{
	// (His movement is the part that puts him anywhere on a server.)
	return Hero.Body->FindComponentByClass<UBSHeroMovementComponent>() && UBSCombatSubsystem::GetCombatOf(Hero.Body);
}

bool UBSHeroWaySubsystem::WriteHero(const FBSNetHeroRef& Hero, FJsonObject& Out) const
{
	const FWay* Way = Ways.Find(Hero.Body);
	if (!Way)
	{
		return false;
	}
	const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero.Body);
	const UBSGlideComponent* Glide = Hero.Body->FindComponentByClass<UBSGlideComponent>();
	FVector Feet = FeetOf(Hero.Body);
	float Yaw = Hero.Body->GetActorRotation().Yaw;
	if (Combat && Unit && Unit->IsDead())
	{
		FString ReviveName;
		Feet = Combat->FindRevivePoint(Hero.Body->GetActorLocation(), ReviveName);
	}
	else if (Hero.Body->GetCharacterMovement()->IsFalling() || (Glide && Glide->IsGliding()))
	{
		Feet = Way->Ground;
		Yaw = Way->Yaw;
	}
	Out.SetStringField(TEXT("level_name"), LevelOf(GetWorld()));
	Out.SetNumberField(TEXT("x"), FMath::RoundToDouble(Feet.X));
	Out.SetNumberField(TEXT("y"), FMath::RoundToDouble(Feet.Y));
	Out.SetNumberField(TEXT("z"), FMath::RoundToDouble(Feet.Z));
	Out.SetNumberField(TEXT("yaw"), FMath::RoundToDouble(FRotator::NormalizeAxis(Yaw)));
	return true;
}

void UBSHeroWaySubsystem::WriteListed(const FBSNetHeroRef& Hero, int32& Level, FString& Place) const
{
	// The smallest place he is in, as the banner names it.
	const FVector2D At(Hero.Body->GetActorLocation());
	const FPlace* Smallest = nullptr;
	for (const FPlace& Each : Places)
	{
		if ((!Smallest || Each.Radius < Smallest->Radius) && FVector2D::DistSquared(At, Each.Centre) <= FMath::Square(Each.Radius))
		{
			Smallest = &Each;
		}
	}
	if (Smallest)
	{
		Place = Smallest->Id.ToString();   // (between two places the list keeps the last one he was in)
	}
}

void UBSHeroWaySubsystem::StartHero(const FBSNetHeroRef& Hero)
{
	// He stands where the game starts a new hero: his last ground until he walks.
	BeginWay(Hero.Body);
}

UBSHeroWaySubsystem::FWay& UBSHeroWaySubsystem::BeginWay(ACharacter* Hero)
{
	FWay& Way = Ways.Add(Hero, FWay());
	Way.Ground = FeetOf(Hero);
	Way.Yaw = Hero->GetActorRotation().Yaw;
	return Way;
}

bool UBSHeroWaySubsystem::ReadHero(const FBSNetHeroRef& Hero, const FJsonObject& In, int32 SavedVersion)
{
	FWay& Way = BeginWay(Hero.Body);
	double X = 0.0;
	double Y = 0.0;
	double Z = 0.0;
	double Yaw = 0.0;
	FString Level;
	const bool bPlace = In.TryGetStringField(TEXT("level_name"), Level) && In.TryGetNumberField(TEXT("x"), X) && In.TryGetNumberField(TEXT("y"), Y) && In.TryGetNumberField(TEXT("z"), Z)
		&& FMath::IsFinite(X) && FMath::IsFinite(Y) && FMath::IsFinite(Z) && FVector(X, Y, Z).GetAbsMax() <= FarthestCm && Level == LevelOf(GetWorld());
	if (!In.TryGetNumberField(TEXT("yaw"), Yaw) || !FMath::IsFinite(Yaw))
	{
		Yaw = 0.0;
	}
	if (!bPlace)
	{
		// Worth keeping nobody out for: he stands where the game starts him.
		UE_LOG(LogBrokenSky, Warning, TEXT("Way: %s has no place in this level (his record's level is '%s'): he stays where it starts him"), *IBSHeroPawn::NameOf(Hero.Body), *Level);
		return true;
	}
	Place(Hero.Body, Way, FVector(X, Y, Z), static_cast<float>(FRotator::NormalizeAxis(Yaw)));
	return true;
}

void UBSHeroWaySubsystem::Place(ACharacter* Hero, FWay& Way, const FVector& Saved, float Yaw)
{
	const FString Name = IBSHeroPawn::NameOf(Hero);
	UBSReturnSubsystem* Return = UBSReturnSubsystem::Get(this);
	FBSSavePlace Found = FBSSavePlace::Find(GetWorld(), Hero, Name, Saved);
	if (!Found.bVillage && Return && IsBehindShutGate(Found.Ground))
	{
		Found.bVillage = true;
		Found.From = Found.Ground;
		Found.Why = TEXT("it lies behind Highcrown's shut stair gate");
	}
	if (Found.bVillage)
	{
		if (!Return->PutAtVillage(Hero, Found.From, Found.Why))
		{
			return;   // (said there; he stays where the game starts a hero)
		}
	}
	else
	{
		const float HalfHeight = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		// The server's own way of moving a player's hero: its check of his moves begins again from there.
		Hero->FindComponentByClass<UBSHeroMovementComponent>()->ServerPlace(Found.Ground + FVector(0.0, 0.0, HalfHeight + 3.0), Yaw);
		if (Found.bTrap && Return)
		{
			Return->WatchLoadedInTrap(Hero, Found.Why);
		}
	}
	Way.Ground = FeetOf(Hero);
	Way.Yaw = Hero->GetActorRotation().Yaw;
	Way.TellYaw = Way.Yaw;
	Way.bTell = true;
	UE_LOG(LogBrokenSky, Display, TEXT("Way: %s is back at x=%.0f y=%.0f z=%.0f, facing %.0f (saved at x=%.0f y=%.0f z=%.0f)"), *Name, Way.Ground.X, Way.Ground.Y, Way.Ground.Z, Way.Yaw, Saved.X, Saved.Y, Saved.Z);
}
