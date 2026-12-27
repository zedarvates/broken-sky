#include "BSNetCombat.h"
#include "BSPlayerState.h"
#include "Net/BSOdycerIsolation.h"
#include "BSNetChat.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSDuelMath.h"
#include "BSDuelRules.h"
#include "BSGameState.h"
#include "BSNet.h"
#include "BSNetRealm.h"
#include "BSNetRequests.h"
#include "BSNetSettings.h"
#include "BSNetSkill.h"
#include "BSNetTools.h"
#include "BSNetUnitComponent.h"
#include "BrokenSky.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Misc/ScopeExit.h"

namespace
{
	const FName AskSkill(TEXT("combat.skill"));
	const FName AskTarget(TEXT("combat.target"));
	const FName AskCancel(TEXT("combat.cancel"));
	const FName AskDashShown(TEXT("combat.dash_shown"));
	const FName AskStateAgain(TEXT("combat.state_again"));
	const FName AskRelease(TEXT("combat.release"));
	const FName AskAttack(TEXT("combat.attack"));

#if !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD
	const FName AskChoice(TEXT("combat.preference"));

	void AskCombatPreference(UWorld* World, const TArray<FString>& Args, bool bCombat)
	{
		if (!World || BSIsOdycerClient() || Args.Num() != 1
			|| (Args[0] != TEXT("0") && Args[0] != TEXT("1") && !(bCombat && Args[0] == TEXT("2")))) return;
		const int32 Choice = FCString::Atoi(*Args[0]);
		if (FBSNet::IsJoinedClient(World))
		{
			FBSNetRequests::Send(World, AskChoice, FBSNetArgs().AddInt(bCombat ? 1 : 0).AddInt(Choice));
		}
		else if (FBSNet::IsSinglePlayer(World) && !bCombat)
		{
			APlayerController* PC = World->GetFirstPlayerController();
			if (PC) UBSDuelRules::SetChoice(PC, PC->GetPawn(), false, Choice);
		}
	}

	FAutoConsoleCommandWithWorldAndArgs GBSPvP(TEXT("BSPvP"), TEXT("0 opts out, 1 accepts PvP, 2 also accepts common loot loss."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AskCombatPreference(World, Args, true);
		}));
	FAutoConsoleCommandWithWorldAndArgs GBSLockXP(TEXT("BSLockXP"), TEXT("0 resumes XP, 1 freezes personal XP if allowed."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AskCombatPreference(World, Args, false);
		}));
