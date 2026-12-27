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

	// The legacy Dawnglade windows are drawn on the canvas, outside Slate.
	enum class EPanel : uint8 { Bag, Vendor, Party, Faction, Quest, None };
	TMap<EPanel, FVector2f> Positions;
	EPanel HeldPanel = EPanel::None;
	FVector2f Grab = FVector2f::ZeroVector;
	bool bPanelCursor = false;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	void ProbeDrag(class ABSOdycerMode& Game, APlayerController& PC);
	TMap<EPanel, FVector2f> PaintedPanels;
#endif
};
