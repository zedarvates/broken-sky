// The meadow's grass where the Landscape's own grass is held down (world-grass-001): see BSMeadowGrass.h.
#include "BSMeadowGrass.h"
#include "AIPlayers/BSAIPlayerController.h"
#include "BrokenSky.h"
#include "BSGameState.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "LandscapeProxy.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Mounts/BSMountComponent.h"
#include "Movement/BSGlideComponent.h"
#include "Player/BSHeroCharacter.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TimerManager.h"

namespace
{
	constexpr float TickSeconds = 0.1f;          // how often the camera is looked at
	constexpr float WakeTickSeconds = 0.04f;     // 25 Hz interactive grass wake (Warion RE GrassWake)
	constexpr float WakeRangeCm = 2400.f;        // tiles within 24 m of camera react to movement
	constexpr float WakeMoverRangeCm = 2600.f;   // characters/mounts/creatures within 26 m leave trails
	constexpr int32 WakeMaxMarks = 48;
	constexpr double BudgetSeconds = 0.004;      // work per look (traces and parts), so a frame never waits long
	constexpr double JumpBudgetSeconds = 0.030;  // the same just after the camera jumped (a teleport, a test's camera)
	constexpr float JumpCm = 20000.f;            // a jump: this far between two looks
	constexpr float NearMarginCm = 1000.f;       // a part is made this far before its kind's draw distance reaches its tile
	constexpr float FarMarginCm = 4000.f;        // and given back only this far beyond it, so it is not made again and again
	constexpr float MaxSlopeDeg = 35.f;          // the flora's grass gives up on steeper ground (grass_mask.py: none from 34)
	constexpr int32 ClearCells = 1;              // a place keeps this many cells (metres) from a vertex whose trace met something else
	constexpr double RetraceSeconds = 5.0;       // a vertex whose trace met nothing at all (its collision not there yet) is asked again after this
	constexpr int32 MostCells = 256;             // the file's tile_cells must lie in 1..MostCells

	TAutoConsoleVariable<int32> CVarMeadowGrass(
		TEXT("BS.MeadowGrass"), 1,
		TEXT("1: the meadow's grass where the Landscape's own is held down (world-grass-001) stands near the camera; 0: none (taken away at once)."));

	TAutoConsoleVariable<int32> CVarMeadowGrassWake(
		TEXT("BS.MeadowGrass.Wake"), 1,
		TEXT("1: interactive grass parting and elastic wake recovery under heroes, mounts and creatures (Warion RE GrassWake); 0: off."));

	TAutoConsoleVariable<int32> CVarMeadowGrassWind(
		TEXT("BS.MeadowGrass.Wind"), 1,
		TEXT("1: live multi-octave wind gusts in MPC_Flora coupled with world weather; 0: restore authored static wind."));

	TAutoConsoleVariable<int32> CVarMeadowGrassFlowers(
		TEXT("BS.MeadowGrass.Flowers"), 1,
		TEXT("1: seed wildflowers (white/yellow/pink/blue) inside lush meadow grass patches (Warion RE MeadowFlowers); 0: off."));

	/** Low-frequency organic meadow swell in [0, 1] at world XY (cm), breaking uniform grass height (Warion RE GrassField). */
	float MeadowSwell(double WorldXCm, double WorldYCm)
	{
		const double A = FMath::Sin(WorldXCm * 0.00115 + WorldYCm * 0.00047) * FMath::Cos(WorldYCm * 0.00127 - WorldXCm * 0.00039);
		const double B = FMath::Sin(WorldXCm * 0.0029 + 1.3) * FMath::Sin(WorldYCm * 0.0024 + 0.7);
		return static_cast<float>(FMath::Clamp(0.5 + 0.36 * A + 0.14 * B, 0.0, 1.0));
	}

	UBSMeadowGrassSubsystem* GrassOf(UWorld* World)
	{
		return World ? World->GetSubsystem<UBSMeadowGrassSubsystem>() : nullptr;
	}

	float ConsoleFloat(const TCHAR* Name, float Default)
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		return Variable ? Variable->GetFloat() : Default;
	}

	FVector2f GrassPair(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, const FVector2f Default)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Object.IsValid() && Object->TryGetArrayField(Field, Values) && Values->Num() == 2)
		{
			return FVector2f((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber());
		}
		return Default;
	}

	float GrassNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, float Default)
	{
		double Value = Default;
		return Object.IsValid() && Object->TryGetNumberField(Field, Value) ? static_cast<float>(Value) : Default;
	}

#if !BS_PUBLIC_BUILD // piece L: no test words in a public build
	FAutoConsoleCommandWithWorldAndArgs CmdMeadowGrass(
		TEXT("BSMeadowGrass"),
		TEXT("The meadow's grass where the Landscape's own is held down: the tiles, the kinds, what stands near the camera, what waits."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
		{
			const UBSMeadowGrassSubsystem* Grass = GrassOf(World);
			UE_LOG(LogBrokenSky, Display, TEXT("BSMeadowGrass: %s"), Grass ? *Grass->Describe() : TEXT("none in this world"));
		}));

	FAutoConsoleCommandWithWorldAndArgs CmdMeadowGrassMemory(
		TEXT("BSMeadowGrassMemory"),
		TEXT("BSMeadowGrassMemory [label]: tile buffers and whole-process memory in bytes."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (const auto* Grass = GrassOf(World))
			{
				Grass->LogMemory(Args.IsEmpty() ? TEXT("sample") : Args[0]);
			}
		}));

	FAutoConsoleCommandWithWorldAndArgs CmdMeadowGrassExpect(
		TEXT("BSMeadowGrassExpect"),
		TEXT("BSMeadowGrassExpect <fewest instances> [<x cm> <y cm> <radius m>] | none: a test's check; an error line when fewer stand near the camera ")
		TEXT("(or within the radius of the point), when work still waits, or with none when any stands."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const UBSMeadowGrassSubsystem* Grass = GrassOf(World);
			const FString What = FString::Join(Args, TEXT(" "));
			if (Args.Num() > 0 && Args[0] == TEXT("none"))
			{
				const bool bNone = Grass && Grass->IsSettled() && Grass->StandingCount() == 0;
				UE_LOG(LogBrokenSky, Display, TEXT("BSMeadowGrassExpect none: %s (%s)"), bNone ? TEXT("yes") : TEXT("NO"),
					Grass ? *Grass->Describe() : TEXT("none in this world"));
				if (!bNone)
				{
					UE_LOG(LogBrokenSky, Error, TEXT("BSMeadowGrassExpect none: NO, some stands"));
				}
				return;
			}
			const int32 Fewest = Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 1;
			int32 Found = Grass ? Grass->StandingCount() : 0;
			FString Where = TEXT("near the camera");
			if (Grass && Args.Num() >= 4)
			{
				const FVector2D At(FCString::Atod(*Args[1]), FCString::Atod(*Args[2]));
				const float RadiusCm = FCString::Atof(*Args[3]) * 100.f;
				Found = Grass->CountNear(At, RadiusCm);
				Where = FString::Printf(TEXT("within %s m of (%s, %s)"), *Args[3], *Args[1], *Args[2]);
			}
			if (Grass && Grass->IsSettled() && Found >= Fewest)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSMeadowGrassExpect %s: yes, %d %s (%s)"), *What, Found, *Where, *Grass->Describe());
			}
			else
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSMeadowGrassExpect %s: NO, %d %s (%s)"), *What, Found, *Where,
					Grass ? *Grass->Describe() : TEXT("none in this world"));
			}
		}));
