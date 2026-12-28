#pragma once

#include "CoreMinimal.h"

// Presentation of the last accepted D7 snapshot. Never predict a clear, payout or revive.
struct FBSOdycerDawn
{
	FString Phase;
	int32 Seconds = 0, Wipes = 0, Lit = 0, Progress = 0, Slot = 0, Ready = 0;
	bool bEligible = false, bPaid = false, bBlocked = false;
	bool bHolding = false;

	bool Sanctuary() const
	{
		return Phase == TEXT("keeper") || Phase == TEXT("shield") || Phase == TEXT("frenzy") || Phase == TEXT("chest");
	}

	FString Title(bool Fr) const
	{
		const TCHAR* Place = Sanctuary() ? (Fr ? TEXT("II   Sanctuaire") : TEXT("II   Sanctuary"))
			: (Fr ? TEXT("I   Vestibule") : TEXT("I   Vestibule"));
		return FString::Printf(TEXT("%s      %02d:%02d      %s %d"), Place, Seconds/60, Seconds%60,
			Fr ? TEXT("Essai") : TEXT("Attempt"), Wipes+1);
	}

	FString Hint(bool Fr) const
	{
		if (Phase == TEXT("waiting"))
			return FString::Printf(TEXT("%s   %d/4     [K] %s"), Fr ? TEXT("En attente du groupe") : TEXT("Waiting for party"),
				FMath::CountBits(uint32(Ready)), Fr ? TEXT("Quitter") : TEXT("Leave"));
		if (Phase == TEXT("gate"))
		{
			if (Ready != 15) return Fr ? TEXT("Porte ouverte · En attente du groupe   [K] Sortir") : TEXT("Gate open · Waiting for party   [K] Leave");
			return Fr ? TEXT("[E] Franchir la porte en groupe     [K] Sortir") : TEXT("[E] Enter as a party     [K] Leave");
		}
		if (Phase == TEXT("chest"))
		{
			if (bBlocked) return Fr ? TEXT("Butin en attente · Vérifiez le sac et réessayez [E]") : TEXT("Loot pending · Check bag and retry [E]");
			if (!bEligible) return Fr ? TEXT("Participation insuffisante     [K] Sortir") : TEXT("No contribution     [K] Leave");
			if (bPaid) return Fr ? TEXT("Équipement reçu     [K] Retour au monde") : TEXT("Gear received     [K] Return to world");
			return Fr ? TEXT("[E] Ouvrir le coffre     [K] Récupérer et sortir") : TEXT("[E] Open chest     [K] Collect and leave");
		}
		if (Phase == TEXT("shield"))
			return FString::Printf(TEXT("%s   %d/2    %.1f / 5 s   [R] %s"),
				Fr ? TEXT("Maintenez [E] aux deux braseros") : TEXT("Hold [E] at both braziers"),
				FMath::CountBits(uint32(Lit)), Progress/1000., Fr ? TEXT("Relever") : TEXT("Revive"));
		if (Phase == TEXT("frenzy"))
			return Fr ? TEXT("Frénésie !    [Espace] Attaquer    [R] Relever    [K] Sortir") : TEXT("Frenzy!    [Space] Attack    [R] Revive    [K] Leave");
		return Fr ? TEXT("Flèches    [Espace] Attaquer    [R] Relever    [K] Sortir") : TEXT("Arrows    [Space] Attack    [R] Revive    [K] Leave");
	}
};