#endif

	/** What came of a skill the server used for a hero, counted: in tests, which skill of whose started and whether its
	 *  target is one hero's own (his: TargetFor gives him nobody else's); and why it was refused, in tests by hero too
	 *  (combat.skill_refused_OnCooldown_Saelis). What a ring took is counted where combat picks it, from the list its
	 *  blows are queued for (HandleRingPicked); what hurt a unit that is one hero's own, where every hit is sent
	 *  (HandleHit). A script checks a bystander's ring beside another hero's pack with these, whatever the two scripts'
	 *  clocks do. */
	void CountSkillResult(const APawn* Hero, const UBSCombatComponent& Unit, const FBSSkillSpec& Skill, EBSSkillResult Result)
	{
		if (Result == EBSSkillResult::Started)
		{
			FBSNetRequests::NoteDone();
		}
		else
		{
			FBSNetRequests::Refuse(Hero, TEXT("combat.skill"), *StaticEnum<EBSSkillResult>()->GetNameStringByValue(static_cast<int64>(Result)), true);
		}
		if (Result == EBSSkillResult::Started && FBSNetTools::TestsAllowed())
		{
			const FString Who = FBSNetRequests::HeroCountName(Hero);
			FBSNetRequests::Count(*(TEXT("combat.started_") + Skill.Id.ToString() + TEXT("_") + Who));
			if (Unit.GetTarget() && Unit.GetTarget()->IsOnlyForOne())
			{
				FBSNetRequests::Count(*(TEXT("combat.started_at_own_") + Who));
			}
		}
		if (Result != EBSSkillResult::Started)
		{
			const FString Reason = TEXT("combat.skill_refused_") + StaticEnum<EBSSkillResult>()->GetNameStringByValue(static_cast<int64>(Result));
			FBSNetRequests::Count(*Reason);
			if (FBSNetTools::TestsAllowed())
			{
				FBSNetRequests::Count(*(Reason + TEXT("_") + Unit.GetUnitName().Replace(TEXT(" "), TEXT("_"))));
			}
		}
	}

	/** The unit a player may take as his target: one that is there, and within reach of his hero. Null otherwise (logged). */
	UBSCombatComponent* TargetFor(const UBSCombatComponent* Unit, AActor* Other)
	{
		UBSCombatComponent* Aimed = UBSCombatSubsystem::GetCombatOf(Other);
		if (!Aimed)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s asks for %s as a target, which is no unit: refused"), *Unit->GetUnitName(), *GetNameSafe(Other));
			return nullptr;
		}
		if (!Unit->IsThereFor(Aimed))
		{
			// (Another hero's own animal, or one of the pack out for it: his client was never sent it.)
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s asks for %s as a target, which is another hero's own: refused"), *Unit->GetUnitName(), *Aimed->GetUnitName());
			return nullptr;
		}
		const float Reach = UBSNetSettings::Get()->TargetReach;
		if (FVector::DistSquared(Aimed->GetUnitLocation(), Unit->GetUnitLocation()) > FMath::Square(static_cast<double>(Reach)))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s asks for %s as a target, further than %.0f cm: refused"), *Unit->GetUnitName(), *Aimed->GetUnitName(), Reach);
			return nullptr;
		}
		if (!UBSNetUnitComponent::IsSentToHisPlayer(Aimed->GetOwner(), Cast<APawn>(Unit->GetOwner()), true))
		{
			// (Within reach of his hero, but his game does not have it: the engine has not begun to send it to him, or
			// it has been out of his sight, which is measured from his camera, for longer than the engine goes on sending
			// a unit. An honest game asks only for what it has.)
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s asks for %s as a target, which has no open channel to his game: refused"), *Unit->GetUnitName(), *Aimed->GetUnitName());
			return nullptr;
		}
		return Aimed;
	}

	/** Mixed aiming's aim as it travels with a skill's request: what it holds, in the request's fourth number. */
	namespace AimFlag
	{
		enum : int32 { Point = 1, FreeSwing = 2, Ahead = 4, Unit = 8, All = 15 };
	}

	/**
	 * The server's reading of the aim a client sent with a skill's request (mixed aiming, task skills-001), checked as if
	 * a cheater had sent it.
	 *
	 * What the skill has no use for is left out and counted (a free swing for a skill that has none, a dash ahead for a
	 * skill that needs its foe, a circle's middle for a skill that lies on no ground, a unit too far to be a target): the
	 * skill then goes by its plain rule, as with no aim.
	 *
	 * A circle's middle is three numbers. It is laid on the ground the server finds straight under the place sent (from a
	 * little above it, UBSNetSettings::AimGroundAbove, as far down as AimGroundBelow), and it is judged there, not at
	 * the place sent: that ground must be within the skill's reach of the hero as the server has him, across and in
	 * height (with GroundRoom: the request's room for his own speed; the speed of a foe he has chosen has nothing to do
	 * with a place on the ground), and seen from him, by the rule the player's own aim was found with
	 * (UBSCombatSubsystem::IsGroundSeenFrom). A place with fewer numbers, over no ground, inside something solid, out of
	 * reach or not seen is no place for the circle: the skill is refused with the reason (false), never laid somewhere
	 * else. "Inside something solid" is asked of the place sent itself (AimDepth): a place on a surface touches it, on
	 * top or on a wall's face, and is no deeper in than the surface's tolerance (AimGroundAbove, 5 cm); one deeper in
	 * is in the rock. A place that touches is searched from just outside the surface it touches, so the point a player's
	 * aim finds on a wall's face lays the circle at the wall's foot, as in single player. That spot lies along the
	 * surface's own way out, which on a slope leans with it (UBSNetCombatSubsystem::FindAimGround; the land's way out is
	 * turned round where it leads down through the land).
	 */
	bool ReadAim(const UBSCombatComponent& Unit, const FBSSkillSpec& Skill, const FBSNetArgs& Args, bool bTargetSent, float GroundRoom, FBSSkillAim& OutAim, EBSSkillResult& OutWhy)
	{
		OutAim = FBSSkillAim();
		const int32 Flags = Args.Int(3);
		if (Flags == 0)
		{
			return true;
		}
		const TCHAR* LeftOut = TEXT("combat.aim_left_out");
		if ((Flags & ~AimFlag::All) != 0)
		{
			// Bits no client of this build sends: none of it is taken.
			FBSNetRequests::CountFor(LeftOut, Unit.GetOwner());
			return true;
		}
		if ((Flags & AimFlag::FreeSwing) != 0)
		{
			const bool bHasIt = Skill.Target == EBSSkillTarget::Enemy && Skill.NoTarget == EBSNoTarget::FreeSwing && Skill.CastTime <= 0.f;
			OutAim.bFreeSwing = bHasIt;
			if (!bHasIt) { FBSNetRequests::CountFor(LeftOut, Unit.GetOwner()); }
		}
		if ((Flags & AimFlag::Ahead) != 0)
		{
			const bool bHasIt = Skill.Target == EBSSkillTarget::Enemy && Skill.NoTarget == EBSNoTarget::Ahead;
			OutAim.bAhead = bHasIt;
			if (!bHasIt) { FBSNetRequests::CountFor(LeftOut, Unit.GetOwner()); }
		}
		if ((Flags & AimFlag::Unit) != 0)
		{
			// The friend under his pointer (a heal), or the foe a fan or a line turns to: a unit the server gives him as
			// a target would be given. Whether it is a friend in reach and in sight, or within the angle, is the rule's
			// own check (CheckSkill, ShapeAhead).
			const bool bHasUse = Skill.Target == EBSSkillTarget::AllyOrSelf || Skill.Target == EBSSkillTarget::Cone || Skill.Target == EBSSkillTarget::Line;
			AActor* Other = Args.Actor(bTargetSent ? 1 : 0);
			UBSCombatComponent* Pointed = (bHasUse && Other) ? TargetFor(&Unit, Other) : nullptr;
			OutAim.Unit = Pointed;
			if (!Pointed) { FBSNetRequests::CountFor(LeftOut, Unit.GetOwner()); }
		}
		if ((Flags & AimFlag::Point) != 0)
		{
			if (Skill.Target != EBSSkillTarget::Ground)
			{
				FBSNetRequests::CountFor(LeftOut, Unit.GetOwner());
				return true;
			}
			OutWhy = EBSSkillResult::OutOfRange;
			// Three numbers, or it is no place.
			if (Args.Floats.Num() < 3)
			{
				return false;
			}
			const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(Unit.GetOwner());
			const UWorld* World = Unit.GetWorld();
			const UBSNetSettings* Settings = UBSNetSettings::Get();
			const FVector Sent(Args.Float(0), Args.Float(1), Args.Float(2));
			const FVector Feet = Unit.GetUnitLocation();
			const float Reach = (Skill.Range > 0.f ? Skill.Range : UBSCombatSettings::Get()->AheadDistance) + FMath::Max(GroundRoom, 0.f);
			// (Across, the ground under it is as far as the place sent: judged before the search, which it bounds too.)
			if (!Combat || !World || Sent.ContainsNaN() || FVector::Dist2D(Feet, Sent) > Reach || FMath::Abs(Sent.Z - Feet.Z) > Reach + Settings->AimGroundBelow)
			{
				return false;
			}
			FBSNetAimGround Ground;
			if (!UBSNetCombatSubsystem::FindAimGround(World, Unit.GetOwner(), Sent, Ground))
			{
				return false;
			}
			// Judged where it will lie: within his reach in height too, and seen from him.
			const FVector Point = Ground.Point;
			if (FVector::Dist2D(Feet, Point) > Reach || FMath::Abs(Point.Z - Feet.Z) > Reach)
			{
				return false;
			}
			if (!Combat->IsGroundSeenFrom(Unit, Point))
			{
				OutWhy = EBSSkillResult::NotInSight;
				return false;
			}
			OutAim.bHasPoint = true;
			OutAim.Point = Point;
		}
		return true;
	}
}

