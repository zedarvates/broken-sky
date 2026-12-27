#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSNet.h"
#include "BSRuneSubsystem.h"
#include "BSText.h"
#include "GameFramework/Pawn.h"

namespace
{
	int32 StatusPercent(float Factor)
	{
		return FMath::RoundToInt(FMath::Abs(Factor - 1.f) * 100.f);
	}
}

void UBSCombatComponent::GetStatuses(TArray<FBSCombatStatusView>& Out) const
{
	Out.Reset();
	// The stone's clock runs while dead and while logged out. Keep its exact expiry and the existing tooltip.
	const APawn* Hero = !bCreature ? Cast<APawn>(GetOwner()) : nullptr;
	if (const UBSRuneSubsystem* Runes = Hero ? UBSRuneSubsystem::Get(Hero) : nullptr)
	{
		TArray<FBSRuneBlessingView> Gifts;
		Runes->GetBlessings(Hero, Gifts);
		for (const FBSRuneBlessingView& Gift : Gifts)
		{
			if (!Gift.Spec)
			{
				continue;
			}
			FBSCombatStatusView& Row = Out.AddDefaulted_GetRef();
			Row.Kind = Gift.Kind;
			Row.Name = FBSText::Tr(Gift.Spec->Name);
			Row.Does = FBSText::Tr(Gift.Spec->Line);
			Row.Icon = Gift.Spec->Icon;
			Row.Colour = FLinearColor(Gift.Spec->Colour);
			Row.SecondsLeft = Gift.SecondsLeft;
			Row.SecondsTotal = Gift.SecondsTotal;
			Row.bBlessing = true;
			Row.bHarmful = Gift.Spec->Stat == TEXT("haze");
		}
	}
	if (bDead)
	{
		return;
	}

	const bool bJoined = FBSNet::IsJoinedClient(GetWorld());
	auto Add = [&Out, bJoined](FName Kind, const FStatusSource& Source, float Left, bool bHarmful, FColor Colour,
		const FString& Name, const FString& Does, bool bFlag = true)
	{
		FBSCombatStatusView& Row = Out.AddDefaulted_GetRef();
		Row.Kind = Kind;
		Row.SkillId = Source.Skill;
		Row.Name = FBSText::Tr(Name);
		Row.Does = Does;
		Row.bHarmful = bHarmful;
		Row.Colour = FLinearColor(Colour);
		if (!(bJoined && bFlag))
		{
			Row.SecondsLeft = Left;
			Row.SecondsTotal = Source.Total;
		}
	};

	const FColor Gold(255, 193, 64), Ice(86, 197, 255), Rose(255, 99, 74), Violet(191, 131, 255);
	if (StunLeft > 0.f)
	{
		Add(TEXT("stun"), StunSource, StunLeft, true, Gold, BSLOC("Stunned"), FBSText::Tr(BSLOC("Cannot move or act.")));
	}
	if (RootLeft > 0.f)
	{
		Add(TEXT("root"), RootSource, RootLeft, true, Ice, BSLOC("Rooted"), FBSText::Tr(BSLOC("Cannot move.")));
	}
	else if (HoldGuardLeft > 0.f)
	{
		Add(TEXT("immune"), RootSource, HoldGuardLeft, false, Ice, BSLOC("Free footing"), FBSText::Tr(BSLOC("Cannot be rooted again yet.")));
	}
	if (SlowLeft > 0.f && (bJoined || SlowShare < 1.f))
	{
		Add(TEXT("slow"), SlowSource, SlowLeft, true, Violet, BSLOC("Slowed"),
			SlowShare >= 1.f ? FBSText::Tr(BSLOC("Moves more slowly.")) : BSFMT("Movement speed -{Percent}%.", { TEXT("Percent"), StatusPercent(SlowShare) }));
	}
	if (GuardLeft > 0.f)
	{
		Add(TEXT("guard"), GuardSource, GuardLeft, false, Ice, BSLOC("Guarded"),
			bJoined ? FBSText::Tr(BSLOC("Takes less damage.")) : BSFMT("Damage taken -{Percent}%.", { TEXT("Percent"), StatusPercent(GuardMultiplier) }));
	}
	if (GetAbsorb() > 0.f)
	{
		Add(TEXT("absorb"), WardSource, AbsorbSecondsLeft, false, Gold, BSLOC("Ward"),
			BSFMT("Soaks up the next {Points} damage", { TEXT("Points"), FMath::RoundToInt(AbsorbLeft) }));
		// The server sends rounded points as State.Absorb. Only the expiry on a joined client is a flag.
		Out.Last().Points = FMath::RoundToInt(AbsorbLeft);
	}
	if (DamageBuffLeft > 0.f)
	{
		Add(TEXT("damage"), DamageSource, DamageBuffLeft, false, Rose, BSLOC("Increased damage"),
			BSFMT("Damage dealt +{Percent}%.", { TEXT("Percent"), StatusPercent(DamageBuffMultiplier) }), false);
	}
	if (MarkLeft > 0.f && RootLeft > 0.f)
	{
		Add(TEXT("mark"), RootSource, MarkLeft, true, Rose, BSLOC("Marked"),
			BSFMT("Damage taken +{Percent}%.", { TEXT("Percent"), StatusPercent(MarkMultiplier) }));
	}
	for (const TPair<FName, FArmedUse>& Use : ArmedUses)
	{
		const FBSSkillSpec* Skill = FindSkillById(Use.Key);
		if (Use.Value.Left > 0.f && Skill)
		{
			const FBSEmpowerRule* Rule = EmpowerRules.FindByPredicate([&Use](const FBSEmpowerRule& Each) { return Each.Next == Use.Key; });
			const FString How = Use.Value.CastTime == 0.f
				? FBSText::Tr(BSLOC("The next use is instant."))
				: BSFMT("Next hit +{Percent}%.", { TEXT("Percent"), StatusPercent(Use.Value.DamageMultiplier) });
			Add(TEXT("empower"), { Use.Key, Rule ? Rule->WithinSeconds : 0.f }, Use.Value.Left, false, Gold, Skill->Name, How, false);
		}
	}
	if (const UBSCombatSubsystem* Combat = GetCombat())
	{
		Combat->AppendGroundStatuses(*this, Out);
	}
}

