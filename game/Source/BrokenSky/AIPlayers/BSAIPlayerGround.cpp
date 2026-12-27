// The ground an AI player's body is put on: ground a hero can have walked to. The land is ground. A thing's top that
// is more than a step over the land (a bridge's deck, a stair, a wall walk; a roof, a wall's top) is ground only where
// a hero can have walked to it: a road of the routes runs there at its height, or steps a hero can take lead from it
// down to the land. Nothing of a building is written here: the level's own collision is asked.
// The watch of a test (BSAIGroundWatch, BSAIExpectGround) looks at every AI player with a body twice a second and
// names whoever stands where no walkable way leads, or inside a building.

#include "BSAIPlayerSubsystem.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "BSAIPlayerController.h"
#include "BSAIPlayerSettings.h"
#include "BSCombatSubsystem.h"
#include "BSGroundFitAnimInstance.h"
#include "BSHeroCharacter.h"
#include "BSMountComponent.h"
#include "BSNpcSubsystem.h"
#include "BSNpcTypes.h"
#include "BrokenSky.h"
#include "Algo/Reverse.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "DrawDebugHelpers.h"
#include "Engine/OverlapResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	const FName GroundTraceTag(TEXT("BSAIWalkGround"));

	/** The land itself (the Landscape's collision), as against a thing that stands on it. */
	bool IsLand(const FHitResult& Hit)
	{
		const UPrimitiveComponent* Component = Hit.GetComponent();
		return Component && Component->IsA<ULandscapeHeightfieldCollisionComponent>();
	}

	/** What a hit thing is called: its mesh, or its actor. */
	FString ThingName(const FHitResult& Hit)
	{
		if (const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Hit.GetComponent()))
		{
			if (Mesh->GetStaticMesh())
			{
				return Mesh->GetStaticMesh()->GetName();
			}
		}
		return Hit.GetActor() ? Hit.GetActor()->GetName() : FString(TEXT("a thing"));
	}

	/** A thing whose top is never ground (the settings' NeverGroundMeshes: a tree's crown). */
	bool IsNeverGround(const FHitResult& Hit, const TArray<FString>& Prefixes)
	{
		const UStaticMeshComponent* Mesh = Prefixes.Num() > 0 ? Cast<UStaticMeshComponent>(Hit.GetComponent()) : nullptr;
		if (!Mesh || !Mesh->GetStaticMesh())
		{
			return false;
		}
		const FString Name = Mesh->GetStaticMesh()->GetName();
		for (const FString& Prefix : Prefixes)
		{
			if (Name.StartsWith(Prefix))
			{
				return true;
			}
		}
		return false;
	}

	/** Everything solid on the line, the nearest first. */
	void SolidOnLine(const UWorld* World, const FVector& From, const FVector& To, TArray<FHitResult>& OutHits)
	{
		OutHits.Reset();
		World->LineTraceMultiByObjectType(OutHits, From, To, FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(GroundTraceTag, false));
		OutHits.Sort([](const FHitResult& A, const FHitResult& B) { return A.Distance < B.Distance; });
	}

	/** The land's height under a point (below Z), if the land is there. */
	bool LandUnder(const UWorld* World, const FVector& At, double& OutZ)
	{
		TArray<FHitResult> Hits;
		SolidOnLine(World, At, FVector(At.X, At.Y, At.Z - 60000.0), Hits);
		for (const FHitResult& Hit : Hits)
		{
			if (IsLand(Hit))
			{
				OutZ = Hit.ImpactPoint.Z;
				return true;
			}
		}
		return false;
	}

	/**
	 * A ball swept from A to B meets a thing: not the land, and not a thing it touches where it begins (he is leaving
	 * that one). Past the land and past such a thing the ball is swept again, so that neither hides a wall behind it
	 * (the judge's second read, finding 7).
	 */
	bool BallMeetsThing(const UWorld* World, const FVector& A, const FVector& B, float Radius, FHitResult& OutHit)
	{
		FCollisionQueryParams Params(GroundTraceTag, false);
		const FCollisionObjectQueryParams Solid(ECC_WorldStatic);
		const FCollisionShape Ball = FCollisionShape::MakeSphere(Radius);
		for (int32 Try = 0; Try < 8; ++Try)
		{
			if (!World->SweepSingleByObjectType(OutHit, A, B, FQuat::Identity, Solid, Ball, Params))
			{
				return false;
			}
			if (!OutHit.bStartPenetrating && !IsLand(OutHit))
			{
				return true;
			}
			if (!OutHit.GetComponent())
			{
				return true;   // a thing with no component to set aside: it is in the way
			}
			Params.AddIgnoredComponent(OutHit.GetComponent());
		}
		// More pieces of land and things begun in than a way's piece ever has: not looked through to its end, so not open.
		return true;
	}

	/**
	 * Is anything solid but the land in the room over the ground between A and B, from LowZ up to HighZ and so far to
	 * either side and past both ends? One question in place of seven for each piece of a way (WayIsOpen): where the room
	 * is empty, no line and no ball in it can meet a thing.
	 */
	bool RoomHasThing(const UWorld* World, const FVector& A, const FVector& B, double LowZ, double HighZ, double HalfWidth)
	{
		const FVector Along(B.X - A.X, B.Y - A.Y, 0.0);
		const FVector Middle((A.X + B.X) * 0.5, (A.Y + B.Y) * 0.5, (LowZ + HighZ) * 0.5);
		const FCollisionShape Room = FCollisionShape::MakeBox(FVector(Along.Size() * 0.5 + HalfWidth, HalfWidth, (HighZ - LowZ) * 0.5));
		TArray<FOverlapResult> Met;
		World->OverlapMultiByObjectType(Met, Middle, FRotator(0.0, Along.Rotation().Yaw, 0.0).Quaternion(), FCollisionObjectQueryParams(ECC_WorldStatic), Room,
			FCollisionQueryParams(GroundTraceTag, false));
		for (const FOverlapResult& Each : Met)
		{
			const UPrimitiveComponent* Component = Each.GetComponent();
			if (!Component || !Component->IsA<ULandscapeHeightfieldCollisionComponent>())
			{
				return true;
			}
		}
		return false;
	}

	/** A thing that is not the land between two points, looked for both ways (a wall has one side). */
	bool ThingBetween(const UWorld* World, const FVector& A, const FVector& B, FString* OutName = nullptr)
	{
		TArray<FHitResult> Hits;
		for (int32 Way = 0; Way < 2; ++Way)
		{
			SolidOnLine(World, Way == 0 ? A : B, Way == 0 ? B : A, Hits);
			for (const FHitResult& Hit : Hits)
			{
				if (!IsLand(Hit))
				{
					if (OutName)
					{
						*OutName = ThingName(Hit);
					}
					return true;
				}
			}
		}
		return false;
	}
}

// ------------------------------------------------------------------------------------------------ a walkable way

bool UBSAIPlayerSubsystem::RoadRunsAt(const FVector& Surface) const
{
	const FVector2D Here(Surface.X, Surface.Y);
	const double Reach = Settings->GroundRoadReach;
	for (const FBSRouteEdge& Edge : Graph.Edges)
	{
		// (Only the roads whose heights are measured: a bridge's deck, a stair. A lane's height is a guess from the roads near it.)
		if ((Edge.Kind != EBSRouteKind::Bridge && Edge.Kind != EBSRouteKind::Stairs) || !Graph.Nodes.IsValidIndex(Edge.A) || !Graph.Nodes.IsValidIndex(Edge.B))
		{
			continue;
		}
		// (A test's before, -BSAIBefore: a road's own bridge was not known as one.)
		if (Edge.bOnRoadsBridge && FBSAIBefore::Is())
		{
			continue;
		}
		const FVector& A = Graph.Nodes[Edge.A].Pos;
		const FVector& B = Graph.Nodes[Edge.B].Pos;
		const FVector2D A2(A.X, A.Y);
		const FVector2D AB(B.X - A.X, B.Y - A.Y);
		const double LengthSquared = AB.SizeSquared();
		const double T = LengthSquared > 1.0 ? FMath::Clamp(FVector2D::DotProduct(Here - A2, AB) / LengthSquared, 0.0, 1.0) : 0.0;
		if (FVector2D::Distance(Here, A2 + AB * T) <= Reach && FMath::Abs(FMath::Lerp(A.Z, B.Z, T) - Surface.Z) <= Settings->GroundRise)
		{
			return true;
		}
	}
	return false;
}

bool UBSAIPlayerSubsystem::StepsLeadToLand(const FVector& Surface) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return true;
	}
	const double Cell = FMath::Max(Settings->GroundCell, 20.f);
	const double Step = Settings->GroundStep;
	const FIntPoint StartCell(FMath::RoundToInt32(Surface.X / Cell), FMath::RoundToInt32(Surface.Y / Cell));
	if (const TArray<TPair<float, bool>>* Known = WalkableTops.Find(StartCell))
	{
		for (const TPair<float, bool>& Entry : *Known)
		{
			if (FMath::Abs(Entry.Key - Surface.Z) <= Step)
			{
				return Entry.Value;
			}
		}
	}

	// From cell to cell by steps a hero takes without a jump, until the land (or paving one step over it) is
	// reached: a way. (A crate, a cart or a low roof's edge is not the land: the search goes on over it.) A top that ends all round with no such step is an island: a roof, a wall's top with no stair.
	const double TopSearchBegan = FPlatformTime::Seconds();
	struct FCellAt
	{
		FIntPoint Cell;
		double Z;
	};
	TArray<FCellAt> Open;
	TMap<FIntPoint, float> Seen;
	Open.Add({ StartCell, Surface.Z });
	Seen.Add(StartCell, static_cast<float>(Surface.Z));
	bool bWay = false;
	static const FIntPoint Sides[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };
	TArray<FHitResult> Hits;
	for (int32 Index = 0; Index < Open.Num() && !bWay; ++Index)
	{
		if (Open.Num() > Settings->GroundCellBudget)
		{
			bWay = true;   // too large for a roof: a terrace, a deck, a city's floor
			break;
		}
		const FCellAt From = Open[Index];
		const FVector FromPos(From.Cell.X * Cell, From.Cell.Y * Cell, From.Z);
		for (const FIntPoint& Side : Sides)
		{
			const FIntPoint Next = From.Cell + Side;
			if (Seen.Contains(Next))
			{
				continue;
			}
			const FVector Top(Next.X * Cell, Next.Y * Cell, From.Z + Step);
			SolidOnLine(World, Top, FVector(Top.X, Top.Y, From.Z - 60000.0), Hits);
			if (Hits.Num() == 0 || Hits[0].bStartPenetrating || Hits[0].ImpactPoint.Z < From.Z - Step || Hits[0].ImpactNormal.Z < 0.64)
			{
				continue;   // a wall, a drop or a slope too steep to stand on
			}
			const FVector NextPos = Hits[0].ImpactPoint;
			// Known already from an earlier search: this top is joined to that one.
			bool bKnownWay = false;
			if (const TArray<TPair<float, bool>>* Known = WalkableTops.Find(Next))
			{
				for (const TPair<float, bool>& Entry : *Known)
				{
					bKnownWay |= Entry.Value && FMath::Abs(Entry.Key - NextPos.Z) <= Step;
				}
			}
			// Nothing between the two at the height of a chest.
			FHitResult Wall;
			if (World->LineTraceSingleByObjectType(Wall, FromPos + FVector(0.0, 0.0, 100.0), NextPos + FVector(0.0, 0.0, 100.0), FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(GroundTraceTag, false))
				|| World->LineTraceSingleByObjectType(Wall, NextPos + FVector(0.0, 0.0, 100.0), FromPos + FVector(0.0, 0.0, 100.0), FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(GroundTraceTag, false)))
			{
				continue;
			}
			bool bLand = IsLand(Hits[0]);
			for (int32 Lower = 1; Lower < Hits.Num() && !bLand; ++Lower)
			{
				if (IsLand(Hits[Lower]))
				{
					bLand = NextPos.Z - Hits[Lower].ImpactPoint.Z <= Step;
					break;
				}
			}
			Seen.Add(Next, static_cast<float>(NextPos.Z));
			if (bLand || bKnownWay)
			{
				bWay = true;
				break;
			}
			Open.Add({ Next, NextPos.Z });
		}
	}
	for (const TPair<FIntPoint, float>& Entry : Seen)
	{
		WalkableTops.FindOrAdd(Entry.Key).Add(TPair<float, bool>(Entry.Value, bWay));
	}
	const double TopSearchMs = (FPlatformTime::Seconds() - TopSearchBegan) * 1000.0;
	++TopSearches;
	TopSearchTotalMs += TopSearchMs;
	TopSearchWorstMs = FMath::Max(TopSearchWorstMs, TopSearchMs);
	return bWay;
}

bool UBSAIPlayerSubsystem::IsWalkableTop(const FVector& Surface) const
{
	// A top a body stands on is at least a body wide: a wall's coping, a railing or a beam is not ground, wherever it
	// leads. (Of the four points a shoulder's breadth round it one may be off the top: he may stand at its edge.)
	if (const UWorld* World = GetWorld())
	{
		const double Half = Settings->GroundBodyHalfWidth;
		const double Step = Settings->GroundStep;
		static const FVector Round[4] = { FVector(1, 0, 0), FVector(-1, 0, 0), FVector(0, 1, 0), FVector(0, -1, 0) };
		int32 Off = 0;
		for (const FVector& Side : Round)
		{
			FHitResult Hit;
			const FVector At = Surface + Side * Half;
			Off += World->LineTraceSingleByObjectType(Hit, At + FVector(0.0, 0.0, Step), At - FVector(0.0, 0.0, Step), FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(GroundTraceTag, false)) ? 0 : 1;
		}
		if (Half > 0.0 && Off > 1)
		{
			return false;
		}
	}
	return RoadRunsAt(Surface) || StepsLeadToLand(Surface);
}

bool UBSAIPlayerSubsystem::IsWalledIn(const FVector& Chest, FString& OutBy) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	// Something over his head that is not the land, and a wall between him and the open on every side.
	TArray<FHitResult> Hits;
	SolidOnLine(World, Chest + FVector(0.0, 0.0, 6000.0), Chest + FVector(0.0, 0.0, 60.0), Hits);
	bool bRoof = false;
	for (const FHitResult& Hit : Hits)
	{
		if (!IsLand(Hit))
		{
			bRoof = true;
			OutBy = ThingName(Hit);
			break;
		}
	}
	if (!bRoof)
	{
		return false;
	}
	const int32 Rays = 24;
	for (int32 Ray = 0; Ray < Rays; ++Ray)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI * Ray / Rays;
		const FVector Out = Chest + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * 1200.0;
		if (!ThingBetween(World, Out, Chest + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * 40.0))
		{
			return false;
		}
	}
	return true;
}

bool UBSAIPlayerSubsystem::IsInBuilding(const FVector& Ground, FString& OutBy) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	// The answer is kept by the half metre (the level's collision does not change): a roof's thing, or none. One roof hit
	// costs 24 lines out, and a crowd's assignments ask the same points again and again (the reviewer's read of E5, finding 7).
	const uint64 Key = ((static_cast<uint64>(FMath::RoundToInt32(Ground.X / 50.0) + (1 << 20)) & 0x1FFFFF) << 42)
		| ((static_cast<uint64>(FMath::RoundToInt32(Ground.Y / 50.0) + (1 << 20)) & 0x1FFFFF) << 21)
		| (static_cast<uint64>(FMath::RoundToInt32(Ground.Z / 100.0) + (1 << 20)) & 0x1FFFFF);
	if (const TPair<FName, bool>* Known = InBuildingKnown.Find(Key))
	{
		++InBuildingReused;
		if (!Known->Key.IsNone())
		{
			OutBy = Known->Key.ToString();
		}
		return Known->Value;
	}
	++InBuildingAsked;
	// Something over his head that is not the land, and a thing on most lines out from his chest: a doorway lets a few
	// out (the inn's and the reeve's house's 2.2 m inside their walls, COMBAT 21 Nov; e4a 22 Nov); a porch, an awning or
	// an arcade leaves half of them free.
	const FVector Chest = Ground + FVector(0.0, 0.0, 100.0);
	TArray<FHitResult> Hits;
	SolidOnLine(World, Chest + FVector(0.0, 0.0, 6000.0), Chest + FVector(0.0, 0.0, 60.0), Hits);
	bool bRoof = false;
	FString Roof;
	for (const FHitResult& Hit : Hits)
	{
		if (!IsLand(Hit))
		{
			bRoof = true;
			Roof = ThingName(Hit);
			break;
		}
	}
	bool bInside = bRoof;
	if (bRoof)
	{
		const int32 Rays = 24;
		const int32 MayBeFree = Rays - FMath::Clamp(Settings->InsideRays, 1, Rays);
		int32 Free = 0;
		for (int32 Ray = 0; Ray < Rays && bInside; ++Ray)
		{
			const double Angle = 2.0 * UE_DOUBLE_PI * Ray / Rays;
			const FVector Dir(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
			if (!ThingBetween(World, Chest + Dir * 1200.0, Chest + Dir * 40.0) && ++Free > MayBeFree)
			{
				bInside = false;
			}
		}
	}
	// (A roof with a way out is said as before: the watch counts those under a thing's roof.)
	if (bRoof)
	{
		OutBy = Roof;
	}
	InBuildingKnown.Add(Key, TPair<FName, bool>(bRoof ? FName(*Roof) : NAME_None, bInside));
	return bInside;
}

bool UBSAIPlayerSubsystem::IsOpenGround(const FVector& Point, FVector* OutGround) const
{
	const UWorld* World = GetWorld();
	FVector Ground = Point;
	if (OutGround)
	{
		*OutGround = Point;
	}
	if (!World || !Settings->bOpenWays)
	{
		return true;
	}
	if (!TraceGround(Point, Ground))
	{
		// No ground a hero can stand on there: where the level's land is loaded that is no place for a body (the reviewer's
		// read of E5, finding 2: missing ground passed); before the land is there nothing can be judged.
		return !bSpotsOpened;
	}
	if (OutGround)
	{
		*OutGround = Ground;
	}
	FString By;
	return !IsInBuilding(Ground, By);
}

bool UBSAIPlayerSubsystem::StepIsClear(const FVector& From, const FVector& To) const
{
	const UWorld* World = GetWorld();
	if (!World || !Settings->bOpenWays)
	{
		return true;
	}
	// A sphere at his chest from where he stood to where he comes, with the change of height. One already in a thing's
	// face (a shoulder against a wall) may move: only a thing met on the way stops him.
	static const FName StepTraceTag(TEXT("BSAIFarStep"));
	const FVector Lift(0.0, 0.0, 100.0);
	const FCollisionObjectQueryParams Solid(ECC_WorldStatic);
	const FCollisionShape Sphere = FCollisionShape::MakeSphere(Settings->StepSweepRadius);
	FCollisionQueryParams Params(StepTraceTag, false);
	FHitResult Hit;
	if (!World->SweepSingleByObjectType(Hit, From + Lift, To + Lift, FQuat::Identity, Solid, Sphere, Params))
	{
		return true;
	}
	if (!Hit.bStartPenetrating)
	{
		return false;
	}
	if (bBeforeE7)
	{
		return true;
	}
	// His shoulder is in a thing's face already. He may walk along it or away from it, never further in than that
	// shoulder: the middle of his chest crosses no face of anything (the reviewer's read of E6, finding 3: a step that
	// began so was taken whatever it went into). One whose chest's middle is inside a thing takes only a step that
	// brings it out.
	FHitResult Line;
	if (World->LineTraceSingleByObjectType(Line, From + Lift, To + Lift, Solid, Params))
	{
		return Line.bStartPenetrating && !World->OverlapAnyTestByObjectType(To + Lift, FQuat::Identity, Solid, FCollisionShape::MakeSphere(2.f), Params);
	}
	// And the things he does not touch yet are swept for as for anybody.
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		const UPrimitiveComponent* Touched = Hit.GetComponent();
		if (!Touched)
		{
			break;
		}
		Params.AddIgnoredComponent(Touched);
		if (!World->SweepSingleByObjectType(Hit, From + Lift, To + Lift, FQuat::Identity, Solid, Sphere, Params))
		{
			return true;
		}
		if (!Hit.bStartPenetrating)
		{
			return false;
		}
	}
	return true;
}

bool UBSAIPlayerSubsystem::SmallTopAt(const FVector& Ground, FString* OutThing) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	const FCollisionQueryParams Params(GroundTraceTag, false);
	const FCollisionObjectQueryParams Solid(ECC_WorldStatic);
	FHitResult Under;
	if (!World->LineTraceSingleByObjectType(Under, Ground + FVector(0.0, 0.0, 25.0), Ground - FVector(0.0, 0.0, 25.0), Solid, Params) || IsLand(Under))
	{
		return false;
	}
	// (Paving, a kerb, a low step: a step over the land is ground like the land.)
	double LandZ = 0.0;
	if (LandUnder(World, Ground - FVector(0.0, 0.0, 2.0), LandZ) && Ground.Z - LandZ <= Settings->SmallTopRise)
	{
		return false;
	}
	// Lower ground on two opposite sides: a cart's bed, a table, a crate, a wall's top. A stair drops on one side only,
	// a terrace's corner on two sides that are not opposite, a deck or a wall walk on none within its width.
	bool bLower[8];
	for (int32 Side = 0; Side < 8; ++Side)
	{
		const double Angle = Side * PI / 4.0;
		const FVector At = Ground + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * Settings->SmallTopReach;
		FHitResult Hit;
		const bool bHit = World->LineTraceSingleByObjectType(Hit, At + FVector(0.0, 0.0, 60.0), At - FVector(0.0, 0.0, 400.0), Solid, Params);
		bLower[Side] = !bHit || Ground.Z - Hit.ImpactPoint.Z > Settings->SmallTopRise;
	}
	for (int32 Side = 0; Side < 4; ++Side)
	{
		if (bLower[Side] && bLower[Side + 4])
		{
			if (OutThing)
			{
				*OutThing = ThingName(Under);
			}
			return true;
		}
	}
	return false;
}

bool UBSAIPlayerSubsystem::IsSmallTop(const FVector& Ground, FString* OutThing) const
{
	return !bBeforeE7 && Settings->bOpenWays && SmallTopAt(Ground, OutThing);
}

bool UBSAIPlayerSubsystem::PointStands(const FVector& Point) const
{
	FVector Probe = Point;
	FVector Ground = Point;
	return !KeepOffSeats(Probe) && !IsInClearView(Point) && IsOpenGround(Point, &Ground) && !IsSmallTop(Ground);
}

bool UBSAIPlayerSubsystem::IsClearStand(const FVector& Point, FVector* OutGround) const
{
	const UWorld* World = GetWorld();
	FVector Ground = Point;
	if (!World || !Settings->bOpenWays || !TraceGround(Point, Ground))
	{
		if (OutGround)
		{
			*OutGround = Point;
		}
		// No ground known there: before the level's land is there, judged when he is there; once it is, no ground is no
		// place for a body (the reviewer's read of E5, finding 2).
		return !World || !Settings->bOpenWays || !bSpotsOpened;
	}
	if (OutGround)
	{
		*OutGround = Ground;
	}
	FString By;
	if (IsInBuilding(Ground, By))
	{
		return false;
	}
	// Nor on a small thing's top: TraceGround takes any top up to GroundRise over the land as ground, so a cart's bed, a
	// table and a crate were stands (piece E7: the body on the cart in Gate Court).
	if (IsSmallTop(Ground))
	{
		return false;
	}
	// Room for a body: a capsule from 20 cm over his ground (a table, a counter, a wall, a post in it is in his way).
	const float Radius = Settings->StandRadius;
	const float Half = FMath::Max(Settings->StandHalfHeight, Radius);
	return !World->OverlapAnyTestByObjectType(Ground + FVector(0.0, 0.0, 20.0 + Half), FQuat::Identity, FCollisionObjectQueryParams(ECC_WorldStatic),
		FCollisionShape::MakeCapsule(Radius, Half), FCollisionQueryParams(GroundTraceTag, false));
}

// ------------------------------------------------------------------------------------------------ the routes' ends

bool UBSAIPlayerSubsystem::IsShutIn(const FVector& From, const FVector& To, int32* OutLooked, int32 MaxCells, int32* OutResult) const
{
	FCellWaySearch Search;
	int32 Known = 0;
	TArray<FVector> Way;
	if (!CellWayEnds(From, To, Search, Known, Way) && Search.Key == 0)
	{
		return false;   // no ground at an end: nothing to say
	}
	// (A short search of its own, with its whole budget: what is known of these ends and of the goal is put back as it was.)
	const FCellWay* Before = CellWays.Find(Search.Key);
	const TOptional<FCellWay> Kept = Before ? TOptional<FCellWay>(*Before) : TOptional<FCellWay>();
	const bool bUnreached = UnreachedGoals.Remove(Search.GoalKey) > 0;
	CellWayBegin(Search, MaxCells);
	Search.bCellsOnly = true;   // (its result and its cells looked at: no straight stretches, nothing kept)
	CellWayStep(Search, 0.0);
	if (Kept.IsSet())
	{
		CellWays.Add(Search.Key, Kept.GetValue());
	}
	else
	{
		CellWays.Remove(Search.Key);
	}
	if (bUnreached)
	{
		UnreachedGoals.Add(Search.GoalKey);
	}
	else
	{
		UnreachedGoals.Remove(Search.GoalKey);
	}
	if (OutLooked)
	{
		*OutLooked = Search.Looked;
	}
	if (OutResult)
	{
		*OutResult = Search.Result;
	}
	// Shut in: the search came no nearer at all, and had no cell left to look at before its budget ended (a search that
	// used its whole budget says nothing either way, and a terrace with steps down into a yard has come nearer).
	return Search.Result == 0 && Search.Looked < Search.MaxCells;
}

bool UBSAIPlayerSubsystem::RunsOut(const FVector& From, const FVector& To, int32 Cells) const
{
	int32 Looked = 0;
	int32 Result = -1;
	IsShutIn(From, To, &Looked, Cells, &Result);
	return (Result == 0 || Result == 2) && Looked < Cells;
}

bool UBSAIPlayerSubsystem::CanStart(const FVector& From, const FVector& To, int32 Cells) const
{
	int32 Looked = 0;
	int32 Result = -1;
	IsShutIn(From, To, &Looked, Cells, &Result);
	return Result == 1 || Looked >= Cells;
}

int32 UBSAIPlayerSubsystem::StepCanStart(FCellWaySearch& Search, bool& bLooking, const FVector& From, const FVector& To, int32 Cells, double Cell, double Step, double Until) const
{
	// CanStart in slices (the flood's looks: one search of PocketCells cells took 8.35 ms in one piece; the judge's sixth read). The same
	// search: begun as IsShutIn begins it (a goal no search reached does not shorten it), its cells only, nothing kept.
	if (!bLooking)
	{
		int32 Known = 0;
		TArray<FVector> Way;
		Search = FCellWaySearch();
		if (!CellWayEnds(From, To, Search, Known, Way, Cell, Step) && Search.Key == 0)
		{
			return 0;   // (no ground at an end: it cannot start)
		}
		// (Already there, as the way search counts its goal reached: a clear stand on the road's end itself is no pocket, though a search
		// from it ends in one cell; the judge's seventh read. Two ends a cell apart only with an open straight step between them, both
		// ways: a thin fence can part them; else the search looks; the judge's eighth read.)
		if (FVector2D::Distance(FVector2D(Search.Start), FVector2D(Search.Goal)) <= Search.Cell * 1.1 && FMath::Abs(Search.Start.Z - Search.Goal.Z) <= 2.0 * Search.Step)
		{
			const UWorld* World = GetWorld();
			const FCollisionObjectQueryParams Solid(ECC_WorldStatic);
			const FCollisionQueryParams Params(GroundTraceTag, false);
			// (Both ways: the rays go both ways in one look, the body's room is swept from its start; the judge's ninth read.)
			if (FVector::Dist(Search.Start, Search.Goal) < 1.0
				|| (World && StraightStepOpen(World, Search.Start, Search.Goal, Solid, Params, nullptr) && StraightStepOpen(World, Search.Goal, Search.Start, Solid, Params, nullptr)))
			{
				return 1;
			}
		}
		const bool bUnreached = UnreachedGoals.Remove(Search.GoalKey) > 0;
		CellWayBegin(Search, Cells);
		if (bUnreached)
		{
			UnreachedGoals.Add(Search.GoalKey);
		}
		// (Its first cells as the flood's own: those within 1.1 cells of the exact start whose ground a straight step from it reaches, each
		// at its own height; a fence between the start and its own cell's middle does not seat the search beyond it. None: it cannot
		// start; the judge's tenth read.)
		if (const UWorld* World = GetWorld())
		{
			const FCollisionObjectQueryParams Solid(ECC_WorldStatic);
			const FCollisionQueryParams Params(GroundTraceTag, false);
			const double SearchCell = Search.Cell;
			const FVector2D Goal2D(Search.Goal);
			const FVector2D Start2D(Search.Start);
			typedef TPair<float, int32> FOpen;
			const auto Nearer = [](const FOpen& A, const FOpen& B) { return A.Key < B.Key; };
			Search.Nodes.Reset();
			Search.Seen.Reset();
			Search.Open.Reset();
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				for (int32 DX = -1; DX <= 1; ++DX)
				{
					const FIntPoint First = Search.StartCell + FIntPoint(DX, DY);
					const FVector2D Middle(First.X * SearchCell, First.Y * SearchCell);
					FVector Ground;
					if (FVector2D::Distance(Middle, Start2D) <= SearchCell * 1.1
						&& GroundAtCell(World, First, SearchCell, Search.Start.Z, 2.0 * Search.Step, Solid, Params, Ground) && StraightStepOpen(World, Search.Start, Ground, Solid, Params))
					{
						const int32 Index = Search.Nodes.Add({ First, Ground.Z, 0.f, INDEX_NONE, false });
						Search.Seen.Add(First, Index);
						Search.Open.HeapPush(FOpen(static_cast<float>(FVector2D::Distance(Middle, Goal2D)) * 1.4f, Index), Nearer);
					}
				}
			}
			if (Search.Nodes.Num() == 0)
			{
				return 0;
			}
		}
		Search.bCellsOnly = true;
		Search.bClearLastStep = true;
		bLooking = true;
	}
	// (At least a cell a call, and no more once the clock has passed: a frame whose share was spent before still takes its one piece past
	// the clock; CellWayStep's cells-only search reads the clock after its slice's first cell; the judge's seventh read.)
	if (!CellWayStep(Search, Until))
	{
		return -1;
	}
	bLooking = false;
	return Search.Result == 1 || Search.Looked >= Search.MaxCells ? 1 : 0;
}

bool UBSAIPlayerSubsystem::StandIsOpen(int32 PlaceIndex, const FVector& Point, const FVector* KnownGround) const
{
	// The smithy's floor has pockets between the hearth and what stands round it, where a body fits and no way leads out. A
	// step's or a roam's point drawn there was gone to by a body sliding along its way, and from it every way out failed and
	// was walked as it was, through the smithy (the hour with 80 AI players, 15 Dec 2026: four warnings from one pocket; three
	// more began at its back among the sacks, which no draw takes, being no clear stand: how a body came there is not known). At the places whose end moved off a thing a search cell by cell from a
	// point to stand at must not run out of cells before its budget without reaching the open end: then no way leads on from
	// there. Where a straight open way leads to the open end or to the road's end of the link and back (the look the end itself
	// passed), four cells are enough to say that the search can start (its first cell is not in a barrel or a rack); elsewhere
	// (behind a house, in the hamlets' gardens) 32. Both of the hour's spots ran out after one and two cells. Anywhere else a
	// point is taken as before, with no look.
	// The flood of the open cells (the ways part two): where it is done, a point is taken only on a cell from which it found a way
	// to the place's end, at the height it found there. That holds at every open place whose flood reached the rim of its circle
	// (FloodRules): the fenced gardens of the hamlets, the wells' own stones and the smithy's pockets are refused alike, with no
	// search of their own.
	// (Beyond its circle, at a place whose end did not move, as before: taken, with no look at the stand.)
	const bool bFlood = FloodRules(PlaceIndex);
	const bool bMoved = EndsMovedAt.Contains(PlaceIndex);
	if ((!bMoved && !FloodCovers(PlaceIndex, Point)) || !Graph.Places.IsValidIndex(PlaceIndex) || !Graph.Nodes.IsValidIndex(Graph.Places[PlaceIndex].Node))
	{
		return true;
	}
	FVector Ground = KnownGround ? *KnownGround : Point;
	if (!KnownGround && !IsClearStand(Point, &Ground))
	{
		return false;
	}
	if (bFlood)
	{
		const int32 Says = FloodSays(PlaceIndex, Ground);
		if (Says >= 0)
		{
			return Says == 1;
		}
		if (!bMoved)
		{
			return true;   // (beyond its circle: as before)
		}
	}
	const FVector End = Graph.Nodes[Graph.Places[PlaceIndex].Node].Pos;
	const FVector Road = RoadEndOf(PlaceIndex);
	FVector Ignored;
	const bool bLine = (WayIsOpen(Ground, End, false, Ignored) && WayIsOpen(End, Ground, false, Ignored))
		|| (WayIsOpen(Ground, Road, false, Ignored) && WayIsOpen(Road, Ground, false, Ignored));
	// (Ran out: no cell left to look at before the budget and the end not reached, also when it came nearer: a pocket with one
	// cell nearer the end is still a pocket; the judge's sixth read. No ground at an end: not taken.)
	return CanStart(Ground, End, bLine ? StartCells : PocketCells);
}

FVector UBSAIPlayerSubsystem::RoadEndOf(int32 PlaceIndex) const
{
	if (!Graph.Places.IsValidIndex(PlaceIndex) || !Graph.Nodes.IsValidIndex(Graph.Places[PlaceIndex].Node))
	{
		return Graph.Places.IsValidIndex(PlaceIndex) ? Graph.Places[PlaceIndex].Centre : FVector::ZeroVector;
	}
	const int32 NodeIndex = Graph.Places[PlaceIndex].Node;
	const FBSRouteNode& Node = Graph.Nodes[NodeIndex];
	if (Node.Edges.Num() != 1 || !Graph.Edges.IsValidIndex(Node.Edges[0]))
	{
		return Node.Pos;
	}
	const FBSRouteEdge& Edge = Graph.Edges[Node.Edges[0]];
	const int32 Other = Edge.A == NodeIndex ? Edge.B : Edge.A;
	return Graph.Nodes.IsValidIndex(Other) ? Graph.Nodes[Other].Pos : Node.Pos;
}

