#include "BSPluginAdmin.h"
#include "BSWindowDrag.h"
#include "DevTools/BSDevSubsystem.h"
#include "BSGameState.h"
#include "BSNetRealm.h"
#include "BSNetRequests.h"
#include "BSText.h"
#include "BrokenSky.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	const FName InspectKind(TEXT("plugins.inspect"));

	void ReadTracker(const ABSGameState& State, int32& Limit, int32& Gap)
	{
		Limit = State.TrackerQuestLimit() == MAX_int32 ? 0 : State.TrackerQuestLimit();
		Gap = static_cast<int32>(State.TrackerGap());
	}

	// Sanitized read-only summary of active host addons. Never exposes paths, secrets or raw env strings.
	FString BuildActiveAddonsSummary()
	{
		TArray<FString> Lines;

		const FString CaldeiraRaw = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_CALDEIRA_ADDON")).TrimStartAndEnd();
		if (!CaldeiraRaw.IsEmpty())
		{
			TArray<FString> Parts;
			CaldeiraRaw.ParseIntoArray(Parts, TEXT(":"), false);
			if (Parts.Num() == 6 && Parts[0] == TEXT("1") && Parts[1] == TEXT("1") && Parts[2].IsNumeric())
			{
				const int32 Port = FCString::Atoi(*Parts[2]);
				if (Port >= 1024 && Port <= 65535)
				{
					Lines.Add(FString::Printf(TEXT("Caldeira dungeon: active (port %d, %s)"), Port, *Parts[3]));
				}
			}
		}

		const FString TradeRaw = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_P2P_TRADE_ADDON")).TrimStartAndEnd();
		if (!TradeRaw.IsEmpty())
		{
			TArray<FString> Parts;
			TradeRaw.ParseIntoArray(Parts, TEXT(":"), false);
			if (Parts.Num() == 3 && Parts[0] == TEXT("1") && Parts[1].IsNumeric() && Parts[2].IsNumeric())
			{
				const int32 DistM = FCString::Atoi(*Parts[1]);
				const int32 TimeoutSec = FCString::Atoi(*Parts[2]);
				if (DistM >= 2 && DistM <= 20 && TimeoutSec >= 10 && TimeoutSec <= 300)
				{
					Lines.Add(FString::Printf(TEXT("P2P trade: %d m / %d s"), DistM, TimeoutSec));
				}
			}
		}

		const FString RespawnRaw = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_UO_RESPAWN_OVERRIDE")).TrimStartAndEnd();
		if (!RespawnRaw.IsEmpty())
		{
			TArray<FString> Parts;
			RespawnRaw.ParseIntoArray(Parts, TEXT(":"), false);
			if (Parts.Num() == 3 && Parts[0] == TEXT("1") && Parts[1].StartsWith(TEXT("cr_")) && Parts[2].IsNumeric())
			{
				const int32 Sec = FCString::Atoi(*Parts[2]);
				if (Sec >= 5 && Sec <= 3600)
				{
					Lines.Add(FString::Printf(TEXT("UO respawn: %s = %d s (restart)"), *Parts[1], Sec));
				}
			}
		}

		const FString BotsRaw = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_LLM_BOTS_ADDON")).TrimStartAndEnd();
		if (!BotsRaw.IsEmpty())
		{
			TArray<FString> Parts;
			BotsRaw.ParseIntoArray(Parts, TEXT("|"), false);
			if (Parts.Num() == 10 && Parts[0] == TEXT("1") && Parts[1] == TEXT("1") && Parts[9].IsNumeric())
			{
				const int32 MaxBots = FCString::Atoi(*Parts[9]);
				if (MaxBots >= 1 && MaxBots <= 8)
				{
					Lines.Add(FString::Printf(TEXT("LLM test players: %s / %s (max %d)"), *Parts[2], *Parts[3], MaxBots));
				}
			}
		}

		return FString::Join(Lines, TEXT("\n"));
	}
}