#endif
}

bool UBSMeadowGrassSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UBSMeadowGrassSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	const FString Map = UWorld::RemovePIEPrefix(FPackageName::GetShortName(InWorld.GetOutermost()->GetName()));
	if (Map != TEXT("L_Zone"))
	{
		return;
	}
	if (InWorld.GetNetMode() == NM_DedicatedServer)
	{
		Off = TEXT("none on a dedicated server (it draws nothing)");
		return;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("BSNoMeadowGrass")))
	{
		Off = TEXT("off (-BSNoMeadowGrass)");
		UE_LOG(LogBrokenSky, Display, TEXT("Meadow grass: %s"), *Off);
		return;
	}
	const double Began = FPlatformTime::Seconds();
	if (!LoadFile(InWorld))
	{
		return;
	}
	WorkSeconds += FPlatformTime::Seconds() - Began;
	bActive = true;
	FloraMPC = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/BrokenSky/Environment/Flora/Materials/MPC_Flora.MPC_Flora"));
	LastWakeTime = FPlatformTime::Seconds();
	InWorld.GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateUObject(this, &UBSMeadowGrassSubsystem::Tick), TickSeconds, true, TickSeconds);
	InWorld.GetTimerManager().SetTimer(WakeTimer, FTimerDelegate::CreateUObject(this, &UBSMeadowGrassSubsystem::TickWake), WakeTickSeconds, true, WakeTickSeconds);
	UE_LOG(LogBrokenSky, Display, TEXT("Meadow grass: %s"), *Describe());
}

void UBSMeadowGrassSubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		RestoreAuthoredWind(*World);
		World->GetTimerManager().ClearTimer(Timer);     // a world's timers outlive it in a travel (its game instance's)
		World->GetTimerManager().ClearTimer(WakeTimer);
	}
	Holder = nullptr;                                   // the world takes its actor and parts with it
	FloraMPC = nullptr;
	WakeMarks.Reset();
	TrackedMovers.Reset();
	Tiles.Reset();
	Kinds.Reset();
	Meshes.Reset();
	bActive = false;
	Super::Deinitialize();
}

bool UBSMeadowGrassSubsystem::LoadFile(UWorld& World)
{
	const FString File = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data/world_grass.json"));
	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Text, *File) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
	{
		Off = FString::Printf(TEXT("cannot read %s: run python Tools/Fill/plan_grass.py"), *File);
		UE_LOG(LogBrokenSky, Warning, TEXT("Meadow grass: %s"), *Off);
		return false;
	}
	const FVector2f Origin = GrassPair(Root, TEXT("origin_cm"), FVector2f::ZeroVector);
	OriginCm = FVector2D(Origin.X, Origin.Y);
	CellCm = GrassNumber(Root, TEXT("cell_cm"), 100.f);
	int32 FileCells = 64;
	Root->TryGetNumberField(TEXT("tile_cells"), FileCells);
	int64 FileSeed = 0;
	Root->TryGetNumberField(TEXT("seed"), FileSeed);         // an integer: a float cannot hold 20261211
	if (FileCells < 1 || FileCells > MostCells || !(CellCm > 0.f))
	{
		Off = FString::Printf(TEXT("the file's tiles are not sound (tile_cells %d, cell_cm %.1f)"), FileCells, CellCm);
		UE_LOG(LogBrokenSky, Error, TEXT("Meadow grass: %s"), *Off);
		return false;
	}
	Cells = FileCells;
	Seed = static_cast<int32>(FileSeed);

	const TArray<TSharedPtr<FJsonValue>>* KindList = nullptr;
	if (Root->TryGetArrayField(TEXT("kinds"), KindList))
	{
		for (const TSharedPtr<FJsonValue>& Value : *KindList)
		{
			const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
			if (!Object.IsValid())
			{
				continue;
			}
			UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Object->GetStringField(TEXT("path")));
			if (!Mesh)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Meadow grass: no mesh %s"), *Object->GetStringField(TEXT("path")));
				continue;
			}
			FKind& Kind = Kinds.AddDefaulted_GetRef();
			Kind.Name = Object->GetStringField(TEXT("name"));
			Kind.Mesh = Meshes.Add(Mesh);
			Kind.Density = GrassNumber(Object, TEXT("density"), 0.f);
			const FVector2f Cull = GrassPair(Object, TEXT("cull_cm"), FVector2f(3000.f, 4200.f));
			Kind.CullStart = Cull.X;
			Kind.CullEnd = Cull.Y;
			Kind.Scale = GrassPair(Object, TEXT("scale"), FVector2f(1.f, 1.f));
			Kind.ScaleZ = GrassPair(Object, TEXT("scale_z"), FVector2f(-1.f, -1.f));
			Kind.Band = GrassPair(Object, TEXT("weights"), FVector2f(0.f, 1.f));
			Kind.Attenuate = GrassNumber(Object, TEXT("attenuate"), -1.f);
			bool bAlign = true;
			Kind.bAlign = Object->TryGetBoolField(TEXT("align"), bAlign) ? bAlign : true;
			Kind.WindCm = GrassNumber(Object, TEXT("wind_cm"), Kind.CullEnd);
			Kind.bWakeInteractive = Kind.CullEnd <= 6000.f;
		}
	}
	// Seed scattered wildflowers inside lush meadows (Warion RE MeadowFlowers).
	if (CVarMeadowGrassFlowers.GetValueOnGameThread() != 0)
	{
		struct FFlowerSpec { const TCHAR* Name; const TCHAR* Path; float Density; FVector2f Band; };
		static const FFlowerSpec Flowers[] = {
			{ TEXT("FlowerWhite"),  TEXT("/Game/BrokenSky/Environment/Flora/Meadow/SM_Flower_White_01.SM_Flower_White_01"),   7.5f, FVector2f(0.75f, 1.0f) },
			{ TEXT("FlowerYellow"), TEXT("/Game/BrokenSky/Environment/Flora/Meadow/SM_Flower_Yellow_01.SM_Flower_Yellow_01"), 6.0f, FVector2f(0.78f, 1.0f) },
			{ TEXT("FlowerPink"),   TEXT("/Game/BrokenSky/Environment/Flora/Meadow/SM_Flower_Pink_01.SM_Flower_Pink_01"),     4.0f, FVector2f(0.82f, 1.0f) },
			{ TEXT("FlowerBlue"),   TEXT("/Game/BrokenSky/Environment/Flora/Meadow/SM_Flower_Blue_01.SM_Flower_Blue_01"),     4.0f, FVector2f(0.80f, 1.0f) },
		};
		for (const FFlowerSpec& Spec : Flowers)
		{
			if (UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, Spec.Path))
			{
				FKind& Kind = Kinds.AddDefaulted_GetRef();
				Kind.Name = Spec.Name;
				Kind.Mesh = Meshes.Add(Mesh);
				Kind.Density = Spec.Density;
				Kind.CullStart = 2800.f;
				Kind.CullEnd = 4200.f;
				Kind.Scale = FVector2f(0.75f, 1.15f);
				Kind.ScaleZ = FVector2f(0.75f, 1.25f);
				Kind.Band = Spec.Band;
				Kind.Attenuate = Spec.Band.X;
				Kind.bAlign = true;
				Kind.WindCm = 4200.f;
				Kind.bWakeInteractive = true;
			}
		}
	}
	if (Kinds.Num() == 0)
	{
		Off = TEXT("the file names no kind of grass whose mesh exists");
		UE_LOG(LogBrokenSky, Warning, TEXT("Meadow grass: %s"), *Off);
		return false;
	}

	const int32 Side = Cells + 1;
	const TArray<TSharedPtr<FJsonValue>>* TileList = nullptr;
	int32 Broken = 0;
	if (Root->TryGetArrayField(TEXT("tiles"), TileList))
	{
		for (const TSharedPtr<FJsonValue>& Value : *TileList)
		{
			const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
			TArray<uint8> Packed;
			if (!Value.IsValid() || !Value->TryGetArray(Row) || Row->Num() < 3 || !FBase64::Decode((*Row)[2]->AsString(), Packed))
			{
				++Broken;
				continue;
			}
			FTile& Tile = Tiles.AddDefaulted_GetRef();
			Tile.At = FIntPoint(FMath::RoundToInt((*Row)[0]->AsNumber()), FMath::RoundToInt((*Row)[1]->AsNumber()));
			Tile.Weight.SetNumZeroed(Side * Side);
			if (!FCompression::UncompressMemory(NAME_Zlib, Tile.Weight.GetData(), Tile.Weight.Num(), Packed.GetData(), Packed.Num()))
			{
				Tiles.Pop();
				++Broken;
				continue;
			}
			Tile.Parts.SetNum(Kinds.Num());
			Tile.PartCount.SetNumZeroed(Kinds.Num());
			Tile.Made.SetNumZeroed(Kinds.Num());
			Tile.RestTransforms.SetNum(Kinds.Num());
			Tile.BentIndices.SetNum(Kinds.Num());
			Tile.Missed = 0;
		}
	}
	if (Broken > 0)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Meadow grass: %d tiles of the file could not be read"), Broken);
	}

	FActorSpawnParameters Spawn;
	Spawn.Name = TEXT("BSMeadowGrass");
	Spawn.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
	Spawn.ObjectFlags = RF_Transient;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Holder = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Spawn);
	if (!Holder)
	{
		Off = TEXT("could not make the holder actor");
		UE_LOG(LogBrokenSky, Error, TEXT("Meadow grass: %s"), *Off);
		return false;
	}
	USceneComponent* Base = NewObject<USceneComponent>(Holder, TEXT("Base"));
	Base->SetMobility(EComponentMobility::Static);
	Holder->SetRootComponent(Base);
	Base->RegisterComponent();
	return true;
}

