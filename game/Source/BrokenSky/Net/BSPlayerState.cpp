#include "BSPlayerState.h"
#include "Engine/World.h"
#include "BSGameState.h"
#include "BSNet.h"
#include "Net/UnrealNetwork.h"

void ABSPlayerState::RefreshMana()
{
	if (!HasAuthority()) return;
	const double Now = GetWorld()->GetTimeSeconds();
	const int32 Rate = ABSGameState::Rule(this, TEXT("mana"), 0);
	if (!Rate) SpellMana = 100.f;
	else if (ManaUpdatedAt >= 0.) SpellMana = FMath::Min(100.f, SpellMana + float(FMath::Max(0., Now - ManaUpdatedAt) * Rate / 10.));
	ManaUpdatedAt = Now;
}

void ABSPlayerState::SetHero(const FBSHeroIdentity& Checked)
{
	if (!HasAuthority())
	{
		return;
	}
	Hero = Checked;
	// The flag for "the one hero a person plays on this machine" is each machine's own.
	Hero.bIsPlayer = false;
	HeroSerial = HeroSerial == 255 ? 1 : HeroSerial + 1;
	if (!FBSNet::IsSinglePlayer(GetWorld()))
	{
		SetPlayerName(Hero.Name);   // (what the engine shows and sends as his name: never what his client came with)
	}
	ForceNetUpdate();
}

void ABSPlayerState::SetGroupPart(EBSPartyPart Part)
{
	if (HasAuthority() && GroupPart != static_cast<uint8>(Part))
	{
		GroupPart = static_cast<uint8>(Part);
		ForceNetUpdate();
	}
}

void ABSPlayerState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	// His id is his own business. Without an online service it holds his computer's name, and the engine sends every
	// player's to everyone (piece X, 13 Dec 2026).
	ResetReplicatedLifetimeProperty(StaticClass(), APlayerState::StaticClass(), FName(TEXT("UniqueId")), COND_OwnerOnly, OutLifetimeProps);
	DOREPLIFETIME(ABSPlayerState, Hero);
	DOREPLIFETIME_CONDITION(ABSPlayerState, RestedBonus, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ABSPlayerState, SpellMana, COND_OwnerOnly);
	DOREPLIFETIME(ABSPlayerState, HeroSerial);
	DOREPLIFETIME(ABSPlayerState, GroupPart);
}
