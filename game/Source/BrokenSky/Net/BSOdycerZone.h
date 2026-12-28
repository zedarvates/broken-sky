#pragma once

#include "CoreMinimal.h"
#include "BSOdycerTransit.h"

class UWorld;

// Keep the transport in relative centimetres (Zig Z, X, Y). Only the view
// projects into the authored map. Test directions never supply a position.
struct FBSOdycerZone
{
	TSharedPtr<class FBSOdycerHousing> Housing;
	FBSOdycerTransit Transit;
	bool Start(UWorld* World, int32 Direction, bool bWelcome);
	FVector Project(FVector Relative) const;
	bool Next(const FVector& Confirmed, int32& X, int32& Z, bool& bTalk);
	bool UpdateView(UWorld* World, const FVector& Display, const TMap<FString, FVector>& Peers, float DeltaTime);
	void SyncContact(UWorld* World, int32 Index, const FString& ActorId, const FVector& Point);
	struct FCreature
	{
		FVector Feet = FVector::ZeroVector;
		uint32 Health = 0, Maximum = 0;
		uint16 Level = 0;
	};
	bool SyncCreatures(UWorld* World, TMap<FString, FCreature>&& Snapshot);
	FVector CreatureViewPoint(const FString& Id, const FVector& Feet) const;
	const TMap<FString, FCreature>& GetCreatures() const { return Creatures; }
	void SetPrimaryWeapon(FName ClassId);
	void ShowPrimary(const FVector& Target);
	void ShowRuneImpact(const FVector& Target);
	void ClearView();
	double PreviewStart = 0.;
	bool bLoaded = false;

private:
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	FString LyraActor;
	bool bLocalLyra = false;
	bool bPartyReplay = false;
	double ReplayStart = 0.;
	int32 ReplayFrame = 0;
#endif
	struct FView
	{
		TWeakObjectPtr<class ASkeletalMeshActor> Model;
		double LastMove = -1.;
		FBSOdycerTransit::FSeat Seat;
		bool bWalking = false;
	};
	TMap<FString, FView> Views;
	TMap<FString, FCreature> Creatures;
	TMap<FString, TWeakObjectPtr<class ASkeletalMeshActor>> CreatureModels;
	TStrongObjectPtr<class USkeletalMesh> StoneBody;
	TStrongObjectPtr<class UAnimSequence> StoneIdle;
	TWeakObjectPtr<class ASkeletalMeshActor> Contacts[3];
	FString ContactIds[3];
	TStrongObjectPtr<class UAnimSequence> Idle, Walk, PrimaryClip;
	TWeakObjectPtr<class UStaticMeshComponent> Weapon, OffWeapon;
	FName WeaponClass = NAME_None;
	double ShotEnd = 0.;
	TStrongObjectPtr<class USkeletalMesh> Body;
	TArray<FIntPoint> Route;
	int32 Cursor = 0;
	int32 QuestStop = INDEX_NONE;
};