bool UBSNetCombatSubsystem::FindAimGround(const UWorld* World, const AActor* Asker, const FVector& Sent, FBSNetAimGround& Found)
{
	Found = FBSNetAimGround();
	if (!World || Sent.ContainsNaN())
	{
		return false;
	}
	const UBSNetSettings* Settings = UBSNetSettings::Get();
	// The ground straight under the place sent (the world's static things, as the player's aim finds its ground).
	// First the place sent itself: how deep is it in something solid? A small ball there touches every solid thing
	// it is in, and each one says how deep and which way is out (the engine's own measure, the one that frees a
	// body from a wall).
	//   Touching nothing: the place is in the open, or under a surface that has no inside (the land) by more than the
	//     ball's size. A line from the surface's tolerance above the place down to it finds such a surface; the search
	//     then begins just clear of it, as for a place on it. With none over it the search begins at the place itself.
	//   Touching, no deeper than the tolerance in every one of them (a place on a top, on a wall's face, or a hair
	//     inside one): the search begins just outside the one it is deepest in, and goes straight down from there;
	//     if that spot is inside something (a crack between two rocks), it is no place.
	//   Deeper in any one, or in one whose depth cannot be told: in the rock; no ground is found for it.
	// Each thing's own body is asked: an instanced mesh's is the instance's (the overlap names it), not the
	// component's, which has no shape of its own.
	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("BSNetAimGround"), false, Asker);
	const FCollisionObjectQueryParams Static(ECC_WorldStatic);
	const float Ball = FBSNetAimGround::Ball;
	const FCollisionShape Shape = FCollisionShape::MakeSphere(Ball);
	FVector From = Sent;
	TArray<FOverlapResult> Touched;
	World->OverlapMultiByObjectType(Touched, Sent, FQuat::Identity, Static, Shape, Params);
	float Deepest = -1.f;
	FVector Out = FVector::ZeroVector;
	FString DeepestName;
	bool bDeepestIsLand = false;
	TArray<UPrimitiveComponent*, TInlineAllocator<4>> Lands;   // each piece of the land the ball touches
	for (const FOverlapResult& Each : Touched)
	{
		UPrimitiveComponent* Thing = Each.GetComponent();
		const bool bLand = Thing && Thing->IsA<ULandscapeHeightfieldCollisionComponent>();
		const FBodyInstance* Body = Thing ? Thing->GetBodyInstance(NAME_None, true, Each.ItemIndex) : nullptr;
		FMTDResult Depth;
		// (The land's way out is not asked for: it is read from the land itself, below.)
		if (!Body || !Body->OverlapTest(Sent, FQuat::Identity, Shape, &Depth) || (!bLand && Depth.Direction.IsNearlyZero()))
		{
			FBSNetRequests::Count(TEXT("combat.aim_depth_unknown"));
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: a place sent for a circle is in %s (%s, item %d), and how deep cannot be told: no place for it"),
				Thing ? *GetNameSafe(Thing->GetOwner()) : TEXT("a thing gone"), Thing ? *Thing->GetClass()->GetName() : TEXT("no component"), Each.ItemIndex);
			return false;
		}
		// (Distance: how far the ball must go to be out; its middle is that less the ball's own size deep in.)
		if (Depth.Distance - Ball > Settings->AimGroundAbove)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: a place sent for a circle (x=%.0f y=%.0f z=%.0f) is %.1f cm inside %s (%s, %s; the way out x=%.2f y=%.2f z=%.2f; %d things touched): no place for it"),
				Sent.X, Sent.Y, Sent.Z, Depth.Distance - Ball, *GetNameSafe(Thing->GetOwner()), *Thing->GetName(), *Thing->GetClass()->GetName(), Depth.Direction.X, Depth.Direction.Y, Depth.Direction.Z, Touched.Num());
			return false;
		}
		if (bLand)
		{
			Lands.Add(Thing);
		}
		if (Depth.Distance > Deepest)
		{
			Deepest = Depth.Distance;
			Out = Depth.Direction.GetSafeNormal();
			bDeepestIsLand = bLand;
			DeepestName = FString::Printf(TEXT("%s (%s)"), *GetNameSafe(Thing->GetOwner()), *Thing->GetClass()->GetName());
		}
	}
	if (Deepest >= 0.f)
	{
		// The search begins half a centimetre clear of that thing, along its own way out: on a slope that way leans
		// with the slope, and going straight up instead by the same length would leave the ball in the slope still.
		// Any thing but the land is left as it says: under an overhang or a roof the way leads down and out, and the
		// ground is searched under it from there.
		float Way = Deepest + Ball + 0.5f;
		FVector Base = Sent;
		Found.Depth = Deepest;
		Found.bLand = bDeepestIsLand;
		if (bDeepestIsLand)
		{
			// The land is a surface with no inside, and the engine's way out of it cannot be taken as it is said. For a
			// place a hair under the surface it leads down, away from it on its under side (seen on 5 Dec 2026: z=-0.95).
			// For a place exactly on the surface, which is what an aim's own search of the ground gives, it is not
			// defined at all (seen the same day on a slope of 21 degrees: x=0.71 y=-0.71 z=0.00; the search then began
			// in the slope and a good place was refused). So the land's slope there is read from the land itself: a line
			// straight through the place sent, of the land's own body only, the tolerance up and down. The land has one
			// height at each spot, so the line meets it once, and its normal there leads up and out of it whichever
			// side the place is on. The search begins that far clear of the surface along it.
			FHitResult OnLand;
			const FVector Span(0.0, 0.0, Settings->AimGroundAbove);
			for (UPrimitiveComponent* Piece : Lands)
			{
				if (Piece->LineTraceComponent(OnLand, Sent + Span, Sent - Span, Params) && OnLand.ImpactNormal.Z > 0.1)
				{
					Found.bRead = true;
					break;
				}
			}
			if (Found.bRead)
			{
				Base = OnLand.ImpactPoint;
				Out = OnLand.ImpactNormal.GetSafeNormal();
				Way = 2.f * Ball + 0.5f;
			}
			else if (Out.Z < 0.f)
			{
				// (No line met it: land so steep that the ball touches it from the side, further than the tolerance over or
				// under the place. The engine's way out is all there is: where it leads down, the same line the other way
				// leads up through the surface. The ball's middle is Ball - Deepest under it, so it goes that far to the
				// surface, and from there as far as a place on the surface would.)
				Out = -Out;
				Way = (Ball - Deepest) + 2.f * Ball + 0.5f;
				Found.bTurned = true;
			}
		}
		From = Base + Out * Way;
	}
	else
	{
		// The ball touches nothing. The land, a surface with no inside, may still lie over the place, up to the
		// tolerance: a place sent from a little under it. (Any other solid thing so near over the place would hold the
		// ball: the place would be inside it.) Before 5 Dec 2026 the search began the tolerance straight above the place
		// whatever was there: for a place 4 to 5 cm under the land that spot touched the surface and a good place was
		// refused, and so was any place within 5 cm under a roof. Now a line from the tolerance above down to the place
		// (the tolerance itself included: a tenth of a millimetre more) asks for the land: where it meets the land
		// from above, the search begins just clear of it along its own way out, as for a place on the land. Anything
		// else it meets (the top of a thin roof over a place in the open under it), or nothing, leaves the place in the
		// open, and the search begins at the place itself. (The judge's seventh and eighth reads.) The line reaches a
		// tenth of a millimetre past the tolerance so that the tolerance itself is met whatever the rounding, and the
		// land it meets counts only if it lies no further over the place than the tolerance (and a thousandth of a
		// millimetre for the rounding): a place 5.005 cm under is no place. (The judge's ninth read.)
		FHitResult Over;
		if (World->LineTraceSingleByObjectType(Over, Sent + FVector(0.0, 0.0, Settings->AimGroundAbove + 0.01f), Sent, Static, Params) && !Over.bStartPenetrating && Over.ImpactNormal.Z > 0.1
			&& Over.GetComponent() && Over.GetComponent()->IsA<ULandscapeHeightfieldCollisionComponent>()
			&& Over.ImpactPoint.Z - Sent.Z <= Settings->AimGroundAbove + 0.0001)
		{
			Out = Over.ImpactNormal.GetSafeNormal();
			From = Over.ImpactPoint + Out * (2.f * Ball + 0.5f);
			Found.bRead = true;
			Found.bUnder = true;
			Found.bLand = true;
		}
	}
	Found.From = From;
	Found.Out = Out;
	if (World->OverlapAnyTestByObjectType(From, FQuat::Identity, Static, Shape, Params))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: a place sent for a circle (x=%.0f y=%.0f z=%.0f): the search would begin inside something (at x=%.1f y=%.1f z=%.1f; %d things touched, the deepest %s %.1f cm, the way out x=%.2f y=%.2f z=%.2f): no place for it"),
			Sent.X, Sent.Y, Sent.Z, From.X, From.Y, From.Z, Touched.Num(), *DeepestName, Deepest - Ball, Out.X, Out.Y, Out.Z);
		return false;
	}
	if (!World->LineTraceSingleByObjectType(Hit, From, FVector(From.X, From.Y, Sent.Z - Settings->AimGroundBelow), Static, Params) || Hit.bStartPenetrating)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: a place sent for a circle (x=%.0f y=%.0f z=%.0f): no ground under it (searched from x=%.1f y=%.1f z=%.1f; %d things touched, the deepest %s %.1f cm, the way out x=%.2f y=%.2f z=%.2f): no place for it"),
			Sent.X, Sent.Y, Sent.Z, From.X, From.Y, From.Z, Touched.Num(), *DeepestName, Deepest - Ball, Out.X, Out.Y, Out.Z);
		return false;
	}
	Found.Point = Hit.ImpactPoint;
	return true;
}