void UBSMeadowGrassSubsystem::SetOn(bool bNowOn)
{
	if (bOn && !bNowOn)
	{
		ClearAll();
	}
	bOn = bNowOn;
}

void UBSMeadowGrassSubsystem::ClearAll()
{
	for (FTile& Tile : Tiles)
	{
		for (int32 KindIndex = 0; KindIndex < Kinds.Num(); ++KindIndex)
		{
			FreePart(Tile, KindIndex);
		}
	}
}

float UBSMeadowGrassSubsystem::TileDistanceCm(const FTile& Tile, const FVector& From) const
{
	const double Size = Cells * CellCm;
	const double MinX = OriginCm.X + Tile.At.X * Size;
	const double MinY = OriginCm.Y + Tile.At.Y * Size;
	const double DX = FMath::Max3(MinX - From.X, 0.0, From.X - (MinX + Size));
	const double DY = FMath::Max3(MinY - From.Y, 0.0, From.Y - (MinY + Size));
	return static_cast<float>(FMath::Sqrt(DX * DX + DY * DY));
}

void UBSMeadowGrassSubsystem::Tick()
{
	UWorld* World = GetWorld();
	if (!bActive || !World || !Holder)
	{
		return;
	}
	const double Began = FPlatformTime::Seconds();           // all of this look is timed: taking parts away too
	ON_SCOPE_EXIT
	{
		WorkSeconds += FPlatformTime::Seconds() - Began;
	};
	const bool bWasOn = bOn;
	SetOn(CVarMeadowGrass.GetValueOnGameThread() != 0 && ConsoleFloat(TEXT("grass.Enable"), 1.f) != 0.f);    // grass.Enable 0 takes it away as it does the Landscape's
	if (bOn && !bWasOn)
	{
		bCatchingUp = true;                             // all of it to make again where the camera is
	}
	if (!bOn)
	{
		bSettled = true;
		Waiting = 0;
		return;
	}
	UpdateLiveWind(*World);
	const APlayerController* Controller = World->GetFirstPlayerController();
	if (!Controller || !Controller->PlayerCameraManager)
	{
		return;
	}
	const FVector Camera = Controller->PlayerCameraManager->GetCameraLocation();
	if (FVector::Dist2D(Camera, LastCamera) > JumpCm)
	{
		bCatchingUp = true;                             // a jump: the larger budget until all it needs stands, then the small one
	}
	LastCamera = Camera;
	const float CullScale = FMath::Max(ConsoleFloat(TEXT("grass.CullDistanceScale"), 1.f), 0.f);
	const float DensityScale = FMath::Max(ConsoleFloat(TEXT("grass.densityScale"), 1.f), 0.f);
	if (CullScale != UsedCullScale || DensityScale != UsedDensityScale)
	{
		ClearAll();                                     // the graphics settings changed: every part again, at their density and distances
		UsedCullScale = CullScale;
		UsedDensityScale = DensityScale;
		bCatchingUp = true;
	}
	const double Until = Began + (bCatchingUp ? JumpBudgetSeconds : BudgetSeconds);

	// what is wanted where the camera is now: each kind's tiles within its draw distance; what has gone too far is given back
	struct FWant
	{
		int32 Tile;
		int32 Kind;
		float Distance;
	};
	TArray<FWant> Wanted;
	for (int32 TileIndex = 0; TileIndex < Tiles.Num(); ++TileIndex)
	{
		FTile& Tile = Tiles[TileIndex];
		if (Tile.Missed > 0 && Tile.TracedRows > Cells && Began - Tile.TracedAt > RetraceSeconds)
		{
			for (int32 KindIndex = 0; KindIndex < Kinds.Num(); ++KindIndex)
			{
				FreePart(Tile, KindIndex);              // its ground had a hole: asked again, and its parts made again
			}
			Tile.TracedRows = 0;
			Tile.Missed = 0;
			++Retraced;
		}
		const float Distance = TileDistanceCm(Tile, Camera);
		for (int32 KindIndex = 0; KindIndex < Kinds.Num(); ++KindIndex)
		{
			const float Reach = Kinds[KindIndex].CullEnd * CullScale;
			const bool bHas = Tile.Made[KindIndex];
			if (!bHas && Distance <= Reach + NearMarginCm)
			{
				Wanted.Add({TileIndex, KindIndex, Distance});
			}
			else if (bHas && Distance > Reach + FarMarginCm)
			{
				FreePart(Tile, KindIndex);
			}
		}
	}
	Wanted.Sort([](const FWant& A, const FWant& B) { return A.Distance < B.Distance; });

	int32 Done = 0;
	for (const FWant& Want : Wanted)
	{
		if (FPlatformTime::Seconds() > Until)
		{
			break;
		}
		FTile& Tile = Tiles[Want.Tile];
		if (!TraceRows(Tile, Until) || FPlatformTime::Seconds() > Until)
		{
			break;                                      // its ground is not all traced yet, or the time is spent: on at the next look
		}
		MakePart(Tile, Want.Kind);
		++Done;
	}
	Waiting = Wanted.Num() - Done;
	bSettled = Waiting == 0;
	bCatchingUp = bCatchingUp && !bSettled;            // walking on, a part at a time in the small budget
}