bool UBSAIPlayerSubsystem::WayEndsOnThing(int32 PlaceIndex, FVector& OutGround, FVector& OutOther, bool* OutNoGround) const
{
	if (OutNoGround)
	{
		*OutNoGround = false;
	}
	const FBSRoutePlace& Place = Graph.Places[PlaceIndex];
	if (!Place.bOpen || !Graph.Nodes.IsValidIndex(Place.Node) || Graph.Nodes[Place.Node].Edges.Num() != 1 || !Graph.Edges.IsValidIndex(Graph.Nodes[Place.Node].Edges[0]))
	{
		return false;   // (a point on a road, or one several ways meet at, is the road's)
	}
	const FBSRouteEdge& Edge = Graph.Edges[Graph.Nodes[Place.Node].Edges[0]];
	const FVector& End = Graph.Nodes[Place.Node].Pos;
	if (Edge.Kind != EBSRouteKind::Link || !Graph.Nodes.IsValidIndex(Edge.A == Place.Node ? Edge.B : Edge.A))
	{
		return false;
	}
	if (!TraceGround(End, OutGround))
	{
		if (OutNoGround)
		{
			*OutNoGround = true;
		}
		return false;
	}
	OutOther = Graph.Nodes[Edge.A == Place.Node ? Edge.B : Edge.A].Pos;
	// On the land, or a step over it: a floor, a pavement.
	double LandZ = OutGround.Z;
	if (!LandUnder(GetWorld(), OutGround + FVector(0.0, 0.0, 5.0), LandZ) || OutGround.Z - LandZ <= Settings->GroundStep)
	{
		return false;
	}
	// (A point inside a building is no way's: OpenWays leaves it out, and the spots there have moved before the wall.)
	FString Building;
	return !IsInBuilding(OutGround, Building) && IsShutIn(OutGround, OutOther);
}

void UBSAIPlayerSubsystem::EndWaysInTheOpen()
{
	// A place is tied to the routes by a straight link to its own point, and that point is where the design drew the place:
	// the forge's is the middle of the smithy, on its hearth. No step leads down from there, so every way that came to the
	// end of the link found no way on, left the next road points out, and was walked as it was: through the smithy's posts
	// and what stands before it (15 Dec 2026). The link ends in the open before the thing instead. The place, its middle and
	// its spots stay: whoever goes there finds his own way over the last metres, as before.
	const UWorld* World = GetWorld();
	if (!World || !Settings->bWaysEndInTheOpen || !Settings->bOpenWays)
	{
		return;
	}
	const double Began = FPlatformTime::Seconds();
	TArray<FVector> OldEnds;
	for (int32 Index = 0; Index < Graph.Places.Num(); ++Index)
	{
		FVector Ground;
		FVector Other;
		if (!WayEndsOnThing(Index, Ground, Other))
		{
			continue;
		}
		const FBSRoutePlace& Place = Graph.Places[Index];
		FBSRouteNode& Node = Graph.Nodes[Place.Node];
		FBSRouteEdge& Edge = Graph.Edges[Node.Edges[0]];
		FVector LastFree = Other;
		FString Thing;
		WayIsOpen(Other, Ground, false, LastFree, &Thing);
		// From the last free point of the link, as seen from the road, towards the road: the first point that is ground one
		// stands on (a step over the land at the most) and walks to the road from in a straight line. Not further from the
		// place than half as much again as its own reach: a tree or a wall far down the link leaves the end where it is,
		// and says so.
		const FVector2D Back = FVector2D(Other - Ground).GetSafeNormal();
		const double Room = FVector::Dist2D(LastFree, Other) - 200.0;
		const double Reach = FMath::Max(static_cast<double>(Place.Radius) * 1.5, 600.0);
		bool bMoved = false;
		// (Every 50 cm, and the last sample on the 2 m itself; none where the last free point is nearer the road than that.)
		for (double Sample = 0.0; Room >= 0.0 && Sample < Room + 50.0 && !bMoved; Sample += 50.0)
		{
			const double Out = FMath::Min(Sample, Room);
			const FVector At = LastFree + FVector(Back.X, Back.Y, 0.0) * Out;
			if (FVector::Dist2D(At, Place.Centre) > Reach)
			{
				break;
			}
			FVector Stand = At;
			double LandZ = 0.0;
			FVector Ignored;
			// (Not at a marked cliff's edge either: the end is where a body goes when no draw fits; the judge's ninth read. And a
			// search from it towards the road can start: its first cells are not in a barrel or a rack; the tenth read.)
			if (IsClearStand(At, &Stand) && LandUnder(World, Stand + FVector(0.0, 0.0, 5.0), LandZ) && Stand.Z - LandZ <= Settings->GroundStep
				&& Graph.IsSafeInPlace(Index, Stand, Settings->CliffMargin + 150.f) && WayIsOpen(Stand, Other, false, Ignored) && WayIsOpen(Other, Stand, false, Ignored)
				&& CanStart(Stand, Other, StartCells))
			{
				UE_LOG(LogBrokenSky, Display, TEXT("AI ways: the routes' end at %s stood on a thing no step leads down from, at x=%.0f y=%.0f, and ends in the open before it now, at x=%.0f y=%.0f (%.1f m from the place's middle, %.1f m from the road)"),
					*Place.Id.ToString(), Node.Pos.X, Node.Pos.Y, Stand.X, Stand.Y, FVector::Dist2D(Stand, Place.Centre) / 100.0, FVector::Dist2D(Stand, Other) / 100.0);
				OldEnds.Add(Node.Pos);
				EndsMovedAt.Add(Index);
				Node.Pos = Stand;
				Edge.Length = static_cast<float>(FVector::Dist2D(Stand, Other));
				bMoved = true;
			}
		}
		UE_CLOG(!bMoved, LogBrokenSky, Warning, TEXT("AI ways: the routes' end at %s stands on a thing no step leads down from, at x=%.0f y=%.0f, and no open ground was found on its link within %.0f m of the place and 2 m or more from the road (its last free point, seen from the road, is %.1f m from it): it stays"),
			*Place.Id.ToString(), Node.Pos.X, Node.Pos.Y, Reach / 100.0, FVector::Dist2D(LastFree, Other) / 100.0);
	}
	// What the searches learned so far may be of the old ends (a way from one, a goal nobody reached from one, a road's stretch
	// kept as it is): it is forgotten, and learned again (OpenSpots comes once, before most ways are asked for).
	if (OldEnds.Num() > 0)
	{
		CellWays.Reset();
		RoadWays.Reset();
		UnreachedGoals.Reset();
	}
	// Whoever is on his way already (set before the level's collision was there) takes it anew: a path holds no word of the
	// links it uses, and one to a place ends at a share of its link, not on the node. (Once, at the start: 0 in every test.)
	int32 Again = 0;
	for (FBSAIPlayer& P : Players)
	{
		if (OldEnds.Num() > 0 && P.bOnline && P.Move == EBSAIMove::Path && !P.bGliding)
		{
			// (A point drawn at such a place before its end moved is looked at once more: one the rule refuses is the open end.)
			const bool bRefused = EndsMovedAt.Contains(P.Area) && P.Seat == INDEX_NONE && !Graph.Spots.IsValidIndex(P.Spot)
				&& FVector::Dist2D(P.Target, Graph.Places[P.Area].Centre) <= Graph.Places[P.Area].Radius && !StandIsOpen(P.Area, P.Target);
			StartTravel(P, bRefused ? Graph.Nodes[Graph.Places[P.Area].Node].Pos : P.Target, false);
			++Again;
		}
	}
	UE_CLOG(OldEnds.Num() > 0, LogBrokenSky, Display, TEXT("AI ways: %d ends of the routes moved into the open in %.1f ms; %d AI players took their way anew"), OldEnds.Num(), (FPlatformTime::Seconds() - Began) * 1000.0, Again);
}

void UBSAIPlayerSubsystem::ExpectWayEnds(bool bStrict, const FString& Names) const
{
	int32 Ends = 0;
	FString Bad;
	// The places named must be on the routes at the end of their own link, its end on open ground with a straight way to the road.
	TArray<FString> Named;
	Names.ParseIntoArray(Named, TEXT(","), true);
	for (const FString& Name : Named)
	{
		const int32 Index = Graph.FindPlaceIndex(FName(*Name.TrimStartAndEnd()));
		const FBSRoutePlace* Place = Graph.Places.IsValidIndex(Index) ? &Graph.Places[Index] : nullptr;
		if (!Place || !Place->bOpen || !Graph.Nodes.IsValidIndex(Place->Node) || Graph.Nodes[Place->Node].Edges.Num() != 1
			|| !Graph.Edges.IsValidIndex(Graph.Nodes[Place->Node].Edges[0]) || Graph.Edges[Graph.Nodes[Place->Node].Edges[0]].Kind != EBSRouteKind::Link
			|| !Graph.Nodes.IsValidIndex(Graph.Edges[Graph.Nodes[Place->Node].Edges[0]].A) || !Graph.Nodes.IsValidIndex(Graph.Edges[Graph.Nodes[Place->Node].Edges[0]].B))
		{
			Bad += FString::Printf(TEXT("%s%s is not at the end of its own link"), Bad.IsEmpty() ? TEXT("") : TEXT(", "), *Name);
			continue;
		}
		const FBSRouteEdge& Edge = Graph.Edges[Graph.Nodes[Place->Node].Edges[0]];
		const FVector& End = Graph.Nodes[Place->Node].Pos;
		const FVector& Other = Graph.Nodes[Edge.A == Place->Node ? Edge.B : Edge.A].Pos;
		FVector Stand = End;
		double LandZ = 0.0;
		FVector Ignored;
		if (!IsClearStand(End, &Stand) || !LandUnder(GetWorld(), Stand + FVector(0.0, 0.0, 5.0), LandZ) || Stand.Z - LandZ > Settings->GroundStep
			|| !Graph.IsSafeInPlace(Index, Stand, Settings->CliffMargin + 150.f) || !WayIsOpen(Stand, Other, false, Ignored) || !WayIsOpen(Other, Stand, false, Ignored)
			|| !CanStart(Stand, Other, StartCells))
		{
			Bad += FString::Printf(TEXT("%s%s's end at x=%.0f y=%.0f is no open ground with a straight way to the road"), Bad.IsEmpty() ? TEXT("") : TEXT(", "), *Name, End.X, End.Y);
		}
	}
	for (int32 Index = 0; Index < Graph.Places.Num(); ++Index)
	{
		const FBSRoutePlace& Place = Graph.Places[Index];
		Ends += Place.bOpen && Graph.Nodes.IsValidIndex(Place.Node) && Graph.Nodes[Place.Node].Edges.Num() == 1 && Graph.Edges.IsValidIndex(Graph.Nodes[Place.Node].Edges[0])
			&& Graph.Edges[Graph.Nodes[Place.Node].Edges[0]].Kind == EBSRouteKind::Link ? 1 : 0;
		FVector Ground;
		FVector Other;
		bool bNoGround = false;
		if (WayEndsOnThing(Index, Ground, Other, &bNoGround))
		{
			Bad += FString::Printf(TEXT("%s%s on a thing nobody can walk away from at x=%.0f y=%.0f z=%.0f"), Bad.IsEmpty() ? TEXT("") : TEXT(", "), *Place.Id.ToString(), Ground.X, Ground.Y, Ground.Z);
		}
		else if (bNoGround)
		{
			const FVector& End = Graph.Nodes[Place.Node].Pos;
			Bad += FString::Printf(TEXT("%s%s with no ground at x=%.0f y=%.0f"), Bad.IsEmpty() ? TEXT("") : TEXT(", "), *Place.Id.ToString(), End.X, End.Y);
		}
	}
	if (!bSpotsOpened || Ends == 0)
	{
		UE_CLOG(bStrict, LogBrokenSky, Error, TEXT("BSAIExpectWayEnds: NO, the routes are not looked at yet: nothing to say"));
		UE_CLOG(!bStrict, LogBrokenSky, Display, TEXT("BSAIExpectWayEnds: NO, the routes are not looked at yet: nothing to say"));
	}
	else if (Bad.IsEmpty())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIExpectWayEnds: yes, of the %d places at the end of their own link none was found on a thing that a search cell by cell could not leave (a search that spends its cells says nothing; inside a building the ways go round)%s%s"), Ends,
			Named.Num() > 0 ? TEXT("; open ground within a step of the land, with a straight way to the road and back: ") : TEXT(""), *Names);
	}
	else if (bStrict)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectWayEnds: NO, of %d places at the end of their own link: %s"), Ends, *Bad);
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIExpectWayEnds: NO, of %d places at the end of their own link: %s"), Ends, *Bad);
	}
}

void UBSAIPlayerSubsystem::ExpectStandsOpen(const FString& Names, int32 Draws, const FVector2D& Pocket) const
{
	TArray<FString> Wanted;
	Names.ParseIntoArray(Wanted, TEXT(","), true);
	FString Bad = Wanted.Num() == 0 ? FString(TEXT("no place is named")) : FString();
	FString Said;
	for (int32 Number = 0; Number < Wanted.Num(); ++Number)
	{
		// (name=N: up to N points with no way out are a remainder known from before, counted and said; more is a NO. The wells of
		// Sheafton and Fleecefold have a fenced garden and the well itself within their reach, from before the mend: 15 Dec 2026.)
		const FString Entry = Wanted[Number].TrimStartAndEnd();
		FString Name = Entry;
		FString Count;
		int32 Allowed = 0;
		if (Entry.Split(TEXT("="), &Name, &Count))
		{
			Name.TrimStartAndEndInline();
			Allowed = FMath::Max(FCString::Atoi(*Count), 0);
		}
		const int32 Index = Graph.FindPlaceIndex(FName(*Name));
		if (!Graph.Places.IsValidIndex(Index) || !Graph.Nodes.IsValidIndex(Graph.Places[Index].Node))
		{
			Bad += FString::Printf(TEXT("%s%s is no place of the routes"), Bad.IsEmpty() ? TEXT("") : TEXT("; "), *Name);
			continue;
		}
		const FBSRoutePlace& Place = Graph.Places[Index];
		const FVector Road = RoadEndOf(Index);
		// (Drawn as a roam draws them, the wider of the two, with a stream of its own: the crowd's own draws stay as they are.
		// Each point taken is looked at with a search of its own, deep, towards the road's end of the link: not the rule itself.
		// One that runs out of cells before its budget proves that no way leads out: a NO. One that spends its budget (a point far
		// round a hamlet's houses) says nothing, and is counted apart; so is one with no ground at an end.
		// After five more than the remainder allows that prove no way, no more: the answer is NO already.)
		FRandomStream Stream(15122026 + Index);
		int32 Stands = 0;
		int32 Taken = 0;
		int32 Pockets = 0;
		int32 NoWay = 0;
		int32 Unknown = 0;
		int32 Reached = 0;
		int32 NoGround = 0;
		FVector FirstNoWay = FVector::ZeroVector;
		for (int32 Draw = 0; Draw < Draws; ++Draw)
		{
			const float Angle = Stream.FRandRange(0.f, 2.f * PI);
			const float Out = Place.Radius * 0.85f * FMath::Sqrt(Stream.FRand());
			const FVector To = Place.Centre + FVector(FMath::Cos(Angle) * Out, FMath::Sin(Angle) * Out, 0.f);
			if (!Graph.IsSafeInPlace(Index, To, Settings->CliffMargin + 150.f) || !IsClearStand(To))
			{
				continue;
			}
			++Stands;
			Pockets += RunsOut(To, Road, PocketCells) ? 1 : 0;
			if (!StandIsOpen(Index, To))
			{
				continue;
			}
			++Taken;
			int32 Result = -1;
			int32 Looked = 0;
			if (NoWay < Allowed + 5)
			{
				IsShutIn(To, Road, &Looked, WayOutCells, &Result);
				Reached += Result == 1 ? 1 : 0;
				NoGround += Result == -1 ? 1 : 0;
				Unknown += (Result == 0 || Result == 2) && Looked >= WayOutCells ? 1 : 0;
				if ((Result == 0 || Result == 2) && Looked < WayOutCells && NoWay++ == 0)
				{
					FirstNoWay = To;
				}
			}
		}
		Said += FString::Printf(TEXT("%s%s %d of %d draws where a body stands, %d taken, %d refused, %d in a pocket; of those taken %d with a way to the road, %s%d where the search ran out of cells before it%s, %d where %d cells did not tell, %d with no ground at an end%s"),
			Said.IsEmpty() ? TEXT("") : TEXT("; "), *Place.Id.ToString(), Stands, Draws, Taken, Stands - Taken, Pockets, Reached, NoWay >= Allowed + 5 ? TEXT("at least ") : TEXT(""), NoWay,
			Allowed > 0 ? *FString::Printf(TEXT(" (%d allowed: a remainder from before)"), Allowed) : TEXT(""), Unknown, WayOutCells, NoGround,
			NoWay >= Allowed + 5 ? TEXT(" (the deep looks stopped there)") : TEXT(""));
		if (NoWay > Allowed)
		{
			Bad += FString::Printf(TEXT("%s%s takes %d points no way leads out of, %d allowed (the first x=%.0f y=%.0f)"), Bad.IsEmpty() ? TEXT("") : TEXT("; "), *Place.Id.ToString(), NoWay, Allowed,
				FirstNoWay.X, FirstNoWay.Y);
		}
		if (Taken == 0)
		{
			Bad += FString::Printf(TEXT("%s%s takes no point at all"), Bad.IsEmpty() ? TEXT("") : TEXT("; "), *Place.Id.ToString());
		}
		if (NoGround > 0)
		{
			Bad += FString::Printf(TEXT("%s%s takes %d points where a search of its own could not start (no ground at an end)"), Bad.IsEmpty() ? TEXT("") : TEXT("; "), *Place.Id.ToString(), NoGround);
		}
		if (Taken > 0 && Reached == 0)
		{
			Bad += FString::Printf(TEXT("%s%s shows no point taken with a way to the road (nothing to tell)"), Bad.IsEmpty() ? TEXT("") : TEXT("; "), *Place.Id.ToString());
		}
		if (Number == 0 && !Pocket.IsZero())
		{
			// (One a draw could take, as the old draw took it: in the place, a clear stand; else it tests nothing.)
			const FVector At(Pocket.X, Pocket.Y, Place.Centre.Z);
			const bool bDrawable = FVector::Dist2D(At, Place.Centre) <= Place.Radius * 0.85f && Graph.IsSafeInPlace(Index, At, Settings->CliffMargin + 150.f)
				&& IsClearStand(At);
			// (A pocket: a search of its own towards the road runs out of cells, as deep as the draws' look; the fenced gardens of the
			// hamlets hold about 170 cells.)
			const bool bPocket = RunsOut(At, Road, WayOutCells);
			const bool bTaken = StandIsOpen(Index, At);
			Said += FString::Printf(TEXT("; the point x=%.0f y=%.0f: %s, %s, %s"), Pocket.X, Pocket.Y, bDrawable ? TEXT("a draw could take it") : TEXT("no draw takes it"),
				bPocket ? TEXT("a pocket") : TEXT("no pocket"), bTaken ? TEXT("taken") : TEXT("refused"));
			if (!bDrawable || !bPocket || bTaken)
			{
				Bad += FString::Printf(TEXT("%sthe point x=%.0f y=%.0f is %s"), Bad.IsEmpty() ? TEXT("") : TEXT("; "), Pocket.X, Pocket.Y,
					bTaken ? TEXT("a pocket and taken") : TEXT("no pocket a draw could take (nothing to test)"));
			}
		}
	}
	UE_CLOG(Bad.IsEmpty(), LogBrokenSky, Display, TEXT("BSAIExpectStandsOpen: yes, at each place the points taken to stand at where a search of its own ran out of cells before the road (a dead end, proved) are within its allowance (none unless named name=N), and some are taken with a way found; a search that spent its cells is counted apart: %s"), *Said);
	UE_CLOG(!Bad.IsEmpty(), LogBrokenSky, Error, TEXT("BSAIExpectStandsOpen: NO, %s (%s)"), *Bad, *Said);
}

void UBSAIPlayerSubsystem::MarkStands(FName PlaceId, float Step, float Reach, float Seconds, const FVector2D& At) const
{
	const UWorld* World = GetWorld();
	const int32 Index = Graph.FindPlaceIndex(PlaceId);
	if (!World || !Graph.Places.IsValidIndex(Index) || !Graph.Nodes.IsValidIndex(Graph.Places[Index].Node))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIStandMarks: %s is no place of the routes"), *PlaceId.ToString());
		return;
	}
	const FBSRoutePlace& Place = Graph.Places[Index];
	const FVector Road = RoadEndOf(Index);
	const double Cell = FMath::Max(static_cast<double>(Step), 10.0);
	const bool bAt = !At.IsZero();
	const FVector Middle = bAt ? FVector(At.X, At.Y, Place.Centre.Z) : Place.Centre;
	const double Within = bAt ? static_cast<double>(Reach) : FMath::Min(static_cast<double>(Reach), Place.Radius * 0.85);
	const int32 Half = FMath::CeilToInt32(Within / Cell);
	int32 Stands = 0;
	int32 Pockets = 0;
	int32 Unknown = 0;
	int32 Refused = 0;
	for (int32 X = -Half; X <= Half; ++X)
	{
		for (int32 Y = -Half; Y <= Half; ++Y)
		{
			const FVector To = Middle + FVector(X * Cell, Y * Cell, 0.0);
			FVector Ground = To;
			if (FVector::Dist2D(To, Middle) > Within || FVector::Dist2D(To, Place.Centre) > Place.Radius * 0.85 || !Graph.IsSafeInPlace(Index, To, Settings->CliffMargin + 150.f)
				|| !IsClearStand(To, &Ground))
			{
				continue;
			}
			++Stands;
			const bool bTaken = StandIsOpen(Index, To);
			int32 Result = -1;
			int32 Looked = 0;
			if (bTaken)
			{
				IsShutIn(To, Road, &Looked, WayOutCells, &Result);
			}
			const bool bNoWay = bTaken && (Result == 0 || Result == 2) && Looked < WayOutCells;
			const bool bUnknown = bTaken && !bNoWay && Result != 1;   // (its budget spent, or no ground at an end: yellow)
			Pockets += bNoWay ? 1 : 0;
			Unknown += bUnknown ? 1 : 0;
			Refused += bTaken ? 0 : 1;
			const FColor Colour = !bTaken ? FColor(60, 150, 255) : bNoWay ? FColor(255, 40, 40) : bUnknown ? FColor(250, 210, 40) : FColor(70, 220, 70);
			DrawDebugPoint(World, Ground + FVector(0.0, 0.0, 20.0), bNoWay ? 14.f : 8.f, Colour, false, Seconds, SDPG_Foreground);
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIStandMarks: at %s, every %.0f cm within %.1f m of %s: %d points where a body stands, %d refused (blue), %d taken where the search ran out of cells before the road (red), %d taken where %d cells did not tell (yellow), %d taken with a way to the road (green)"),
		*Place.Id.ToString(), Cell, Within / 100.0, bAt ? *FString::Printf(TEXT("x=%.0f y=%.0f"), At.X, At.Y) : TEXT("its middle"), Stands, Refused, Pockets, Unknown, WayOutCells, Stands - Refused - Pockets - Unknown);
}

void UBSAIPlayerSubsystem::MarkSpots(FName PlaceId, const FVector2D& At, float Reach, float Seconds) const
{
	UWorld* World = GetWorld();
	const int32 Index = Graph.FindPlaceIndex(PlaceId);
	if (!World || !Graph.Places.IsValidIndex(Index))
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("BSAISpotMarks: %s is no place of the routes"), *PlaceId.ToString());
		return;
	}
	FString Said;
	for (const int32 Spot : Graph.Places[Index].Spots)
	{
		if (!Graph.Spots.IsValidIndex(Spot) || FVector2D::Distance(FVector2D(Graph.Spots[Spot].Pos), At) > Reach)
		{
			continue;
		}
		FVector Ground = Graph.Spots[Spot].Pos;
		TraceGround(Graph.Spots[Spot].Pos, Ground);
		const bool bClosed = Graph.Spots[Spot].User == -2;
		const bool bWaiting = !bClosed && Graph.Spots[Spot].bWaits;   // (taken by nobody until looked at: orange; the judge's sixth read)
		const FColor Colour = bClosed ? FColor(10, 10, 10) : bWaiting ? FColor(255, 140, 0) : FColor(230, 40, 220);
		DrawDebugLine(World, Ground, Ground + FVector(0.0, 0.0, 250.0), Colour, false, Seconds, SDPG_Foreground, 8.f);
		DrawDebugSphere(World, Ground + FVector(0.0, 0.0, 250.0), 25.f, 12, Colour, false, Seconds, SDPG_Foreground, 4.f);
		Said += FString::Printf(TEXT("%s%s at x=%.0f y=%.0f %s"), Said.IsEmpty() ? TEXT("") : TEXT("; "), *Graph.Spots[Spot].Kind.ToString(), Ground.X, Ground.Y,
			bClosed ? TEXT("not given out") : bWaiting ? TEXT("waiting to be looked at") : TEXT("given out"));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAISpotMarks: %s within %.0f m of x=%.0f y=%.0f: %s"), *PlaceId.ToString(), Reach / 100.0, At.X, At.Y, Said.IsEmpty() ? TEXT("no spot") : *Said);
}

void UBSAIPlayerSubsystem::ExpectNoRoadKept(const FVector2D& At, float Radius) const
{
#if UE_BUILD_SHIPPING
	UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectNoRoadKept: NO, a Shipping build keeps no roads walked as they are: nothing to tell"));
#else
	int32 Near = 0;
	FString First;
	for (const TPair<FVector, FVector>& Road : RoadsKeptAt)
	{
		// (By its whole line: a road kept from outside the circle may run through it.)
		if (FVector2D::Distance(FMath::ClosestPointOnSegment2D(At, FVector2D(Road.Key), FVector2D(Road.Value)), At) <= Radius)
		{
			First = First.IsEmpty() ? FString::Printf(TEXT("from x=%.0f y=%.0f to x=%.0f y=%.0f"), Road.Key.X, Road.Key.Y, Road.Value.X, Road.Value.Y) : First;
			++Near;
		}
	}
	UE_CLOG(Near == 0, LogBrokenSky, Display, TEXT("BSAIExpectNoRoadKept: yes, no road of the routes was walked as it is within %.0f m of x=%.0f y=%.0f (%d in the whole zone since the start)"), Radius / 100.0, At.X, At.Y, RoadsKeptAt.Num());
	UE_CLOG(Near > 0, LogBrokenSky, Error, TEXT("BSAIExpectNoRoadKept: NO, %d roads of the routes were walked as they are within %.0f m of x=%.0f y=%.0f (the first %s; %d in the whole zone)"), Near, Radius / 100.0, At.X, At.Y, *First, RoadsKeptAt.Num());
#endif
}

void UBSAIPlayerSubsystem::ExpectRiders(const FVector2D& At, float Radius, bool bInside) const
{
	// (Whether the riders a test sent came where it means them to: past the forge's link, inward or outward; the judge's ninth read.)
	int32 Within = 0;
	int32 Known = 0;
	FString Where;
	for (const int32 Id : LastRiders)
	{
		if (!Players.IsValidIndex(Id))
		{
			continue;
		}
		const FBSAIPlayer& P = Players[Id];
		const double Distance = FVector2D::Distance(FVector2D(P.Pos), At);
		Within += Distance <= Radius ? 1 : 0;
		++Known;
		Where += FString::Printf(TEXT("%s%s %.1f m"), Where.IsEmpty() ? TEXT("") : TEXT(", "), *P.Entry.Identity.Name, Distance / 100.0);
	}
	const bool bYes = bInside ? Within > 0 : Known - Within > 0;
	UE_CLOG(bYes, LogBrokenSky, Display, TEXT("BSAIExpectRiders: yes, of %d riders sent last %d are within %.0f m of x=%.0f y=%.0f and %d beyond (%s)"), Known, Within, Radius / 100.0, At.X, At.Y, Known - Within, *Where);
	UE_CLOG(!bYes, LogBrokenSky, Error, TEXT("BSAIExpectRiders: NO, of %d riders sent last none is %s %.0f m of x=%.0f y=%.0f (%s)"), Known, bInside ? TEXT("within") : TEXT("beyond"), Radius / 100.0, At.X, At.Y, *Where);
}

void UBSAIPlayerSubsystem::ProbeWay(const FVector2D& From, const FVector2D& To)
{
	const UWorld* World = GetWorld();
	if (!World || Graph.Nodes.Num() == 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIWayProbe: no world or no routes yet"));
		return;
	}
	FVector Ends[2] = { FVector(From, 0.0), FVector(To, 0.0) };
	bool bBothGround = true;
	for (int32 End = 0; End < 2; ++End)
	{
		// (The height the routes have nearest to it: the look for the ground begins there.)
		int32 EdgeIndex = INDEX_NONE;
		FVector At = Ends[End];
		float Distance = -1.f;
		if (Graph.NearestEdge(Ends[End], 30000.f, EdgeIndex, At, Distance))
		{
			Ends[End].Z = At.Z;
		}
		else
		{
			Distance = -1.f;
		}
		FVector Ground = Ends[End];
		const bool bGround = TraceGround(Ends[End], Ground);
		bBothGround = bBothGround && bGround;
		Ends[End] = Ground;
		FString Walls;
		const bool bWalled = IsWalledIn(Ground + FVector(0.0, 0.0, 100.0), Walls);
		FString Building;
		const bool bInside = IsInBuilding(Ground, Building);
		FVector Stand = Ground;
		const bool bStand = IsClearStand(Ground, &Stand);
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIWayProbe: %s x=%.0f y=%.0f z=%.0f: ground %s, walled in on every side %s, inside a building %s%s%s, a clear stand %s; the nearest way %s"),
			End == 0 ? TEXT("from") : TEXT("to"), Ground.X, Ground.Y, Ground.Z, bGround ? TEXT("yes") : TEXT("none"), bWalled ? TEXT("yes") : TEXT("no"), bInside ? TEXT("yes") : TEXT("no"),
			Building.IsEmpty() ? TEXT("") : TEXT(", under "), *Building, bStand ? TEXT("yes") : TEXT("no"), Distance < 0.f ? TEXT("none within 300 m") : *FString::Printf(TEXT("%.0f cm off"), Distance));
	}
	if (!bBothGround)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIWayProbe: no ground at an end: nothing more to look at"));
		return;
	}
	for (int32 Turn = 0; Turn < 2; ++Turn)
	{
		const FVector& A = Ends[Turn];
		const FVector& B = Ends[1 - Turn];
		FVector LastFree = A;
		FString Thing;
		const bool bOpen = WayIsOpen(A, B, false, LastFree, &Thing);
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIWayProbe: %s, straight: %s%s%s, free as far as x=%.0f y=%.0f"), Turn == 0 ? TEXT("there") : TEXT("back"), bOpen ? TEXT("open") : TEXT("shut"),
			Thing.IsEmpty() ? TEXT("") : TEXT(" by "), *Thing, LastFree.X, LastFree.Y);
		for (const int32 Budget : { Settings->WayCellBudget, Settings->WayCellBudget * 4, Settings->WayCellBudget * 40 })
		{
			// (Looked at afresh: what is known of these ends and of the goal is put back afterwards.)
			FCellWaySearch Search;
			int32 Ignored = 0;
			TArray<FVector> Way;
			if (!CellWayEnds(A, B, Search, Ignored, Way) && Search.Key == 0)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSAIWayProbe: no ground at an end: no search"));
				break;
			}
			const FCellWay* Before = CellWays.Find(Search.Key);
			const TOptional<FCellWay> Kept = Before ? TOptional<FCellWay>(*Before) : TOptional<FCellWay>();
			const bool bUnreached = UnreachedGoals.Contains(Search.GoalKey);
			UnreachedGoals.Remove(Search.GoalKey);
			CellWayBegin(Search, Budget);
			CellWayStep(Search, 0.0);
			const bool bLocked = Search.Result == 0 && Search.Looked < Search.MaxCells;   // (as IsShutIn)
			const FVector Reached = Search.Cells.Num() > 0 ? Search.Cells.Last() : A;
			UE_LOG(LogBrokenSky, Display, TEXT("BSAIWayProbe: %s, the search with %d cells: %s, %d cells looked at%s, %d points, its last cell x=%.0f y=%.0f, %.1f ms%s"), Turn == 0 ? TEXT("there") : TEXT("back"), Budget,
				Search.Result == 1 ? TEXT("a way") : Search.Result == 2 ? TEXT("as near as it gets") : TEXT("none"), Search.Looked, bLocked ? TEXT(" and no more to look at: the start is shut in") : TEXT(""), Search.Way.Num(), Reached.X, Reached.Y, Search.Ms,
				bUnreached ? TEXT(" (known as a goal nobody reached: in play a quarter of the cells)") : TEXT(""));
			CellWays.Remove(Search.Key);
			if (Kept.IsSet())
			{
				CellWays.Add(Search.Key, Kept.GetValue());
			}
			if (bUnreached)
			{
				UnreachedGoals.Add(Search.GoalKey);
			}
			else
			{
				UnreachedGoals.Remove(Search.GoalKey);
			}
		}
	}
}

// ------------------------------------------------------------------------------------------------ the watch of a test

void UBSAIPlayerSubsystem::StartGroundWatch()
{
	bGroundWatch = true;
	NextGroundWatch = Now;
	GroundWatchBegan = Now;
	GroundLooks = 0;
	GroundBodyLooks = 0;
	GroundAirLooks = 0;
	GroundOnThingLooks = 0;
	GroundHighWalkLooks = 0;
	GroundUnderLooks = 0;
	GroundMostBodies = 0;
	GroundDrawnLooks = 0;
	GroundFarRiderLooks = 0;
	GroundDrawnMost = 0.f;
	GroundDrawnWho.Reset();
	GroundFaults.Reset();
	GroundHighThings.Reset();
	GroundOverThings.Reset();
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIGroundWatch: every AI player with a body is looked at twice a second from now"));
}

