#pragma once

#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSMeadowGrass.generated.h"

class AActor;
class UHierarchicalInstancedStaticMeshComponent;
class UMaterialParameterCollection;
class UStaticMesh;

/**
 * The meadow's grass where the Landscape's own grass is held down.
 *
 * The zone's grass is Landscape grass: its weight is the paint times the flora's mask (Tools/Flora/grass_mask.py), and
 * the mask holds the lushness down to a low lawn (10 cm turf, which reads as the paint) inside Highcrown, in Dawnglade's
 * yards and round its square. The mask is a texture and the weights are stored in the level, and neither may change
 * here, so this grows the open meadow's own grass kinds (the meshes, bands and sizes of Tools/Flora/grass_table.py's
 * Grass, with its densities and draw distances but for the long grass and the swathes, which the file makes denser and
 * the long grass farther, so a lawn reads from afar) on those places from a data file of its own:
 * Tools/Fill/plan_grass.py decides outside the editor, metre by metre, what weight the grass would have there, and writes
 * Content/BrokenSky/Data/world_grass.json (tiles of 64 x 64 m, a byte per Landscape vertex, zlib and base64). Since the
 * woods were thinned to a third of their trees (BSForestThin.h) the file also grows it on the woods' forest floor, where the
 * sun now reaches the ground.
 *
 * Like the engine's Landscape grass it is made only near the camera, a tile and a kind at a time, and given back when the
 * camera has gone: a kind's tiles within its draw distance stand, each one hierarchical instanced component. Each kind
 * lays a jittered grid of its density over a tile and keeps a place where the weight lies in its band and is at least a
 * random number, and a thin tuft is a short one, as the engine does (LandscapeGrass.cpp). The ground is a trace at each
 * Landscape vertex that must meet the Landscape and nothing else, and a place keeps a metre from any vertex that met
 * something else, so nothing grows on the paving, at a wall's or a house's foot, under a bridge or at a tree's trunk; a place
 * between vertices takes the lower of the cell's two triangle heights, so no tuft floats. A changed density or draw
 * distance setting makes every part again.
 *
 * Only what is drawn: no collision, no shadow, nothing a server needs. A dedicated server makes none of it; a client and
 * single player make the same from the same file. grass.densityScale and grass.CullDistanceScale (the game's settings)
 * thin it and draw it nearer as they do the Landscape's grass.
 *
 * Commands: BSMeadowGrass (one line: the tiles, the kinds, what stands near the camera, what waits), BSMeadowGrassExpect
 * <fewest instances> [<x cm> <y cm> <radius m>] (a test's check: an error line when fewer stand near the camera or round
 * the point, or work still waits), BSMeadowGrassExpect none (an error line when any stands). BS.MeadowGrass 0 takes it all
 * away while the game runs (1 brings it back); -BSNoMeadowGrass on the command line makes none.
 */
