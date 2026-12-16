// The hero's hands at work in the world (AN, lane light, 14 Dec 2026). See BSHandWork.h. The rows are read in
// BSHandWorkData.cpp, the network's part is at the end.

#include "BSHandWork.h"
#include "Net/BSOdycerIsolation.h"
#include "BrokenSky.h"
#include "BSActionAnimator.h"
#include "BSCombatComponent.h"
#include "BSCombatData.h"
#include "BSCombatSubsystem.h"
#include "BSCombatTypes.h"
#include "BSGlideComponent.h"
#include "BSHandWorkCheats.h"
#include "BSHeroPawn.h"
#include "BSKeyMap.h"
#include "BSMountComponent.h"
#include "BSNet.h"
#include "BSNetRequests.h"
#include "BSSwimComponent.h"
#include "AnimationRuntime.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"

bool UBSHandWorkSubsystem::bNoReach = false;

namespace BSHandWorkLocal
{
	const FName HandsKind(TEXT("hands.work"));

	/** He need not move while the grip is this much farther or nearer than the clip has it (at a body of the clips' own size). */
	constexpr double MayReachOut = 14.0;
	constexpr double MayReachIn = 18.0;
	/** The arms, the back and the hips bring the hands this much farther than the clip has them; what is farther yet (a
	 *  fence stood in the way of his step) they go towards, and no farther than MayReachOut. */
	constexpr double ReachMost = 40.0;
	/** Put somewhere else in the world, this far, his hands let go. */
	constexpr double PutAway = 150.0;
	/** The step up to a thing: no longer than this, and over when he has stood still this long against something. */
	constexpr double StepMost = 0.9;
	constexpr double StallMost = 0.12;
	/** A key held as he pressed F may come up this much later, and the clip begins then; held on, he runs past it as ever. */
	constexpr double WaitMost = 0.2;
	/** The ground under his step may not fall away or rise more than this. */
	constexpr double StepDrop = 60.0;
	constexpr float BlendIn = 0.1f;
	constexpr float BlendOut = 0.18f;
	constexpr float CutBlend = 0.12f;
	/** The server: a hand is never farther than this from his middle (the slack of the line is in it), and no two clips
	 *  come faster than this. */
	constexpr double ServeReach = 500.0;
	constexpr double ServeGap = 0.1;
	/** Another player's clip is shown only while it is this fresh: a second (no clip is longer), and what the line may
	 *  add (under 200 ms of delay and 5 % lost, words came a second after the press, and one later was not shown). */
	constexpr double FreshFor = 2.0;
	/** Another player's copy stands (cm a second), or is taken for standing after this long. */
	constexpr double StandsAt = 60.0;
	constexpr double StandMost = 0.5;
	/** His step is never this long: something else put him there. */
	constexpr double StepFar = 450.0;

	IBSActionAnimator* AnimOf(const ACharacter* Hero)
	{
		return (Hero && Hero->GetMesh()) ? Cast<IBSActionAnimator>(Hero->GetMesh()->GetAnimInstance()) : nullptr;
	}

	/** On his feet, on the ground, with nothing else that has his body. */
	bool BodyFree(const ACharacter* Hero)
	{
		const UBSMountComponent* Mount = Hero ? Hero->FindComponentByClass<UBSMountComponent>() : nullptr;
		const UBSGlideComponent* Glide = Hero ? Hero->FindComponentByClass<UBSGlideComponent>() : nullptr;
		const UBSSwimComponent* Swim = Hero ? Hero->FindComponentByClass<UBSSwimComponent>() : nullptr;
		const UCharacterMovementComponent* Move = Hero ? Hero->GetCharacterMovement() : nullptr;
		return Move && !(Mount && Mount->GetState() != EBSMountState::OnFoot) && !(Glide && Glide->IsGliding()) && !(Swim && Swim->IsSwimming()) && !Move->IsFalling();
	}

	double SolesOf(const ACharacter* Hero)
	{
		return Hero->GetActorLocation().Z - Hero->GetSimpleCollisionHalfHeight();
	}

	/** What a pawn stands on under this point (from Up over it to Down under it), never another body: one in the way is
	 *  looked past. False: nothing there. */
	bool GroundUnder(const UWorld* World, const FVector& At, double Up, double Down, const AActor* Hero, FHitResult& OutHit)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(BSHandWorkGround), false, Hero);
		for (int32 Try = 0; World && Try < 5; ++Try)
		{
			if (!World->LineTraceSingleByChannel(OutHit, At + FVector(0.0, 0.0, Up), At - FVector(0.0, 0.0, Down), ECC_Pawn, Params))
			{
				return false;
			}
			if (!(OutHit.GetActor() && OutHit.GetActor()->IsA<APawn>()))
			{
				return true;
			}
			Params.AddIgnoredActor(OutHit.GetActor());
		}
		return false;
	}

	/** A key of his that moves him, turns him or makes him jump is down (or a test drives him). */
	bool KeyDown(const ACharacter* Hero)
	{
		const IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero);
		const APlayerController* Controller = Hero ? Cast<APlayerController>(Hero->GetController()) : nullptr;
		return (Body && !Body->GetMoveIntent().IsNearlyZero(0.05)) || (Controller && (UBSKeyMap::IsKeyDown(Controller, EBSKey::TurnLeft)
			|| UBSKeyMap::IsKeyDown(Controller, EBSKey::TurnRight) || UBSKeyMap::IsKeyDown(Controller, EBSKey::Jump)));
	}

	/** His size against the body the clips were made on. */
	double ScaleOf(const ACharacter* Hero)
	{
		const IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero);
		return Body ? FMath::Clamp(static_cast<double>(Body->GetStrideScale()), 0.4, 1.6) : 1.0;
	}

	float ContactOf(const UObject* Context, FName Clip, float Length)
	{
		UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(Context);
		const float* At = Combat ? Combat->GetData().ClipHitSeconds.Find(Clip) : nullptr;
		return At ? *At : 0.45f * Length;
	}

	FVector2D Flat(const FVector& V)
	{
		return FVector2D(V.X, V.Y);
	}

	const TCHAR* EndWord(EBSHandEnd Why)
	{
		switch (Why)
		{
		case EBSHandEnd::Done: return TEXT("done");
		case EBSHandEnd::Moved: return TEXT("he moved");
		case EBSHandEnd::Hit: return TEXT("he was hit");
		case EBSHandEnd::Taken: return TEXT("something else has his body");
		case EBSHandEnd::Again: return TEXT("he does another thing");
		default: return TEXT("none");
		}
	}
}

// ---------------------------------------------------------------------------------------------- the subsystem

UBSHandWorkSubsystem* UBSHandWorkSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSHandWorkSubsystem>() : nullptr;
}

bool UBSHandWorkSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient()) return false;
	const UWorld* World = Cast<UWorld>(Outer);
	return Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld();
}

void UBSHandWorkSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	GetRows();   // (read once a run)
	UBSHandWorkCheats::RegisterWithCheatManagers();
	FBSNetRequests::Handle(BSHandWorkLocal::HandsKind, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSHandWorkSubsystem* Hands = UBSHandWorkSubsystem::Get(Hero))
		{
			Hands->Serve(Hero, Args);
		}
		else
		{
			FBSNetRequests::Refuse(From, BSHandWorkLocal::HandsKind, TEXT("NoHero"), true);
		}
	});
}

void UBSHandWorkSubsystem::Deinitialize()
{
	// (His hero may outlive this world's subsystem: he is not left held.)
	if (IBSHeroPawn* Body = bLocked ? Cast<IBSHeroPawn>(Own.Hero.Get()) : nullptr)
	{
		Body->SetSeatLock(false);
	}
	bLocked = false;
	Others.Add(MoveTemp(Own));
	for (const FWork& Work : Others)
	{
		IBSHeroPawn* Body = Cast<IBSHeroPawn>(Work.Hero.Get());
		if (Body && Work.RunMost >= 0.f)
		{
			Body->SetGearRunMost(Work.RunMost);
		}
		const UBSCombatComponent* Unit = Work.Unit.Get();
		if (Body && Work.bStowed && Unit && !Unit->IsDead() && (Unit->IsInCombat() || Unit->IsCasting()))
		{
			Body->SetWeaponsDrawn(true);   // (as at the end of a clip: the fight goes on)
		}
	}
	Own = FWork();
	Others.Reset();
	bArmed = false;
	ArmedWaits.Reset();
	Super::Deinitialize();
}

TStatId UBSHandWorkSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSHandWorkSubsystem, STATGROUP_Tickables);
}

// ---------------------------------------------------------------------------------------------- where the hands go

bool UBSHandWorkSubsystem::CanBegin(const ACharacter* Hero, FString& OutWhy) const
{
	const IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero);
	if (!Hero || !Body || !FBSNet::HasLocalPlayer(GetWorld()) || !Hero->IsLocallyControlled())
	{
		OutWhy = TEXT("no hero of this machine's player");
		return false;
	}
	const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
	if (Unit && Unit->IsDead())
	{
		OutWhy = TEXT("he is dead");
		return false;
	}
	if (!BSHandWorkLocal::BodyFree(Hero))
	{
		OutWhy = TEXT("he is not on his feet (a mount, a glide, the water or a fall)");
		return false;
	}
	if (Unit && Unit->IsCasting())
	{
		OutWhy = TEXT("he casts");
		return false;
	}
	if (Body->IsSeatLocked())
	{
		OutWhy = TEXT("he sits");
		return false;
	}
	return true;
}

bool UBSHandWorkSubsystem::FindGrip(const ACharacter* Hero, const FBSHandRow& Row, const FBSHandClip& Clip, const FBSHandPlace& Place, FVector& OutGrip) const
{
	const FVector Here = Hero->GetActorLocation();
	const double Scale = BSHandWorkLocal::ScaleOf(Hero);
	const double Reach = BSHandWorkLocal::Flat(Clip.Middle).Size() * Scale;
	const double Soles = BSHandWorkLocal::SolesOf(Hero);
	const FVector Foot = Place.Foot.GetLocation();
	const double OwnHeight = Soles + FMath::Clamp((Clip.Middle.Z + (Row.Bones.IsEmpty() ? Row.Up : 0.0)) * Scale, Row.OwnLow, Row.OwnHigh);
	if (Row.bStay)
	{
		// Where he stands: as far out as the clip goes, towards the place (or the way he looks, on it).
		FVector Way = Foot - Here;
		Way.Z = 0.0;
		Way = Way.SizeSquared() > FMath::Square(60.0) ? Way.GetSafeNormal() : Hero->GetActorForwardVector().GetSafeNormal2D();
		OutGrip = Here + Way * Reach;
		OutGrip.Z = Row.bOwn ? OwnHeight : Soles + Row.Up;
		return true;
	}
	// The side of the thing that looks at him.
	const auto Side = [&Here, Hero](const FVector& Middle, double Edge) -> FVector
	{
		FVector Out = (Here - Middle).GetSafeNormal2D(25.0);
		if (Out.IsNearlyZero())
		{
			Out = -Hero->GetActorForwardVector().GetSafeNormal2D();
		}
		return FVector(Middle.X + Out.X * Edge, Middle.Y + Out.Y * Edge, Middle.Z);
	};
	// Of several places the one that asks the least of him.
	double Best = TNumericLimits<double>::Max();
	const auto Try = [&Best, &OutGrip, &Here, Reach](const FVector& At)
	{
		const double Cost = FMath::Abs(FVector::Dist2D(At, Here) - Reach);
		if (Cost < Best)
		{
			Best = Cost;
			OutGrip = At;
		}
	};
	if (Row.Bones.Num() > 0)
	{
		const USkeletalMeshComponent* Mesh = Place.Body.Get();
		for (const FName& Bone : Row.Bones)
		{
			if (Mesh && Mesh->GetBoneIndex(Bone) != INDEX_NONE)
			{
				FVector At = Mesh->GetBoneLocation(Bone) + FVector(0.0, 0.0, Row.Up);
				if (Row.bOwn)
				{
					At.Z = FMath::Min(At.Z, OwnHeight);
				}
				Try(Side(At, Row.Edge));
			}
		}
		if (Best == TNumericLimits<double>::Max())
		{
			// (A body without those bones: the Driftstone.)
			Try(Side(FVector(Foot.X, Foot.Y, Soles + Clip.Middle.Z * Scale), FMath::Max(Row.Edge, 60.0)));
		}
	}
	else if (Row.Points.Num() > 0)
	{
		for (const FVector4d& Point : Row.Points)
		{
			Try(Side(Place.Foot.TransformPositionNoScale(FVector(Point.X, Point.Y, Point.Z)), Point.W));
		}
	}
	else if (Row.Line.Num() >= 2)
	{
		const FVector A = Place.Foot.TransformPositionNoScale(FVector(Row.Line[0].X, Row.Line[0].Y, Row.Up));
		const FVector B = Place.Foot.TransformPositionNoScale(FVector(Row.Line[1].X, Row.Line[1].Y, Row.Up));
		Try(Side(FMath::ClosestPointOnSegment(FVector(Here.X, Here.Y, (A.Z + B.Z) * 0.5), A, B), Row.Edge));
	}
	else
	{
		const FVector Middle(Foot.X, Foot.Y, Row.bOwn ? OwnHeight : Foot.Z + Row.Up);
		double Edge = Row.Edge;
		if (Row.Box.X > 0.0 && Row.Box.Y > 0.0)
		{
			const FVector In = Place.Foot.InverseTransformVectorNoScale((Here - Middle).GetSafeNormal2D());
			const double X = FMath::Abs(In.X);
			const double Y = FMath::Abs(In.Y);
			Edge = FMath::Min(FMath::Min(X > 0.001 ? Row.Box.X / X : 1.e6, Y > 0.001 ? Row.Box.Y / Y : 1.e6), Row.Box.Size());
		}
		FVector At = Side(Middle, Edge);
		if (Row.bTrace)
		{
			// The first solid side between him and its middle, at the hand's height.
			FHitResult Hit;
			FCollisionQueryParams Params(SCENE_QUERY_STAT(BSHandWork), true, Hero);
			const FVector From(Here.X, Here.Y, Middle.Z);
			const FVector Way = (Middle - From).GetSafeNormal();
			FCollisionObjectQueryParams Kinds;
			Kinds.AddObjectTypesToQuery(ECC_WorldStatic);
			Kinds.AddObjectTypesToQuery(ECC_WorldDynamic);
			if (GetWorld()->LineTraceSingleByObjectType(Hit, From, Middle + Way * 20.0, Kinds, Params) && !Hit.bStartPenetrating)
			{
				At = Hit.ImpactPoint - Way * 3.0;
			}
		}
		Try(At);
	}
	return Best < TNumericLimits<double>::Max();
}