void UBSCombatSubsystem::ShowCircle(UBSCombatComponent* Source, FName SkillId, FVector Location, float Radius, float Seconds)
{
	const FBSSkillSpec* Skill = Source ? Source->FindSkillById(SkillId) : nullptr;
	if (!Skill && Source)
	{
		if (const FBSClassSpec* Class = GetData().FindClass(Source->GetClassId()))
		{
			Skill = Class->Skills.FindByPredicate([SkillId](const FBSSkillSpec& Each) { return Each.Id == SkillId; });
		}
	}
	if (!Skill || Seconds <= 0.f || Radius <= 0.f)
	{
		return;
	}
	FGroundEffect Shown;
	Shown.Source = Source;
	Shown.Skill = *Skill;
	Shown.Skill.Radius = Radius;
	if (Skill->LingerSeconds > 0.f)
	{
		Shown.Skill.DamagePerSecond = Skill->LingerDamagePerSecond;
		Shown.Skill.HealPerSecond = 0.f;
		Shown.Skill.BuffSeconds = Skill->LingerSeconds;
	}
	Shown.Location = Location;
	// SayGround already sends a server end time. MulticastGround subtracts the transit time before this event.
	Shown.Left = Seconds;
	ShownCircles.Add(MoveTemp(Shown));
}

void UBSCombatSubsystem::AppendGroundStatuses(const UBSCombatComponent& Unit, TArray<FBSCombatStatusView>& Out) const
{
	const TArray<FGroundEffect>& Fields = FBSNet::IsJoinedClient(GetWorld()) ? ShownCircles : GroundEffects;
	for (const FGroundEffect& Field : Fields)
	{
		const UBSCombatComponent* Source = Field.Source.Get();
		if (!Source || Field.UntilImpact > 0.f || Field.Left <= 0.f || FVector::DistSquared2D(Unit.GetUnitLocation(), Field.Location) > FMath::Square(static_cast<double>(Field.Skill.Radius)))
		{
			continue;
		}
		const bool bFriend = Unit.GetFaction() == Source->GetFaction() && !Source->IsHostileTo(&Unit);
		if (bFriend ? Field.Skill.HealPerSecond <= 0.f :
			(!Source->IsHostileTo(&Unit) || (Unit.GetFaction() == EBSFaction::Neutral && !Unit.IsInCombat()) || Field.Skill.DamagePerSecond <= 0.f))
		{
			continue;
		}
		const FName Kind(bFriend ? TEXT("healing") : TEXT("burn"));
		FBSCombatStatusView* Existing = Out.FindByPredicate([&](const FBSCombatStatusView& V) { return V.Kind == Kind && V.SkillId == Field.Skill.Id; });
		if (Existing && Existing->SecondsLeft >= Field.Left)
		{
			continue;
		}
		FBSCombatStatusView& Row = Existing ? *Existing : Out.AddDefaulted_GetRef();
		Row.Kind = Kind;
		Row.SkillId = Field.Skill.Id;
		Row.Name = FBSText::Tr(Field.Skill.Name);
		Row.Does = FBSText::Tr(bFriend ? BSLOC("Heals each second while inside.") : BSLOC("Takes damage each second while inside."));
		Row.Colour = FLinearColor(bFriend ? FColor(130, 245, 145) : FColor(255, 129, 53));
		Row.SecondsLeft = Field.Left;
		Row.SecondsTotal = Field.Skill.BuffSeconds;
		Row.bHarmful = !bFriend;
	}
}
