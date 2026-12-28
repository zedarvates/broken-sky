#pragma once

#include "CoreMinimal.h"

class ASkeletalMeshActor;
class UProceduralMeshComponent;

// One instance per visible passenger. The immutable flight bake is shared.
struct FBSGriffon
{
	bool Fly(ASkeletalMeshActor& Rider, const FVector& Goal, double RouteX, double LocalTime, float Dt);
	void Clear();

private:
	TWeakObjectPtr<UProceduralMeshComponent> Body;
	TWeakObjectPtr<ASkeletalMeshActor> Passenger;
	int32 Frame = INDEX_NONE;
	double Seconds = 0.;
	double PreviousX = 0.;
	bool bReverse = false;
};
