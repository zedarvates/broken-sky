#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "StoneSubsystem.generated.h"

UCLASS()
class UCaldeiraStoneSubsystem final : public UTickableWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void Tick(float DeltaTime) override;
    virtual void Deinitialize() override;
    virtual TStatId GetStatId() const override;
private:
    void Close();
    bool Place();
    void Open(APlayerController* PC);
    TWeakObjectPtr<class AStaticMeshActor> Stone;
    TWeakObjectPtr<APlayerController> OwnerPC;
    TSharedPtr<class SWidget> Panel;
    bool OldCursor = false;
    double NextTry = 0;
};