UCLASS()
class BROKENSKY_API UBSMeadowGrassSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	/** One line: the file's tiles and kinds, what stands now per kind, what waits, the work's time. */
	FString Describe() const;

	/** On-demand CPU allocations for streamed tile data, separate from the process totals. */
	void LogMemory(const FString& Label) const;

	/** Instances standing now (all kinds). */
	int32 StandingCount() const;

	/** Instances standing now within RadiusCm of a point (seen from above; a test's check). */
	int32 CountNear(const FVector2D& At, float RadiusCm) const;

	/** Nothing waits to be made or taken away for the camera where it is now. */
	bool IsSettled() const { return bSettled; }

	/** Takes everything away now and builds nothing until bOn again (the variable BS.MeadowGrass does this). */
	void SetOn(bool bOn);

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	struct FKind
	{
		FString Name;
		int32 Mesh = INDEX_NONE;              // into Meshes
		float Density = 0.f;                  // places per 100 m2 at weight 1, as a Landscape grass variety's
		float CullStart = 0.f;                // cm
		float CullEnd = 0.f;
		FVector2f Scale = FVector2f(1.f, 1.f);
		FVector2f ScaleZ = FVector2f(-1.f, -1.f);   // the height alone (x < 0: as Scale)
		FVector2f Band = FVector2f(0.f, 1.f);       // kept where band.x < weight <= band.y
		float Attenuate = -1.f;               // a kept tuft's size grows from Scale.x at this weight to Scale.y at 1 (< 0: off)
		bool bAlign = true;                   // leans with the ground
		float WindCm = 0.f;                   // sways to this distance (0: never)
		bool bWakeInteractive = false;        // parts and flattens under hero/mount/creatures (Warion RE GrassWake)
	};

	struct FGrassWakeMark
	{
		FVector2D Center = FVector2D::ZeroVector;
		FVector2D Dir = FVector2D::ZeroVector;
		FVector2D Side = FVector2D::ZeroVector;   // perpendicular to the trail's travel (Warion RE's V)
		float RadiusCm = 115.f;
		float Strength = 0.9f;
		float Age = 0.f;
		float Life = 1.8f;
		float Lag = 0.45f;                        // exponential pressure decay time (Warion RE's LagTau)
		float Speed = 0.f;                        // the mover's speed when the mark was laid
		float Advance = 0.f;                      // how far the trail head has moved past this mark
	};

	struct FTrackedMover
	{
		TWeakObjectPtr<AActor> Actor;
		FVector LastPos = FVector::ZeroVector;
		FVector2D LastDir = FVector2D::ZeroVector;
		float StepAccum = 0.f;
		bool bHasLast = false;
		float StepDistance = 0.f;                 // metres walked since the last side spray (Warion RE: 0.68 m cadence)
		bool bRight = false;                      // which side the next spray goes to (alternates)
		float Idle = 0.f;                         // seconds without movement (Warion RE closes the trail after 0.2)
		float WidthRadiusCm = 90.f;               // the mover's footprint half-width (Warion RE: 0.85 m, mounted x1.5)
		float LengthRadiusCm = 90.f;              // the mover's footprint half-length (mounted x2.1)
		FVector2D Heading = FVector2D::ZeroVector; // the mover's facing (zero: circular footprint)
	};

	struct FTile
	{
		FIntPoint At;                         // tile column and row
		TArray<uint8> Weight;                 // (Cells + 1)^2 vertex weights, 0..255
		TArray<float> Height;                 // the same vertices: the Landscape's height there, or NAN (no Landscape: something stands there)
		int32 TracedRows = 0;                 // vertex rows traced so far (Cells + 1: all)
		TArray<TWeakObjectPtr<UHierarchicalInstancedStaticMeshComponent>> Parts;   // one per kind (null: none made)
		TArray<int32> PartCount;              // instances in each part
		TArray<bool> Made;                    // each kind made for this tile (a kind with no place on it has no part)
		TArray<TArray<FTransform>> RestTransforms;   // cached rest transforms for wake-interactive kinds
		TArray<TSet<int32>> BentIndices;             // instance indices currently displaced by wake marks
		int32 Missed = 0;                     // vertices whose trace met nothing at all: asked again RetraceSeconds after
		double TracedAt = 0.0;                // when its last row was traced
	};

	void Tick();
	void TickWake();
	void UpdateLiveWind(UWorld& World);
	void RestoreAuthoredWind(UWorld& World);
	bool LoadFile(UWorld& World);
	void ClearAll();
	bool TraceRows(FTile& Tile, double Until);
	void MakePart(FTile& Tile, int32 KindIndex);
	void FreePart(FTile& Tile, int32 KindIndex);
	float TileDistanceCm(const FTile& Tile, const FVector& From) const;

	UPROPERTY(Transient)
	TObjectPtr<AActor> Holder;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> Meshes;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialParameterCollection> FloraMPC;

	TArray<FKind> Kinds;
	TArray<FTile> Tiles;
	TArray<FGrassWakeMark> WakeMarks;
	TArray<FTrackedMover> TrackedMovers;
	FVector2D OriginCm = FVector2D::ZeroVector;    // world X and Y of vertex 0, 0
	float CellCm = 100.f;
	int32 Cells = 64;                              // cells a tile is across
	int32 Seed = 0;
	FTimerHandle Timer;
	FTimerHandle WakeTimer;
	bool bActive = false;                          // the zone, not a server, a file that was read
	bool bOn = true;
	bool bSettled = false;
	bool bCatchingUp = true;                       // after the start or a jump of the camera: JumpBudgetSeconds until settled
	bool bFloraWindCaptured = false;
	bool bFloraWindModified = false;
	float BaseWindStrength = 1.f;
	float BaseWindDirectionDeg = 25.f;
	float BaseGustSpeed = 1.f;
	float BaseCalmBetweenGusts = 0.5f;
	float UsedDensityScale = -1.f;                 // grass.densityScale and grass.CullDistanceScale the parts were made with
	float UsedCullScale = -1.f;
	int32 Retraced = 0;                            // tiles traced again because a trace met nothing
	int32 Waiting = 0;                             // parts wanted but not made at the last tick
	double WorkSeconds = 0.0;                      // all the work so far
	double LastWakeTime = 0.0;
	double LastMoverScanTime = 0.0;
	int32 PartsMade = 0;
	int32 PartsFreed = 0;
	FVector LastCamera = FVector::ZeroVector;
	FString Off;                                   // why there is none (empty: there is)
};
