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
    TSharedPtr<struct FCaldeiraView> Instance;
    void EnterInstance(APlayerController* PC, const FString& Url);
    bool InDungeon() const;
    void UpdateInstance(const FString& Command);
    void Close();
    bool Place(const FVector& Site);
    void Loaded();
    void Probe();
    TWeakPtr<class SWebBrowser> Embedded;
    FString PanelKey;
    FString LastCommand;
    double NextProbe = 0;
    bool bOnline = false;
    bool bProbeOpen = false;
    void Open(APlayerController* PC);
    TWeakObjectPtr<class AStaticMeshActor> Stone;
    TWeakObjectPtr<APlayerController> OwnerPC;
    TSharedPtr<class SWidget> Panel;
    bool OldCursor = false;
    double NextTry = 0;
};