bool UBSMeadowGrassSubsystem::TraceRows(FTile& Tile, double Until)
{
	const int32 Side = Cells + 1;
	if (Tile.TracedRows >= Side)
	{
		return true;
	}
	UWorld* World = GetWorld();
	if (Tile.Height.Num() != Side * Side)
	{
		Tile.Height.Init(NAN, Side * Side);
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BSMeadowGrass), false);
	const FCollisionObjectQueryParams Objects(FCollisionObjectQueryParams::AllStaticObjects);
	const double Size = Cells * CellCm;
	while (Tile.TracedRows < Side)
	{
		const int32 J = Tile.TracedRows;
		for (int32 I = 0; I < Side; ++I)
		{
			// only a vertex near a cell that grows something is asked: its corners, and ClearCells more round them
			bool bNeeded = false;
			for (int32 DJ = -1 - ClearCells; DJ <= 1 + ClearCells && !bNeeded; ++DJ)
			{
				for (int32 DI = -1 - ClearCells; DI <= 1 + ClearCells && !bNeeded; ++DI)
				{
					const int32 NI = I + DI;
					const int32 NJ = J + DJ;
					bNeeded = NI >= 0 && NJ >= 0 && NI < Side && NJ < Side && Tile.Weight[NJ * Side + NI] > 0;
				}
			}
			if (!bNeeded)
			{
				continue;
			}
			const double X = OriginCm.X + Tile.At.X * Size + I * CellCm;
			const double Y = OriginCm.Y + Tile.At.Y * Size + J * CellCm;
			FHitResult Hit;
			Tile.Height[J * Side + I] = NAN;
			if (World->LineTraceSingleByObjectType(Hit, FVector(X, Y, 200000.0), FVector(X, Y, -100000.0), Objects, Params))
			{
				const AActor* Met = Hit.GetActor();
				if (Met && Met->IsA<ALandscapeProxy>())
				{
					Tile.Height[J * Side + I] = static_cast<float>(Hit.ImpactPoint.Z);
				}
			}
			else
			{
				++Tile.Missed;                              // nothing at all, not even the Landscape: its collision is not there yet
			}
		}
		++Tile.TracedRows;
		Tile.TracedAt = FPlatformTime::Seconds();
		if (Tile.TracedRows < Side && FPlatformTime::Seconds() > Until)
		{
			return false;
		}
	}
	return true;
}

void UBSMeadowGrassSubsystem::MakePart(FTile& Tile, int32 KindIndex)
{
	const FKind& Kind = Kinds[KindIndex];
	const int32 Side = Cells + 1;
	const double Size = Cells * CellCm;
	const double MinX = OriginCm.X + Tile.At.X * Size;
	const double MinY = OriginCm.Y + Tile.At.Y * Size;
	const float DensityScale = UsedDensityScale;
	const float CullScale = UsedCullScale;

	// the engine's way: a jittered grid of density places per 100 m2, each kept where the weight lies in the band and is
	// at least a random number (LandscapeGrass.cpp)
	const double Places = Kind.Density * DensityScale * (Size * Size) / 1.0e6;
	const int32 Across = Places > 0.0 ? FMath::Max(1, FMath::RoundToInt(FMath::Sqrt(Places))) : 0;     // grass.densityScale 0: none
	const double Step = Size / Across;
	FRandomStream Random(HashCombine(HashCombine(GetTypeHash(Tile.At), GetTypeHash(KindIndex)), GetTypeHash(Seed)));
	const float MaxSlopeTan = FMath::Tan(FMath::DegreesToRadians(MaxSlopeDeg));
	TArray<FTransform> Transforms;
	for (int32 GY = 0; GY < Across; ++GY)
	{
		for (int32 GX = 0; GX < Across; ++GX)
		{
			const double LX = (GX + Random.FRand()) * Step;        // in the tile, cm
			const double LY = (GY + Random.FRand()) * Step;
			const float Chance = Random.FRand();
			const float ScaleRandom = Random.FRand();
			const float ScaleZRandom = Random.FRand();
			const float Yaw = Random.FRand() * 360.f;
			const double CX = LX / CellCm;
			const double CY = LY / CellCm;
			const int32 I = FMath::Clamp(FMath::FloorToInt(CX), 0, Cells - 1);
			const int32 J = FMath::Clamp(FMath::FloorToInt(CY), 0, Cells - 1);
			const float FX = static_cast<float>(CX - I);
			const float FY = static_cast<float>(CY - J);
			const int32 V00 = J * Side + I;
			const int32 V10 = V00 + 1;
			const int32 V01 = V00 + Side;
			const int32 V11 = V01 + 1;
			const float Weight = FMath::BiLerp(Tile.Weight[V00] / 255.f, Tile.Weight[V10] / 255.f, Tile.Weight[V01] / 255.f, Tile.Weight[V11] / 255.f, FX, FY);
			if (Weight <= Kind.Band.X || Weight > Kind.Band.Y || Weight < Chance)
			{
				continue;
			}
			// the Landscape at every corner of its cell and ClearCells round it (in the tile), so no tuft leans into a wall's,
			// a house's, a rock's or a trunk's foot that stands between two traced vertices
			bool bClear = true;
			for (int32 NJ = FMath::Max(J - ClearCells, 0); NJ <= FMath::Min(J + 1 + ClearCells, Cells) && bClear; ++NJ)
			{
				for (int32 NI = FMath::Max(I - ClearCells, 0); NI <= FMath::Min(I + 1 + ClearCells, Cells) && bClear; ++NI)
				{
					bClear = !FMath::IsNaN(Tile.Height[NJ * Side + NI]);
				}
			}
			if (!bClear)
			{
				continue;
			}
			const float H00 = Tile.Height[V00];
			const float H10 = Tile.Height[V10];
			const float H01 = Tile.Height[V01];
			const float H11 = Tile.Height[V11];
			const float SlopeX = ((H10 - H00) * (1.f - FY) + (H11 - H01) * FY) / CellCm;
			const float SlopeY = ((H01 - H00) * (1.f - FX) + (H11 - H10) * FX) / CellCm;
			if (FMath::Sqrt(SlopeX * SlopeX + SlopeY * SlopeY) > MaxSlopeTan)
			{
				continue;
			}
			// the ground's height: the lower of the cell's two splits into triangles, so a tuft never floats (it sinks a few cm at most)
			const float ZA = FX >= FY ? H00 + (H10 - H00) * FX + (H11 - H10) * FY : H00 + (H01 - H00) * FY + (H11 - H01) * FX;
			const float ZB = FX + FY <= 1.f ? H00 + (H10 - H00) * FX + (H01 - H00) * FY : H11 + (H01 - H11) * (1.f - FX) + (H10 - H11) * (1.f - FY);
			const float Z = FMath::Min(ZA, ZB);
			// a thin tuft is a short one: from the smallest size at the band's weight to the whole range at weight 1,
			// modulated by a low-frequency organic meadow swell and subtle blade habit lean (Warion RE GrassField)
			float Grow = 1.f;
			if (Kind.Attenuate >= 0.f)
			{
				Grow = FMath::Clamp((Weight - Kind.Attenuate) / FMath::Max(1.f - Kind.Attenuate, 0.01f), 0.f, 1.f);
			}
			const double WorldX = MinX + LX;
			const double WorldY = MinY + LY;
			const float Swell = MeadowSwell(WorldX, WorldY);
			const float SwellHeight = 0.84f + 0.34f * Swell;
			const float Scale = FMath::Lerp(Kind.Scale.X, Kind.Scale.Y, ScaleRandom * Grow);
			const float ScaleZ = (Kind.ScaleZ.X < 0.f ? Scale : FMath::Lerp(Kind.ScaleZ.X, Kind.ScaleZ.Y, ScaleZRandom * Grow)) * SwellHeight;
			const float LeanDeg = (Swell - 0.5f) * 10.f + (ScaleRandom - 0.5f) * 6.f;
			FQuat Turn(FVector::UpVector, FMath::DegreesToRadians(Yaw));
			Turn = FQuat(FVector::RightVector, FMath::DegreesToRadians(LeanDeg)) * Turn;
			if (Kind.bAlign)
			{
				const FVector Normal = FVector(-SlopeX, -SlopeY, 1.f).GetSafeNormal();
				Turn = FQuat::FindBetweenNormals(FVector::UpVector, Normal) * Turn;
			}
			Transforms.Add(FTransform(Turn, FVector(WorldX, WorldY, Z), FVector(Scale, Scale, ScaleZ)));
		}
	}

	Tile.Made[KindIndex] = true;
	if (Transforms.Num() == 0)
	{
		return;                                         // nothing of this kind on this tile: made, with no component
	}
	UHierarchicalInstancedStaticMeshComponent* Part = NewObject<UHierarchicalInstancedStaticMeshComponent>(Holder,
		*FString::Printf(TEXT("Grass_%d_%d_%s_%d"), Tile.At.X, Tile.At.Y, *Kind.Name, PartsMade));    // a part given back lives on until the next collection: never its name again
	Part->SetMobility(EComponentMobility::Static);
	Part->SetStaticMesh(Meshes[Kind.Mesh]);
	Part->SetCullDistances(FMath::RoundToInt(Kind.CullStart * CullScale), FMath::RoundToInt(Kind.CullEnd * CullScale));
	Part->SetCastShadow(false);
	Part->bCastDynamicShadow = false;
	Part->bCastContactShadow = false;
	Part->bAffectDistanceFieldLighting = false;
	Part->bVisibleInRayTracing = false;
	Part->bUseAsOccluder = false;
	Part->bEvaluateWorldPositionOffset = Kind.WindCm > 0.f;
	Part->WorldPositionOffsetDisableDistance = FMath::RoundToInt(Kind.WindCm * CullScale);
	Part->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	Part->SetCanEverAffectNavigation(false);
	Part->SetupAttachment(Holder->GetRootComponent());
	Part->RegisterComponent();
	Part->AddInstances(Transforms, false, true);
	Tile.Parts[KindIndex] = Part;
	Tile.PartCount[KindIndex] = Part->GetInstanceCount();
	if (Kind.bWakeInteractive)
	{
		Tile.RestTransforms[KindIndex] = MoveTemp(Transforms);
		Tile.BentIndices[KindIndex].Reset();
	}
	++PartsMade;
}

