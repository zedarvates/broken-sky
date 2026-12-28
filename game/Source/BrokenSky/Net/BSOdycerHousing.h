#pragma once

#include "CoreMinimal.h"
#include "Tickable.h"

class AActor;
class APlayerController;
class STextBlock;
struct FBSOdycerZone;
struct FBSNetAnswer;

/** One scene per Sky client. During portal travel the public input loop is
 * suspended, while this object continues receiving authoritative room steps. */
class FBSOdycerHousing final : public FTickableGameObject, public TSharedFromThis<FBSOdycerHousing>
{
public:
    FBSOdycerHousing(AActor& Mode, APlayerController& PC, FBSOdycerZone& InZone, const FString& Key,
        TFunction<bool()> Live, TFunction<void()> Lost);
    virtual ~FBSOdycerHousing() override;
    bool Input(const FVector& Confirmed, bool bFree, bool bPending, double Now);
    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;
    virtual UWorld* GetTickableGameObjectWorld() const override;

private:
    void Send(const FString& Verb);
    void Receive(const FBSNetAnswer& Reply);
    void Resume();
    void Notice(const TCHAR* Fr, const TCHAR* En);
    bool Build(bool bInterior);
    void Clear(TArray<TWeakObjectPtr<AActor>>& Pieces);
    void ClearDecor();
    bool ReadDecor(const FBSNetAnswer& Reply);
    void RefreshDecor(const FString& Result = FString());
    void SelectPiece(int32 Direction);
    bool EditInput();
    void ShowGuests(const FString& Result = FString());
    bool GuestInput();
    bool PlanInput();
    void ShowPlan();
    void ReadPlan(const FBSNetAnswer& Reply);
    bool RebuildArea();
    int32 Area = 0, Theme = 0, Choice = 0, Areas = 1, Level = 1, Project = 0, Duration = 0;
    uint32 PlanRevision = 0;
    double Due = 0., NextCountdown = 0.;
    bool bPlan = false, bConfirmBuild = false, bExtensions = false, bGarden = false;
    bool bHelp = false, bOffline = false, bHostPresent = false;
    int32 SecondsLeft = 0;
    FString PlanResult;
    void ShowInvitation(bool bNear, double Now);
    struct FGuestRow { int64 Id; FString Name, State; };
    TArray<FGuestRow> Guests;
    TMap<FString, FVector> RoomPeers;
    FString HostName, QueuedVisit;
    int64 Ticket = 0, NextPage = 0;
    int32 GuestIndex = 0, GuestLimit = 0;
    double PollAt = 0., OfferUntil = 0.;
    bool bGuest = false, bGuestMenu = false, bDirect = false, bGate = false;
    TMap<int32, FIntVector> Layout;
    TSet<int32> Elsewhere;
    TMap<int32, TWeakObjectPtr<AActor>> Furniture;
    TWeakObjectPtr<AActor> Highlight;
    FIntVector Preview = FIntVector::ZeroValue;
    int32 Selected = 0, Limit = 0;
    uint32 Revision = 0;
    bool bEditing = false, bStorage = false, bPreview = false;
    TWeakObjectPtr<AActor> Owner, PreviousCamera, RoomCamera;
    TWeakObjectPtr<APlayerController> Player;
    TArray<TWeakObjectPtr<AActor>> Door, Room;
    TSharedPtr<class SWidget> Overlay;
    TSharedPtr<STextBlock> Label;
    FBSOdycerZone& Zone;
    FString Session;
    TFunction<bool()> IsLive;
    TFunction<void()> OnLost;
    FVector Threshold = FVector::ZeroVector, ReturnPoint = FVector::ZeroVector;
    FVector Target = FVector::ZeroVector, Feet = FVector::ZeroVector;
    double Next = 0., RetryUntil = 0., ConfirmUntil = 0., MessageUntil = 0.;
    bool bBusy = false, bQueued = false, bPaused = false, bInside = false;
    bool bExit = false, bHadHUD = false, bRecover = false, bDisabled = false;
};