double UBSHandWorkSubsystem::HoldInReach(const ACharacter* Hero, const FBSHandRow& Row, const FBSHandClip& Clip, FVector& At) const
{
	using namespace BSHandWorkLocal;
	const double Scale = ScaleOf(Hero);
	const double Reach = Flat(Clip.Middle).Size() * Scale;
	const FVector Here = Hero->GetActorLocation();
	const FVector Out(At.X - Here.X, At.Y - Here.Y, 0.0);
	const double Distance = Out.Size();
	if (Row.bStay || Distance <= Reach + ReachMost * Scale)
	{
		return 0.0;
	}
	const double Over = Distance - (Reach + MayReachOut * Scale);
	At -= Out / Distance * Over;
	return Over;
}

void UBSHandWorkSubsystem::SetFeet(FBSHandReachAsk& Ask, const ACharacter* Hero) const
{
	const USkeletalMeshComponent* Mesh = Hero ? Hero->GetMesh() : nullptr;
	const USkeletalMesh* Body = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	Ask.FeetAt = Hero ? Hero->GetActorLocation() : FVector::ZeroVector;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		Ask.bToe[Side] = false;
		const FName Toe = Side ? FName(TEXT("RightToeBase")) : FName(TEXT("LeftToeBase"));
		const int32 Index = Body ? Body->GetRefSkeleton().FindBoneIndex(Toe) : INDEX_NONE;
		if (Index == INDEX_NONE)
		{
			continue;
		}
		// Its joint's height as the body stands (the reference pose stands on the mesh's floor), between 1 and 8 cm, and less
		// a centimetre the lowest it may come.
		const double Stands = FMath::Clamp(FAnimationRuntime::GetComponentSpaceTransformRefPose(Body->GetRefSkeleton(), Index).GetLocation().Z
			* Mesh->GetComponentScale().Z, 1.0, 8.0);
		// What a pawn stands on under it, never another body (as the step's own look for ground), and its slope.
		const FVector At = Mesh->GetBoneLocation(Toe);
		FHitResult Hit;
		if (BSHandWorkLocal::GroundUnder(GetWorld(), At, 25.0, 80.0, Hero, Hit))
		{
			// (Never higher than it is now: a body that stands with its toes lower keeps them so. A toe already under the
			// ground as he begins, on uneven ground, is brought up to it as the clip blends in.)
			Ask.bToe[Side] = true;
			Ask.ToeFloor[Side] = FVector(At.X, At.Y, Hit.ImpactPoint.Z + FMath::Clamp(At.Z - Hit.ImpactPoint.Z, 0.0, Stands) - 1.0);
			Ask.ToeUp[Side] = Hit.ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		}
	}
}

void UBSHandWorkSubsystem::SetHands(FBSHandReachAsk& Ask, const FBSHandClip& Clip, const FBSHandRow* Row, const FVector& At, float FaceYaw, double Scale) const
{
	const double Radians = FMath::DegreesToRadians(static_cast<double>(FaceYaw));
	const FVector Across(-FMath::Sin(Radians), FMath::Cos(Radians), 0.0);
	const bool bBoth = Clip.bHand[0] && Clip.bHand[1];
	const double Half = !bBoth ? 0.0 : (Row && Row->Half >= 0.0) ? Row->Half : Clip.Half * Scale;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		Ask.bHand[Side] = Clip.bHand[Side];
		Ask.Grip[Side] = At + Across * (Side == 0 ? -Half : Half) + FVector(0.0, 0.0, bBoth ? (Clip.At[Side].Z - Clip.Middle.Z) * Scale : 0.0);
	}
	Ask.bLook = true;
	Ask.LookAt = At;
}

// ---------------------------------------------------------------------------------------------- the press

bool UBSHandWorkSubsystem::Arm(ACharacter* Hero, FName Row, const FBSHandPlace& Place)
{
	Disarm();
	const FBSHandRow* Found = FindRow(Row);
	const FBSHandClip* Clip = Found ? FindClip(Found->Clip) : nullptr;
	if (!Found || !Clip)
	{
		LastRefusal = FString::Printf(TEXT("%s has no clip of the hands'"), *Row.ToString());
		return false;
	}
	if (IsWorking())
	{
		Cancel(EBSHandEnd::Again);
	}
	FString Why;
	IBSActionAnimator* Anim = BSHandWorkLocal::AnimOf(Hero);
	if (!CanBegin(Hero, Why) || !Anim || !Anim->HasNamedClip(Found->Clip))
	{
		LastRefusal = FString::Printf(TEXT("%s: %s"), *Row.ToString(), Why.IsEmpty() ? TEXT("his body has no such clip") : *Why);
		UE_LOG(LogBrokenSky, Display, TEXT("Hands: no clip for %s"), *LastRefusal);
		return false;
	}
	bArmed = true;
	ArmedHero = Hero;
	ArmedRow = Row;
	ArmedPlace = Place;
	LastRefusal.Reset();
	return true;
}

void UBSHandWorkSubsystem::Disarm()
{
	bArmed = false;
	TArray<TFunction<void()>> Waits = MoveTemp(ArmedWaits);
	ArmedWaits.Reset();
	for (TFunction<void()>& Wait : Waits)
	{
		Wait();
	}
}

void UBSHandWorkSubsystem::Go(TFunction<void()> AtHand)
{
	ACharacter* Hero = ArmedHero.Get();
	const FBSHandRow* Row = FindRow(ArmedRow);
	if (AtHand)
	{
		ArmedWaits.Insert(MoveTemp(AtHand), 0);
	}
	if (!bArmed || !Hero || !Row)
	{
		Disarm();
		return;
	}
	bArmed = false;
	Own = FWork();
	Own.Hero = Hero;
	Own.Unit = UBSCombatSubsystem::GetCombatOf(Hero);
	Own.Row = ArmedRow;
	Own.Clip = FindClip(Row->Clip);
	Own.bOwn = true;
	Own.Id = ++NextId;
	Own.PressedAt = Now;
	Own.LastHealth = Own.Unit.IsValid() ? Own.Unit->GetHealth() : 0.f;
	Own.Waits = MoveTemp(ArmedWaits);
	ArmedWaits.Reset();
	Own.Report.Hero = IBSHeroPawn::NameOf(Hero);
	Own.Report.Row = ArmedRow;
	Own.Report.Clip = Row->Clip;
	Own.Phase = EPhase::Waiting;
	++OwnCount;
	TickOwn(0.f);   // (the step or the clip begins at the press, not a frame later)
}

