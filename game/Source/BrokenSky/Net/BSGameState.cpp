#include "BSGameState.h"
#include "TimerManager.h"
#include "BSCombatSubsystem.h"
#include "BSNetRequests.h"
#include "BSSky.h"
#include "BSSun.h"
#include "BrokenSky.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"

namespace BSWorldCycleInternal
{
	const FName KindCycle(TEXT("world.cycle"));
	const FName KindWeather(TEXT("world.weather"));

	float WrapHour(double Hour)
	{
		double W = FMath::Fmod(Hour, 24.0);
		if (W < 0.0)
		{
			W += 24.0;
		}
		return static_cast<float>(W);
	}
}

void ABSGameState::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	if (!HasAuthority() || !GetWorld()->IsGameWorld())
	{
		return;
	}
	// Only the host reads the operator's environment. Never read a join URL or a player profile.
	const FString Layout = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_TRACKER_LAYOUT"));
	if (!Layout.IsEmpty())
	{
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

	// Optional server-authoritative day/night cycle startup (Mission M9). Off by default so fixed-sun baselines stay unchanged.
	const FString EnvCycle = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_DAY_NIGHT"));
	const bool bWantCycle = FParse::Param(FCommandLine::Get(), TEXT("BSDayNight")) || EnvCycle == TEXT("1") || EnvCycle.Equals(TEXT("true"), ESearchCase::IgnoreCase);
	if (bWantCycle)
	{
		float StartHour = 14.5f;
		float DayLen = 2400.f;
		FParse::Value(FCommandLine::Get(), TEXT("BSTimeOfDay="), StartHour);
		FParse::Value(FCommandLine::Get(), TEXT("BSDayLength="), DayLen);
		WorldCycle.bEnabled = true;
		WorldCycle.AnchorTimeOfDay = BSWorldCycleInternal::WrapHour(StartHour);
		WorldCycle.AnchorServerSeconds = GetServerWorldTimeSeconds();
		WorldCycle.DayLengthSeconds = FMath::Max(DayLen, 0.f);
		FString WeatherArg;
		EBSWeatherKind ParsedWeather = EBSWeatherKind::Clear;
		if (FParse::Value(FCommandLine::Get(), TEXT("BSWeather="), WeatherArg) && ParseWeather(WeatherArg, ParsedWeather))
		{
			WorldCycle.Weather = static_cast<uint8>(ParsedWeather);
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSWorldCycle host: enabled hour=%.2f day_len=%.1fs weather=%s"),
			WorldCycle.AnchorTimeOfDay, WorldCycle.DayLengthSeconds, WeatherName(GetWorldWeather()));
	}
}

void ABSGameState::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		LoadWorldRules();
		GetWorld()->GetTimerManager().SetTimer(RealmEffectsTimer, this, &ABSGameState::UpdateRealmEffects, 5.f, true);
	}
	RegisterWorldCycleOnce();
	if (WorldCycle.bEnabled)
	{
		ApplyWorldCycleToSky();
	}
}

void ABSGameState::SetRealmTracker(bool bEnabled, int32 Limit, int32 Gap)
{
	check(HasAuthority() && Limit >= 1 && Limit <= 5 && Gap >= 0 && Gap < GapCount);
	TrackerLayout = bEnabled ? static_cast<uint8>(1 + (Limit - 1) * GapCount + Gap) : 0;
	ForceNetUpdate();
}

void ABSGameState::OnRep_TrackerLayout()
{
	UE_LOG(LogBrokenSky, Display, TEXT("Tracker plugin client: max_quests=%d gap=%.0f"), TrackerQuestLimit(), TrackerGap());
}

void ABSGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ABSGameState, RealmName);
	DOREPLIFETIME(ABSGameState, bAllowDoubleJump);
	DOREPLIFETIME(ABSGameState, bAllowDash);
	DOREPLIFETIME(ABSGameState, bAllowSprint);
	DOREPLIFETIME(ABSGameState, WorldRules);
	DOREPLIFETIME(ABSGameState, bRuleWindow);
	DOREPLIFETIME(ABSGameState, TerritoryOwner);
	DOREPLIFETIME(ABSGameState, TerritorySilver);
	DOREPLIFETIME(ABSGameState, TrackerLayout);
	DOREPLIFETIME(ABSGameState, WorldCycle);
}