bool UBSNetCombatSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient()) return false;
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void UBSNetCombatSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UBSCombatSubsystem>();
	RegisterOnce();
	FBSNetChat::RegisterOnce();
}

UBSNetUnitComponent* UBSNetCombatSubsystem::NetOf(const UBSCombatComponent* Unit)
{
	const AActor* Owner = Unit ? Unit->GetOwner() : nullptr;
	return Owner ? Owner->FindComponentByClass<UBSNetUnitComponent>() : nullptr;
}

void UBSNetCombatSubsystem::RegisterOnce()
{
	static bool bDone = false;
	if (bDone)
	{
		return;
	}
	bDone = true;

#if !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD
	FBSNetRequests::Handle(AskChoice, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (Args.Ints.Num() != 2 || !Args.Actors.IsEmpty() || !Args.Names.IsEmpty() || !Args.Text.IsEmpty()
			|| !Args.Floats.IsEmpty() || (Args.Int(0) != 0 && Args.Int(0) != 1)
			|| !UBSDuelRules::SetChoice(From, Hero, Args.Int(0) == 1, Args.Int(1)))
		{
			FBSNetRequests::Refuse(Hero, AskChoice, TEXT("invalid or disabled combat preference"), true);
			return;
		}
		FBSNetRequests::NoteDone();
		FBSNetRequests::CountFor(Args.Int(0) == 1 ? TEXT("combat.pvp_choice") : TEXT("combat.xp_choice"), Hero);
	});