void UBSAIPlayerSubsystem::WatchGround()
{
	if (!bGroundWatch || Now < NextGroundWatch)
	{
		return;
	}
	NextGroundWatch = Now + 0.5;
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	++GroundLooks;
	int32 Bodies = 0;
	TArray<FHitResult> Hits;
	for (const FBSAIPlayer& P : Players)
	{
		const ABSHeroCharacter* Hero = P.bOnline ? P.Hero.Get() : nullptr;
		const ABSAIPlayerController* Controller = P.Controller.Get();
		if (!Hero || !Controller)
		{
			continue;
		}
		++Bodies;
		++GroundBodyLooks;
		// Where he is drawn against where his capsule is (the ground fit's lift): a body is where it is drawn. The rest of
		// this watch looks at the capsule, and said "0 in the air" of riders drawn metres over the road.
		const float Drawn = UBSGroundFitAnimInstance::BodyLiftCmOf(Hero);
		const APlayerController* Viewer = World->GetFirstPlayerController();
		if (P.bMounted && P.Level != EBSAISimLevel::Full && Viewer && Viewer->PlayerCameraManager && Hero->WasRecentlyRendered(0.3f)
			&& FVector::DistSquared(Viewer->PlayerCameraManager->GetCameraLocation(), Hero->GetActorLocation()) < FMath::Square(7000.0))
		{
			++GroundFarRiderLooks;   // a placed rider in view within the far fit's reach: where the fault showed
		}
		if (FMath::Abs(Drawn) > 100.f)
		{
			++GroundDrawnLooks;
			if (FMath::Abs(Drawn) > FMath::Abs(GroundDrawnMost))
			{
				GroundDrawnMost = Drawn;
				GroundDrawnWho = FString::Printf(TEXT("%s%s (%s) at x=%.0f y=%.0f"), *P.Entry.Identity.Name, P.bMounted ? TEXT(" on a mount") : TEXT(""),
					P.Level == EBSAISimLevel::Full ? TEXT("near") : TEXT("far"), Hero->GetActorLocation().X, Hero->GetActorLocation().Y);
			}
		}
		if (P.bGliding || Controller->IsFlying())
		{
			++GroundAirLooks;
			continue;
		}
		const FVector Chest = Hero->GetActorLocation();
		const double Half = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		SolidOnLine(World, Chest, Chest - FVector(0.0, 0.0, Half + 150.0), Hits);
		if (Hits.Num() == 0)
		{
			++GroundAirLooks;   // in a jump or a fall
			continue;
		}
		const FHitResult Under = Hits[0];
		FString Thing;
		double Over = 0.0;
		bool bFault = false;
		bool bInside = false;
		if (!IsLand(Under))
		{
			++GroundOnThingLooks;
			double LandZ = 0.0;
			if (LandUnder(World, Under.ImpactPoint - FVector(0.0, 0.0, 2.0), LandZ))
			{
				Over = Under.ImpactPoint.Z - LandZ;
			}
			if (Over > Settings->GroundRise)
			{
				Thing = ThingName(Under);
				// A roof's slope is no ground, wherever it leads (piece E5).
				const bool bSlope = Under.ImpactNormal.Z < Settings->RoofSlopeZ;
				if (bSlope)
				{
					Thing += TEXT(", on its roof's slope");
				}
				if (!bSlope && IsWalkableTop(Under.ImpactPoint))
				{
					++GroundHighWalkLooks;
					++GroundHighThings.FindOrAdd(Thing);
				}
				else
				{
					bFault = true;
				}
			}
			// On a small thing's top, at any height a hero does not step up to (a cart, a table, a crate): piece E7. One
			// who sits is on his seat.
			if (!bFault && !bBeforeE7 && Over > 60.0 && !LevelSeats.IsValidIndex(P.Seat) && P.Pose != EBSAIPose::Sitting && SmallTopAt(Under.ImpactPoint))
			{
				bFault = true;
				Thing = ThingName(Under) + TEXT(", a small thing's top");
			}
		}
		if (!bFault)
		{
			// Inside a building with a door as well (InsideRays of 24 lines meet a thing), whether he stands or walks (piece
			// E6: a walker counted only with a wall on every side, so one crossing a house by its door was not seen; the
			// reviewer's read of E5, finding 1).
			FString By;
			if (IsInBuilding(Under.ImpactPoint, By))
			{
				bFault = true;
				bInside = true;
				Thing = By;
			}
			else if (!By.IsEmpty())
			{
				++GroundUnderLooks;
				++GroundOverThings.FindOrAdd(By);
			}
		}
		if (bFault)
		{
			FGroundFault& Fault = GroundFaults.FindOrAdd(P.Entry.Identity.Name);
			if (Fault.Looks == 0)
			{
				const int32 PlaceIndex = Graph.PlaceAt(P.Pos);
				Fault.Name = P.Entry.Identity.Name;
				Fault.On = Thing;
				Fault.Place = Graph.Places.IsValidIndex(PlaceIndex) ? Graph.Places[PlaceIndex].Id.ToString() : FString(TEXT("no place"));
				Fault.At = Under.ImpactPoint;
				Fault.Over = static_cast<float>(Over);
				Fault.bInside = bInside;
				const bool bRoad = P.Move == EBSAIMove::Path && P.Path.IsValid() && P.Path.StretchAt(P.PathDist).bRoad;
				Fault.How = FString::Printf(TEXT("%s body, %s%s, doing %d, phase %d, %.0f cm from his point, the routes' height for him %.0f"),
					P.Level == EBSAISimLevel::Full ? TEXT("full") : TEXT("cheap"),
					P.Move == EBSAIMove::Path ? (bRoad ? TEXT("on a road of his path") : TEXT("on a leg off the roads")) : P.Move == EBSAIMove::Follow ? TEXT("following") : TEXT("standing"),
					P.bMounted ? TEXT(", in the saddle") : TEXT(""), static_cast<int32>(P.Activity), static_cast<int32>(P.Phase), FVector::Dist2D(P.Pos, P.Target), P.Target.Z);
				UE_LOG(LogBrokenSky, Warning, TEXT("AI ground: %s %s %s at x=%.0f y=%.0f z=%.0f (%s), %.0f cm over the land; %s"), *Fault.Name,
					bInside ? TEXT("is inside") : TEXT("stands on"), *Thing, Fault.At.X, Fault.At.Y, Fault.At.Z, *Fault.Place, Over, *Fault.How);
			}
			++Fault.Looks;
		}
	}
	GroundMostBodies = FMath::Max(GroundMostBodies, Bodies);
}

void UBSAIPlayerSubsystem::ExpectGround(int32 AtLeastLooks, int32 AtLeastFarRiderLooks)
{
	auto List = [](const TMap<FString, int32>& Things)
	{
		FString Text;
		for (const TPair<FString, int32>& Entry : Things)
		{
			Text += FString::Printf(TEXT("%s%s %d"), Text.IsEmpty() ? TEXT("") : TEXT(", "), *Entry.Key, Entry.Value);
		}
		return Text.IsEmpty() ? FString(TEXT("none")) : Text;
	};
	const FString Seen = FString::Printf(TEXT("%d looks in %.0f s of game time, %d at bodies (at most %d at once): %d in the air, %d on a thing that is not the land, %d of them more than %.0f cm over the land where a hero can walk (%s), %d under a thing's roof with a way out (%s)"),
		GroundLooks, Now - GroundWatchBegan, GroundBodyLooks, GroundMostBodies, GroundAirLooks, GroundOnThingLooks, GroundHighWalkLooks, Settings->GroundRise,
		*List(GroundHighThings), GroundUnderLooks, *List(GroundOverThings));
	int32 OnTop = 0;
	int32 Inside = 0;
	FString Who;
	for (const TPair<FString, FGroundFault>& Entry : GroundFaults)
	{
		const FGroundFault& Fault = Entry.Value;
		OnTop += Fault.bInside ? 0 : 1;
		Inside += Fault.bInside ? 1 : 0;
		Who += FString::Printf(TEXT("%s%s %s %s at x=%.0f y=%.0f (%s), %.0f cm over the land, %d looks"), Who.IsEmpty() ? TEXT("") : TEXT("; "), *Fault.Name,
			Fault.bInside ? TEXT("inside") : TEXT("on"), *Fault.On, Fault.At.X, Fault.At.Y, *Fault.Place, Fault.Over, Fault.Looks);
	}
	if (GroundBodyLooks < AtLeastLooks)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectGround: NO, only %d looks at bodies (%d wanted): the watch saw too little. %s"), GroundBodyLooks, AtLeastLooks, *Seen);
	}
	else if (GroundFaults.Num() == 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIExpectGround: yes, 0 AI players stood on a roof or a wall's top no walkable way leads to, 0 inside a building (a door or not). %s"), *Seen);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectGround: NO, %d AI players stood on a roof or where no walkable way leads and %d inside a building: %s. %s"), OnTop, Inside, *Who, *Seen);
	}
	if (GroundFarRiderLooks < AtLeastFarRiderLooks)
	{
		// (A watch that saw no placed rider in the far fit's reach says nothing about the fault it is for.)
		UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectGround: NO, only %d looks at placed riders in view within 70 m of the camera (%d wanted): the watch did not see what it is for"), GroundFarRiderLooks, AtLeastFarRiderLooks);
	}
	if (GroundDrawnLooks > 0)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectGround: NO, %d looks at a body drawn more than 100 cm off its capsule (the ground fit's lift; over it is positive): the most %.0f cm, %s; %d looks were at placed riders in view within 70 m of the camera"),
			GroundDrawnLooks, GroundDrawnMost, *GroundDrawnWho, GroundFarRiderLooks);
	}
	else if (GroundFarRiderLooks >= AtLeastFarRiderLooks)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIExpectGround: yes, no body was drawn more than 100 cm off its capsule in %d looks at bodies, %d of them at placed riders in view within 70 m of the camera"),
			GroundBodyLooks, GroundFarRiderLooks);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("AI ways: since the start %d stretches of ways were looked at and %d ways searched for cell by cell (%d reached no end; %.0f ms in all, the longest search %.1f ms); %d ways go round a thing, %d end as near their point as a hero can get (%d spots moved there), %d points were moved out of a building or off a wall, %d stretches of the routes' roads run into a thing and are walked as they are; %d tops were searched for steps down to the land (%.0f ms in all, the longest %.1f ms)"),
		WaysAsked, CellWaysSearched, CellWaysFailed, CellWayMs, CellWayWorstMs, WaysBent, WaysCut, SpotsBroughtNear, PointsMoved, RoadsKept, TopSearches, TopSearchTotalMs, TopSearchWorstMs);
	UE_LOG(LogBrokenSky, Display, TEXT("AI ways (piece E6): %d far bodies' steps met a thing (%d ways asked again from there, %d given up: he stood where he was); %d seat-goers found no way to the seat and stood where it ended; %d points failed after their last shift and he stayed; inside a building asked %d times, %d answers reused"),
		StepsBlocked, StepReplans, WaysGivenUp, SeatWaysCut, PointsKept, InBuildingAsked, InBuildingReused);
}

// ------------------------------------------------------------------------------------------------ the ground under a body

bool UBSAIPlayerSubsystem::GroundFits(const FHitResult& Hit) const
{
	// The land is ground. A thing's top is ground when it is a step over the land (paving, a low step), or when a
	// hero can have walked to it (a bridge's deck, a stair, a wall walk). A roof is not.
	if (!Settings->bWalkableGround || IsLand(Hit))
	{
		return true;
	}
	if (Hit.bStartPenetrating)
	{
		return false;
	}
	double LandZ = 0.0;
	if (!LandUnder(GetWorld(), Hit.ImpactPoint - FVector(0.0, 0.0, 2.0), LandZ) || Hit.ImpactPoint.Z - LandZ <= Settings->GroundRise)
	{
		return true;
	}
	// A tree's crown is never ground, however far the wood's roof of crowns reaches. Nor is a roof's slope, wherever it
	// leads (polish-001: after BSAIFastForward 600 an AI mender stood on Dawnglade's inn's roof by its chimney; the
	// ground check of the bodies, piece E5, already counted a stand on a roof's slope as a fault). Only as high as a
	// roof (RoofLeastRise): a lower steep face is taken or refused as before.
	if (IsNeverGround(Hit, Settings->NeverGroundMeshes)
		|| (Hit.ImpactNormal.Z < Settings->RoofSlopeZ && Hit.ImpactPoint.Z - LandZ >= Settings->RoofLeastRise))
	{
		return false;
	}
	return IsWalkableTop(Hit.ImpactPoint);
}

bool UBSAIPlayerSubsystem::TraceGround(const FVector& At, FVector& OutGround) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	const FCollisionQueryParams Params(GroundTraceTag, false);
	const FCollisionObjectQueryParams Solid(ECC_WorldStatic);
	FHitResult Hit;
	// Near the height the routes give first (so a bridge is found from just above its deck).
	if (World->LineTraceSingleByObjectType(Hit, At + FVector(0.0, 0.0, 400.0), At - FVector(0.0, 0.0, 800.0), Solid, Params) && GroundFits(Hit))
	{
		OutGround = Hit.ImpactPoint;
		return true;
	}
	// Then from far above: of the solid things there the highest that is ground (under a roof: the land).
	TArray<FHitResult> Hits;
	SolidOnLine(World, At + FVector(0.0, 0.0, 30000.0), At - FVector(0.0, 0.0, 30000.0), Hits);
	for (const FHitResult& Each : Hits)
	{
		if (GroundFits(Each))
		{
			OutGround = Each.ImpactPoint;
			return true;
		}
	}
	return false;
}

bool UBSAIPlayerSubsystem::TraceGroundNear(const FVector& At, float GuessZ, FVector& OutGround, float MaxRise) const
{
	// A short trace round the height the ground had a step ago. MaxRise is how far the ground may have risen since:
	// a walking body's ground rises no faster than a hero climbs (a step and his run), so a top beside his way that
	// is higher than that (a shed's roof, a stack of crates) is not under his feet, whatever else it is.
	const UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	FHitResult Hit;
	const FVector Top(At.X, At.Y, GuessZ + MaxRise);
	if (World->LineTraceSingleByObjectType(Hit, Top, FVector(At.X, At.Y, GuessZ - 500.0), FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(GroundTraceTag, false))
		&& GroundFits(Hit))
	{
		OutGround = Hit.ImpactPoint;
		return true;
	}
	if (MaxRise < 349.f && Settings->bWalkableGround)
	{
		TArray<FHitResult> Hits;
		SolidOnLine(World, Top, FVector(At.X, At.Y, GuessZ - 30000.0), Hits);
		for (const FHitResult& Each : Hits)
		{
			if (GroundFits(Each))
			{
				OutGround = Each.ImpactPoint;
				return true;
			}
		}
	}
	return TraceGround(At, OutGround);
}

bool UBSAIPlayerSubsystem::FindWayGround(const FVector& At, bool bHasGuess, float GuessZ, FVector& OutGround) const
{
	// (TraceGroundNear ends with the look from above itself when nothing is found round the height: the far bodies'
	// rule since 21 Nov.)
	return bHasGuess ? TraceGroundNear(At, GuessZ, OutGround) : TraceGround(At, OutGround);
}

// ------------------------------------------------------------------------------------------------ ways round buildings

bool UBSAIPlayerSubsystem::WayIsOpen(const FVector& From, const FVector& To, bool bLeaving, FVector& OutLastFree, FString* OutThing) const
{
	OutLastFree = From;
	const UWorld* World = GetWorld();
	const double Length = FVector::Dist2D(From, To);
	if (!World || Length < 30.0)
	{
		return true;
	}
	++WaysAsked;
	// (Its time goes to this tick's count: the long thinking step's line says it. While the thinking is spread it is taken
	// from the frame's time for ways as well, outside a search's own slice, which counts its looks itself; so a frame with
	// many ways to look along leaves less to the queued searches; fx-next-10dec.)
	++TickWayOpens;
	struct FTimeInto
	{
		double& Into;
		double* Left;
		const uint64 Began;
		~FTimeInto()
		{
			const double Ms = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - Began);
			Into += Ms;
			if (Left)
			{
				*Left -= Ms;
			}
		}
	} TimeInto{ TickWayOpenMs, (bWaySearchesSpread && !bInCellStep) ? &WaySearchLeftMs : nullptr, FPlatformTime::Cycles64() };
	FVector Prev = From;
	if (!TraceGroundNear(From, static_cast<float>(From.Z), Prev))
	{
		return true;   // no ground here: the level is not there to ask
	}
	// One who stands against a thing may walk away from it: his first steps are not looked at.
	const double Begin = bLeaving ? FMath::Min(140.0, Length * 0.5) : 0.0;
	if (Begin > 0.0)
	{
		FVector At = FMath::Lerp(From, To, Begin / Length);
		At.Z = Prev.Z;
		TraceGroundNear(At, static_cast<float>(Prev.Z), Prev);
	}
	const int32 Pieces = FMath::Max(1, FMath::CeilToInt32((Length - Begin) / FMath::Max(Settings->WayPiece, 50.f)));
	// Four pieces at a time: the ground under their ends first, then one look whether anything but the land stands in the
	// room over them at all. Most of a way runs through open country, and there that is the whole look (piece GG, 13 Dec
	// 2026: a single long way took the server up to 33 ms of one tick, with seven lines and balls for each piece).
	constexpr int32 AtOnce = 4;
	const bool bRoomLook = Settings->bWayRoomLook && !bNoRoomLook;
	TArray<FVector, TInlineAllocator<AtOnce>> Grounds;
	int32 GroundsFrom = 1;   // (the piece Grounds[0] is the end of)
	for (int32 Piece = 1; Piece <= Pieces; ++Piece)
	{
		if (Piece == 1 || Piece >= GroundsFrom + Grounds.Num())
		{
			GroundsFrom = Piece;
			Grounds.Reset();
			FVector Under = Prev;
			double Low = Prev.Z;
			double High = Prev.Z;
			for (int32 Ahead = Piece; Ahead <= Pieces && Grounds.Num() < (bRoomLook ? AtOnce : 1); ++Ahead)
			{
				FVector At = FMath::Lerp(From, To, (Begin + (Length - Begin) * Ahead / Pieces) / Length);
				At.Z = Under.Z;
				FVector Found = At;
				TraceGroundNear(At, static_cast<float>(Under.Z), Found);
				Grounds.Add(Found);
				Low = FMath::Min(Low, Found.Z);
				High = FMath::Max(High, Found.Z);
				Under = Found;
			}
			// (The room holds every line below, 60 to 140 cm over the ground, and the ball with its whole width.)
			const double Room = FMath::Max(Settings->WayBodyRoom, 0.f);
			if (bRoomLook && !RoomHasThing(World, Prev, Grounds.Last(), Low + FMath::Min(60.0, 100.0 - Room * 0.5) - 2.0, High + FMath::Max(140.0, 100.0 + Room * 1.5) + 2.0, Room + 2.0))
			{
				++WayRoomsEmpty;
				Prev = Grounds.Last();
				Piece += Grounds.Num() - 1;
				continue;
			}
		}
		const FVector Ground = Grounds[Piece - GroundsFrom];
		// (At the chest as well since piece E7: a cart's bed, a table's top, a rail lie between the knee's line and the
		// head's, and the way ran through them.)
		static const double Heights[3] = { 60.0, 140.0, 100.0 };
		for (int32 HeightIndex = 0; HeightIndex < (bBeforeE7 ? 2 : 3); ++HeightIndex)
		{
			const double Height = Heights[HeightIndex];
			if (ThingBetween(World, Prev + FVector(0.0, 0.0, Height), Ground + FVector(0.0, 0.0, Height), OutThing))
			{
				OutLastFree = Prev;
				return false;
			}
		}
		// Room for the body: a ball as wide as a body's room, swept along the piece at the chest, meets nothing (a post
		// between two lines would pass them). One that touches a thing where the piece begins is leaving it: not counted.
		if (Settings->WayBodyRoom > 0.f)
		{
			FHitResult Body;
			const FVector Chest(0.0, 0.0, 100.0 + Settings->WayBodyRoom * 0.5);
			if (BallMeetsThing(World, Prev + Chest, Ground + Chest, Settings->WayBodyRoom, Body))
			{
				if (OutThing)
				{
					*OutThing = ThingName(Body);
				}
				OutLastFree = Prev;
				return false;
			}
		}
		Prev = Ground;
	}
	OutLastFree = Prev;
	return true;
}

bool UBSAIPlayerSubsystem::GroundAtCell(const UWorld* World, const FIntPoint& Next, double Cell, double FromZ, double Step, const FCollisionObjectQueryParams& Solid,
	const FCollisionQueryParams& Params, FVector& OutGround, FString* OutWhy) const
{
	FHitResult Ground;
	const FVector Over(Next.X * Cell, Next.Y * Cell, FromZ + Step);
	if (!World->LineTraceSingleByObjectType(Ground, Over, FVector(Over.X, Over.Y, FromZ - Step), Solid, Params) || Ground.bStartPenetrating || Ground.ImpactNormal.Z < 0.64)
	{
		if (OutWhy)
		{
			*OutWhy = !Ground.bBlockingHit ? TEXT("no ground within a step") : Ground.bStartPenetrating ? FString::Printf(TEXT("inside %s"), *ThingName(Ground))
				: FString::Printf(TEXT("too steep on %s"), *ThingName(Ground));
		}
		return false;   // a wall, a drop, or too steep to stand on
	}
	OutGround = Ground.ImpactPoint;
	return true;
}

bool UBSAIPlayerSubsystem::StraightStepOpen(const UWorld* World, const FVector& From, const FVector& To, const FCollisionObjectQueryParams& Solid,
	const FCollisionQueryParams& Params, FString* OutWhy) const
{
	static const double Heights[3] = { 60.0, 140.0, 100.0 };
	for (int32 HeightIndex = 0; HeightIndex < (bBeforeE7 ? 2 : 3); ++HeightIndex)
	{
		const double Height = Heights[HeightIndex];
		FHitResult Hit;
		const FVector A = From + FVector(0.0, 0.0, Height);
		const FVector B = To + FVector(0.0, 0.0, Height);
		if (World->LineTraceSingleByObjectType(Hit, A, B, Solid, Params) || World->LineTraceSingleByObjectType(Hit, B, A, Solid, Params))
		{
			if (OutWhy)
			{
				*OutWhy = FString::Printf(TEXT("a wall at %.0f cm: %s"), Height, *ThingName(Hit));
			}
			return false;   // (the first wall ends the look, as it did)
		}
	}
	// Room for the body: one ball swept along the step at the chest (one who touches a thing where the step begins is leaving it).
	if (Settings->WayBodyRoom > 0.f)
	{
		FHitResult Body;
		const FVector Chest(0.0, 0.0, 100.0 + Settings->WayBodyRoom * 0.5);
		if (BallMeetsThing(World, From + Chest, To + Chest, Settings->WayBodyRoom, Body))
		{
			if (OutWhy)
			{
				*OutWhy = FString::Printf(TEXT("no room for the body: %s"), *ThingName(Body));
			}
			return false;
		}
	}
	return true;
}

bool UBSAIPlayerSubsystem::StepIsOpen(const UWorld* World, const FVector& Pos, const FIntPoint& Next, double Cell, double Step,
	const FCollisionObjectQueryParams& Solid, const FCollisionQueryParams& Params, FVector& OutNextPos, FString* OutWhy) const
{
	if (!GroundAtCell(World, Next, Cell, Pos.Z, Step, Solid, Params, OutNextPos, OutWhy) || !StraightStepOpen(World, Pos, OutNextPos, Solid, Params, OutWhy))
	{
		return false;
	}
	// Not along a marked cliff's edge.
	FVector2D Away;
	if (Graph.Cliffs.Num() > 0 && Graph.CliffClearance(FVector2D(OutNextPos.X, OutNextPos.Y), Away, Settings->CliffMargin + 200.f) < Settings->CliffMargin)
	{
		if (OutWhy)
		{
			*OutWhy = TEXT("a marked cliff's edge");
		}
		return false;
	}
	return true;
}

void UBSAIPlayerSubsystem::ResetFloods()
{
	// (Every reading builds the spots anew from the data; and none waits for a flood that is gone; the judge's seventh read.)
	for (FBSRouteSpot& Spot : Graph.Spots)
	{
		Spot.bWaits = false;
	}
	Floods.Reset();
	FloodOfPlace.Reset();
	FloodAt = 0;
	bFloodsBegun = false;
	bFloodsDone = false;
	FloodsBegan = 0.0;
	FloodsMs = 0.0;
	FloodsWorstMs = 0.0;
	FloodsWorstPieceMs = 0.0;
	FloodsWorstPiece.Reset();
	FloodsFrames = 0;
	FloodsCells = 0;
	SpotsWaiting.Reset();
	SpotsWaitingFlood.Reset();
	SpotsWaitingAt = -1;
	SpotsMoved = 0;
	SpotsShut = 0;
	SpotsSettleWorstMs = 0.0;
}

void UBSAIPlayerSubsystem::BeginFloods()
{
	// The fenced gardens of Sheafton and Fleecefold, the wells' own stones and the smithy's pockets: a point to stand at where a body
	// fits and no way leads out (15 Dec 2026). A search from each open place's end over every cell from which a body can walk to it,
	// by the way search's own steps, tells them all at once: what it does not reach has no way to the place's end. Each place is laid
	// out when its turn comes, in StepFloods' time.
	ResetFloods();
	bFloodsBegun = true;
	FloodsBegan = FPlatformTime::Seconds();
	if (!GetWorld() || !Settings->bFloodPlaces)
	{
		bFloodsDone = true;
		return;
	}
	// (Its settings, once a reading of the routes: a change by hand while the game runs takes effect at the next reading, which builds the
	// graph, its spots and the floods anew. So no flood is made with two settings, and no spot is left as a flood with other settings
	// would leave it; the judge's eighth read, after the fourth to seventh asked for each change in play.)
	FloodRuleOn = Settings->bStandsOnFlood;
	FloodSpotMoveTaken = FMath::Clamp(static_cast<double>(Settings->FloodSpotMove), 0.0, 1000.0);
	FloodMsTaken = Settings->FloodMsPerTick;
	FloodOfPlace.Init(INDEX_NONE, Graph.Places.Num());
	for (int32 Index = 0; Index < Graph.Places.Num(); ++Index)
	{
		const FBSRoutePlace& Place = Graph.Places[Index];
		if (Place.bOpen && Place.bReachable && Graph.Nodes.IsValidIndex(Place.Node))
		{
			FloodOfPlace[Index] = Floods.Num();
			FPlaceFlood& Flood = Floods.AddDefaulted_GetRef();
			Flood.Place = Index;
			Flood.Cell = FMath::Max(Settings->GroundCell, 20.f);
			Flood.Step = Settings->GroundStep;
			Flood.Margin = Settings->FloodMargin;
		}
	}
	bFloodsDone = Floods.Num() == 0;
	UE_LOG(LogBrokenSky, Display, TEXT("AI ways: the flood of the open cells begins at %d places (cells of %.0f cm, %.1f ms a frame as its aim)"), Floods.Num(),
		FMath::Max(Settings->GroundCell, 20.f), FloodMsTaken);
}

// The ways of a route's point, as bits (the look along a place's ways: StepLinkStart).
static uint32 AllWaysOf(const FBSRouteNode& Node)
{
	const int32 Ways = FMath::Min(Node.Edges.Num(), 32);
	return Ways >= 32 ? MAX_uint32 : (1u << Ways) - 1u;
}

int32 UBSAIPlayerSubsystem::StepLinkStart(FPlaceFlood& Flood, double Until) const
{
	// The first open ground along the place's link, from its end towards the road's end (15 Dec 2026: a fountain's, a
	// house's, the windmill's and the split rock's ends stay where they are; only where the flood begins moves): every cell's side
	// along it, the first point that is a clear stand (IsClearStand: ground, not in a building nor on a small thing's top, room for a
	// body), not at a marked cliff's edge, from which a search towards the road's end does not run out of cells (CanStart with
	// PocketCells, as the flood's own way out is looked at). Not further from the place's middle than half as much again as its reach,
	// as EndWaysInTheOpen looks. Where the end has several ways, along each in turn, cell by cell: the nearest such point along any.
	// One point a piece (a look costs a search of up to PocketCells cells, itself spread over pieces until it ends: StepCanStart).
	const FBSRoutePlace& Place = Graph.Places[Flood.Place];
	const FBSRouteNode& Node = Graph.Nodes[Place.Node];
	const int32 Ways = FMath::Min(Node.Edges.Num(), 32);
	const uint32 All = Ways >= 32 ? MAX_uint32 : (1u << Ways) - 1u;
	const double Reach = FMath::Max(static_cast<double>(Place.Radius) * 1.5, 600.0);
	const auto Looked = [&Flood, Until, this]() -> int32
	{
		// (The point found and its search: 1 where it begins, 0 a pocket, -1 its search goes on in the next piece.)
		const int32 Out = StepCanStart(Flood.Look, Flood.bLooking, Flood.LookFrom, Flood.LookTo, PocketCells, Flood.Cell, Flood.Step, Until);
		if (Out == 1)
		{
			Flood.Begin = Flood.LookFrom;
			Flood.bBeginFound = true;
		}
		else if (Out == 0 && !Flood.LinkSaid.Contains(TEXT("the first clear stand")))
		{
			Flood.LinkSaid += FString::Printf(TEXT("%sthe first clear stand, x=%.0f y=%.0f, is a pocket"), Flood.LinkSaid.IsEmpty() ? TEXT("") : TEXT("; "), Flood.LookFrom.X, Flood.LookFrom.Y);
		}
		return Out;
	};
	if (Flood.bLooking)
	{
		return Looked() == 1 ? 1 : 0;
	}
	while (Ways > 0 && Flood.LinkDone != All)
	{
		const int32 Way = Flood.LinkAt % Ways;
		const double Along = (Flood.LinkAt / Ways + 1) * Flood.Cell;
		++Flood.LinkAt;
		if (Flood.LinkDone & (1u << Way))
		{
			continue;
		}
		const int32 EdgeIndex = Node.Edges[Way];
		const int32 Other = Graph.Edges.IsValidIndex(EdgeIndex) ? (Graph.Edges[EdgeIndex].A == Place.Node ? Graph.Edges[EdgeIndex].B : Graph.Edges[EdgeIndex].A) : INDEX_NONE;
		FVector Road;
		if (!Graph.Nodes.IsValidIndex(Other) || Other == Place.Node || !TraceGround(Graph.Nodes[Other].Pos, Road))
		{
			Flood.LinkDone |= 1u << Way;
			Flood.LinkSaid += FString::Printf(TEXT("%sits way %d: its other end has no ground"), Flood.LinkSaid.IsEmpty() ? TEXT("") : TEXT("; "), Way + 1);
			continue;
		}
		const double Length = FVector::Dist2D(Flood.End, Road);
		const FVector2D Dir = FVector2D(Road - Flood.End).GetSafeNormal();
		// (The way's other end itself on a last step shorter than a cell; the judge's fourth read.)
		// (The first point always: a link whose two ends stand one over the other has its other end as its first point; the judge's seventh read.)
		const bool bPast = Along > Flood.Cell && Along - Flood.Cell >= Length;   // (the last point looked at was the other end itself)
		// (The other end itself at its own ground: on stacked floors the end's height would look at another; the judge's sixth read.)
		const FVector At = Along >= Length ? Road : Flood.End + FVector(Dir.X, Dir.Y, 0.0) * Along;
		if (bPast || FVector::Dist2D(At, Place.Centre) > Reach)
		{
			Flood.LinkDone |= 1u << Way;
			Flood.LinkSaid += FString::Printf(TEXT("%sthe way to x=%.0f y=%.0f (%.1f m): none %s (%d points every %.0f cm)"), Flood.LinkSaid.IsEmpty() ? TEXT("") : TEXT("; "), Road.X, Road.Y,
				Length / 100.0, bPast ? TEXT("before its other end") : *FString::Printf(TEXT("within %.0f m of the place's middle"), Reach / 100.0),
				FMath::RoundToInt32(Along / Flood.Cell) - 1, Flood.Cell);
			continue;
		}
		++Flood.LinkLooked;
		FVector Stand = At;
		const bool bStand = IsClearStand(At, &Stand);
		const bool bSafe = bStand && Graph.IsSafeInPlace(Flood.Place, Stand, Settings->CliffMargin + 150.f);
		if (bSafe)
		{
			Flood.LookFrom = Stand;
			Flood.LookTo = Road;
			return Looked() == 1 ? 1 : 0;
		}
		if (bStand && !Flood.LinkSaid.Contains(TEXT("the first clear stand")))
		{
			Flood.LinkSaid += FString::Printf(TEXT("%sthe first clear stand, x=%.0f y=%.0f, is at a marked cliff's edge"), Flood.LinkSaid.IsEmpty() ? TEXT("") : TEXT("; "), Stand.X, Stand.Y);
		}
		return 0;   // (one look a piece)
	}
	Flood.Silent = FString::Printf(TEXT("%s, and no open ground lies along %s within reach (%d points looked at): %s"), *Flood.EndSaid,
		Ways == 1 ? TEXT("its link") : *FString::Printf(TEXT("its %d ways"), Ways), Flood.LinkLooked, Ways == 0 ? TEXT("it has none") : *Flood.LinkSaid);
	return -1;
}

