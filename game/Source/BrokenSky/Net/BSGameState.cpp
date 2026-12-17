#include "BSGameState.h"
#include "BrokenSky.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "Net/UnrealNetwork.h"

void ABSGameState::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	if (!HasAuthority() || !GetWorld()->IsGameWorld())
	{
		return;
	}
	// Only the host reads the operator's environment. Never read a join URL or a player profile.
	const FString Layout = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_TRACKER_LAYOUT"));
	if (Layout.IsEmpty())
	{
		return;
	}
	// Strict v1 format: 1:<1..5>:<0..12>. Reject signs, whitespace and partial numbers.
	if ((Layout.Len() == 5 || Layout.Len() == 6) && Layout.StartsWith(TEXT("1:"))
		&& Layout[2] >= '1' && Layout[2] <= '5' && Layout[3] == ':'
		&& Layout[4] >= '0' && Layout[4] <= '9'
		&& (Layout.Len() == 5 || (Layout[4] == '1' && Layout[5] >= '0' && Layout[5] <= '2')))
	{
		const int32 Gap = FCString::Atoi(*Layout + 4);
		TrackerLayout = static_cast<uint8>(1 + (Layout[2] - '1') * GapCount + Gap);
		UE_LOG(LogBrokenSky, Display, TEXT("Tracker plugin host: max_quests=%d gap=%.0f"), TrackerQuestLimit(), TrackerGap());
	}
	else
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Invalid BS_TRACKER_LAYOUT, using the default quest tracker"));
	}
}

void ABSGameState::OnRep_TrackerLayout()
{
	UE_LOG(LogBrokenSky, Display, TEXT("Tracker plugin client: max_quests=%d gap=%.0f"), TrackerQuestLimit(), TrackerGap());
}

void ABSGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ABSGameState, RealmName);
	DOREPLIFETIME(ABSGameState, TrackerLayout);
}

double ABSGameState::GetServerWorldTimeSeconds() const
{
	// (On the server, and in single player, the offset is never anything but nothing.)
	const UWorld* World = GetWorld();
	return World ? World->GetTimeSeconds() + ClockAhead : 0.0;
}

void ABSGameState::OnRep_ReplicatedWorldTimeSecondsDouble()
{
	// (Not the engine's: this is its whole work, done anew.)
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (bClockWaits && ClockFrame != GFrameCounter)
	{
		TakeClockWord(ClockWaiting);
	}
	ClockWaiting = ReplicatedWorldTimeSecondsDouble - World->GetTimeSeconds();
	ClockFrame = GFrameCounter;
	bClockWaits = true;
	if (ClockWords == 0)
	{
		ClockAhead = ClockWaiting;   // (the first word of all: there is nothing better yet)
	}
	ServerWorldTimeSecondsDelta = static_cast<float>(ClockAhead);
}

void ABSGameState::TakeClockWord(double Ahead)
{
	constexpr double ApartLeast = 0.1;
	constexpr int32 WordsFurtherOn = 3;
	constexpr int32 WordsFurtherBack = 10;
	constexpr int32 WordsMost = 250;
	if (ClockWords > 0)
	{
		const double Middle = ClockSum / ClockWords;
		const bool bFurtherOn = Ahead > Middle;
		if (FMath::Abs(Ahead - Middle) <= ApartLeast || (ClockApart > 0 && bFurtherOn != (ClockApartSum > Middle * ClockApart)))
		{
			ClockApart = 0;
			ClockApartSum = 0.0;
		}
		if (FMath::Abs(Ahead - Middle) > ApartLeast)
		{
			++ClockApart;
			ClockApartSum += Ahead;
		}
		if (ClockApart >= (bFurtherOn ? WordsFurtherOn : WordsFurtherBack))
		{
			ClockSum = ClockApartSum;
			ClockWords = ClockApart;
			ClockAhead = ClockSum / ClockWords;
			ClockApart = 0;
			ClockApartSum = 0.0;
			++ClockReadings;
			UE_LOG(LogBrokenSky, Display, TEXT("Online: the server's clock is read anew: %.2f s %s than this client had it"), FMath::Abs(ClockAhead - Middle), bFurtherOn ? TEXT("further on") : TEXT("further back"));
			return;
		}
	}
	ClockSum += Ahead;
	++ClockWords;
	if (ClockWords > WordsMost)
	{
		// (Half the weight of what was: a slow change is followed.)
		ClockSum *= 0.5 * WordsMost / ClockWords;
		ClockWords = WordsMost / 2;
	}
	ClockAhead += (ClockSum / ClockWords - ClockAhead) * 0.5;
}