bool UBSHandWorkSubsystem::Do(ACharacter* Hero, FName Row, const FBSHandPlace& Place)
{
	UBSHandWorkSubsystem* Hands = Get(Hero);
	if (!Hands || !Hands->Arm(Hero, Row, Place))
	{
		return false;
	}
	Hands->Go();
	return true;
}

void UBSHandWorkSubsystem::AtContact(const UObject* WorldContext, const AActor* Hero, TFunction<void()> What)
{
	UBSHandWorkSubsystem* Hands = Get(WorldContext);
	if (Hands && Hero)
	{
		if (Hands->bArmed && Hands->ArmedHero.Get() == Hero)
		{
			Hands->ArmedWaits.Add(MoveTemp(What));
			return;
		}
		if (Hands->IsWorking() && !Hands->Own.bContact && Hands->Own.Hero.Get() == Hero)
		{
			Hands->Own.Waits.Add(MoveTemp(What));
			return;
		}
		for (FWork& Work : Hands->Others)
		{
			if (Work.Hero.Get() == Hero && !Work.bContact)
			{
				Work.Waits.Add(MoveTemp(What));
				return;
			}
		}
	}
	What();
}

void UBSHandWorkSubsystem::Cancel(EBSHandEnd Why)
{
	if (IsWorking())
	{
		Finish(Own, Why);
	}
}

// ---------------------------------------------------------------------------------------------- each frame

void UBSHandWorkSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	Now += DeltaTime;
	if (IsWorking())
	{
		TickOwn(DeltaTime);
	}
	bInOthers = true;
	for (int32 Index = Others.Num() - 1; Index >= 0; --Index)
	{
		EBSHandEnd Why = EBSHandEnd::Done;
		HoldStowed(Others[Index], DeltaTime);
		if (Others[Index].Phase == EPhase::Waiting)
		{
			// The copy may still slide to its stand: a late word of it would take the clip for a walk and let it go.
			FWork& Work = Others[Index];
			const ACharacter* Hero = Work.Hero.Get();
			const bool bStands = Hero && Hero->GetVelocity().Size2D() < BSHandWorkLocal::StandsAt;
			if (Hero && !bStands && Now - Work.PressedAt < BSHandWorkLocal::StandMost)
			{
				continue;
			}
			if (Hero && BSHandWorkLocal::BodyFree(Hero))
			{
				BeginClip(Work);
			}
			if (Work.Phase != EPhase::Playing)
			{
				FWork Over = MoveTemp(Others[Index]);
				Others.RemoveAt(Index);
				Finish(Over, EBSHandEnd::Taken);
			}
			continue;
		}
		if (!TickClip(Others[Index], DeltaTime, Why))
		{
			FWork Over = MoveTemp(Others[Index]);
			Others.RemoveAt(Index);
			Finish(Over, Why);
		}
	}
	bInOthers = false;
	TArray<TFunction<void()>> Waits = MoveTemp(OthersWaits);
	OthersWaits.Reset();
	for (TFunction<void()>& Wait : Waits)
	{
		Wait();
	}
}

bool UBSHandWorkSubsystem::BeginStep(ACharacter* Hero)
{
	using namespace BSHandWorkLocal;
	const FBSHandRow* Row = FindRow(Own.Row);
	if (!Row || !FindGrip(Hero, *Row, *Own.Clip, ArmedPlace, Grip))
	{
		return false;
	}
	const FVector Here = Hero->GetActorLocation();
	const double Scale = ScaleOf(Hero);
	const FVector2D Reach = Flat(Own.Clip->Middle) * Scale;
	// Which way he looks at it: at the grip; a hero who stands inside a thing (they block nothing) looks at its middle.
	const FVector ToGrip(Grip.X - Here.X, Grip.Y - Here.Y, 0.0);
	const FVector ToMiddle(ArmedPlace.Foot.GetLocation().X - Here.X, ArmedPlace.Foot.GetLocation().Y - Here.Y, 0.0);
	const bool bOneMiddle = !Row->bStay && Row->Points.IsEmpty() && Row->Bones.IsEmpty() && Row->Line.IsEmpty();
	FVector Way = ToGrip.SizeSquared() > 9.0 ? ToGrip.GetSafeNormal() : Hero->GetActorForwardVector().GetSafeNormal2D();
	if (bOneMiddle && FVector::DotProduct(ToMiddle, ToGrip) < 0.0)
	{
		Way = -Way;
	}
	const double Distance = FVector::DotProduct(ToGrip, Way);
	Yaw = FRotator::NormalizeAxis(static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(Way.Y, Way.X) - FMath::Atan2(Reach.Y, Reach.X))));
	StepFrom = Here;
	StepSince = Now;
	Stall = 0.0;
	bBack = Distance < Reach.Size();
	bool bStep = !Row->bStay && (bBack ? Distance < Reach.Size() - MayReachIn * Scale : Distance > Reach.Size() + MayReachOut * Scale);
	Wanted = Reach.Size() + (bBack ? -0.5 * MayReachIn : 0.4 * MayReachOut) * Scale;
	if (bStep)
	{
		// He steps only where there is ground to step on: never off a wall or a ledge after a thing that lies below.
		const double Soles = SolesOf(Hero);
		FCollisionQueryParams Params(SCENE_QUERY_STAT(BSHandWorkStep), false, Hero);
		for (const double Share : { 0.5, 1.0 })
		{
			const FVector At = Here + Way * (Distance - Wanted) * Share;
			FHitResult Hit;
			bStep &= GetWorld()->LineTraceSingleByChannel(Hit, FVector(At.X, At.Y, Soles + StepDrop + 30.0), FVector(At.X, At.Y, Soles - StepDrop), ECC_Pawn, Params);
		}
	}
	if (!bStep)
	{
		Wanted = Distance;   // (he only turns to it)
	}
	return true;
}