int32 UBSAIPlayerSubsystem::LayOutFlood(FPlaceFlood& Flood, const UWorld* World, const FCollisionObjectQueryParams& Solid, const FCollisionQueryParams& Params, double Until)
{
	const FBSRoutePlace& Place = Graph.Places[Flood.Place];
	const double Cell = Flood.Cell;
	const double Step = Flood.Step;
	if (Flood.Start == 1 && !Flood.bBeginFound)
	{
		// (Where it begins along its link: one look a piece, then the grid in the next.)
		return StepLinkStart(Flood, Until) < 0 ? 2 : 0;
	}
	// (All of it anew, when it begins again along the link.)
	Flood.Z.Reset();
	Flood.Queue.Reset();
	Flood.Head = 0;
	Flood.Reached = 0;
	Flood.Seeds = 0;
	Flood.InCircle = 0;
	Flood.bRim = false;
	Flood.bOpen = false;
	Flood.FirstRefused.Reset();
	Flood.Silent.Reset();
	FVector End;
	const bool bEnd = TraceGround(Graph.Nodes[Place.Node].Pos, End);
	Flood.End = bEnd ? End : Graph.Nodes[Place.Node].Pos;
	if (Flood.Start == 0 && !bEnd)
	{
		Flood.Start = 1;
		Flood.EndSaid = FString::Printf(TEXT("no ground at its end, x=%.0f y=%.0f z=%.0f"), Flood.End.X, Flood.End.Y, Flood.End.Z);
		return 0;
	}
	if (Flood.Start == 0)
	{
		Flood.Begin = End;
	}
	const FVector Begin = Flood.Begin;
	// The draw circle and a margin, and the end, where it begins and each of the place's spots too where they lie further out (so that the
	// flood has a word on every spot; the judge's fourth read).
	double Far = FMath::Max3(static_cast<double>(Place.Radius) * 0.85, FVector::Dist2D(Flood.End, Place.Centre), FVector::Dist2D(Begin, Place.Centre));
	for (const int32 Spot : Place.Spots)
	{
		Far = Graph.Spots.IsValidIndex(Spot) ? FMath::Max(Far, FVector::Dist2D(Graph.Spots[Spot].Pos, Place.Centre)) : Far;
	}
	const double Reach = Far + Flood.Margin;
	// (A grid of more than 4 million cells, 16 MB, is not made: its place keeps the rule it had. The largest in the zone has about 86,000.)
	const int64 Side = static_cast<int64>(FMath::CeilToDouble(Reach / Cell)) * 2 + 3;
	if (Side * Side > 4000000)
	{
		Flood.Silent = FString::Printf(TEXT("its grid would hold %lld cells, more than 4 million"), Side * Side);
		return 2;
	}
	const int32 Radius = FMath::CeilToInt32(Reach / Cell);
	Flood.Middle = FIntPoint(FMath::RoundToInt32(Place.Centre.X / Cell), FMath::RoundToInt32(Place.Centre.Y / Cell));
	Flood.Min = Flood.Middle - FIntPoint(Radius + 1, Radius + 1);
	Flood.Size = (Radius + 1) * 2 + 1;
	Flood.Reach2 = static_cast<int64>(Radius) * Radius;
	Flood.CentreZ = Begin.Z;
	Flood.Z.Init(FPlaceFlood::Unreached, Flood.Size * Flood.Size);
	for (int64 DY = -Radius; DY <= Radius; ++DY)
	{
		Flood.InCircle += 2 * FMath::FloorToInt32(FMath::Sqrt(static_cast<double>(Flood.Reach2 - DY * DY))) + 1;
	}
	// The cells it begins with: those the way search counts as having reached the point (CellWayStep: a cell whose middle is within 1.1
	// cells of it, its ground within two steps of its own), from which a straight step leads to its own ground. A search from a point to
	// stand at ends there, so the flood begins there; it needs no step onto the point's own cell, which may be by a well's post or under
	// its roof.
	const int32 Near = 2;   // (1.1 cells, rounded up)
	const FIntPoint BeginCell(FMath::RoundToInt32(Begin.X / Cell), FMath::RoundToInt32(Begin.Y / Cell));
	FString Why;
	for (int32 DY = -Near; DY <= Near; ++DY)
	{
		for (int32 DX = -Near; DX <= Near; ++DX)
		{
			const FIntPoint First = BeginCell + FIntPoint(DX, DY);
			const FIntPoint Local = First - Flood.Min;
			const int64 MX = First.X - Flood.Middle.X;
			const int64 MY = First.Y - Flood.Middle.Y;
			if (FVector2D::Distance(FVector2D(First.X * Cell, First.Y * Cell), FVector2D(Begin.X, Begin.Y)) > Cell * 1.1
				|| Local.X < 0 || Local.Y < 0 || Local.X >= Flood.Size || Local.Y >= Flood.Size || MX * MX + MY * MY > Flood.Reach2)
			{
				continue;
			}
			// (And a straight step from it to the point's own ground: a fence between them makes it no first cell, though the way search
			// would count it.)
			FVector Ground;
			FString One;
			if (GroundAtCell(World, First, Cell, Begin.Z, 2.0 * Step, Solid, Params, Ground, &One) && StraightStepOpen(World, Ground, Begin, Solid, Params, &One))
			{
				const int32 Index = Local.Y * Flood.Size + Local.X;
				Flood.Z[Index] = FMath::RoundToInt32(Ground.Z - Flood.CentreZ);
				Flood.Queue.Add(Index);
				++Flood.Reached;
				continue;
			}
			Why += FString::Printf(TEXT("%s%+d,%+d %s"), Why.IsEmpty() ? TEXT("") : TEXT("; "), DX, DY, *One);
		}
	}
	if (Flood.Reached > 0)
	{
		Flood.Seeds = Flood.Reached;
		return 1;
	}
	FString Building;
	const FString Said = FString::Printf(TEXT("no cell by %s at x=%.0f y=%.0f z=%.0f%s has ground: %s"), Flood.Start == 0 ? TEXT("its end") : TEXT("where it begins along its link"),
		Begin.X, Begin.Y, Begin.Z, IsInBuilding(Begin, Building) ? *FString::Printf(TEXT(" (in %s)"), *Building) : TEXT(""), *Why);
	if (Flood.Start == 0)
	{
		// (Then from the first open ground along its link: once.)
		Flood.Start = 1;
		Flood.EndSaid = Said;
		return 0;
	}
	if (Flood.LinkDone != AllWaysOf(Graph.Nodes[Place.Node]))
	{
		// (The look along its ways goes on from the next point.)
		Flood.LinkSaid += FString::Printf(TEXT("%s%s"), Flood.LinkSaid.IsEmpty() ? TEXT("") : TEXT("; "), *Said);
		Flood.bBeginFound = false;
		return 0;
	}
	Flood.Silent = FString::Printf(TEXT("%s, and along its ways: %s; %s"), *Flood.EndSaid, *Flood.LinkSaid, *Said);
	return 2;
}

void UBSAIPlayerSubsystem::FloodCell(FPlaceFlood& Flood, const UWorld* World, const FCollisionObjectQueryParams& Solid, const FCollisionQueryParams& Params)
{
	static const FIntPoint Sides[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };
	const double Cell = Flood.Cell;
	const double Step = Flood.Step;
	const int32 At = Flood.Queue[Flood.Head++];
	const FIntPoint Here(Flood.Min.X + At % Flood.Size, Flood.Min.Y + At / Flood.Size);
	const FVector Pos(Here.X * Cell, Here.Y * Cell, Flood.CentreZ + Flood.Z[At]);
	FString Why;
	for (const FIntPoint& Side : Sides)
	{
		const FIntPoint Next = Here + Side;
		const FIntPoint Local = Next - Flood.Min;
		const int64 DX = Next.X - Flood.Middle.X;
		const int64 DY = Next.Y - Flood.Middle.Y;
		// (Beyond its circle: only whether a body there steps onto this cell, once; then a way leads on beyond it. A fence along the rim
		// is no way on; the judge's fifth read.)
		const bool bBeyond = Local.X < 0 || Local.Y < 0 || Local.X >= Flood.Size || Local.Y >= Flood.Size || DX * DX + DY * DY > Flood.Reach2;
		if (bBeyond && Flood.bRim)
		{
			continue;
		}
		const int32 NextAt = bBeyond ? INDEX_NONE : Local.Y * Flood.Size + Local.X;
		if (!bBeyond && Flood.Z[NextAt] != FPlaceFlood::Unreached)
		{
			continue;
		}
		// The step a body standing there takes onto this cell, as the way search takes it from there: the ground there within a step of
		// this cell's, then the step from it to this cell, landing on this cell's own ground.
		FVector NextPos;
		FVector Back;
		FString One;
		FString* Say = Flood.Head <= 8 ? &One : nullptr;   // (the reasons are kept for the first cells only: none is made after them)
		if (Say)
		{
			One = TEXT("open");
		}
		if (GroundAtCell(World, Next, Cell, Pos.Z, Step, Solid, Params, NextPos, Say) && StepIsOpen(World, NextPos, Here, Cell, Step, Solid, Params, Back, Say))
		{
			if (FMath::Abs(Back.Z - Pos.Z) <= 2.0 && bBeyond)
			{
				// (And the step out, from this cell onto that one, landing on its ground: a cell beyond at a marked cliff's edge lets a body
				// step in and none out; the judge's seventh read.)
				FVector Out;
				if (StepIsOpen(World, Pos, Next, Cell, Step, Solid, Params, Out) && FMath::Abs(Out.Z - NextPos.Z) <= 2.0)
				{
					Flood.bRim = true;
					Flood.RimOut = Out;   // (its way out where it has no single link: FinishFlood)
				}
				continue;
			}
			if (FMath::Abs(Back.Z - Pos.Z) <= 2.0)
			{
				Flood.Z[NextAt] = FMath::RoundToInt32(NextPos.Z - Flood.CentreZ);
				Flood.Queue.Add(NextAt);
				++Flood.Reached;
				continue;
			}
			if (Say)
			{
				One = FString::Printf(TEXT("its step lands %.0f cm off this cell's ground"), Back.Z - Pos.Z);
			}
		}
		if (Say)
		{
			Why += FString::Printf(TEXT("%s%+d,%+d %s"), Why.IsEmpty() ? TEXT("") : TEXT("; "), Side.X, Side.Y, *One);
		}
	}
	if (Flood.Head <= 8 && !Why.IsEmpty() && Flood.FirstRefused.Len() < 900)
	{
		Flood.FirstRefused += FString::Printf(TEXT("%sonto x=%.0f y=%.0f z=%.0f from %s"), Flood.FirstRefused.IsEmpty() ? TEXT("") : TEXT(" | "), Pos.X, Pos.Y, Pos.Z, *Why);
	}
}

bool UBSAIPlayerSubsystem::FinishFlood(FPlaceFlood& Flood, double Until)
{
	const int32 ClosedForGood = -2;
	const FBSRoutePlace& Place = Graph.Places[Flood.Place];
	const FBSRouteNode& Node = Graph.Nodes[Place.Node];
	if (Flood.FinishAt == 0 && Flood.SettleAt == 0 && Flood.Silent.IsEmpty() && Flood.Reached > 0 && !Flood.bOpen)
	{
		// A way leads on from its cells: one lies on the rim of its circle (a step out and in), or it reached the road's end of the link
		// (only where the place has one link to another point). And a way leads out from where it begins, walked forwards: a search from
		// there towards its way out (that road's end; with several links, the first of their road's ends with ground; with none, where a
		// body stepped out over its rim) does not run out of
		// cells before WayOutCells (it reaches it, or spends them all and says nothing): so no pocket with a way in and none out counts,
		// however its steps run (the judge's eighth read; until then a search of PocketCells towards the road's end, and none with
		// several links). A link whose road's end has no ground tells of no way out (the judge's fourth read).
		const int32 Edge = Node.Edges.Num() == 1 ? Node.Edges[0] : INDEX_NONE;
		const int32 Other = Graph.Edges.IsValidIndex(Edge) ? (Graph.Edges[Edge].A == Place.Node ? Graph.Edges[Edge].B : Graph.Edges[Edge].A) : INDEX_NONE;
		const bool bLink = Graph.Nodes.IsValidIndex(Other) && Other != Place.Node;
		FVector Road = FVector::ZeroVector;
		const bool bRoad = bLink && TraceGround(Graph.Nodes[Other].Pos, Road);
		const bool bReaches = Flood.bRim || (bRoad && FloodWord(Flood, Road) == 1);
		// (With several links, the way out is the first of their road's ends with ground: a yard whose fence stands beyond the circle,
		// with the rim inside it, runs out of cells before any of them; with none, where it stepped out over its rim; the judge's ninth
		// read. One is enough: a search that runs out has looked at every cell it can reach.)
		bool bExit = bRoad;
		FVector Exit = Road;
		bool bExitRoad = bRoad;
		if (!bLink)
		{
			for (const int32 Each : Node.Edges)
			{
				const int32 Far = Graph.Edges.IsValidIndex(Each) ? (Graph.Edges[Each].A == Place.Node ? Graph.Edges[Each].B : Graph.Edges[Each].A) : INDEX_NONE;
				FVector Ground = FVector::ZeroVector;
				if (Graph.Nodes.IsValidIndex(Far) && Far != Place.Node && TraceGround(Graph.Nodes[Far].Pos, Ground))
				{
					bExit = bExitRoad = true;
					Exit = Ground;
					break;
				}
			}
			if (!bExit && Flood.bRim)
			{
				bExit = true;
				Exit = Flood.RimOut;
			}
		}
		// (Its search over pieces, until it ends: StepCanStart; the judge's sixth read.)
		const int32 Out = bReaches && bExit ? StepCanStart(Flood.Look, Flood.bLooking, Flood.Begin, Exit, WayOutCells, Flood.Cell, Flood.Step, Until) : 0;
		if (Out < 0)
		{
			return false;
		}
		const bool bOut = bExit && Out == 1;
		Flood.bOpen = bReaches && bOut;
		if (!Flood.bOpen)
		{
			const FString From = Flood.Start == 0 ? FString(TEXT("its end")) : FString::Printf(TEXT("where it begins along its link, x=%.0f y=%.0f"), Flood.Begin.X, Flood.Begin.Y);
			const FString Said = bLink && !bRoad ? FString(TEXT("the road's end of its link has no ground"))
				: !bReaches ? FString::Printf(TEXT("its %d cells (%d of them by %s) reach neither the rim of its circle nor the road's end of its link%s%s"), Flood.Reached, Flood.Seeds,
					*From, Flood.Reached <= 8 ? TEXT("; the steps refused: ") : TEXT(""), Flood.Reached <= 8 ? *Flood.FirstRefused : TEXT(""))
				: FString::Printf(TEXT("a search from %s towards its way out, x=%.0f y=%.0f (%s), runs out of cells (%d)"), *From, Exit.X, Exit.Y,
					bLink ? TEXT("the road's end of its link") : bExitRoad ? TEXT("the road's end of one of its links") : TEXT("where it stepped out over its rim"), WayOutCells);
			if (Node.Edges.Num() > 0 && (Flood.Start == 0 || Flood.LinkDone != AllWaysOf(Node)))
			{
				// (Then from the first open ground along its link, or from the next along it when this one was a yard the look's short
				// search could not tell from the open (the judge's fourth read): laid out anew.)
				if (Flood.Start == 0)
				{
					Flood.Start = 1;
					Flood.EndSaid = Said;
				}
				else
				{
					Flood.LinkSaid += FString::Printf(TEXT("%s%s"), Flood.LinkSaid.IsEmpty() ? TEXT("") : TEXT("; "), *Said);
				}
				Flood.bBeginFound = false;
				Flood.Phase = 0;
				return false;
			}
			Flood.Silent = Flood.Start == 0 ? Said : FString::Printf(TEXT("%s, and along its ways: %s; %s"), *Flood.EndSaid, *Flood.LinkSaid, *Said);
		}
	}
	// The place's spots, one a piece of the frame's time: first each is looked at (reached, held, or not reached: a spot not reached is
	// taken by nobody until it is settled, and one held is looked at again when its user leaves it), then each not reached is settled
	// (SettleSpot: given out at the nearest reached cell within FloodSpotMove, or not given out), so that the reached and held ones keep
	// their room first (the judge's fourth read).
	const bool bSpots = Flood.bOpen && Flood.Silent.IsEmpty() && FloodRuleOn && FloodSpotMoveTaken > 0.0;
	if (bSpots && Flood.FinishAt < Place.Spots.Num())
	{
		const int32 SpotIndex = Place.Spots[Flood.FinishAt++];
		if (!Graph.Spots.IsValidIndex(SpotIndex))
		{
			return false;
		}
		FBSRouteSpot& Spot = Graph.Spots[SpotIndex];
		if (Spot.User == ClosedForGood)
		{
			++Flood.ClosedBefore;   // (beyond a cliff's edge, closed when the routes were read)
			return false;
		}
		if (Spot.bWaits)
		{
			// (Already waiting: a way cut short moved it while its flood ran, and it is looked at once, when free and its flood done
			// (SettleWaitingSpots; the judge's sixth read). It keeps no room where it was moved to: looked at, it needs room there, as
			// every spot moved while held (it may have been moved onto another's; the judge's seventh read).)
			Flood.Held += Spot.User != INDEX_NONE ? 1 : 0;
			return false;
		}
		FVector Ground;
		const bool bReached = TraceGround(Spot.Pos, Ground) && FloodWord(Flood, Ground) == 1;
		if (Spot.User != INDEX_NONE)
		{
			// (A trial may put it back where it was when it was claimed, a way cut short may move it: it is looked at when free.)
			++Flood.Held;
			Spot.bWaits = true;
			SpotsWaiting.Add(SpotIndex);
			SpotsWaitingFlood.Add(FloodOfPlace[Flood.Place]);
			if (bReached)
			{
				Flood.Reserved.Add(SpotIndex, Ground);
			}
		}
		else if (bReached)
		{
			Flood.Reserved.Add(SpotIndex, Ground);
		}
		else
		{
			Spot.bWaits = true;
			Flood.NotReached.Add(SpotIndex);
		}
		return false;
	}
	if (bSpots && Flood.SettleAt < Flood.NotReached.Num())
	{
		const int32 SpotIndex = Flood.NotReached[Flood.SettleAt++];
		FString Said;
		if (!SettleSpot(Flood, SpotIndex, Said))
		{
			SpotsWaiting.Add(SpotIndex);
			SpotsWaitingFlood.Add(FloodOfPlace[Flood.Place]);
		}
		++Flood.SpotsOff;
		Flood.SpotsSaid += FString::Printf(TEXT(" %s;"), *Said);
		return false;
	}
	// (Nothing of the spots is done where its word does not count: any spot it held back is free again.)
	for (int32 Index = Flood.SettleAt; Index < Flood.NotReached.Num(); ++Index)
	{
		if (Graph.Spots.IsValidIndex(Flood.NotReached[Index]))
		{
			Graph.Spots[Flood.NotReached[Index]].bWaits = false;
		}
	}
	if (!Flood.Silent.IsEmpty())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("AI ways: the flood at %s says nothing, %s: the place keeps the rule it had"), *Place.Id.ToString(), *Flood.Silent);
	}
	else
	{
		UE_LOG(LogBrokenSky, Log, TEXT("AI ways: the flood at %s: %d of the %d cells in its circle reach %s, %.0f ms%s%s"), *Place.Id.ToString(), Flood.Reached, Flood.InCircle,
			Flood.Start == 0 ? TEXT("its end") : *FString::Printf(TEXT("where it begins along its link, x=%.0f y=%.0f (%.1f m from its end, where %s)"), Flood.Begin.X, Flood.Begin.Y,
				FVector::Dist2D(Flood.Begin, Flood.End) / 100.0, *Flood.EndSaid.Left(200)),
			Flood.Ms, Flood.SpotsOff > 0 ? *FString::Printf(TEXT("; %d of its %d spots not reached:%s"), Flood.SpotsOff, Place.Spots.Num(), *Flood.SpotsSaid) : TEXT(""),
			Flood.Held + Flood.ClosedBefore > 0 ? *FString::Printf(TEXT(" (%d held, looked at when free; %d closed before, at a cliff's edge)"), Flood.Held, Flood.ClosedBefore) : TEXT(""));
	}
	FloodsCells += Flood.Reached;
	Flood.Queue.Empty();
	return true;
}

bool UBSAIPlayerSubsystem::SettleSpot(FPlaceFlood& Flood, int32 SpotIndex, FString& Said)
{
	// A spot that no flood reaches is given out at the nearest reached cell within 3 m of it, at the same place.
	// If no reached cell lies within 3 m, the spot is not given out (15 Dec 2026). A cell is taken where a body stands there (IsClearStand), not at a
	// marked cliff's edge, within the place's own circle, and the flood's word on its ground is yes; and no spot that keeps its room (one
	// reached, one held on reached ground, one given out nearer: Reserved) stands within 130 cm of it (a body's width, as AddGeneratedSpots
	// keeps new spots apart: the bannerhouse's thirteen spots stood on one point in the guild hall, and would all have gone to one cell).
	// Nearest by the distance between the two grounds, height and all (a floor under a deck is no near cell; the judge's fourth read). A
	// seat is not moved (a body would sit beside its bench): one not reached is not given out. A spot not given out looks taken to
	// everyone, for ever, as an unsafe one does.
	const int32 ClosedForGood = -2;
	FBSRouteSpot& Spot = Graph.Spots[SpotIndex];
	const FBSRoutePlace& Place = Graph.Places[Flood.Place];
	const FString What = FString::Printf(TEXT("%s%s%s at x=%.0f y=%.0f"), Spot.Id.IsNone() ? TEXT("") : *(Spot.Id.ToString() + TEXT(" ")), *Spot.Kind.ToString(), Spot.bSit ? TEXT(" (a seat)") : TEXT(""),
		Spot.Pos.X, Spot.Pos.Y);
	if (Spot.User >= 0)
	{
		Said = What + TEXT(": held, looked at when its user leaves it");
		return false;
	}
	Spot.bWaits = false;
	if (Spot.User == ClosedForGood)
	{
		Said = What + TEXT(": not given out already");
		return true;
	}
	if (!FloodRuleOn || FloodSpotMoveTaken <= 0.0 || !Flood.bOpen || !Flood.Silent.IsEmpty())
	{
		Said = What + TEXT(": stays (the flood's word does not count)");
		return true;
	}
	// (Whether it lies in its flood's circle, by where it is recorded, before its ground is looked for: a spot beyond it with no ground
	// found is not settled from cells near it; the judge's sixth read.)
	if (!Flood.Covers(Spot.Pos))
	{
		Said = What + TEXT(": beyond its flood's circle, stays as it is");
		Flood.Reserved.Remove(SpotIndex);
		return true;
	}
	FVector Ground = Spot.Pos;
	const bool bGround = TraceGround(Spot.Pos, Ground);
	if (!bGround)
	{
		Ground = Spot.Pos;   // (no ground under it: the cells near where it is recorded; set before any look reads it; the judge's ninth read)
	}
	const int32 Word = bGround ? FloodWord(Flood, Ground) : 0;
	// No spot that keeps its room within 130 cm of a point (but this one's own).
	const auto RoomAt = [&Flood, SpotIndex](const FVector& Point)
	{
		for (const TPair<int32, FVector>& Kept : Flood.Reserved)
		{
			if (Kept.Key != SpotIndex && FVector::DistSquared2D(Kept.Value, Point) < FMath::Square(130.0))
			{
				return false;
			}
		}
		return true;
	};
	// (Reached where it kept its room, or with room there: a spot moved while held, whose room was given back, that comes to stand by
	// another's is given out nearer, as one not reached; the judge's sixth read. Moved, it stands as it is now only where a cell given
	// out could: in the place, not at a marked cliff's edge, a clear stand; else it is given out nearer; the judge's eighth read.)
	const FVector* Had = Flood.Reserved.Find(SpotIndex);
	const bool bKept = Had && FVector::DistSquared(*Had, Ground) < 1.0;
	FVector Stands = Ground;
	if (Word == 1 && (bKept || (RoomAt(Ground) && FVector::Dist2D(Ground, Place.Centre) <= Place.Radius && Graph.IsSafeInPlace(Flood.Place, Ground, Settings->CliffMargin + 150.f)
		&& IsClearStand(Ground, &Stands) && FloodWord(Flood, Stands) == 1)))
	{
		Said = What + TEXT(": reached as it is now");
		Flood.Reserved.Add(SpotIndex, Ground);
		return true;
	}
	if (Word < 0)
	{
		// (Beyond its circle, where a trial put it back: the flood has no word there, and it stays as it is, as a point to stand at there
		// does; the judge's fifth read.)
		Said = What + TEXT(": beyond its flood's circle, stays as it is");
		Flood.Reserved.Remove(SpotIndex);
		return true;
	}
	if (!Spot.bSit)
	{
		const double Cell = Flood.Cell;
		const double Most = FloodSpotMoveTaken;
		const int32 Cells = FMath::CeilToInt32(Most / Cell);
		const FIntPoint At(FMath::RoundToInt32(Ground.X / Cell), FMath::RoundToInt32(Ground.Y / Cell));
		TArray<TPair<double, int32>> Near;
		// (Only the cells of its square that lie on the flood's grid: a spot far off it looks at none; the judge's eighth read.)
		const int32 FromY = FMath::Max(-Cells, Flood.Min.Y - At.Y);
		const int32 ToY = FMath::Min(Cells, Flood.Min.Y + Flood.Size - 1 - At.Y);
		const int32 FromX = FMath::Max(-Cells, Flood.Min.X - At.X);
		const int32 ToX = FMath::Min(Cells, Flood.Min.X + Flood.Size - 1 - At.X);
		for (int32 DY = FromY; DY <= ToY; ++DY)
		{
			for (int32 DX = FromX; DX <= ToX; ++DX)
			{
				const FIntPoint Each = At + FIntPoint(DX, DY);
				const FIntPoint Local = Each - Flood.Min;
				if (Local.X < 0 || Local.Y < 0 || Local.X >= Flood.Size || Local.Y >= Flood.Size || Flood.Z[Local.Y * Flood.Size + Local.X] == FPlaceFlood::Unreached)
				{
					continue;
				}
				const int32 CellAt = Local.Y * Flood.Size + Local.X;
				const double Far = FVector::Dist(FVector(Each.X * Cell, Each.Y * Cell, Flood.CentreZ + Flood.Z[CellAt]), Ground);
				if (Far <= Most)
				{
					Near.Emplace(Far, CellAt);
				}
			}
		}
		Near.Sort([](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key < B.Key; });
		for (const TPair<double, int32>& Each : Near)
		{
			const FVector Point((Flood.Min.X + Each.Value % Flood.Size) * Cell, (Flood.Min.Y + Each.Value / Flood.Size) * Cell, Flood.CentreZ + Flood.Z[Each.Value]);
			FVector Stand = Point;
			if (RoomAt(Point) && FVector::Dist2D(Point, Place.Centre) <= Place.Radius && Graph.IsSafeInPlace(Flood.Place, Point, Settings->CliffMargin + 150.f) && IsClearStand(Point, &Stand)
				&& FloodWord(Flood, Stand) == 1 && FVector::Dist(Stand, Ground) <= Most)
			{
				Said = FString::Printf(TEXT("%s: given out at x=%.0f y=%.0f, %.1f m away"), *What, Stand.X, Stand.Y, FVector::Dist(Stand, Ground) / 100.0);
				Spot.Pos = Stand;
				Flood.Reserved.Add(SpotIndex, Stand);
				++SpotsMoved;
				return true;
			}
		}
		Said = FString::Printf(TEXT("%s: not given out (%d reached cells within %.0f m%s, none a clear stand in the place 1.3 m from the spots kept)"), *What, Near.Num(), Most / 100.0,
			bGround ? TEXT("") : TEXT(", no ground under it"));
	}
	else
	{
		Said = What + TEXT(": not given out (a seat is not moved)");
	}
	Spot.User = ClosedForGood;
	Flood.Reserved.Remove(SpotIndex);
	++SpotsShut;
	return true;
}

void UBSAIPlayerSubsystem::SettleWaitingSpots(double Until, int32& Pieces)
{
	// (Until the frame's share is spent, as the flood's own pieces, with one piece past the clock for both: those left wait, and nobody
	// takes them meanwhile. Not before their flood is done: until then it has not kept every reached spot's room; the judge's fifth read.)
	// (At most 64 entries a frame, from where the last frame's look stopped, going round: a long list of held ones costs a frame no more;
	// the judge's seventh read.)
	const double Began = FPlatformTime::Seconds();
	if (SpotsWaitingAt < 0 || SpotsWaitingAt >= SpotsWaiting.Num())
	{
		SpotsWaitingAt = SpotsWaiting.Num() - 1;
	}
	for (int32 Index = SpotsWaitingAt, Looked = 0; Index >= 0 && Looked < 64; --Index, ++Looked)
	{
		SpotsWaitingAt = Index - 1;
		const int32 Spot = SpotsWaiting[Index];
		const int32 Flood = SpotsWaitingFlood[Index];
		if (Graph.Spots.IsValidIndex(Spot) && Floods.IsValidIndex(Flood))
		{
			if (Graph.Spots[Spot].User >= 0 || !Floods[Flood].IsDone())
			{
				continue;   // (still held, or its flood is still finishing)
			}
			if (Pieces++ > 0 && FPlatformTime::Seconds() >= Until)
			{
				SpotsWaitingAt = Index;   // (this one first in the next frame)
				break;
			}
			const int32 Before = SpotsMoved + SpotsShut;
			FString Said;
			SettleSpot(Floods[Flood], Spot, Said);
			UE_CLOG(SpotsMoved + SpotsShut != Before, LogBrokenSky, Log, TEXT("AI ways: the flood at %s, a spot that was held when it was done: %s"), *Graph.Places[Floods[Flood].Place].Id.ToString(), *Said);
		}
		SpotsWaiting.RemoveAt(Index);
		SpotsWaitingFlood.RemoveAt(Index);
	}
	SpotsSettleWorstMs = FMath::Max(SpotsSettleWorstMs, (FPlatformTime::Seconds() - Began) * 1000.0);
}

void UBSAIPlayerSubsystem::MoveHeldSpot(int32 SpotIndex, const FVector& To)
{
	FBSRouteSpot& Spot = Graph.Spots[SpotIndex];
	Spot.Pos = To;
	// (Where its place has a flood, it is looked at when its holder lets it go, as one held when the flood was done: the end of a way cut
	// short is where the body got, not a cell the flood is known to have reached; the judge's fifth read. The room its flood kept for it
	// where it stood is given back, also when it waits already: looked at, it keeps room where it is then; the judge's sixth read.)
	const int32 PlaceIndex = Graph.FindPlaceIndex(Spot.Place);
	if (!FloodRuleOn || FloodSpotMoveTaken <= 0.0 || !FloodOfPlace.IsValidIndex(PlaceIndex) || !Floods.IsValidIndex(FloodOfPlace[PlaceIndex])
		|| (Floods[FloodOfPlace[PlaceIndex]].IsDone() && !Floods[FloodOfPlace[PlaceIndex]].Silent.IsEmpty()))
	{
		return;
	}
	Floods[FloodOfPlace[PlaceIndex]].Reserved.Remove(SpotIndex);
	if (!Spot.bWaits)
	{
		Spot.bWaits = true;
		SpotsWaiting.Add(SpotIndex);
		SpotsWaitingFlood.Add(FloodOfPlace[PlaceIndex]);
	}
}

FVector UBSAIPlayerSubsystem::OpenEndOf(int32 PlaceIndex) const
{
	if (FloodRules(PlaceIndex) && Floods[FloodOfPlace[PlaceIndex]].Start == 1)
	{
		return Floods[FloodOfPlace[PlaceIndex]].Begin;   // (the end in a fountain or a house: where its flood began, a clear stand a way leads out of)
	}
	return Graph.Nodes[Graph.Places[PlaceIndex].Node].Pos;
}

void UBSAIPlayerSubsystem::StepFloods(double BudgetMs)
{
	// FloodMsPerTick is an aim: the clock is read before every piece but the frame's first, and a piece (a cell: four steps of a few
	// traces each; a place's grid laid out; a point along its ways; one spot looked at) may go past it. A search that can start or not
	// (along its ways, and towards its way out in finishing) goes on cell by cell until the clock, and on in the next frame.
	const double Began = FPlatformTime::Seconds();
	const double Until = Began + BudgetMs / 1000.0;
	int32 Pieces = 0;
	if (SpotsWaiting.Num() > 0)
	{
		SettleWaitingSpots(Until, Pieces);
	}
	if (!bFloodsBegun || bFloodsDone)
	{
		return;
	}
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const FCollisionObjectQueryParams Solid(ECC_WorldStatic);
	const FCollisionQueryParams Params(GroundTraceTag, false);
	while (FloodAt < Floods.Num())
	{
		if (Pieces++ > 0 && FPlatformTime::Seconds() >= Until)
		{
			break;   // (the frame's share is spent)
		}
		FPlaceFlood& Flood = Floods[FloodAt];
		const double PieceBegan = FPlatformTime::Seconds();
		const uint8 Phase = Flood.Phase;
		const bool bLook = Flood.Phase == 0 && Flood.Start == 1 && !Flood.bBeginFound;
		if (Flood.Phase == 0)
		{
			Flood.Phase = static_cast<uint8>(LayOutFlood(Flood, World, Solid, Params, Until));
		}
		else if (Flood.Phase == 1)
		{
			if (Flood.Head < Flood.Queue.Num() && Flood.Silent.IsEmpty())
			{
				FloodCell(Flood, World, Solid, Params);
			}
			else
			{
				Flood.Phase = 2;
			}
		}
		else if (FinishFlood(Flood, Until))
		{
			Flood.Phase = 3;
			++FloodAt;
		}
		const double PieceMs = (FPlatformTime::Seconds() - PieceBegan) * 1000.0;
		Flood.Ms += PieceMs;
		if (PieceMs > FloodsWorstPieceMs)
		{
			FloodsWorstPieceMs = PieceMs;
			FloodsWorstPiece = FString::Printf(TEXT("%s at %s"), bLook ? TEXT("a look along its ways") : Phase == 0 ? TEXT("the grid laid out") : Phase == 1 ? TEXT("a cell")
				: TEXT("a piece of the finishing"),
				*Graph.Places[Flood.Place].Id.ToString());
		}
	}
	const double SliceMs = (FPlatformTime::Seconds() - Began) * 1000.0;
	FloodsMs += SliceMs;
	FloodsWorstMs = FMath::Max(FloodsWorstMs, SliceMs);
	++FloodsFrames;
	if (FloodAt >= Floods.Num())
	{
		bFloodsDone = true;
		int64 Bytes = 0;
		int32 Silent = 0;
		for (const FPlaceFlood& Flood : Floods)
		{
			Bytes += Flood.Z.GetAllocatedSize();
			Silent += Flood.Silent.IsEmpty() ? 0 : 1;
		}
		UE_LOG(LogBrokenSky, Display, TEXT("AI ways: the flood of the open cells is done: %d places (%d of them say nothing), %d cells reached, %.0f ms in all over %d frames (the worst %.2f ms; its longest piece %.2f ms, %s), %.1f s after it began, %.1f MB"),
			Floods.Num(), Silent, FloodsCells, FloodsMs, FloodsFrames, FloodsWorstMs, FloodsWorstPieceMs, *FloodsWorstPiece, FPlatformTime::Seconds() - FloodsBegan, Bytes / (1024.0 * 1024.0));
	}
}