#endif

	// A client: what the player's own hero asks goes to the server. Every other unit on a client asks nothing (its
	// brain does not run there), and in single player and on the server the unit plays by its rules itself.
	UBSCombatComponent::AsksServerFor = [](const UBSCombatComponent& Unit) -> bool
	{
		const APawn* Pawn = Cast<APawn>(Unit.GetOwner());
		return FBSNet::IsJoinedClient(Unit.GetWorld()) && Pawn && Pawn->IsLocallyControlled();
	};
	UBSCombatComponent::AskServer = [](UBSCombatComponent& Unit, UBSCombatComponent::EAsk Ask, int32 Slot, UBSCombatComponent* Other) -> bool
	{
		const UWorld* World = Unit.GetWorld();
		if (!UBSCombatComponent::AsksServerFor(Unit))
		{
			return false;
		}
		if (!FBSNetRequests::CanSend(World))
		{
			// Nothing can go yet (his controller's part is not here): nothing is numbered or noted as asked, so his
			// window waits for no answer, and what it changed by itself is put back to the server's word on the next
			// tick. A joined client never acts for the server.
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s's request not sent (no controller of this player yet)"), *Unit.GetUnitName());
			if (UBSNetUnitComponent* Net = NetOf(&Unit))
			{
				Net->ShowServerWordAgain();
			}
			if (Ask == UBSCombatComponent::EAsk::Skill)
			{
				FBSSkillAim Spent;
				Unit.TakeNextAim(Spent);   // the aim was this use's only
			}
			return true;
		}
		AActor* OtherActor = Other ? Other->GetOwner() : nullptr;
		switch (Ask)
		{
		case UBSCombatComponent::EAsk::Skill:
		{
			// The slot, the request's number (a cancel names it) and whether his screen shows a target, with the target.
			FBSNetArgs Args;
			Args.AddInt(Slot).AddInt(Unit.NextSkillAsk()).AddInt(OtherActor ? 1 : 0);
			if (OtherActor)
			{
				Args.AddActor(OtherActor);
			}
			// Mixed aiming's aim of this use, if his side worked one out (skills-001): what it holds (a fourth number),
			// the circle's middle (three decimals) and the unit under his pointer (an actor after the target).
			FBSSkillAim Aim;
			if (Unit.TakeNextAim(Aim))
			{
				AActor* AimActor = Aim.Unit.IsValid() ? Aim.Unit->GetOwner() : nullptr;
				const int32 Flags = (Aim.bHasPoint ? AimFlag::Point : 0) | (Aim.bFreeSwing ? AimFlag::FreeSwing : 0) | (Aim.bAhead ? AimFlag::Ahead : 0) | (AimActor ? AimFlag::Unit : 0);
				if (Flags != 0)
				{
					Args.AddInt(Flags);
					if (Aim.bHasPoint)
					{
						Args.AddFloat(static_cast<float>(Aim.Point.X)).AddFloat(static_cast<float>(Aim.Point.Y)).AddFloat(static_cast<float>(Aim.Point.Z));
					}
					if (AimActor)
					{
						Args.AddActor(AimActor);
					}
				}
			}
			return FBSNetRequests::Send(World, AskSkill, Args);
		}
		case UBSCombatComponent::EAsk::Target:
		{
			// The target shown here at once, with its number (NoteTargetAsked), until the server says it has dealt with it.
			UBSNetUnitComponent* Net = NetOf(&Unit);
			const int32 Number = Net ? Net->NoteTargetAsked(OtherActor) : 0;
			return FBSNetRequests::Send(World, AskTarget, FBSNetArgs().AddActor(OtherActor).AddInt(Number));
		}
		case UBSCombatComponent::EAsk::Cancel:
		case UBSCombatComponent::EAsk::Escape:
		{
			// The server's number of the cast this machine shows (-1: none), and whether it is Escape.
			const UBSNetUnitComponent* Net = NetOf(&Unit);
			const int32 Seen = Unit.IsCasting() && Net ? static_cast<int32>(Net->GetShownCastSerial()) : -1;
			return FBSNetRequests::Send(World, AskCancel, FBSNetArgs().AddInt(Seen).AddInt(Ask == UBSCombatComponent::EAsk::Escape ? 1 : 0));
		}
		case UBSCombatComponent::EAsk::Attack:
		{
			// The plain attack ended (0), on again at the target shown here (1), its swings held while a left click is
			// judged (2) and let go (3). The end of an attack is an order of its own (task combat-001): the server
			// never guesses it from a change of target. An end or a start is shown here at once, with its number
			// (NoteAttackAsked), until the server says it has dealt with it; a click's judgement (4, 5) is the server's
			// to make, and comes back with its state.
			// A click's hold, its end and its judgement carry the click's number (a new one with each hold), so the
			// server judges a judgement only by its own click's hold.
			UBSNetUnitComponent* Net = NetOf(&Unit);
			const int32 Number = !Net ? 0 : (Slot == 0 || Slot == 1) ? Net->NoteAttackAsked(Slot == 1) : Slot == 2 ? Net->NoteClickAsked() : Net->GetClickAsked();
			return FBSNetRequests::Send(World, AskAttack, FBSNetArgs().AddInt(Slot).AddInt(Number).AddActor(OtherActor));
		}
		}
		return false;
	};

	// The server's limit never loses his orders about his attack or his choice of target: it keeps the ones it would
	// drop and gives them in order (UBSNetPlayerComponent). What he asked last for each holds even when too many wait:
	// the end or start of his attack (orders 0 and 1), his target, a click's hold (2) and its judgement (4, 5). The
	// hold's end (3) has none: without it the hold ends by itself after a second.
	FBSNetRequests::KeepOverLimit(AskAttack, [](const FBSNetArgs& Args) -> FName
	{
		// A click's last hold and its last judgement are kept as well: a judgement with no hold before it is not taken.
		static const FName Attack(TEXT("attack"));
		static const FName Hold(TEXT("hold"));
		static const FName Judgement(TEXT("judgement"));
		// (An order with no number is no player's window's: it decides nothing, and never displaces one.)
		const int32 Order = Args.Int(0, -1);
		if (Args.Int(1) <= 0)
		{
			return FName();
		}
		return (Order == 0 || Order == 1) ? Attack : Order == 2 ? Hold : (Order == 4 || Order == 5) ? Judgement : FName();
	});
	FBSNetRequests::KeepOverLimit(AskTarget, [](const FBSNetArgs& Args) -> FName
	{
		// (As with the attack: a target with no number is no player's window's, and never displaces his last one.)
		static const FName Target(TEXT("target"));
		return Args.Int(0) > 0 ? Target : FName();
	});
	// The counts a test may check at 0 before anything counted them (a name nothing counts is a NO).
	FBSNetRequests::MayCount({TEXT("combat.attack_off_taken"), TEXT("combat.attack_on_again"), TEXT("combat.attack_on_taken"),
		TEXT("combat.cancel_shown"), TEXT("combat.cancel_unseen"), TEXT("combat.click_ended"), TEXT("combat.click_kept"),
		TEXT("combat.click_let_go"), TEXT("combat.click_unheld"), TEXT("combat.click_not_its_hold"), TEXT("combat.click_unnumbered"),
		TEXT("combat.hold_ended"), TEXT("combat.escape_without_cast"),
		TEXT("combat.hold_timed_out"), TEXT("combat.skill_over_limit"), TEXT("combat.swing_after_order"), TEXT("combat.swing_early"),
		TEXT("combat.aim_taken"), TEXT("combat.aim_left_out"), TEXT("combat.aim_refused"), TEXT("combat.aim_refused_OutOfRange"), TEXT("combat.aim_refused_NotInSight"),
		TEXT("combat.dash_shown_taken"), TEXT("combat.dash_shown_unknown"), TEXT("combat.dash_shown_bad_stamp"), TEXT("combat.state_again"), TEXT("combat.state_again_refused"), TEXT("combat.state_again_deferred"), TEXT("combat.state_again_sent_late"),
		TEXT("combat.aim_depth_unknown"), TEXT("combat.dash_shown_other_player"), TEXT("combat.own_state_too_long"),
		TEXT("combat.dash_wait_to_promise"), TEXT("combat.dash_wait_before_promise"), TEXT("net.clock_ask_dropped"), TEXT("net.test_refused"), TEXT("net.together_held"),
		TEXT("combat.aim_slope_tried"), TEXT("combat.aim_slope_found"), TEXT("combat.aim_slope_old_rule_refused"), TEXT("combat.aim_slope_none"),
		TEXT("combat.aim_limit_tried"), TEXT("combat.aim_limit_right"), TEXT("combat.aim_limit_wrong"), TEXT("combat.aim_level_none"), TEXT("net.clock_not_real_time"),
		TEXT("net.clock_void"), TEXT("net.clock_ran_ahead"), TEXT("net.clock_fixed_step"), TEXT("net.clock_dilation_held"),
		TEXT("net.clock_guard_new"), TEXT("net.clock_void_told_late"), TEXT("net.drop_rule_checked"), TEXT("net.drop_rule_wrong")});
	// (Counted for each player's hero as well, in a game started for tests: FBSNetRequests::CountFor.)
	FBSNetRequests::MayCountForHero({TEXT("combat.pvp_choice"), TEXT("combat.xp_choice"), TEXT("combat.aim_taken"), TEXT("combat.aim_left_out"), TEXT("combat.dash_shown_taken"), TEXT("combat.dash_shown_unknown"),
		TEXT("combat.dash_shown_bad_stamp"), TEXT("combat.dash_shown_other_player"),
		// (tests: his skills that started at a target that is one hero's own; the units of that kind his rings picked; his
		// blows and skills that hurt such a unit)
		TEXT("combat.started_at_own"), TEXT("combat.ring_picked_own"), TEXT("combat.hit_own"),
		// (tests: the server used his slot when a unit came near him, or gave up, or refused the word itself: BSNetSkillNear)
		TEXT("net.test_skill_near_used"), TEXT("net.test_skill_near_refused"), TEXT("net.test_skill_near_gave_up"), TEXT("net.test_skill_near_refused_word"),
		// (a dead hero's skill request, by his unit's name)
		TEXT("combat.skill_refused_Dead")});

	// The server: each request for the hero of the player who sent it, checked as if a cheater had sent it.
	FBSNetRequests::Handle(AskSkill, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
		const int32 Slot = Args.Int(0);
		// Every request is dealt with here, whatever comes of it, and a cast it begins belongs to it: his client knows
		// both by its number (the state's Asks).
		UBSNetUnitComponent* Net = NetOf(Unit);
		if (Net)
		{
			Net->BeginAsk(Args.Int(1));
		}
		ON_SCOPE_EXIT
		{
			if (Net)
			{
				Net->EndAsk();
			}
		};
		if (!Unit || Unit->IsDead())
		{
			// A dead hero's ask is counted as the skill's own refusal would be, so that a check names it (8 Dec 2026: the
			// skills test's mage, struck down by a boar the test meant to kill, had his dash dropped with no count).
			FBSNetRequests::Refuse(Hero, AskSkill, Unit ? TEXT("Dead") : TEXT("no hero of the fight"), true);
			if (Unit)
			{
				FBSNetRequests::Count(TEXT("combat.skill_refused_Dead"));
				if (FBSNetTools::TestsAllowed())
				{
					FBSNetRequests::Count(*(FString(TEXT("combat.skill_refused_Dead_")) + Unit->GetUnitName().Replace(TEXT(" "), TEXT("_"))));
				}
			}
			return;
		}
		if (Slot < 1 || Slot > 10)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s asks for slot %d, which is no slot: refused"), *Unit->GetUnitName(), Slot);
			return;
		}
		// The target his screen showed when he pressed the key (the skill's own checks of range and sight follow). The
		// skill goes by that: at that target if the server gives it him, with none if his screen showed none (a friend's
		// skill on himself, a circle at his feet). A skill against a foe the server does not give him (gone, no unit,
		// out of reach) is refused: it is not cast at whatever he had before.
		const bool bShown = Args.Int(2) != 0;
		UBSCombatComponent* Aimed = (bShown && Args.Actor(0)) ? TargetFor(Unit, Args.Actor(0)) : nullptr;
		FBSSkillSpec Skill;
		Unit->GetSkillInSlot(Slot, Skill);
		if (bShown && !Aimed && Skill.Target == EBSSkillTarget::Enemy)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s asks for %s at a target the server does not give him: refused"), *Unit->GetUnitName(), *Skill.Id.ToString());
			Unit->OnSkillRefused.Broadcast(Unit, Skill.Id, EBSSkillResult::WrongTarget);
			return;
		}
		if (Aimed != Unit->GetTarget())
		{
			if (Aimed)
			{
				Unit->SetTarget(Aimed);
			}
			else
			{
				Unit->ClearTarget();
			}
		}
		// He asked where his screen had the two of them; the server judges where it has them now. Its reach has room
		// for that (FBSNetSkill::ReachRoom, task combat-001): the slack and what both cover in a moment at their speeds.
		// The room goes to this skill's own check only, as a parameter: no other check sees it.
		const AActor* Foe = Unit->GetTarget() ? Unit->GetTarget()->GetOwner() : nullptr;
		const float Room = FBSNetSkill::ReachRoom(static_cast<float>(Hero->GetVelocity().Size2D()), Foe ? static_cast<float>(Foe->GetVelocity().Size2D()) : 0.f, *UBSNetSettings::Get());
		// Mixed aiming's aim, if his client sent one: read and checked here, then given to this use only.
		FBSSkillAim Aim;
		EBSSkillResult AimWhy = EBSSkillResult::OutOfRange;
		// (A place on the ground has room for his own speed only: a foe he has chosen has nothing to do with it.)
		const float GroundRoom = FBSNetSkill::ReachRoom(static_cast<float>(Hero->GetVelocity().Size2D()), 0.f, *UBSNetSettings::Get());
		if (!ReadAim(*Unit, Skill, Args, bShown, GroundRoom, Aim, AimWhy))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s asks for %s at a place on the ground the server does not give him (%s): refused"), *Unit->GetUnitName(), *Skill.Id.ToString(),
				*StaticEnum<EBSSkillResult>()->GetNameStringByValue(static_cast<int64>(AimWhy)));
			FBSNetRequests::Count(TEXT("combat.aim_refused"));
			FBSNetRequests::Count(*(FString(TEXT("combat.aim_refused_")) + StaticEnum<EBSSkillResult>()->GetNameStringByValue(static_cast<int64>(AimWhy))));
			Unit->OnSkillRefused.Broadcast(Unit, Skill.Id, AimWhy);
			return;
		}
		if (Slot == 1 && Aimed && !Unit->IsHostileTo(Aimed) && UBSDuelRules::CanFight(Unit, Aimed))
		{
			const EBSSkillResult DuelResult = UBSDuelRules::Strike(Unit, Aimed, Skill);
			if (DuelResult != EBSSkillResult::Started) Unit->OnSkillRefused.Broadcast(Unit, Skill.Id, DuelResult);
			CountSkillResult(Hero, *Unit, Skill, DuelResult);
			return;
		}
		ABSPlayerState* ManaOwner = nullptr;
		if (Slot > 1 && Unit->GetClassId() == TEXT("cl_mage") && ABSGameState::Rule(Unit, TEXT("mana"), 0))
		{
			ManaOwner = From->GetPlayerState<ABSPlayerState>();
			if (ManaOwner) ManaOwner->RefreshMana();
			if (!ManaOwner || ManaOwner->SpellMana < 20.f)
			{
				Unit->OnSkillRefused.Broadcast(Unit, Skill.Id, EBSSkillResult::Busy);
				CountSkillResult(Hero, *Unit, Skill, EBSSkillResult::Busy);
				return;
			}
		}
		if (Args.Int(3) != 0)
		{
			FBSNetRequests::CountFor(TEXT("combat.aim_taken"), Hero);
			Unit->SetNextAim(Aim);
		}
		const EBSSkillResult Result = Unit->UseSkillWithRoom(Slot, Room);
		if (ManaOwner && Result == EBSSkillResult::Started)
		{
			ManaOwner->SpellMana -= 20.f;
			ManaOwner->ForceNetUpdate();
		}
		// (Counted: which skill of whose started, at what; why it was refused. The tests check whose request it was and why.)
		CountSkillResult(Hero, *Unit, Skill, Result);
	});
	// A skill's request the limit dropped is dealt with all the same: his client stops waiting for it (the state's
	// Asks), so a later Escape is not sent for a cast that will never come.
	FBSNetRequests::HandleOverLimit(AskSkill, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSNetUnitComponent* Net = NetOf(UBSCombatSubsystem::GetCombatOf(Hero)))
		{
			FBSNetRequests::Count(TEXT("combat.skill_over_limit"));
			Net->BeginAsk(Args.Int(1));
			Net->EndAsk();
		}
	});
	FBSNetRequests::Handle(AskTarget, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
		UBSNetUnitComponent* Net = NetOf(Unit);
		// Dealt with here whatever comes of it: his window then shows what the server has.
		ON_SCOPE_EXIT
		{
			if (Net)
			{
				Net->NoteTargetDone(Args.Int(0));
			}
		};
		if (!Unit)
		{
			FBSNetRequests::Refuse(Hero, AskTarget, TEXT("no hero of the fight"), true);
			return;
		}
		FBSNetRequests::NoteDone();   // (a target the server does not give him is said by TargetFor)
		AActor* Other = Args.Actor(0);
		if (!Other)
		{
			// (Letting the target go ends the attack and keeps its count to the next swing: a word sent again and
			// again never makes a swing come sooner.)
			Unit->ClearTarget();
			return;
		}
		if (UBSCombatComponent* Aimed = TargetFor(Unit, Other))
		{
			Unit->SetTarget(Aimed);
		}
	});
	// His client has shown a dash the server ran to its end (UBSNetUnitComponent::ClientDashEnded). Taken only for the
	// dash the server waits for, once that has ended here and before the server's clock has ended the wait: a word for
	// no dash, an old one, one still running or an overdue one changes nothing (the clock ends the wait, and sends him
	// the server's place). It carries the stamp of the last move his client made before it stood there: a word with no
	// stamp, or one the server does not believe (UBSHeroMovementComponent::TakeDashShown), ends the wait as the clock
	// does (bad_stamp).
	FBSNetRequests::Handle(AskDashShown, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSNetUnitComponent* Net = NetOf(UBSCombatSubsystem::GetCombatOf(Hero));
		const UBSNetUnitComponent::EDashShown Said = Net ? Net->NoteDashShown(Args.Int(0), Args.Float(0, -1.f), From) : UBSNetUnitComponent::EDashShown::Unknown;
		UBSNetUnitComponent::CountDashShown(Said, Hero);
		if (Said == UBSNetUnitComponent::EDashShown::Taken)
		{
			FBSNetRequests::NoteDone();
		}
		else
		{
			FBSNetRequests::Refuse(Hero, AskDashShown, Said == UBSNetUnitComponent::EDashShown::BadStamp ? TEXT("a stamp the server does not believe") : TEXT("no dash the server waits for"), true);
		}
	});
	// His client waited in vain for his own state (a word of the server's named a revision of it that did not come):
	// it goes to him again, as a newer revision. At most once in UBSNetSettings::OwnStateAgainEvery seconds for one
	// hero (beside the limit on all of a player's requests): a request before that wakes nothing.
	FBSNetRequests::Handle(AskStateAgain, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSNetUnitComponent* Net = NetOf(UBSCombatSubsystem::GetCombatOf(Hero));
		FBSNetRequests::Count(Net && Net->SendOwnStateAgain() ? TEXT("combat.state_again") : TEXT("combat.state_again_refused"));
	});
	FBSNetRequests::Handle(AskCancel, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		// Stopped: the cast his screen shows (the server's number of it), or a cast a request of his began, which his
		// screen may not show yet. Never a cast of the hero's own accord his screen does not show (it began after the
		// one he saw). Escape that stops nothing lets his auto-attack and his target go, as Escape does with no cast.
		UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
		const UBSNetUnitComponent* Net = NetOf(Unit);
		if (!Unit || !Net)
		{
			FBSNetRequests::Refuse(Hero, AskCancel, TEXT("no hero of the fight"), true);
			return;
		}
		const int32 Seen = Args.Int(0, -1);
		const bool bEscape = Args.Int(1) != 0;
		const bool bSeen = Seen == static_cast<int32>(Net->GetServerCastSerial());
		if (Unit->IsCasting() && (bSeen || Net->GetServerCastAsk() != 0))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s's %s is stopped (%s)"), *Unit->GetUnitName(), *Unit->GetCastSkillId().ToString(),
				bSeen ? TEXT("the cast his screen shows") : TEXT("a cast his request began, which his screen does not show yet"));
			FBSNetRequests::Count(bSeen ? TEXT("combat.cancel_shown") : TEXT("combat.cancel_unseen"));
			Unit->CancelCast();
		}
		else if (bEscape && !Unit->IsDead())
		{
			FBSNetRequests::Count(TEXT("combat.escape_without_cast"));
			FBSNetRequests::NoteDone();
			Unit->EndAutoAttackFor(TEXT("Escape"));
			Unit->ClearTarget();
		}
		else
		{
			FBSNetRequests::Refuse(Hero, AskCancel, TEXT("no cast his screen shows"), true);
		}
	});
	FBSNetRequests::Handle(AskAttack, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
		UBSNetUnitComponent* Net = NetOf(Unit);
		const int32 Order = Args.Int(0, -1);
		// An end or a start is dealt with here whatever comes of it: his window then shows what the server has (its
		// number comes back in his own state, after what it changed).
		ON_SCOPE_EXIT
		{
			if (Net && (Order == 0 || Order == 1))
			{
				Net->NoteAttackDone(Args.Int(1));
			}
		};
		if (!Unit || !Net || Unit->IsDead())
		{
			FBSNetRequests::Refuse(Hero, AskAttack, Unit ? TEXT("Dead") : TEXT("no hero of the fight"), true);
			return;
		}
		// (An order the server takes is noted for the swings' timing: NoteAttackOrder.)
		switch (Order)
		{
		case 0:
			// (Noted only when it ends an attack: an end of one that is off already changes nothing.)
			if (Unit->IsAutoAttacking())
			{
				FBSNetRequests::Count(TEXT("combat.attack_off_taken"));
				Net->NoteAttackOrder();
			}
			Unit->EndAutoAttackFor(TEXT("his player ended it"));
			FBSNetRequests::NoteDone();
			break;
		case 1:
		{
			// On again only at the target the server has for him (his screen showed the same), and with the count to
			// the next swing as it ran on (ResumeAutoAttack): no word of his brings a swing sooner.
			UBSCombatComponent* Aimed = Args.Actor(0) ? TargetFor(Unit, Args.Actor(0)) : nullptr;
			if (Aimed && Aimed == Unit->GetTarget() && !Aimed->IsDead() && Unit->IsHostileTo(Aimed))
			{
				FBSNetRequests::Count(Unit->IsAutoAttacking() ? TEXT("combat.attack_on_again") : TEXT("combat.attack_on_taken"));
				Net->NoteAttackOrder();
				Unit->ResumeAutoAttack();
				FBSNetRequests::NoteDone();
			}
			else
			{
				FBSNetRequests::Refuse(Hero, AskAttack, TEXT("not a foe he has as his target here"), true);
			}
			break;
		}
		case 2:
			Net->HoldAttack(true, true, Args.Int(1));
			FBSNetRequests::NoteDone();
			break;
		case 3:
			// (Only the held click's end lets its hold go: another's leaves it to its own end, or to its second.)
			if (Args.Int(1) > 0 && Args.Int(1) == Net->GetHeldClick())
			{
				if (Net->IsAttackHeld())
				{
					FBSNetRequests::Count(TEXT("combat.hold_ended"));
				}
				Net->HoldAttack(false);
				FBSNetRequests::NoteDone();
			}
			else
			{
				FBSNetRequests::Count(TEXT("combat.click_not_its_hold"));
				FBSNetRequests::Refuse(Hero, AskAttack, TEXT("not the click whose hold it is"), true);
			}
			break;
		case 4:
		case 5:
			// A left click's judgement on his machine (UBSCombatSubsystem::JudgeFightClick) said the attack is over.
			// It is, unless an attack was ordered here after the click's hold began: a skill at a foe that started,
			// or the attack switched on, as the judgement on a single player's machine counts orders.
			if (Net->EndAttackForClick(Order == 5, Args.Int(1)))
			{
				Net->NoteAttackOrder();
				FBSNetRequests::NoteDone();
			}
			else
			{
				FBSNetRequests::Refuse(Hero, AskAttack, TEXT("a click that ends no attack here"), true);
			}
			break;
		default:
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s sends an attack order %d, which is none: refused"), *Unit->GetUnitName(), Order);
			break;
		}
	});
	FBSNetRequests::Handle(AskRelease, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
		UBSNetUnitComponent* Net = NetOf(Unit);
		if (!Net || !Unit->IsDead())
		{
			FBSNetRequests::Refuse(Hero, AskRelease, TEXT("he is not dead"), true);
			return;
		}
		Net->StandUp();
		FBSNetRequests::NoteDone();
	});
}

