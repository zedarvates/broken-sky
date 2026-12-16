#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "BSOdycerHUD.generated.h"

/** Presentation only. All quest state comes from the latest Zig reply. */
UCLASS()
class BROKENSKY_API ABSOdycerHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;

private:
	int32 Captured = 0;
};