void UBSMeadowGrassSubsystem::FreePart(FTile& Tile, int32 KindIndex)
{
	if (UHierarchicalInstancedStaticMeshComponent* Part = Tile.Parts[KindIndex].Get())
	{
		Part->DestroyComponent();
		++PartsFreed;
	}
	Tile.Parts[KindIndex] = nullptr;
	Tile.PartCount[KindIndex] = 0;
	Tile.Made[KindIndex] = false;
	if (Tile.RestTransforms.IsValidIndex(KindIndex))
	{
		Tile.RestTransforms[KindIndex].Empty();
		Tile.BentIndices[KindIndex].Empty();
		checkSlow(Tile.RestTransforms[KindIndex].GetAllocatedSize() == 0);
		checkSlow(Tile.BentIndices[KindIndex].GetAllocatedSize() == TSet<int32>().GetAllocatedSize());
	}
	// the tile's ground stays traced while it is in the file: it is a few kilobytes, and the camera often comes back
}

void UBSMeadowGrassSubsystem::UpdateLiveWind(UWorld& World)
{
	if (!FloraMPC)
	{
		return;
	}
	UMaterialParameterCollectionInstance* Inst = World.GetParameterCollectionInstance(FloraMPC);
	if (!Inst)
	{
		return;
	}
	if (!bFloraWindCaptured)
	{
		Inst->GetScalarParameterValue(TEXT("WindStrength"), BaseWindStrength);
		Inst->GetScalarParameterValue(TEXT("WindDirectionDegrees"), BaseWindDirectionDeg);
		Inst->GetScalarParameterValue(TEXT("GustSpeed"), BaseGustSpeed);
		Inst->GetScalarParameterValue(TEXT("CalmBetweenGusts"), BaseCalmBetweenGusts);
		bFloraWindCaptured = true;
	}
	if (CVarMeadowGrassWind.GetValueOnGameThread() == 0)
	{
		RestoreAuthoredWind(World);
		return;
	}

	float WeatherStrength = 1.0f;
	float WeatherGust = 1.0f;
	float WeatherCalm = 1.0f;
	float DirDriftAmp = 9.0f;
	if (const ABSGameState* GS = World.GetGameState<ABSGameState>(); GS && GS->IsWorldCycleEnabled())
	{
		switch (GS->GetWorldWeather())
		{
		case EBSWeatherKind::Overcast:
			WeatherStrength = 1.35f;
			WeatherGust = 1.30f;
			WeatherCalm = 0.78f;
			DirDriftAmp = 14.0f;
			break;
		case EBSWeatherKind::Mist:
			WeatherStrength = 0.65f;
			WeatherGust = 0.70f;
			WeatherCalm = 1.25f;
			DirDriftAmp = 6.0f;
			break;
		case EBSWeatherKind::Storm:
			WeatherStrength = 2.15f;
			WeatherGust = 1.85f;
			WeatherCalm = 0.35f;
			DirDriftAmp = 22.0f;
			break;
		default:
			break;
		}
	}

	const double T = World.GetTimeSeconds();
	const float WaveSlow = 0.5f + 0.5f * FMath::Sin(static_cast<float>(T * 0.27));
	const float WaveMid = 0.5f + 0.5f * FMath::Sin(static_cast<float>(T * 0.73 + 1.4));
	const float Surge = 0.85f + 0.38f * WaveSlow + 0.20f * WaveMid;
	const float DirShift = DirDriftAmp * FMath::Sin(static_cast<float>(T * 0.14));

	Inst->SetScalarParameterValue(TEXT("WindStrength"), BaseWindStrength * WeatherStrength * Surge);
	Inst->SetScalarParameterValue(TEXT("WindDirectionDegrees"), BaseWindDirectionDeg + DirShift);
	Inst->SetScalarParameterValue(TEXT("GustSpeed"), BaseGustSpeed * WeatherGust);
	Inst->SetScalarParameterValue(TEXT("CalmBetweenGusts"), BaseCalmBetweenGusts * WeatherCalm);
	bFloraWindModified = true;
}

void UBSMeadowGrassSubsystem::RestoreAuthoredWind(UWorld& World)
{
	if (!bFloraWindCaptured || !bFloraWindModified || !FloraMPC)
	{
		return;
	}
	if (UMaterialParameterCollectionInstance* Inst = World.GetParameterCollectionInstance(FloraMPC))
	{
		Inst->SetScalarParameterValue(TEXT("WindStrength"), BaseWindStrength);
		Inst->SetScalarParameterValue(TEXT("WindDirectionDegrees"), BaseWindDirectionDeg);
		Inst->SetScalarParameterValue(TEXT("GustSpeed"), BaseGustSpeed);
		Inst->SetScalarParameterValue(TEXT("CalmBetweenGusts"), BaseCalmBetweenGusts);
	}
	bFloraWindModified = false;
}

