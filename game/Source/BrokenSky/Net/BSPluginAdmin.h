#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSPluginAdmin.generated.h"

class SWidget;

/** Read-only snapshot. No package bytes or management commands cross the network. */
UCLASS()
class BROKENSKY_API UBSPluginAdmin : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	void Toggle(bool bRunningScript);

private:
	void Show(int32 Limit, int32 Gap, bool bPreview, const FString& ExtraAddons = FString());
	void Close();

	TSet<FString> Grants;
	TSharedPtr<SWidget> Window;
	double PendingUntil = 0.0;
};
