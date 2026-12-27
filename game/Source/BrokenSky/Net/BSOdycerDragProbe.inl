// Dedicated offscreen processes only. Never assign a window position directly.
#include "BSWindowDrag.h"
#include "BSProfessions.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"

namespace BSOdycerDrag
{
	TSharedPtr<SWidget> FindPanel(TSharedRef<SWidget> Node)
	{
		if (!Node->GetVisibility().IsVisible()) return nullptr;
		if (Node->GetMetaData<FBSWindowDrag>()) return Node;
		FChildren* Children = Node->GetChildren();
		for (int32 I = Children->Num() - 1; I >= 0; --I)
			if (auto Child = FindPanel(Children->GetChildAt(I))) return Child;
		return nullptr;
	}
}

void ABSOdycerHUD::ProbeDrag(ABSOdycerMode& Game, APlayerController& PC)
{
	// One standalone world per process, one sequence per actor.
	static int32 Index = 0, Phase = 0;
	static double Next = 0., Opened = 0.;
	static FVector2f Start, Delta;
	static TWeakPtr<SWidget> Panel;
	static const TCHAR* Names[] = { TEXT("bag"), TEXT("vendor"), TEXT("party"), TEXT("faction"), TEXT("quest"),
		TEXT("inspector"), TEXT("jobs"), TEXT("market"), TEXT("rules") };
	const double Now = FPlatformTime::Seconds();
	if (Now < Next || Game.bDone || FScreenshotRequest::IsScreenshotRequested()) return;
	if (Index >= UE_ARRAY_COUNT(Names))
	{
		UE_LOG(LogTemp, Display, TEXT("DuoDrag completed"));
		Game.Finish();
		FPlatformMisc::RequestExitWithStatus(false, 0, TEXT("DuoDrag end"));
		return;
	}
	if (Game.Peers.IsEmpty() || Game.ActorId.IsEmpty() || !Game.Sequence) return;
	auto* View = GetWorld()->GetGameViewport();
	if (!View || !View->Viewport) return;
	auto Key = [&](FKey Button, bool Down)
	{
		PC.InputKey(FInputKeyEventArgs::CreateSimulated(Button, Down ? IE_Pressed : IE_Released, Down ? 1.f : 0.f));
	};
	const TCHAR* Name = Names[Index];
	const bool bCanvas = Index > 0 && Index < 5;
	const EPanel Id = bCanvas ? static_cast<EPanel>(Index) : EPanel::None;
	auto Shot = [&](const TCHAR* Suffix)
	{
		const FString Path = FPaths::Combine(FPaths::ScreenShotDir(), FString::Printf(TEXT("drag_%d_%s_%s.png"), Index, Name, Suffix));
		FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(Path), !bCanvas, false);
	};
	if (Phase == 0)
	{
		UE_LOG(LogTemp, Display, TEXT("DuoDrag open %s peers=%d sequence=%d"), Name, Game.Peers.Num(), Game.Sequence);
		if (Index == 0) Game.bBagOpen = Game.bBagRefresh = true;
		if (Index == 1) Game.bShopOpen = FVector::Dist2D(Game.Confirmed, Game.Vendor.Feet) <= 400.;
		if (Index == 2) { Game.bPartyOpen = true; Game.NextPartyPoll = 0.; }
		if (Index == 3) { Game.bFactionOpen = true; Game.NextFactionPoll = 0.; }
		if (Index == 5) { Key(EKeys::F2, true); Key(EKeys::F2, false); }
		if (Index == 6) BSProfessions::Open(GetWorld(), Game.Session, Game.NearbyRecipe());
		if (Index == 7) Game.ToggleMarket(&PC);
		if (Index == 8) Game.ToggleRules();
		Opened = Now;
		Next = Now + 1.4;
		Phase = 1;
		return;
	}
	if (Phase == 1)
	{
		bool bFound = PaintedPanels.Contains(Id) && PC.bShowMouseCursor;
		if (bCanvas && bFound) Start = PaintedPanels[Id];
		if (!bCanvas)
		{
			if (const auto Window = FSlateApplication::Get().FindWidgetWindow(View->GetGameViewportWidget().ToSharedRef()))
				Panel = BSOdycerDrag::FindPanel(Window.ToSharedRef());
			bFound = Panel.IsValid();
			if (bFound) Start = FVector2f(Panel.Pin()->GetTickSpaceGeometry().LocalToAbsolute(FVector2D::ZeroVector));
		}
		if (!bFound && Now - Opened < 7.) return;
		if (!bFound)
		{
			UE_LOG(LogTemp, Warning, TEXT("DuoDrag missing %s"), Name);
			Phase = 7;
			return;
		}
		Delta = bCanvas ? FVector2f(Index ? -110 : 92, Index == 2 || Index == 3 ? -61 : 39)
			: FVector2f(Index == 5 ? -73 : 32, 14);
		Shot(TEXT("a"));
		Next = Now + .25;
		Phase = 2;
		return;
	}
	if (Phase == 2)
	{
		if (bCanvas)
		{
			Key(EKeys::LeftMouseButton, true);
			Phase = 3;
		}
		else if (Panel.IsValid())
		{
			auto& Slate = FSlateApplication::Get();
			const auto& Geo = Panel.Pin()->GetTickSpaceGeometry();
			const FVector2D From = Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize().X * .5, 18.));
			const FVector2D To = From + FVector2D(Delta);
			const TSet<FKey> Held({EKeys::LeftMouseButton});
			const int32 Pointer = FSlateApplicationBase::CursorPointerIndex;
			Slate.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(Pointer, From, From, Held, EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
			Slate.ProcessMouseMoveEvent(FPointerEvent(Pointer, To, From, Held, EKeys::Invalid, 0.f, FModifierKeysState()));
			Slate.ProcessMouseButtonUpEvent(FPointerEvent(Pointer, To, To, TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
			Phase = 6;
			Next = Now + .4;
		}
		else Phase = 7;
		return;
	}
	if (Phase >= 3 && Phase <= 5)
	{
		const FVector2f Cursor = Start + FVector2f(90, 14) + (Phase == 3 ? FVector2f::ZeroVector : Delta);
		View->Viewport->SetMouse(FMath::RoundToInt(Cursor.X), FMath::RoundToInt(Cursor.Y));
		if (Phase == 5) { Key(EKeys::LeftMouseButton, false); Next = Now + .25; }
		++Phase;
		return;
	}
	if (Phase == 6)
	{
		const FVector2f End = bCanvas ? PaintedPanels.FindRef(Id) : Panel.IsValid()
			? FVector2f(Panel.Pin()->GetTickSpaceGeometry().LocalToAbsolute(FVector2D::ZeroVector)) : Start;
		const FVector2f Shift = End - Start;
		const bool bOK = Shift.Equals(Delta, 2.f) && HeldPanel == EPanel::None && (bCanvas || (Panel.IsValid() && !Panel.Pin()->HasMouseCapture()));
		UE_LOG(LogTemp, Display, TEXT("DuoDrag %s %s delta=%.1f,%.1f peers=%d sequence=%d shop=%d"), Name,
			bOK ? TEXT("PASS") : TEXT("CHECK"), Shift.X, Shift.Y, Game.Peers.Num(), Game.Sequence, Game.bShopOpen);
		Shot(TEXT("b"));
		Next = Now + .4;
		Phase = 7;
		return;
	}
	if (Index == 1) Game.bShopOpen = false;
	if (Index == 2) Game.bPartyOpen = false;
	if (Index == 3) Game.bFactionOpen = false;
	if (Index == 4) Game.bBagOpen = false;
	if (Index == 5) Game.CloseInspector();
	if (Index == 6) BSProfessions::Close(GetWorld());
	if (Index == 7 && Game.MarketWidget) Game.ToggleMarket(&PC);
	if (Index == 8) Game.CloseRules();
	Panel.Reset();
	Phase = 0;
	Next = Now + (++Index == UE_ARRAY_COUNT(Names) ? 18. : .35);
}