void UBSHandWorkSubsystem::TickOwn(float DeltaTime)
{
	using namespace BSHandWorkLocal;
	ACharacter* Hero = Own.Hero.Get();
	IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero);
	const UBSCombatComponent* Unit = Own.Unit.Get();
	if (!Hero || !Body || (Unit && (Unit->IsDead() || Unit->IsCasting())) || !BodyFree(Hero) || (bLocked && !Body->IsSeatLocked()))
	{
		Finish(Own, EBSHandEnd::Taken);
		return;
	}
	const bool bKey = KeyDown(Hero);

	if (Own.Phase == EPhase::Waiting)
	{
		if (bKey)
		{
			if (Now - Own.PressedAt > WaitMost)
			{
				Finish(Own, EBSHandEnd::Moved);   // he runs on: nothing is seen of it, as it was
			}
			return;
		}
		if (!BeginStep(Hero))
		{
			Finish(Own, EBSHandEnd::Taken);
			return;
		}
		Body->SetSeatLock(true, Yaw);
		bLocked = true;
		Own.Phase = EPhase::Stepping;
	}
	HoldStowed(Own, DeltaTime);
	if (bKey)
	{
		Finish(Own, EBSHandEnd::Moved);
		return;
	}
	if (Own.Phase == EPhase::Stepping)
	{
		if (Unit && Unit->GetHealth() < Own.LastHealth - 0.01f)
		{
			Finish(Own, EBSHandEnd::Hit);
			return;
		}
		Own.LastHealth = Unit ? Unit->GetHealth() : 0.f;
		const FVector Here = Hero->GetActorLocation();
		if (FVector::DistSquared(Here, StepFrom) > FMath::Square(StepFar))
		{
			Finish(Own, EBSHandEnd::Taken);   // he was put somewhere else on his way
			return;
		}
		const double Radians = FMath::DegreesToRadians(static_cast<double>(Yaw)) + FMath::Atan2(Own.Clip->Middle.Y, Own.Clip->Middle.X);
		const FVector Way(FMath::Cos(Radians), FMath::Sin(Radians), 0.0);
		const double Distance = FVector::DotProduct(FVector(Grip.X - Here.X, Grip.Y - Here.Y, 0.0), Way);
		const double Left = (bBack ? -1.0 : 1.0) * (Distance - Wanted);
		// (Towards the thing only: along a fence between them he may slide for long and come no nearer, and pushed away from
		// it he comes no nearer either.)
		const double Toward = FVector::DotProduct(Hero->GetVelocity(), bBack ? -Way : Way);
		const double Speed = FMath::Max(Toward, 0.0);
		const double Since = Now - StepSince;
		Stall = (Since > 0.15 && Speed < 40.0) ? Stall + DeltaTime : 0.0;
		// (What he covers while he brakes: the clip begins as he does. One long frame says nothing of the next one's length.)
		const bool bThere = Left <= Speed * (0.036 + FMath::Min(DeltaTime, 0.034f)) + 1.0;
		if (!bThere && Since < StepMost && Stall < StallMost)
		{
			// A long way at his run, a short one at a walk: either takes about the same time. (A window that opened with the
			// press holds his keys, not this step.)
			Hero->AddMovementInput(bBack ? -Way : Way, static_cast<float>(FMath::Clamp(Left / 150.0, 0.45, 1.0)), true);
			return;
		}
		if (FMath::Abs(FRotator::NormalizeAxis(Hero->GetActorRotation().Yaw - Yaw)) > 50.f && Since < StepMost)
		{
			return;   // (he turns to it first: a moment)
		}
		Own.Report.StepSeconds = Now - Own.PressedAt;
		Own.Report.StepCm = FVector::Dist2D(Here, StepFrom);
		if (const FBSHandRow* Row = FindRow(Own.Row))
		{
			Own.Report.ShortCm = HoldInReach(Hero, *Row, *Own.Clip, Grip);
		}
#if !UE_BUILD_SHIPPING
		if (Own.Report.ShortCm > 0.0)
		{
			FHitResult Hit;
			FCollisionQueryParams Params(SCENE_QUERY_STAT(BSHandWorkBlocked), false, Hero);
			const bool bHit = GetWorld()->SweepSingleByChannel(Hit, Here, Here + Way * 60.0, FQuat::Identity, ECC_Pawn,
				FCollisionShape::MakeCapsule(Hero->GetSimpleCollisionRadius(), Hero->GetSimpleCollisionHalfHeight() - 2.f), Params);
			UE_LOG(LogBrokenSky, Display, TEXT("Hands: %s is %.0f cm too far from him where his step ends; before him: %s %s"), *Own.Row.ToString(), Own.Report.ShortCm,
				bHit ? *GetNameSafe(Hit.GetActor()) : TEXT("nothing"), bHit && Hit.GetComponent() ? *Hit.GetComponent()->GetDetailedInfo() : TEXT(""));
		}
#endif
		BeginClip(Own);
		return;
	}
	EBSHandEnd Why = EBSHandEnd::Done;
	if (!TickClip(Own, DeltaTime, Why))
	{
		Finish(Own, Why);
	}
}

void UBSHandWorkSubsystem::HoldStowed(FWork& Work, float DeltaTime) const
{
	if (IBSHeroPawn* Body = Cast<IBSHeroPawn>(Work.Hero.Get()))
	{
		if (Work.RunMost < 0.f)
		{
			Work.RunMost = Body->GetGearRunMost();
		}
		const float Most = Body->GetGearRunMost();
		if (Most > 0.f)
		{
			Body->SetGearRunMost(FMath::FInterpConstantTo(Most, 0.f, DeltaTime, 3.5f));   // (a tenth of a second)
		}
	}
}

void UBSHandWorkSubsystem::BeginClip(FWork& Work)
{
	using namespace BSHandWorkLocal;
	ACharacter* Hero = Work.Hero.Get();
	IBSActionAnimator* Anim = AnimOf(Hero);
	const double Seconds = Anim ? Anim->PlayAction(Work.Clip->Clip, 1.f, BlendIn, BlendOut) : 0.0;
	if (Seconds <= 0.0)
	{
		if (Work.bOwn)
		{
			Finish(Work, EBSHandEnd::Taken);
		}
		return;
	}
	Work.Phase = EPhase::Playing;
	Work.Report.bPlayed = true;
	Work.ClipSeconds = Seconds;
	Work.ClipTime = 0.0;
	Work.StoodAt = Hero->GetActorLocation();
	Work.Ask.Clip = Work.Clip->Clip;
	Work.Ask.Contact = ContactOf(this, Work.Clip->Clip, static_cast<float>(Seconds));
	if (Work.bOwn)
	{
		SetHands(Work.Ask, *Work.Clip, FindRow(Work.Row), Grip, Yaw, ScaleOf(Hero));
	}
	SetFeet(Work.Ask, Hero);
	Anim->SetHandReach(bNoReach ? nullptr : &Work.Ask);
	// What he holds would go through the thing, or through his knees: put away for the clip (at once, as it is under it).
	IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero);
	if (Body && Body->AreWeaponsDrawn())
	{
		Body->SetWeaponsDrawn(false);
		Work.bStowed = true;
	}
	Work.Report.GripUp = Work.Ask.LookAt.Z - SolesOf(Hero);
	if (Work.bOwn && FBSNet::IsJoinedClient(GetWorld()))
	{
		FBSNetArgs Args;
		Args.AddName(Work.Clip->Clip);
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FVector& At = Work.Ask.bHand[Side] ? Work.Ask.Grip[Side] : Work.Ask.LookAt;
			Args.AddFloat(static_cast<float>(At.X)).AddFloat(static_cast<float>(At.Y)).AddFloat(static_cast<float>(At.Z));
		}
		FBSNetRequests::Send(GetWorld(), HandsKind, Args);
	}
}