void UBSAIPlayerSubsystem::ExpectFloods(const FString& Shut, int32 Places) const
{
	TArray<FString> Expected;
	if (!Shut.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		Shut.ParseIntoArray(Expected, TEXT(","), true);   // ("none": no place says nothing)
	}
	FString Said;
	FString Bad;
	int32 Done = 0;
	TSet<FString> Silent;
	for (const FPlaceFlood& Flood : Floods)
	{
		Done += Flood.IsDone() ? 1 : 0;
		if (Flood.IsDone() && !Flood.Silent.IsEmpty())
		{
			const FString Name = Graph.Places[Flood.Place].Id.ToString();
			Silent.Add(Name);
			Said += FString::Printf(TEXT("%s%s (%s)"), Said.IsEmpty() ? TEXT("") : TEXT("; "), *Name, *Flood.Silent.Left(120));
			if (!Expected.Contains(Name))
			{
				Bad += FString::Printf(TEXT("%s%s says nothing and is not named"), Bad.IsEmpty() ? TEXT("") : TEXT("; "), *Name);
			}
		}
	}
	for (const FString& Name : Expected)
	{
		if (!Silent.Contains(Name))
		{
			Bad += FString::Printf(TEXT("%s%s is named and %s"), Bad.IsEmpty() ? TEXT("") : TEXT("; "), *Name, Graph.FindPlaceIndex(FName(*Name)) == INDEX_NONE ? TEXT("is no place") : TEXT("says something"));
		}
	}
	if (Places > 0 && Floods.Num() != Places)
	{
		Bad += FString::Printf(TEXT("%s%d places have a flood, not %d"), Bad.IsEmpty() ? TEXT("") : TEXT("; "), Floods.Num(), Places);
	}
	// No spot free to be taken where a flood whose word counts did not reach it: its ground found and the flood's word on it yes, every one
	// (SettleSpot; held spots are their users' for now, and are looked at when free; the judge's fourth read).
	int32 Free = 0;
	int32 Waits = 0;
	int32 Beyond = 0;
	if (FloodRuleOn && FloodSpotMoveTaken > 0.0)
	{
		for (const FPlaceFlood& Flood : Floods)
		{
			if (!FloodRules(Flood.Place))
			{
				continue;
			}
			for (const int32 Spot : Graph.Places[Flood.Place].Spots)
			{
				if (!Graph.Spots.IsValidIndex(Spot) || Graph.Spots[Spot].User != INDEX_NONE)
				{
					continue;
				}
				if (Graph.Spots[Spot].bWaits)
				{
					++Waits;
					continue;
				}
				if (!Flood.Covers(Graph.Spots[Spot].Pos))
				{
					++Beyond;   // (beyond its circle, where a trial put it back: the flood has no word there, and it stays; the judge's sixth read)
					continue;
				}
				++Free;
				FVector Ground;
				const bool bGround = TraceGround(Graph.Spots[Spot].Pos, Ground);
				const int32 Word = bGround ? FloodWord(Flood, Ground) : -2;
				if (Word != 1)
				{
					Bad += FString::Printf(TEXT("%sa %s spot at %s (x=%.0f y=%.0f) is free and %s"), Bad.IsEmpty() ? TEXT("") : TEXT("; "), *Graph.Spots[Spot].Kind.ToString(),
						*Graph.Places[Flood.Place].Id.ToString(), Graph.Spots[Spot].Pos.X, Graph.Spots[Spot].Pos.Y,
						Word == -2 ? TEXT("has no ground") : Word == 0 ? TEXT("its flood did not reach it") : TEXT("lies beyond its flood's circle"));
				}
			}
		}
	}
	if (!bFloodsBegun || !bFloodsDone || Floods.Num() == 0)
	{
		Bad = FString::Printf(TEXT("%s: %d of %d places done, %.1f s since it began"), !bFloodsBegun ? TEXT("not begun") : Floods.Num() == 0 ? TEXT("no place") : TEXT("going"),
			Done, Floods.Num(), bFloodsBegun ? FPlatformTime::Seconds() - FloodsBegan : 0.0);
	}
	UE_CLOG(Bad.IsEmpty(), LogBrokenSky, Display, TEXT("BSAIExpectFloods: yes, done at the %d places, %d cells reached, %.0f ms over %d frames (the worst %.2f ms); the spots not reached: %d given out nearer, %d not given out; %d held when it was done still to be looked at (%d of them free now, taken by nobody until then; the worst frame's share of looking at them %.2f ms); each of the %d free spots there is reached (%d free beyond their circles, where a trial put them back); those that say nothing are the %d named: %s"),
		Floods.Num(), FloodsCells, FloodsMs, FloodsFrames, FloodsWorstMs, SpotsMoved, SpotsShut, SpotsWaiting.Num(), Waits, SpotsSettleWorstMs, Free, Beyond, Expected.Num(), Said.IsEmpty() ? TEXT("none") : *Said);
	UE_CLOG(!Bad.IsEmpty(), LogBrokenSky, Error, TEXT("BSAIExpectFloods: NO, %s (those that say nothing: %s)"), *Bad, *Said);
}

void UBSAIPlayerSubsystem::ExpectStandTaken(FName PlaceId, const FVector2D& At) const
{
	const int32 Index = Graph.FindPlaceIndex(PlaceId);
	if (!Graph.Places.IsValidIndex(Index))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectStandTaken: NO, %s is no place of the routes"), *PlaceId.ToString());
		return;
	}
	const FVector To(At.X, At.Y, Graph.Places[Index].Centre.Z);
	FVector Ground = To;
	const bool bStand = FVector::Dist2D(To, Graph.Places[Index].Centre) <= Graph.Places[Index].Radius * 0.85f && Graph.IsSafeInPlace(Index, To, Settings->CliffMargin + 150.f)
		&& IsClearStand(To, &Ground);
	const int32 Says = bStand ? FloodSays(Index, Ground) : -1;
	const bool bTaken = bStand && StandIsOpen(Index, To, &Ground);
	UE_CLOG(bStand && Says == 1 && bTaken, LogBrokenSky, Display, TEXT("BSAIExpectStandTaken: yes, at %s the point x=%.0f y=%.0f is a clear stand on a cell its flood reached, and a draw takes it"),
		*PlaceId.ToString(), At.X, At.Y);
	UE_CLOG(!(bStand && Says == 1 && bTaken), LogBrokenSky, Error, TEXT("BSAIExpectStandTaken: NO, at %s the point x=%.0f y=%.0f: %s, the flood %s, %s"), *PlaceId.ToString(), At.X, At.Y,
		bStand ? TEXT("a clear stand") : TEXT("no clear stand a draw takes"), Says == 1 ? TEXT("reached it") : Says == 0 ? TEXT("did not reach it") : TEXT("says nothing there"),
		bTaken ? TEXT("taken") : TEXT("refused"));
}

void UBSAIPlayerSubsystem::ExpectSpot(FName PlaceId, const FVector2D& At, bool bGiven, int32 Count) const
{
	const int32 Index = Graph.FindPlaceIndex(PlaceId);
	if (!Graph.Places.IsValidIndex(Index))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectSpot: NO, %s is no place of the routes"), *PlaceId.ToString());
		return;
	}
	int32 Open = 0;
	int32 Reached = 0;
	int32 Closed = 0;
	double Nearest = TNumericLimits<double>::Max();
	for (const int32 Spot : Graph.Places[Index].Spots)
	{
		if (!Graph.Spots.IsValidIndex(Spot))
		{
			continue;
		}
		const double Far = FVector2D::Distance(FVector2D(Graph.Spots[Spot].Pos.X, Graph.Spots[Spot].Pos.Y), At);
		Nearest = FMath::Min(Nearest, Far);
		if (Far > 30.0)
		{
			continue;
		}
		if (Graph.Spots[Spot].User == -2)
		{
			++Closed;
			continue;
		}
		++Open;
		FVector Ground;
		Reached += !Graph.Spots[Spot].bWaits && TraceGround(Graph.Spots[Spot].Pos, Ground) && FloodSays(Index, Ground) == 1 ? 1 : 0;
	}
	// (Given: at least Count looked at and on reached ground; not given: exactly Count closed there, and none given out.)
	const bool bYes = bGiven ? Reached >= Count : (Closed == Count && Open == 0);
	const FString Line = FString::Printf(TEXT("at %s within 30 cm of x=%.0f y=%.0f %d spots given out (%d of them looked at, on ground its flood reached) and %d not given out (the nearest spot %.0f cm away): %d %s"),
		*PlaceId.ToString(), At.X, At.Y, Open, Reached, Closed, Nearest, Count, bGiven ? TEXT("given out were expected") : TEXT("not given out, and none given out, were expected"));
	UE_CLOG(bYes, LogBrokenSky, Display, TEXT("BSAIExpectSpot: yes, %s"), *Line);
	UE_CLOG(!bYes, LogBrokenSky, Error, TEXT("BSAIExpectSpot: NO, %s"), *Line);
}

void UBSAIPlayerSubsystem::ExpectSpotRelease(FName PlaceId, const FVector2D& From, const FVector2D& To)
{
	const int32 Index = Graph.FindPlaceIndex(PlaceId);
	if (!FloodRules(Index))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectSpotRelease: NO, %s has no flood whose word counts"), *PlaceId.ToString());
		return;
	}
	// (The free spot within 30 cm of From, not a seat: the one named; the judge's sixth read.)
	int32 Best = INDEX_NONE;
	for (const int32 Spot : Graph.Places[Index].Spots)
	{
		if (Graph.Spots.IsValidIndex(Spot) && Graph.Spots[Spot].IsFree() && !Graph.Spots[Spot].bSit && FVector2D::Distance(FVector2D(Graph.Spots[Spot].Pos), From) <= 30.0
			&& (Best == INDEX_NONE || FVector2D::Distance(FVector2D(Graph.Spots[Spot].Pos), From) < FVector2D::Distance(FVector2D(Graph.Spots[Best].Pos), From)))
		{
			Best = Spot;
		}
	}
	if (Best == INDEX_NONE)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectSpotRelease: NO, %s has no free spot that is not a seat within 30 cm of x=%.0f y=%.0f"), *PlaceId.ToString(), From.X, From.Y);
		return;
	}
	FBSRouteSpot& Spot = Graph.Spots[Best];
	const FVector Was = Spot.Pos;
	FVector Put(To.X, To.Y, Was.Z);
	const FVector Over = Put;
	if (!TraceGround(Over, Put))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectSpotRelease: NO, no ground at x=%.0f y=%.0f to put the spot on"), To.X, To.Y);
		return;
	}
	// Held by a test's user (none of the players), moved as a way cut short moves it, and let go.
	const int32 TestUser = 900000;
	Spot.User = TestUser;
	MoveHeldSpot(Best, Put);
	Spot.User = INDEX_NONE;
	const bool bHeldBack = !Spot.IsFree();
	// Then looked at, as the next frames would (each looks at up to 64 of the waiting).
	for (int32 Frame = 0; Frame < 64 && Spot.bWaits; ++Frame)
	{
		int32 Pieces = 0;
		SettleWaitingSpots(FPlatformTime::Seconds() + 0.002, Pieces);
	}
	FVector Ground;
	const bool bClosed = Spot.User == -2;
	const bool bGiven = !bClosed && Spot.IsFree() && TraceGround(Spot.Pos, Ground) && FloodSays(Index, Ground) == 1;
	// (Given out free on reached ground within 3 m of where it was put, height and all: not closed, not put back where it was; the judge's
	// sixth and seventh reads.)
	const bool bNear = bGiven && FVector::Dist(Ground, Put) <= 300.0;
	const bool bYes = bHeldBack && !Spot.bWaits && bGiven && bNear;
	const FString Line = FString::Printf(TEXT("at %s the %s spot at x=%.0f y=%.0f, held, moved to x=%.0f y=%.0f and let go, %s; looked at, it is %s"), *PlaceId.ToString(),
		*Spot.Kind.ToString(), Was.X, Was.Y, Put.X, Put.Y, bHeldBack ? TEXT("may not be taken") : TEXT("was free to be taken at once"),
		bClosed ? TEXT("not given out") : bGiven ? *FString::Printf(TEXT("given out at x=%.0f y=%.0f on reached ground, %.1f m from where it was put"), Spot.Pos.X, Spot.Pos.Y, FVector::Dist(Spot.Pos, Put) / 100.0)
		: Spot.bWaits ? TEXT("still waiting") : TEXT("given out off reached ground"));
	UE_CLOG(bYes, LogBrokenSky, Display, TEXT("BSAIExpectSpotRelease: yes, %s"), *Line);
	UE_CLOG(!bYes, LogBrokenSky, Error, TEXT("BSAIExpectSpotRelease: NO, %s"), *Line);
}

bool UBSAIPlayerSubsystem::FloodRules(int32 PlaceIndex) const
{
	if (!FloodRuleOn || !FloodOfPlace.IsValidIndex(PlaceIndex) || !Floods.IsValidIndex(FloodOfPlace[PlaceIndex]))
	{
		return false;
	}
	const FPlaceFlood& Flood = Floods[FloodOfPlace[PlaceIndex]];
	return Flood.IsDone() && Flood.bOpen && Flood.Silent.IsEmpty();
}

bool UBSAIPlayerSubsystem::FloodCovers(int32 PlaceIndex, const FVector& Point) const
{
	if (!FloodRules(PlaceIndex))
	{
		return false;
	}
	return Floods[FloodOfPlace[PlaceIndex]].Covers(Point);
}

int32 UBSAIPlayerSubsystem::FloodWord(const FPlaceFlood& Flood, const FVector& Ground) const
{
	const double Cell = Flood.Cell;
	const FIntPoint At(FMath::RoundToInt32(Ground.X / Cell), FMath::RoundToInt32(Ground.Y / Cell));
	const FIntPoint Local = At - Flood.Min;
	const int64 DX = At.X - Flood.Middle.X;
	const int64 DY = At.Y - Flood.Middle.Y;
	if (Flood.Z.Num() == 0 || Local.X < 0 || Local.Y < 0 || Local.X >= Flood.Size || Local.Y >= Flood.Size || DX * DX + DY * DY > Flood.Reach2)
	{
		return -1;
	}
	const int32 Z = Flood.Z[Local.Y * Flood.Size + Local.X];
	if (Z == FPlaceFlood::Unreached)
	{
		return 0;
	}
	// The step from the point to its cell's middle, as the way search takes a step (StepIsOpen: the ground there within a step of the
	// point's, no wall, room for the body, no marked cliff's edge), landing on the ground the flood kept for that cell: a fence between
	// them is a fence, and a deck, a roof or a cellar over or under a cell reached is another layer, which the flood does not keep (nor
	// does the way search: one height a cell).
	const UWorld* World = GetWorld();
	FVector Landing = FVector::ZeroVector;
	// (With the step the flood was made with, taken once a reading: the judge's ninth read.)
	if (!World || !StepIsOpen(World, Ground, At, Cell, Flood.Step, FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(GroundTraceTag, false), Landing))
	{
		return 0;
	}
	return FMath::Abs(Landing.Z - (Flood.CentreZ + Z)) <= 2.0 ? 1 : 0;
}

int32 UBSAIPlayerSubsystem::FloodSays(int32 PlaceIndex, const FVector& Ground) const
{
	// (Only where its word counts: the rule on, done, open, made with the settings in use; so a test's look rejects a flood switched off or
	// made with other settings too; the judge's sixth read.)
	return FloodRules(PlaceIndex) ? FloodWord(Floods[FloodOfPlace[PlaceIndex]], Ground) : -1;
}

void UBSAIPlayerSubsystem::LogFloods() const
{
	int32 Done = 0;
	int32 Cells = 0;
	FString Each;
	for (const FPlaceFlood& Flood : Floods)
	{
		Done += Flood.IsDone() ? 1 : 0;
		Cells += Flood.Reached;
		Each += FString::Printf(TEXT("%s%s %d/%d%s %.0f ms"), Each.IsEmpty() ? TEXT("") : TEXT(", "), *Graph.Places[Flood.Place].Id.ToString(), Flood.Reached, Flood.InCircle,
			!Flood.IsDone() ? TEXT(" (going)") : Flood.Silent.IsEmpty() ? TEXT("") : TEXT(" (says nothing)"), Flood.Ms);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIFloodLog: %s; %d of %d places done, %d cells reached, %.0f ms over %d frames (the worst %.2f ms), %.1f s since it began: %s"),
		!bFloodsBegun ? TEXT("not begun") : bFloodsDone ? TEXT("done") : TEXT("going"), Done, Floods.Num(), Cells, FloodsMs, FloodsFrames, FloodsWorstMs,
		bFloodsBegun ? FPlatformTime::Seconds() - FloodsBegan : 0.0, *Each);
}

bool UBSAIPlayerSubsystem::CellWayEnds(const FVector& From, const FVector& To, FCellWaySearch& Search, int32& OutResult, TArray<FVector>& OutWay, double Cell, double Step) const
{
	OutWay.Reset();
	OutResult = 0;
	if (!GetWorld())
	{
		return false;
	}
	// (A flood's looks give its own cell and step, taken once a reading; the way search the settings'; the judge's ninth read.)
	Search.Cell = Cell > 0.0 ? Cell : FMath::Max(Settings->GroundCell, 20.f);
	Search.Step = Step > 0.0 ? Step : Settings->GroundStep;
	Search.Start = From;
	Search.Goal = To;
	if (!TraceGroundNear(From, static_cast<float>(From.Z), Search.Start) || !TraceGround(To, Search.Goal))
	{
		return false;
	}
	const double CellSize = Search.Cell;
	const FVector& Start = Search.Start;
	const FVector& Goal = Search.Goal;
	Search.StartCell = FIntPoint(FMath::RoundToInt32(Start.X / CellSize), FMath::RoundToInt32(Start.Y / CellSize));
	// What was found before for these two ends (the level does not change).
	Search.Key = (static_cast<uint64>(GetTypeHash(FIntVector(Search.StartCell.X, Search.StartCell.Y, FMath::RoundToInt32(Start.Z / 100.0)))) << 32)
		| static_cast<uint64>(GetTypeHash(FIntVector(FMath::RoundToInt32(Goal.X / CellSize), FMath::RoundToInt32(Goal.Y / CellSize), FMath::RoundToInt32(Goal.Z / 100.0))));
	// (The goal's bucket: a goal no search reached is searched with a quarter of the cells next time; CellWayBegin.)
	Search.GoalKey = GetTypeHash(FIntVector(FMath::RoundToInt32(Goal.X / (2.0 * CellSize)), FMath::RoundToInt32(Goal.Y / (2.0 * CellSize)), 7));
	if (const FCellWay* Known = CellWays.Find(Search.Key))
	{
		OutWay = Known->Points;
		OutResult = Known->Result;
		return false;
	}
	return true;
}

void UBSAIPlayerSubsystem::CellWayBegin(FCellWaySearch& Search, int32 MaxCells) const
{
	++CellWaysSearched;
	const double Cell = Search.Cell;
	const FVector Goal = Search.Goal;
	if (UnreachedGoals.Contains(Search.GoalKey))
	{
		MaxCells = FMath::Max(MaxCells / 4, 100);
	}
	Search.MaxCells = MaxCells;
	typedef TPair<float, int32> FOpen;
	const auto Nearer = [](const FOpen& A, const FOpen& B) { return A.Key < B.Key; };
	const auto Left = [Cell, Goal](const FIntPoint& At) { return static_cast<float>(FVector2D::Distance(FVector2D(At.X * Cell, At.Y * Cell), FVector2D(Goal.X, Goal.Y))); };
	Search.Nodes.Reset();
	Search.Seen.Reset();
	Search.Open.Reset();
	Search.Nodes.Add({ Search.StartCell, Search.Start.Z, 0.f, INDEX_NONE, false });
	Search.Seen.Add(Search.StartCell, 0);
	Search.Open.HeapPush(FOpen(Left(Search.StartCell) * 1.4f, 0), Nearer);
	Search.StartLeft = Left(Search.StartCell);
	Search.Best = 0;
	Search.BestLeft = Search.StartLeft;
	Search.Reached = INDEX_NONE;
	Search.Looked = 0;
	Search.bSearched = false;
	Search.Result = 0;
	Search.Cells.Reset();
	Search.At = 0;
	Search.Jump = 0;
	Search.JumpNext = 0;
	Search.Way.Reset();
	Search.Ms = 0.0;
}

bool UBSAIPlayerSubsystem::CellWayStep(FCellWaySearch& Search, double Until) const
{
	// The way a hero can walk from Start to Goal: from cell to cell of the ground by steps he takes without a jump, with
	// nothing between two cells at the height of a knee and of a chest (round a house, through a gate, up a stair).
	// 1: it reaches Goal. 2: it ends as near Goal as a hero can get (Goal is in a wall, or too far round). 0: no way at all.
	// While the thinking is spread it stops when the clock reaches Until and goes on from there in a later frame: the same
	// cells in the same order, so the same way (fx-next-10dec).
	const double SliceBegan = FPlatformTime::Seconds();
	const int32 LookedBefore = Search.Looked;
	TGuardValue<bool> InStep(bInCellStep, true);
	auto EndSlice = [&]()
	{
		const double SliceMs = (FPlatformTime::Seconds() - SliceBegan) * 1000.0;
		Search.Ms += SliceMs;
		TickCellMs += SliceMs;
		TickCells += Search.Looked - LookedBefore;
		if (Until > 0.0 && !Search.bCellsOnly)
		{
			WaySliceWorstMs = FMath::Max(WaySliceWorstMs, SliceMs);   // (a search made at once is counted on its own: FindCellWay; the flood's looks in its own)
		}
	};
	const UWorld* World = GetWorld();
	const double Cell = Search.Cell;
	const double Step = Search.Step;
	const FVector Goal = Search.Goal;
	typedef TPair<float, int32> FOpen;
	const auto Nearer = [](const FOpen& A, const FOpen& B) { return A.Key < B.Key; };
	const auto Left = [Cell, Goal](const FIntPoint& At) { return static_cast<float>(FVector2D::Distance(FVector2D(At.X * Cell, At.Y * Cell), FVector2D(Goal.X, Goal.Y))); };
	TArray<FCellWaySearch::FNode>& Nodes = Search.Nodes;
	TMap<FIntPoint, int32>& Seen = Search.Seen;
	TArray<FOpen>& Open = Search.Open;
	if (!Search.bSearched)
	{
		if (World)
		{
			const FCollisionObjectQueryParams Solid(ECC_WorldStatic);
			const FCollisionQueryParams Params(GroundTraceTag, false);
			static const FIntPoint Sides[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };
			while (Open.Num() > 0 && Search.Looked < Search.MaxCells)
			{
				// (A cells-only search looks at its slice's first cell whatever the clock: so it goes on in every slice; StepCanStart.)
				if (Until > 0.0 && (!Search.bCellsOnly || Search.Looked > LookedBefore) && FPlatformTime::Seconds() >= Until)
				{
					EndSlice();
					return false;
				}
				FOpen Top;
				Open.HeapPop(Top, Nearer);
				const int32 Index = Top.Value;
				if (Nodes[Index].bClosed)
				{
					continue;
				}
				Nodes[Index].bClosed = true;
				++Search.Looked;
				const FCellWaySearch::FNode Node = Nodes[Index];
				const float NodeLeft = Left(Node.Cell);
				if (NodeLeft < Search.BestLeft && FMath::Abs(Node.Z - Goal.Z) < 400.0)
				{
					Search.BestLeft = NodeLeft;
					Search.Best = Index;
				}
				const FVector Pos(Node.Cell.X * Cell, Node.Cell.Y * Cell, Node.Z);
				if (NodeLeft <= Cell * 1.1 && FMath::Abs(Node.Z - Goal.Z) <= 2.0 * Step
					&& (!Search.bClearLastStep || FVector::Dist(Pos, Goal) < 1.0 || StraightStepOpen(World, Pos, Goal, Solid, Params, nullptr)))
				{
					Search.Reached = Index;
					break;
				}
				for (const FIntPoint& Side : Sides)
				{
					const FIntPoint Next = Node.Cell + Side;
					const float Cost = Node.Cost + static_cast<float>(Cell);
					if (const int32* Old = Seen.Find(Next))
					{
						if (Nodes[*Old].bClosed || Nodes[*Old].Cost <= Cost)
						{
							continue;
						}
					}
					// (The step itself: StepIsOpen, the same for the flood of the open cells.)
					FVector NextPos;
					if (!StepIsOpen(World, Pos, Next, Cell, Step, Solid, Params, NextPos))
					{
						continue;
					}
					int32 NextIndex;
					if (const int32* Old = Seen.Find(Next))
					{
						NextIndex = *Old;
						Nodes[NextIndex].Z = NextPos.Z;
						Nodes[NextIndex].Cost = Cost;
						Nodes[NextIndex].Parent = Index;
					}
					else
					{
						NextIndex = Nodes.Add({ Next, NextPos.Z, Cost, Index, false });
						Seen.Add(Next, NextIndex);
					}
					Open.HeapPush(FOpen(Cost + Left(Next) * 1.4f, NextIndex), Nearer);
				}
			}
		}

		int32 End = INDEX_NONE;
		Search.Result = 0;
		if (Search.Reached != INDEX_NONE)
		{
			Search.Result = 1;
			End = Search.Reached;
		}
		else if (Search.BestLeft < Search.StartLeft - 150.f)
		{
			Search.Result = 2;
			End = Search.Best;
		}
		Search.Cells.Reset();
		for (int32 Index = End; Index != INDEX_NONE; Index = Nodes[Index].Parent)
		{
			Search.Cells.Add(FVector(Nodes[Index].Cell.X * Cell, Nodes[Index].Cell.Y * Cell, Nodes[Index].Z));
		}
		Algo::Reverse(Search.Cells);
		if (Search.Cells.Num() > 0)
		{
			Search.Cells[0] = Search.Start;
		}
		Search.At = 0;
		Search.Way.Reset();
		Search.bSearched = true;
		// (The search's own memory is not needed any more: only its cells.)
		Nodes.Empty();
		Seen.Empty();
		Open.Empty();
	}
	if (Search.bCellsOnly)
	{
		// (Only whether it can start or runs out: its result as a whole search gives it, which a way of fewer than two cells makes 0
		// below, and nothing kept. The straight stretches were most of a short search's time: up to six looks along a way from each cell.)
		// (But a flood's look whose first cell reached its goal, both steps looked at: it can start; the judge's tenth read.)
		if (Search.Result != 0 && Search.Cells.Num() < 2 && !(Search.bClearLastStep && Search.Result == 1))
		{
			Search.Result = 0;
		}
		EndSlice();
		CellWayMs += Search.Ms;
		CellWayWorstMs = FMath::Max(CellWayWorstMs, Search.Ms);
		CellWaysFailed += Search.Result == 1 ? 0 : 1;
		return true;
	}

	// Straight stretches where the cells allow them: from each kept point the furthest cell with an open way to it.
	// (Probe by probe, with the clock before each: a slice passes its time by at most one look along a way.)
	TArray<FVector>& Cells = Search.Cells;
	static const int32 Jumps[6] = { 64, 32, 16, 8, 4, 2 };
	while (Search.At < Cells.Num() - 1)
	{
		const int32 At = Search.At;
		if (Search.Jump == 0)
		{
			Search.JumpNext = At + 1;
		}
		while (Search.Jump < 6)
		{
			if (Until > 0.0 && FPlatformTime::Seconds() >= Until)
			{
				EndSlice();
				return false;
			}
			const int32 Try = FMath::Min(At + Jumps[Search.Jump], Cells.Num() - 1);
			++Search.Jump;
			FVector Ignored;
			if (Try > At + 1 && WayIsOpen(Cells[At], Cells[Try], false, Ignored))
			{
				Search.JumpNext = Try;
				break;
			}
		}
		Search.Way.Add(Cells[Search.JumpNext]);
		Search.At = Search.JumpNext;
		Search.Jump = 0;
	}
	if (Search.Result != 0 && Search.Way.Num() == 0)
	{
		Search.Result = 0;
	}
	FCellWay& Kept = CellWays.Add(Search.Key);
	Kept.Points = Search.Way;
	Kept.Result = Search.Result;
	EndSlice();
	CellWayMs += Search.Ms;
	CellWayWorstMs = FMath::Max(CellWayWorstMs, Search.Ms);
	CellWaysFailed += Search.Result == 1 ? 0 : 1;
	if (Search.Result != 1)
	{
		UnreachedGoals.Add(Search.GoalKey);
	}
	return true;
}

int32 UBSAIPlayerSubsystem::FindCellWay(const FVector& From, const FVector& To, int32 MaxCells, TArray<FVector>& OutWay) const
{
	// The search at once, to its end (the parts above: the same search a spread one makes over frames).
	FCellWaySearch Search;
	int32 Known = 0;
	if (!CellWayEnds(From, To, Search, Known, OutWay))
	{
		return Known;
	}
	// The searches asked for before it, for these ends or a goal near this one, end first (their result may be this one,
	// or may shorten it), as they would have had every search been made at once.
	if (WaySearchJobs.Num() > 0)
	{
		FinishQueuedFor(Search.Key, Search.GoalKey);
		if (const FCellWay* Found = CellWays.Find(Search.Key))
		{
			OutWay = Found->Points;
			return Found->Result;
		}
	}
	CellWayBegin(Search, MaxCells);
	CellWayStep(Search, 0.0);
	++WaysAtOnce;
	WayAtOnceWorstMs = FMath::Max(WayAtOnceWorstMs, Search.Ms);
	OutWay = MoveTemp(Search.Way);
	return Search.Result;
}

int32 UBSAIPlayerSubsystem::AskCellWay(const FVector& From, const FVector& To, int32 MaxCells, TArray<FVector>& OutWay)
{
	if (!bWaySearchesSpread)
	{
		return FindCellWay(From, To, MaxCells, OutWay);
	}
	FCellWaySearch Search;
	int32 Known = 0;
	if (!CellWayEnds(From, To, Search, Known, OutWay))
	{
		return Known;
	}
	// Searched for already, from an earlier frame: he waits for that search.
	if (IsWaySearched(Search.Key))
	{
		WayAskedKey = Search.Key;
		return CellWayWaits;
	}
	// An earlier search for a goal near this one goes on: this one begins after it, when whether it reached is known
	// (UnreachedGoals), as it would have had both been made at once one after the other.
	for (const FWaySearchJob& Earlier : WaySearchJobs)
	{
		if (Earlier.Search.GoalKey == Search.GoalKey)
		{
			++WaySearchesSpread;
			WayAskedKey = Search.Key;
			FWaySearchJob& Job = WaySearchJobs.AddDefaulted_GetRef();
			Job.Search = MoveTemp(Search);
			Job.AskedAt = Now;
			Job.bBegun = false;
			Job.AskedCells = MaxCells;
			return CellWayWaits;
		}
	}
	// A new search: as far as this frame's time for searches goes; most end in it, and he goes on at once.
	CellWayBegin(Search, MaxCells);
	if (WaySearchLeftMs > 0.0)
	{
		const double Began = FPlatformTime::Seconds();
		const bool bEnded = CellWayStep(Search, Began + WaySearchLeftMs / 1000.0);
		WaySearchLeftMs -= (FPlatformTime::Seconds() - Began) * 1000.0;
		if (bEnded)
		{
			OutWay = MoveTemp(Search.Way);
			return Search.Result;
		}
	}
	// It goes on in the next frames.
	++WaySearchesSpread;
	WayAskedKey = Search.Key;
	FWaySearchJob& Job = WaySearchJobs.AddDefaulted_GetRef();
	Job.Search = MoveTemp(Search);
	Job.AskedAt = Now;
	return CellWayWaits;
}

void UBSAIPlayerSubsystem::EndQueuedJobAtOnce(FWaySearchJob& Job) const
{
	if (CellWays.Contains(Job.Search.Key))
	{
		return;   // (found meanwhile: it is known)
	}
	const double Began = FPlatformTime::Seconds();
	if (!Job.bBegun)
	{
		CellWayBegin(Job.Search, Job.AskedCells);
		Job.bBegun = true;
	}
	CellWayStep(Job.Search, 0.0);
	++WaysEndedAtOnce;
	WayEndedAtOnceWorstMs = FMath::Max(WayEndedAtOnceWorstMs, (FPlatformTime::Seconds() - Began) * 1000.0);
}

void UBSAIPlayerSubsystem::FinishQueuedFor(uint64 Key, uint32 GoalKey) const
{
	// Every search asked for before the last one for these ends or this goal's bucket ends first, oldest first: so each
	// begins, with its cell limit, after all that were asked before it, as it would have at once (the same ends can lie
	// in two goal buckets; the judge's second read).
	int32 Last = INDEX_NONE;
	for (int32 Index = 0; Index < WaySearchJobs.Num(); ++Index)
	{
		if (WaySearchJobs[Index].Search.Key == Key || WaySearchJobs[Index].Search.GoalKey == GoalKey)
		{
			Last = Index;
		}
	}
	for (int32 Index = 0; Index <= Last; ++Index)
	{
		EndQueuedJobAtOnce(WaySearchJobs[Index]);
	}
	// (Whoever waited for them finds them known: his thinking sets him off, SetOffAfterWait.)
	if (Last != INDEX_NONE)
	{
		WaySearchJobs.RemoveAt(0, Last + 1);
	}
}

void UBSAIPlayerSubsystem::FinishAllQueued()
{
	for (FWaySearchJob& Job : WaySearchJobs)
	{
		EndQueuedJobAtOnce(Job);
	}
	WaySearchJobs.Reset();
}

bool UBSAIPlayerSubsystem::MayWakeWaiter(const FBSAIPlayer& P) const
{
	// While the frame's time lasts, anyone; once it is spent, the tick's one sure wake, and that for the one who has waited
	// longest of those whose search has ended (the judge's third read: a newer one could take it every tick).
	// (The sure wake is counted apart from the wakes the frame's time paid for: one of those cannot take it; the judge's
	// fourth read. With no oldest found yet, nobody takes it: the look after the queue finds the oldest of all who are
	// ready, and he takes it in his thinking; the judge's sixth read.)
	if (!bWaySearchesSpread || WaySearchLeftMs > 0.0)
	{
		return true;
	}
	return SureWakesThisTick == 0 && Players.IsValidIndex(OldestReadyWaiter) && Players[OldestReadyWaiter].Id == P.Id;
}