void UBSMeadowGrassSubsystem::TickWake()
{
	UWorld* World = GetWorld();
	if (!bActive || !bOn || !World || !Holder)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	const float Dt = FMath::Clamp(static_cast<float>(Now - LastWakeTime), 0.005f, 0.2f);
	LastWakeTime = Now;

	const bool bWakeEnabled = CVarMeadowGrassWake.GetValueOnGameThread() != 0;
	if (!bWakeEnabled)
	{
		if (WakeMarks.Num() > 0)
		{
			WakeMarks.Reset();
		}
		// Restore any still-bent instances back to rest.
		for (FTile& Tile : Tiles)
		{
			for (int32 K = 0; K < Kinds.Num(); ++K)
			{
				if (Tile.BentIndices[K].Num() == 0)
				{
					continue;
				}
				if (UHierarchicalInstancedStaticMeshComponent* Part = Tile.Parts[K].Get())
				{
					const TArray<FTransform>& Rest = Tile.RestTransforms[K];
					for (const int32 Idx : Tile.BentIndices[K])
					{
						if (Rest.IsValidIndex(Idx))
						{
							Part->UpdateInstanceTransform(Idx, Rest[Idx], true, false, true);
						}
					}
					Part->MarkRenderStateDirty();
				}
				Tile.BentIndices[K].Reset();
			}
		}
		return;
	}

	const APlayerController* PC = World->GetFirstPlayerController();
	const APawn* LocalPawn = PC ? PC->GetPawn() : nullptr;
	const FVector Focus = LocalPawn ? LocalPawn->GetActorLocation()
		: (PC && PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraLocation() : LastCamera);

	// Age and prune wake marks.
	for (int32 I = WakeMarks.Num() - 1; I >= 0; --I)
	{
		WakeMarks[I].Age += Dt;
		// Trail-head progress in cm, approximated from the mark's own speed (Warion RE).
		WakeMarks[I].Advance = WakeMarks[I].Speed * 100.f * WakeMarks[I].Age;
		if (WakeMarks[I].Age >= WakeMarks[I].Life)
		{
			WakeMarks.RemoveAtSwap(I);
		}
	}

	// Refresh nearby tracked characters (heroes, AI players, creatures) every 0.5 s.
	if (Now - LastMoverScanTime >= 0.5 || TrackedMovers.Num() == 0)
	{
		LastMoverScanTime = Now;
		TSet<AActor*> Seen;
		for (int32 I = TrackedMovers.Num() - 1; I >= 0; --I)
		{
			AActor* A = TrackedMovers[I].Actor.Get();
			if (!A || FVector::Dist2D(A->GetActorLocation(), Focus) > WakeMoverRangeCm)
			{
				TrackedMovers.RemoveAtSwap(I);
			}
			else
			{
				Seen.Add(A);
			}
		}
		for (TActorIterator<ACharacter> It(World); It; ++It)
		{
			ACharacter* Ch = *It;
			if (Ch && !Seen.Contains(Ch) && FVector::Dist2D(Ch->GetActorLocation(), Focus) <= WakeMoverRangeCm)
			{
				FTrackedMover& M = TrackedMovers.AddDefaulted_GetRef();
				M.Actor = Ch;
				M.LastPos = Ch->GetActorLocation();
				M.bHasLast = true;
				Seen.Add(Ch);
				if (TrackedMovers.Num() >= 16)
				{
					break;
				}
			}
		}
	}

	// Deposit persistent footprint/hoof wake marks from movers (Warion RE GrassWake).
	for (FTrackedMover& M : TrackedMovers)
	{
		const AActor* Actor = M.Actor.Get();
		if (!Actor)
		{
			continue;
		}
		const FVector Pos = Actor->GetActorLocation();
		const FVector2D XY(Pos.X, Pos.Y);
		const FVector2D Delta = M.bHasLast ? (XY - FVector2D(M.LastPos.X, M.LastPos.Y)) : FVector2D::ZeroVector;
		const float DistMoved = Delta.Size();
		const float SpeedCmS = DistMoved / Dt;

		// Flying, gliding or airborne movers leave no trail (Warion RE breaks the track).
		bool bGrounded = true;
		if (const ACharacter* Character = Cast<ACharacter>(Actor))
		{
			if (const UCharacterMovementComponent* Move = Character->GetCharacterMovement())
			{
				bGrounded = Move->IsMovingOnGround() && !Move->IsFalling();
			}
			if (const ABSHeroCharacter* Hero = Cast<ABSHeroCharacter>(Actor))
			{
				if (Hero->GetGlideComponent() && Hero->GetGlideComponent()->IsGliding())
				{
					bGrounded = false;
				}
			}
			if (const ABSAIPlayerController* AIController = Cast<ABSAIPlayerController>(Character->GetController()))
			{
				if (AIController->IsFlying())
				{
					bGrounded = false;
				}
			}
		}
		else if (const APawn* Pawn = Cast<APawn>(Actor))
		{
			// Non-character pawns: keep grounded by default.
			(void)Pawn;
		}
		if (!bGrounded)
		{
			M.bHasLast = false;
			M.StepDistance = 0.f;
			M.Idle = 0.f;
			continue;
		}

		// A teleport must not draw a line between the two positions (Warion RE).
		if (DistMoved > 2.f && DistMoved > FMath::Max(200.f, Dt * 3200.f))
		{
			M.bHasLast = false;
			M.StepDistance = 0.f;
			M.Idle = 0.f;
			M.LastPos = Pos;
			continue;
		}

		// Footprint shape: an ellipse from the actor's facing, wider than long when mounted (Warion RE).
		const ACharacter* Char = Cast<ACharacter>(Actor);
		if (Char)
		{
			const FVector Facing = Char->GetActorForwardVector();
			M.Heading = FVector2D(Facing.X, Facing.Y).GetSafeNormal();
			float WidthCm = 90.f;
			float LengthCm = 90.f;
			if (const ABSHeroCharacter* Hero = Cast<ABSHeroCharacter>(Actor))
			{
				if (Hero->GetMountComponent() && Hero->GetMountComponent()->IsMounted())
				{
					WidthCm *= 1.5f;
					LengthCm *= 2.1f;
				}
			}
			M.WidthRadiusCm = FMath::Clamp(WidthCm, 20.f, 1200.f);
			M.LengthRadiusCm = FMath::Clamp(LengthCm, 20.f, 1200.f);
		}

		if (DistMoved > 2.f)
		{
			M.LastDir = Delta / DistMoved;
			M.Idle = 0.f;
		}
		else
		{
			M.Idle += Dt;
		}
		M.LastPos = Pos;
		M.bHasLast = true;

		const float SpeedM = SpeedCmS / 100.f;
		const bool bFast = SpeedCmS > 520.f;

		// Trail marks interpolated along the movement segment (Warion RE).
		if (DistMoved > 1.2f)
		{
			const FVector2D Side = FVector2D(-Delta.Y, Delta.X) / DistMoved;
			const float Across = FMath::Abs(Side | M.Heading);
			const float TrailRadiusCm = FMath::Sqrt(FMath::Lerp(M.WidthRadiusCm * M.WidthRadiusCm,
				M.LengthRadiusCm * M.LengthRadiusCm, Across * Across));
			const int32 Count = FMath::Max(1, FMath::CeilToInt(DistMoved / FMath::Max(12.f, TrailRadiusCm * 0.32f)));
			for (int32 I = 0; I < Count; ++I)
			{
				if (WakeMarks.Num() >= WakeMaxMarks)
				{
					WakeMarks.RemoveAt(0);
				}
				FGrassWakeMark& Mark = WakeMarks.AddDefaulted_GetRef();
				Mark.Center = XY - Delta * (static_cast<float>(Count - I) / Count);
				Mark.Side = Side;
				Mark.Dir = M.LastDir;
				Mark.RadiusCm = TrailRadiusCm;
				Mark.Strength = bFast ? 1.0f : 0.92f;
				Mark.Age = 0.f;
				Mark.Life = bFast ? 2.4f : 1.85f;
				Mark.Lag = 0.45f;
				Mark.Speed = SpeedM;
				Mark.Advance = 0.f;
			}

			// Alternating side spray every 0.68 m of travel (Warion RE's V cadence).
			M.StepDistance += DistMoved / 100.f;
			if (M.StepDistance >= 0.68f)
			{
				M.StepDistance = FMath::Fmod(M.StepDistance, 0.68f);
				M.bRight = !M.bRight;
				if (WakeMarks.Num() < WakeMaxMarks)
				{
					FGrassWakeMark& Spray = WakeMarks.AddDefaulted_GetRef();
					Spray.Center = XY + Side * (M.bRight ? 1.f : -1.f) * TrailRadiusCm * 0.44f;
					Spray.Side = Side * (M.bRight ? 1.f : -1.f);
					Spray.Dir = M.LastDir;
					Spray.RadiusCm = TrailRadiusCm * 0.63f;
					Spray.Strength = 0.85f;
					Spray.Age = 0.f;
					Spray.Life = 1.5f;
					Spray.Lag = 0.45f;
					Spray.Speed = SpeedM;
					Spray.Advance = 0.f;
				}
			}
		}
		else if (Actor == LocalPawn && M.Idle < 0.2f)
		{
			// Keep a live parting circle right around the standing hero's feet.
			bool bRefreshed = false;
			for (FGrassWakeMark& Existing : WakeMarks)
			{
				if (FVector2D::DistSquared(Existing.Center, XY) < 900.f)
				{
					Existing.Center = XY;
					Existing.Age = 0.f;
					Existing.Life = FMath::Max(Existing.Life, 0.45f);
					bRefreshed = true;
					break;
				}
			}
			if (!bRefreshed && WakeMarks.Num() < WakeMaxMarks)
			{
				FGrassWakeMark& Mark = WakeMarks.AddDefaulted_GetRef();
				Mark.Center = XY;
				Mark.Dir = M.LastDir;
				Mark.RadiusCm = 105.f;
				Mark.Strength = 0.80f;
				Mark.Age = 0.f;
				Mark.Life = 0.45f;
				Mark.Lag = 0.45f;
				Mark.Speed = 0.f;
				Mark.Advance = 0.f;
			}
		}
	}

	if (WakeMarks.Num() == 0)
	{
		// Still check if any tile has residual bent indices to finish springing back.
		bool bAnyBent = false;
		for (const FTile& Tile : Tiles)
		{
			for (int32 K = 0; K < Kinds.Num(); ++K)
			{
				if (Tile.BentIndices[K].Num() > 0)
				{
					bAnyBent = true;
					break;
				}
			}
			if (bAnyBent) break;
		}
		if (!bAnyBent)
		{
			return;
		}
	}

	// Compute tight 2D bounds of all active wake marks for fast tile/instance rejection.
	FVector2D MarksMin(TNumericLimits<double>::Max(), TNumericLimits<double>::Max());
	FVector2D MarksMax(TNumericLimits<double>::Lowest(), TNumericLimits<double>::Lowest());
	for (const FGrassWakeMark& M : WakeMarks)
	{
		MarksMin.X = FMath::Min(MarksMin.X, M.Center.X - M.RadiusCm);
		MarksMin.Y = FMath::Min(MarksMin.Y, M.Center.Y - M.RadiusCm);
		MarksMax.X = FMath::Max(MarksMax.X, M.Center.X + M.RadiusCm);
		MarksMax.Y = FMath::Max(MarksMax.Y, M.Center.Y + M.RadiusCm);
	}

	const double TileSize = Cells * CellCm;
	for (FTile& Tile : Tiles)
	{
		const double TMinX = OriginCm.X + Tile.At.X * TileSize;
		const double TMinY = OriginCm.Y + Tile.At.Y * TileSize;
		const bool bOverlapsMarks = WakeMarks.Num() > 0
			&& TMinX <= MarksMax.X && (TMinX + TileSize) >= MarksMin.X
			&& TMinY <= MarksMax.Y && (TMinY + TileSize) >= MarksMin.Y;

		const bool bNear = TileDistanceCm(Tile, Focus) <= WakeRangeCm;
		for (int32 K = 0; K < Kinds.Num(); ++K)
		{
			if (!Kinds[K].bWakeInteractive)
			{
				continue;
			}
			UHierarchicalInstancedStaticMeshComponent* Part = Tile.Parts[K].Get();
			const TArray<FTransform>& Rest = Tile.RestTransforms[K];
			TSet<int32>& Bent = Tile.BentIndices[K];
			if (!Part || Rest.Num() == 0)
			{
				Bent.Reset();
				continue;
			}
			if ((!bNear || !bOverlapsMarks) && Bent.Num() == 0)
			{
				continue;
			}

			bool bDirtyPart = false;
			if (!bNear || !bOverlapsMarks)
			{
				for (const int32 Idx : Bent)
				{
					if (Rest.IsValidIndex(Idx))
					{
						Part->UpdateInstanceTransform(Idx, Rest[Idx], true, false, true);
						bDirtyPart = true;
					}
				}
				Bent.Reset();
				if (bDirtyPart)
				{
					Part->MarkRenderStateDirty();
				}
				continue;
			}

			const int32 NumInst = Rest.Num();
			for (int32 Idx = 0; Idx < NumInst; ++Idx)
			{
				const FTransform& Base = Rest[Idx];
				const FVector Loc = Base.GetLocation();
				const bool bWasBent = Bent.Contains(Idx);
				if (!bWasBent && (Loc.X < MarksMin.X || Loc.X > MarksMax.X || Loc.Y < MarksMin.Y || Loc.Y > MarksMax.Y))
				{
					continue;
				}

				FVector2D PushVec = FVector2D::ZeroVector;
				float MaxPush = 0.f;
				for (const FGrassWakeMark& M : WakeMarks)
				{
					const double DX = Loc.X - M.Center.X;
					const double DY = Loc.Y - M.Center.Y;
					const double R = static_cast<double>(M.RadiusCm);
					if (FMath::Abs(DX) > R || FMath::Abs(DY) > R)
					{
						continue;
					}
					const double DistSq = DX * DX + DY * DY;
					if (DistSq >= R * R)
					{
						continue;
					}
					const float Dist = static_cast<float>(FMath::Sqrt(DistSq));
					const float T = FMath::Clamp(M.Age / FMath::Max(M.Life, 0.01f), 0.f, 1.f);
					// Smoothstep recovery, no sudden change at the end of the V (Warion RE).
					const float Force = M.Strength * (1.f - T * T * (3.f - 2.f * T));
					// Only forward progress opens this part of the V (Warion RE).
					const float Spread = FMath::Min(M.RadiusCm * 1.9f, M.Advance * 0.44f);
					const float Width = M.RadiusCm * 0.44f + Spread;
					const float Push = Force * FMath::Clamp(M.Speed * 0.45f, 0.2f, 1.f);
					// Prolong the compression in the direction of travel (Warion RE).
					const float Pressure = Force * FMath::Exp(-M.Age / FMath::Max(M.Lag, 0.05f));
					float Amount = Pressure;
					FVector2D OutDir = Dist > 1.f ? FVector2D(DX / Dist, DY / Dist) : (M.Dir.IsNearlyZero() ? FVector2D(1.f, 0.f) : M.Dir);
					if (!M.Side.IsNearlyZero())
					{
						// Side stamps push outward along the V's wings (Warion RE).
						const FVector2D ToPoint = FVector2D(DX, DY);
						const float AlongSide = ToPoint | M.Side;
						if (FMath::Abs(AlongSide) < Width && FMath::Abs(DY) < M.RadiusCm)
						{
							Amount = FMath::Max(Amount, Push * 0.60f * (1.f - FMath::Abs(AlongSide) / Width));
							OutDir = M.Side * (AlongSide >= 0.f ? 1.f : -1.f);
						}
					}
					else if (!M.Dir.IsNearlyZero())
					{
						// Blend radial parting with forward wake lean.
						OutDir = (OutDir * 0.72f + M.Dir * 0.28f).GetSafeNormal();
					}
					if (Amount <= 0.01f)
					{
						continue;
					}
					const float Falloff = FMath::Square(1.f - Dist / M.RadiusCm);
					PushVec += OutDir * Amount * Falloff;
					MaxPush = FMath::Max(MaxPush, Amount * Falloff);
				}

				if (MaxPush > 0.015f)
				{
					const float Clamped = FMath::Clamp(MaxPush, 0.f, 1.f);
					const FVector2D Dir2D = PushVec.GetSafeNormal();
					const FVector BendAxis(-Dir2D.Y, Dir2D.X, 0.f);
					const float BendRad = FMath::DegreesToRadians(66.f * Clamped);
					const FQuat BendRot(BendAxis, BendRad);
					FVector Scale = Base.GetScale3D();
					Scale.Z *= (1.f - 0.30f * Clamped);
					const FTransform BentTx(BendRot * Base.GetRotation(), Loc, Scale);
					Part->UpdateInstanceTransform(Idx, BentTx, true, false, true);
					Bent.Add(Idx);
					bDirtyPart = true;
				}
				else if (bWasBent)
				{
					Part->UpdateInstanceTransform(Idx, Base, true, false, true);
					Bent.Remove(Idx);
					bDirtyPart = true;
				}
			}

			if (bDirtyPart)
			{
				Part->MarkRenderStateDirty();
			}
		}
	}
}