bool UBSHandWorkSubsystem::TickClip(FWork& Work, float DeltaTime, EBSHandEnd& OutWhy)
{
	ACharacter* Hero = Work.Hero.Get();
	IBSActionAnimator* Anim = BSHandWorkLocal::AnimOf(Hero);
	if (!Anim || !Work.Clip)
	{
		OutWhy = EBSHandEnd::Taken;
		return false;
	}
	if (const UBSCombatComponent* Unit = Work.Unit.Get())
	{
		if (Unit->IsDead())
		{
			OutWhy = EBSHandEnd::Taken;
			return false;
		}
		if (Unit->GetHealth() < Work.LastHealth - 0.01f)
		{
			OutWhy = EBSHandEnd::Hit;
			return false;
		}
		Work.LastHealth = Unit->GetHealth();
	}
	Work.ClipTime += DeltaTime;
	float Weight = 0.f;
	const double Time = Anim->GetActionTime(Work.Clip->Clip, &Weight);
	const bool bLetGo = Work.ClipTime > 0.05 && (Time < 0.0
		|| (Work.ClipTime > 0.2 && Weight < Work.LastWeight - 0.02f && Time < Work.ClipSeconds - BSHandWorkLocal::BlendOut - 0.05));
	Work.LastWeight = Weight;
	if (bLetGo)
	{
		// Another clip plays in its place, or his body let it go (he moves: UBSHeroAnimInstance::GroundActions).
		OutWhy = EBSHandEnd::Taken;
		return false;
	}
	if (FVector::DistSquared(Hero->GetActorLocation(), Work.StoodAt) > FMath::Square(BSHandWorkLocal::PutAway))
	{
		// What his hand asked for took him away (the burning way back), or the server put him elsewhere: nothing to hold here.
		Anim->StopHands(Work.Clip->Clip, BSHandWorkLocal::CutBlend);
		OutWhy = Work.bContact ? EBSHandEnd::Done : EBSHandEnd::Taken;
		return false;
	}
	// An animal moves its head: the hand goes with it until it is there.
	const FBSHandRow* Row = Work.bOwn && !Work.bContact ? FindRow(Work.Row) : nullptr;
	if (Row && Row->Bones.Num() > 0)
	{
		FVector At;
		if (FindGrip(Hero, *Row, *Work.Clip, ArmedPlace, At))
		{
			HoldInReach(Hero, *Row, *Work.Clip, At);
			Grip = FMath::VInterpTo(Grip, At, DeltaTime, 12.f);
			SetHands(Work.Ask, *Work.Clip, Row, Grip, Yaw, BSHandWorkLocal::ScaleOf(Hero));
			Anim->SetHandReach(bNoReach ? nullptr : &Work.Ask);
		}
	}
	const bool bContactNow = !Work.bContact && (Time >= Work.Ask.Contact || Work.ClipTime >= Work.Ask.Contact + 0.15);
	Measure(Work, Time, bContactNow);
	if (bContactNow)
	{
		const uint32 Was = Work.Id;
		Contact(Work);
		if (Work.Id != Was || Work.Phase != EPhase::Playing)
		{
			OutWhy = EBSHandEnd::Done;
			return true;   // (what waited for the hand began another work in its place)
		}
	}
	OutWhy = EBSHandEnd::Done;
	return Time < Work.ClipSeconds - BSHandWorkLocal::BlendOut && Work.ClipTime < Work.ClipSeconds + 0.2;
}

void UBSHandWorkSubsystem::Contact(FWork& Work)
{
	Work.bContact = true;
	Work.Report.bContact = Work.Phase == EPhase::Playing;
	Work.Report.ContactAfter = Now - Work.PressedAt;
	TArray<TFunction<void()>> Waits = MoveTemp(Work.Waits);
	Work.Waits.Reset();
	if (bInOthers && !Work.bOwn)
	{
		OthersWaits.Append(MoveTemp(Waits));
		return;
	}
	for (TFunction<void()>& Wait : Waits)
	{
		Wait();
	}
}

void UBSHandWorkSubsystem::Finish(FWork& Work, EBSHandEnd Why)
{
	using namespace BSHandWorkLocal;
	if (Work.Phase == EPhase::None)
	{
		return;
	}
	// (What waits for the hand may ask for his next work: this one is put by before it runs.)
	FWork Over = MoveTemp(Work);
	Work = FWork();
	const bool bPlayed = Over.Phase == EPhase::Playing;
	ACharacter* Hero = Over.Hero.Get();
	IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero);
	const UBSCombatComponent* Unit = Over.Unit.Get();
	if (Over.bOwn)
	{
		if (bLocked && Body && Body->IsSeatLocked())
		{
			Body->SetSeatLock(false);
		}
		bLocked = false;
	}
	IBSActionAnimator* Anim = AnimOf(Hero);
	if (bPlayed && Anim && Why != EBSHandEnd::Done)
	{
		Anim->StopHands(Over.Clip->Clip, CutBlend);
	}
	if (Over.RunMost >= 0.f && Body)
	{
		Body->SetGearRunMost(Over.RunMost);
	}
	if (Over.bStowed && Body && Unit && !Unit->IsDead() && (Unit->IsInCombat() || Unit->IsCasting()))
	{
		Body->SetWeaponsDrawn(true);   // the fight goes on
	}
	if (Over.bOwn && bPlayed && Why != EBSHandEnd::Done && FBSNet::IsJoinedClient(GetWorld()))
	{
		FBSNetRequests::Send(GetWorld(), HandsKind, FBSNetArgs().AddName(NAME_None));
	}
	if (!Over.bContact)
	{
		Over.Phase = EPhase::None;   // (the hand was never there)
		Contact(Over);
	}
	FReport& Report = Over.Report;
	Report.End = Why;
	Report.EndAfter = Now - Over.PressedAt;
	Report.Began = Over.PressedAt;
	Report.At = Now;
	UE_LOG(LogBrokenSky, Display, TEXT("Hands: %s %s%s: %s, %s after %.2f s; step %.0f cm in %.2f s, grip %.0f cm up, off by left %.1f right %.1f cm%s, boots moved %.1f cm, lowest finger %.1f cm, knee %s, toe %s, %d of %d frames posed%s, %s at %.2f s"),
		*Report.Hero, *Report.Clip.ToString(), Report.Row.IsNone() ? TEXT("") : *FString::Printf(TEXT(" for %s"), *Report.Row.ToString()),
		bPlayed ? TEXT("played") : TEXT("not played"), Report.bContact ? TEXT("the hand there") : TEXT("no contact, let go"), Report.ContactAfter, Report.StepCm, Report.StepSeconds,
		Report.GripUp, Report.Off[0], Report.Off[1], Report.ShortCm > 0.0 ? *FString::Printf(TEXT(" (and %.0f cm short of the thing)"), Report.ShortCm) : TEXT(""), Report.Slide, Report.LowestFinger < 900.0 ? Report.LowestFinger : 0.0,
		Report.LowestKnee < 900.0 ? *FString::Printf(TEXT("%.1f cm"), Report.LowestKnee) : TEXT("not measured"), Report.LowestToe < 900.0 ? *FString::Printf(TEXT("%.1f cm"), Report.LowestToe) : TEXT("not measured"),
		Report.Frames, Report.Frames + Report.Stale, Report.bPosed ? TEXT("") : TEXT(" (his bones were not posed at the contact, nothing drew him: no measure of his hands)"), EndWord(Why), Report.EndAfter);
	if (Over.bOwn)
	{
		OwnReport = Report;
	}
	Reports.RemoveAll([&Report](const FReport& Was) { return Was.Hero == Report.Hero; });
	Reports.Add(Report);
	if (Reports.Num() > 64)
	{
		Reports.RemoveAt(0);
	}
}

