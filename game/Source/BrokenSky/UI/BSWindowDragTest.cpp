// Standalone visual tests only. Route ordinary pointer events through Slate, then
// measure the painted child or modal after layout, never the requested offset.
#include "BSWindowDrag.h"

#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
#include "BSUISubsystem.h"
#include "SBSHud.h"
#include "BSProfessions.h"
#include "BSDemonSubsystem.h"
#include "BSQuestSubsystem.h"
#include "BSUIGroupPanel.h"
#include "BSNetP2PTrade.h"
#include "BSPluginAdmin.h"
#include "BrokenSky.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"

namespace BSWindowTest
{
	bool Enabled(const UWorld* World)
	{
		return World && World->GetNetMode() == NM_Standalone && FParse::Param(FCommandLine::Get(), TEXT("BSDragFixtures"));
	}

	void Fixture(const TArray<FString>& Args, UWorld* World)
	{
		if (!Enabled(World) || Args.IsEmpty()) return;
		auto* UI = UBSUISubsystem::Get(World);
		auto* Quests = UBSQuestSubsystem::Get(World);
		if (!UI || !Quests) return;
		const FString& Kind = Args[0];
		if (Kind == TEXT("mail")) UI->SetMailOpen(true);
		else if (Kind == TEXT("pictures")) UI->OpenPictures(TEXT("it_treasure_map"));
		else if (Kind == TEXT("market")) UI->ShowMarket(true);
		else if (Kind == TEXT("board")) Quests->OpenBoard(TEXT("bd_dawnglade"));
		else if (Kind == TEXT("guild"))
		{
			const auto* PC = World->GetFirstPlayerController();
			if (PC && PC->GetPawn()) Quests->OpenGuildBookAt(PC->GetPawn()->GetActorLocation());
		}
		else if (Kind == TEXT("riddle"))
		{
			if (auto* Demon = UBSDemonSubsystem::Get(World)) Demon->OpenRiddle();
		}
		else if (Kind == TEXT("mount")) Quests->ShowMountsForDragTest();
		else if (Kind == TEXT("hoverchat") && UI->GetRoot() && UI->GetRoot()->GetChat())
		{
			const auto& Geo = UI->GetRoot()->GetChat()->GetTickSpaceGeometry();
			const FVector2D To = Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize()) * .5);
			FSlateApplication::Get().ProcessMouseMoveEvent(FPointerEvent(FSlateApplicationBase::CursorPointerIndex,
				To, To - FVector2D(1., 1.), TSet<FKey>(), EKeys::Invalid, 0.f, FModifierKeysState()));
		}
		else if (Kind == TEXT("jobs")) BSProfessions::Open(World);
		else if (Kind == TEXT("closejobs")) BSProfessions::Close(World);
		else if (Kind == TEXT("plugin"))
		{
			if (auto* Plugin = World->GetSubsystem<UBSPluginAdmin>()) Plugin->Toggle(true);
		}
		else if (Kind == TEXT("group") || Kind == TEXT("endgroup"))
		{
			if (auto* Panel = UBSUIGroupPanel::Get(World)) Panel->bDragTestCall = Kind == TEXT("group");
		}
		else if (Kind == TEXT("invite") || Kind == TEXT("trade") || Kind == TEXT("endtrade"))
		{
			if (auto* Trade = UBSP2PTradeSubsystem::Get(World))
			{
				FBSP2PTradeView View;
				View.bActive = Kind == TEXT("trade");
				View.bHasInvite = Kind == TEXT("invite");
				View.InviteFrom = View.PartnerName = TEXT("Local preview");
				Trade->SetDragTestView(View);
			}
		}
	}

	TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Node, const FString& Type)
	{
		if (!Node->GetVisibility().IsVisible()) return nullptr;
		if (Node->GetMetaData<FBSWindowDrag>() && Node->GetTypeAsString() == Type) return Node;
		FChildren* Children = Node->GetChildren();
		for (int32 I = Children->Num() - 1; I >= 0; --I)
		{
			if (auto Found = Find(Children->GetChildAt(I), Type)) return Found;
		}
		return nullptr;
	}

	FVector2D Corner(const SWidget& Widget)
	{
		return Widget.GetTickSpaceGeometry().LocalToAbsolute(FVector2D(Widget.GetMetaData<FBSWindowDrag>()->Frame.Min));
	}

	void Check(const TArray<FString>& Args, UWorld* World)
	{
		if (!Enabled(World) || Args.Num() < 2) return;
		const auto* UI = UBSUISubsystem::Get(World);
		if (!UI || !UI->GetRoot()) return;
		auto& Slate = FSlateApplication::Get();
		const auto Window = Slate.FindWidgetWindow(UI->GetRoot().ToSharedRef());
		if (!Window) return;
		const FString Label = Args[0];
		const auto Widget = Find(Window.ToSharedRef(), Args[1]);
		if (!Widget)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("DragCheck %s missing %s"), *Label, *Args[1]);
			return;
		}
		const auto State = Widget->GetMetaData<FBSWindowDrag>();
		const auto& Geo = Widget->GetTickSpaceGeometry();
		const FVector2D Local = State->Grip.bIsValid ? FVector2D(State->Grip.GetCenter()) : FVector2D(Geo.GetLocalSize().X * .5, 20.);
		const FVector2D From = Geo.LocalToAbsolute(Local);
		const FVector2D Before = Corner(*Widget);
		const float DX = Args.Num() > 2 ? FCString::Atof(*Args[2]) : 75.f;
		const float DY = Args.Num() > 3 ? FCString::Atof(*Args[3]) : 34.f;
		const FVector2D To = From + FVector2D(DX, DY);
		const TSet<FKey> Held({EKeys::LeftMouseButton});
		const int32 Id = FSlateApplicationBase::CursorPointerIndex;
		Slate.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(Id, From, From, Held, EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
		Slate.ProcessMouseMoveEvent(FPointerEvent(Id, To, From, Held, EKeys::Invalid, 0.f, FModifierKeysState()));
		Slate.ProcessMouseButtonUpEvent(FPointerEvent(Id, To, To, TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak = TWeakPtr<SWidget>(Widget), Label, Before, From, DX, DY](float)
		{
			const auto Target = Weak.Pin();
			const bool bVisible = Target && Target->GetVisibility().IsVisible();
			const FVector2D Delta = bVisible ? Corner(*Target) - Before : FVector2D::ZeroVector;
			const bool bOK = bVisible && Delta.Equals(FVector2D(DX, DY), 2.) && !Target->HasMouseCapture();
			UE_LOG(LogBrokenSky, Display, TEXT("DragCheck %s %s grip=%.0f,%.0f delta=%.1f,%.1f expected=%.0f,%.0f"),
				*Label, bOK ? TEXT("PASS") : TEXT("CHECK"), From.X, From.Y, Delta.X, Delta.Y, DX, DY);
			return false;
		}), .25f);
	}

	FAutoConsoleCommandWithWorldAndArgs Setup(TEXT("BSDragFixture"), TEXT("Prepare an offline window for a drag test."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(Fixture));
	FAutoConsoleCommandWithWorldAndArgs Measure(TEXT("BSDragCheck"), TEXT("BSDragCheck label widget-type dx dy"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(Check));
}
#endif