int32 UBSMeadowGrassSubsystem::StandingCount() const
{
	int32 Count = 0;
	for (const FTile& Tile : Tiles)
	{
		for (const int32 Each : Tile.PartCount)
		{
			Count += Each;
		}
	}
	return Count;
}

int32 UBSMeadowGrassSubsystem::CountNear(const FVector2D& At, float RadiusCm) const
{
	int32 Count = 0;
	const FVector Point(At.X, At.Y, 0.0);
	for (const FTile& Tile : Tiles)
	{
		if (TileDistanceCm(Tile, Point) > RadiusCm)
		{
			continue;
		}
		for (const TWeakObjectPtr<UHierarchicalInstancedStaticMeshComponent>& Weak : Tile.Parts)
		{
			const UHierarchicalInstancedStaticMeshComponent* Part = Weak.Get();
			for (int32 Index = 0; Part && Index < Part->GetInstanceCount(); ++Index)
			{
				FTransform Transform;
				if (Part->GetInstanceTransform(Index, Transform, true) && FVector::Dist2D(Transform.GetLocation(), Point) <= RadiusCm)
				{
					++Count;
				}
			}
		}
	}
	return Count;
}

void UBSMeadowGrassSubsystem::LogMemory(const FString& Label) const
{
	// Capacity, including slack. Only the inner arrays of unloaded parts must shrink to zero.
	// Mesh assets, HISM component storage and GPU buffers are outside these CPU counters.
	// A sparse TSet counts inline allocation flags even when empty. The outer array
	// already includes that storage. Measure growth above an empty set on this build.
	const SIZE_T EmptySetBytes = TSet<int32>().GetAllocatedSize();
	uint64 Layout = Tiles.GetAllocatedSize();
	uint64 Heights = 0, Rest = 0, Bent = 0, Inactive = 0;
	int32 LiveTiles = 0;
	for (const FTile& Tile : Tiles)
	{
		Layout += Tile.Weight.GetAllocatedSize() + Tile.Parts.GetAllocatedSize() + Tile.PartCount.GetAllocatedSize()
			+ Tile.Made.GetAllocatedSize() + Tile.RestTransforms.GetAllocatedSize() + Tile.BentIndices.GetAllocatedSize();
		Heights += Tile.Height.GetAllocatedSize();
		bool bLive = false;
		for (int32 K = 0; K < Tile.RestTransforms.Num(); ++K)
		{
			const uint64 Transforms = Tile.RestTransforms[K].GetAllocatedSize();
			const SIZE_T SetBytes = Tile.BentIndices[K].GetAllocatedSize();
			const uint64 Indices = SetBytes > EmptySetBytes ? SetBytes - EmptySetBytes : 0;
			Rest += Transforms;
			Bent += Indices;
			if (Tile.Parts[K].IsValid()) bLive = true;
			else Inactive += Transforms + Indices;
		}
		if (bLive) ++LiveTiles;
	}
	if (Inactive != 0)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("MeadowMemory %s: unloaded parts still hold %llu bytes"), *Label, Inactive);
	}
	const FPlatformMemoryStats Memory = FPlatformMemory::GetStats();
	UE_LOG(LogBrokenSky, Display, TEXT("MeadowMemory %s on=%d settled=%d tiles=%d live=%d instances=%d made=%d freed=%d layout=%llu heights=%llu rest=%llu bent=%llu inactive=%llu working_set=%llu commit=%llu"),
		*Label, bOn, bSettled, Tiles.Num(), LiveTiles, StandingCount(), PartsMade, PartsFreed,
		Layout, Heights, Rest, Bent, Inactive, uint64(Memory.UsedPhysical), uint64(Memory.UsedVirtual));
}