bool UBSNetCombatSubsystem::AllowDuelReward(const UBSCombatComponent* First, const UBSCombatComponent* Second)
{
	if (!FBSNet::IsDedicatedServer(GetWorld())) return false;
	if (!ABSGameState::Rule(this, TEXT("pvp_farm"), 0)) return true;
	auto* Realm = UBSNetRealm::Get(this);
	auto Identity = [Realm](const UBSCombatComponent* Unit) -> int64
	{
		const auto* Body = Cast<APawn>(Unit->GetOwner());
		const auto* PC = Body ? Cast<APlayerController>(Body->GetController()) : nullptr;
		if (!PC) return 0;
		return Realm ? Realm->LoadedAccountId(PC) : int64(PC->GetUniqueID()) + 1;
	};
	const int64 A = Identity(First), B = Identity(Second);
	if (A <= 0 || B <= 0 || A == B) return false;
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto It = DuelWins.CreateIterator(); It; ++It)
	{
		if (!BSDuelMath::RepeatWin(Now, It.Value())) It.RemoveCurrent();
	}
	const TPair<int64, int64> Pair(FMath::Min(A, B), FMath::Max(A, B));
	if (DuelWins.Contains(Pair) || DuelWins.Num() >= 4096) return false;
	DuelWins.Add(Pair, Now);
	return true;
}

void UBSNetCombatSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (!FBSNet::IsDedicatedServer(&InWorld))
	{
		return;
	}
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(&InWorld);
	if (!Combat)
	{
		return;
	}
	Combat->OnHit.AddDynamic(this, &UBSNetCombatSubsystem::HandleHit);
	Combat->OnHeal.AddDynamic(this, &UBSNetCombatSubsystem::HandleHeal);
	Combat->OnMiss.AddDynamic(this, &UBSNetCombatSubsystem::HandleMiss);
	Combat->OnGroundEffect.AddDynamic(this, &UBSNetCombatSubsystem::HandleGround);
	Combat->OnRingPicked.AddUObject(this, &UBSNetCombatSubsystem::HandleRingPicked);
	Combat->OnShotLaunched.AddWeakLambda(this, [](const FBSShotFlight& Shot)
	{
		UBSNetUnitComponent* Net = NetOf(Shot.Source);
		AActor* At = Shot.Target ? Shot.Target->GetOwner() : nullptr;
		if (!Net)
		{
			return;
		}
		if (Shot.bAimed)
		{
			Net->MulticastThrow(At, Shot.SkillId, Shot.From, Shot.Aim, Shot.Speed, Shot.Range);
		}
		else if (At)
		{
			Net->MulticastShot(At, Shot.SkillId, Shot.Speed);
		}
	});
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: the server plays the fight and tells the clients near each unit"));
}

