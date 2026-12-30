#pragma once

#include "CoreMinimal.h"

// Presentation of the last accepted D7 snapshot. Never predict a clear, payout or revive.
struct FBSOdycerDawn
{
	FString Phase;
	int32 Seconds = 0, Wipes = 0, Lit = 0, Progress = 0, Slot = 0, Ready = 0;
	bool bEligible = false, bPaid = false, bBlocked = false;
	bool bHolding = false, bChestRequested = false;
	bool bCompanion = false, bNear = false, bSuppressed = false, bHadCursor = false;
	bool bInviteNPC = false, bPartyCursor = false;
	FString Selected, Primary, QueuedTarget;
	double NextRoster = 0., QueueUntil = 0., ShotUntil = 0.;
	int32 LastShot = 0;
	static const FString& CompanionId()
	{
		static const FString Id(TEXT("18446744073709551615"));
		return Id;
	}
	TSharedPtr<class SWidget> Dialog;
	TSharedPtr<int32> Answer;
	TWeakObjectPtr<class UNiagaraComponent> Portal;
	static FVector ExitFeet() { return FVector(-145., -160., 0.) * 1.65 + FVector(0., 0., 12000.); }
	void Prompt(class APlayerController& PC, const FString& Title, const FString& Body, const FString& Confirm, bool Fr);
	void Close(class APlayerController& PC);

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
			if (bNear) return Fr ? TEXT("[E] Portail · Retour dans la vallée") : TEXT("[E] Portal · Return to the valley");
			if (bPaid || !bEligible) return Fr ? TEXT("Approchez du portail lumineux à gauche") : TEXT("Approach the glowing portal on the left");
			return Fr ? TEXT("[E] Coffre · Rejoignez le portail à gauche") : TEXT("[E] Chest · Walk to the portal on the left");
		}
		const TCHAR* Revive = Fr ? TEXT("Relever") : TEXT("Revive");
		if (Phase == TEXT("shield"))
			return FString::Printf(TEXT("[1] %s    [E] %s %d/2    %.1f / 5 s   [R] %s"),
				*Primary, Fr ? TEXT("Braseros") : TEXT("Braziers"), FMath::CountBits(uint32(Lit)), Progress/1000., Revive);
		const TCHAR* Status = Phase == TEXT("frenzy") ? (Fr ? TEXT("Frénésie !") : TEXT("Frenzy!")) : (Fr ? TEXT("Flèches") : TEXT("Arrows"));
		return FString::Printf(TEXT("%s  [1] %s    [R] %s    [K] %s"), Status, *Primary, Revive, Fr ? TEXT("Sortir") : TEXT("Leave"));
	}
};