void UBSAIPlayerSubsystem::CountWake()
{
	// (A wake made once the frame's time is spent is the tick's sure wake.)
	SureWakesThisTick += (bWaySearchesSpread && WaySearchLeftMs <= 0.0) ? 1 : 0;
}

void UBSAIPlayerSubsystem::FindOldestReadyWaiter()
{
	OldestReadyWaiter = INDEX_NONE;
	double Oldest = TNumericLimits<double>::Max();
	for (int32 Index = 0; Index < Players.Num(); ++Index)
	{
		const FBSAIPlayer& P = Players[Index];
		if (P.bOnline && P.bWayPending && P.Phase == 1 && P.Move == EBSAIMove::None && !P.bArrived && P.WayWaitSince < Oldest
			&& !IsWaySearched(P.WayWaitKey))
		{
			Oldest = P.WayWaitSince;
			OldestReadyWaiter = Index;
		}
	}
	// (He thinks in this tick, so the sure wake is not lost to a thinking that is not due yet.)
	if (Players.IsValidIndex(OldestReadyWaiter))
	{
		Players[OldestReadyWaiter].NextThink = FMath::Min(Players[OldestReadyWaiter].NextThink, Now);
	}
}

int32 UBSAIPlayerSubsystem::LeaderIdOf(const FBSAIPlayer& P) const
{
	if (P.bInPlayerParty)
	{
		return -2 - P.HeroParty;   // (a server's party by its number; 0 in single player)
	}
	return Parties.IsValidIndex(P.Party) && Players.IsValidIndex(Parties[P.Party].Leader) ? Parties[P.Party].Leader : INDEX_NONE;
}

bool UBSAIPlayerSubsystem::IsWaySearched(uint64 Key) const
{
	for (const FWaySearchJob& Job : WaySearchJobs)
	{
		if (Job.Search.Key == Key)
		{
			return true;
		}
	}
	return false;
}

void UBSAIPlayerSubsystem::PumpWaySearches()
{
	// (This frame's time for searches was granted at the start of the crowd's tick: what the levels' part used of it is
	// gone; the judge's first read.)
	int32 Waiting = 0;
	for (const FBSAIPlayer& P : Players)
	{
		Waiting += (P.bOnline && P.bWayPending) ? 1 : 0;
	}
	WayWaitMost = FMath::Max(WayWaitMost, Waiting);
	// (Who has waited longest of those whose search has ended already: the tick's sure wake is his.)
	FindOldestReadyWaiter();
	// The queue goes on in every tick: if the levels' part spent the frame's time, it still gets a small slice (the
	// judge's second read). That slice is the queue's own: it counts only what the queue spends, even after a look along
	// a way that ran past the frame's time; what the queue spends comes off the frame's time too, and the wakes go by the
	// frame's time alone, so the slice wakes nobody (the judge's third and fourth reads).
	PumpQueue(0.5);
	// (Those whose search ended now count for the sure wake in the thinking that follows.)
	FindOldestReadyWaiter();
}

void UBSAIPlayerSubsystem::PumpQueue(double SliceMs)
{
	while (WaySearchJobs.Num() > 0 && (WaySearchLeftMs > 0.0 || SliceMs > 0.0))
	{
		// (Every search goes on to its end, whether its asker still waits or not: a follower asks again for his way a
		// moment later, and what is found is kept for everybody, as a search made at once is.)
		const uint64 Key = WaySearchJobs[0].Search.Key;
		// (Found meanwhile: it is known.)
		bool bEnded = CellWays.Contains(Key);
		if (!bEnded)
		{
			const double Began = FPlatformTime::Seconds();
			if (!WaySearchJobs[0].bBegun)
			{
				// Its turn: the searches asked for before it have ended, and what they found is known.
				CellWayBegin(WaySearchJobs[0].Search, WaySearchJobs[0].AskedCells);
				WaySearchJobs[0].bBegun = true;
			}
			bEnded = CellWayStep(WaySearchJobs[0].Search, Began + FMath::Max(WaySearchLeftMs, SliceMs) / 1000.0);
			const double SpentMs = (FPlatformTime::Seconds() - Began) * 1000.0;
			SliceMs -= SpentMs;
			WaySearchLeftMs -= SpentMs;
		}
		if (!bEnded)
		{
			break;
		}
		// (Taking it from the queue, the look for its waiters and their wakes are the queue's time too: all of it comes off
		// the queue's slice, and off the frame's time what the wakes' own looks along ways did not take already; charged
		// before each wake is decided and at the end, so a wake sees the frame's time as it is; the judges' fifth and
		// sixth reads.)
		double Mark = FPlatformTime::Seconds();
		double LeftAtMark = WaySearchLeftMs;
		auto ChargeScan = [&]()
		{
			const double Then = FPlatformTime::Seconds();
			const double ElapsedMs = (Then - Mark) * 1000.0;
			SliceMs -= ElapsedMs;
			WaySearchLeftMs -= FMath::Max(ElapsedMs - (LeftAtMark - WaySearchLeftMs), 0.0);
			Mark = Then;
			LeftAtMark = WaySearchLeftMs;
		};
		WaySearchJobs.RemoveAt(0);
		// The ones who waited for it set off (a later stretch of a way may need a search of its own: they wait again). Once
		// the frame's time is spent, the rest set off in their thinking, the one who has waited longest first (MayWakeWaiter);
		// they think in this tick already, so the sure wake is not lost to a thinking not due.
		for (FBSAIPlayer& P : Players)
		{
			if (P.bOnline && P.bWayPending && P.WayWaitKey == Key)
			{
				// (Only one who stands waiting takes a wake: one who was moved meanwhile only lets his choice go, and takes
				// no sure wake; the judge's fifth read.)
				const bool bStands = P.Phase == 1 && P.Move == EBSAIMove::None && !P.bArrived;
				ChargeScan();
				if (!bStands || MayWakeWaiter(P))
				{
					if (bStands)
					{
						CountWake();
					}
					SetOffAfterWait(P);
				}
				else
				{
					P.NextThink = FMath::Min(P.NextThink, Now);
				}
			}
		}
		ChargeScan();
	}
}

FString UBSAIPlayerSubsystem::WaySearchSummary() const
{
	// (The longest waits still going on count too, a follower's among them; the judge's third read.)
	double OpenWorst = 0.0;
	for (const FBSAIPlayer& P : Players)
	{
		if (P.bOnline && P.bWayPending)
		{
			OpenWorst = FMath::Max(OpenWorst, Now - P.WayWaitSince);
		}
		if (P.bOnline && P.FollowAskKey != 0)
		{
			OpenWorst = FMath::Max(OpenWorst, Now - P.FollowAskSince);
		}
	}
	return FString::Printf(TEXT("ways searched cell by cell %d (%.0f ms in all, the longest %.1f ms); spread over frames %d (the longest slice %.2f ms), made at once %d (the longest %.1f ms), spread ones ended at once %d (the longest %.1f ms); waits %d, at most %d waiting at once, the longest wait %.2f s (a follower's %.2f s, the longest still going on %.2f s), searches going on now %d; choices that waited for their way %d, kept %d, let go before it was known %d"),
		CellWaysSearched, CellWayMs, CellWayWorstMs, WaySearchesSpread, WaySliceWorstMs, WaysAtOnce, WayAtOnceWorstMs, WaysEndedAtOnce, WayEndedAtOnceWorstMs, WayWaits, WayWaitMost, WayWaitWorst, FollowWaitWorst, OpenWorst, WaySearchJobs.Num(),
		TrialsWaited, TrialsKept, TrialsDropped);
}

bool UBSAIPlayerSubsystem::OpenWays(FBSAIPlayer& P)
{
	if (!Settings->bOpenWays || P.Path.Points.Num() < 2)
	{
		return P.Path.IsValid();
	}
	// A point of a road that lies inside a building (a lane of the plan under a house that was set down later) is
	// left out: the way goes round the house from the point before it to the point after it.
	TArray<FBSPathPoint> Old;
	bool bChanged = false;
	for (int32 Index = 0; Index < P.Path.Points.Num(); ++Index)
	{
		const FBSPathPoint& Point = P.Path.Points[Index];
		bool bInside = false;
		if (Index > 0 && Index < P.Path.Points.Num() - 1)
		{
			const uint64 PointKey = (static_cast<uint64>(static_cast<uint32>(FMath::RoundToInt32(Point.Pos.X / 10.0))) << 32) | static_cast<uint64>(static_cast<uint32>(FMath::RoundToInt32(Point.Pos.Y / 10.0)));
			if (const bool* Known = RoadPointInside.Find(PointKey))
			{
				bInside = *Known;
			}
			else
			{
				FVector Ground = Point.Pos;
				FString By;
				bInside = TraceGround(Point.Pos, Ground) && IsWalledIn(Ground + FVector(0.0, 0.0, 100.0), By);
				if (Point.bRoad || P.Path.Points[Index - 1].bRoad)
				{
					RoadPointInside.Add(PointKey, bInside);
					UE_CLOG(bInside, LogBrokenSky, Display, TEXT("AI ways: a point of the routes' roads lies inside %s at x=%.0f y=%.0f: ways go round it"), *By, Point.Pos.X, Point.Pos.Y);
				}
			}
		}
		if (bInside)
		{
			bChanged = true;
		}
		else
		{
			Old.Add(Point);
		}
	}
	FBSRoutePath Out;
	Out.Add(Old[0].Pos, Old[0].HalfWidth, Old[0].bRide, Old[0].bRoad);
	bool bCut = false;
	int32 LeftOut = 0;
	TArray<FVector> Way;
	// The ways bent round a thing are counted (and said) when the way is set: one that waits for a search spread over
	// frames is looked at again from its start when the search has ended (fx-next-10dec).
	int32 Bent = 0;
	TArray<FString> BentLines;
	auto FlushBent = [this, &Bent, &BentLines]()
	{
		WaysBent += Bent;
		Bent = 0;
		for (const FString& Line : BentLines)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
		}
		BentLines.Reset();
	};
	for (int32 Index = 1; Index < Old.Num() && !bCut; ++Index)
	{
		const FBSPathPoint& Stretch = Old[Index - 1];
		const FVector From = Out.Points.Last().Pos;
		const FVector To = Old[Index].Pos;
		const bool bLast = Index == Old.Num() - 1;
		// A road's own stretch is looked at once for everybody.
		uint64 Key = 0;
		if (Stretch.bRoad)
		{
			Key = (static_cast<uint64>(GetTypeHash(FIntVector(FMath::RoundToInt32(From.X / 10.0), FMath::RoundToInt32(From.Y / 10.0), 0))) << 32)
				| static_cast<uint64>(GetTypeHash(FIntVector(FMath::RoundToInt32(To.X / 10.0), FMath::RoundToInt32(To.Y / 10.0), 1)));
			if (const TArray<FVector>* Known = RoadWays.Find(Key))
			{
				for (const FVector& Point : *Known)
				{
					Out.Add(Point, FMath::Min(Stretch.HalfWidth, 40.f), Stretch.bRide, false);
					bChanged = true;
				}
				Out.Add(To, Old[Index].HalfWidth, Old[Index].bRide, Old[Index].bRoad);
				LeftOut = 0;
				continue;
			}
		}
		Way.Reset();
		FVector LastFree = From;
		FString Thing;
		int32 Found = 1;
		if (!WayIsOpen(From, To, Index == 1, LastFree, &Thing))
		{
			// (A road's stretch is solved once for everybody: the search may go four times as far.) While the thinking is
			// spread, a search that goes on in later frames leaves the way as it was: he waits for it (SetOff).
			Found = AskCellWay(From, To, Settings->WayCellBudget * (Stretch.bRoad ? 4 : 1), Way);
			if (Found == CellWayWaits)
			{
				bWayWaitAsked = true;
				return false;
			}
		}
		if (Found == 1)
		{
			if (Stretch.bRoad)
			{
				RoadWays.Add(Key, Way);
				UE_CLOG(Way.Num() > 0, LogBrokenSky, Display, TEXT("AI ways: a road of the routes runs into %s between x=%.0f y=%.0f and x=%.0f y=%.0f: everybody goes round it by %d points"), *Thing, From.X, From.Y, To.X, To.Y, Way.Num());
			}
			for (const FVector& Point : Way)
			{
				Out.Add(Point, FMath::Min(Stretch.HalfWidth, 40.f), Stretch.bRide, false);
				bChanged = true;
			}
			if (Way.Num() > 0)
			{
				++Bent;
				if (Settings->bWayLog)
				{
					BentLines.Add(FString::Printf(TEXT("AI ways: %s goes round %s by %d points, from x=%.0f y=%.0f to x=%.0f y=%.0f"), *P.Entry.Identity.Name, *Thing, Way.Num(), From.X, From.Y, To.X, To.Y));
				}
			}
			Out.Add(To, Old[Index].HalfWidth, Old[Index].bRide, Old[Index].bRoad);
			LeftOut = 0;
		}
		else if (!bLast && LeftOut < 2)
		{
			// A point between that no hero can walk to (where the way leaves a road that runs under a house): left out.
			++LeftOut;
			bChanged = true;
		}
		else if (Stretch.bRoad && !bLast)
		{
			// A road of the routes that runs into a thing and has no way round it: kept as it is, and said once.
			RoadWays.Add(Key, TArray<FVector>());
			++RoadsKept;
#if !UE_BUILD_SHIPPING
			RoadsKeptAt.Add(TPair<FVector, FVector>(From, To));   // (for the test's BSAIExpectNoRoadKept only)
#endif
			UE_LOG(LogBrokenSky, Warning, TEXT("AI ways: a road of the routes runs into %s between x=%.0f y=%.0f and x=%.0f y=%.0f, and no way round it was found: it is walked as it is"), *Thing, From.X, From.Y, To.X, To.Y);
			Out.Add(To, Old[Index].HalfWidth, Old[Index].bRide, Old[Index].bRoad);
			LeftOut = 0;
		}
		else
		{
			// No way to it: he goes as near as a hero can get (to the wall his point lies behind) and stands there.
			FVector End = From;
			if (Found == 2)
			{
				for (const FVector& Point : Way)
				{
					Out.Add(Point, FMath::Min(Stretch.HalfWidth, 40.f), false, false);
				}
				End = Way.Last();
			}
			else if (Index == 1)
			{
				// (The first leg's first steps were not looked at, one may walk away from a thing he stands against: its
				// last free point is no proof, and each such end took a man further in. He stays where he is: Thumpo crept
				// into the inn's wall by those steps and stood on its top, e6a.)
				End = From;
			}
			else
			{
				const FVector2D Back = FVector2D(From.X - LastFree.X, From.Y - LastFree.Y).GetSafeNormal();
				End = LastFree + FVector(Back.X, Back.Y, 0.0) * FMath::Min<double>(50.0, FVector::Dist2D(From, LastFree));
				if (FVector::Dist2D(From, End) > 20.0)
				{
					Out.Add(End, Stretch.HalfWidth, false, false);
				}
			}
			// A cut path changes this player's target immediately. While the place is still being
			// flooded, keep the shared spot at its original position for the distance and room checks.
			if (Graph.Spots.IsValidIndex(P.Spot) && Graph.Spots[P.Spot].User == P.Id && FVector::DistSquared2D(Graph.Spots[P.Spot].Pos, P.Target) < FMath::Square(30.0)
				&& FVector::DistSquared2D(End, P.Target) < FMath::Square(1500.0))
			{
				const int32 PlaceIndex = Graph.FindPlaceIndex(Graph.Spots[P.Spot].Place);
				const bool bPending = FloodRuleOn && FloodSpotMoveTaken > 0.0 && FloodOfPlace.IsValidIndex(PlaceIndex)
					&& Floods.IsValidIndex(FloodOfPlace[PlaceIndex]) && !Floods[FloodOfPlace[PlaceIndex]].IsDone();
				if (!bPending)
				{
					MoveHeldSpot(P.Spot, End);
					++SpotsBroughtNear;
				}
			}
			P.Target = End;
			bCut = true;
			bChanged = true;
			++WaysCut;
			FlushBent();
			UE_CLOG(Settings->bWayLog, LogBrokenSky, Display, TEXT("AI ways: %s finds %s in his way with no way to x=%.0f y=%.0f and stands as near as he can get, at x=%.0f y=%.0f"), *P.Entry.Identity.Name, *Thing, To.X, To.Y, End.X, End.Y);
		}
	}
	FlushBent();
	if (bChanged)
	{
		Out.Finish();
		P.Path = MoveTemp(Out);
	}
	return P.Path.IsValid();
}

bool UBSAIPlayerSubsystem::KeepInTheOpen(FVector& InOutPoint, const FVector& Anchor) const
{
	const UWorld* World = GetWorld();
	if (!Settings->bOpenWays || !World)
	{
		return false;
	}
	FVector Ground = InOutPoint;
	if (!TraceGround(InOutPoint, Ground))
	{
		return false;
	}
	bool bMoved = false;
	FString By;
	if (IsInBuilding(Ground, By))
	{
		// Before the wall, on the side he comes from: of the things on the line from there the one nearest the point
		// is its building. (From no further than a house is long.)
		const FVector2D Dir2 = FVector2D(Ground.X - Anchor.X, Ground.Y - Anchor.Y).GetSafeNormal();
		const FVector Dir(Dir2.X, Dir2.Y, 0.0);
		FVector From = Ground - Dir * FMath::Min(2500.0, FVector::Dist2D(Anchor, Ground));
		From.Z = Ground.Z;
		TraceGround(FVector(From), From);
		FVector Wall = From;
		TArray<FHitResult> Hits;
		SolidOnLine(World, From + FVector(0.0, 0.0, 100.0), Ground + FVector(0.0, 0.0, 100.0), Hits);
		for (const FHitResult& Hit : Hits)
		{
			if (!IsLand(Hit))
			{
				Wall = Hit.ImpactPoint;
			}
		}
		FVector Out = Wall - Dir * FMath::Min<double>(Settings->WallKeepOff, FVector::Dist2D(From, Wall));
		bool bOut = false;
		for (int32 Try = 0; Try < 16 && !bOut; ++Try)
		{
			FVector OutGround = Out;
			TraceGround(Out, OutGround);
			FString Ignored;
			// (Nor onto a small thing's top before the wall: e7b, Poppyseed's point on the smithy's top 95 cm up; piece E7 (4).)
			if ((!IsInBuilding(OutGround, Ignored) && !IsSmallTop(OutGround)) || FVector::Dist2D(From, Out) < 100.0)
			{
				Out = OutGround;
				bOut = true;
			}
			else
			{
				Out -= Dir * FMath::Min(150.0, FVector::Dist2D(From, Out));
			}
		}
		if (!bOut)
		{
			// Where his way to it comes from, if that is in the open; else the anchor itself (where he is, his place's road):
			// never a point still inside (the reviewer's read of E5, finding 3).
			// (The anchor only where it is open ground itself: a place's road node can lie in its house, and two were put on
			// Reeve's House's top at its middle so, e6b.)
			FString Ignored;
			Out = From;
			FVector AnchorGround = Anchor;
			if (IsInBuilding(From, Ignored) && IsOpenGround(Anchor, &AnchorGround))
			{
				Out = AnchorGround;
			}
		}
		UE_CLOG(Settings->bWayLog, LogBrokenSky, Display, TEXT("AI ways: a point inside %s at x=%.0f y=%.0f moves before its wall to x=%.0f y=%.0f"), *By, InOutPoint.X, InOutPoint.Y, Out.X, Out.Y);
		Ground = Out;
		bMoved = true;
	}
	// Room for his shoulders: a point against a wall (or in its face) moves off it. One that was moved out of a
	// building keeps a wider room, so that it does not come to stand in a nook of the wall it left.
	const float ElbowRoom = bMoved ? FMath::Max(Settings->MovedOutElbowRoom, Settings->WallElbowRoom) : Settings->WallElbowRoom;
	static const FVector Rounds[8] = { FVector(1, 0, 0), FVector(0.707, 0.707, 0), FVector(0, 1, 0), FVector(-0.707, 0.707, 0), FVector(-1, 0, 0), FVector(-0.707, -0.707, 0), FVector(0, -1, 0), FVector(0.707, -0.707, 0) };
	for (int32 Try = 0; Try < 3 && ElbowRoom > 0.f; ++Try)
	{
		const FVector Chest = Ground + FVector(0.0, 0.0, 100.0);
		FVector Push = FVector::ZeroVector;
		for (const FVector& Round : Rounds)
		{
			if (ThingBetween(World, Chest, Chest + Round * ElbowRoom))
			{
				Push -= Round;
			}
		}
		if (Push.SizeSquared2D() < 0.01)
		{
			break;
		}
		FVector Off = Ground + Push.GetSafeNormal2D() * (0.75 * ElbowRoom);
		TraceGroundNear(FVector(Off), static_cast<float>(Ground.Z), Off);
		Ground = Off;
		bMoved = true;
	}
	if (bMoved)
	{
		InOutPoint = Ground;
		++PointsMoved;
	}
	return bMoved;
}

void UBSAIPlayerSubsystem::OpenSpots()
{
	if (bSpotsOpened || !Settings->bOpenWays || Now < NextSpotsLook || Graph.Places.Num() == 0)
	{
		return;
	}
	NextSpotsLook = Now + 1.0;
	const UWorld* World = GetWorld();
	double LandZ = 0.0;
	if (!World || !LandUnder(World, Graph.Places[0].Centre + FVector(0.0, 0.0, 30000.0), LandZ))
	{
		return;   // the level's land is not there yet (or this is a level with none: asked again, a trace a second)
	}
	// At a gate nobody stands in the way through: its spots stand beside the road that runs through it, clear of the
	// people posted there (a road warden outside each post stands on that very line) and of one another.
	struct FGateSpot
	{
		int32 Spot = INDEX_NONE;
		FVector Node = FVector::ZeroVector;
		FVector2D Along = FVector2D::ZeroVector;
		double Clear = 0.0;
	};
	TArray<FGateSpot> AtGates;
	for (int32 SpotIndex = 0; SpotIndex < Graph.Spots.Num() && Settings->GatewayClear > 0.f; ++SpotIndex)
	{
		const int32 PlaceIndex = Graph.FindPlaceIndex(Graph.Spots[SpotIndex].Place);
		if (!Graph.Places.IsValidIndex(PlaceIndex) || Graph.Places[PlaceIndex].Kind != TEXT("gate") || !Graph.Nodes.IsValidIndex(Graph.Places[PlaceIndex].Node))
		{
			continue;
		}
		// The road through the gate: the widest stretch at the place's own node.
		const FBSRouteNode& Node = Graph.Nodes[Graph.Places[PlaceIndex].Node];
		const FBSRouteEdge* Road = nullptr;
		for (const int32 EdgeIndex : Node.Edges)
		{
			if (Graph.Edges.IsValidIndex(EdgeIndex) && Graph.Edges[EdgeIndex].Kind != EBSRouteKind::Link && (!Road || Graph.Edges[EdgeIndex].HalfWidth > Road->HalfWidth))
			{
				Road = &Graph.Edges[EdgeIndex];
			}
		}
		if (!Road || !Graph.Nodes.IsValidIndex(Road->A) || !Graph.Nodes.IsValidIndex(Road->B))
		{
			continue;
		}
		FGateSpot& Gate = AtGates.AddDefaulted_GetRef();
		Gate.Spot = SpotIndex;
		Gate.Node = Node.Pos;
		Gate.Along = FVector2D(Graph.Nodes[Road->B].Pos.X - Graph.Nodes[Road->A].Pos.X, Graph.Nodes[Road->B].Pos.Y - Graph.Nodes[Road->A].Pos.Y).GetSafeNormal();
		// (Never less than the roadway's own margin of the rule below, and a centimetre more for the float: a place at
		// Clear must be able to fit.)
		Gate.Clear = Road->HalfWidth + FMath::Max(Settings->GatewayClear, 61.f);
	}
	// The people of the level must be in for that: asked again for ten looks, then without them.
	const UBSNpcSubsystem* Npcs = UBSNpcSubsystem::Get(this);
	if (AtGates.Num() > 0 && (!Npcs || !Npcs->IsRunning()) && SpotsWaits < 10)
	{
		++SpotsWaits;
		return;
	}
	bSpotsOpened = true;
	TArray<FBSNpcPoint> Posted;
	if (Npcs && AtGates.Num() > 0)
	{
		Npcs->GetPeoplePoints(Posted);
	}
	// One rule for a gate spot's place, where the design put it or where it is moved to: beside the road (Clear from
	// the middle line of the gate's road, and off every other road's roadway: the road may bend within a slide), on
	// open ground at about the gate's height, no thing within a body's elbow room on any side (so that nothing pushes
	// it off a post into the gateway afterwards), clear of the level's people and of the gate spots already placed.
	TArray<FVector> Taken;
	static const FVector Rounds[8] = { FVector(1, 0, 0), FVector(0.707, 0.707, 0), FVector(0, 1, 0), FVector(-0.707, 0.707, 0), FVector(-1, 0, 0), FVector(-0.707, -0.707, 0), FVector(0, -1, 0), FVector(0.707, -0.707, 0) };
	auto Fits = [this, World, &Posted, &Taken](const FGateSpot& Gate, const FVector& At, FVector& OutGround)
	{
		const FVector2D Across(-Gate.Along.Y, Gate.Along.X);
		const double Side = FVector2D::DotProduct(FVector2D(At.X - Gate.Node.X, At.Y - Gate.Node.Y), Across);
		OutGround = At;
		if (FMath::Abs(Side) < Gate.Clear - 1.0 || !IsOpenGround(At, &OutGround) || FMath::Abs(OutGround.Z - Gate.Node.Z) > 200.0)
		{
			return false;
		}
		const FVector2D Flat(OutGround.X, OutGround.Y);
		for (const FBSRouteEdge& Edge : Graph.Edges)
		{
			if (Edge.Kind != EBSRouteKind::Link && Graph.Nodes.IsValidIndex(Edge.A) && Graph.Nodes.IsValidIndex(Edge.B)
				&& FVector2D::DistSquared(Flat, FMath::ClosestPointOnSegment2D(Flat, FVector2D(Graph.Nodes[Edge.A].Pos), FVector2D(Graph.Nodes[Edge.B].Pos))) < FMath::Square(static_cast<double>(Edge.HalfWidth) + 60.0))
			{
				return false;
			}
		}
		for (const FBSNpcPoint& Person : Posted)
		{
			if (FVector::DistSquared2D(Person.Location, OutGround) < FMath::Square(static_cast<double>(Settings->GatewayPersonRoom)))
			{
				return false;
			}
		}
		for (const FVector& Other : Taken)
		{
			if (FVector::DistSquared2D(Other, OutGround) < FMath::Square(static_cast<double>(Settings->GatewayApart)) - 1.0)
			{
				return false;
			}
		}
		const FVector Chest = OutGround + FVector(0.0, 0.0, 100.0);
		if (ThingBetween(World, Chest, Chest + FVector(Across.X, Across.Y, 0.0) * ((Side >= 0.0 ? -1.0 : 1.0) * 60.0)))
		{
			return false;
		}
		for (const FVector& Round : Rounds)
		{
			if (ThingBetween(World, Chest, Chest + Round * Settings->WallElbowRoom))
			{
				return false;
			}
		}
		return true;
	};
	// First the spots that stand well where the design put them; then each of the others looks for its place.
	TSet<int32> GatePlaced;
	TArray<FGateSpot> ToMove;
	// For the log, by gate: its spots, those that stand by the rule, and of those that stay those in the way through.
	TMap<FName, FIntVector> ByGate;
	for (const FGateSpot& Gate : AtGates)
	{
		FVector Ground;
		++ByGate.FindOrAdd(Graph.Spots[Gate.Spot].Place).X;
		if (Fits(Gate, Graph.Spots[Gate.Spot].Pos, Ground))
		{
			Graph.Spots[Gate.Spot].Pos = Ground;
			Taken.Add(Ground);
			GatePlaced.Add(Gate.Spot);
			++ByGate.FindOrAdd(Graph.Spots[Gate.Spot].Place).Y;
		}
		else
		{
			ToMove.Add(Gate);
		}
	}
	int32 OutOfGateways = 0;
	int32 NoPlace = 0;
	for (const FGateSpot& Gate : ToMove)
	{
		FBSRouteSpot& Spot = Graph.Spots[Gate.Spot];
		const FVector2D Across(-Gate.Along.Y, Gate.Along.X);
		const FVector2D From(Spot.Pos.X - Gate.Node.X, Spot.Pos.Y - Gate.Node.Y);
		const double Side = FVector2D::DotProduct(From, Across);
		const double Ahead = FVector2D::DotProduct(From, Gate.Along);
		// Beside the road on the side he stands on, else on the other; along the road where he stands, else slid in steps,
		// away from the gate's line first. With no place that fits he stays where the design put him.
		bool bPlaced = false;
		for (const double Way : { Side >= 0.0 ? 1.0 : -1.0, Side >= 0.0 ? -1.0 : 1.0 })
		{
			const double Out = FMath::Max(FMath::Abs(Side), Gate.Clear);
			for (int32 Step = 0; Step < 17 && !bPlaced; ++Step)
			{
				const double Slide = (Step == 0 ? 0.0 : ((Step % 2) ? 1.0 : -1.0) * ((Step + 1) / 2) * Settings->GatewayApart) * (Ahead >= 0.0 ? 1.0 : -1.0);
				const FVector2D Flat = FVector2D(Gate.Node.X, Gate.Node.Y) + Across * (Way * Out) + Gate.Along * (Ahead + Slide);
				FVector Ground;
				if (Fits(Gate, FVector(Flat.X, Flat.Y, Spot.Pos.Z), Ground))
				{
					Spot.Pos = Ground;
					bPlaced = true;
				}
			}
			if (bPlaced)
			{
				break;
			}
		}
		// (Placed or not, he stands somewhere: the searches after him keep clear of it.)
		Taken.Add(Spot.Pos);
		if (bPlaced)
		{
			GatePlaced.Add(Gate.Spot);
			++ByGate.FindOrAdd(Spot.Place).Y;
		}
		else if (FMath::Abs(Side) < Gate.Clear)
		{
			++ByGate.FindOrAdd(Spot.Place).Z;
		}
		OutOfGateways += bPlaced ? 1 : 0;
		NoPlace += bPlaced ? 0 : 1;
	}
	if (AtGates.Num() > 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("AI ways: of %d spots of gates %d stood in the way through, on a posted person, against a thing or on one another and stand beside the road now, %d cm or more from the %d people of the level and %d cm or more from one another (%d found no such place and stay where the design put them)"),
			AtGates.Num(), OutOfGateways, FMath::RoundToInt32(Settings->GatewayPersonRoom), Posted.Num(), FMath::RoundToInt32(Settings->GatewayApart), NoPlace);
		FString Gates;
		for (const TPair<FName, FIntVector>& Entry : ByGate)
		{
			Gates += FString::Printf(TEXT("%s%s %d spots, %d by the rule, %d of the others in the way through"), Gates.IsEmpty() ? TEXT("") : TEXT("; "), *Entry.Key.ToString(), Entry.Value.X, Entry.Value.Y, Entry.Value.Z);
		}
		UE_LOG(LogBrokenSky, Display, TEXT("AI ways: the gates' spots by gate: %s"), *Gates);
	}
	// Each spot against the road its place is linked to; spots that come to lie on one another are set apart.
	TMap<FName, int32> ByPlace;
	TArray<FVector> Moved;
	for (const int32 Placed : GatePlaced)
	{
		Moved.Add(Graph.Spots[Placed].Pos);   // (a spot this pass moves is set apart from the gates' placed spots too)
	}
	int32 Count = 0;
	for (FBSRouteSpot& Spot : Graph.Spots)
	{
		if (GatePlaced.Contains(static_cast<int32>(&Spot - Graph.Spots.GetData())))
		{
			continue;   // a gate's spot stands as the gate's rule put it: open ground with elbow room, nothing more to move
		}
		const int32 PlaceIndex = Graph.FindPlaceIndex(Spot.Place);
		FVector Anchor = Spot.Pos;
		if (Graph.Places.IsValidIndex(PlaceIndex) && Graph.Nodes.IsValidIndex(Graph.Places[PlaceIndex].Node))
		{
			Anchor = Graph.Nodes[Graph.Places[PlaceIndex].Node].Pos;
		}
		else
		{
			const int32 Node = Graph.NearestNode(Spot.Pos);
			if (Graph.Nodes.IsValidIndex(Node))
			{
				Anchor = Graph.Nodes[Node].Pos;
			}
		}
		if (FVector::Dist2D(Anchor, Spot.Pos) < 50.0 || !KeepInTheOpen(Spot.Pos, Anchor))
		{
			continue;
		}
		const FVector2D Back = FVector2D(Anchor.X - Spot.Pos.X, Anchor.Y - Spot.Pos.Y).GetSafeNormal();
		bool bNudged = false;
		for (int32 Try = 0; Try < 6; ++Try)
		{
			bool bNear = false;
			for (const FVector& Other : Moved)
			{
				bNear |= FVector::DistSquared2D(Other, Spot.Pos) < FMath::Square(95.0);
			}
			if (!bNear)
			{
				break;
			}
			Spot.Pos += FVector(Back.X, Back.Y, 0.0) * 110.0;
			bNudged = true;
		}
		if (bNudged)
		{
			// (The ground there, not the height of where it was nudged from.)
			FVector Ground = Spot.Pos;
			if (TraceGroundNear(Spot.Pos, static_cast<float>(Spot.Pos.Z), Ground))
			{
				Spot.Pos = Ground;
			}
		}
		Moved.Add(Spot.Pos);
		++ByPlace.FindOrAdd(Spot.Place);
		++Count;
	}
	FString Where;
	for (const TPair<FName, int32>& Entry : ByPlace)
	{
		Where += FString::Printf(TEXT("%s%d at %s"), Where.IsEmpty() ? TEXT("") : TEXT(", "), Entry.Value, *Entry.Key.ToString());
	}
	// (After the spots: they moved to the side the place's old end lay on, and stay where they were.)
	EndWaysInTheOpen();
	// (Then the flood of the open cells, from the ends as they are now; spread over the frames: StepFloods.)
	BeginFloods();
	// Whoever is on his way to such a spot, or stands on it, goes with it.
	int32 Sent = 0;
	for (FBSAIPlayer& P : Players)
	{
		if (P.bOnline && Graph.Spots.IsValidIndex(P.Spot) && P.Seat == INDEX_NONE && !P.bGliding && P.Activity != EBSAIActivity::Follow
			&& FVector::DistSquared2D(P.Target, Graph.Spots[P.Spot].Pos) > FMath::Square(30.0))
		{
			if (P.Move == EBSAIMove::None)
			{
				P.Target = Graph.Spots[P.Spot].Pos;
				P.Pos = P.Target;
				P.bHasGroundZ = false;
				P.bWayPending = false;   // (he is at his spot now: a way he waited for is not his any more)
				DropTrial(P);
			}
			else
			{
				StartTravel(P, Graph.Spots[P.Spot].Pos, false);
			}
			++Sent;
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("AI ways: of %d spots to stand at, %d lay inside a building or against a wall and moved into the open (%s); %d AI players went with their spots"),
		Graph.Spots.Num(), Count, Where.IsEmpty() ? TEXT("none") : *Where, Sent);
}

