#pragma once

// A hint only. Zig still checks visibility, line of sight, life state and the transaction.
namespace BSOdycerMarket
{
	constexpr bool InReach(double DistanceCm)
	{
		return DistanceCm >= 0. && DistanceCm <= 300.;
	}

	// A purchase requires an offer, never a selected inventory row.
	constexpr int OfferIndex(int Pressed, int Count)
	{
		return Pressed >= 0 && Pressed < Count ? Pressed : -1;
	}

	static_assert(InReach(300.) && !InReach(300.01) && !InReach(-1.));
	static_assert(OfferIndex(0, 3) == 0 && OfferIndex(2, 3) == 2);
	static_assert(OfferIndex(0, 0) == -1 && OfferIndex(2, 2) == -1 && OfferIndex(-1, 3) == -1);
}