float ABSGameState::GetWorldTimeOfDay() const
{
	if (!WorldCycle.bEnabled)
	{
		return -1.f;
	}
	if (WorldCycle.DayLengthSeconds <= 0.f)
	{
		return BSWorldCycleInternal::WrapHour(WorldCycle.AnchorTimeOfDay);
	}
	const double Elapsed = FMath::Max(0.0, GetServerWorldTimeSeconds() - WorldCycle.AnchorServerSeconds);
	const double Hours = static_cast<double>(WorldCycle.AnchorTimeOfDay) + (Elapsed / static_cast<double>(WorldCycle.DayLengthSeconds)) * 24.0;
	return BSWorldCycleInternal::WrapHour(Hours);
}

void ABSGameState::SetWorldCycle(bool bInEnabled, float InHour, float InDayLengthSeconds)
{
	if (!HasAuthority())
	{
		return;
	}
	WorldCycle.bEnabled = bInEnabled;
	WorldCycle.AnchorTimeOfDay = BSWorldCycleInternal::WrapHour(InHour);
	WorldCycle.AnchorServerSeconds = GetServerWorldTimeSeconds();
	WorldCycle.DayLengthSeconds = FMath::Max(InDayLengthSeconds, 0.f);
	if (!bInEnabled)
	{
		WorldCycle.Weather = static_cast<uint8>(EBSWeatherKind::Clear);
	}
	ForceNetUpdate();
	ApplyWorldCycleToSky();
	UE_LOG(LogBrokenSky, Display, TEXT("BSWorldCycle: enabled=%d hour=%.2f day_len=%.1fs weather=%s"),
		WorldCycle.bEnabled ? 1 : 0, WorldCycle.AnchorTimeOfDay, WorldCycle.DayLengthSeconds, WeatherName(GetWorldWeather()));
}

void ABSGameState::SetWorldWeather(EBSWeatherKind InWeather)
{
	if (!HasAuthority())
	{
		return;
	}
	WorldCycle.Weather = static_cast<uint8>(FMath::Min<uint8>(static_cast<uint8>(InWeather), static_cast<uint8>(EBSWeatherKind::Storm)));
	if (!WorldCycle.bEnabled)
	{
		WorldCycle.bEnabled = true;
		WorldCycle.AnchorTimeOfDay = 14.5f;
		WorldCycle.AnchorServerSeconds = GetServerWorldTimeSeconds();
		WorldCycle.DayLengthSeconds = 0.f;
	}
	ForceNetUpdate();
	ApplyWorldCycleToSky();
	UE_LOG(LogBrokenSky, Display, TEXT("BSWorldCycle: weather=%s (hour=%.2f)"), WeatherName(GetWorldWeather()), GetWorldTimeOfDay());
}

const TCHAR* ABSGameState::WeatherName(EBSWeatherKind InWeather)
{
	switch (InWeather)
	{
	case EBSWeatherKind::Overcast: return TEXT("overcast");
	case EBSWeatherKind::Mist: return TEXT("mist");
	case EBSWeatherKind::Storm: return TEXT("storm");
	default: return TEXT("clear");
	}
}

bool ABSGameState::ParseWeather(const FString& Word, EBSWeatherKind& OutWeather)
{
	if (Word.Equals(TEXT("clear"), ESearchCase::IgnoreCase) || Word == TEXT("0")) { OutWeather = EBSWeatherKind::Clear; return true; }
	if (Word.Equals(TEXT("overcast"), ESearchCase::IgnoreCase) || Word == TEXT("1")) { OutWeather = EBSWeatherKind::Overcast; return true; }
	if (Word.Equals(TEXT("mist"), ESearchCase::IgnoreCase) || Word == TEXT("2")) { OutWeather = EBSWeatherKind::Mist; return true; }
	if (Word.Equals(TEXT("storm"), ESearchCase::IgnoreCase) || Word == TEXT("3")) { OutWeather = EBSWeatherKind::Storm; return true; }
	return false;
}