const UBSHandWorkSubsystem::FReport* UBSHandWorkSubsystem::GetReport(const FString& HeroName) const
{
	const FString Asked = HeroName.Replace(TEXT("_"), TEXT(" "));
	return Reports.FindByPredicate([&Asked](const FReport& Was) { return Was.Hero.Replace(TEXT("_"), TEXT(" ")) == Asked; });
}

void UBSHandWorkSubsystem::Measure(FWork& Work, double Time, bool bContactNow)
{
#if !UE_BUILD_SHIPPING
	const ACharacter* Hero = Work.Hero.Get();
	const USkeletalMeshComponent* Mesh = Hero ? Hero->GetMesh() : nullptr;
	if (!Mesh)
	{
		return;
	}
	// Only a frame for which his bones were posed anew counts (drawn, or BSHandWorkPose 1): the rest would measure the pose
	// of a frame before, or of before the clip. (The first frame only takes the bones' count.)
	const uint32 Revision = Mesh->GetBoneTransformRevisionNumber();
	if (!Work.bRevision)
	{
		Work.bRevision = true;
		Work.Revision = Revision;
		return;
	}
	const bool bFresh = Revision != Work.Revision;
	Work.Revision = Revision;
	if (!bFresh)
	{
		++Work.Report.Stale;
		return;
	}
	++Work.Report.Frames;
	// (The pose that was shown last: the clip's clock a frame ago.)
	Work.Report.LowestFinger = FMath::Min3(Work.Report.LowestFinger, FBSHandReach::GetLowest(Mesh, 0), FBSHandReach::GetLowest(Mesh, 1));
	const bool bToes = Mesh->GetBoneIndex(TEXT("LeftToeBase")) != INDEX_NONE && Mesh->GetBoneIndex(TEXT("RightToeBase")) != INDEX_NONE;
	const FVector Boots[2] = { Mesh->GetBoneLocation(TEXT("LeftToeBase")), Mesh->GetBoneLocation(TEXT("RightToeBase")) };
	// (Each knee and toe against the ground under it: on uneven ground his feet stand lower or higher than his soles' plane.
	// What a pawn stands on, never another body. Each look begins over the ground he stands on, so that a joint deep under
	// it is still measured against it; a frame where nothing is found under a joint is counted.)
	const double Soles = BSHandWorkLocal::SolesOf(Hero);
	const auto From = [Soles](const FVector& At) { return FMath::Max(30.0, Soles + 60.0 - At.Z); };
	uint8 Found = 0;   // (this frame's: 1 the left knee, 2 the right, 4 the left toe, 8 the right)
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const FName Knee = Side ? FName(TEXT("RightLeg")) : FName(TEXT("LeftLeg"));
		const FName Ankle = Side ? FName(TEXT("RightFoot")) : FName(TEXT("LeftFoot"));
		FHitResult Ground;
		if (Mesh->GetBoneIndex(Knee) != INDEX_NONE && Mesh->GetBoneIndex(Ankle) != INDEX_NONE)
		{
			const FVector At = Mesh->GetBoneLocation(Knee);
			if (BSHandWorkLocal::GroundUnder(GetWorld(), At, From(At), 80.0, Hero, Ground))
			{
				Work.Report.LowestKnee = FMath::Min(Work.Report.LowestKnee, At.Z - Ground.ImpactPoint.Z - 0.12 * FVector::Dist(At, Mesh->GetBoneLocation(Ankle)));
				Found |= 1 << Side;
			}
		}
		if (bToes)
		{
			if (BSHandWorkLocal::GroundUnder(GetWorld(), Boots[Side], From(Boots[Side]), 80.0, Hero, Ground))
			{
				Work.Report.LowestToe = FMath::Min(Work.Report.LowestToe, Boots[Side].Z - Ground.ImpactPoint.Z);
				Found |= 4 << Side;
			}
		}
	}
	Work.Report.Sampled |= Found;
	if (Found != 15)
	{
		++Work.Report.Unmeasured;   // (a frame where a knee or a toe was not measured: no ground found under it, or no such bone)
	}
	if (bToes && !Work.bBoots && Time > Work.Ask.Contact - 0.2)   // (the step of the clip's beginning is done; the clip's own time)
	{
		Work.bBoots = true;
		Work.Boots[0] = Boots[0];
		Work.Boots[1] = Boots[1];
	}
	else if (bToes && Work.bBoots && !Work.bContact)
	{
		// (The boot that stands more: the other may lift in the clip.)
		Work.Report.Slide = FMath::Max(Work.Report.Slide, FMath::Min(FVector::Dist2D(Boots[0], Work.Boots[0]), FVector::Dist2D(Boots[1], Work.Boots[1])));
	}
	// (The frames round the contact itself on the clip's own clock, from a frame early, and always the frame the contact
	// comes on, a slow one too: at the contact he may be taken away. Not the rest of the hold: hands that came to the thing
	// late in it would pass.)
	const double Gap = FMath::Abs(Time - Work.Ask.Contact);
	if ((bContactNow || (Time >= Work.Ask.Contact - 0.035 && Time <= Work.Ask.Contact + 0.05)) && (Work.Report.ContactGap < 0.0 || Gap < Work.Report.ContactGap))
	{
		// (The one frame nearest the contact on the clip's own time: both hands of that frame, a hand not found there is
		// not there. A later frame where the hands came nearer does not take its place.)
		Work.Report.ContactGap = Gap;
		Work.Report.OffBoth = -1.0;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			FVector Grasp;
			Work.Report.Off[Side] = Work.Ask.bHand[Side] && FBSHandReach::GetGrasp(Mesh, Side, Grasp) ? FVector::Dist(Grasp, Work.Ask.Grip[Side]) : -1.0;
			Work.Report.OffBoth = Work.Ask.bHand[Side] ? FMath::Max(Work.Report.OffBoth, Work.Report.Off[Side] < 0.0 ? 1.e3 : Work.Report.Off[Side]) : Work.Report.OffBoth;
		}
		Work.Report.bPosed = true;   // (posed anew at the contact)
	}
#endif
}

// ---------------------------------------------------------------------------------------------- other players' heroes