bool UBSNetCombatSubsystem::TakeLootPriority(UBSCombatComponent* Unit)
{
	FLootTag Tag;
	return LootTags.RemoveAndCopyValue(Unit, Tag) && Tag.Owner.IsValid() && Tag.Owner.Get() == Unit->GetTagger()
		&& BSDuelMath::OwnerPriority(GetWorld()->GetTimeSeconds(), Tag.At, ABSGameState::Rule(this, TEXT("loot_owner"), 60));
}

void UBSNetCombatSubsystem::HandleTagReset(UBSCombatComponent* Unit, bool bInCombat)
{
	// A leashing creature clears its tag. Death keeps it until NoteDeath distributes the loot.
	if (!bInCombat && Unit && !Unit->GetTagger()) LootTags.Remove(Unit);
}

void UBSNetCombatSubsystem::HandleHit(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId, bool bKilled, bool bCritical)
{
	// ApplyDamage assigns the first attacker before broadcasting this event, even on a one-hit kill.
	if (Source && Target && Target->GetCreatureSpec() && Target->GetTagger() == Source)
	{
		FLootTag& Tag = LootTags.FindOrAdd(Target);
		if (Tag.Owner.Get() != Source)
		{
			Tag.Owner = Source;
			Tag.At = GetWorld()->GetTimeSeconds();
			Target->OnCombatStateChanged.AddUniqueDynamic(this, &UBSNetCombatSubsystem::HandleTagReset);
		}
	}
	if (Source && Target && Target->IsOnlyForOne() && FBSNetTools::TestsAllowed())
	{
		// (In tests: a hero's blow or skill hurt a unit that is one hero's own. Only its own hero's ever may. Every such
		// hit under combat.hit_own_<hero>; one that did damage also by what it struck and by which skill,
		// combat.hit_own_<its name>_<the skill>_<hero>: a plain attack's is not a bolt's.)
		const FString By = FBSNetRequests::HeroCountName(Source->GetOwner());
		if (!By.IsEmpty())
		{
			FBSNetRequests::Count(*(TEXT("combat.hit_own_") + By));
			if (Amount > 0.f)
			{
				FBSNetRequests::Count(*(TEXT("combat.hit_own_") + Target->GetUnitName().Replace(TEXT(" "), TEXT("_")) + TEXT("_") + SkillId.ToString() + TEXT("_") + By));
			}
		}
	}
	if (UBSNetUnitComponent* Net = NetOf(Target))
	{
		Net->MulticastHit(Source ? Source->GetOwner() : nullptr, Amount, SkillId, static_cast<uint8>((bKilled ? 1 : 0) | (bCritical ? 2 : 0)));
	}
}

bool UBSNetCombatSubsystem::UseForTest(APawn* Hero, int32 Slot)
{
	UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
	if (!FBSNetTools::TestsAllowed() || !Unit || Unit->IsDead() || Slot < 1 || Slot > 10)
	{
		return false;
	}
	FBSSkillSpec Skill;
	Unit->GetSkillInSlot(Slot, Skill);
	const EBSSkillResult Result = Unit->UseSkillWithRoom(Slot, 0.f);
	CountSkillResult(Hero, *Unit, Skill, Result);
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: a test has the server use %s for %s: %s"), *Skill.Id.ToString(), *Unit->GetUnitName(),
		*StaticEnum<EBSSkillResult>()->GetNameStringByValue(static_cast<int64>(Result)));
	return Result == EBSSkillResult::Started;
}

void UBSNetCombatSubsystem::HandleRingPicked(const UBSCombatComponent* Source, const FBSSkillSpec& Skill, const TArray<UBSCombatComponent*>& Picked)
{
	// (Tests only, for a hero's ring, in the call that picked its targets and from the very list its blows were queued
	// for, after the ring's cap (UBSCombatComponent::ReleaseSkill):
	// - combat.ring_released_<skill>_<hero>: this skill of his reached the ring's release;
	// - combat.ring_picked_own_<hero>: each unit in that list that is one hero's own (a bystander's ring beside another
	//   hero's pack must have none: then no blow of it was queued for one);
	// - combat.ring_left_out_<skill>_<its name>_<hero>: each living unit of another faction that is one hero's own,
	//   within the skill's radius by combat's own measure (GetDistanceTo, as GetHostilesNear measures), that is not in
	//   that list: by skill, so another ring of his cannot stand in for the one a script asks about.)
	if (!Source || !FBSNetTools::TestsAllowed())
	{
		return;
	}
	const FString Who = FBSNetRequests::HeroCountName(Source->GetOwner());
	if (Who.IsEmpty())
	{
		return;
	}
	FBSNetRequests::Count(*(TEXT("combat.ring_released_") + Skill.Id.ToString() + TEXT("_") + Who));
	for (const UBSCombatComponent* Unit : Picked)
	{
		if (Unit && Unit->IsOnlyForOne())
		{
			FBSNetRequests::Count(*(TEXT("combat.ring_picked_own_") + Who));
		}
	}
	const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(Source->GetOwner());
	TArray<UBSCombatComponent*> Everyone;
	if (Combat)
	{
		Combat->GetUnits(Everyone);
	}
	for (const UBSCombatComponent* Theirs : Everyone)
	{
		if (Theirs && Theirs != Source && !Theirs->IsDead() && Theirs->GetFaction() != Source->GetFaction() && Theirs->IsOnlyForOne()
			&& !Picked.Contains(Theirs) && Source->GetDistanceTo(Theirs) <= Skill.Radius)
		{
			FBSNetRequests::Count(*(TEXT("combat.ring_left_out_") + Skill.Id.ToString() + TEXT("_") + Theirs->GetUnitName().Replace(TEXT(" "), TEXT("_")) + TEXT("_") + Who));
		}
	}
}

void UBSNetCombatSubsystem::HandleHeal(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId)
{
	if (UBSNetUnitComponent* Net = NetOf(Target))
	{
		Net->MulticastHeal(Source ? Source->GetOwner() : nullptr, Amount, SkillId);
	}
}

void UBSNetCombatSubsystem::HandleMiss(UBSCombatComponent* Source, UBSCombatComponent* Target, FName SkillId, EBSMissKind Kind)
{
	if (UBSNetUnitComponent* Net = NetOf(Source))
	{
		Net->MulticastMiss(Target ? Target->GetOwner() : nullptr, SkillId, static_cast<uint8>(Kind));
	}
}

void UBSNetCombatSubsystem::HandleGround(UBSCombatComponent* Source, FName SkillId, FVector Location, float Radius, float Seconds)
{
	if (UBSNetUnitComponent* Net = NetOf(Source))
	{
		Net->SayGround(SkillId, Location, Radius, Seconds);
	}
}