void ABSGameState::OnRep_WorldCycle()
{
	UE_LOG(LogBrokenSky, Display, TEXT("BSWorldCycle client: enabled=%d hour=%.2f day_len=%.1fs weather=%s"),
		WorldCycle.bEnabled ? 1 : 0, GetWorldTimeOfDay(), WorldCycle.DayLengthSeconds, WeatherName(GetWorldWeather()));
	ApplyWorldCycleToSky();
}

void ABSGameState::ApplyWorldCycleToSky()
{
	if (ABSSky* Sky = BSSun::Sky(GetWorld()))
	{
		Sky->SetCycleState(WorldCycle.bEnabled, GetWorldTimeOfDay(), WorldCycle.Weather);
	}
}

void ABSGameState::RegisterWorldCycleOnce()
{
	static bool bRegistered = false;
	if (bRegistered)
	{
		return;
	}
	bRegistered = true;

#if !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD
	FBSNetRequests::Handle(BSWorldCycleInternal::KindCycle, [](APlayerController* From, APawn*, const FBSNetArgs& Args)
	{
		UWorld* World = From ? From->GetWorld() : nullptr;
		if (ABSGameState* GS = World ? World->GetGameState<ABSGameState>() : nullptr)
		{
			const bool bOn = Args.Int(0) != 0;
			const float Hour = static_cast<float>(Args.Int(1)) / 100.f;
			const float DayLen = static_cast<float>(Args.Int(2));
			GS->SetWorldCycle(bOn, Hour, DayLen);
		}
	});
	FBSNetRequests::Handle(BSWorldCycleInternal::KindWeather, [](APlayerController* From, APawn*, const FBSNetArgs& Args)
	{
		UWorld* World = From ? From->GetWorld() : nullptr;
		if (ABSGameState* GS = World ? World->GetGameState<ABSGameState>() : nullptr)
		{
			GS->SetWorldWeather(static_cast<EBSWeatherKind>(FMath::Clamp(Args.Int(0), 0, static_cast<int32>(EBSWeatherKind::Storm))));
		}
	});
#endif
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

#if !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD
static FAutoConsoleCommandWithWorldAndArgs CmdBSDayNight(
	TEXT("BSDayNight"),
	TEXT("BSDayNight <on|off> [hour] [dayLengthSec] - Enable/disable the server-synchronized day/night cycle (Mission M9)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		ABSGameState* GS = World ? World->GetGameState<ABSGameState>() : nullptr;
		if (!GS)
		{
			return;
		}
		if (Args.Num() == 0)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSDayNight: enabled=%d hour=%.2f day_len=%.1fs weather=%s sun_deg=%.1f"),
				GS->IsWorldCycleEnabled() ? 1 : 0, GS->GetWorldTimeOfDay(), GS->GetWorldDayLengthSeconds(),
				ABSGameState::WeatherName(GS->GetWorldWeather()), BSSun::Degrees(World));
			return;
		}
		const bool bOn = Args[0].Equals(TEXT("on"), ESearchCase::IgnoreCase) || Args[0] == TEXT("1") || Args[0].Equals(TEXT("true"), ESearchCase::IgnoreCase);
		const float Hour = Args.Num() >= 2 ? FCString::Atof(*Args[1]) : 14.5f;
		const float DayLen = Args.Num() >= 3 ? FCString::Atof(*Args[2]) : 2400.f;
		if (GS->HasAuthority())
		{
			GS->SetWorldCycle(bOn, Hour, DayLen);
		}
		else
		{
			FBSNetArgs Req;
			Req.AddInt(bOn ? 1 : 0).AddInt(FMath::RoundToInt(Hour * 100.f)).AddInt(FMath::RoundToInt(FMath::Max(DayLen, 0.f)));
			FBSNetRequests::Send(World, BSWorldCycleInternal::KindCycle, Req);
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs CmdBSWeather(
	TEXT("BSWeather"),
	TEXT("BSWeather <clear|overcast|mist|storm> - Set the synchronized world weather preset (Mission M9)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		ABSGameState* GS = World ? World->GetGameState<ABSGameState>() : nullptr;
		if (!GS || Args.Num() < 1)
		{
			return;
		}
		EBSWeatherKind Kind = EBSWeatherKind::Clear;
		if (!ABSGameState::ParseWeather(Args[0], Kind))
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("BSWeather: unknown weather '%s' (expected clear|overcast|mist|storm)"), *Args[0]);
			return;
		}
		if (GS->HasAuthority())
		{
			GS->SetWorldWeather(Kind);
		}
		else
		{
			FBSNetArgs Req;
			Req.AddInt(static_cast<int32>(Kind));
			FBSNetRequests::Send(World, BSWorldCycleInternal::KindWeather, Req);
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs CmdBSDayNightExpect(
	TEXT("BSDayNightExpect"),
	TEXT("BSDayNightExpect <enabled|hour|weather|sun_deg> <expected> [tolerance] - Assert synchronized day/night state."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		const ABSGameState* GS = World ? World->GetGameState<ABSGameState>() : nullptr;
		if (!GS || Args.Num() < 2)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSDayNightExpect: NO (missing GameState or arguments)"));
			return;
		}
		const FString& Key = Args[0];
		const FString& Expected = Args[1];
		const float Tol = Args.Num() >= 3 ? FCString::Atof(*Args[2]) : 0.25f;
		bool bPass = false;
		FString Actual;
		if (Key.Equals(TEXT("enabled"), ESearchCase::IgnoreCase))
		{
			const int32 Got = GS->IsWorldCycleEnabled() ? 1 : 0;
			Actual = FString::FromInt(Got);
			bPass = (Got == FCString::Atoi(*Expected));
		}
		else if (Key.Equals(TEXT("weather"), ESearchCase::IgnoreCase))
		{
			Actual = ABSGameState::WeatherName(GS->GetWorldWeather());
			bPass = Actual.Equals(Expected, ESearchCase::IgnoreCase);
		}
		else if (Key.Equals(TEXT("hour"), ESearchCase::IgnoreCase))
		{
			const float Got = GS->GetWorldTimeOfDay();
			const float Want = FCString::Atof(*Expected);
			float Diff = FMath::Abs(Got - Want);
			if (Diff > 12.f)
			{
				Diff = 24.f - Diff;
			}
			Actual = FString::Printf(TEXT("%.2f"), Got);
			bPass = Got >= 0.f && Diff <= Tol;
		}
		else if (Key.Equals(TEXT("sun_deg"), ESearchCase::IgnoreCase))
		{
			const float Got = BSSun::Degrees(World);
			const float Want = FCString::Atof(*Expected);
			Actual = FString::Printf(TEXT("%.2f"), Got);
			bPass = FMath::Abs(Got - Want) <= Tol;
		}
		else if (Key.Equals(TEXT("sun_below"), ESearchCase::IgnoreCase))
		{
			const float Got = BSSun::Degrees(World);
			const float Limit = FCString::Atof(*Expected);
			Actual = FString::Printf(TEXT("%.2f"), Got);
			bPass = Got < Limit;
		}
		else if (Key.Equals(TEXT("sun_above"), ESearchCase::IgnoreCase))
		{
			const float Got = BSSun::Degrees(World);
			const float Limit = FCString::Atof(*Expected);
			Actual = FString::Printf(TEXT("%.2f"), Got);
			bPass = Got > Limit;
		}
		if (bPass)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSDayNightExpect %s: yes (actual=%s expected=%s)"), *Key, *Actual, *Expected);
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSDayNightExpect %s: NO (actual=%s expected=%s tol=%.2f)"), *Key, *Actual, *Expected, Tol);
		}
	}));
#endif
