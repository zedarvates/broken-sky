#pragma once

#include "BSWorldRuleMath.h"

namespace BSDuelMath
{
	// Consent 1 allows combat only. Consent 2 also accepts the loss of one piece of common loot.
	constexpr bool Consents(int32_t Choice, bool Drops)
	{
		return Choice == 2 || (Choice == 1 && !Drops);
	}

	constexpr bool CanFight(bool Enabled, bool Drops, int32_t First, int32_t Second,
		int32_t LowerLevel, int32_t Protection, bool InSafeArea, bool SameParty, bool FriendlyFire)
	{
		return Enabled && Consents(First, Drops) && Consents(Second, Drops) && LowerLevel > Protection
			&& !InSafeArea && (!SameParty || FriendlyFire);
	}

	constexpr int32_t KillXP(int32_t DefeatedLevel, int32_t Percent, int32_t Karma)
	{
		const int32_t Gross = BSWorldRuleMath::Reward(DefeatedLevel * 10, Percent);
		return Gross > Karma ? Gross - Karma : 0;
	}

	constexpr bool RepeatWin(double Now, double Last)
	{
		return Now - Last < 300.0;
	}

	constexpr bool OwnerPriority(double Now, double TaggedAt, int32_t Seconds)
	{
		return Seconds > 0 && TaggedAt >= 0.0 && Now >= TaggedAt && Now - TaggedAt < Seconds;
	}

	// Retain progress below the next threshold, even if a temporary cap stops level gains.
	constexpr int32_t Banked(int32_t Current, int32_t Award, int32_t Need)
	{
		const int32_t Room = Need > Current ? Need - Current - 1 : 0;
		return Award < Room ? Award : Room;
	}

	static_assert(CanFight(true, false, 1, 1, 11, 10, false, false, false));
	static_assert(!CanFight(false, false, 2, 2, 11, 10, false, false, true));
	static_assert(!CanFight(true, false, 0, 1, 11, 10, false, false, true));
	static_assert(!CanFight(true, false, 1, 0, 11, 10, false, false, true));
	static_assert(!CanFight(true, true, 1, 2, 11, 10, false, false, true));
	static_assert(!CanFight(true, true, 2, 1, 11, 10, false, false, true));
	static_assert(!CanFight(true, true, 2, 2, 10, 10, false, false, true));
	static_assert(!CanFight(true, true, 2, 2, 11, 10, true, false, true));
	static_assert(!CanFight(true, true, 2, 2, 11, 10, false, true, false));
	static_assert(CanFight(true, true, 2, 2, 11, 10, false, true, true));
	static_assert(KillXP(11, 150, 10) == 155 && KillXP(11, 0, 0) == 0 && KillXP(11, 100, 100000) == 0);
	static_assert(RepeatWin(309.9, 10.0) && !RepeatWin(310.0, 10.0));
	static_assert(OwnerPriority(69.99, 10.0, 60) && !OwnerPriority(70.0, 10.0, 60));
	static_assert(!OwnerPriority(10.0, 10.0, 0) && !OwnerPriority(10.0, -1.0, 60));
	static_assert(Banked(20, INT32_MAX, 100) == 79 && Banked(100, 10, 100) == 0 && Banked(0, 3, 0) == 0);
}