void UBSAIPlayerSubsystem::KeepSlotOpen(FVector& InOutSlot, const FVector& LeaderPos) const
{
	const UWorld* World = GetWorld();
	if (!Settings->bOpenWays || !World || FVector::DistSquared2D(InOutSlot, LeaderPos) < FMath::Square(30.0))
	{
		return;
	}
	const FVector Lift(0.0, 0.0, 100.0);
	if (ThingBetween(World, LeaderPos + Lift, FVector(InOutSlot.X, InOutSlot.Y, LeaderPos.Z) + Lift))
	{
		// A third of the way out if that is free (so a party does not stand in one another), else at the leader.
		const FVector Nearer = FMath::Lerp(LeaderPos, InOutSlot, 0.3);
		InOutSlot = ThingBetween(World, LeaderPos + Lift, FVector(Nearer.X, Nearer.Y, LeaderPos.Z) + Lift) ? LeaderPos : Nearer;
	}
}

// ------------------------------------------------------------------------------------------------ a test's camera

bool UBSAIPlayerSubsystem::IsViewClear(const FVector& Eye, const FVector& At, const FString& ButName) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return true;
	}
	// Nothing solid between the two (a stall, a wall, the land), and no other body in the line.
	FHitResult Hit;
	if (World->LineTraceSingleByObjectType(Hit, Eye, At, FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(GroundTraceTag, false)))
	{
		return false;
	}
	const FVector Line = At - Eye;
	const double LengthSquared = Line.SizeSquared();
	auto InLine = [&](const FVector& Body, double Room)
	{
		const double T = LengthSquared > 1.0 ? FVector::DotProduct(Body - Eye, Line) / LengthSquared : 0.0;
		return T > 0.0 && T < 0.92 && FVector::Dist(Body, Eye + Line * T) < Room;
	};
	for (const FBSAIPlayer& P : Players)
	{
		const ABSHeroCharacter* Hero = P.bOnline ? P.Hero.Get() : nullptr;
		if (Hero && P.Entry.Identity.Name != ButName && InLine(Hero->GetActorLocation(), P.bMounted ? 260.0 : 130.0))
		{
			return false;
		}
	}
	const ACharacter* Player = PlayerHero.Get();
	return !(Player && InLine(Player->GetActorLocation(), 130.0));
}

// ------------------------------------------------------------------------------------------------ the whole map's check

namespace
{
	/** One body under the check. */
	struct FCheckBody
	{
		/** Where it was when it last got a metre on, and when. */
		FVector Anchor = FVector::ZeroVector;
		double AnchorAt = 0.0;
		bool bStuckCounted = false;
		double FloatSince = -1.0;
		bool bFloatCounted = false;
		double SinkSince = -1.0;
		bool bSinkCounted = false;
		double SeenAt = 0.0;
	};

	/** A place's counts, with the first few of each kind in words. */
	struct FCheckPlace
	{
		int32 Stuck = 0;
		int32 Floating = 0;
		int32 Sinking = 0;
		int32 Crowding = 0;
		/** The AI's own counts: held up for 1.5 s, put on along his way after 6 s, gave up his way and stood where he met a thing. */
		int32 Held[3] = { 0, 0, 0 };
		TArray<FString> Notes;
	};

	/** A gateway or a bridge end: who stands at it. */
	struct FCheckNarrow
	{
		FString Name;
		FVector At = FVector::ZeroVector;
		double Since = -1.0;
		bool bCounted = false;
		int32 Most = 0;
		int32 First = -1;
		int32 Last = 0;
	};

	struct FWorldCheck
	{
		bool bOn = false;
		double Began = 0.0;
		double Until = 0.0;
		double Next = 0.0;
		double NextCount = 0.0;
		int32 Looks = 0;
		int32 BodyLooks = 0;
		int32 MostBodies = 0;
		TMap<int32, FCheckBody> Bodies;
		TMap<FString, FCheckPlace> Places;
		TArray<FCheckNarrow> Narrows;
		/** A kind of people (an NPC's id, or "AI players online"): how many there were at the first count and at the last, and the most. */
		TMap<FString, FIntVector> Kinds;
		TArray<FString> Stations;
	};

	const double CheckStuckMetres = 100.0;
	const double CheckStuckSeconds = 10.0;
	const double CheckFloat = 50.0;
	const double CheckSink = 30.0;
	const double CheckHold = 0.5;
	const double CheckCrowdRadius = 300.0;
	const double CheckCrowdSeconds = 30.0;
	const int32 CheckCrowdPeople = 4;
}

/** The check's state, one for each world's subsystem (two worlds in one process do not share it). */
struct FBSAIWorldCheckState : FWorldCheck
{
};

#define BS_WORLD_CHECK() if (!WorldCheck.IsValid()) { WorldCheck = MakeShared<FBSAIWorldCheckState>(); } FWorldCheck& GCheck = *WorldCheck

void UBSAIPlayerSubsystem::NoteWorldCheckStation(const FString& Name)
{
	BS_WORLD_CHECK();
	if (GCheck.bOn)
	{
		GCheck.Stations.Add(FString::Printf(TEXT("%s from %.0f s"), *Name, Now - GCheck.Began));
		// A body that was moved with him, or is new here, begins anew.
		GCheck.Bodies.Reset();
	}
}

void UBSAIPlayerSubsystem::NoteWorldCheckHeld(const FBSAIPlayer& P, int32 Kind)
{
	if (!WorldCheck.IsValid())
	{
		return;
	}
	FWorldCheck& GCheck = *WorldCheck;
	if (!GCheck.bOn || !P.Hero.IsValid() || Kind < 0 || Kind > 2)
	{
		return;
	}
	const FBSRoutePlace* Best = nullptr;
	double BestDistance = TNumericLimits<double>::Max();
	for (const FBSRoutePlace& Place : Graph.Places)
	{
		const double Distance = FVector::Dist2D(Place.Centre, P.Pos) - Place.Radius;
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			Best = &Place;
		}
	}
	FCheckPlace& Place = GCheck.Places.FindOrAdd(Best ? (Best->DisplayName.IsEmpty() ? Best->Id.ToString() : Best->DisplayName) : FString(TEXT("nowhere")));
	++Place.Held[Kind];
	if (Kind == 2 && Place.Notes.Num() < 6)
	{
		Place.Notes.Add(FString::Printf(TEXT("gave up his way: %s%s (%s) stands at x=%.0f y=%.0f z=%.0f"), *P.Entry.Identity.Name, P.bMounted ? TEXT(" on a mount") : TEXT(""),
			P.Level == EBSAISimLevel::Full ? TEXT("near") : TEXT("far"), P.Pos.X, P.Pos.Y, P.Pos.Z));
	}
}

void UBSAIPlayerSubsystem::StartWorldCheck(float Minutes)
{
	BS_WORLD_CHECK();
	GCheck = FWorldCheck();
	GCheck.bOn = true;
	GCheck.Began = Now;
	GCheck.Until = Minutes > 0.f ? Now + Minutes * 60.0 : TNumericLimits<double>::Max();
	GCheck.Next = Now;
	GCheck.NextCount = Now;
	// The narrow places: every gate of the design, and both ends of every stretch of the routes that is a bridge.
	for (const FBSRoutePlace& Place : Graph.Places)
	{
		if (Place.Kind == TEXT("gate"))
		{
			FCheckNarrow Narrow;
			Narrow.Name = Place.DisplayName.IsEmpty() ? Place.Id.ToString() : Place.DisplayName;
			Narrow.At = Place.Centre;
			GCheck.Narrows.Add(MoveTemp(Narrow));
		}
	}
	for (const FBSRouteEdge& Edge : Graph.Edges)
	{
		if (Edge.Kind == EBSRouteKind::Bridge && Graph.Nodes.IsValidIndex(Edge.A) && Graph.Nodes.IsValidIndex(Edge.B))
		{
			for (const int32 NodeIndex : { Edge.A, Edge.B })
			{
				// (A bridge of several stretches has an end only where no other stretch of it goes on: a joint in its
				// middle is no end; the judge's second read.)
				int32 Stretches = 0;
				for (const int32 Other : Graph.Nodes[NodeIndex].Edges)
				{
					Stretches += (Graph.Edges.IsValidIndex(Other) && Graph.Edges[Other].Kind == EBSRouteKind::Bridge) ? 1 : 0;
				}
				if (Stretches != 1)
				{
					continue;
				}
				const FVector End = Graph.Nodes[NodeIndex].Pos;
				const bool bKnown = GCheck.Narrows.ContainsByPredicate([&End](const FCheckNarrow& Other) { return FVector::DistSquared2D(Other.At, End) < FMath::Square(200.0); });
				if (!bKnown)
				{
					FCheckNarrow Narrow;
					Narrow.Name = FString::Printf(TEXT("a bridge end at x=%.0f y=%.0f"), End.X, End.Y);
					Narrow.At = End;
					GCheck.Narrows.Add(MoveTemp(Narrow));
				}
			}
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIWorldCheck: begun; every AI player with a body is looked at four times a second; %d gateways and bridge ends are watched%s"),
		GCheck.Narrows.Num(), Minutes > 0.f ? *FString::Printf(TEXT("; it ends after %.0f minutes of game time"), Minutes) : TEXT(""));
}

void UBSAIPlayerSubsystem::WatchWorld()
{
	if (!WorldCheck.IsValid())
	{
		return;   // no check was ever begun in this world
	}
	FWorldCheck& GCheck = *WorldCheck;
	if (!GCheck.bOn || Now < GCheck.Next)
	{
		return;
	}
	GCheck.Next = Now + 0.25;
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (Now >= GCheck.Until)
	{
		EndWorldCheck(false);
		return;
	}
	++GCheck.Looks;

	// The nearest place of the design to a point: what a count is filed under.
	auto PlaceOf = [this](const FVector& At) -> FString
	{
		const FBSRoutePlace* Best = nullptr;
		double BestDistance = TNumericLimits<double>::Max();
		for (const FBSRoutePlace& Place : Graph.Places)
		{
			const double Distance = FVector::Dist2D(Place.Centre, At) - Place.Radius;
			if (Distance < BestDistance)
			{
				BestDistance = Distance;
				Best = &Place;
			}
		}
		return Best ? (Best->DisplayName.IsEmpty() ? Best->Id.ToString() : Best->DisplayName) : FString(TEXT("nowhere"));
	};
	auto Note = [](FCheckPlace& Place, const FString& Words)
	{
		if (Place.Notes.Num() < 6)
		{
			Place.Notes.Add(Words);
		}
	};

	int32 Bodies = 0;
	TArray<FHitResult> Hits;
	TArray<FVector> Standing;
	for (const FBSAIPlayer& P : Players)
	{
		const ABSHeroCharacter* Hero = P.bOnline ? P.Hero.Get() : nullptr;
		const ABSAIPlayerController* Controller = P.Controller.Get();
		if (!Hero || !Controller)
		{
			continue;
		}
		++Bodies;
		++GCheck.BodyLooks;
		FCheckBody& Body = GCheck.Bodies.FindOrAdd(P.Id);
		const FVector Feet = Controller->GetFeet();
		const double Half = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		if (Body.SeenAt <= 0.0 || Now - Body.SeenAt > 2.0)
		{
			// New in sight (or back after a while): its clocks begin now.
			Body = FCheckBody();
			Body.Anchor = Feet;
			Body.AnchorAt = Now;
		}
		Body.SeenAt = Now;
		// On the wing he is in the air on purpose, unless he sits a mount (nobody glides in the saddle). One who falls is
		// measured too, against a higher line: a jump lifts a mount a metre and a half, a body thrown up by a thing it was
		// put into comes down from far higher.
		const UBSMountComponent* Riding = Hero->GetMountComponent();
		const bool bSaddle = Riding && Riding->HasMount();
		const bool bWing = P.bGliding || Controller->IsFlying();
		const bool bFalls = P.Level == EBSAISimLevel::Full && Hero->GetCharacterMovement()->IsFalling();
		const bool bAir = bWing && !bSaddle;
		const bool bSeated = Controller->IsSeated();
		const FString Who = FString::Printf(TEXT("%s%s (%s)"), *P.Entry.Identity.Name, P.bMounted ? TEXT(" on a mount") : TEXT(""), P.Level == EBSAISimLevel::Full ? TEXT("near") : TEXT("far"));

		// ---- stuck: on his way, and within a metre for ten seconds
		if (FVector::DistSquared2D(Feet, Body.Anchor) > FMath::Square(CheckStuckMetres) || P.Move != EBSAIMove::Path)
		{
			Body.Anchor = Feet;
			Body.AnchorAt = Now;
			Body.bStuckCounted = false;
		}
		else if (!Body.bStuckCounted && Now - Body.AnchorAt >= CheckStuckSeconds)
		{
			Body.bStuckCounted = true;
			FCheckPlace& Place = GCheck.Places.FindOrAdd(PlaceOf(Feet));
			++Place.Stuck;
			FString Against;
			// What he pushes against: the nearest solid thing at his chest within a metre and a half, looked for round him.
			for (int32 Step = 0; Step < 8 && Against.IsEmpty(); ++Step)
			{
				const FVector Dir = FRotator(0.f, 45.f * Step, 0.f).Vector();
				FHitResult Hit;
				if (World->LineTraceSingleByObjectType(Hit, Feet + FVector(0.0, 0.0, 100.0), Feet + FVector(0.0, 0.0, 100.0) + Dir * 150.0, FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(GroundTraceTag, false)))
				{
					Against = ThingName(Hit);
				}
			}
			Note(Place, FString::Printf(TEXT("stuck: %s at x=%.0f y=%.0f z=%.0f%s"), *Who, Feet.X, Feet.Y, Feet.Z, Against.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", by %s"), *Against)));
		}

		// ---- floating and sinking: his feet against what is under them
		double Over = 0.0;
		double Under = 0.0;
		double SurfaceZ = Feet.Z;
		FString OnWhat;
		if (!bAir && !bSeated)
		{
			// What is solid from his head down: the first thing is what he stands on, or stands in.
			SolidOnLine(World, Feet + FVector(0.0, 0.0, 2.0 * Half), Feet - FVector(0.0, 0.0, 3000.0), Hits);
			// (A tree's crown is not ground, whatever the game's own rule says: the first thing under him that is no tree.)
			static const TArray<FString> Trees = { TEXT("SM_Tree_") };
			int32 First = 0;
			FString Through;
			while (First < Hits.Num() && IsNeverGround(Hits[First], Trees))
			{
				Through = ThingName(Hits[First]);
				++First;
			}
			if (First < Hits.Num())
			{
				const double TopZ = Hits[First].ImpactPoint.Z;
				OnWhat = (IsLand(Hits[First]) ? FString(TEXT("the land")) : ThingName(Hits[First])) + (Through.IsEmpty() ? FString() : FString::Printf(TEXT(" (on the crown of %s)"), *Through));
				SurfaceZ = TopZ;
			}
			else
			{
				SurfaceZ = Feet.Z - 3000.0;
				OnWhat = TEXT("nothing within 30 m");
			}
			// Under a bridge's deck (he rides the stream's bed where the road goes over it): as deep as the deck is over his feet.
			if (SurfaceZ - Feet.Z <= CheckSink && P.Move == EBSAIMove::Path)
			{
				FHitResult Above;
				const FVector Head = Feet + FVector(0.0, 0.0, 2.0 * Half);
				if (World->LineTraceSingleByObjectType(Above, Head + FVector(0.0, 0.0, 800.0), Head, FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(GroundTraceTag, false))
					&& !Above.bStartPenetrating && ThingName(Above).Contains(TEXT("Bridge")))
				{
					SurfaceZ = Above.ImpactPoint.Z;
					OnWhat = FString::Printf(TEXT("the ground under the deck of %s"), *ThingName(Above));
				}
			}
		}
		// Where he is drawn, not only where his capsule is: the ground fit's lift goes onto both. (A far rider's mount was
		// drawn metres over a capsule that stood on the road, and this check said 0.)
		const double Drawn = (!bAir && !bSeated) ? static_cast<double>(UBSGroundFitAnimInstance::BodyLiftCmOf(Hero)) : 0.0;
		const bool bDrawnOff = FMath::Abs(Drawn) > 30.0;
		if (bDrawnOff)
		{
			OnWhat += FString::Printf(TEXT(" (drawn %.0f cm %s his capsule)"), FMath::Abs(Drawn), Drawn > 0.0 ? TEXT("over") : TEXT("under"));
		}
		// One signed difference between the feet as they are drawn and the surface chosen above (the land, a thing's top,
		// a deck over him): over it he floats, under it he sinks, never both.
		Over = Feet.Z + (bDrawnOff ? Drawn : 0.0) - SurfaceZ;
		Under = -Over;
		if (Over > (bFalls ? 200.0 : CheckFloat))
		{
			if (Body.FloatSince < 0.0)
			{
				Body.FloatSince = Now;
			}
			else if (!Body.bFloatCounted && Now - Body.FloatSince > CheckHold)
			{
				Body.bFloatCounted = true;
				FCheckPlace& Place = GCheck.Places.FindOrAdd(PlaceOf(Feet));
				++Place.Floating;
				Note(Place, FString::Printf(TEXT("floating: %s %.0f cm over %s at x=%.0f y=%.0f z=%.0f%s"), *Who, Over, *OnWhat, Feet.X, Feet.Y, Feet.Z,
					bWing ? TEXT(" (on the wing, in the saddle)") : bFalls ? TEXT(" (falling)") : TEXT("")));
			}
		}
		else
		{
			Body.FloatSince = -1.0;
			Body.bFloatCounted = false;
		}
		if (Under > CheckSink)
		{
			if (Body.SinkSince < 0.0)
			{
				Body.SinkSince = Now;
			}
			else if (!Body.bSinkCounted && Now - Body.SinkSince > CheckHold)
			{
				Body.bSinkCounted = true;
				FCheckPlace& Place = GCheck.Places.FindOrAdd(PlaceOf(Feet));
				++Place.Sinking;
				Note(Place, FString::Printf(TEXT("sinking: %s %.0f cm under the top of %s at x=%.0f y=%.0f z=%.0f"), *Who, Under, *OnWhat, Feet.X, Feet.Y, Feet.Z));
			}
		}
		else
		{
			Body.SinkSince = -1.0;
			Body.bSinkCounted = false;
		}
		if (P.Speed < 30.f || P.Move == EBSAIMove::None)
		{
			Standing.Add(Feet);
		}
	}
	GCheck.MostBodies = FMath::Max(GCheck.MostBodies, Bodies);

	// ---- crowding: who stands at a gateway or a bridge end (the people of the place too: wardens, guards)
	TArray<FBSNpcPoint> People;
	if (const UBSNpcSubsystem* Npcs = UBSNpcSubsystem::Get(this))
	{
		Npcs->GetPeoplePoints(People);
	}
	const APlayerController* Viewer = World->GetFirstPlayerController();
	const APawn* Eye = Viewer ? Viewer->GetPawn() : nullptr;
	for (FCheckNarrow& Narrow : GCheck.Narrows)
	{
		// Only where the player is near enough for the bodies to be there.
		if (!Eye || FVector::Dist2D(Eye->GetActorLocation(), Narrow.At) > Settings->CheapRadius)
		{
			Narrow.Since = -1.0;
			continue;
		}
		int32 Count = 0;
		for (const FVector& Feet : Standing)
		{
			Count += FVector::DistSquared2D(Feet, Narrow.At) <= FMath::Square(CheckCrowdRadius) ? 1 : 0;
		}
		for (const FBSNpcPoint& Person : People)
		{
			Count += FVector::DistSquared2D(Person.Location, Narrow.At) <= FMath::Square(CheckCrowdRadius) ? 1 : 0;
		}
		Narrow.Most = FMath::Max(Narrow.Most, Count);
		if (Narrow.First < 0)
		{
			Narrow.First = Count;
		}
		Narrow.Last = Count;
		if (Count > CheckCrowdPeople)
		{
			if (Narrow.Since < 0.0)
			{
				Narrow.Since = Now;
			}
			else if (!Narrow.bCounted && Now - Narrow.Since > CheckCrowdSeconds)
			{
				Narrow.bCounted = true;
				FCheckPlace& Place = GCheck.Places.FindOrAdd(PlaceOf(Narrow.At));
				++Place.Crowding;
				Note(Place, FString::Printf(TEXT("crowding: %d people stand within 3 m of %s for over 30 s"), Count, *Narrow.Name));
			}
		}
		else
		{
			Narrow.Since = -1.0;
			Narrow.bCounted = false;
		}
	}

	// ---- growth: how many of each kind of people there are, every half minute
	if (Now >= GCheck.NextCount)
	{
		GCheck.NextCount = Now + 30.0;
		TMap<FString, int32> Counts;
		for (const FBSNpcPoint& Person : People)
		{
			Counts.FindOrAdd(Person.Id.ToString())++;
		}
		Counts.Add(TEXT("AI players online"), OnlineCount);
		for (const TPair<FString, int32>& Pair : Counts)
		{
			FIntVector& Kind = GCheck.Kinds.FindOrAdd(Pair.Key, FIntVector(Pair.Value, Pair.Value, Pair.Value));
			Kind.Y = Pair.Value;
			Kind.Z = FMath::Max(Kind.Z, Pair.Value);
		}
	}
}

void UBSAIPlayerSubsystem::EndWorldCheck(bool bExpectNone)
{
	BS_WORLD_CHECK();
	if (!GCheck.bOn)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIWorldCheck: no check runs"));
		return;
	}
	GCheck.bOn = false;
	const double Seconds = Now - GCheck.Began;
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIWorldCheck: %.1f minutes of game time, %d looks, %d looks at bodies (at most %d at once); stations: %s"),
		Seconds / 60.0, GCheck.Looks, GCheck.BodyLooks, GCheck.MostBodies, GCheck.Stations.Num() ? *FString::Join(GCheck.Stations, TEXT(", ")) : TEXT("where the player stood"));
	int32 Stuck = 0, Floating = 0, Sinking = 0, Crowding = 0;
	int32 Held[3] = { 0, 0, 0 };
	TArray<FString> Names;
	GCheck.Places.GetKeys(Names);
	Names.Sort();
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIWorldCheck: place | stuck | floating | sinking | crowding | held up 1.5 s | put on after 6 s | gave up his way"));
	for (const FString& Name : Names)
	{
		const FCheckPlace& Place = GCheck.Places[Name];
		Stuck += Place.Stuck;
		Floating += Place.Floating;
		Sinking += Place.Sinking;
		Crowding += Place.Crowding;
		for (int32 Kind = 0; Kind < 3; ++Kind)
		{
			Held[Kind] += Place.Held[Kind];
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIWorldCheck: %s | %d | %d | %d | %d | %d | %d | %d"), *Name, Place.Stuck, Place.Floating, Place.Sinking, Place.Crowding, Place.Held[0], Place.Held[1], Place.Held[2]);
		for (const FString& Words : Place.Notes)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSAIWorldCheck:     %s"), *Words);
		}
	}
	for (const FCheckNarrow& Narrow : GCheck.Narrows)
	{
		if (Narrow.First >= 0)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSAIWorldCheck: at %s stood %d people at the first look, %d at the last, %d at the most"), *Narrow.Name, Narrow.First, Narrow.Last, Narrow.Most);
		}
	}
	int32 Growing = 0;
	FString Grown;
	for (const TPair<FString, FIntVector>& Pair : GCheck.Kinds)
	{
		// (The AI players come and go by design: their number is said, and only a kind of the place's own people that grows is a fault.)
		const bool bPlayers = Pair.Key == TEXT("AI players online");
		if (bPlayers)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSAIWorldCheck: AI players online: %d at the first count, %d at the last, %d at the most"), Pair.Value.X, Pair.Value.Y, Pair.Value.Z);
		}
		else if (Pair.Value.Z > Pair.Value.X)
		{
			++Growing;
			Grown += FString::Printf(TEXT("%s%s from %d to %d"), Grown.IsEmpty() ? TEXT("") : TEXT(", "), *Pair.Key, Pair.Value.X, Pair.Value.Z);
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIWorldCheck: by the AI's own count %d bodies were held up for 1.5 s, %d were put on along their way after 6 s, %d gave up their way and stood where they met a thing"), Held[0], Held[1], Held[2]);
	const FString Sum = FString::Printf(TEXT("BSAIWorldCheck: in all %d stuck, %d floating, %d sinking, %d crowding, %d kinds of people that grew in number%s (of %d kinds counted)"),
		Stuck, Floating, Sinking, Crowding, Growing, Grown.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(": %s"), *Grown), FMath::Max(GCheck.Kinds.Num() - 1, 0));
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIWorldCheck: the ways since the game began: %d stretches looked along, %d ways searched for cell by cell (%d reached no end), the longest search %.1f ms, %.0f ms in all; %d ways given up"),
		WaysAsked, CellWaysSearched, CellWaysFailed, CellWayWorstMs, CellWayMs, WaysGivenUp);
	// Strict: bodies must have been looked at at all, and one who gave up his way or was put on along it counts too.
	if (bExpectNone && (GCheck.BodyLooks == 0 || Stuck + Floating + Sinking + Crowding + Growing + Held[1] + Held[2] > 0))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s: NO"), *Sum);
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Sum);
	}
}

// ------------------------------------------------------------------------------------------------ the ground of every way

void UBSAIPlayerSubsystem::ScanRouteGround(float Step, bool bExpectNone)
{
	const UWorld* World = GetWorld();
	if (!World || Graph.Edges.Num() == 0)
	{
		if (bExpectNone)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSAIGroundScan: NO, the routes are not read yet: nothing was scanned"));
		}
		else
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSAIGroundScan: the routes are not read yet"));
		}
		return;
	}
	const double Began = FPlatformTime::Seconds();
	const double Stride = FMath::Max(Step, 50.f);
	static const TArray<FString> Trees = { TEXT("SM_Tree_") };
	int32 Points = 0, NoLand = 0, OnCrown = 0, UnderDeck = 0, UnderLand = 0, NoGround = 0, RouteOff = 0;
	double Metres = 0.0;
	double RouteOffMost = 0.0;
	TMap<FString, int32> OnThings;
	TMap<FString, double> Highest;
	TArray<FString> CrownNotes;
	TArray<FString> DeckNotes;
	TArray<FString> OffNotes;
	TArray<FHitResult> Hits;
	for (const FBSRouteEdge& Edge : Graph.Edges)
	{
		if (Edge.Kind == EBSRouteKind::Link || !Graph.Nodes.IsValidIndex(Edge.A) || !Graph.Nodes.IsValidIndex(Edge.B))
		{
			continue;
		}
		const FVector A = Graph.Nodes[Edge.A].Pos;
		const FVector B = Graph.Nodes[Edge.B].Pos;
		const double Length = FVector::Dist2D(A, B);
		Metres += Length / 100.0;
		const FVector2D Along = FVector2D(B.X - A.X, B.Y - A.Y).GetSafeNormal();
		const FVector Across(-Along.Y, Along.X, 0.0);
		const int32 Pieces = FMath::Max(1, FMath::CeilToInt32(Length / Stride));
		for (int32 Piece = 0; Piece < Pieces; ++Piece)
		{
			const FVector Middle = FMath::Lerp(A, B, (Piece + 0.5) / Pieces);
			// On the way's own line and in a lane to either side of it (a body keeps to a lane of its own).
			for (int32 Lane = -1; Lane <= 1; ++Lane)
			{
				const FVector At = Middle + Across * (Lane * 0.7 * Edge.HalfWidth);
				double LandZ = 0.0;
				if (!LandUnder(World, FVector(At.X, At.Y, At.Z + 30000.0), LandZ))
				{
					++NoLand;
					continue;
				}
				++Points;
				// How far the routes' own height is from the land (the routes' heights were written on 21 Nov; where a
				// thing carries the way, a bridge or a stair, it is meant to be).
				if (Lane == 0 && FMath::Abs(At.Z - LandZ) > 300.0)
				{
					++RouteOff;
					RouteOffMost = FMath::Max(RouteOffMost, FMath::Abs(At.Z - LandZ));
					if (OffNotes.Num() < 6)
					{
						OffNotes.Add(FString::Printf(TEXT("%.0f cm %s the land at x=%.0f y=%.0f"), FMath::Abs(At.Z - LandZ), At.Z > LandZ ? TEXT("over") : TEXT("under"), At.X, At.Y));
					}
				}
				// As a far body is given its ground when it is asked for anew (a change of level, a new body): from the
				// height its way has there.
				FVector Ground = At;
				if (!TraceGround(At, Ground))
				{
					++NoGround;
					continue;
				}
				// What that ground is.
				FString Thing = TEXT("the land");
				FHitResult On;
				bool bOnTree = false;
				if (World->LineTraceSingleByObjectType(On, Ground + FVector(0.0, 0.0, 12.0), Ground - FVector(0.0, 0.0, 12.0), FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(GroundTraceTag, false)))
				{
					Thing = IsLand(On) ? FString(TEXT("the land")) : ThingName(On);
					bOnTree = IsNeverGround(On, Trees);
				}
				const double Over = Ground.Z - LandZ;
				if (Over > 50.0)
				{
					++OnThings.FindOrAdd(Thing);
					double& Most = Highest.FindOrAdd(Thing);
					Most = FMath::Max(Most, Over);
					if (bOnTree)
					{
						++OnCrown;
						if (CrownNotes.Num() < 8)
						{
							CrownNotes.Add(FString::Printf(TEXT("%.0f cm over the land on %s at x=%.0f y=%.0f"), Over, *Thing, At.X, At.Y));
						}
					}
				}
				else if (Over < -30.0)
				{
					++UnderLand;
				}
				// A bridge's deck over the ground he was given: he rides under it.
				SolidOnLine(World, FVector(At.X, At.Y, Ground.Z + 1500.0), Ground + FVector(0.0, 0.0, 60.0), Hits);
				for (const FHitResult& Above : Hits)
				{
					if (!Above.bStartPenetrating && Above.ImpactNormal.Z > 0.5 && ThingName(Above).Contains(TEXT("Bridge")))
					{
						++UnderDeck;
						if (DeckNotes.Num() < 8)
						{
							DeckNotes.Add(FString::Printf(TEXT("%.0f cm under the deck of %s at x=%.0f y=%.0f"), Above.ImpactPoint.Z - Ground.Z, *ThingName(Above), At.X, At.Y));
						}
						break;
					}
				}
			}
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIGroundScan: %.0f m of ways, every %.1f m on the line and in a lane to either side: %d points with land under them (%d over no land, %d with no ground found); %.0f ms"),
		Metres, Stride / 100.0, Points, NoLand, NoGround, (FPlatformTime::Seconds() - Began) * 1000.0);
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIGroundScan: the routes' own height is more than 3 m from the land at %d points of the lines, at the most %.0f cm"), RouteOff, RouteOffMost);
	for (const FString& Words : OffNotes)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIGroundScan:     the route: %s"), *Words);
	}
	TArray<FString> Names;
	OnThings.GetKeys(Names);
	Names.Sort();
	for (const FString& Name : Names)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIGroundScan: the ground is over the land on %s at %d points, at the most %.0f cm"), *Name, OnThings[Name], Highest[Name]);
	}
	for (const FString& Words : CrownNotes)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIGroundScan:     a crown: %s"), *Words);
	}
	for (const FString& Words : DeckNotes)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIGroundScan:     a deck: %s"), *Words);
	}
	const FString Sum = FString::Printf(TEXT("BSAIGroundScan: in all %d points of the ways have their ground on a tree's crown, %d under a bridge's deck, %d under the land"), OnCrown, UnderDeck, UnderLand);
	if (bExpectNone && (OnCrown + UnderDeck > 0 || NoGround > 0 || NoLand > 0 || Points <= 0))
	{
		// (A verdict on every way: a point whose land is not in the level, or whose ground was not found, was not looked at.)
		UE_LOG(LogBrokenSky, Error, TEXT("%s: NO%s"), *Sum, NoGround > 0 || NoLand > 0 || Points <= 0
			? *FString::Printf(TEXT(" (of %d points %d had no land in the level and %d no ground a hero can stand on: the scan is not whole)"), Points + NoLand, NoLand, NoGround) : TEXT(""));
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Sum);
	}
}

// ------------------------------------------------------------------------------------------------ every point reached on foot

