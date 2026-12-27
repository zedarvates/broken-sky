#pragma once

#include <stdint.h>

namespace BSWorldRuleMath
{
	// Keep the encounter bounded even in a crowded public camp.
	constexpr float PopulationScale(int32_t Players)
	{
		return Players <= 1 ? 1.f : Players >= 41 ? 5.f : float(Players + 9) / 10.f;
	}

	constexpr float BossPower(float HealthShare, bool Phases, float FightSeconds, int32_t EnrageSeconds)
	{
		const float Phase = !Phases ? 1.f : HealthShare <= 0.33f ? 1.5f : HealthShare <= 0.66f ? 1.25f : 1.f;
		return EnrageSeconds > 0 && FightSeconds >= EnrageSeconds ? Phase * 2.f : Phase;
	}

	static_assert(PopulationScale(0) == 1.f && PopulationScale(6) == 1.5f && PopulationScale(90) == 5.f);
	static_assert(BossPower(0.33f, false, 700.f, 0) == 1.f && BossPower(0.66f, true, 599.f, 600) == 1.25f);
	static_assert(BossPower(0.33f, true, 600.f, 600) == 3.f && BossPower(1.f, true, 0.f, 600) == 1.f);

	// Round rewards once, keeping the intermediate wide even for a large grant.
	constexpr int32_t Reward(int32_t Base, int32_t Percent, int32_t Refund = 0)
	{
		const int64_t Earned = Base > 0 && Percent > 0 ? (int64_t(Base) * Percent + 50) / 100 : 0;
		const int64_t Total = Earned + Refund;
		return Total > INT32_MAX ? INT32_MAX : int32_t(Total);
	}

	// Tax each unit, so splitting a stack never changes the price. Round the fee up.
	constexpr int32_t BuyPrice(int32_t Base, int32_t Tax)
	{
		const int64_t Price = Base + (int64_t(Base) * Tax + 99) / 100;
		return Price > INT32_MAX ? INT32_MAX : int32_t(Price);
	}

	constexpr int32_t SellPrice(int32_t Base, int32_t Tax)
	{
		return Tax >= 100 ? 0 : int32_t(int64_t(Base) * (100 - Tax) / 100);
	}

	static_assert(Reward(51, 150) == 77 && Reward(20, 0, 7) == 7 && Reward(INT32_MAX, 200) == INT32_MAX);
	static_assert(BuyPrice(11, 10) == 13 && BuyPrice(INT32_MAX, 100) == INT32_MAX);
	static_assert(SellPrice(11, 10) == 9 && SellPrice(100, 100) == 0 && SellPrice(0, 10) == 0);
}