void UBSPluginAdmin::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (InWorld.GetNetMode() == NM_DedicatedServer)
	{
		TArray<FString> Entries;
		FPlatformMisc::GetEnvironmentVariable(TEXT("BS_PLUGIN_VIEWERS")).ParseIntoArray(Entries, TEXT(","), true);
		for (const FString& Entry : Entries)
		{
			Grants.Add(Entry.TrimStartAndEnd());
		}
	}

	// Request handlers live across travel. Resolve the world from the connection on every request.
	FBSNetRequests::Handle(InspectKind, [](APlayerController* From, APawn*, const FBSNetArgs& Args)
	{
		UWorld* World = From ? From->GetWorld() : nullptr;
		const UBSPluginAdmin* Admin = World ? World->GetSubsystem<UBSPluginAdmin>() : nullptr;
		const UBSNetRealm* Realm = UBSNetRealm::Get(From);
		const ABSGameState* State = World ? World->GetGameState<ABSGameState>() : nullptr;
		const UBSDevSubsystem* Dev = UBSDevSubsystem::Get(From);
		if (!Admin || !State || (!(Dev && Dev->IsRealmAdmin(From)) && (!Realm || !Realm->CanInspectPlugins(From, Admin->Grants)))
			|| !Args.Names.IsEmpty() || !Args.Ints.IsEmpty() || !Args.Floats.IsEmpty()
			|| !Args.Actors.IsEmpty() || !Args.Text.IsEmpty())
		{
			FBSNetRequests::Refuse(From, InspectKind, TEXT("plugin inspection denied"), true);
			return;
		}
		int32 Limit, Gap;
		ReadTracker(*State, Limit, Gap);
		FBSNetArgs Reply = FBSNetArgs().AddInt(Limit).AddInt(Gap);
		const FString Summary = BuildActiveAddonsSummary();
		if (!Summary.IsEmpty())
		{
			Reply.SetText(Summary.Left(512));
		}
		FBSNetRequests::Notify(From, InspectKind, Reply);
	});

	FBSNetRequests::HandleNotice(InspectKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		UBSPluginAdmin* Admin = World ? World->GetSubsystem<UBSPluginAdmin>() : nullptr;
		if (Admin && World->GetNetMode() == NM_Client && Admin->PendingUntil > FPlatformTime::Seconds()
			&& Args.Ints.Num() == 2 && Args.Int(0) >= 0 && Args.Int(0) <= 5 && Args.Int(1) >= 0 && Args.Int(1) <= 12)
		{
			Admin->PendingUntil = 0.0;
			Admin->Show(Args.Int(0), Args.Int(1), false, Args.Text.Left(512));
		}
	});
}