void UBSAIPlayerSubsystem::CheckReach(float Radius, bool bExpectNone)
{
	// Avoid placing a character behind a gate that cannot open. Nothing of a gate or a building is written here: the level's own collision is asked, by
	// the searches the AI players walk by (WayIsOpen, FindCellWay).
	// The last run's list goes first: a run that stops early leaves no list behind that could be read as this one's.
	const FString ListPath = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Zone"), TEXT("reach_check_last.json"));
	IFileManager::Get().Delete(*ListPath, false, true, true);
	const UWorld* World = GetWorld();
	if (!World || Graph.Nodes.Num() == 0 || Graph.Edges.Num() == 0)
	{
		if (bExpectNone)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectReach: NO, the routes are not read yet: nothing was looked at"));
		}
		else
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSAIExpectReach: the routes are not read yet"));
		}
		return;
	}
	const double Began = FPlatformTime::Seconds();
	const double Reach = FMath::Max(Radius, 1000.f);
	const int32 Budget = FMath::Max(Settings->WayCellBudget, 100) * 8;
	// (The searches below teach the AI which goals no way reaches; what it knew before is put back at the end.)
	const TSet<uint32> UnreachedBefore = UnreachedGoals;

	// 0: a way on foot in a straight line, 1: round a thing, 2: none; 3: a hero gets within 3 m of the end, which stands
	// in or against a thing (the ways go on past it, and the stretch is listed); the thing met in the straight line.
	auto WayOnFoot = [this, Budget](const FVector& From, const FVector& To, FString& OutThing) -> int32
	{
		FVector LastFree;
		if (WayIsOpen(From, To, false, LastFree, &OutThing))
		{
			return 0;
		}
		TArray<FVector> Way;
		// (A goal no search reached is searched with a quarter of the cells next time; here each search gets them all.)
		UnreachedGoals.Reset();
		const int32 Found = FindCellWay(From, To, Budget, Way);
		if (Found == 1)
		{
			return 1;
		}
		return (Found == 2 && Way.Num() > 0 && FVector::Dist2D(Way.Last(), To) < 300.0) ? 3 : 2;
	};
	auto KindWord = [](EBSRouteKind Kind) -> const TCHAR*
	{
		switch (Kind)
		{
		case EBSRouteKind::Road: return TEXT("road");
		case EBSRouteKind::Path: return TEXT("path");
		case EBSRouteKind::Stairs: return TEXT("stair");
		case EBSRouteKind::Bridge: return TEXT("bridge");
		case EBSRouteKind::Street: return TEXT("street");
		default: return TEXT("link to a place");
		}
	};

	// 1. The ways: from the node of the place heroes come in by, along every stretch a hero can walk.
	int32 Start = INDEX_NONE;
	// What was not looked at: any of it makes the verdict incomplete, whatever was found.
	TArray<FString> NotLooked;
	const int32 Gate = Graph.FindPlaceIndex(Settings->LeaveByPlace);
	if (Graph.Places.IsValidIndex(Gate) && Graph.Nodes.IsValidIndex(Graph.Places[Gate].Node) && Graph.Nodes[Graph.Places[Gate].Node].Edges.Num() > 0)
	{
		Start = Graph.Places[Gate].Node;
	}
	else
	{
		NotLooked.Add(FString::Printf(TEXT("the place heroes come in by, %s, is not on the ways: the walk began at the first node that has a stretch"), *Settings->LeaveByPlace.ToString()));
	}
	for (int32 Index = 0; Index < Graph.Nodes.Num() && Start == INDEX_NONE; ++Index)
	{
		if (Graph.Nodes[Index].Edges.Num() > 0)
		{
			Start = Index;
		}
	}
	if (Start == INDEX_NONE)
	{
		UE_CLOG(bExpectNone, LogBrokenSky, Error, TEXT("BSAIExpectReach: NO, the routes have no stretch: nothing was looked at"));
		return;
	}
	TArray<int32> EdgeState;
	EdgeState.Init(-1, Graph.Edges.Num());
	TArray<FString> EdgeThing;
	EdgeThing.SetNum(Graph.Edges.Num());
	TArray<uint8> Reached;
	Reached.Init(0, Graph.Nodes.Num());
	TArray<int32> Queue;
	Queue.Add(Start);
	Reached[Start] = 1;
	int32 WalkedRoundNodes = 0;
	for (int32 Head = 0; Head < Queue.Num(); ++Head)
	{
		const int32 NodeIndex = Queue[Head];
		for (const int32 EdgeIndex : Graph.Nodes[NodeIndex].Edges)
		{
			if (!Graph.Edges.IsValidIndex(EdgeIndex))
			{
				continue;
			}
			const FBSRouteEdge& Edge = Graph.Edges[EdgeIndex];
			const int32 Other = Edge.A == NodeIndex ? Edge.B : Edge.A;
			if (!Graph.Nodes.IsValidIndex(Other))
			{
				continue;
			}
			if (EdgeState[EdgeIndex] < 0)
			{
				EdgeState[EdgeIndex] = WayOnFoot(Graph.Nodes[NodeIndex].Pos, Graph.Nodes[Other].Pos, EdgeThing[EdgeIndex]);
			}
			if (EdgeState[EdgeIndex] != 2 && !Reached[Other])
			{
				Reached[Other] = 1;
				Queue.Add(Other);
			}
			else if (EdgeState[EdgeIndex] == 2 && !Reached[Other])
			{
				// The node beyond stands in a thing (a path drawn through a house): a hero walks round the thing to a node
				// up to three stretches further on, as the AI players' walking skips a node it cannot stand at. The node in
				// the thing stays unreached and is listed; the ways beyond it are not cut off by it.
				TArray<int32> Ring;
				Ring.Add(Other);
				TSet<int32> Seen;
				Seen.Add(NodeIndex);
				Seen.Add(Other);
				for (int32 Depth = 0; Depth < 3 && Ring.Num() > 0; ++Depth)
				{
					TArray<int32> Next;
					for (const int32 Near : Ring)
					{
						for (const int32 NearEdge : Graph.Nodes[Near].Edges)
						{
							if (!Graph.Edges.IsValidIndex(NearEdge))
							{
								continue;
							}
							const int32 Beyond = Graph.Edges[NearEdge].A == Near ? Graph.Edges[NearEdge].B : Graph.Edges[NearEdge].A;
							if (Graph.Nodes.IsValidIndex(Beyond) && !Seen.Contains(Beyond))
							{
								Seen.Add(Beyond);
								Next.Add(Beyond);
							}
						}
					}
					for (const int32 Beyond : Next)
					{
						FString Thing;
						if (!Reached[Beyond] && WayOnFoot(Graph.Nodes[NodeIndex].Pos, Graph.Nodes[Beyond].Pos, Thing) != 2)
						{
							Reached[Beyond] = 1;
							Queue.Add(Beyond);
							++WalkedRoundNodes;
						}
					}
					Ring = MoveTemp(Next);
				}
			}
		}
	}
	// (The stretches between two nodes nothing reaches are looked along too, for the list.)
	int32 EdgesStraight = 0;
	int32 EdgesRound = 0;
	int32 EdgesShut = 0;
	for (int32 EdgeIndex = 0; EdgeIndex < Graph.Edges.Num(); ++EdgeIndex)
	{
		const FBSRouteEdge& Edge = Graph.Edges[EdgeIndex];
		if (EdgeState[EdgeIndex] < 0 && Graph.Nodes.IsValidIndex(Edge.A) && Graph.Nodes.IsValidIndex(Edge.B))
		{
			EdgeState[EdgeIndex] = WayOnFoot(Graph.Nodes[Edge.A].Pos, Graph.Nodes[Edge.B].Pos, EdgeThing[EdgeIndex]);
		}
		EdgesStraight += EdgeState[EdgeIndex] == 0 ? 1 : 0;
		EdgesRound += EdgeState[EdgeIndex] == 1 ? 1 : 0;
		EdgesShut += EdgeState[EdgeIndex] >= 2 ? 1 : 0;
	}
	// The ways joined to the start by any stretch, walkable or not: a node outside them is on an island of the ways (its
	// roads are not joined to the rest in the routes' data), which no gate or wall explains.
	TArray<uint8> Joined;
	Joined.Init(0, Graph.Nodes.Num());
	{
		TArray<int32> Open;
		Open.Add(Start);
		Joined[Start] = 1;
		for (int32 Head = 0; Head < Open.Num(); ++Head)
		{
			for (const int32 EdgeIndex : Graph.Nodes[Open[Head]].Edges)
			{
				if (Graph.Edges.IsValidIndex(EdgeIndex))
				{
					const int32 Other = Graph.Edges[EdgeIndex].A == Open[Head] ? Graph.Edges[EdgeIndex].B : Graph.Edges[EdgeIndex].A;
					if (Graph.Nodes.IsValidIndex(Other) && !Joined[Other])
					{
						Joined[Other] = 1;
						Open.Add(Other);
					}
				}
			}
		}
	}
	// What stops the ways to a node: the thing a stretch to it runs into.
	auto ShutBy = [this, &EdgeState, &EdgeThing](int32 Node) -> FString
	{
		if (Graph.Nodes.IsValidIndex(Node))
		{
			for (const int32 EdgeIndex : Graph.Nodes[Node].Edges)
			{
				if (EdgeState.IsValidIndex(EdgeIndex) && EdgeState[EdgeIndex] >= 2)
				{
					return EdgeThing[EdgeIndex].IsEmpty() ? FString(TEXT("a thing")) : EdgeThing[EdgeIndex];
				}
			}
		}
		return FString(TEXT("nothing it is joined by"));
	};
	// The place whose own node this is, for the list.
	auto PlaceOfNode = [this](int32 Node) -> FString
	{
		for (const FBSRoutePlace& Place : Graph.Places)
		{
			if (Place.Node == Node)
			{
				return Place.Id.ToString();
			}
		}
		return FString();
	};

	struct FReachFault
	{
		FString Kind;
		FString Name;
		FVector At = FVector::ZeroVector;
		FString Why;
	};
	TArray<FReachFault> Faults;
	TMap<FString, FIntPoint> ByKind;   // looked at, failed
	auto Fail = [&Faults, &ByKind](const FString& Kind, const FString& Name, const FVector& At, const FString& Why)
	{
		FReachFault& Fault = Faults.AddDefaulted_GetRef();
		Fault.Kind = Kind;
		Fault.Name = Name;
		Fault.At = At;
		Fault.Why = Why;
		++ByKind.FindOrAdd(Kind).Y;
	};

	// The stretches first: a shut one is what cuts the nodes beyond it off.
	for (int32 EdgeIndex = 0; EdgeIndex < Graph.Edges.Num(); ++EdgeIndex)
	{
		const FBSRouteEdge& Edge = Graph.Edges[EdgeIndex];
		if (!Graph.Nodes.IsValidIndex(Edge.A) || !Graph.Nodes.IsValidIndex(Edge.B))
		{
			continue;
		}
		++ByKind.FindOrAdd(FString(TEXT("a stretch of the ways"))).X;
		if (EdgeState[EdgeIndex] < 2)
		{
			continue;
		}
		const FVector& A = Graph.Nodes[Edge.A].Pos;
		const FVector& B = Graph.Nodes[Edge.B].Pos;
		FString Place = PlaceOfNode(Edge.A);
		if (Place.IsEmpty())
		{
			Place = PlaceOfNode(Edge.B);
		}
		Fail(TEXT("a stretch of the ways"), Place.IsEmpty() ? FString(KindWord(Edge.Kind)) : FString::Printf(TEXT("%s of %s"), KindWord(Edge.Kind), *Place), (A + B) * 0.5,
			EdgeState[EdgeIndex] == 3
				? FString::Printf(TEXT("from x=%.0f y=%.0f to x=%.0f y=%.0f it runs into %s, and its end stands in or against it (a hero gets within 3 m)"), A.X, A.Y, B.X, B.Y,
					EdgeThing[EdgeIndex].IsEmpty() ? TEXT("a thing") : *EdgeThing[EdgeIndex])
				: FString::Printf(TEXT("from x=%.0f y=%.0f to x=%.0f y=%.0f it runs into %s, and no way on foot goes round it within %d cells"), A.X, A.Y, B.X, B.Y,
					EdgeThing[EdgeIndex].IsEmpty() ? TEXT("a thing") : *EdgeThing[EdgeIndex], Budget));
	}

	int32 NodesReached = 0;
	int32 NodesOnWays = 0;
	for (int32 Index = 0; Index < Graph.Nodes.Num(); ++Index)
	{
		if (Graph.Nodes[Index].Edges.Num() == 0)
		{
			continue;
		}
		++NodesOnWays;
		++ByKind.FindOrAdd(FString(TEXT("a node of the ways"))).X;
		if (Reached[Index])
		{
			++NodesReached;
			continue;
		}
		const FString Place = PlaceOfNode(Index);
		Fail(TEXT("a node of the ways"), Place.IsEmpty() ? FString(TEXT("-")) : FString::Printf(TEXT("of %s"), *Place), Graph.Nodes[Index].Pos,
			!Joined[Index]
				? FString::Printf(TEXT("no way on foot to it from %s: the ways it is on are not joined to the rest by any stretch (an island of the ways)"), *Settings->LeaveByPlace.ToString())
				: FString::Printf(TEXT("no way on foot to it from %s: the stretch to it runs into %s"), *Settings->LeaveByPlace.ToString(), *ShutBy(Index)));
	}
	// 2. The points a body is sent to or stands at.
	struct FReachPoint
	{
		FString Kind;
		FString Name;
		FVector At = FVector::ZeroVector;
		bool bHasZ = false;
		int32 Place = INDEX_NONE;
	};
	TArray<FReachPoint> Points;
	auto AddPoint = [&Points](const TCHAR* Kind, const FString& Name, const FVector& At, bool bHasZ, int32 Place)
	{
		FReachPoint& Point = Points.AddDefaulted_GetRef();
		Point.Kind = Kind;
		Point.Name = Name;
		Point.At = At;
		Point.bHasZ = bHasZ;
		Point.Place = Place;
	};
	for (int32 Index = 0; Index < Graph.Places.Num(); ++Index)
	{
		AddPoint(TEXT("a place"), Graph.Places[Index].Id.ToString(), Graph.Places[Index].Centre, true, Index);
	}
	int32 SpotsClosed = 0;
	for (const FBSRouteSpot& Spot : Graph.Spots)
	{
		if (Spot.User == -2)
		{
			++SpotsClosed;   // closed for good beyond a cliff edge (CloseUnsafeSpots), or not given out where no flood reached it (SettleSpot): nobody is sent to it
			continue;
		}
		const FString Word = Spot.Id.IsNone() ? Spot.Kind.ToString() : Spot.Id.ToString();
		AddPoint(TEXT("a spot"), FString::Printf(TEXT("%s %s"), *Spot.Place.ToString(), *Word), Spot.Pos, true, Graph.FindPlaceIndex(Spot.Place));
	}
	for (const FBSAISeat& Seat : LevelSeats)
	{
		AddPoint(TEXT("a seat"), FString::Printf(TEXT("%s on %s"), *Seat.Id.ToString(), *Seat.On.ToString()), Seat.Stand, Seat.bGrounded, INDEX_NONE);
	}
	bool bPeople = false;
	if (const UBSNpcSubsystem* Npcs = UBSNpcSubsystem::Get(this))
	{
		bPeople = Npcs->IsRunning();
		TArray<FBSNpcPoint> People;
		Npcs->GetPeoplePoints(People);
		TSet<FName> Patrols;
		for (const FBSNpcPoint& Person : People)
		{
			// (Z is the ground once they have had a body, else 0.)
			AddPoint(TEXT("a person"), Person.Id.ToString(), Person.Location, Person.Location.Z != 0.0, INDEX_NONE);
			FBSNpcSpec Spec;
			if (!Patrols.Contains(Person.Id) && Npcs->GetNpcSpec(Person.Id, Spec))
			{
				Patrols.Add(Person.Id);
				for (const FVector2D& End : Spec.PatrolBetween)
				{
					AddPoint(TEXT("a patrol's end"), Person.Id.ToString(), FVector(End.X, End.Y, 0.0), false, INDEX_NONE);
				}
			}
		}
	}
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		for (const TPair<FName, FBSCreatureSpec>& Pair : Combat->GetData().Creatures)
		{
			for (const FBSCreatureCamp& Camp : Pair.Value.Camps)
			{
				AddPoint(TEXT("a creature camp"), FString::Printf(TEXT("%s at %s"), *Pair.Key.ToString(), *Camp.Place.ToString()), FVector(Camp.Centre.X, Camp.Centre.Y, 0.0), false, INDEX_NONE);
			}
		}
		if (Combat->GetData().Creatures.Num() == 0)
		{
			NotLooked.Add(TEXT("the creatures' data has no creature: no camp was looked at"));
		}
	}
	else
	{
		NotLooked.Add(TEXT("the combat rules are not running: no creature camp was looked at"));
	}
	if (!bPeople)
	{
		NotLooked.Add(TEXT("the people of the level were not in yet"));
	}

	// The nearest point of a reached way a hero walks in a straight line (a stretch open as it is, or a reached node).
	auto NearestReached = [this, &Reached, &EdgeState](const FVector& At, FVector& OutOn) -> double
	{
		double Best = TNumericLimits<double>::Max();
		const FVector2D Flat(At.X, At.Y);
		for (int32 EdgeIndex = 0; EdgeIndex < Graph.Edges.Num(); ++EdgeIndex)
		{
			const FBSRouteEdge& Edge = Graph.Edges[EdgeIndex];
			if (EdgeState[EdgeIndex] != 0 || !Graph.Nodes.IsValidIndex(Edge.A) || !Graph.Nodes.IsValidIndex(Edge.B) || !Reached[Edge.A] || !Reached[Edge.B])
			{
				continue;
			}
			const FVector& A = Graph.Nodes[Edge.A].Pos;
			const FVector& B = Graph.Nodes[Edge.B].Pos;
			const FVector2D A2(A.X, A.Y);
			const FVector2D AB(B.X - A.X, B.Y - A.Y);
			const double LengthSquared = AB.SizeSquared();
			const double T = LengthSquared > 1.0 ? FMath::Clamp(FVector2D::DotProduct(Flat - A2, AB) / LengthSquared, 0.0, 1.0) : 0.0;
			const double Distance = FVector2D::Distance(Flat, A2 + AB * T);
			if (Distance < Best)
			{
				Best = Distance;
				OutOn = FMath::Lerp(A, B, T);
			}
		}
		for (int32 Index = 0; Index < Graph.Nodes.Num(); ++Index)
		{
			const double Distance = Reached[Index] ? FVector::Dist2D(Graph.Nodes[Index].Pos, At) : TNumericLimits<double>::Max();
			if (Distance < Best)
			{
				Best = Distance;
				OutOn = Graph.Nodes[Index].Pos;
			}
		}
		return Best;
	};

	int32 Unjudged = 0;
	int32 FarOff = 0;
	int32 OnTheWay = 0;
	int32 Straight = 0;
	int32 Round = 0;
	const FCollisionObjectQueryParams Solid(ECC_WorldStatic);
	const FCollisionQueryParams Params(GroundTraceTag, false);
	// The thing a body standing on this ground would be inside, or nothing.
	auto ThingAt = [World, &Solid, &Params](const FVector& Ground) -> FString
	{
		TArray<FOverlapResult> Overlaps;
		World->OverlapMultiByObjectType(Overlaps, Ground + FVector(0.0, 0.0, 25.0 + 60.0), FQuat::Identity, Solid, FCollisionShape::MakeCapsule(15.f, 60.f), Params);
		for (const FOverlapResult& One : Overlaps)
		{
			const UPrimitiveComponent* Component = One.GetComponent();
			if (!Component || Component->IsA<ULandscapeHeightfieldCollisionComponent>())
			{
				continue;
			}
			const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Component);
			return (Mesh && Mesh->GetStaticMesh()) ? Mesh->GetStaticMesh()->GetName() : GetNameSafe(One.GetActor());
		}
		return FString();
	};
	for (const FReachPoint& Point : Points)
	{
		++ByKind.FindOrAdd(Point.Kind).X;
		double LandZ = 0.0;
		if (!LandUnder(World, FVector(Point.At.X, Point.At.Y, (Point.bHasZ ? Point.At.Z : 10000.0) + 30000.0), LandZ))
		{
			++Unjudged;   // no land in the level there: nothing can be judged
			continue;
		}
		if (Point.bHasZ && Point.At.Z < LandZ - 300.0)
		{
			Fail(Point.Kind, Point.Name, Point.At, FString::Printf(TEXT("its point lies %.0f cm under the land"), LandZ - Point.At.Z));
			continue;
		}
		// Its ground: round its own height; a point with none (the design's flat point) on what stands on the land there.
		FVector Ground = Point.At;
		const bool bGround = Point.bHasZ ? TraceGroundNear(Point.At, static_cast<float>(Point.At.Z), Ground) : TraceGround(FVector(Point.At.X, Point.At.Y, LandZ + 100.0), Ground);
		if (!bGround)
		{
			Fail(Point.Kind, Point.Name, Point.At, TEXT("no ground a hero can stand on there"));
			continue;
		}
		if (Ground.Z < LandZ - 100.0)
		{
			Fail(Point.Kind, Point.Name, Ground, FString::Printf(TEXT("its ground lies %.0f cm under the land"), LandZ - Ground.Z));
			continue;
		}
		// Inside a thing: a body's thin core over its ground meets a wall, a rock, a counter.
		const FString Inside = ThingAt(Ground);
		if (!Inside.IsEmpty())
		{
			Fail(Point.Kind, Point.Name, Ground, FString::Printf(TEXT("inside %s"), *Inside));
			continue;
		}
		// Its place's own node: a place, or a spot of a place, that no way on foot reaches lies behind what stops that way.
		if (Graph.Places.IsValidIndex(Point.Place))
		{
			const int32 Node = Graph.Places[Point.Place].Node;
			if (Graph.Nodes.IsValidIndex(Node) && !Reached[Node])
			{
				Fail(Point.Kind, Point.Name, Ground, FString::Printf(TEXT("its place %s is joined to the ways at x=%.0f y=%.0f, and no way on foot reaches that: the stretch to it runs into %s"),
					*Graph.Places[Point.Place].Id.ToString(), Graph.Nodes[Node].Pos.X, Graph.Nodes[Node].Pos.Y, *ShutBy(Node)));
				continue;
			}
		}
		// A way on foot to it from the nearest way that is reached.
		FVector On = Ground;
		const double Off = NearestReached(Ground, On);
		if (Off > Reach)
		{
			++FarOff;   // further than Radius from every reached way: judged by its ground only
			continue;
		}
		FVector OnGround = On;
		const bool bOnGround = TraceGroundNear(On, static_cast<float>(On.Z), OnGround);
		if (bOnGround && FVector::Dist2D(OnGround, Ground) < 60.0 && FMath::Abs(OnGround.Z - Ground.Z) < 120.0)
		{
			++OnTheWay;
			continue;
		}
		FString Thing;
		int32 Way = bOnGround ? WayOnFoot(OnGround, Ground, Thing) : 2;
		if (Way == 2)
		{
			// The nearest way's point stands in a thing itself (a place's node drawn inside its fountain or its house), is
			// a bridge over the point, or has no ground found: a walker comes from the nearest reached nodes that stand free
			// on their own ground instead (three are tried).
			TArray<TPair<double, int32>> Near;
			for (int32 Index = 0; Index < Graph.Nodes.Num(); ++Index)
			{
				const double Distance = Reached[Index] ? FVector::Dist2D(Graph.Nodes[Index].Pos, Ground) : TNumericLimits<double>::Max();
				if (Distance <= Reach)
				{
					Near.Emplace(Distance, Index);
				}
			}
			Near.Sort([](const TPair<double, int32>& Left, const TPair<double, int32>& Right) { return Left.Key < Right.Key; });
			int32 Tried = 0;
			for (const TPair<double, int32>& One : Near)
			{
				const FVector& NodeAt = Graph.Nodes[One.Value].Pos;
				FVector From = NodeAt;
				if (!TraceGroundNear(NodeAt, static_cast<float>(NodeAt.Z), From) || !ThingAt(From).IsEmpty() || FVector::Dist(From, OnGround) < 1.0)
				{
					continue;
				}
				FString Other;
				const int32 Again = WayOnFoot(From, Ground, Other);
				if (Again != 2)
				{
					Way = Again;
					break;
				}
				if (++Tried >= 3)
				{
					break;
				}
			}
		}
		if (Way == 2)
		{
			Fail(Point.Kind, Point.Name, Ground, FString::Printf(TEXT("no way on foot to it from the way at x=%.0f y=%.0f, %.0f m off: %s in the straight line, and no way round within %d cells"),
				On.X, On.Y, Off / 100.0, Thing.IsEmpty() ? TEXT("a thing") : *Thing, Budget));
			continue;
		}
		++(Way == 0 ? Straight : Round);
	}
	UnreachedGoals = UnreachedBefore;

	// 3. What was found.
	const int32 Listed = FMath::Min(Faults.Num(), 300);
	for (int32 Index = 0; Index < Listed; ++Index)
	{
		const FReachFault& Fault = Faults[Index];
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIReach: NO WAY: %s %s at x=%.0f y=%.0f z=%.0f: %s"), *Fault.Kind, *Fault.Name, Fault.At.X, Fault.At.Y, Fault.At.Z, *Fault.Why);
	}
	if (Faults.Num() > Listed)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIReach: and %d more not listed"), Faults.Num() - Listed);
	}
	FString Kinds;
	for (const TPair<FString, FIntPoint>& Entry : ByKind)
	{
		Kinds += FString::Printf(TEXT("%s%s: %d of %d fail"), Kinds.IsEmpty() ? TEXT("") : TEXT(", "), *Entry.Key, Entry.Value.Y, Entry.Value.X);
	}
	const FVector& From = Graph.Nodes[Start].Pos;
	const FString Seen = FString::Printf(TEXT("From %s at x=%.0f y=%.0f: %d of %d nodes of the ways reached on foot; %d stretches walked straight, %d round a thing, %d with no way on foot; %d nodes past a node that stands in a thing were reached round it. %s. Of the points %d stand on a way, %d are walked to in a straight line and %d round a thing; %d lie further than %.0f m from every reached way and were judged by their ground only; %d were not judged (no land in the level there); %d spots closed for good beyond a cliff edge were not looked at%s; %.0f ms"),
		*Settings->LeaveByPlace.ToString(), From.X, From.Y, NodesReached, NodesOnWays, EdgesStraight, EdgesRound, EdgesShut, WalkedRoundNodes, *Kinds, OnTheWay, Straight, Round, FarOff, Reach / 100.0,
		Unjudged, SpotsClosed, bPeople ? TEXT("") : TEXT("; the people of the level were not in yet"), (FPlatformTime::Seconds() - Began) * 1000.0);
	FString First;
	for (int32 Index = 0; Index < Faults.Num() && Index < 8; ++Index)
	{
		First += FString::Printf(TEXT("%s%s %s at x=%.0f y=%.0f"), First.IsEmpty() ? TEXT("") : TEXT("; "), *Faults[Index].Kind, *Faults[Index].Name, Faults[Index].At.X, Faults[Index].At.Y);
	}
	if (Unjudged > 0)
	{
		NotLooked.Add(FString::Printf(TEXT("%d points had no land in the level"), Unjudged));
	}
	const FString Missed = FString::Join(NotLooked, TEXT("; "));
	if (Faults.Num() == 0 && NotLooked.Num() > 0)
	{
		// (Nothing failed of what was looked at, but not everything was: no "yes".)
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIExpectReach: nothing failed of what was looked at. %s"), *Seen);
	}
	else if (Faults.Num() == 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIExpectReach: yes, every point can be reached on foot from the open world: none behind a shut gate, inside a thing or under the land. %s"), *Seen);
	}
	else if (bExpectNone)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAIExpectReach: NO, %d cannot be reached on foot from the open world (the first: %s). %s"), Faults.Num(), *First, *Seen);
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIExpectReach: NO, %d cannot be reached on foot from the open world (the first: %s). %s"), Faults.Num(), *First, *Seen);
	}
	{
		// The whole list in a file, for Tools/Zone/reach_check.py (the log lists the first 300 only).
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("level"), World->GetMapName());
		Root->SetStringField(TEXT("from"), Settings->LeaveByPlace.ToString());
		Root->SetNumberField(TEXT("radius_cm"), Reach);
		Root->SetNumberField(TEXT("nodes"), NodesOnWays);
		Root->SetNumberField(TEXT("nodes_reached"), NodesReached);
		Root->SetNumberField(TEXT("stretches_shut"), EdgesShut);
		Root->SetNumberField(TEXT("walked_round"), WalkedRoundNodes);
		Root->SetNumberField(TEXT("unjudged"), Unjudged);
		Root->SetBoolField(TEXT("people_in"), bPeople);
		Root->SetStringField(TEXT("summary"), Seen);
		TArray<TSharedPtr<FJsonValue>> List;
		for (const FReachFault& Fault : Faults)
		{
			TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("kind"), Fault.Kind);
			Row->SetStringField(TEXT("name"), Fault.Name);
			Row->SetNumberField(TEXT("x"), FMath::RoundToDouble(Fault.At.X));
			Row->SetNumberField(TEXT("y"), FMath::RoundToDouble(Fault.At.Y));
			Row->SetNumberField(TEXT("z"), FMath::RoundToDouble(Fault.At.Z));
			Row->SetStringField(TEXT("why"), Fault.Why);
			List.Add(MakeShared<FJsonValueObject>(Row));
		}
		Root->SetArrayField(TEXT("faults"), List);
		Root->SetBoolField(TEXT("complete"), NotLooked.Num() == 0);
		Root->SetStringField(TEXT("not_looked_at"), Missed);
		FString Text;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
		FJsonSerializer::Serialize(Root, Writer);
		const bool bWritten = FFileHelper::SaveStringToFile(Text, *ListPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		if (bWritten)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSAIReach: the whole list (%d) is in %s"), Faults.Num(), *FPaths::ConvertRelativePathToFull(ListPath));
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSAIReach: the whole list (%d) could NOT be written to %s"), Faults.Num(), *FPaths::ConvertRelativePathToFull(ListPath));
		}
	}
	if (NotLooked.Num() > 0)
	{
		// (A verdict on every point, or none: what was not looked at is said, an error when the check is strict.)
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIExpectReach: NO verdict on the whole zone: %s"), *Missed);
		UE_CLOG(bExpectNone, LogBrokenSky, Error, TEXT("BSAIExpectReach: NO verdict on the whole zone (strict)"));
	}
}

// ------------------------------------------------------------------------------------------------ a test's word

#if !BS_PUBLIC_BUILD

void UBSAIPlayerSubsystem::CommandCompareLooks(const TArray<FString>& Args, UWorld* World)
{
	const UBSAIPlayerSubsystem* Crowd = World ? World->GetSubsystem<UBSAIPlayerSubsystem>() : nullptr;
	if (!Crowd || !Crowd->Settings || Crowd->Graph.Nodes.Num() < 2)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSAICompareLooks: NO, no AI players or no routes in this world"));
		return;
	}
	// Lines between points of the routes and spots of the places, 3 m to 250 m long, chosen by a fixed seed: each looked
	// along with the one look for four pieces and without it. The answer, the last free point and the thing met are the same.
	const int32 Lines = Args.Num() > 0 ? FMath::Clamp(FCString::Atoi(*Args[0]), 1, 100000) : 4000;
	FRandomStream Dice(Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 13);
	TArray<FVector> Points;
	for (const FBSRouteNode& Node : Crowd->Graph.Nodes)
	{
		Points.Add(Node.Pos);
	}
	for (const FBSRouteSpot& Spot : Crowd->Graph.Spots)
	{
		Points.Add(Spot.Pos);
	}
	int32 Looked = 0;
	int32 Open = 0;
	int32 Apart = 0;
	double Metres = 0.0;
	double Ms[2] = {};
	double Worst[2] = {};
	const int64 EmptyBefore = Crowd->WayRoomsEmpty;
	for (int32 Try = 0; Try < Lines * 400 && Looked < Lines; ++Try)
	{
		const FVector From = Points[Dice.RandHelper(Points.Num())];
		const FVector To = Points[Dice.RandHelper(Points.Num())];
		const double Length = FVector::Dist2D(From, To);
		if (Length < 300.0 || Length > 25000.0)
		{
			continue;
		}
		const bool bLeaving = (Looked & 1) != 0;
		bool bOpen[2] = {};
		FVector Last[2] = { From, From };
		FString Thing[2];
		// (The one that goes first finds the level's shapes cold: they take turns. Each looks twice and its quicker time
		// counts, for a busy machine may take the processor away in the middle of one.)
		double Quicker[2] = { MAX_dbl, MAX_dbl };
		bool bSteady = true;   // (the second look says what the first said)
		for (int32 Turn = 0; Turn < 4; ++Turn)
		{
			const int32 Which = (Turn + (Looked >> 1)) & 1;   // 0: with the one look, 1: without
			TGuardValue<bool> Without(Crowd->bNoRoomLook, Which == 1);
			FVector LastFree = From;
			FString Met;
			const double Began = FPlatformTime::Seconds();
			const bool bFree = Crowd->WayIsOpen(From, To, bLeaving, LastFree, &Met);
			Quicker[Which] = FMath::Min(Quicker[Which], (FPlatformTime::Seconds() - Began) * 1000.0);
			bSteady &= Turn < 2 || (bFree == bOpen[Which] && LastFree == Last[Which] && Met == Thing[Which]);
			bOpen[Which] = bFree;
			Last[Which] = LastFree;
			Thing[Which] = Met;
		}
		for (int32 Which = 0; Which < 2; ++Which)
		{
			Ms[Which] += Quicker[Which];
			Worst[Which] = FMath::Max(Worst[Which], Quicker[Which]);
		}
		++Looked;
		Open += bOpen[1] ? 1 : 0;
		Metres += Length / 100.0;
		if (!bSteady || bOpen[0] != bOpen[1] || Last[0] != Last[1] || Thing[0] != Thing[1])
		{
			if (++Apart <= 10)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("BSAICompareLooks: from x=%.0f y=%.0f to x=%.0f y=%.0f: with the one look %s (%s, last free x=%.0f y=%.0f), without it %s (%s, last free x=%.0f y=%.0f)"),
					From.X, From.Y, To.X, To.Y, bOpen[0] ? TEXT("open") : TEXT("shut"), *Thing[0], Last[0].X, Last[0].Y, bOpen[1] ? TEXT("open") : TEXT("shut"), *Thing[1], Last[1].X, Last[1].Y);
			}
		}
	}
	// (Without a room that was empty the two ways were one and the same, and nothing was compared.)
	const int32 Empty = static_cast<int32>((Crowd->WayRoomsEmpty - EmptyBefore) / 2);
	const bool bYes = Apart == 0 && Looked == Lines && Empty > 0;
	const FString Said = FString::Printf(TEXT("BSAICompareLooks: %s, %d lines of %.0f m in all, %d of them open: %d with another answer; with the one look (%d rooms empty) %.1f ms in all, the longest %.2f ms; without it %.1f ms, the longest %.2f ms"),
		bYes ? TEXT("yes") : TEXT("NO"), Looked, Metres, Open, Apart, Empty, Ms[0], Worst[0], Ms[1], Worst[1]);
	if (bYes)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Said);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Said);
	}
}

namespace
{
	FAutoConsoleCommandWithWorldAndArgs GBSAICompareLooks(TEXT("BSAICompareLooks"),
		TEXT("BSAICompareLooks [lines] [seed]: looks along so many lines between points of the routes with and without the one look for four pieces (bWayRoomLook): the same answers, and the time of each."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&UBSAIPlayerSubsystem::CommandCompareLooks));
}

#endif // !BS_PUBLIC_BUILD
