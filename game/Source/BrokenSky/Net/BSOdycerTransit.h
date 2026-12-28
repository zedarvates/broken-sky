#pragma once

#include "CoreMinimal.h"
#include "BSGriffon.h"

class AHUD;
class ASkeletalMeshActor;
class FJsonObject;
class SWidget;
struct FBSTransitDialog;

// Per world view. Boarding is sent once on the next sequenced movement request.
struct FBSOdycerTransit
{
	bool Read(const FJsonObject& Body);
	bool Talk(APlayerController& PC, bool Hegga, bool Maera, bool Alder);
	void Close();
	bool Input(APlayerController& PC, bool bFree);
	void Write(FJsonObject& Request);
	void Draw(AHUD& HUD, float Width, float Height, float Scale) const;
	bool Flying() const { return Kind == 1; }
	bool Riding() const { return Kind != 0; }
	bool InTransit(const FString& Id) const { return Id.IsEmpty() ? Riding() : Mounts.FindRef(Id) != 0; }

	struct FSeat
	{
		FBSGriffon Griffon;
		TWeakObjectPtr<ASkeletalMeshActor> Horse;
		int32 Current = 0;
		void Clear();
	};
	bool Place(FSeat& Seat, const FString& Id, ASkeletalMeshActor& Model, const FVector& Goal, double RouteX, float Dt) const;
	bool bArrived = false;

private:
	bool Available(int32 Stop) const;
	int32 Duration(int32 From, int32 To) const;
	int32 Price(int32 From, int32 To) const;
	TMap<FString, int32> Mounts;
	int32 Post = 0, Known = 0, Kind = 0, Origin = 0, Target = 0, Left = 0;
	int32 Air = 0, Road = 0, FlightMs = 0, RideMs = 0;
	int32 Queued = 0, Notice = 0, ArrivalPost = 0;
	FString Silver;
	TSharedPtr<FBSTransitDialog> Dialog;
	TSharedPtr<SWidget> Window;
	TWeakObjectPtr<APlayerController> Controller;
	double Until = 0.;
	bool bCursor = false, bWaiting = false;
};