void UBSHandWorkSubsystem::Serve(APawn* Pawn, const FBSNetArgs& Args)
{
	using namespace BSHandWorkLocal;
	ACharacter* Hero = IBSHeroPawn::CharacterOf(Pawn);
	const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
	if (!Hero || !Unit || Unit->IsDead())
	{
		FBSNetRequests::Refuse(Pawn, HandsKind, TEXT("Dead"), true);
		return;
	}
	UBSNetHandsComponent* Net = UBSNetHandsComponent::Ensure(Hero);
	if (!Net)
	{
		FBSNetRequests::Refuse(Pawn, HandsKind, TEXT("NoHero"), true);
		return;
	}
	const FName Clip = Args.Name(0);
	if (Clip.IsNone() && Args.Floats.IsEmpty())
	{
		if (Net->GetState().Clip.IsNone())
		{
			FBSNetRequests::NoteDone();   // (nothing on to break off: no word goes out)
			return;
		}
		Net->Set(NAME_None, FVector::ZeroVector, FVector::ZeroVector);   // he broke it off
		FBSNetRequests::NoteDone();
		return;
	}
	if (!FindClip(Clip) || Args.Floats.Num() != 6)
	{
		FBSNetRequests::Refuse(Pawn, HandsKind, TEXT("NoClip"));
		return;
	}
	const double Clock = GetWorld()->GetTimeSeconds();
	if (Clock - Net->TakenAt < ServeGap)
	{
		FBSNetRequests::Refuse(Pawn, HandsKind, TEXT("TooSoon"), true);
		return;
	}
	if (!BodyFree(Hero) || Unit->IsCasting())
	{
		FBSNetRequests::Refuse(Pawn, HandsKind, TEXT("NotOnFoot"), true);
		return;
	}
	FVector At[2];
	for (int32 Side = 0; Side < 2; ++Side)
	{
		At[Side] = FVector(Args.Float(Side * 3), Args.Float(Side * 3 + 1), Args.Float(Side * 3 + 2));
		if (At[Side].ContainsNaN() || !(FVector::DistSquared(At[Side], Hero->GetActorLocation()) <= FMath::Square(ServeReach)))
		{
			FBSNetRequests::Refuse(Pawn, HandsKind, TEXT("TooFar"));
			return;
		}
	}
	Net->TakenAt = Clock;
	Net->Set(Clip, At[0], At[1]);
	FBSNetRequests::NoteDone();
}

void UBSHandWorkSubsystem::ShowOthers(ACharacter* Hero, const FBSNetHandsState& State)
{
	if (!Hero || !FBSNet::ShowsWorld(GetWorld()))
	{
		return;
	}
	// What he did until now is over.
	const int32 Was = Others.IndexOfByPredicate([Hero](const FWork& Work) { return Work.Hero.Get() == Hero; });
	if (Was != INDEX_NONE && Others[Was].NetSerial == State.Serial)
	{
		return;   // (the same word again: he came into view anew)
	}
#if !UE_BUILD_SHIPPING
	if (Was == INDEX_NONE && State.Clip.IsNone())
	{
		// (For the tests: his word that it was cut short, come when the clip had already ended here; the report of this
		// very hero's clip of the word before keeps how late it came.)
		const int32 Began = State.Serial - 1;
		if (FReport* Last = Reports.FindByPredicate([Hero, Began](const FReport& Report) { return Report.From.Get() == Hero && Report.Serial == Began && Report.End == EBSHandEnd::Done; }))
		{
			Last->StopLate = Now - Last->At;
			Last->CutAfter = State.At - Last->WordAt;
		}
	}
#endif
	if (Was != INDEX_NONE)
	{
		FWork Over = MoveTemp(Others[Was]);
		Others.RemoveAt(Was);
		Finish(Over, State.Clip.IsNone() ? EBSHandEnd::Moved : EBSHandEnd::Again);
	}
	const FBSHandClip* Clip = State.Clip.IsNone() ? nullptr : FindClip(State.Clip);
	if (!Clip || !BSHandWorkLocal::BodyFree(Hero))
	{
		return;
	}
	FWork Work;
	Work.Hero = Hero;
	Work.Unit = UBSCombatSubsystem::GetCombatOf(Hero);
	Work.Clip = Clip;
	Work.Id = ++NextId;
	Work.NetSerial = State.Serial;
	Work.PressedAt = Now;
	Work.LastHealth = Work.Unit.IsValid() ? Work.Unit->GetHealth() : 0.f;
	Work.Ask.bHand[0] = Clip->bHand[0];
	Work.Ask.bHand[1] = Clip->bHand[1];
	Work.Ask.Grip[0] = State.Left;
	Work.Ask.Grip[1] = State.Right;
	Work.Ask.bLook = true;
	Work.Ask.LookAt = (Work.Ask.Grip[0] + Work.Ask.Grip[1]) * 0.5;   // (a hand that takes no part carries the grip itself)
	Work.Report.Hero = IBSHeroPawn::NameOf(Hero);
	Work.Report.Clip = Clip->Clip;
#if !UE_BUILD_SHIPPING
	Work.Report.From = Hero;
	Work.Report.Serial = State.Serial;
	Work.Report.WordAt = State.At;
#endif
	Work.Phase = EPhase::Waiting;   // (till his copy stands: at once, as a rule, this very frame's Tick)
	Others.Add(MoveTemp(Work));
}

UBSNetHandsComponent::UBSNetHandsComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UBSNetHandsComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	// To every other player's machine: his own client plays it itself.
	DOREPLIFETIME_CONDITION(UBSNetHandsComponent, State, COND_SkipOwner);
}

UBSNetHandsComponent* UBSNetHandsComponent::Ensure(AActor* Hero)
{
	if (!Hero || !Hero->HasAuthority())
	{
		return nullptr;
	}
	if (UBSNetHandsComponent* Found = Hero->FindComponentByClass<UBSNetHandsComponent>())
	{
		return Found;
	}
	UBSNetHandsComponent* Made = NewObject<UBSNetHandsComponent>(Hero, TEXT("NetHands"));
	Made->SetIsReplicated(true);
	Made->RegisterComponent();
	return Made;
}

void UBSNetHandsComponent::Set(FName Clip, const FVector& Left, const FVector& Right)
{
	State.Clip = Clip;
	State.Left = Left;
	State.Right = Right;
	const AGameStateBase* Game = GetWorld() ? GetWorld()->GetGameState() : nullptr;
	State.At = Game ? static_cast<float>(Game->GetServerWorldTimeSeconds()) : 0.f;
	++State.Serial;
}

void UBSNetHandsComponent::OnRep_State()
{
	ACharacter* Hero = Cast<ACharacter>(GetOwner());
	UBSHandWorkSubsystem* Hands = UBSHandWorkSubsystem::Get(this);
	const AGameStateBase* Game = GetWorld() ? GetWorld()->GetGameState() : nullptr;
	// (The first word of a hero who has only now come into view is of something long over: nothing to show.)
	const bool bFresh = State.Clip.IsNone() || (Game && FMath::Abs(Game->GetServerWorldTimeSeconds() - State.At) < BSHandWorkLocal::FreshFor);
	if (Hero && Hands && FBSNet::IsJoinedClient(GetWorld()) && Hero->HasActorBegunPlay() && bFresh)
	{
		Hands->ShowOthers(Hero, State);
	}
}
