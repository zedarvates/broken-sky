#pragma once

#include "CoreMinimal.h"

class UWorld;

// Keep the transport in relative centimetres (Zig Z, X, Y). Only the view
// projects into the authored map. Test directions never supply a position.
struct FBSOdycerZone
{
	bool Start(UWorld* World, int32 Direction, bool bWelcome);
	FVector Project(FVector Relative) const;
	bool Next(const FVector& Confirmed, int32& X, int32& Z, bool& bTalk);
	bool UpdateView(UWorld* World, const FVector& Display, const TMap<FString, FVector>& Peers, float DeltaTime);
	void SyncContact(UWorld* World, int32 Index, const FString& ActorId, const FVector& Point);
	void ClearView();
	double PreviewStart = 0.;
	bool bLoaded = false;

private:
	struct FView
	{
		TWeakObjectPtr<class ASkeletalMeshActor> Model;
		double LastMove = -1.;
		bool bWalking = false;
	};
	TMap<FString, FView> Views;
	TWeakObjectPtr<class ASkeletalMeshActor> Contacts[2];
	FString ContactIds[2];
	TStrongObjectPtr<class UAnimSequence> Idle, Walk;
	TStrongObjectPtr<class USkeletalMesh> Body;
	TArray<FIntPoint> Route;
	int32 Cursor = 0;
};