void UBSPluginAdmin::Toggle(bool bRunningScript)
{
	if (Window)
	{
		Close();
		return;
	}
	if (GetWorld()->GetNetMode() == NM_Client)
	{
		if (FPlatformTime::Seconds() >= PendingUntil && FBSNetRequests::CanSend(GetWorld()))
		{
			PendingUntil = FPlatformTime::Seconds() + 5.0;
			FBSNetRequests::Send(GetWorld(), InspectKind, FBSNetArgs());
		}
		return;
	}
#if !BS_PUBLIC_BUILD
	// Offline visual fixture only. Never grant a local or remote network identity.
	if (bRunningScript && GetWorld()->GetNetMode() == NM_Standalone
		&& FPlatformMisc::GetEnvironmentVariable(TEXT("BS_PLUGIN_ADMIN_PREVIEW")) == TEXT("1"))
	{
		const TSet<FString> Sample = { TEXT("7:42") };
		if (!UBSNetRealm::MatchesPluginGrant(Sample, 7, 42, 1, true)
			|| UBSNetRealm::MatchesPluginGrant(Sample, 8, 42, 1, true)
			|| UBSNetRealm::MatchesPluginGrant(Sample, 7, 43, 1, true)
			|| UBSNetRealm::MatchesPluginGrant(Sample, 7, 42, 1, false)
			|| UBSNetRealm::MatchesPluginGrant(Sample, 7, 42, 0, true)
			|| UBSNetRealm::MatchesPluginGrant({}, 7, 42, 1, true))
		{
			UE_LOG(LogBrokenSky, Error, TEXT("Plugin inspection grant check failed"));
			return;
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Plugin inspection grant checks: 6 passed"));
		if (const ABSGameState* State = GetWorld()->GetGameState<ABSGameState>())
		{
			int32 Limit, Gap;
			ReadTracker(*State, Limit, Gap);
			Show(Limit, Gap, true, BuildActiveAddonsSummary());
		}
	}
#endif
}

void UBSPluginAdmin::Show(int32 Limit, int32 Gap, bool bPreview, const FString& ExtraAddons)
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport || Window)
	{
		return;
	}
	const FLinearColor Gold(0.98f, 0.63f, 0.23f);
	const FLinearColor Pale(0.76f, 0.83f, 0.91f);
	const FLinearColor Mint(0.32f, 0.88f, 0.65f);
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
	auto Row = [](const FString& Words, int32 Size, FLinearColor Color)
	{
		return SNew(STextBlock).Text(FText::FromString(Words)).ColorAndOpacity(Color)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), Size)).WrapTextAt(416.f);
	};
	const FString Status = Limit ? FBSText::Tr(BSLOC("Custom layout")) : FBSText::Tr(BSLOC("Default layout"));
	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[ Row(FBSText::Tr(BSLOC("Administration  /  Plugins")), 13, Gold) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 16.f, 0.f, 4.f)
		[ Row(FBSText::Tr(BSLOC("Quest tracker")), 22, FLinearColor::White) ]
		+ SVerticalBox::Slot().AutoHeight()
		[ Row(Status, 14, Mint) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 18.f, 0.f, 0.f)
		[ Row(Limit ? BSFMT("Quest limit: {Limit}", { TEXT("Limit"), Limit }) : FBSText::Tr(BSLOC("No extra quest limit")), 14, Pale) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 18.f)
		[ Row(BSFMT("Spacing: {Gap}", { TEXT("Gap"), Gap }), 14, Pale) ];

	if (!ExtraAddons.IsEmpty())
	{
		Box->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
		[ Row(TEXT("Active addons"), 14, Mint) ];
		Box->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 18.f)
		[ Row(ExtraAddons, 12, Pale) ];
	}

	Box->AddSlot().AutoHeight()
	[ Row(FBSText::Tr(bPreview ? BSLOC("Offline preview  /  F10 to close") : BSLOC("Read only  /  F10 to close")), 12, Gold) ];

	Window = SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center).Visibility(EVisibility::SelfHitTestInvisible)
	[
		SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
		[
			SNew(SBSMovableWindow, Viewport->GetGameViewportWidget())
			[
				SNew(SBox).WidthOverride(472.f)
				[
					SNew(SBorder).BorderImage(White).BorderBackgroundColor(Gold).Padding(1.f)
					[
						SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(0.009f, 0.024f, 0.044f, 0.98f)).Padding(26.f)
						[
							Box
						]
					]
				]
			]
		]
	];
	Viewport->AddViewportWidgetContent(Window.ToSharedRef(), 51);
	UE_LOG(LogBrokenSky, Display, TEXT("Plugin inspection opened: preview=%d limit=%d gap=%d"), bPreview, Limit, Gap);
}

void UBSPluginAdmin::Close()
{
	PendingUntil = 0.0;
	if (Window)
	{
		if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
		{
			Viewport->RemoveViewportWidgetContent(Window.ToSharedRef());
		}
		Window.Reset();
		UE_LOG(LogBrokenSky, Display, TEXT("Plugin inspection closed"));
	}
}

void UBSPluginAdmin::Deinitialize()
{
	Close();
	Super::Deinitialize();
}