FString UBSMeadowGrassSubsystem::Describe() const
{
	if (!bActive)
	{
		return Off.IsEmpty() ? FString(TEXT("none (not the zone)")) : Off;
	}
	TArray<FString> PerKind;
	int32 Parts = 0;
	for (int32 KindIndex = 0; KindIndex < Kinds.Num(); ++KindIndex)
	{
		int32 Count = 0;
		int32 KindParts = 0;
		for (const FTile& Tile : Tiles)
		{
			Count += Tile.PartCount[KindIndex];
			KindParts += Tile.Parts[KindIndex].IsValid() ? 1 : 0;
		}
		Parts += KindParts;
		PerKind.Add(FString::Printf(TEXT("%s %d in %d"), *Kinds[KindIndex].Name, Count, KindParts));
	}
	return FString::Printf(TEXT("%s; %d tiles of %.0f m in the file, %d kinds; standing near the camera (%.0f, %.0f): %d instances in %d parts (%s); %d waiting%s; %d made and %d given back so far in %.1f ms of work; %d tiles asked again"),
		bOn ? TEXT("on") : TEXT("off (BS.MeadowGrass 0)"), Tiles.Num(), Cells * CellCm / 100.f, Kinds.Num(), LastCamera.X, LastCamera.Y,
		StandingCount(), Parts, *FString::Join(PerKind, TEXT(", ")), Waiting, bSettled ? TEXT(" (settled)") : TEXT(""), PartsMade, PartsFreed,
		WorkSeconds * 1000.0, Retraced);
}
