#include "BSDevSubsystem.h"
#include "BSWindowDrag.h"
#include "Net/BSOdycerIsolation.h"
#include "Net/BSPluginAdmin.h"
#include "BSDevCheats.h"
#include "BSDevSettings.h"
#include "SBSDevPanel.h"
#include "BrokenSky.h"
#include "BSAIPlayerSubsystem.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSGameState.h"
#include "BSCreature.h"
#include "BSCreatureSubsystem.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSDemonSubsystem.h"
#include "BSSky.h"
#include "Components/SkyLightComponent.h"
#include "BSGameSettings.h"
#include "BSGlideComponent.h"
#include "BSHeroCharacter.h"
#include "BSLoadingSubsystem.h"
#include "BSMountComponent.h"
#include "BSMouseWatch.h"
#include "BSPhotoSubsystem.h"
#include "BSQuestSubsystem.h"
#include "BSSun.h"
#include "BSSaveSubsystem.h"
#include "BSSwimComponent.h"
#include "BSUISubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InputComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContentStreaming.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LevelStreaming.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "UObject/UObjectIterator.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Layout/SBox.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/PlatformMisc.h"

namespace
{
	struct FBSAddonDef { FString Id; FString Name; FString Category; FString Env; FString Note; };
	static TArray<FBSAddonDef> BSAddonDefs()
	{
		return {
			{TEXT("caldeira"), TEXT("Caldeira Dungeon"), TEXT("Dungeon / Host"), TEXT("BS_CALDEIRA_ADDON"), TEXT("Host addon for dungeon test runs.")},
			{TEXT("p2p_trade"), TEXT("P2P Trade"), TEXT("Gameplay"), TEXT("BS_P2P_TRADE_ADDON"), TEXT("Player-to-player trade addon.")},
			{TEXT("uo_respawn"), TEXT("UO Respawn Override"), TEXT("Gameplay"), TEXT("BS_UO_RESPAWN_OVERRIDE"), TEXT("Ultimate Odyssey respawn rules override.")},
			{TEXT("llm_bots"), TEXT("LLM Bots"), TEXT("AI / Debug"), TEXT("BS_LLM_BOTS_ADDON"), TEXT("LLM-driven bot addon.")},
		};
	}
	static FString TicketPath() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Logs/bs_tickets.json")); }
	static bool ReadTickets(TArray<TSharedPtr<FJsonValue>>& Out)
	{
		const FString Path = TicketPath();
		FString Source;
		return !FPaths::FileExists(Path) || (FFileHelper::LoadFileToString(Source, *Path)
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Out));
	}
	static FString BSAddonsConfigPath() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config/bs_addons.json")); }
	static TSharedPtr<FJsonObject> LoadAddonsConfig()
	{
		FString Text; TSharedPtr<FJsonObject> Root;
		if (FFileHelper::LoadFileToString(Text, *BSAddonsConfigPath()))
		{
			const TSharedRef<TJsonReader<>> R = TJsonReaderFactory<>::Create(Text);
			FJsonSerializer::Deserialize(R, Root);
		}
		if (!Root.IsValid()) Root = MakeShared<FJsonObject>();
		return Root;
	}
	static bool SaveAddonsConfig(const TSharedPtr<FJsonObject>& Root)
	{
		FString Out; const TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&Out);
		return FJsonSerializer::Serialize(Root.ToSharedRef(), W) && FFileHelper::SaveStringToFile(Out, *BSAddonsConfigPath());
	}
	static bool BSAddonEnabled(const FBSAddonDef& D, FString* OutSource = nullptr)
	{
		const FString Env = FPlatformMisc::GetEnvironmentVariable(*D.Env);
		if (!Env.IsEmpty())
		{
			const bool bOn = Env == TEXT("1") || Env.Equals(TEXT("true"), ESearchCase::IgnoreCase) || Env.Equals(TEXT("on"), ESearchCase::IgnoreCase);
			if (OutSource) *OutSource = FString::Printf(TEXT("env %s"), *D.Env);
			return bOn;
		}
		const TSharedPtr<FJsonObject> Root = LoadAddonsConfig();
		bool bOn = false;
		if (Root->TryGetBoolField(D.Id, bOn)) { if (OutSource) *OutSource = TEXT("local config"); return bOn; }
		if (OutSource) *OutSource = TEXT("default off");
		return false;
	}
	static FString BSAddonStatusLine()
	{
		FString Out;
		for (const FBSAddonDef& D : BSAddonDefs())
		{
			FString Src; const bool bOn = BSAddonEnabled(D, &Src);
			Out += FString::Printf(TEXT("%s [%s] %s (%s)\n"), bOn ? TEXT("ON ") : TEXT("OFF"), *D.Category, *D.Name, *Src);
		}
		return Out;
	}
	/** A hero of the panel as a hero's body: GetHero and the holds only ever keep a hero's character. */
	IBSHeroPawn* DevBody(const ACharacter* Hero)
	{
		return Cast<IBSHeroPawn>(const_cast<ACharacter*>(Hero));
	}
}

namespace BSDev
{
	const TCHAR* const PageNames[] = { TEXT("Progression"), TEXT("Places"), TEXT("Time"), TEXT("Mobs and party"), TEXT("Weapons & gear"), TEXT("Heroes"), TEXT("Mounts"), TEXT("Story"), TEXT("Addons"), TEXT("Dashboard"), TEXT("Database"), TEXT("Support"), TEXT("Game rules") };
	constexpr int32 PageCount = UE_ARRAY_COUNT(PageNames);

	struct FRace { const TCHAR* Id; const TCHAR* Name; };
	const FRace Races[] = { { TEXT("human"), TEXT("Human") }, { TEXT("light_elf"), TEXT("Light Elf") }, { TEXT("dark_elf"), TEXT("Dark Elf") },
		{ TEXT("orc"), TEXT("Orc") }, { TEXT("draconid"), TEXT("Draconid") }, { TEXT("warpig"), TEXT("War Pig") } };
	struct FClass { const TCHAR* Id; const TCHAR* Name; };
	const FClass Classes[] = { { TEXT("cl_knight"), TEXT("Knight") }, { TEXT("cl_archer"), TEXT("Archer") }, { TEXT("cl_mage"), TEXT("Mage") },
		{ TEXT("cl_mender"), TEXT("Mender") }, { TEXT("cl_skirmisher"), TEXT("Skirmisher") } };

	TSharedPtr<FJsonObject> ReadData(const FString& File)
	{
		const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data"), File);
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("BSDev: cannot read %s"), *Path);
			return nullptr;
		}
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("BSDev: %s is not JSON that can be read"), *Path);
			return nullptr;
		}
		return Root;
	}

	float Number(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, float Default)
	{
		double Value = 0.0;
		return Object.IsValid() && Object->TryGetNumberField(Field, Value) ? static_cast<float>(Value) : Default;
	}

	FString Text(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		FString Value;
		if (Object.IsValid())
		{
			Object->TryGetStringField(Field, Value);
		}
		return Value;
	}

	bool Numbers(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, TArray<double>& Out)
	{
		Out.Reset();
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (!Object.IsValid() || !Object->TryGetArrayField(Field, List) || !List)
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			double Number = 0.0;
			if (Value.IsValid() && Value->TryGetNumber(Number))
			{
				Out.Add(Number);
			}
		}
		return Out.Num() > 0;
	}

	TArray<TSharedPtr<FJsonObject>> Objects(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		TArray<TSharedPtr<FJsonObject>> Out;
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (Object.IsValid() && Object->TryGetArrayField(Field, List) && List)
		{
			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				const TSharedPtr<FJsonObject>* Item = nullptr;
				if (Value.IsValid() && Value->TryGetObject(Item) && Item && Item->IsValid())
				{
					Out.Add(*Item);
				}
			}
		}
		return Out;
	}

	TArray<FString> Strings(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		TArray<FString> Out;
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (Object.IsValid() && Object->TryGetArrayField(Field, List) && List)
		{
			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				FString Word;
				if (Value.IsValid() && Value->TryGetString(Word))
				{
					Out.Add(Word);
				}
			}
		}
		return Out;
	}

	TArray<FString> Words(const FString& Line)
	{
		TArray<FString> Out;
		Line.ParseIntoArrayWS(Out);
		return Out;
	}

	FString Rest(const TArray<FString>& Words, int32 From)
	{
		FString Out;
		for (int32 Index = From; Index < Words.Num(); ++Index)
		{
			Out += (Out.IsEmpty() ? TEXT("") : TEXT(" ")) + Words[Index];
		}
		return Out;
	}

	bool IsOn(const TArray<FString>& Words, int32 Index)
	{
		if (!Words.IsValidIndex(Index))
		{
			return true;
		}
		const FString& Word = Words[Index];
		return Word == TEXT("1") || Word.Equals(TEXT("on"), ESearchCase::IgnoreCase) || Word.Equals(TEXT("yes"), ESearchCase::IgnoreCase);
	}

	/** A place's line of the game's own: exactly 'BSQuestGoto <thing> <point> <cm> [<yaw>]', a whole point from 1, a finite
	 *  distance from 0 and a finite yaw. Anything else is refused (LoadData leaves the place out). */
	bool ParseQuestLine(const FString& Line, FName& OutThing, int32& OutPoint, float& OutCm, float& OutYaw)
	{
		const TArray<FString> W = Words(Line);
		if ((W.Num() != 4 && W.Num() != 5) || !W[0].Equals(TEXT("BSQuestGoto"), ESearchCase::IgnoreCase) || W[2].IsEmpty() || W[2].Len() > 6
			|| !W[3].IsNumeric() || (W.Num() == 5 && !W[4].IsNumeric()))
		{
			return false;
		}
		for (const TCHAR Char : W[2])
		{
			if (!FChar::IsDigit(Char))
			{
				return false;
			}
		}
		const int32 Point = FCString::Atoi(*W[2]);
		const float Cm = FCString::Atof(*W[3]);
		const float Yaw = W.Num() == 5 ? FCString::Atof(*W[4]) : 0.f;
		if (Point < 1 || !FMath::IsFinite(Cm) || Cm < 0.f || !FMath::IsFinite(Yaw))
		{
			return false;
		}
		OutThing = FName(*W[1]);
		OutPoint = Point;
		OutCm = Cm;
		OutYaw = Yaw;
		return true;
	}

	/** The line the panel runs for such a place: built from the checked values. */
	FString QuestLine(FName Thing, int32 Point, float Cm, float Yaw)
	{
		return FString::Printf(TEXT("BSQuestGoto %s %d %s %s"), *Thing.ToString(), Point, *FString::SanitizeFloat(Cm), *FString::SanitizeFloat(Yaw));
	}

	/** How he moved before a hold that is given up: never MOVE_None, and never the panel's flight once that is switched off. */
	EMovementMode ModeBefore(EMovementMode From, bool bFromPanelFlight, bool bFlyNow)
	{
		return From == MOVE_None || (From == MOVE_Flying && bFromPanelFlight && !bFlyNow) ? MOVE_Falling : From;
	}

	double Clock()
	{
		return FPlatformTime::Seconds();
	}

	const TCHAR* RaceName(FName Id)
	{
		for (const FRace& Race : Races)
		{
			if (Id == Race.Id)
			{
				return Race.Name;
			}
		}
		return TEXT("?");
	}

	const TCHAR* StateWord(EBSQuestState State)
	{
		switch (State)
		{
		case EBSQuestState::Available: return TEXT("offered");
		case EBSQuestState::Active: return TEXT("in the log");
		case EBSQuestState::ReadyToTurnIn: return TEXT("ready");
		case EBSQuestState::Done: return TEXT("done");
		case EBSQuestState::Unavailable:
		default: return TEXT("not yet");
		}
	}

	const TCHAR* ClassName(FName Id)
	{
		for (const FClass& Class : Classes)
		{
			if (Id == Class.Id)
			{
				return Class.Name;
			}
		}
		return TEXT("?");
	}
}

// ---------------------------------------------------------------------------------------------- the subsystem's life

UBSDevSubsystem* UBSDevSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSDevSubsystem>() : nullptr;
}

bool UBSDevSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UBSDevSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	UBSDevCheats::RegisterWithCheatManagers();
	LoadData();
	RegisterRealmAdmin();
}

void UBSDevSubsystem::Deinitialize()
{
	if (Root.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(Root.ToSharedRef());
	}
	Root.Reset();
	Panel.Reset();
	if (APlayerController* Controller = BoundController.Get())
	{
		if (InputComponent)
		{
			Controller->PopInputComponent(InputComponent);
		}
	}
	InputComponent = nullptr;
	// God mode's flag never outlives the panel's world (a flag the game had set is not the panel's to take).
	if (UBSCombatComponent* Unit = GodUnit.Get(); Unit && bGodSetFlag)
	{
		Unit->SetUndying(false);
	}
	GodUnit.Reset();
	bGodSetFlag = false;
	if (UBSMountComponent* Mount = StaminaMount.Get())
	{
		Mount->SetGallopEndless(false);
	}
	StaminaMount.Reset();
	Super::Deinitialize();
}

TStatId UBSDevSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSDevSubsystem, STATGROUP_Tickables);
}

void UBSDevSubsystem::Tick(float DeltaTime)
{
	if (GetWorld()->GetNetMode() == NM_Client) TickRealmAdmin();
	// The slot has been resumed or replaced. Do not leave the rehearsal sun or the spawned pack on the real hero.
	if (bRecordingHero || !TimeId.IsNone())
	{
		const UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
		const UBSUISubsystem* UI = UBSUISubsystem::Get(this);
		if ((bRecordingHero && Save && !Save->IsRehearsing()) || (UI && UI->GetModel().bTitle))
		{
			bRecordingHero = false;
			bStoryScene = false;
			CancelHold(TEXT("leaving the rehearsal"));
			Queue.Reset();
			WaitLeft = 0.f;
			bWaitFoot = false;
			FootOps.Reset();
			WaitFootPawn.Reset();
			WaitFootOp = FootOkOp = 0;
			ClearExtras();
			if (!TimeId.IsNone())
			{
				SetTime(nullptr);
			}
		}
	}
	if (!BoundController.IsValid())
	{
		Bind();
	}
	if (bCoverPending)
	{
		// The loading screen has the move. Another body gives it up at once (a body switched away and back must not pass,
		// and the queue must not stand till the screen's time is up); so does a screen that never makes it.
		if (!PendingPawn.IsValid() || GetHero() != PendingPawn.Get())
		{
			// A body that is gone counts as changed even when the controller has none (both would read as null).
			CancelHold(PendingPawn.IsValid() ? TEXT("the player's hero changed before the move") : TEXT("the hero it was asked for is gone"));
		}
		else if (BSDev::Clock() - CoverAsked > UBSDevSettings::Get()->CoverWaitSeconds)
		{
			CancelHold(TEXT("the loading screen did not make the move; ask again"));
		}
	}
	if (Hold.bActive)
	{
		TickHold();
	}
	TickCheats(DeltaTime);

	if (WaitLeft > 0.f)
	{
		WaitLeft -= DeltaTime;
	}
	if (bWaitFoot)
	{
		// A change of body or mount waits until this body stands: getting on is waited out and then he gets off; another
		// body, or no feet in time, and the lines after the wait are not done.
		const ACharacter* Hero = GetHero();
		const EBSMountState State = Hero ? Hero->FindComponentByClass<UBSMountComponent>()->GetState() : EBSMountState::OnFoot;
		const UBSCombatComponent* Unit = Hero ? UBSCombatSubsystem::GetCombatOf(Hero) : nullptr;
		if (!Hero || Hero != WaitFootPawn.Get())
		{
			EndFootWait(false, TEXT("the player's hero changed"));
		}
		else if (Unit && Unit->IsDead())
		{
			EndFootWait(false, TEXT("he died while it waited"));
		}
		else if (State == EBSMountState::OnFoot)
		{
			EndFootWait(true, FString());
		}
		else if (BSDev::Clock() - WaitFootSince > UBSDevSettings::Get()->FootWaitSeconds)
		{
			EndFootWait(false, TEXT("he was still not on his feet"));
		}
		else if (State == EBSMountState::Mounted && !bWaitFootOff)
		{
			bWaitFootOff = true;
			Console(TEXT("BSDismount"));
		}
	}
	// The queue: one line after another; a teleport holds it until the hero stands at his place.
	int32 Guard = 0;
	while (Queue.Num() > 0 && !Hold.bActive && !bCoverPending && WaitLeft <= 0.f && !bWaitFoot && ++Guard < 64)
	{
		const FString Line = Queue[0];
		Queue.RemoveAt(0);
		RunQueued(Line);
	}
}

void UBSDevSubsystem::Bind()
{
	APlayerController* Controller = GetController();
	if (!Controller || !Controller->IsLocalController() || !Controller->InputComponent)
	{
		return;
	}
	// The controller routes F1 directly. Escape is bound only while the panel is open.
	InputComponent = NewObject<UInputComponent>(Controller, TEXT("BSDevInput"));
	InputComponent->bBlockInput = false;
	InputComponent->Priority = 5;
	Controller->PushInputComponent(InputComponent);
	BoundController = Controller;
	// Opened before the keys could be bound (a test's first line): Escape closes it all the same.
	bEscapeBound = false;
	if (bPanelOpen)
	{
		SetEscapeBound(true);
	}
}

namespace BSDev
{
	FString KeyWhy(const UBSDevSubsystem& Dev, const FKey& Key)
	{
		const FString Name = Key.GetDisplayName().ToString();
		return Dev.IsFromDesktop(Key) ? FString::Printf(TEXT("%s from the desktop (Windows holds it down)"), *Name)
			: FString::Printf(TEXT("%s that the game made (a test's BSUIKey)"), *Name);
	}
}

bool UBSDevSubsystem::IsPanelAllowed()
{
#if BS_PUBLIC_BUILD
	return false;
#else
	return UBSDevSettings::Get()->bEnabled;
#endif
}

void UBSDevSubsystem::OnOpenKey()
{
	if (!IsPanelAllowed())
	{
		return;
	}
	const FKey Key = UBSDevSettings::Get()->OpenKey;
	if (LeaveDesktopAlone(Key, Key.GetDisplayName().ToString()))
	{
		return;
	}
	SetPanelOpen(!bPanelOpen, BSDev::KeyWhy(*this, Key));
}

void UBSDevSubsystem::OnEscapeKey()
{
	// Bound only while the panel is open, and it consumes the key: a desktop Escape left alone opens no menu either.
	if (LeaveDesktopAlone(EKeys::Escape, TEXT("Escape")))
	{
		return;
	}
	SetPanelOpen(false, BSDev::KeyWhy(*this, EKeys::Escape));
}

bool UBSDevSubsystem::IsGuardingDesktop() const
{
	FString Script;
	return UBSDevSettings::Get()->bLeaveDesktopAloneInTests && FApp::IsUnattended() && FParse::Value(FCommandLine::Get(), TEXT("-BSTest="), Script);
}

bool UBSDevSubsystem::LeaveDesktopAlone(const FKey& Key, const FString& What)
{
	if (!IsFromDesktop(Key))
	{
		return false;
	}
	++DesktopSeen;
	if (!IsGuardingDesktop())
	{
		return false;
	}
	++DesktopLeft;
	UE_LOG(LogBrokenSky, Warning, TEXT("BSDev: %s from the desktop (Windows holds %s down) left alone: an unattended test run takes the panel's keys and clicks only from its script (the panel %s, page %s, frame %llu)"),
		*What, *Key.GetDisplayName().ToString(), bPanelOpen ? TEXT("open") : TEXT("closed"), *PageName(Page), static_cast<unsigned long long>(GFrameCounter));
	return true;
}

FString UBSDevSubsystem::ClickWhy(const FString& What) const
{
	if (bTestClick)
	{
		return FString::Printf(TEXT("the test's click on %s (BSDevClick)"), *What);
	}
	return IsFromDesktop(EKeys::LeftMouseButton) ? FString::Printf(TEXT("a click on %s from the desktop (Windows holds the left button down)"), *What)
		: FString::Printf(TEXT("a click on %s that the game made (not BSDevClick)"), *What);
}

FString UBSDevSubsystem::DescribeLastChange() const
{
	if (LastChangeWhy.IsEmpty())
	{
		return TEXT("never opened or closed in this run");
	}
	return FString::Printf(TEXT("%s %.1f s ago (frame %llu) by %s"), bPanelOpen ? TEXT("opened") : TEXT("closed"), FPlatformTime::Seconds() - LastChangeTime,
		static_cast<unsigned long long>(LastChangeFrame), *LastChangeWhy);
}

void UBSDevSubsystem::SetEscapeBound(bool bBound)
{
	if (!InputComponent || bBound == bEscapeBound)
	{
		return;
	}
	bEscapeBound = bBound;
	if (bBound)
	{
		// While the panel is open Escape closes it, and the game's menu does not open under it.
		FInputKeyBinding& Binding = InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &UBSDevSubsystem::OnEscapeKey);
		Binding.bConsumeInput = true;
	}
	else
	{
		InputComponent->KeyBindings.RemoveAll([](const FInputKeyBinding& Binding) { return Binding.Chord.Key == EKeys::Escape; });
	}
}

void UBSDevSubsystem::EnsureWidget()
{
	if (Root.IsValid() || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	TWeakObjectPtr<UBSDevSubsystem> Self(this);
	Panel = SNew(SBSDevPanel, this);
	Root = SNew(SBox)
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.Visibility(EVisibility::SelfHitTestInvisible)
		.Padding_Lambda([Self, this]()
		{
			// The window's distance from the picture's left edge, in the viewport's units.
			return FMargin(Self.IsValid() && Panel.IsValid() ? UBSDevSettings::Get()->WindowLeft * Panel->GetInnerScale() : 0.f, 0.f, 0.f, 0.f);
		})
		[
			SNew(SBSMovableWindow, GEngine->GameViewport->GetGameViewportWidget())
			.HeaderScale_Lambda([Weak = TWeakPtr<SBSDevPanel>(Panel)]()
			{
				const auto Current = Weak.Pin();
				return Current ? Current->GetInnerScale() : 1.f;
			})
			[ Panel.ToSharedRef() ]
		];
	// Over the interface (10), under the loading screen (10000).
	GEngine->GameViewport->AddViewportWidgetContent(Root.ToSharedRef(), 50);
}

void UBSDevSubsystem::SetPanelOpen(bool bOpen, const FString& Why)
{
	if (!bOpen) AddonDraft.Reset();
	if (bOpen)
	{
		const UBSUISubsystem* UI = UBSUISubsystem::Get(this);
		if ((UI && UI->GetModel().bTitle) || UBSLoadingSubsystem::IsShowing(this)) return;
		if (GetWorld()->GetNetMode() != NM_Standalone && !bOpeningFromServer)
		{
			if (!bPanelOpen && IsPanelAllowed()) RequestRealmPanel();
			return;
		}
	}
	if (bOpen && !IsPanelAllowed())
	{
		Say(TEXT("The admin panel is switched off ([/Script/BrokenSky.BSDevSettings] bEnabled)"), true);
		return;
	}
	EnsureWidget();
	if (!Panel.IsValid())
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("BSDev: no game viewport to put the panel on"));
		return;
	}
	const bool bChanged = bOpen != bPanelOpen;
	if (!bOpen)
	{
		RealmOpenRequest = 0;
		EndPlayerSearch();
		PlayerQuery.Reset();
		NoticeDraft.Reset();
		bAccountView = false;
		AccountRows.Reset();
		AccountSearch.Reset();
		PendingSanction.Reset();
		SelectedAccount = 0;
		bServerTools = false;
		PendingRestartSeconds = 0;
		ProfileHandle = INDEX_NONE;
		bShowJournal = false;
		RealmJournalView.Reset();
	}
	if (bOpen && bChanged && GetWorld()->GetNetMode() == NM_Standalone)
	{
		if (Page == PageByWord(TEXT("Heroes"))) RefreshRoster();
		if (Page == PageByWord(TEXT("Weapons"))) RefreshGear();
		if (Page == PageByWord(TEXT("Support"))) RefreshTickets();
	}
	bPanelOpen = bOpen;
	Panel->ForgetPress();
	Panel->SetVisibility(bOpen ? EVisibility::Visible : EVisibility::Collapsed);
	SetEscapeBound(bOpen);
	if (bChanged)
	{
		LastChangeWhy = Why;
		LastChangeTime = FPlatformTime::Seconds();
		LastChangeFrame = GFrameCounter;
		if (const UBSUISubsystem* UI = UBSUISubsystem::Get(this))
		{
			UI->PlaySound(bOpen ? TEXT("window_open") : TEXT("window_close"));
		}
		if (bOpen)
		{
			// A window that wants the pointer, as the chat is: a hold of the play camera on now is forgotten at once (the
			// pointer shown where it is, a fresh press needed). A hold begun beside the open panel goes on when it closes.
			FBSMouseWatch::ForgetHold(TEXT("the admin panel opened"));
		}
		if (UBSDevSettings::Get()->bLog)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSDev: the panel is %s (page %s): %s"), bOpen ? TEXT("open") : TEXT("closed"), *PageName(Page), *Why);
		}
	}
}

void UBSDevSubsystem::SetPage(int32 InPage)
{
	if (InPage != Page) AddonDraft.Reset();
	EndPlayerSearch();
	if (bFirewallView) PlayerQuery.Reset();
	GradeDraft.Reset();
	bGradeEditor = false;
	bFirewallView = false;
	RuleAddress.Reset();
	RemoveIpId = 0;
	bAccountView = false;
	PendingSanction.Reset();
	bServerTools = false;
	PendingRestartSeconds = 0;
	ProfileHandle = INDEX_NONE;
	bShowJournal = false;
	Page = FMath::Clamp(InPage, 0, BSDev::PageCount - 1);
	if (GetWorld()->GetNetMode() == NM_Standalone)
	{
		if (Page == PageByWord(TEXT("Heroes"))) RefreshRoster();
		if (Page == PageByWord(TEXT("Weapons"))) RefreshGear();
		if (Page == PageByWord(TEXT("Support"))) RefreshTickets();
	}
	if (Panel.IsValid())
	{
		Panel->OnPageChanged();
	}
	if (UBSDevSettings::Get()->bLog)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSDev: page %s"), *PageName(Page));
	}
}

int32 UBSDevSubsystem::NumPages()
{
	return BSDev::PageCount;
}

FString UBSDevSubsystem::PageName(int32 InPage)
{
	return InPage >= 0 && InPage < BSDev::PageCount ? FString(BSDev::PageNames[InPage]) : FString(TEXT("?"));
}

int32 UBSDevSubsystem::PageByWord(const FString& Word)
{
	const FString Trimmed = Word.TrimStartAndEnd();
	if (Trimmed.IsNumeric())
	{
		const int32 Number = FCString::Atoi(*Trimmed);
		// Existing scripts call page 6 for Story. It still comes last on the panel.
		if (Number == 6) return PageByWord(TEXT("Story"));
		if (Number == 7) return PageByWord(TEXT("Heroes"));
		if (Number == 8) return PageByWord(TEXT("Mounts"));
		return Number >= 1 && Number <= BSDev::PageCount ? Number - 1 : INDEX_NONE;
	}
	for (int32 Index = 0; Index < BSDev::PageCount; ++Index)
	{
		if (!Trimmed.IsEmpty() && FString(BSDev::PageNames[Index]).StartsWith(Trimmed, ESearchCase::IgnoreCase))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

float UBSDevSubsystem::GetDesignScale() const
{
	const UBSUISubsystem* UI = UBSUISubsystem::Get(this);
	return UI && UI->GetModel().Scale > 0.01f ? UI->GetModel().Scale : 1.f;
}

FVector2f UBSDevSubsystem::GetWindowSize() const
{
	return FVector2f(UBSDevSettings::Get()->WindowSize);
}

void UBSDevSubsystem::Say(const FString& Text, bool bBad)
{
	Answer = Text;
	bAnswerBad = bBad;
	if (UBSDevSettings::Get()->bLog || bBad)
	{
		if (bBad)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("BSDev: %s"), *Text);
		}
		else
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSDev: %s"), *Text);
		}
	}
}

void UBSDevSubsystem::Console(const FString& Line)
{
	if (APlayerController* Controller = GetController())
	{
		if (UBSDevSettings::Get()->bLog)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSDev > %s"), *Line);
		}
		Controller->ConsoleCommand(Line, true);
	}
}

void UBSDevSubsystem::RunQueued(const FString& Line)
{
	const FString Trimmed = Line.TrimStartAndEnd();
	if (Trimmed.StartsWith(TEXT("wait "), ESearchCase::IgnoreCase))
	{
		WaitLeft = FMath::Max(FCString::Atof(*Trimmed.Mid(5)), 0.f);
	}
	else if (Trimmed.StartsWith(TEXT("BSDev "), ESearchCase::IgnoreCase))
	{
		if (UBSDevSettings::Get()->bLog)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSDev > %s"), *Trimmed);
		}
		// What this line puts in the queue (a quest's step, a change of mount) comes before the lines after it.
		InsertAt = 0;
		Run(Trimmed.Mid(6));
		InsertAt = INDEX_NONE;
	}
	else if (!Trimmed.IsEmpty())
	{
		Console(Trimmed);
	}
}

void UBSDevSubsystem::Enqueue(const TArray<FString>& Lines)
{
	if (InsertAt != INDEX_NONE)
	{
		Queue.Insert(Lines, FMath::Clamp(InsertAt, 0, Queue.Num()));
		InsertAt += Lines.Num();
	}
	else
	{
		Queue.Append(Lines);
	}
}

void UBSDevSubsystem::Press(const FBSDevButton& Button)
{
	if (Page == PageByWord(TEXT("Game rules")) && Button.Line.StartsWith(TEXT("rule.")))
	{
		if (bPanelOpen && Button.bEnabled && IsPanelAllowed() && (GetWorld()->GetNetMode() == NM_Standalone || HasRealmPanelAccess()))
			PressRule(Button);
		return;
	}
	if (GetWorld()->GetNetMode() != NM_Standalone)
	{
		if (bPanelOpen && HasRealmPanelAccess() && Button.bEnabled) PressRealmButton(Button);
		return;
	}
	if (const UBSUISubsystem* UI = UBSUISubsystem::Get(this))
	{
		UI->PlaySound(TEXT("click"));
	}
	if (UBSDevSettings::Get()->bLog)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSDev: the button '%s' (page %s): %s"), *Button.Label, *PageName(Page), *Button.Line);
	}
	Console(Button.Line);
}

FString UBSDevSubsystem::DescribeBusy() const
{
	if (Hold.bActive || bCoverPending)
	{
		return FString::Printf(TEXT("Going to %s: waiting for the place to load..."), bCoverPending ? *PendingName : *Hold.Place.Name);
	}
	if (Queue.Num() > 0 || WaitLeft > 0.f)
	{
		return FString::Printf(TEXT("Setting it up: %d more step%s"), Queue.Num(), Queue.Num() == 1 ? TEXT("") : TEXT("s"));
	}
	return FString();
}

APlayerController* UBSDevSubsystem::GetController() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetFirstPlayerController() : nullptr;
}

ACharacter* UBSDevSubsystem::GetHero() const
{
	const APlayerController* Controller = GetController();
	return Controller ? IBSHeroPawn::CharacterOf(Controller->GetPawn()) : nullptr;
}

// ---------------------------------------------------------------------------------------------- the data

void UBSDevSubsystem::LoadData()
{
	if (bDataLoaded)
	{
		return;
	}
	bDataLoaded = true;

	// The design's places: names and points, for the quests' "where" and for a place the panel's list does not name.
	if (const TSharedPtr<FJsonObject> Design = BSDev::ReadData(TEXT("places.json")))
	{
		for (const TSharedPtr<FJsonObject>& Region : BSDev::Objects(Design, TEXT("regions")))
		{
			RegionNames.Add(FName(*BSDev::Text(Region, TEXT("id"))), BSDev::Text(Region, TEXT("name")));
		}
		for (const TSharedPtr<FJsonObject>& Item : BSDev::Objects(Design, TEXT("places")))
		{
			TArray<double> Cm;
			if (!BSDev::Numbers(Item, TEXT("cm"), Cm) || Cm.Num() < 2)
			{
				continue;
			}
			FBSDevPlace Place;
			Place.Id = FName(*BSDev::Text(Item, TEXT("id")));
			Place.Name = BSDev::Text(Item, TEXT("name"));
			Place.Group = BSDev::Text(Item, TEXT("region"));
			Place.At = FVector2D(Cm[0], Cm[1]);
			Place.Ground = EBSDevGround::Land;
			DesignPlaces.Add(Place.Id, Place);
		}
	}

	// demon-001's places (devpanel-001): its stones and its pentagram, from demon.json as Tools/Demon/make_demon.py wrote
	// it, so that a stone moved there moves here too. A stone is faced from DemonStoneStandCm out on the side its runes
	// face (its nearest way, +X of its yaw), past the reach where it offers a press; the pentagram from its own way back
	// (back_cm, outside the circle and outside the reach of its prompt). Key: the point's id; value: where he stands, and
	// the point he looks at (a stone's middle, the circle's centre).
	TMap<FName, TPair<FVector2D, FVector>> DemonPoints;
	if (const TSharedPtr<FJsonObject> Demon = BSDev::ReadData(TEXT("demon.json")))
	{
		const double Stand = UBSDevSettings::Get()->DemonStoneStandCm;
		for (const TSharedPtr<FJsonObject>& Stone : BSDev::Objects(Demon, TEXT("stones")))
		{
			TArray<double> Cm;
			if (BSDev::Numbers(Stone, TEXT("cm"), Cm) && Cm.Num() >= 3)
			{
				const double Yaw = FMath::DegreesToRadians(static_cast<double>(BSDev::Number(Stone, TEXT("yaw"), 0.f)));
				DemonPoints.Add(FName(*BSDev::Text(Stone, TEXT("id"))),
					TPair<FVector2D, FVector>(FVector2D(Cm[0] + Stand * FMath::Cos(Yaw), Cm[1] + Stand * FMath::Sin(Yaw)), FVector(Cm[0], Cm[1], Cm[2] + 110.0)));
			}
		}
		const TSharedPtr<FJsonObject>* Circle = nullptr;
		TArray<double> Middle;
		TArray<double> Back;
		if (Demon->TryGetObjectField(TEXT("pentagram"), Circle) && Circle && Circle->IsValid() && BSDev::Numbers(*Circle, TEXT("cm"), Middle) && Middle.Num() >= 3
			&& BSDev::Numbers(*Circle, TEXT("back_cm"), Back) && Back.Num() >= 2)
		{
			DemonPoints.Add(TEXT("pentagram"), TPair<FVector2D, FVector>(FVector2D(Back[0], Back[1]), FVector(Middle[0], Middle[1], Middle[2] + 50.0)));
		}
	}

	const TSharedPtr<FJsonObject> Data = BSDev::ReadData(UBSDevSettings::Get()->DataFile);
	if (Data.IsValid())
	{
		for (const FString& Id : BSDev::Strings(Data, TEXT("featured")))
		{
			FeaturedPlaces.Add(FName(*Id));
		}
		NightNote = BSDev::Text(Data, TEXT("night"));
		TourIntro = BSDev::Text(Data, TEXT("tour_intro"));
		for (const TSharedPtr<FJsonObject>& Item : BSDev::Objects(Data, TEXT("places")))
		{
			FBSDevPlace Place;
			Place.Id = FName(*BSDev::Text(Item, TEXT("id")));
			const FString DesignWord = BSDev::Text(Item, TEXT("place"));
			bool bPoint = false;
			if (const FBSDevPlace* Found = DesignPlaces.Find(FName(*DesignWord)))
			{
				Place.Name = Found->Name;
				Place.At = Found->At;
				bPoint = true;
			}
			const FString Name = BSDev::Text(Item, TEXT("name"));
			if (!Name.IsEmpty())
			{
				Place.Name = Name;
			}
			Place.Group = BSDev::Text(Item, TEXT("group"));
			Place.About = BSDev::Text(Item, TEXT("about"));
			Place.Line = BSDev::Text(Item, TEXT("line"));
			TArray<double> Values;
			if (BSDev::Numbers(Item, TEXT("at"), Values) && Values.Num() >= 2)
			{
				Place.At = FVector2D(Values[0], Values[1]);
				bPoint = true;
			}
			if (BSDev::Numbers(Item, TEXT("look"), Values) && Values.Num() >= 3)
			{
				Place.bLook = true;
				Place.Look = FVector(Values[0], Values[1], Values[2]);
			}
			const FString DemonWord = BSDev::Text(Item, TEXT("demon"));
			if (!DemonWord.IsEmpty())
			{
				if (const TPair<FVector2D, FVector>* Point = DemonPoints.Find(FName(*DemonWord)))
				{
					Place.At = Point->Key;
					Place.bLook = true;
					Place.Look = Point->Value;
					bPoint = true;
				}
				else
				{
					UE_LOG(LogBrokenSky, Warning, TEXT("BSDev: the place %s names '%s', which demon.json does not have: left out"), *Place.Id.ToString(), *DemonWord);
					continue;
				}
			}
			const FString Ground = BSDev::Text(Item, TEXT("ground"));
			Place.Ground = Ground == TEXT("top") ? EBSDevGround::Top : Ground == TEXT("exact") ? EBSDevGround::Exact : EBSDevGround::Land;
			Place.Z = BSDev::Number(Item, TEXT("z"), 0.f);
			Place.Yaw = BSDev::Number(Item, TEXT("yaw"), 0.f);
			Place.Pitch = BSDev::Number(Item, TEXT("pitch"), -10.f);
			if (Place.Id.IsNone() || Place.Name.IsEmpty())
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("BSDev: a place of %s has no id or no name"), *UBSDevSettings::Get()->DataFile);
				continue;
			}
			if (!bPoint && Place.Line.IsEmpty())
			{
				// A row of places.json that is not there, and no point of its own: never a teleport to 0, 0.
				UE_LOG(LogBrokenSky, Warning, TEXT("BSDev: the place %s has no point (places.json has no '%s', and it gives no 'at'): left out"), *Place.Id.ToString(), *DesignWord);
				continue;
			}
			if (!Place.Line.IsEmpty())
			{
				// A place backed by a line of the game's own must be one whose arrival can be checked: BSQuestGoto <thing>
				// <point> <cm> [<yaw>], judged by where that thing stands. Any other line could move him anywhere, or nowhere;
				// the move runs the values checked here (Teleport), never the text as it stands.
				if (!BSDev::ParseQuestLine(Place.Line, Place.NearThing, Place.NearPoint, Place.NearCm, Place.NearYaw))
				{
					UE_LOG(LogBrokenSky, Warning, TEXT("BSDev: the place %s has a line the panel cannot check ('%s'; only 'BSQuestGoto <thing> <point from 1> <cm from 0> [<yaw>]'): left out"), *Place.Id.ToString(), *Place.Line);
					continue;
				}
			}
			Places.Add(Place);
		}
		for (const TSharedPtr<FJsonObject>& Item : BSDev::Objects(Data, TEXT("times")))
		{
			FBSDevTime Time;
			Time.Id = FName(*BSDev::Text(Item, TEXT("id")));
			Time.Name = BSDev::Text(Item, TEXT("name"));
			Time.About = BSDev::Text(Item, TEXT("about"));
			Time.Elevation = BSDev::Number(Item, TEXT("elevation"), 22.f);
			Time.TravelYaw = BSDev::Number(Item, TEXT("travel_yaw"), -22.5f);
			TArray<double> Colour;
			if (BSDev::Numbers(Item, TEXT("colour"), Colour) && Colour.Num() >= 3)
			{
				Time.Colour = FLinearColor(Colour[0], Colour[1], Colour[2]);
			}
			Time.Lux = BSDev::Number(Item, TEXT("lux"), 0.f);
			Time.Bias = BSDev::Number(Item, TEXT("bias"), 0.f);
			Times.Add(Time);
		}
		const TSharedPtr<FJsonObject>* Gear = nullptr;
		if (Data->TryGetObjectField(TEXT("gear"), Gear) && Gear && Gear->IsValid())
		{
			for (const TPair<FString, TSharedPtr<FJsonValue>> Pair : (*Gear)->Values)
			{
				TArray<FName> Items;
				const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
				if (Pair.Value.IsValid() && Pair.Value->TryGetArray(List) && List)
				{
					for (const TSharedPtr<FJsonValue>& Value : *List)
					{
						FString Word;
						if (Value.IsValid() && Value->TryGetString(Word))
						{
							Items.Add(FName(*Word));
						}
					}
				}
				GearSets.Add(FName(*Pair.Key), Items);
			}
		}
		for (const TSharedPtr<FJsonObject>& Item : BSDev::Objects(Data, TEXT("bag")))
		{
			BagFill.Add(TPair<FName, int32>(FName(*BSDev::Text(Item, TEXT("item"))), FMath::Max(1, FMath::RoundToInt32(BSDev::Number(Item, TEXT("count"), 1.f)))));
			bool bUse = false;
			if (Item->TryGetBoolField(TEXT("use"), bUse) && bUse)
			{
				BagUse.Add(FName(*BSDev::Text(Item, TEXT("item"))));
			}
		}
		BagSilver = FMath::RoundToInt32(BSDev::Number(Data, TEXT("silver"), 0.f));
		for (const TSharedPtr<FJsonObject>& Item : BSDev::Objects(Data, TEXT("bosses")))
		{
			Bosses.Add(TPair<FName, FString>(FName(*BSDev::Text(Item, TEXT("creature"))), BSDev::Text(Item, TEXT("place"))));
		}
		for (const TSharedPtr<FJsonObject>& Item : BSDev::Objects(Data, TEXT("tour")))
		{
			FBSDevTourStop Stop;
			Stop.Title = BSDev::Text(Item, TEXT("title"));
			Stop.Key = BSDev::Text(Item, TEXT("key"));
			Stop.Look = BSDev::Text(Item, TEXT("look"));
			Stop.Minutes = BSDev::Number(Item, TEXT("minutes"), 1.f);
			Stop.Lines = BSDev::Strings(Item, TEXT("lines"));
			Tour.Add(Stop);
		}
	}
	LoadQuests();
	UE_LOG(LogBrokenSky, Display, TEXT("BSDev: %d places, %d lights, %d gear sets, %d things for the bag, %d bosses, %d tour stops, %d quests, %d creature kinds"),
		Places.Num(), Times.Num(), GearSets.Num(), BagFill.Num(), Bosses.Num(), Tour.Num(), Quests.Num(), CreatureOrder.Num());
}

void UBSDevSubsystem::LoadQuests()
{
	if (const TSharedPtr<FJsonObject> Data = BSDev::ReadData(TEXT("quests.json")))
	{
		for (const TSharedPtr<FJsonObject>& Item : BSDev::Objects(Data, TEXT("quests")))
		{
			FBSDevQuest Quest;
			Quest.Id = FName(*BSDev::Text(Item, TEXT("id")));
			Quest.Title = BSDev::Text(Item, TEXT("title"));
			Quest.Region = BSDev::Text(Item, TEXT("region"));
			Quest.Level = FMath::RoundToInt32(BSDev::Number(Item, TEXT("level"), 1.f));
			Quest.Giver = FName(*BSDev::Text(Item, TEXT("giver")));
			Quest.TurnIn = FName(*BSDev::Text(Item, TEXT("turn_in")));
			const TSharedPtr<FJsonObject>* Before = nullptr;
			if (Item->TryGetObjectField(TEXT("prerequisites"), Before) && Before && Before->IsValid())
			{
				for (const FString& Word : BSDev::Strings(*Before, TEXT("quests_done")))
				{
					Quest.Before.Add(FName(*Word));
				}
				Quest.MinLevel = FMath::RoundToInt32(BSDev::Number(*Before, TEXT("min_level"), 0.f));
			}
			for (const TSharedPtr<FJsonObject>& Step : BSDev::Objects(Item, TEXT("steps")))
			{
				TArray<FBSDevQuestObjective> Objectives;
				for (const TSharedPtr<FJsonObject>& Goal : BSDev::Objects(Step, TEXT("objectives")))
				{
					FBSDevQuestObjective Objective;
					Objective.Id = FName(*BSDev::Text(Goal, TEXT("id")));
					Objective.Type = BSDev::Text(Goal, TEXT("type"));
					const TSharedPtr<FJsonObject>* Target = nullptr;
					if (Goal->TryGetObjectField(TEXT("target"), Target) && Target && Target->IsValid())
					{
						Objective.TargetKind = BSDev::Text(*Target, TEXT("kind"));
						Objective.TargetId = FName(*BSDev::Text(*Target, TEXT("id")));
					}
					Objective.Count = FMath::Max(1, FMath::RoundToInt32(BSDev::Number(Goal, TEXT("count"), 1.f)));
					Objective.Where = FName(*BSDev::Text(Goal, TEXT("where")));
					const FString Item2 = BSDev::Text(Goal, TEXT("item"));
					Objective.Item = Item2.IsEmpty() ? NAME_None : FName(*Item2);
					Objectives.Add(Objective);
				}
				if (Objectives.Num() > 0)
				{
					Quest.Steps.Add(Objectives);
				}
			}
			if (!Quest.Id.IsNone() && Quest.Steps.Num() > 0)
			{
				Quests.Add(Quest);
			}
		}
	}
	if (const TSharedPtr<FJsonObject> Data = BSDev::ReadData(TEXT("creatures.json")))
	{
		for (const TSharedPtr<FJsonObject>& Item : BSDev::Objects(Data, TEXT("creatures")))
		{
			const FName Id(*BSDev::Text(Item, TEXT("id")));
			CreatureNames.Add(Id, BSDev::Text(Item, TEXT("name")));
			CreatureOrder.Add(Id);
		}
	}
}

const FBSDevPlace* UBSDevSubsystem::FindPlace(FName Id) const
{
	return Places.FindByPredicate([Id](const FBSDevPlace& Place) { return Place.Id == Id; });
}

const FBSDevQuest* UBSDevSubsystem::FindQuest(FName Id) const
{
	return Quests.FindByPredicate([Id](const FBSDevQuest& Quest) { return Quest.Id == Id; });
}

bool UBSDevSubsystem::MakeDesignPlace(FName PlaceId, FBSDevPlace& Out) const
{
	if (const FBSDevPlace* Found = DesignPlaces.Find(PlaceId))
	{
		Out = *Found;
		return true;
	}
	return false;
}

// ---------------------------------------------------------------------------------------------- the actions

bool UBSDevSubsystem::Run(const FString& Line)
{
	const TArray<FString> W = BSDev::Words(Line);
	if (!IsPanelAllowed())
	{
		Say(TEXT("The admin panel is switched off ([/Script/BrokenSky.BSDevSettings] bEnabled)"), true);
		return false;
	}
	if (W.Num() == 0)
	{
		Say(TEXT("BSDev wants a word: panel, page, place, race, class, level, gear, bag, quest, spawn, party, time, photo, ui, god, fly, speed, slomo, tour, reset, status"), true);
		return false;
	}
	const FString Verb = W[0].ToLower();
	auto Arg = [&W](int32 Index) { return W.IsValidIndex(Index) ? W[Index] : FString(); };
	if (GetWorld()->GetNetMode() == NM_Client)
	{
		// Exercise the real permission boundary even when the panel is not visible.
		// Scripted negative tests use the same integer presets as clicks, without opening F1.
		if (FApp::IsUnattended() && Verb == TEXT("addonprobe") && W.Num() == 6)
		{
			SendRealmAddon(FCString::Atoi(*Arg(1)), FCString::Atoi(*Arg(2)), FCString::Atoi(*Arg(3)),
				FCString::Atoi(*Arg(4)), FCString::Atoi(*Arg(5)));
			return true;
		}
		const bool bWorldProbe = FApp::IsUnattended() && (Verb == TEXT("mount") || Verb == TEXT("visit")
			|| Verb == TEXT("spawn") || Verb == TEXT("clear") || Verb == TEXT("kick") || Verb == TEXT("freeze") || Verb == TEXT("mute")
			|| Verb == TEXT("heal") || Verb == TEXT("bring") || Verb == TEXT("goto") || Verb == TEXT("resurrect")
			|| Verb == TEXT("setgrade") || Verb == TEXT("guard") || Verb == TEXT("ipblock") || Verb == TEXT("iplist") || Verb == TEXT("banaccount") || Verb == TEXT("directory") || Verb == TEXT("maintenance") || Verb == TEXT("restart") || Verb == TEXT("saveall"));
		if (Verb == TEXT("query") && FApp::IsUnattended() && IsPlayerSearchActive())
		{
			for (TCHAR Ch : BSDev::Rest(W, 1))
				FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(Ch, FModifierKeysState(), 0, false));
			UE_LOG(LogBrokenSky, Display, TEXT("RealmSearch input matched=%d"), (bServerTools ? NoticeDraft : PlayerQuery) == BSDev::Rest(W, 1));
			EndPlayerSearch();
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
			return true;
		}
		if ((Verb == TEXT("level") || bWorldProbe) && W.Num() == 2 && Arg(1).IsNumeric())
		{
			FBSDevButton Request;
			Request.Line = Verb;
			Request.RealmValue = FCString::Atoi(*Arg(1));
			PressRealmButton(Request);
			return true;
		}
		if (Verb != TEXT("panel") && Verb != TEXT("page")) return false;
	}
	ACharacter* Hero = GetHero();

	if (Verb == TEXT("record"))
	{
		return RecordingAction(W);
	}
	if (Verb == TEXT("panel"))
	{
		SetPanelOpen(Arg(1).IsEmpty() || Arg(1) == TEXT("toggle") ? !bPanelOpen : BSDev::IsOn(W, 1), FString::Printf(TEXT("the line 'BSDev %s'"), *Line.TrimStartAndEnd()));
		return true;
	}
	if (Verb == TEXT("page"))
	{
		const int32 Found = PageByWord(BSDev::Rest(W, 1));
		if (Found == INDEX_NONE)
		{
			Say(FString::Printf(TEXT("No page '%s'"), *BSDev::Rest(W, 1)), true);
			return false;
		}
		SetPanelOpen(true, FString::Printf(TEXT("the line 'BSDev %s'"), *Line.TrimStartAndEnd()));
		SetPage(Found);
		return true;
	}
	if (Verb == TEXT("place"))
	{
		const FName Id(*Arg(1));
		if (const FBSDevPlace* Place = FindPlace(Id))
		{
			Teleport(*Place);
			return true;
		}
		FBSDevPlace Design;
		if (MakeDesignPlace(Id, Design))
		{
			Teleport(Design);
			return true;
		}
		Say(FString::Printf(TEXT("No place '%s' in %s or places.json"), *Arg(1), *UBSDevSettings::Get()->DataFile), true);
		return false;
	}
	if (Verb == TEXT("goto"))
	{
		// goto <x> <y> <yaw> [land | top <z> | exact <z>]
		const bool bHeight = Arg(4) == TEXT("top") || Arg(4) == TEXT("exact");
		if (W.Num() < 4 || !Arg(1).IsNumeric() || !Arg(2).IsNumeric() || !Arg(3).IsNumeric() || (bHeight && !Arg(5).IsNumeric()))
		{
			Say(TEXT("goto wants x, y and a yaw, and after top or exact a height"), true);
			return false;
		}
		FBSDevPlace Place;
		Place.Id = TEXT("point");
		Place.Name = FString::Printf(TEXT("%s, %s"), *Arg(1), *Arg(2));
		Place.At = FVector2D(FCString::Atof(*Arg(1)), FCString::Atof(*Arg(2)));
		Place.Yaw = FCString::Atof(*Arg(3));
		Place.Ground = Arg(4) == TEXT("top") ? EBSDevGround::Top : Arg(4) == TEXT("exact") ? EBSDevGround::Exact : EBSDevGround::Land;
		Place.Z = FCString::Atof(*Arg(5));
		Teleport(Place);
		return true;
	}
	if (Verb == TEXT("race"))
	{
		if (!Hero || Arg(1).IsEmpty())
		{
			Say(TEXT("race wants a race and m or f, and a hero"), true);
			return false;
		}
		const FString Sex = Arg(2).StartsWith(TEXT("f"), ESearchCase::IgnoreCase) || Arg(2).StartsWith(TEXT("w"), ESearchCase::IgnoreCase) ? TEXT("f") : TEXT("m");
		RunOnFoot({ FString::Printf(TEXT("BSBody %s %s %s"), *Arg(1).ToLower(), *Sex, *DevBody(Hero)->GetIdentity().ClassId.ToString()) });
		Say(FString::Printf(TEXT("A %s %s %s"), BSDev::RaceName(FName(*Arg(1).ToLower())), Sex == TEXT("f") ? TEXT("woman") : TEXT("man"), BSDev::ClassName(DevBody(Hero)->GetIdentity().ClassId)));
		return true;
	}
	if (Verb == TEXT("class"))
	{
		if (!Hero || Arg(1).IsEmpty())
		{
			Say(TEXT("class wants a class id (cl_knight ...) and a hero"), true);
			return false;
		}
		const FString Class = Arg(1).ToLower();
		RunOnFoot({ FString::Printf(TEXT("BSCombatClass %s"), *Class),
			FString::Printf(TEXT("BSBody %s %s %s"), *DevBody(Hero)->GetIdentity().RaceId.ToString(), DevBody(Hero)->GetIdentity().bFemale ? TEXT("f") : TEXT("m"), *Class) });
		Say(FString::Printf(TEXT("A %s now"), BSDev::ClassName(FName(*Class))));
		return true;
	}
	if (Verb == TEXT("level"))
	{
		if (!Arg(1).IsNumeric())
		{
			Say(TEXT("level wants a number from 1 to 25"), true);
			return false;
		}
		const int32 Level = FMath::Clamp(FCString::Atoi(*Arg(1)), 1, 25);
		Console(FString::Printf(TEXT("BSCombatLevel %d"), Level));
		Say(FString::Printf(TEXT("Level %d"), Level));
		return true;
	}
	if (Verb == TEXT("gear"))
	{
		GiveGear(Arg(1).IsEmpty() && Hero ? DevBody(Hero)->GetIdentity().ClassId : FName(*Arg(1).ToLower()));
		return true;
	}
	if (Verb == TEXT("bag"))
	{
		FillBag();
		return true;
	}
	if (Verb == TEXT("mount"))
	{
		// Another mount: off the one he rides first (the game refuses a mount while he sits on one), then on.
		const FName Id(*Arg(1));
		const UBSMountComponent* Mount = Hero ? Hero->FindComponentByClass<UBSMountComponent>() : nullptr;
		if (!Mount || Id.IsNone())
		{
			Say(TEXT("mount wants a mount's id (RidingHorse ...) and a hero"), true);
			return false;
		}
		if (Mount->HasMount() && Mount->GetSpec().Id == Id)
		{
			Say(FString::Printf(TEXT("He rides the %s already"), *Mount->GetSpec().DisplayName.ToString()));
			return true;
		}
		if (bFly)
		{
			SetFly(false);
		}
		// The panel's mount (its buttons, the tour) is never refused for a fight: mountnow ends the fight first and says what
		// truly happened; the player's own H key keeps the rule.
		if (!RunOnFoot({ FString::Printf(TEXT("BSDev mountnow %s"), *Id.ToString()) }))
		{
			Say(FString::Printf(TEXT("Off first, then on: %s"), *Id.ToString()));
		}
		return true;
	}
	if (Verb == TEXT("mountnow"))
	{
		// mountnow <id>: the panel's own mount, never refused for a fight (the owner's word, 22 Nov 2026): a fight he is in
		// is ended first, then the game's BSMount, whose other rules stand (not dead, not in the air, not afloat).
		const FName Id(*Arg(1));
		if (!Hero || Id.IsNone())
		{
			Say(TEXT("mountnow wants a mount's id and a hero"), true);
			return false;
		}
		UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
		const bool bFight = Unit && !Unit->IsDead() && Unit->IsInCombat();
		if (bFight)
		{
			Unit->EndCombat();
		}
		Console(FString::Printf(TEXT("BSMount %s"), *Id.ToString()));
		const UBSMountComponent* Mount = Hero->FindComponentByClass<UBSMountComponent>();
		if (Mount->HasMount() && Mount->GetSpec().Id == Id)
		{
			Say(FString::Printf(TEXT("Getting on: %s%s"), *Id.ToString(), bFight ? TEXT(" (he was in a fight: the panel ended it first)") : TEXT("")));
			return true;
		}
		Say(FString::Printf(TEXT("%s: refused by the game (%s)"), *Id.ToString(), Unit && Unit->IsDead() ? TEXT("he is dead") : TEXT("in the air, afloat, or no such mount")), true);
		return false;
	}
	if (Verb == TEXT("dismount"))
	{
		// Off, and nothing still waiting to put him on a mount.
		Queue.RemoveAll([](const FString& Queued)
		{
			const TArray<FString> Q = BSDev::Words(Queued);
			return Queued.StartsWith(TEXT("BSMount"), ESearchCase::IgnoreCase) || Queued.StartsWith(TEXT("BSDev mount"), ESearchCase::IgnoreCase)
				|| (Q.Num() >= 4 && Q[1].Equals(TEXT("afterfoot"), ESearchCase::IgnoreCase) && (Q[3].Equals(TEXT("BSMount"), ESearchCase::IgnoreCase)
					|| (Q.Num() >= 5 && Q[3].Equals(TEXT("BSDev"), ESearchCase::IgnoreCase) && Q[4].Equals(TEXT("mountnow"), ESearchCase::IgnoreCase))));
		});
		Console(TEXT("BSDismount"));
		Say(TEXT("Off the mount"));
		return true;
	}
	if (Verb == TEXT("waitfoot"))
	{
		// waitfoot <op>: the queue stands until the body the change was asked for is on its feet (Tick: getting on waited
		// out, then off); another body (or none) by now, or a dead one, and the change is not made.
		const int32 Op = Arg(1).IsNumeric() ? FCString::Atoi(*Arg(1)) : 0;
		bWaitFootOff = false;
		FootOkOp = 0;
		WaitFootOp = Op;
		FString Why;
		if (!IsFootOpHero(Op, Why))
		{
			EndFootWait(false, Why);
			return false;
		}
		bWaitFoot = true;
		WaitFootSince = BSDev::Clock();
		WaitFootPawn = Hero;
		return true;
	}
	if (Verb == TEXT("afterfoot"))
	{
		// afterfoot <op> <line>: done only if the wait of that same change ended with its body on its feet, and he is still
		// that body, alive and on foot (a line before it may have changed that).
		const int32 Op = Arg(1).IsNumeric() ? FCString::Atoi(*Arg(1)) : 0;
		const FString Inner = BSDev::Rest(W, 2);
		FString Why = TEXT("he was not on his feet");
		if (Op <= 0 || Op != FootOkOp || Inner.IsEmpty() || !IsFootOpHero(Op, Why) || !IsOnFoot(Hero))
		{
			Say(FString::Printf(TEXT("Not done (%s): %s"), *Why, *Inner), true);
			return false;
		}
		if (Inner.StartsWith(TEXT("BSDev "), ESearchCase::IgnoreCase))
		{
			return Run(Inner.Mid(6));
		}
		Console(Inner);
		return true;
	}
	if (Verb == TEXT("test"))
	{
		// A test's stand-in for another hand, never a button: 'test run <cm/s>' sets his run speed as a class or a mount that
		// set it would; 'test undying <0|1>' sets his unit's flag as a protection of the game's own would.
		const FString What = Arg(1).ToLower();
		UBSCombatComponent* Unit = Hero ? UBSCombatSubsystem::GetCombatOf(Hero) : nullptr;
		if (Hero && What == TEXT("run") && Arg(2).IsNumeric() && FCString::Atof(*Arg(2)) > 0.f)
		{
			DevBody(Hero)->SetRunSpeed(FCString::Atof(*Arg(2)));
			UE_LOG(LogBrokenSky, Display, TEXT("BSDev test: his run speed is now %.0f cm/s, set by another hand"), DevBody(Hero)->GetRunSpeed());
			return true;
		}
		if (Unit && What == TEXT("undying") && W.Num() == 3)
		{
			Unit->SetUndying(BSDev::IsOn(W, 2));
			UE_LOG(LogBrokenSky, Display, TEXT("BSDev test: his unit's undying flag is now %d, set by another hand"), Unit->IsUndying() ? 1 : 0);
			return true;
		}
		Say(TEXT("test wants 'run <cm/s>' or 'undying <0|1>', and a hero"), true);
		return false;
	}
	if (Verb == TEXT("quest"))
	{
		return QuestAction(FName(*Arg(1)), Arg(2).ToLower());
	}
	if (Verb == TEXT("spawn"))
	{
		const FName Id(*Arg(1));
		const int32 Count = FMath::Clamp(Arg(2).IsEmpty() ? 1 : FCString::Atoi(*Arg(2)), 1, 8);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const float Right = (static_cast<float>(Index) - static_cast<float>(Count - 1) * 0.5f) * 300.f;
			Console(FString::Printf(TEXT("BSCombatSpawn %s %.0f %.0f"), *Id.ToString(), UBSDevSettings::Get()->SpawnForwardCm, Right));
		}
		const FString* Name = CreatureNames.Find(Id);
		Say(FString::Printf(TEXT("%s%s in front of you"), Name ? **Name : *Id.ToString(), Count > 1 ? *FString::Printf(TEXT(" x%d"), Count) : TEXT("")));
		return true;
	}
	if (Verb == TEXT("party"))
	{
		TArray<FString> Members;
		if (Arg(1) == TEXT("four"))
		{
			Members = { TEXT("cl_knight"), TEXT("cl_mender"), TEXT("cl_archer"), TEXT("cl_mage") };
		}
		else if (!Arg(1).IsEmpty())
		{
			Members.Add(Arg(1).ToLower());
		}
		for (const FString& Member : Members)
		{
			Console(FString::Printf(TEXT("BSAIPartyOf %s 0"), *Member));
		}
		Console(TEXT("BSAIPartyHere"));
		const UBSAIPlayerSubsystem* AI = UBSAIPlayerSubsystem::Get(this);
		Say(FString::Printf(TEXT("The party: %d beside you"), AI ? AI->GetPlayerPartyIds().Num() : 0));
		return true;
	}
	if (Verb == TEXT("time"))
	{
		if (Arg(1).IsEmpty() || Arg(1) == TEXT("own"))
		{
			SetTime(nullptr);
			return true;
		}
		const FName Id(*Arg(1).ToLower());
		const FBSDevTime* Time = Times.FindByPredicate([Id](const FBSDevTime& T) { return T.Id == Id; });
		if (!Time)
		{
			Say(FString::Printf(TEXT("No light '%s'"), *Arg(1)), true);
			return false;
		}
		SetTime(Time);
		return true;
	}
	if (Verb == TEXT("photo"))
	{
		const FString What = Arg(1).ToLower();
		if (What == TEXT("close")) { Console(TEXT("BSPhotoCamHero 520 25 35 40")); }
		else if (What == TEXT("behind")) { Console(TEXT("BSPhotoCamHero 650 165 90 45")); }
		else if (What == TEXT("wide")) { Console(TEXT("BSPhotoCamHero 1600 150 350 55")); }
		else if (What == TEXT("freeze")) { Console(TEXT("BSPhotoFreeze 1")); }
		else if (What == TEXT("run")) { Console(TEXT("BSPhotoFreeze 0")); }
		else if (What == TEXT("dof")) { Console(TEXT("BSPhotoDof -1 2.8 36")); }
		else if (What == TEXT("nodof")) { Console(TEXT("BSPhotoDof 0 2.8 36")); }
		else if (What == TEXT("still")) { Console(FString::Printf(TEXT("BSPhotoShot dev_%s -1 0"), *FDateTime::UtcNow().ToString(TEXT("%H%M%S")))); }
		else if (What == TEXT("off"))
		{
			// The stills camera goes and gives the level its own sun back; the panel's light, if one was chosen, stays.
			Console(TEXT("BSPhotoOff"));
			const FName Kept = TimeId;
			const FBSDevTime* Time = Times.FindByPredicate([Kept](const FBSDevTime& T) { return T.Id == Kept; });
			if (Time)
			{
				SetTime(Time);
			}
		}
		else
		{
			Say(TEXT("photo wants close, behind, wide, freeze, run, dof, nodof, still or off"), true);
			return false;
		}
		Say(FString::Printf(TEXT("The photo camera: %s"), *What));
		return true;
	}
	if (Verb == TEXT("ui"))
	{
		const bool bShow = BSDev::IsOn(W, 1);
		Console(bShow ? TEXT("BSPhotoHide 0") : TEXT("BSPhotoHide 1"));
		Say(bShow ? TEXT("The interface is back") : TEXT("The interface is hidden (Alt+Z brings it back)"));
		return true;
	}
	if (Verb == TEXT("god")) { SetGod(BSDev::IsOn(W, 1)); return true; }
	if (Verb == TEXT("stamina")) { SetStamina(BSDev::IsOn(W, 1)); return true; }
	if (Verb == TEXT("fly")) { SetFly(BSDev::IsOn(W, 1)); return true; }
	if (Verb == TEXT("speed")) { SetSpeed(Arg(1).IsEmpty() ? 1.f : FCString::Atof(*Arg(1))); return true; }
	if (Verb == TEXT("slomo"))
	{
		const float Rate = Arg(1).IsEmpty() ? 1.f : FCString::Atof(*Arg(1));
		Console(FString::Printf(TEXT("BSSlomo %.2f"), Rate));
		Say(FString::Printf(TEXT("The game runs at %.0f percent"), FMath::Clamp(Rate, 0.02f, 4.f) * 100.f));
		return true;
	}
	if (Verb == TEXT("dashboard"))
	{
		UWorld* Wld = GetWorld();
		const int32 Fps = FMath::RoundToInt(1.f / FMath::Max(FApp::GetDeltaTime(), 0.0001f));
		const FString Net = Wld ? (Wld->GetNetMode()==NM_Standalone?TEXT("Standalone"):Wld->GetNetMode()==NM_DedicatedServer?TEXT("DedicatedServer"):Wld->GetNetMode()==NM_ListenServer?TEXT("ListenServer"):Wld->GetNetMode()==NM_Client?TEXT("Client"):TEXT("Other")) : TEXT("NoWorld");
		int32 Creatures = 0;
		if (Wld) { for (TActorIterator<ABSCreature> It(Wld); It; ++It) { ++Creatures; } }
		const int32 Players = Wld ? Wld->GetNumPlayerControllers() : 0;
		Say(FString::Printf(TEXT("Dashboard | Net: %s | FPS~%d | Player controllers: %d | Creatures spawned: %d | Time: %s | Addons: %s | Server config: Data/servers.json"),
			*Net, Fps, Players, Creatures, TimeId.IsNone() ? TEXT("level") : *TimeId.ToString(), *BSAddonsConfigPath()));
		return true;
	}
	if (Verb == TEXT("tickets"))
	{
		const FString Sub = Arg(1).ToLower();
		if (Sub == TEXT("add"))
		{
			FString Msg; for (int32 I = 2; I < W.Num(); ++I) { if (I > 2) Msg += TEXT(" "); Msg += W[I]; }
			if (Msg.IsEmpty()) { Say(TEXT("BSDev tickets add <message>"), true); return false; }
			TArray<TSharedPtr<FJsonValue>> Arr;
			if (!ReadTickets(Arr))
			{
				Say(TEXT("Could not read the local tickets. Nothing was saved."), true);
				return false;
			}
			TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
			O->SetStringField(TEXT("time"), FDateTime::UtcNow().ToIso8601());
			O->SetStringField(TEXT("msg"), Msg);
			Arr.Add(MakeShared<FJsonValueObject>(O));
			FString Out; const TSharedRef<TJsonWriter<>> Wr = TJsonWriterFactory<>::Create(&Out); FJsonSerializer::Serialize(Arr, Wr);
			if (!FFileHelper::SaveStringToFile(Out, *TicketPath()))
			{
				Say(TEXT("Could not save this ticket."), true);
				return false;
			}
			RefreshTickets();
			Say(FString::Printf(TEXT("Ticket saved (%d total): %s"), Arr.Num(), *Msg));
			return true;
		}
		RefreshTickets();
		Say(RecentTickets.Title, !RecentTickets.Note.IsEmpty());
		return true;
	}
	if (Verb == TEXT("server"))
	{
		const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data/servers.json"));
		FString Text; FFileHelper::LoadFileToString(Text, *Path);
		const FString Saved = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config/bs_servers.json"));
		FString SavedText; FFileHelper::LoadFileToString(SavedText, *Saved);
		Say(FString::Printf(TEXT("Server config (%s): %s\nSaved selection (%s): %s"), *Path, Text.IsEmpty() ? TEXT("missing") : *Text.Left(500), *Saved, SavedText.IsEmpty() ? TEXT("none") : *SavedText.Left(300)));
		return true;
	}
	if (Verb == TEXT("db"))
	{
		const FString Sub = Arg(1).ToLower();
		if (Sub == TEXT("items"))
		{
			Say(TEXT("Items DB: see game/Content/BrokenSky/Data/items (definitions). Use admin/web tools for live inspection."));
			return true;
		}
		if (Sub == TEXT("monsters") || Sub == TEXT("creatures"))
		{
			Say(TEXT("Creatures DB: see game/Content/BrokenSky/Data/creatures."));
			return true;
		}
		if (Sub == TEXT("quests"))
		{
			Say(FString::Printf(TEXT("Quests DB: %d quest entries loaded in dev panel. Data: game/Content/BrokenSky/Data/quests."), Quests.Num()));
			return true;
		}
		Say(TEXT("BSDev db wants: items, monsters, quests"), true);
		return false;
	}
	if (Verb == TEXT("addons"))
	{
		const FString Sub = Arg(1).ToLower();
		if (Sub == TEXT("inspect"))
		{
			if (UBSPluginAdmin* Admin = GetWorld() ? GetWorld()->GetSubsystem<UBSPluginAdmin>() : nullptr)
			{
				Admin->Toggle(false);
				Say(TEXT("Plugin inspection toggled (F10)."));
				return true;
			}
			Say(TEXT("Plugin inspection is not available here."), true);
			return false;
		}
		if (Sub == TEXT("status") || Sub == TEXT("list") || Sub == TEXT("refresh"))
		{
			Say(FString(TEXT("Add-ons (local config: ")) + BSAddonsConfigPath() + TEXT(")\n") + BSAddonStatusLine() + TEXT("F10 = plugin inspection. Env vars override local config. Some add-ons apply only at server start."));
			return true;
		}
		if (Sub == TEXT("enable") || Sub == TEXT("disable"))
		{
			const FString Id = Arg(2).ToLower();
			const TArray<FBSAddonDef> Definitions = BSAddonDefs();
			const FBSAddonDef* Def = Definitions.FindByPredicate([&Id](const FBSAddonDef& D) { return D.Id == Id; });
			if (!Def) { Say(TEXT("BSDev addons enable/disable wants: caldeira | p2p_trade | uo_respawn | llm_bots"), true); return false; }
			const FString Env = FPlatformMisc::GetEnvironmentVariable(*Def->Env);
			if (!Env.IsEmpty()) { Say(FString::Printf(TEXT("%s is controlled by %s."), *Def->Name, *Def->Env), true); return false; }
			TSharedPtr<FJsonObject> Cfg = LoadAddonsConfig();
			Cfg->SetBoolField(Def->Id, Sub == TEXT("enable"));
			SaveAddonsConfig(Cfg);
			Say(FString::Printf(TEXT("%s: %s (local config). Restart server if the addon is server-start only."), *Def->Name, Sub == TEXT("enable") ? TEXT("enabled") : TEXT("disabled")));
			return true;
		}
		if (Sub == TEXT("servers"))
		{
			Say(TEXT("Server config: game/Content/BrokenSky/Data/servers.json (edit host + game_port + login_port + query_port)."));
			return true;
		}
		if (Sub == TEXT("dungeonhere"))
		{
			if (ACharacter* H = GetHero())
			{
				const FVector L = H->GetActorLocation();
				// Update dev_panel.json dungeon_test entry in-place (simple text-safe replace).
				const FString PanelPath = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data/dev_panel.json"));
				FString Text;
				if (FFileHelper::LoadFileToString(Text, *PanelPath))
				{
					// Replace the dungeon_test at coords block (best effort).
					const FString NewAt = FString::Printf(TEXT("\"id\": \"dungeon_test\",\n      \"name\": \"Dungeon (test)\",\n      \"group\": \"Test\",\n      \"at\": [\n        %.0f,\n        %.0f\n      ],"), L.X, L.Y);
					const int32 Idx = Text.Find(TEXT("\"id\": \"dungeon_test\""));
					if (Idx != INDEX_NONE)
					{
						const int32 AtIdx = Text.Find(TEXT("\"at\": ["), Idx);
						const int32 EndIdx = Text.Find(TEXT("],"), AtIdx);
						if (AtIdx != INDEX_NONE && EndIdx != INDEX_NONE && EndIdx > AtIdx)
						{
							const FString Before = Text.Mid(0, AtIdx);
							const FString After = Text.Mid(EndIdx + 2);
							Text = Before + FString::Printf(TEXT("\"at\": [\n        %.0f,\n        %.0f\n      ]"), L.X, L.Y) + After;
							FFileHelper::SaveStringToFile(Text, *PanelPath);
							LoadData();
							Say(FString::Printf(TEXT("Dungeon test teleport set to current position: %.0f %.0f (dev_panel.json updated)."), L.X, L.Y));
							return true;
						}
					}
				}
				Say(FString::Printf(TEXT("Could not update dev_panel.json. Current position: %.0f %.0f %.0f"), L.X, L.Y, L.Z), true);
				return false;
			}
			Say(TEXT("No hero."), true);
			return false;
		}
		Say(TEXT("BSDev addons wants: inspect, status, list, enable <id>, disable <id>, servers, dungeonhere"), true);
		return false;
	}
	if (Verb == TEXT("tour"))
	{
		return RunTour(FCString::Atoi(*Arg(1)));
	}
	if (Verb == TEXT("title"))
	{
		SetPanelOpen(false, TEXT("the line 'BSDev title'"));
		Console(TEXT("BSUITitle 1"));
		Say(TEXT("The title"));
		return true;
	}
	if (Verb == TEXT("wait"))
	{
		WaitLeft = FMath::Max(FCString::Atof(*Arg(1)), 0.f);
		return true;
	}
	if (Verb == TEXT("reset"))
	{
		ResetAll();
		return true;
	}
	if (Verb == TEXT("status"))
	{
		LogStatus();
		return true;
	}
	Say(FString::Printf(TEXT("BSDev does not know '%s'"), *W[0]), true);
	return false;
}

// ---------------------------------------------------------------------------------------------- the teleport

void UBSDevSubsystem::Teleport(const FBSDevPlace& Place)
{
	ACharacter* Hero = GetHero();
	if (!Hero)
	{
		Say(TEXT("There is no hero to move"), true);
		return;
	}
	if (Hold.bActive || bCoverPending)
	{
		CancelHold(TEXT("another place was asked for"));
	}
	if (!Place.Line.IsEmpty())
	{
		// A thing of the quests: their own command (BSQuestGoto, with the values checked at load, not the data's text) puts
		// the hero before it; he counts as there only if the same body then stands beside that thing.
		const TWeakObjectPtr<ACharacter> Asked(Hero);
		Console(BSDev::QuestLine(Place.NearThing, Place.NearPoint, Place.NearCm, Place.NearYaw));
		Hero = GetHero();
		if (!Hero || Hero != Asked.Get())
		{
			LastPlace = NAME_None;
			Say(FString::Printf(TEXT("%s: NOT there (the player's hero changed with the move)"), *Place.Name), true);
			return;
		}
		const FVector After = Hero->GetActorLocation();
		bool bThere = false;
		FString Detail = FString::Printf(TEXT("no %s in this level"), *Place.NearThing.ToString());
		FVector Thing = FVector::ZeroVector;
		UBSQuestSubsystem* QuestSystem = UBSQuestSubsystem::Get(this);
		if (QuestSystem && QuestSystem->GetThingLocation(Place.NearThing, Place.NearPoint - 1, Thing))
		{
			const float Off = FVector2D::Distance(FVector2D(After.X, After.Y), FVector2D(Thing.X, Thing.Y));
			bThere = Off <= Place.NearCm + 150.f && FMath::Abs(After.Z - Thing.Z) < 400.f;
			Detail = FString::Printf(TEXT("%.0f cm from %s"), Off, *Place.NearThing.ToString());
		}
		const float HalfHeight = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		LastPlace = bThere ? Place.Id : NAME_None;
		LastFeet = After - FVector(0.0, 0.0, HalfHeight + 4.0);
		LastTarget = FVector2D(After.X, After.Y);
		LastTargetCm = 100.f;
		Say(FString::Printf(TEXT("%s: %s (%s)"), *Place.Name, bThere ? TEXT("there") : TEXT("NOT there"), *Detail), !bThere);
		return;
	}
	TWeakObjectPtr<UBSDevSubsystem> Self(this);
	TWeakObjectPtr<ACharacter> Requested(Hero);
	const FBSDevPlace Copy = Place;
	const int32 Id = ++NextHoldId;
	PendingId = Id;
	PendingPawn = Hero;
	PendingName = Place.Name;
	bCoverPending = true;
	CoverAsked = BSDev::Clock();
	auto Move = [Self, Copy, Id, Requested]()
	{
		if (UBSDevSubsystem* Dev = Self.Get())
		{
			Dev->BeginHoldFor(Copy, Id, Requested);
		}
	};
	if (!UBSLoadingSubsystem::CoverThen(this, FString::Printf(TEXT("the admin panel: %s"), *Place.Name), Move))
	{
		Move();
	}
	else
	{
		Say(FString::Printf(TEXT("Going to %s"), *Place.Name));
	}
}

void UBSDevSubsystem::BeginHoldFor(const FBSDevPlace& Place, int32 Id, TWeakObjectPtr<ACharacter> Requested)
{
	if (Id != PendingId)
	{
		// A late call of the loading screen for a request that was given up or replaced: it moves nobody.
		UE_LOG(LogBrokenSky, Display, TEXT("BSDev: the move to %s (request %d) was given up before it could be made"), *Place.Name, Id);
		return;
	}
	if (BSDev::Clock() - CoverAsked > UBSDevSettings::Get()->CoverWaitSeconds)
	{
		// Later than the queue may wait: given up here, before the frame's own check could see it.
		CancelHold(TEXT("the loading screen made the move too late"));
		return;
	}
	PendingId = 0;
	bCoverPending = false;
	PendingPawn.Reset();
	ACharacter* Hero = GetHero();
	if (!Hero || Hero != Requested.Get())
	{
		LastPlace = NAME_None;
		Say(FString::Printf(TEXT("%s: the player's hero changed before the move; nobody was moved"), *Place.Name), true);
		return;
	}
	BeginHold(Place);
	Hold.Id = Id;
	Hold.Pawn = Hero;
}

void UBSDevSubsystem::CancelHold(const FString& Why)
{
	const bool bWasPending = bCoverPending;
	bCoverPending = false;
	PendingId = 0;
	PendingPawn.Reset();
	if (Hold.bActive)
	{
		Hold.bActive = false;
		if (ACharacter* Held = Hold.Pawn.Get())
		{
			// Back where he stood before the move, moving as he did then: the place's floor may never have loaded.
			Held->SetActorLocation(Hold.From, false, nullptr, ETeleportType::TeleportPhysics);
			UCharacterMovementComponent* Move = Held->GetCharacterMovement();
			Move->StopMovementImmediately();
			if (bFly && Held == GetHero())
			{
				Move->SetMovementMode(MOVE_Flying);
				bFlightStarted = true;
			}
			else
			{
				// The panel's flight switched off while he was held stays off.
				Move->SetMovementMode(BSDev::ModeBefore(Hold.FromMode.GetValue(), Hold.bFromPanelFlight, bFly && Held == GetHero()), Hold.FromCustomMode);
			}
		}
		LastPlace = NAME_None;
		Say(FString::Printf(TEXT("%s: given up (%s); he is back where he was"), *Hold.Place.Name, *Why), true);
	}
	else if (bWasPending)
	{
		LastPlace = NAME_None;
		Say(FString::Printf(TEXT("%s: given up (%s)"), *PendingName, *Why), true);
	}
}

void UBSDevSubsystem::BeginHold(const FBSDevPlace& Place)
{
	ACharacter* Hero = GetHero();
	if (!Hero)
	{
		return;
	}
	if (Hero->FindComponentByClass<UBSGlideComponent>()->IsGliding())
	{
		Hero->FindComponentByClass<UBSGlideComponent>()->EndGlide();
	}
	Hold = FHold();
	Hold.bActive = true;
	Hold.Pawn = Hero;
	Hold.Place = Place;
	Hold.Began = BSDev::Clock();
	Hold.From = Hero->GetActorLocation();
	const float HalfHeight = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	UCharacterMovementComponent* Move = Hero->GetCharacterMovement();
	Hold.FromMode = Move->MovementMode;
	Hold.FromCustomMode = Move->CustomMovementMode;
	Hold.bFromPanelFlight = bFlightStarted && Move->MovementMode == MOVE_Flying;
	FVector Ground = FVector::ZeroVector;
	if (FindGround(Place, Ground, Hold.Away, Hold.bOpen))
	{
		Hold.bGround = true;
		Hold.Ground = Ground;
		Hero->SetActorLocation(Ground + FVector(0.0, 0.0, HalfHeight + 3.f), false, nullptr, ETeleportType::TeleportPhysics);
	}
	else
	{
		// No ground under the point yet: he waits at the point's height hint (or his own), held still in the air.
		const double Z = Place.Z != 0.f ? Place.Z : Hero->GetActorLocation().Z;
		Hero->SetActorLocation(FVector(Place.At.X, Place.At.Y, Z), false, nullptr, ETeleportType::TeleportPhysics);
	}
	Move->StopMovementImmediately();
	Move->DisableMovement();
	FaceView(Place, Hold.bGround ? Hold.Ground : Hero->GetActorLocation());
	Say(FString::Printf(TEXT("%s: waiting for the place to load"), *Place.Name));
}

bool UBSDevSubsystem::FindGround(const FBSDevPlace& Place, FVector& OutGround, float& OutAway, bool& bOutOpen, const ACharacter* ForHero) const
{
	const UWorld* World = GetWorld();
	const ACharacter* Hero = ForHero ? ForHero : GetHero();
	if (!World || !Hero)
	{
		return false;
	}
	const float HalfHeight = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const float Radius = Hero->GetCapsuleComponent()->GetScaledCapsuleRadius();
	OutAway = 0.f;
	bOutOpen = true;
	switch (Place.Ground)
	{
	case EBSDevGround::Exact:
		OutGround = FVector(Place.At.X, Place.At.Y, Place.Z - HalfHeight - 3.f);
		return true;
	case EBSDevGround::Top:
	{
		// The first walkable top under the height hint; what is too steep to stand on (a roof's slope, a rail) is passed.
		FCollisionQueryParams Params(TEXT("BSDevTop"), true, Hero);
		const float Search = UBSDevSettings::Get()->TopSearchCm;
		FVector From(Place.At.X, Place.At.Y, Place.Z + Search);
		const FVector To(Place.At.X, Place.At.Y, Place.Z - Search * 2.f);
		for (int32 Try = 0; Try < 8; ++Try)
		{
			FHitResult Hit;
			if (!World->LineTraceSingleByObjectType(Hit, From, To, FCollisionObjectQueryParams(ECC_WorldStatic), Params))
			{
				return false;
			}
			if (Hit.ImpactNormal.Z >= 0.7f && UBSSaveSubsystem::HasRoomAt(World, Hero, Hit.ImpactPoint, HalfHeight, Radius, Hit.GetComponent()))
			{
				OutGround = Hit.ImpactPoint;
				return true;
			}
			From = Hit.ImpactPoint - FVector(0.0, 0.0, 5.0);
		}
		return false;
	}
	case EBSDevGround::Land:
	default:
		return UBSSaveSubsystem::FindOpenGroundNear(World, Hero, Place.At, HalfHeight, Radius, UBSDevSettings::Get()->OpenGroundSearchCm, OutGround, OutAway, bOutOpen);
	}
}

void UBSDevSubsystem::TickHold()
{
	const double Now = BSDev::Clock();
	ACharacter* Hero = Hold.Pawn.Get();
	if (!Hero)
	{
		Hold.bActive = false;
		LastPlace = NAME_None;
		Say(FString::Printf(TEXT("%s: the held hero is gone"), *Hold.Place.Name), true);
		return;
	}
	if (Hero != GetHero())
	{
		CancelHold(TEXT("the player's hero changed"));
		return;
	}
	if (Now < Hold.NextTry)
	{
		return;
	}
	Hold.NextTry = Now + 0.25;
	++Hold.Tries;
	const UBSDevSettings* Settings = UBSDevSettings::Get();
	const float Held = static_cast<float>(Now - Hold.Began);

	// The ground again, every try: what was found before counts only if it is still found now.
	FVector Ground = FVector::ZeroVector;
	float Away = 0.f;
	bool bOpen = false;
	Hold.bGround = FindGround(Hold.Place, Ground, Away, bOpen);
	if (Hold.bGround)
	{
		Hold.Ground = Ground;
		Hold.Away = Away;
		Hold.bOpen = bOpen;
	}

	// What still loads: sub-levels being loaded or shown, and textures and meshes waiting to stream.
	int32 Levels = 0;
	if (const UWorld* World = GetWorld())
	{
		for (const ULevelStreaming* Streaming : World->GetStreamingLevels())
		{
			if (Streaming && Streaming->ShouldBeLoaded() && !Streaming->IsLevelVisible())
			{
				++Levels;
			}
		}
	}
	const int32 Wanting = IStreamingManager::Get().GetNumWantingResources();
	const bool bLevels = Levels == 0;
	const bool bStreamed = Wanting == 0 || Held >= Settings->HoldStreamingSeconds;
	if (Hold.bGround && Held >= Settings->HoldMinSeconds && bLevels && bStreamed)
	{
		FinishHold(true, FString::Printf(TEXT("%.1f s, %s"), Held, Wanting == 0 ? TEXT("everything loaded") : *FString::Printf(TEXT("%d textures and meshes still on their way"), Wanting)));
	}
	else if (Held >= Settings->HoldMaxSeconds)
	{
		FinishHold(Hold.bGround, FString::Printf(TEXT("the longest wait passed (%.1f s): %s%s%s"), Held, Hold.bGround ? TEXT("") : TEXT("no ground found; "),
			bLevels ? TEXT("") : *FString::Printf(TEXT("%d levels loading; "), Levels), bStreamed ? TEXT("") : *FString::Printf(TEXT("%d textures and meshes waiting"), Wanting)));
	}
}

void UBSDevSubsystem::FinishHold(bool bReady, const FString& Why)
{
	ACharacter* Hero = Hold.Pawn.Get();
	const FBSDevPlace Place = Hold.Place;
	Hold.bActive = false;
	if (!Hero)
	{
		LastPlace = NAME_None;
		return;
	}
	// The ground once more at the moment he is let go: it must be there now, near the point asked for.
	FVector Ground = FVector::ZeroVector;
	float Away = 0.f;
	bool bOpen = false;
	bool bGround = FindGround(Place, Ground, Away, bOpen);
	const float Allowed = Place.Ground == EBSDevGround::Land ? UBSDevSettings::Get()->OpenGroundSearchCm + 100.f : 100.f;
	const float FromPoint = bGround ? FVector2D::Distance(FVector2D(Ground.X, Ground.Y), Place.At) : 0.f;
	if (bGround && FromPoint > Allowed)
	{
		bGround = false;
	}
	UCharacterMovementComponent* Move = Hero->GetCharacterMovement();
	const float HalfHeight = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	if (bGround)
	{
		Hero->SetActorLocation(Ground + FVector(0.0, 0.0, HalfHeight + 3.f), false, nullptr, ETeleportType::TeleportPhysics);
		LastPlace = Place.Id;
		LastFeet = Ground;
		LastTarget = Place.At;
		LastTargetCm = Allowed;
	}
	else
	{
		// Nothing to stand on near the point: back where he was, rather than a fall through the world.
		Hero->SetActorLocation(Hold.From, false, nullptr, ETeleportType::TeleportPhysics);
		LastPlace = NAME_None;
	}
	Move->StopMovementImmediately();
	if (bFly)
	{
		Move->SetMovementMode(MOVE_Flying);
		bFlightStarted = true;
	}
	else if (bGround)
	{
		Move->SetMovementMode(MOVE_Walking);
	}
	else
	{
		// Back where he was, moving as he did then (but not in the panel's flight if that was switched off meanwhile).
		Move->SetMovementMode(BSDev::ModeBefore(Hold.FromMode.GetValue(), Hold.bFromPanelFlight, bFly), Hold.FromCustomMode);
	}
	FaceView(Place, Hero->GetActorLocation());
	if (bGround)
	{
		Say(FString::Printf(TEXT("%s: there, %s (%s)"), *Place.Name,
			FromPoint < 50.f ? TEXT("on its point") : *FString::Printf(TEXT("%s %.0f m from its point"), bOpen ? TEXT("open ground") : TEXT("the land"), FromPoint / 100.f), *Why), !bReady);
		UE_LOG(LogBrokenSky, Display, TEXT("BSDev place %s: x=%.0f y=%.0f z=%.0f yaw=%.1f"), *Place.Id.ToString(), Ground.X, Ground.Y, Ground.Z, DevBody(Hero)->GetFacingYaw());
	}
	else
	{
		Say(FString::Printf(TEXT("%s: no ground there, he is back where he was (%s)"), *Place.Name, *Why), true);
	}
}

void UBSDevSubsystem::FaceView(const FBSDevPlace& Place, const FVector& Feet)
{
	ACharacter* Hero = GetHero();
	APlayerController* Controller = GetController();
	if (!Hero || !Controller)
	{
		return;
	}
	float Yaw = Place.Yaw;
	if (Place.bLook)
	{
		Yaw = static_cast<float>(FVector(Place.Look.X - Feet.X, Place.Look.Y - Feet.Y, 0.0).Rotation().Yaw);
	}
	else if (Hold.bActive && Hold.Away > 300.f)
	{
		// Put away from the place's point: he looks back at it.
		Yaw = static_cast<float>(FVector(Place.At.X - Feet.X, Place.At.Y - Feet.Y, 0.0).Rotation().Yaw);
	}
	DevBody(Hero)->SetFacingYaw(Yaw);
	Hero->SetActorRotation(FRotator(0.f, Yaw, 0.f));
	Controller->SetControlRotation(FRotator(Place.Pitch, Yaw, 0.f));
}

// ---------------------------------------------------------------------------------------------- god, flight, speed

void UBSDevSubsystem::SetGod(bool bOn)
{
	bGod = bOn;
	SyncGod(GetHero());
	Say(bOn ? TEXT("God mode: no blow takes his last point of health, and his health is kept full") : TEXT("God mode is off"));
}

void UBSDevSubsystem::SetFly(bool bOn)
{
	ACharacter* Hero = GetHero();
	bFly = bOn;
	if (Hero)
	{
		SyncCheatPawn(Hero);
		if (bOn)
		{
			if (Hero->FindComponentByClass<UBSMountComponent>()->HasMount())
			{
				Console(TEXT("BSDismount"));
			}
		}
		else
		{
			GiveBackFlight(Hero);
		}
	}
	Say(bOn ? TEXT("Flight: W goes where the camera looks, Space climbs, V sinks") : TEXT("Flight is off"));
}

void UBSDevSubsystem::SetSpeed(float Factor)
{
	Speed = FMath::Clamp(Factor, 0.25f, 6.f);
	if (ACharacter* Hero = GetHero())
	{
		SyncCheatPawn(Hero);
		if (FMath::IsNearlyEqual(Speed, 1.f))
		{
			GiveBackSpeed(Hero);
		}
		else
		{
			ApplySpeed(Hero);
		}
	}
	Say(FString::Printf(TEXT("Speed x%.1f on foot (a mount keeps its own gallop)"), Speed));
}

void UBSDevSubsystem::SyncCheatPawn(ACharacter* Hero)
{
	if (Hero == CheatPawn.Get())
	{
		return;
	}
	// The old body gets back only what the panel changed on it (its run speed, its flight), and only if nobody has
	// changed it since; the new one's own numbers are taken when the panel first changes them.
	ACharacter* Old = CheatPawn.Get();
	GiveBackSpeed(Old);
	GiveBackFlight(Old);
	CheatPawn = Hero;
	if (Hero && !FMath::IsNearlyEqual(Speed, 1.f))
	{
		ApplySpeed(Hero);
	}
}

void UBSDevSubsystem::SetStamina(bool bOn)
{
	bStamina = bOn;
	SyncStamina(GetHero());
	Say(bOn ? TEXT("Endless stamina: a gallop spends nothing and the bar stays full") : TEXT("Endless stamina is off"));
}

void UBSDevSubsystem::SyncStamina(ACharacter* Hero)
{
	// As god mode's flag: on the player's hero's own mount component only, and taken off one the switch left behind.
	UBSMountComponent* Want = bStamina && Hero ? Hero->FindComponentByClass<UBSMountComponent>() : nullptr;
	UBSMountComponent* Had = StaminaMount.Get();
	if (Had != Want && Had)
	{
		Had->SetGallopEndless(false);
	}
	StaminaMount = Want;
	if (Want && !Want->IsGallopEndless())
	{
		Want->SetGallopEndless(true);
	}
}

void UBSDevSubsystem::SyncGod(ACharacter* Hero)
{
	// The panel's flag sits on exactly one unit, the player's hero's own, and only while god mode is on: a unit replaced on
	// the same body, another body, Back to normal and the world's end each take it off the unit that had it. A unit the
	// game itself had made undying keeps that: the panel takes off only a flag it set.
	UBSCombatComponent* Want = bGod && Hero ? UBSCombatSubsystem::GetCombatOf(Hero) : nullptr;
	UBSCombatComponent* Had = GodUnit.Get();
	if (Had != Want)
	{
		if (Had && bGodSetFlag)
		{
			Had->SetUndying(false);
		}
		GodUnit = Want;
		bGodSetFlag = false;
	}
	if (Want && !Want->IsUndying())
	{
		Want->SetUndying(true);
		bGodSetFlag = true;
	}
}

void UBSDevSubsystem::ApplySpeed(ACharacter* Hero)
{
	// The body's own run speed: taken at the panel's first change, and again whenever another hand (a class, a mount) has
	// changed it since the panel's last write, so that every factor, and x1, work from that body's true speed.
	if (!bSpeedApplied || !FMath::IsNearlyEqual(DevBody(Hero)->GetRunSpeed(), AppliedRunSpeed, 0.5f))
	{
		BaseRunSpeed = DevBody(Hero)->GetRunSpeed();
		bSpeedApplied = true;
	}
	DevBody(Hero)->SetRunSpeed(BaseRunSpeed * Speed);
	AppliedRunSpeed = DevBody(Hero)->GetRunSpeed();
}

void UBSDevSubsystem::GiveBackSpeed(ACharacter* Body)
{
	if (bSpeedApplied && Body)
	{
		// His own speed if the panel's write still stands; another hand's, if that came after it.
		if (FMath::IsNearlyEqual(DevBody(Body)->GetRunSpeed(), AppliedRunSpeed, 0.5f))
		{
			DevBody(Body)->SetRunSpeed(BaseRunSpeed);
		}
		GivenBackPawn = Body;
		GivenBackRunSpeed = DevBody(Body)->GetRunSpeed();
	}
	bSpeedApplied = false;
	BaseRunSpeed = -1.f;
}

void UBSDevSubsystem::GiveBackFlight(ACharacter* Body)
{
	UCharacterMovementComponent* Move = Body ? Body->GetCharacterMovement() : nullptr;
	if (bFlightApplied && Move)
	{
		if (FMath::IsNearlyEqual(Move->BrakingDecelerationFlying, AppliedFlyBraking, 0.5f))
		{
			Move->BrakingDecelerationFlying = BaseFlyBraking;
		}
		if (FMath::IsNearlyEqual(Move->MaxFlySpeed, AppliedMaxFlySpeed, 0.5f))
		{
			Move->MaxFlySpeed = BaseMaxFlySpeed;
		}
	}
	// Down out of flight only when the panel put him in it (a flight of the game's own is left as it is).
	if (bFlightStarted && Move && Move->MovementMode == MOVE_Flying && !Body->FindComponentByClass<UBSSwimComponent>()->IsSwimming())
	{
		Move->SetMovementMode(MOVE_Falling);
	}
	bFlightApplied = false;
	bFlightStarted = false;
}

bool UBSDevSubsystem::IsOnFoot(const ACharacter* Hero) const
{
	const UBSMountComponent* Mount = Hero ? Hero->FindComponentByClass<UBSMountComponent>() : nullptr;
	return Hero && (!Mount || Mount->GetState() == EBSMountState::OnFoot);
}

bool UBSDevSubsystem::RunOnFoot(const TArray<FString>& Lines)
{
	ACharacter* Hero = GetHero();
	if (!Hero || !Hero->FindComponentByClass<UBSMountComponent>() || (IsOnFoot(Hero) && !bWaitFoot))
	{
		for (const FString& Line : Lines)
		{
			if (Line.StartsWith(TEXT("BSDev "), ESearchCase::IgnoreCase))
			{
				Run(Line.Mid(6));
			}
			else
			{
				Console(Line);
			}
		}
		return true;
	}
	// In the saddle, or getting on or off: off first (the game turns getting on into getting off), then the queue waits
	// until this body stands, then the lines; if it does not (another body, a death, the wait runs out), they are not done.
	// The change is bound to the body it was asked for: a later body never gets it.
	const int32 Op = ++NextFootOp;
	FootOps.Emplace(Op, TWeakObjectPtr<ACharacter>(Hero));
	if (FootOps.Num() > 16)
	{
		FootOps.RemoveAt(0);
	}
	TArray<FString> Steps;
	const EBSMountState State = Hero->FindComponentByClass<UBSMountComponent>()->GetState();
	if (State == EBSMountState::Mounted || State == EBSMountState::GettingOn)
	{
		Steps.Add(TEXT("BSDismount"));
	}
	Steps.Add(FString::Printf(TEXT("BSDev waitfoot %d"), Op));
	for (const FString& Line : Lines)
	{
		Steps.Add(FString::Printf(TEXT("BSDev afterfoot %d %s"), Op, *Line));
	}
	Enqueue(Steps);
	return false;
}

bool UBSDevSubsystem::IsFootOpHero(int32 Op, FString& Why) const
{
	const TPair<int32, TWeakObjectPtr<ACharacter>>* Entry = FootOps.FindByPredicate([Op](const TPair<int32, TWeakObjectPtr<ACharacter>>& E) { return E.Key == Op; });
	const ACharacter* Hero = GetHero();
	if (!Entry || !Entry->Value.IsValid() || !Hero || Hero != Entry->Value.Get())
	{
		Why = TEXT("the player's hero is not the body it was asked for");
		return false;
	}
	if (const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero); Unit && Unit->IsDead())
	{
		Why = TEXT("he is dead");
		return false;
	}
	return true;
}

void UBSDevSubsystem::EndFootWait(bool bOk, const FString& Why)
{
	bWaitFoot = false;
	FootOkOp = bOk ? WaitFootOp : 0;
	WaitFootOp = 0;
	WaitFootPawn.Reset();
	if (!bOk)
	{
		Say(FString::Printf(TEXT("The change waited for him to stand and is not made: %s"), *Why), true);
	}
}

void UBSDevSubsystem::TickCheats(float DeltaTime)
{
	ACharacter* Hero = GetHero();
	if (Hero != CheatPawn.Get() && (bFly || !FMath::IsNearlyEqual(Speed, 1.f) || CheatPawn.IsValid() || bSpeedApplied || bFlightApplied))
	{
		SyncCheatPawn(Hero);
	}
	SyncGod(Hero);
	SyncStamina(Hero);
	if (!Hero)
	{
		return;
	}
	if (bGod)
	{
		if (UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero); Unit && !Unit->IsDead() && Unit->GetHealth() < Unit->GetMaxHealth())
		{
			Unit->SetHealthForTest(Unit->GetMaxHealth());
		}
	}
	if (bFly && !Hold.bActive && !bCoverPending && IsOnFoot(Hero))
	{
		const UBSDevSettings* Settings = UBSDevSettings::Get();
		UCharacterMovementComponent* Move = Hero->GetCharacterMovement();
		if (Hero->FindComponentByClass<UBSGlideComponent>()->IsGliding())
		{
			Hero->FindComponentByClass<UBSGlideComponent>()->EndGlide();
		}
		// The body's own numbers: before the panel's first change of them, and again whenever another hand has changed one
		// since the panel's last write (what is given back is then that hand's).
		if (!bFlightApplied || !FMath::IsNearlyEqual(Move->BrakingDecelerationFlying, AppliedFlyBraking, 0.5f))
		{
			BaseFlyBraking = Move->BrakingDecelerationFlying;
		}
		if (!bFlightApplied || !FMath::IsNearlyEqual(Move->MaxFlySpeed, AppliedMaxFlySpeed, 0.5f))
		{
			BaseMaxFlySpeed = Move->MaxFlySpeed;
		}
		bFlightApplied = true;
		if (Move->MovementMode != MOVE_Flying && !Hero->FindComponentByClass<UBSSwimComponent>()->IsSwimming())
		{
			Move->SetMovementMode(MOVE_Flying);
			bFlightStarted = true;
		}
		Move->MaxFlySpeed = Settings->FlySpeed * Speed;
		Move->BrakingDecelerationFlying = Settings->FlyBraking;
		AppliedMaxFlySpeed = Move->MaxFlySpeed;
		AppliedFlyBraking = Move->BrakingDecelerationFlying;
		float Up = 0.f;
		if (const APlayerController* Controller = GetController())
		{
			if (Controller->IsInputKeyDown(Settings->FlyUpKey))
			{
				Up += 1.f;
			}
			if (Controller->IsInputKeyDown(Settings->FlyDownKey))
			{
				Up -= 1.f;
			}
			// Forward goes where the camera looks: looking up or down climbs or sinks.
			const float Pitch = FRotator::NormalizeAxis(Controller->GetControlRotation().Pitch);
			const float Forward = static_cast<float>(DevBody(Hero)->GetMoveIntent().X);
			if (FMath::Abs(Pitch) > Settings->FlyPitchDeadZone && Forward != 0.f)
			{
				Up += FMath::Sin(FMath::DegreesToRadians(Pitch)) * Forward * 1.5f;
			}
		}
		if (Up != 0.f)
		{
			Hero->AddMovementInput(FVector::UpVector, FMath::Clamp(Up, -1.f, 1.f));
		}
	}
}

// ---------------------------------------------------------------------------------------------- time of day

void UBSDevSubsystem::SetTime(const FBSDevTime* Time)
{
	// Leave the authored actor and its properties alone. Only the movable lights of this world change.
	if (GetWorld()->GetNetMode() != NM_Standalone && !(GetWorld()->GetNetMode() == NM_Client && (!Time || HasRealmPanelAccess())))
	{
		return;
	}
	UDirectionalLightComponent* Sun = BSSun::Find(GetWorld());
	ABSSky* Sky = BSSun::Sky(GetWorld());
	USkyLightComponent* Fill = Sky ? Sky->FindComponentByClass<USkyLightComponent>() : nullptr;
	if (!Sun)
	{
		Say(TEXT("No sun here"), true);
		return;
	}
	if (!Time)
	{
		if (!TimeId.IsNone())
		{
			Sun->SetWorldRotation(OriginalSun);
			Sun->SetIntensity(OriginalLux);
			Sun->SetLightColor(OriginalColour);
			if (Fill) Fill->SetIntensity(OriginalSky);
		}
		TimeId = NAME_None;
		SetPlayExposure(0.f);
		Say(TEXT("The level's own light"));
		return;
	}
	if (TimeId.IsNone())
	{
		OriginalSun = Sun->GetComponentRotation();
		OriginalLux = Sun->Intensity;
		OriginalColour = Sun->GetLightColor();
		OriginalSky = Fill ? Fill->Intensity : 0.f;
	}
	Sun->SetWorldRotation(FRotator(-Time->Elevation, Time->TravelYaw, 0.f));
	Sun->SetIntensity(Time->Lux > 0.f ? Time->Lux : OriginalLux);
	Sun->SetLightColor(Time->Colour == FLinearColor::Black ? OriginalColour : Time->Colour);
	if (Fill) Fill->SetIntensity(OriginalSky * (Time->Id == TEXT("last_light") ? 0.52f : 1.f));
	TimeId = Time->Id;
	SetPlayExposure(Time->Bias);
	Say(Time->Name);
}

void UBSDevSubsystem::SetPlayExposure(float Bias)
{
	// BSPhotoSun's bias is the stills camera's; the play camera gets the same stops from an unbound volume of its own.
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (!ExposureVolume && !FMath::IsNearlyZero(Bias))
	{
		FActorSpawnParameters Spawn;
		Spawn.ObjectFlags |= RF_Transient;
		ExposureVolume = World->SpawnActor<APostProcessVolume>(Spawn);
		if (ExposureVolume)
		{
			ExposureVolume->bUnbound = true;
			ExposureVolume->Priority = 1000.f;
		}
	}
	if (ExposureVolume)
	{
		ExposureVolume->Settings.bOverride_AutoExposureBias = !FMath::IsNearlyZero(Bias);
		ExposureVolume->Settings.AutoExposureBias = Bias;
		ExposureVolume->BlendWeight = FMath::IsNearlyZero(Bias) ? 0.f : 1.f;
	}
}

// ---------------------------------------------------------------------------------------------- gear, the bag, quests, the tour

void UBSDevSubsystem::GiveGear(FName ClassId)
{
	const TArray<FName>* Set = GearSets.Find(ClassId);
	if (!Set || Set->Num() == 0)
	{
		Say(FString::Printf(TEXT("No set of gear for '%s' in %s"), *ClassId.ToString(), *UBSDevSettings::Get()->DataFile), true);
		return;
	}
	for (const FName& Item : *Set)
	{
		Console(FString::Printf(TEXT("BSBagGive %s 1"), *Item.ToString()));
		Console(FString::Printf(TEXT("BSBagUse %s None"), *Item.ToString()));
	}
	Say(FString::Printf(TEXT("The %s's whole gear: %d pieces put on"), BSDev::ClassName(ClassId), Set->Num()));
}

void UBSDevSubsystem::FillBag()
{
	// A bag that adds slots first, put to use, then everything else.
	for (const FName& Item : BagUse)
	{
		Console(FString::Printf(TEXT("BSBagGive %s 1"), *Item.ToString()));
		Console(FString::Printf(TEXT("BSBagUse %s None"), *Item.ToString()));
	}
	for (const TPair<FName, int32>& Item : BagFill)
	{
		if (!BagUse.Contains(Item.Key))
		{
			Console(FString::Printf(TEXT("BSBagGive %s %d"), *Item.Key.ToString(), Item.Value));
		}
	}
	if (BagSilver > 0)
	{
		Console(FString::Printf(TEXT("BSBagMoney %d"), BagSilver));
	}
	Say(FString::Printf(TEXT("The bag: %d kinds of things and %d silver"), BagFill.Num(), BagSilver));
}

FString UBSDevSubsystem::GoLineFor(const FBSDevQuestObjective& Objective) const
{
	if (Objective.TargetKind == TEXT("npc"))
	{
		return FString::Printf(TEXT("BSNpcGoto %s 300"), *Objective.TargetId.ToString());
	}
	if (Objective.TargetKind == TEXT("object"))
	{
		return FString::Printf(TEXT("BSQuestGoto %s 1 250 0"), *Objective.TargetId.ToString());
	}
	return FString::Printf(TEXT("BSDev place %s"), *Objective.Where.ToString());
}

bool UBSDevSubsystem::QuestAction(FName QuestId, const FString& What)
{
	const FBSDevQuest* Quest = FindQuest(QuestId);
	UBSQuestSubsystem* Quests2 = UBSQuestSubsystem::Get(this);
	if (!Quest || !Quests2)
	{
		Say(FString::Printf(TEXT("No quest '%s'"), *QuestId.ToString()), true);
		return false;
	}
	if (InsertAt == INDEX_NONE && IsBusy())
	{
		// Asked while something else is being set up (another quest's step, a move): it waits its turn and reads the
		// quest's state when it runs, so that two requests never both find the quest not yet taken.
		Enqueue({ FString::Printf(TEXT("BSDev quest %s %s"), *QuestId.ToString(), What.IsEmpty() ? TEXT("take") : *What) });
		Say(FString::Printf(TEXT("%s: after what is being set up now"), *Quest->Title));
		return true;
	}
	const FString Id = QuestId.ToString();
	if (What == TEXT("forget"))
	{
		Console(FString::Printf(TEXT("BSQuestAbandon %s"), *Id));
		Say(FString::Printf(TEXT("%s: given up"), *Quest->Title));
		return true;
	}
	const EBSQuestState State = Quests2->GetQuestState(QuestId);
	if (State == EBSQuestState::Done)
	{
		Say(FString::Printf(TEXT("%s was handed in already (Forget all quests, then take it again)"), *Quest->Title), true);
		return false;
	}
	TArray<FString> Lines;
	if (State == EBSQuestState::Active || State == EBSQuestState::ReadyToTurnIn)
	{
		// Begun anew, whatever was counted: each button leaves the quest exactly at its own step.
		Lines.Add(FString::Printf(TEXT("BSQuestAbandon %s"), *Id));
	}
	{
		// What must come before it counts as done; a hero below its level is raised to it.
		for (const FName& Before : Quest->Before)
		{
			if (Quests2->GetQuestState(Before) != EBSQuestState::Done)
			{
				Lines.Add(FString::Printf(TEXT("BSQuestDone %s"), *Before.ToString()));
			}
		}
		const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(GetHero());
		const int32 Wanted = FMath::Max(Quest->MinLevel, 1);
		if (Unit && Unit->GetLevel() < Wanted)
		{
			Lines.Add(FString::Printf(TEXT("BSCombatLevel %d"), Wanted));
		}
		Lines.Add(FString::Printf(TEXT("BSQuestStart %s"), *Id));
	}
	FString Said;
	if (What == TEXT("take") || What.IsEmpty())
	{
		Lines.Add(GoLineFor(Quest->Steps[0][0]));
		Said = TEXT("taken; you stand where it begins");
	}
	else if (What == TEXT("key"))
	{
		// Every step before the last is done, the last one's counts stand one short, its things are in the bag (once).
		TSet<FName> Given;
		for (int32 Step = 0; Step + 1 < Quest->Steps.Num(); ++Step)
		{
			for (const FBSDevQuestObjective& Objective : Quest->Steps[Step])
			{
				if (!Objective.Item.IsNone() && Objective.Type == TEXT("collect"))
				{
					Lines.Add(FString::Printf(TEXT("BSQuestGive %s %d"), *Objective.Item.ToString(), Objective.Count));
					Given.Add(Objective.Item);
				}
				Lines.Add(FString::Printf(TEXT("BSQuestCount %s %s %d"), *Id, *Objective.Id.ToString(), Objective.Count));
			}
		}
		const TArray<FBSDevQuestObjective>& Last = Quest->Steps.Last();
		for (const FBSDevQuestObjective& Objective : Last)
		{
			if (Objective.Count > 1)
			{
				Lines.Add(FString::Printf(TEXT("BSQuestCount %s %s %d"), *Id, *Objective.Id.ToString(), Objective.Count - 1));
			}
			if (!Objective.Item.IsNone() && Objective.Type != TEXT("collect") && !Given.Contains(Objective.Item))
			{
				Lines.Add(FString::Printf(TEXT("BSQuestGive %s 1"), *Objective.Item.ToString()));
				Given.Add(Objective.Item);
			}
		}
		Lines.Add(GoLineFor(Last[0]));
		Said = FString::Printf(TEXT("at its last step (%d of %d), one short of done"), Quest->Steps.Num(), Quest->Steps.Num());
	}
	else if (What == TEXT("ready"))
	{
		Lines.Add(FString::Printf(TEXT("BSQuestFinish %s"), *Id));
		Lines.Add(FString::Printf(TEXT("BSNpcGoto %s 300"), *Quest->TurnIn.ToString()));
		Said = TEXT("ready to hand in; you stand before the one who takes it");
	}
	else
	{
		Say(TEXT("quest wants take, key, ready or forget"), true);
		return false;
	}
	Enqueue(Lines);
	Say(FString::Printf(TEXT("%s: %s"), *Quest->Title, *Said));
	return true;
}

namespace BSDev
{
	const FName RecordingCamp(TEXT("BSDevRecording"));
}

void UBSDevSubsystem::ClearExtras()
{
	if (UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this))
	{
		Creatures->RemoveTagged(BSDev::RecordingCamp);
	}
}

bool UBSDevSubsystem::BeginRecording()
{
	ACharacter* Hero = GetHero();
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	const UBSCombatComponent* Unit = Hero ? UBSCombatSubsystem::GetCombatOf(Hero) : nullptr;
	const UBSUISubsystem* UI = UBSUISubsystem::Get(this);
	if (!IsPanelAllowed() || !Save || Save->IsLoading() || !Unit || Unit->IsDead()
		|| GetWorld()->GetNetMode() != NM_Standalone || (UI && UI->GetModel().bTitle)) return false;
	if (!Save->IsRehearsing() && Save->HasSlot() && Save->IsInWorld() && !Save->SaveNow(TEXT("before recording")))
	{
		Say(TEXT("Could not save the current hero"), true);
		return false;
	}
	Save->BeginRehearsal();
	bRecordingHero = true;
	return true;
}

void UBSDevSubsystem::RefreshRoster()
{
	Roster.Reset();
	if (const UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
	{
		TArray<TPair<FString, FBSSaveSummary>> Heroes;
		Save->ListRecordingHeroes(Heroes);
		for (const auto& Pair : Heroes)
		{
			const FBSSaveSummary& Info = Pair.Value;
			Roster.Emplace(Pair.Key, FString::Printf(TEXT("%s   %d   %s"), *Info.Name, Info.Level, BSDev::ClassName(Info.ClassId)));
		}
	}
}

bool UBSDevSubsystem::SwitchHero(const FString& Action, const FString& Value)
{
	ACharacter* Hero = GetHero();
	IBSHeroPawn* Body = Hero ? DevBody(Hero) : nullptr;
	UBSCombatComponent* Unit = Hero ? UBSCombatSubsystem::GetCombatOf(Hero) : nullptr;
	UBSMountComponent* Mount = Hero ? Hero->FindComponentByClass<UBSMountComponent>() : nullptr;
	if (!Body || !Unit || !Mount || IsBusy()) return false;
	FBSHeroIdentity Who = Body->GetIdentity();
	const int32 Index = Value.IsNumeric() ? FCString::Atoi(*Value) : INDEX_NONE;
	if (Action == TEXT("saved"))
	{
		if (!Roster.IsValidIndex(Index)) return false;
	}
	else if (Action == TEXT("body"))
	{
		if (Index < 0 || Index >= UE_ARRAY_COUNT(BSDev::Races)) return false;
		Who.RaceId = BSDev::Races[Index].Id;
	}
	else if (Action == TEXT("sex"))
	{
		if (Value != TEXT("m") && Value != TEXT("f")) return false;
		Who.bFemale = Value == TEXT("f");
	}
	else if (Action == TEXT("role"))
	{
		if (Index < 0 || Index >= UE_ARRAY_COUNT(BSDev::Classes)) return false;
		Who.ClassId = BSDev::Classes[Index].Id;
	}
	else if (Action == TEXT("ride"))
	{
		if (Value != TEXT("off") && !UBSGameSettings::Get()->Mounts.IsValidIndex(Index)) return false;
	}
	else return false;

	const FName Riding = Mount->HasMount() ? Mount->GetSpec().Id : NAME_None;
	// Only leave this scene after the replacement save has passed every read check.
	auto BeginSwitch = [&]()
	{
		if (!BeginRecording()) return false;
		bStoryScene = false;
		if (UBSGlideComponent* Glide = Hero->FindComponentByClass<UBSGlideComponent>(); Glide && Glide->IsGliding()) Glide->EndGlide();
		// The ordinary dismount leads the rider to the side. Keep the filming mark instead.
		Mount->DismountAtOnce();
		if (Action != TEXT("ride"))
		{
			Unit->SetAutoAttack(false);
			Unit->ClearTarget();
			Unit->EndCombat();
		}
		return true;
	};
	if (Action == TEXT("saved"))
	{
		UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
		if (!Save || !Save->RehearseHero(Roster[Index].Key, BeginSwitch))
		{
			Say(TEXT("That save could not be loaded"), true);
			return false;
		}
	}
	else
	{
		if (!BeginSwitch()) return false;
		if (Action == TEXT("ride"))
		{
			if (Value == TEXT("off"))
			{
				Say(TEXT("On foot"));
				return true;
			}
			return Run(TEXT("mount ") + UBSGameSettings::Get()->Mounts[Index].Id.ToString());
		}
		const bool bClassChange = Who.ClassId != Unit->GetClassId();
		Body->SetIdentity(Who);
		if (bClassChange)
		{
			Unit->SetupHero(Who.ClassId, Unit->GetLevel(), Who.Name);
			if (!PrepareHero(Unit->GetLevel(), false, false)) return false;
		}
		else if (UBSInventoryComponent* Bag = Hero->FindComponentByClass<UBSInventoryComponent>())
		{
			Bag->ShowBagOnBody();
		}
	}
	if (!Riding.IsNone()) Run(TEXT("mount ") + Riding.ToString());
	const FBSHeroIdentity& Now = Body->GetIdentity();
	Say(FString::Printf(TEXT("%s   %s   %s   Saving paused"), *Now.Name, BSDev::RaceName(Now.RaceId), BSDev::ClassName(Now.ClassId)));
	return true;
}

// Count the same pieces the equip action accepts, including shared armour and accessories.
void UBSDevSubsystem::RefreshGear()
{
	GearKits.Reset();
	WearableCount = 0;
	const ACharacter* Hero = GetHero();
	const UBSInventoryComponent* Bag = Hero ? Hero->FindComponentByClass<UBSInventoryComponent>() : nullptr;
	const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
	if (!Bag || !Items) return;
	const int32 Capacity = Bag->RecordingBagCapacity();
	TMap<FName, TArray<FName>> ByRarity;
	TArray<FName> ClassGear, Extras;
	TMap<FName, TArray<FName>> Suits;
	TMap<FName, TArray<FName>> SetsByRarity;
	for (FName Id : Items->GetItemOrder())
	{
		const FBSItemSpec* Spec = Items->FindItem(Id);
		if (!Spec || Spec->EquipSlot == EBSEquipSlot::None || Bag->CanWearItem(Id) != EBSItemResult::Done) continue;
		++WearableCount;
		ByRarity.FindOrAdd(Spec->Quality).Add(Id);
		if (Spec->EquipSlot == EBSEquipSlot::MainHand || Spec->EquipSlot == EBSEquipSlot::OffHand || Spec->Quality == TEXT("legendary"))
		{
			ClassGear.Add(Id);
		}
		else if (!Spec->ArmourSet.IsNone())
		{
			Suits.FindOrAdd(Spec->ArmourSet).Add(Id);
			SetsByRarity.FindOrAdd(Spec->Quality).AddUnique(Spec->ArmourSet);
		}
		else Extras.Add(Id);
	}

	// The one-press selection includes all the class's weapons, shields and legendaries.
	// Alternate complete suits across rarities, then use the last few places for accessories.
	FBSDevKit& Mixed = GearKits.AddDefaulted_GetRef();
	Mixed.Key = TEXT("mixed");
	Mixed.Label = TEXT("Fill the bag");
	Mixed.Pieces = MoveTemp(ClassGear);
	for (int32 Row = 0; Row < Suits.Num() && Mixed.Pieces.Num() < Capacity; ++Row)
	{
		for (const TCHAR* Tier : { TEXT("epic"), TEXT("rare"), TEXT("common") })
		{
			const TArray<FName>* Sets = SetsByRarity.Find(FName(Tier));
			if (!Sets || !Sets->IsValidIndex(Row)) continue;
			const TArray<FName>& Suit = Suits.FindChecked((*Sets)[Row]);
			if (Mixed.Pieces.Num() + Suit.Num() <= Capacity) Mixed.Pieces.Append(Suit);
		}
	}
	for (FName Id : Extras)
	{
		if (Mixed.Pieces.Num() >= Capacity) break;
		Mixed.Pieces.Add(Id);
	}

	for (const TCHAR* Name : { TEXT("Legendary"), TEXT("Epic"), TEXT("Rare"), TEXT("Common") })
	{
		const TArray<FName>* List = ByRarity.Find(FName(Name));
		if (!List || List->IsEmpty() || (WearableCount <= Capacity && FName(Name) != TEXT("legendary"))) continue;
		const int32 Parts = FMath::DivideAndRoundUp(List->Num(), Capacity);
		for (int32 Part = 0; Part < Parts; ++Part)
		{
			FBSDevKit& Kit = GearKits.AddDefaulted_GetRef();
			Kit.Label = Parts == 1 ? FString(Name) : FString::Printf(TEXT("%s %d"), Name, Part + 1);
			Kit.Key = FName(*Kit.Label.Replace(TEXT(" "), TEXT("")));
			const int32 First = Part * List->Num() / Parts;
			const int32 Last = (Part + 1) * List->Num() / Parts;
			Kit.Pieces.Append(List->GetData() + First, Last - First);
		}
	}
}

bool UBSDevSubsystem::GiveRecordingKit(FName Key)
{
	RefreshGear();
	const FBSDevKit* Kit = GearKits.FindByPredicate([Key](const FBSDevKit& K) { return K.Key == Key; });
	ACharacter* Hero = GetHero();
	UBSInventoryComponent* Bag = Hero ? Hero->FindComponentByClass<UBSInventoryComponent>() : nullptr;
	const UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	if (!Kit || !Bag || !Save || !Save->IsRehearsing()) return false;
	if (!Bag->FillRecordingBag(Kit->Pieces))
	{
		Say(TEXT("Bag full or gear unavailable. No pieces added."), true);
		return false;
	}
	const int32 Used = Bag->GetUsedSlots();
	const int32 Capacity = Bag->GetSlotCount();
	Say(FString::Printf(TEXT("%s    %d / %d    %sSaving paused."), *Kit->Label, Used, Capacity,
		Used >= Capacity ? TEXT("Bag full. ") : TEXT("")));
	return true;
}

bool UBSDevSubsystem::PrepareHero(int32 Level, bool bWeapons, bool bPaddock)
{
	ACharacter* Hero = GetHero();
	UBSCombatComponent* Unit = Hero ? UBSCombatSubsystem::GetCombatOf(Hero) : nullptr;
	UBSInventoryComponent* Bag = Hero ? Hero->FindComponentByClass<UBSInventoryComponent>() : nullptr;
	UBSQuestSubsystem* Book = UBSQuestSubsystem::Get(this);
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	if (!Unit || Unit->IsDead() || !Bag || !Book || !Save || GetWorld()->GetNetMode() != NM_Standalone)
	{
		Say(TEXT("Choose a living hero in single player"), true);
		return false;
	}
	const TSharedPtr<FJsonObject> Items = BSDev::ReadData(TEXT("items.json"));
	if (!Items || Quests.IsEmpty() || Level < 1 || Level > 25)
	{
		Say(TEXT("The chapter could not be prepared"), true);
		return false;
	}
	if (!BeginRecording()) return false;
	if (UBSGlideComponent* Glide = Hero->FindComponentByClass<UBSGlideComponent>(); Glide && Glide->IsGliding())
	{
		Glide->EndGlide();
	}
	Unit->SetAutoAttack(false);
	Unit->ClearTarget();
	ClearExtras();
	Unit->SetLevel(Level);
	const FName Class = Unit->GetClassId();
	Bag->PrepareRecordingBag([&]()
	{
		auto Wear = [Bag](FName Id)
		{
			if (Id.IsNone()) return;
			if (Bag->CountOf(Id) == 0) Bag->AddItem(Id, 1);
			const int32 Slot = Bag->FindSlotOf(Id);
			if (Slot == INDEX_NONE || Bag->UseSlot(Slot) != EBSItemResult::Done)
			{
				UE_LOG(LogBrokenSky, Error, TEXT("Recording: could not equip %s"), *Id.ToString());
			}
		};
		if (Level >= 3) Wear(TEXT("it_travellers_pack"));

		// Start at the beginning of the requested level, except for the two lessons that unlock travel.
		TArray<FName> Done;
		for (const FBSDevQuest& Quest : Quests)
		{
			if (FMath::Max(Quest.Level, Quest.MinLevel) < Level
				|| (!bPaddock && Level >= 3 && Quest.Id == TEXT("q_a_mount_of_your_own"))
				|| (Level >= 7 && Quest.Id == TEXT("q_first_wind")))
			{
				Done.Add(Quest.Id);
			}
		}
		Book->PrepareRecordingBook(Done);
		const FString Suit = Level < 4 ? TEXT("") : Level < 5 ? TEXT("Med3") : Level < 6 ? TEXT("Med1")
			: Level < 7 ? TEXT("Uni1") : Level < 8 || Class == TEXT("cl_mage") ? TEXT("Uni3")
			: Class == TEXT("cl_mender") ? TEXT("Uni4") : Class == TEXT("cl_archer") ? TEXT("Uni2")
			: Class == TEXT("cl_skirmisher") ? TEXT("Uni1") : TEXT("Uni5");
		FName Weapon, Shield;
		int32 BestWeapon = 1, BestShield = 1;
		for (const auto& Item : BSDev::Objects(Items, TEXT("items")))
		{
			const int32 Required = FMath::RoundToInt32(BSDev::Number(Item, TEXT("level"), 1.f));
			if (Required > Level) continue;
			const FName Id(*BSDev::Text(Item, TEXT("id")));
			if (!Suit.IsEmpty() && BSDev::Text(Item, TEXT("armour_set")) == Suit)
			{
				Wear(Id);
			}
			if (FName(*BSDev::Text(Item, TEXT("for_class"))) != Class) continue;
			const bool bShield = BSDev::Text(Item, TEXT("slot")) == TEXT("off hand");
			if (!bShield && BSDev::Text(Item, TEXT("kind")) != TEXT("weapon")) continue;
			// Ashhorn belongs to the hidden encounter. Never wear the prize on the way to it.
			if (!bWeapons && Id.ToString().StartsWith(TEXT("it_ashhorn_"))) continue;
			int32& Best = bShield ? BestShield : BestWeapon;
			if (Required > Best)
			{
				Best = Required;
				(bShield ? Shield : Weapon) = Id;
			}
		}
		Wear(Weapon);
		Wear(Shield);
		if (!bWeapons && Level >= 3)
		{
			Wear(Level >= 5 ? TEXT("it_roadwardens_cloak") : TEXT("it_dawnglade_cloak"));
			Wear(TEXT("it_neighbours_ring"));
			if (!bPaddock) Wear(TEXT("it_stirrup_charm"));
			if (Level >= 8)
			{
				if (Level >= 9) Wear(TEXT("it_foremans_chain"));
				Wear(TEXT("it_tuskmother_girdle"));
			}
		}
	});
	Unit->RestoreState(0, 1.f);
	UE_LOG(LogBrokenSky, Display, TEXT("Recording: level %d, %d done, %s, %s and %s, bag %d/%d"), Unit->GetLevel(),
		Book->GetCompletedCount(), *Class.ToString(), *Bag->GetWorn(EBSEquipSlot::MainHand).ToString(),
		*Bag->GetWorn(EBSEquipSlot::OffHand).ToString(), Bag->GetUsedSlots(), Bag->GetSlotCount());
	if (bWeapons) return GiveRecordingKit(TEXT("mixed"));
	Say(FString::Printf(TEXT("Level %d, %d quests done. Saving paused."), Level, Book->GetCompletedCount()));
	return true;
}

bool UBSDevSubsystem::RecordingAction(const TArray<FString>& Words)
{
	ACharacter* Hero = GetHero();
	if (!Hero || GetWorld()->GetNetMode() != NM_Standalone || Words.Num() < 2 || !IsPanelAllowed()) return false;
	const FString& Action = Words[1];
	const FString Value = Words.IsValidIndex(2) ? Words[2] : FString();
	if (Action == TEXT("body") || Action == TEXT("sex") || Action == TEXT("role") || Action == TEXT("saved") || Action == TEXT("ride"))
	{
		return SwitchHero(Action, Value);
	}
	if (Action == TEXT("scene"))
	{
		const int32 Index = FCString::Atoi(*Value) - 1;
		if (!Tour.IsValidIndex(Index)) return false;
		bStoryScene = true;
		Enqueue(Tour[Index].Lines);
		return true;
	}
	if (Action == TEXT("kit"))
	{
		if (IsBusy() || !BeginRecording()) return false;
		if (InsertAt == INDEX_NONE) bStoryScene = false;
		return GiveRecordingKit(FName(*Value));
	}
	if (Action == TEXT("level") || Action == TEXT("weapons"))
	{
		if (IsBusy() || !BeginRecording()) return false;
		if (InsertAt == INDEX_NONE) bStoryScene = false;
		RunOnFoot({ FString::Printf(TEXT("BSDev record prepare %s"), Action == TEXT("weapons") ? TEXT("rack") : *Value) });
		return true;
	}
	if (Action == TEXT("prepare"))
	{
		const bool bRack = Value == TEXT("rack");
		const bool bPaddock = Value == TEXT("paddock");
		const int32 Level = bRack ? 10 : bPaddock ? 3 : FCString::Atoi(*Value);
		if (!PrepareHero(Level, bRack, bPaddock))
		{
			Queue.Reset();
			return false;
		}
		return true;
	}
	if (Action == TEXT("secret"))
	{
		if (IsBusy() || !UBSDemonSubsystem::Get(this) || !BeginRecording()) return false;
		bStoryScene = false;
		SetPanelOpen(false, TEXT("secret boss"));
		// A mounted hero queues the same action after dismounting.
		RunOnFoot({ TEXT("BSDev record summon") });
		return true;
	}
	if (Action == TEXT("summon") && bRecordingHero)
	{
		// Use the actual encounter, including its trip and phase changes. Reset a previous kill,
		// light the five stones on the rehearsal hero and press the ready pentagram once.
		Enqueue({ TEXT("BSDev reset"), TEXT("BSDev record dismiss"), TEXT("BSDev record prepare 10"),
			TEXT("BSDemonReset"), TEXT("BSDemonSet 31 0 0"), TEXT("BSDev place demon_pentagram"),
			TEXT("BSDemonGo centre 0 0"), TEXT("wait 0.25"), TEXT("BSDemonUse"), TEXT("BSDev record faceboss 0") });
		return true;
	}
	if (Action == TEXT("faceboss") && bRecordingHero)
	{
		const UBSDemonSubsystem* Demon = UBSDemonSubsystem::Get(this);
		if (Demon && Demon->IsInArena(Hero->GetActorLocation()) && Demon->GetDemonBody()
			&& (Demon->GetPhase() == EBSDemonPhase::Rising || Demon->GetPhase() == EBSDemonPhase::Fighting))
		{
			Console(TEXT("BSDemonGo demon 6 0"));
			const FVector ToBoss = Demon->GetDemonBody()->GetActorLocation() - Hero->GetActorLocation();
			const float Turn = FMath::Abs(FMath::FindDeltaAngleDegrees(Hero->GetActorRotation().Yaw, ToBoss.Rotation().Yaw));
			if (FMath::Abs(ToBoss.Size2D() - 600.) < 30. && Turn < 5.f)
			{
				Say(TEXT("Ashhorn is here. Saving paused."));
				return true;
			}
		}
		const int32 Attempt = FCString::Atoi(*Value);
		if (!Demon || Attempt >= 240)
		{
			Say(TEXT("Saving paused. Retry Secret boss or return to the title to leave rehearsal."), true);
			return false;
		}
		Enqueue({ TEXT("wait 0.25"), FString::Printf(TEXT("BSDev record faceboss %d"), Attempt + 1) });
		return true;
	}
	if (Action == TEXT("visit") && FindPlace(FName(*Value)) && !IsBusy())
	{
		if (InsertAt == INDEX_NONE) bStoryScene = false;
		SetPanelOpen(false, TEXT("visit"));
		RunOnFoot({ TEXT("BSDev place ") + Value });
		return true;
	}
	if (Action == TEXT("foreman"))
	{
		if (UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this))
		{
			Creatures->HurryBack(TEXT("cr_foreman_brugga"), 0.f);
			return true;
		}
		return false;
	}
	if (Action == TEXT("clear"))
	{
		ClearExtras();
		Say(TEXT("Recording creatures cleared"));
		return true;
	}
	if (Action == TEXT("mob") && Words.Num() == 4)
	{
		UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
		const FName Kind(*Value);
		if (!Creatures || (Kind != TEXT("cr_furrow_boar") && Kind != TEXT("cr_grey_wolf") && Kind != TEXT("cr_rimcutter_chiseler"))) return false;
		const int32 Count = Words[3] == TEXT("3") ? 3 : 1;
		const FVector Centre = Hero->GetActorLocation() + Hero->GetActorForwardVector() * UBSDevSettings::Get()->SpawnForwardCm;
		const int32 Camp = Creatures->AddOnceCamp(Kind, Centre, Count == 1 ? 40.f : 260.f, Count, 0, BSDev::RecordingCamp, 0.f);
		Say(Camp == INDEX_NONE ? TEXT("No room here") : TEXT("Ready in front of you"), Camp == INDEX_NONE);
		return Camp != INDEX_NONE;
	}
	if (Action == TEXT("party") || Action == TEXT("dismiss"))
	{
		UBSAIPlayerSubsystem* AI = UBSAIPlayerSubsystem::Get(this);
		if (!AI) return false;
		const TArray<int32> Members = AI->GetPlayerPartyIds();
		for (int32 Id : Members) AI->SetInPlayerParty(Id, false);
		if (Action == TEXT("party")) return Run(TEXT("party four"));
		Say(TEXT("Party dismissed"));
		return true;
	}
	return false;
}

bool UBSDevSubsystem::RunTour(int32 Number)
{
	if (GetWorld()->GetNetMode() != NM_Standalone || !Tour.IsValidIndex(Number - 1))
	{
		Say(FString::Printf(TEXT("The tour has stops 1 to %d"), Tour.Num()), true);
		return false;
	}
	const FBSDevTourStop& Stop = Tour[Number - 1];
	if (IsBusy())
	{
		Say(TEXT("Wait for this move to finish"), true);
		return false;
	}
	if (!BeginRecording()) return false;
	SetPanelOpen(false, TEXT("story"));
	RunOnFoot({ FString::Printf(TEXT("BSDev record scene %d"), Number) });
	Say(FString::Printf(TEXT("Stop %d, %s: %s"), Number, *Stop.Title, *Stop.Look));
	return true;
}

void UBSDevSubsystem::ResetAll()
{
	CancelHold(TEXT("back to normal"));
	if (InsertAt == INDEX_NONE)
	{
		bStoryScene = false;
		// Asked by a person (a button, the console): nothing still queued runs after it. Run from the queue (a tour's
		// first line), the lines after it are the stop's own and go on.
		Queue.Reset();
		WaitLeft = 0.f;
		bWaitFoot = false;
		WaitFootOp = 0;
		FootOkOp = 0;
		FootOps.Reset();
	}
	SetGod(false);
	SetStamina(false);
	SetFly(false);
	SetSpeed(1.f);
	SetTime(nullptr);
	Console(TEXT("BSPhotoOff"));
	Console(TEXT("BSPhotoHide 0"));
	Console(TEXT("BSSlomo 1"));
	Say(TEXT("Everything back as the game has it: no god mode, no endless stamina, no flight, speed x1, the level's own light, the play camera"));
}

void UBSDevSubsystem::LogStatus() const
{
	const ACharacter* Hero = GetHero();
	const UBSCombatComponent* Unit = Hero ? UBSCombatSubsystem::GetCombatOf(Hero) : nullptr;
	UE_LOG(LogBrokenSky, Display, TEXT("BSDevStatus: the panel %s, page %s; desktop input at the panel %d (left alone %d); god %d, stamina %d, fly %d, speed %.1f, light %s; busy: %s; last place %s; hero %s %s %s level %d at %s"),
		*DescribeLastChange(), *PageName(Page), DesktopSeen, DesktopLeft, bGod ? 1 : 0, bStamina ? 1 : 0, bFly ? 1 : 0, Speed, TimeId.IsNone() ? TEXT("the level's own") : *TimeId.ToString(),
		IsBusy() ? *DescribeBusy() : TEXT("no"), *LastPlace.ToString(),
		Hero ? BSDev::RaceName(DevBody(Hero)->GetIdentity().RaceId) : TEXT("-"), Hero && DevBody(Hero)->GetIdentity().bFemale ? TEXT("woman") : TEXT("man"), Hero ? BSDev::ClassName(DevBody(Hero)->GetIdentity().ClassId) : TEXT("-"),
		Unit ? Unit->GetLevel() : 0, Hero ? *Hero->GetActorLocation().ToCompactString() : TEXT("-"));
	UE_LOG(LogBrokenSky, Display, TEXT("BSDevStatus: %d places, %d lights, %d tour stops, %d quests, %d creature kinds"), Places.Num(), Times.Num(), Tour.Num(), Quests.Num(), CreatureOrder.Num());
}

// ---------------------------------------------------------------------------------------------- the pages

int32 UBSDevSubsystem::RealmAddonState() const
{
	int32 Mask = 0;
	const auto Definitions = BSAddonDefs();
	for (int32 I = 0; I < Definitions.Num(); ++I)
	{
		if (BSAddonEnabled(Definitions[I])) Mask |= 1 << I;
		if (!FPlatformMisc::GetEnvironmentVariable(*Definitions[I].Env).IsEmpty()) Mask |= 1 << (I + 8);
	}
	return Mask;
}

bool UBSDevSubsystem::SetRealmAddon(int32 Index, bool bEnabled)
{
	const auto Definitions = BSAddonDefs();
	if (Index == 1 || !Definitions.IsValidIndex(Index) || !FPlatformMisc::GetEnvironmentVariable(*Definitions[Index].Env).IsEmpty()) return false;
	TSharedPtr<FJsonObject> Config = LoadAddonsConfig();
	Config->SetBoolField(Definitions[Index].Id, bEnabled);
	return SaveAddonsConfig(Config);
}

void UBSDevSubsystem::RefreshTickets()
{
	// Read only when the page opens or the operator requests an update.
	RecentTickets = FBSDevSection();
	TArray<TSharedPtr<FJsonValue>> Tickets;
	if (!ReadTickets(Tickets))
	{
		RecentTickets.Title = TEXT("Tickets unavailable");
		RecentTickets.Note = TEXT("Could not read the local ticket file.");
		return;
	}
	RecentTickets.Title = FString::Printf(TEXT("Recent tickets   /   %d total"), Tickets.Num());
	for (int32 I = Tickets.Num() - 1; I >= 0 && RecentTickets.Rows.Num() < 5; --I)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FString Message, Time;
		if (!Tickets[I].IsValid() || !Tickets[I]->TryGetObject(Object) || !Object || !Object->IsValid()
			|| !(*Object)->TryGetStringField(TEXT("msg"), Message)) continue;
		(*Object)->TryGetStringField(TEXT("time"), Time);
		FBSDevRow& Row = RecentTickets.Rows.AddDefaulted_GetRef();
		Row.Label = FString::Printf(TEXT("#%d    %s"), I + 1, *Message.Left(120).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" ")));
		Row.Note = Time.Left(10);
	}
}

void UBSDevSubsystem::BuildPage(int32 InPage, TArray<FBSDevSection>& Out) const
{
	Out.Reset();
	if (InPage == PageByWord(TEXT("Game rules")))
	{
		BuildRulePage(Out);
		return;
	}
	if (GetWorld()->GetNetMode() == NM_Client)
	{
		if (HasRealmPanelAccess()) BuildRealmPage(InPage, Out);
		return;
	}
	const ACharacter* Hero = GetHero();
	auto Button = [](const FString& Label, const FString& Line, bool bOn = false)
	{
		FBSDevButton Made;
		Made.Label = Label;
		Made.Line = Line;
		Made.bOn = bOn;
		return Made;
	};
	auto Grid = [&Out](const FString& Title, const FString& Note, const TArray<FBSDevButton>& Buttons, int32 Columns)
	{
		FBSDevSection& Section = Out.AddDefaulted_GetRef();
		Section.Title = Title;
		Section.Note = Note;
		Section.Columns = FMath::Max(Columns, 1);
		for (int32 Index = 0; Index < Buttons.Num(); Index += Section.Columns)
		{
			FBSDevRow& Row = Section.Rows.AddDefaulted_GetRef();
			for (int32 Column = 0; Column < Section.Columns && Index + Column < Buttons.Num(); ++Column)
			{
				Row.Buttons.Add(Buttons[Index + Column]);
			}
		}
	};

	const UBSCombatComponent* Unit = Hero ? UBSCombatSubsystem::GetCombatOf(Hero) : nullptr;
	switch (InPage)
	{
	case 0:
	{
		if (Unit)
		{
			FBSDevSection& Profile = Out.AddDefaulted_GetRef();
			Profile.Title = TEXT("Current character");
			Profile.Facts.Emplace(TEXT("Hero"), Unit->GetUnitName());
			Profile.Facts.Emplace(TEXT("Class"), BSDev::ClassName(Unit->GetClassId()));
			Profile.Facts.Emplace(TEXT("Level"), FString::FromInt(Unit->GetLevel()));
			Profile.Facts.Emplace(TEXT("Health"), FString::Printf(TEXT("%.0f / %.0f"), Unit->GetHealth(), Unit->GetMaxHealth()));
			Profile.Facts.Emplace(TEXT("Experience"), FString::FromInt(Unit->GetExperience()));
			Profile.Facts.Emplace(TEXT("Recording"), bRecordingHero ? TEXT("Active") : TEXT("Off"));
		}
		TArray<FBSDevButton> Levels;
		for (int32 Level : { 1, 3, 5, 7, 8, 10, 15, 20, 25 })
		{
			Levels.Add(Button(FString::Printf(TEXT("Level %d"), Level), FString::Printf(TEXT("BSDev record level %d"), Level),
				Unit && Unit->GetLevel() == Level));
		}
		Grid(TEXT("Choose a level"), TEXT("Rebuild your hero with earlier quests finished, class gear and skills. Riding at 3, gliding at 7."), Levels, 3);
		Grid(TEXT("Recording only"), TEXT("Level, weapon and story buttons pause saving. Select your saved hero and Enter the World to resume."), {}, 1);
		break;
	}
	case 1:
	{
		TArray<FBSDevButton> Sights;
		Sights.Add(Button(TEXT("Secret boss"), TEXT("BSDev record secret")));
		for (FName Id : FeaturedPlaces)
		{
			if (const FBSDevPlace* Place = FindPlace(Id))
			{
				Sights.Add(Button(Place->Name, FString::Printf(TEXT("BSDev record visit %s"), *Id.ToString()), LastPlace == Id));
			}
		}
		Grid(TEXT("Across the valley"), TEXT("Arrive facing the view. For a wing or a lit pentagram, choose Story."), Sights, 2);
		break;
	}
	case 2:
	{
		TArray<FBSDevButton> Lights;
		for (const FBSDevTime& Time : Times)
		{
			Lights.Add(Button(Time.Name, FString::Printf(TEXT("BSDev time %s"), *Time.Id.ToString()), TimeId == Time.Id));
		}
		Lights.Add(Button(TEXT("Original light"), TEXT("BSDev time own"), TimeId.IsNone()));
		Grid(TEXT("Time of day"), NightNote, Lights, 2);
		break;
	}
	case 3:
	{
		Grid(TEXT("A fight in front of you"), TEXT("Clear removes only the creatures called here."), {
			Button(TEXT("One boar"), TEXT("BSDev record mob cr_furrow_boar 1")),
			Button(TEXT("Three boars"), TEXT("BSDev record mob cr_furrow_boar 3")),
			Button(TEXT("One wolf"), TEXT("BSDev record mob cr_grey_wolf 1")),
			Button(TEXT("Three wolves"), TEXT("BSDev record mob cr_grey_wolf 3")),
			Button(TEXT("One Rimcutter"), TEXT("BSDev record mob cr_rimcutter_chiseler 1")),
			Button(TEXT("Clear mobs"), TEXT("BSDev record clear")) }, 2);
		Grid(TEXT("Companions"), TEXT("A Knight, a Mender, an Archer and a Mage."), {
			Button(TEXT("Call party"), TEXT("BSDev record party")), Button(TEXT("Dismiss party"), TEXT("BSDev record dismiss")) }, 2);
		break;
	}
	case 4:
	{
		const UBSInventoryComponent* Bag = Hero ? Hero->FindComponentByClass<UBSInventoryComponent>() : nullptr;
		if (!Bag || !Unit) break;
		const int32 Capacity = Bag->RecordingBagCapacity();
		TArray<FBSDevButton> Picks;
		for (const FBSDevKit& Kit : GearKits)
		{
			if (Kit.Pieces.IsEmpty()) continue;
			FBSDevButton Pick = Button(Kit.Label, Kit.Key == TEXT("mixed") ? FString(TEXT("BSDev record weapons")) : TEXT("BSDev record kit ") + Kit.Key.ToString());
			Pick.PieceCount = Kit.Pieces.Num();
			Pick.ItemId = Kit.Pieces[0];
			for (FName Id : Kit.Pieces)
			{
				if (Bag->IsWearing(Id)) { Pick.ItemId = Id; break; }
			}
			Picks.Add(Pick);
		}
		const FString Title = FString::Printf(TEXT("%s    %d wearable items    %d slots"), BSDev::ClassName(Unit->GetClassId()), WearableCount, Capacity);
		Grid(Title, WearableCount > Capacity
			? TEXT("Fill the bag starts at level 10 with every weapon, shield and legendary you can wear, plus armour. Choose a rarity for the full list. Each choice replaces the rehearsal bag only.")
			: TEXT("Fill the bag gives every piece you can wear. Each choice replaces the rehearsal bag only."), Picks, 3);
		const int32 Used = Bag->GetUsedSlots();
		Grid(FString::Printf(TEXT("In the bag    %d / %d%s"), Used, Bag->GetSlotCount(), Used >= Bag->GetSlotCount() ? TEXT("    Bag full") : TEXT("")),
			TEXT("Press B to open the bag. Right-click a piece to equip it. A green tick marks what you wear."), {}, 1);
		break;
	}
	case 5:
	{
		TArray<FBSDevButton> Saved;
		for (int32 I = 0; I < Roster.Num(); ++I)
		{
			Saved.Add(Button(Roster[I].Value, FString::Printf(TEXT("BSDev record saved %d"), I)));
		}
		Grid(TEXT("Saved heroes"), Saved.IsEmpty() ? TEXT("No saved heroes here.") : TEXT("Use a copy here. Your original save stays safe."), Saved, 2);
		if (!Hero || !DevBody(Hero)) break;
		const FBSHeroIdentity& Current = DevBody(Hero)->GetIdentity();
		TArray<FBSDevButton> Bodies, Roles;
		for (const auto& Race : BSDev::Races)
		{
			Bodies.Add(Button(Race.Name, FString::Printf(TEXT("BSDev record body %d"), Bodies.Num()), Current.RaceId == Race.Id));
		}
		Bodies.Add(Button(TEXT("Man"), TEXT("BSDev record sex m"), !Current.bFemale));
		Bodies.Add(Button(TEXT("Woman"), TEXT("BSDev record sex f"), Current.bFemale));
		Grid(TEXT("Race and sex"), TEXT(""), Bodies, 4);
		for (const auto& Role : BSDev::Classes)
		{
			Roles.Add(Button(Role.Name, FString::Printf(TEXT("BSDev record role %d"), Roles.Num()), Current.ClassId == Role.Id));
		}
		Grid(TEXT("Class and gear"), TEXT("Changing class prepares gear and quests for this level."), Roles, 3);
		break;
	}
	case 6:
	{
		const UBSMountComponent* Mount = Hero ? Hero->FindComponentByClass<UBSMountComponent>() : nullptr;
		TArray<FBSDevButton> Rides;
		for (const FBSMountSpec& Spec : UBSGameSettings::Get()->Mounts)
		{
			Rides.Add(Button(Spec.DisplayName.ToString(), FString::Printf(TEXT("BSDev record ride %d"), Rides.Num()),
				Mount && Mount->HasMount() && Mount->GetSpec().Id == Spec.Id));
		}
		Grid(TEXT("Mounts"), TEXT("Ride here, or switch while riding. A borrowed mount leaves your saved choice alone."), Rides, 3);
		Grid(TEXT("Dismount"), TEXT(""), { Button(TEXT("On foot"), TEXT("BSDev record ride off"), Mount && !Mount->HasMount()) }, 3);
		break;
	}
	case 7:
	{
		TArray<FBSDevButton> Scenes;
		for (int32 Index = 0; Index < Tour.Num(); ++Index)
		{
			Scenes.Add(Button(FString::Printf(TEXT("%02d   %s"), Index + 1, *Tour[Index].Title), FString::Printf(TEXT("BSDev tour %d"), Index + 1)));
		}
		Grid(TEXT("Ten stories"), TourIntro, Scenes, 2);
		break;
	}
	case 8:
	{
		Grid(TEXT("Add-ons"), TEXT("Environment settings lock the local switches. Some server changes take effect after restart."), {
			Button(TEXT("Refresh"), TEXT("BSDev addons refresh")),
			Button(TEXT("Inspect (F10)"), TEXT("BSDev addons inspect")),
			Button(TEXT("Server config"), TEXT("BSDev addons servers")),
		}, 3);

		FBSDevSection& Addons = Out.AddDefaulted_GetRef();
		Addons.Title = TEXT("Local settings");
		for (const FBSAddonDef& D : BSAddonDefs())
		{
			FString Src;
			const bool bOn = BSAddonEnabled(D, &Src);
			FBSDevRow& R = Addons.Rows.AddDefaulted_GetRef();
			R.Label = D.Name;
			R.Note = FString::Printf(TEXT("%s  /  %s  /  %s"), bOn ? TEXT("On") : TEXT("Off"), *D.Category, *Src);
			R.bTall = true;
			R.Buttons.Add(Button(TEXT("Enable"), FString::Printf(TEXT("BSDev addons enable %s"), *D.Id), bOn));
			R.Buttons.Add(Button(TEXT("Disable"), FString::Printf(TEXT("BSDev addons disable %s"), *D.Id), !bOn));
			if (!FPlatformMisc::GetEnvironmentVariable(*D.Env).IsEmpty())
			{
				for (FBSDevButton& Toggle : R.Buttons) Toggle.bEnabled = false;
			}
		}

		Grid(TEXT("Server / realms"), TEXT("Select a realm at login. Setting the dungeon here changes the test destination."), {
			Button(TEXT("Show server config"), TEXT("BSDev addons servers")),
			Button(TEXT("Teleport: Dungeon test"), TEXT("BSDev record visit dungeon_test")),
			Button(TEXT("Set dungeon here"), TEXT("BSDev addons dungeonhere")),
		}, 3);
		break;
	}
	case 9:
	{
		UWorld* Wld = GetWorld();
		const int32 Fps = FMath::RoundToInt(1.f / FMath::Max(FApp::GetDeltaTime(), 0.0001f));
		const FString Net = Wld ? (Wld->GetNetMode()==NM_Standalone?TEXT("Standalone"):Wld->GetNetMode()==NM_DedicatedServer?TEXT("DedicatedServer"):Wld->GetNetMode()==NM_ListenServer?TEXT("ListenServer"):Wld->GetNetMode()==NM_Client?TEXT("Client"):TEXT("Other")) : TEXT("NoWorld");
		int32 Creatures = 0; if (Wld) { for (TActorIterator<ABSCreature> It(Wld); It; ++It) { ++Creatures; } }
		const int32 Players = Wld ? Wld->GetNumPlayerControllers() : 0;
		Grid(TEXT("Session overview"), TEXT("Live values from this world. Frame rate is measured on this machine."), {
			Button(TEXT("Refresh dashboard"), TEXT("BSDev dashboard")),
			Button(TEXT("Server info"), TEXT("BSDev server")),
			Button(TEXT("Addon status"), TEXT("BSDev addons status")),
		}, 3);
		auto& Facts = Out.Last().Facts;
		Facts.Emplace(TEXT("Network mode"), Net);
		Facts.Emplace(TEXT("Frame rate"), FString::Printf(TEXT("%d FPS"), Fps));
		Facts.Emplace(TEXT("Controllers"), FString::FromInt(Players));
		Facts.Emplace(TEXT("Creatures"), FString::FromInt(Creatures));
		const int32 Seconds = Wld ? FMath::FloorToInt(Wld->GetRealTimeSeconds()) : 0;
		Facts.Emplace(TEXT("World uptime"), FString::Printf(TEXT("%02d:%02d:%02d"), Seconds / 3600, Seconds / 60 % 60, Seconds % 60));
		Facts.Emplace(TEXT("Lighting"), TimeId.IsNone() ? TEXT("Default") : TimeId.ToString());
		Grid(TEXT("Game data"), TEXT(""), {
			Button(TEXT("Items DB"), TEXT("BSDev db items")),
			Button(TEXT("Monsters DB"), TEXT("BSDev db monsters")),
			Button(TEXT("Quests DB"), TEXT("BSDev db quests")),
		}, 3);
		const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
		Out.Last().Facts.Emplace(TEXT("Items"), Items ? FString::FromInt(Items->GetItemCount()) : TEXT("Unavailable"));
		Out.Last().Facts.Emplace(TEXT("Panel quests"), FString::FromInt(Quests.Num()));
		Out.Last().Facts.Emplace(TEXT("Places"), FString::FromInt(Places.Num()));
		Out.Last().Facts.Emplace(TEXT("Tour stops"), FString::FromInt(Tour.Num()));
		FBSDevSection& Clients = Out.AddDefaulted_GetRef();
		Clients.Title = TEXT("Players in this world");
		if (Wld)
		{
			for (auto It = Wld->GetPlayerControllerIterator(); It; ++It)
			{
				const APlayerController* PC = It->Get();
				if (!PC) continue;
				const APawn* Pawn = PC->GetPawn();
				const UBSCombatComponent* Player = Pawn ? UBSCombatSubsystem::GetCombatOf(Pawn) : nullptr;
				const FString Name = Player ? Player->GetUnitName() : TEXT("Joining");
				const FString Details = Player ? FString::Printf(TEXT("%s  /  Lv. %d"), BSDev::ClassName(Player->GetClassId()), Player->GetLevel()) : TEXT("-");
				Clients.Facts.Emplace(Name, Details);
			}
		}
		if (Clients.Facts.IsEmpty()) Clients.Note = TEXT("No players visible here.");
		Grid(TEXT("Server inspection"), TEXT(""), {
			Button(TEXT("Show server config"), TEXT("BSDev addons servers")),
			Button(TEXT("Plugin inspection"), TEXT("BSDev addons inspect")),
		}, 2);
		break;
	}
	case 10:
	{
		Grid(TEXT("Game definitions"), TEXT("Choose a collection to see its source in the status bar."), {
			Button(TEXT("Items"), TEXT("BSDev db items")),
			Button(TEXT("Monsters"), TEXT("BSDev db monsters")),
			Button(TEXT("Quests"), TEXT("BSDev db quests")),
		}, 3);
		const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
		const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
		Out.Last().Facts.Emplace(TEXT("Items"), Items ? FString::FromInt(Items->GetItemCount()) : TEXT("Unavailable"));
		Out.Last().Facts.Emplace(TEXT("Creature camps"), Creatures ? FString::FromInt(Creatures->GetCampCount()) : TEXT("Unavailable"));
		Out.Last().Facts.Emplace(TEXT("Panel quests"), FString::FromInt(Quests.Num()));
		Out.Last().Facts.Emplace(TEXT("Places"), FString::FromInt(Places.Num()));
		Grid(TEXT("Explore"), TEXT(""), {
			Button(TEXT("Browse gear"), TEXT("BSDev page Weapons")),
			Button(TEXT("Visit a place"), TEXT("BSDev page Places")),
			Button(TEXT("Story scenes"), TEXT("BSDev page Story"))
		}, 3);
		break;
	}
	case 11:
	{
		Grid(TEXT("Local support"), TEXT("The five most recent notes appear below. They stay on this machine."), {
			Button(TEXT("List tickets"), TEXT("BSDev tickets list")),
			Button(TEXT("New test ticket"), TEXT("BSDev tickets add Player report: test ticket")),
		}, 2);
		Grid(TEXT("Add a note"), TEXT(""), {
			Button(TEXT("Survey note"), TEXT("BSDev tickets add Survey: gameplay feedback")),
			Button(TEXT("Bug note"), TEXT("BSDev tickets add Bug: needs repro")),
		}, 2);
		Out.Add(RecentTickets);
		break;
	}
	}
}

// ---------------------------------------------------------------------------------------------- tests

bool UBSDevSubsystem::Click(const FString& Words)
{
	FVector2f Absolute = FVector2f::ZeroVector;
	FString Label;
	if (!bPanelOpen || !Panel.IsValid() || !Panel->FindButton(Words.Equals(TEXT("Fill the bags"), ESearchCase::IgnoreCase) ? FString(TEXT("Fill the bag")) : Words.TrimStartAndEnd(), Absolute, Label))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSDevClick %s: NO, no such button or tab on the panel (open: %d, page %s; the panel was %s)"), *Words, bPanelOpen ? 1 : 0, *PageName(Page),
			*DescribeLastChange());
		return false;
	}
	// The click counts only if the panel itself took it and activated that very button.
	const int32 Before = Activated;
	FSlateApplication& Slate = FSlateApplication::Get();
	const FPointerEvent Down(FSlateApplicationBase::CursorPointerIndex, Absolute, Absolute, TSet<FKey>({ EKeys::LeftMouseButton }), EKeys::LeftMouseButton, 0.f, FModifierKeysState());
	const FPointerEvent Up(FSlateApplicationBase::CursorPointerIndex, Absolute, Absolute, TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState());
	{
		// The panel knows this press for the test's own (a person's button held at the desktop does not make it one of theirs).
		TGuardValue<bool> Own(bTestClick, true);
		Slate.ProcessMouseButtonDownEvent(nullptr, Down);
		Slate.ProcessMouseButtonUpEvent(Up);
	}
	const bool bTaken = Activated == Before + 1 && LastActivated == Label;
	if (bTaken)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSDevClick %s: at %.0f, %.0f, taken by the panel: '%s'"), *Words, Absolute.X, Absolute.Y, *Label);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSDevClick %s: NO, the panel did not take the click at %.0f, %.0f (activated: %s)"), *Words, Absolute.X, Absolute.Y,
			Activated == Before ? TEXT("nothing") : *LastActivated);
	}
	return bTaken;
}

void UBSDevSubsystem::Expect(const FString& Line)
{
	const TArray<FString> W = BSDev::Words(Line);
	const FString What = W.Num() > 0 ? W[0].ToLower() : FString();
	auto Arg = [&W](int32 Index) { return W.IsValidIndex(Index) ? W[Index] : FString(); };
	const ACharacter* Hero = GetHero();
	bool bYes = false;
	FString Seen;
	const int32 RanBefore = ExpectsRun++;
	// blow <amount> <alive|dead>: a blow through the combat's own damage path, and what it left of him at once, before any
	// tick could fill his health again. Exactly these words, an amount above 0 and one of the two outcomes, or no blow at
	// all: a misspelt or missing word never hurts him (bRefused).
	auto Blow = [Hero](const TArray<FString>& B, FString& Out, bool& bRefused) -> bool
	{
		UBSCombatComponent* Unit = Hero ? UBSCombatSubsystem::GetCombatOf(Hero) : nullptr;
		const FString Outcome = B.IsValidIndex(2) ? B[2].ToLower() : FString();
		const float Amount = B.IsValidIndex(1) && B[1].IsNumeric() ? FCString::Atof(*B[1]) : 0.f;
		bRefused = !Unit || B.Num() != 3 || !FMath::IsFinite(Amount) || Amount <= 0.f || (Outcome != TEXT("alive") && Outcome != TEXT("dead"));
		if (bRefused)
		{
			Out = FString::Printf(TEXT("no blow made: blow wants <amount above 0> <alive|dead> and a unit, it got '%s'"), *BSDev::Rest(B, 1));
			return false;
		}
		const float Taken = Unit->ApplyDamage(Amount, nullptr, NAME_None);
		Out = FString::Printf(TEXT("a blow of %.0f took %.0f: %s, health %.0f of %.0f, the unit undying %d"), Amount, Taken, Unit->IsDead() ? TEXT("dead") : TEXT("alive"),
			Unit->GetHealth(), Unit->GetMaxHealth(), Unit->IsUndying() ? 1 : 0);
		return Outcome == TEXT("dead") ? Unit->IsDead() : (!Unit->IsDead() && Unit->GetHealth() >= 0.5f);
	};
	if (What == TEXT("total"))
	{
		// total <n>: the test's last line; this many BSDevExpect lines ran before it (a line that never ran is a NO).
		bYes = Arg(1).IsNumeric() && RanBefore == FCString::Atoi(*Arg(1));
		Seen = FString::Printf(TEXT("%d checks ran before this one"), RanBefore);
	}
	else if (What == TEXT("title"))
	{
		const UBSUISubsystem* UI = UBSUISubsystem::Get(this);
		const bool bUp = UI && UI->GetModel().bTitle;
		bYes = bUp == BSDev::IsOn(W, 1);
		Seen = bUp ? TEXT("the title is up") : TEXT("no title");
	}
	else if (What == TEXT("idle"))
	{
		bYes = !IsBusy();
		Seen = IsBusy() ? DescribeBusy() : TEXT("nothing waits");
	}
	else if (What == TEXT("panel"))
	{
		bYes = bPanelOpen == BSDev::IsOn(W, 1);
		// Which key, click or line opened or closed it last: a NO says at once whether the test, the game or the desktop did.
		Seen = FString::Printf(TEXT("%s; %s"), bPanelOpen ? TEXT("open") : TEXT("closed"), *DescribeLastChange());
	}
	else if (What == TEXT("rules"))
	{
		const ABSGameState* State = GetWorld()->GetGameState<ABSGameState>();
		UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
		if (State && Combat)
		{
			Seen = FString::Printf(TEXT("%d %d %d %d"), State->bAllowDoubleJump, State->bAllowDash,
				State->bAllowSprint, Combat->GetData().XpForNextLevel(1));
			bYes = Seen == BSDev::Rest(W, 1);
		}
	}
	else if (What == TEXT("desktop"))
	{
		// desktop <n>: this many keys and presses from the desktop reached the panel in this run (each left alone in a test run).
		bYes = Arg(1).IsNumeric() && DesktopSeen == FCString::Atoi(*Arg(1));
		Seen = FString::Printf(TEXT("%d from the desktop, %d of them left alone (%s)"), DesktopSeen, DesktopLeft,
			IsGuardingDesktop() ? TEXT("an unattended test run: the panel takes only its script's") : TEXT("not a guarded run"));
	}
	else if (What == TEXT("page"))
	{
		bYes = Page == PageByWord(BSDev::Rest(W, 1));
		Seen = PageName(Page);
	}
	else if (What == TEXT("at") && Hero)
	{
		// at <place> <metres>: put there by the panel, and he still stands within so many metres of that spot, on his feet.
		const float Metres = Arg(2).IsEmpty() ? 5.f : FCString::Atof(*Arg(2));
		const FVector Feet = Hero->GetActorLocation();
		const float Off = FVector2D::Distance(FVector2D(Feet.X, Feet.Y), FVector2D(LastFeet.X, LastFeet.Y)) / 100.f;
		const UCharacterMovementComponent* Move = Hero->GetCharacterMovement();
		const bool bStanding = Move->IsMovingOnGround() || Move->MovementMode == MOVE_Flying || Hero->FindComponentByClass<UBSMountComponent>()->HasMount();
		// On the ground he was put on (his feet at its height), and that ground near the point the place asked for.
		const float FeetOff = FMath::Abs(static_cast<float>(Feet.Z - Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - LastFeet.Z));
		const float TargetOff = FVector2D::Distance(FVector2D(LastFeet.X, LastFeet.Y), LastTarget);
		// [<ground height cm> <within cm> [<most m from the point>]] (devpanel-001): that ground at the height the data
		// gives (a demon stone's or the pentagram's ground, demon.json), and no farther from the place's point than so
		// many metres (open land may be looked for up to OpenGroundSearchCm away).
		bool bHeight = true;
		bool bNear = true;
		FString HeightSeen;
		if (!Arg(3).IsEmpty())
		{
			const float Within = Arg(4).IsNumeric() ? FCString::Atof(*Arg(4)) : 100.f;
			bHeight = Arg(3).IsNumeric() && FMath::Abs(static_cast<float>(LastFeet.Z) - FCString::Atof(*Arg(3))) <= Within;
			bNear = Arg(5).IsEmpty() || (Arg(5).IsNumeric() && TargetOff <= FCString::Atof(*Arg(5)) * 100.f);
			HeightSeen = FString::Printf(TEXT(", the ground at %.0f cm (wanted %s within %.0f)%s"), LastFeet.Z, *Arg(3), Within,
				Arg(5).IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", at most %s m from the point"), *Arg(5)));
		}
		bYes = !Hold.bActive && !bCoverPending && LastPlace == FName(*Arg(1)) && Off <= Metres && bStanding && FeetOff < 80.f && TargetOff <= LastTargetCm && bHeight && bNear;
		Seen = FString::Printf(TEXT("last place %s, %.1f m from where he was put, his feet %.0f cm off that ground, the ground %.1f m from the place's point (allowed %.0f), %s, at %s%s"),
			*LastPlace.ToString(), Off, FeetOff, TargetOff / 100.f, LastTargetCm / 100.f,
			bStanding ? TEXT("standing") : *FString::Printf(TEXT("movement mode %d"), static_cast<int32>(Move->MovementMode)), *Feet.ToCompactString(), *HeightSeen);
	}
	else if (What == TEXT("realmhero") && Hero && GetWorld()->GetNetMode() == NM_Client)
	{
		// Observe the replicated pawn on this client, independently of the F1 snapshot.
		Seen = TEXT("hero not present");
		for (TActorIterator<ACharacter> It(GetWorld()); It; ++It)
		{
			const UBSCombatComponent* Other = UBSCombatSubsystem::GetCombatOf(*It);
			const UBSMountComponent* Ride = It->FindComponentByClass<UBSMountComponent>();
			if (!Other || !Ride || Other->GetUnitName() != Arg(1)) continue;
			const FName Id = Ride->HasMount() ? Ride->GetSpec().Id : NAME_None;
			const FVector At = It->GetActorLocation();
			bYes = Id == FName(*Arg(2));
			if (!Arg(3).IsEmpty())
			{
				const FBSDevPlace* Place = FindPlace(FName(*Arg(3)));
				bYes = bYes && Place && FVector2D::Distance(FVector2D(At.X, At.Y), Place->At) <= UBSDevSettings::Get()->OpenGroundSearchCm + 100.f;
			}
			Seen = FString::Printf(TEXT("ride=%s x=%.0f y=%.0f z=%.0f"), *Id.ToString(), At.X, At.Y, At.Z);
			break;
		}
	}
	else if (What == TEXT("mount") && Hero)
	{
		const UBSMountComponent* Mount = Hero->FindComponentByClass<UBSMountComponent>();
		const FName Wanted(*Arg(1));
		bYes = Wanted == TEXT("none") ? !Mount->HasMount() : (Mount->HasMount() && Mount->GetSpec().Id == Wanted);
		Seen = Mount->HasMount() ? FString::Printf(TEXT("on %s, state %d"), *Mount->GetSpec().Id.ToString(), static_cast<int32>(Mount->GetState())) : TEXT("on foot");
	}
	else if ((What == TEXT("class") || What == TEXT("level")) && Hero)
	{
		const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
		if (What == TEXT("class"))
		{
			bYes = Unit && Unit->GetClassId() == FName(*Arg(1)) && DevBody(Hero)->GetIdentity().ClassId == FName(*Arg(1));
		}
		else
		{
			bYes = Unit && Unit->GetLevel() == FCString::Atoi(*Arg(1));
		}
		Seen = Unit ? FString::Printf(TEXT("%s, level %d (identity %s)"), *Unit->GetClassId().ToString(), Unit->GetLevel(), *DevBody(Hero)->GetIdentity().ClassId.ToString()) : TEXT("no combat unit");
	}
	else if (What == TEXT("race") && Hero)
	{
		// His race and sex are the ones asked, and the body on him is the very asset the game's row for them names (lane
		// gear's lookup, the +HeroBodies= rows; it wants the sex exactly and the race by its plain word). A race said with
		// the body of before left on him is a NO, and so is a sex word that is not m or f. The asset's whole path is
		// compared, not its short name: two packages may hold meshes of one name (the judge's reads, 8 Dec 2026).
		const FString SexWord = Arg(2).ToLower();
		const bool bSexSaid = SexWord == TEXT("m") || SexWord == TEXT("f");
		const bool bFemale = SexWord == TEXT("f");
		const FBSHeroBody* Row = bSexSaid ? UBSGameSettings::Get()->FindHeroBody(FName(*Arg(1)), bFemale) : nullptr;
		const IBSHeroPawn* Body = DevBody(Hero);
		const USkeletalMesh* OnHim = Hero->GetMesh() ? Hero->GetMesh()->GetSkeletalMeshAsset() : nullptr;
		bYes = bSexSaid && Body && Row && OnHim && Body->GetIdentity().RaceId == FName(*Arg(1)) && Body->GetIdentity().bFemale == bFemale && FSoftObjectPath(OnHim) == Row->Mesh;
		Seen = !bSexSaid ? FString::Printf(TEXT("the sex asked is '%s', not m or f"), *Arg(2))
			: FString::Printf(TEXT("%s %s, mesh %s, the row's %s"), Body ? *Body->GetIdentity().RaceId.ToString() : TEXT("no hero body"), Body && Body->GetIdentity().bFemale ? TEXT("f") : TEXT("m"),
				*GetPathNameSafe(OnHim), Row ? *Row->Mesh.ToString() : TEXT("none: no body row for this race and sex"));
	}
	else if (What == TEXT("creature") && Hero)
	{
		// creature <id> [metres] [or_beaten | beaten | none]: one of that kind alive within so many metres of the hero.
		// With or_beaten, one that lies dead there counts too: it was made and has been beaten already (fx-tour-stop8-001,
		// 11 Dec 2026: the tour's AI party may kill a boss before the check). A body lies the combat settings'
		// CorpseSeconds (20 s) before it is taken away; one that was never made is neither, so the check still fails.
		// beaten: none alive and one or more lying dead; none: neither (the two proofs of that change ask for these).
		// The word is read exactly as written; any other word is a NO.
		const FName Wanted(*Arg(1));
		const float Metres = Arg(2).IsEmpty() ? 30.f : FCString::Atof(*Arg(2));
		const FString Mode = Arg(3);
		const bool bPlain = Mode.IsEmpty();
		const bool bOrBeaten = Mode.Equals(TEXT("or_beaten"), ESearchCase::CaseSensitive);
		const bool bBeaten = Mode.Equals(TEXT("beaten"), ESearchCase::CaseSensitive);
		const bool bNone = Mode.Equals(TEXT("none"), ESearchCase::CaseSensitive);
		int32 Standing = 0;
		int32 Beaten = 0;
		float Nearest = -1.f;
		for (TActorIterator<ABSCreature> It(GetWorld()); It; ++It)
		{
			if (It->GetCreatureId() != Wanted)
			{
				continue;
			}
			const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(*It);
			if (!Unit && !bPlain)
			{
				continue;   // the new words count only a creature that fights (the plain check is as it was)
			}
			const float Distance = FVector::Dist(It->GetActorLocation(), Hero->GetActorLocation()) / 100.f;
			if (Unit && Unit->IsDead())
			{
				Beaten += Distance <= Metres ? 1 : 0;
				continue;
			}
			if (Distance <= Metres)
			{
				++Standing;
			}
			Nearest = Nearest < 0.f ? Distance : FMath::Min(Nearest, Distance);
		}
		bYes = bPlain ? Standing > 0
			: bOrBeaten ? (Standing > 0 || Beaten > 0)
			: bBeaten ? (Standing == 0 && Beaten > 0)
			: bNone ? (Standing == 0 && Beaten == 0)
			: false;
		Seen = bPlain ? FString::Printf(TEXT("%d alive within %.0f m, the nearest %.1f m"), Standing, Metres, Nearest)
			: (bOrBeaten || bBeaten || bNone) ? FString::Printf(TEXT("%d alive and %d lying beaten within %.0f m, the nearest alive %.1f m"), Standing, Beaten, Metres, Nearest)
			: FString::Printf(TEXT("the word after the metres is '%s', not or_beaten, beaten or none"), *Mode);
	}
	else if (What == TEXT("recording"))
	{
		const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
		const UBSAIPlayerSubsystem* AI = UBSAIPlayerSubsystem::Get(this);
		const UBSQuestSubsystem* Book = UBSQuestSubsystem::Get(this);
		const UBSInventoryComponent* Bag = Hero ? Hero->FindComponentByClass<UBSInventoryComponent>() : nullptr;
		const UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
		const int32 Mobs = Creatures ? Creatures->CountTaggedAlive(BSDev::RecordingCamp) : -1;
		const int32 Party = AI ? AI->GetPlayerPartyIds().Num() : -1;
		const int32 Done = Book ? Book->GetCompletedCount() : -1;
		const int32 Slots = Bag ? Bag->GetUsedSlots() : -1;
		const bool bPaused = Save && Save->IsRehearsing();
		bYes = W.Num() == 6 && Mobs == FCString::Atoi(*Arg(1)) && Party == FCString::Atoi(*Arg(2)) &&
			Done == FCString::Atoi(*Arg(3)) && Slots >= FCString::Atoi(*Arg(4)) && bPaused == BSDev::IsOn(W, 5);
		Seen = FString::Printf(TEXT("mobs %d party %d done %d bag %d saving paused %d"), Mobs, Party, Done, Slots, bPaused);
	}
	else if (What == TEXT("party"))
	{
		const UBSAIPlayerSubsystem* AI = UBSAIPlayerSubsystem::Get(this);
		const int32 Members = AI ? AI->GetPlayerPartyIds().Num() : 0;
		bYes = Members >= FCString::Atoi(*Arg(1));
		Seen = FString::Printf(TEXT("%d in the party"), Members);
	}
	else if (What == TEXT("sun"))
	{
		// light-look-001: the light is fixed. "own" (or "fixed") is yes while the sun is lit and stands as the level placed
		// it (in the zone: the sky's own sun, where its fixed time puts it, with its own light), no time of the panel
		// holds, and the play camera has no stops of its own; a number is yes when the sun stands within half a degree of it.
		const UDirectionalLightComponent* Sun = BSSun::Find(GetWorld());
		const float Degrees = BSSun::Degrees(GetWorld());
		const float Stops = ExposureVolume ? ExposureVolume->Settings.AutoExposureBias * ExposureVolume->BlendWeight : 0.f;
		if (Arg(1) == TEXT("own") || Arg(1) == TEXT("fixed"))
		{
			FString Why;
			bYes = BSSun::IsAsPlaced(GetWorld(), Why) && TimeId.IsNone() && FMath::IsNearlyZero(Stops);
			if (!Why.IsEmpty())
			{
				Seen = Why + TEXT("; ");
			}
		}
		else
		{
			bYes = Sun && FMath::Abs(Degrees - FCString::Atof(*Arg(1))) < 0.5f;
		}
		Seen += Sun ? FString::Printf(TEXT("the sun at %.1f degrees, its light towards %.1f, %.1f lux, the play camera %+.2f stops"), Degrees,
			Sun->GetComponentRotation().Yaw, Sun->Intensity, Stops) : FString::Printf(TEXT("no sun in this level, the play camera %+.2f stops"), Stops);
	}
	else if (What == TEXT("god"))
	{
		// On: the flag on his own unit and his health full; off: no flag of the panel's on it (one the game set may stay).
		const UBSCombatComponent* Unit = Hero ? UBSCombatSubsystem::GetCombatOf(Hero) : nullptr;
		const bool bPanelFlag = bGodSetFlag && Unit && GodUnit.Get() == Unit && Unit->IsUndying();
		bYes = bGod == BSDev::IsOn(W, 1) && (bGod ? (Unit && Unit->IsUndying() && Unit->GetHealth() >= Unit->GetMaxHealth() - 0.5f) : (!bPanelFlag && !(bGodSetFlag && GodUnit.IsValid())));
		Seen = Unit ? FString::Printf(TEXT("god %d, the unit undying %d (the panel's flag %d), health %.0f of %.0f"), bGod ? 1 : 0, Unit->IsUndying() ? 1 : 0, bPanelFlag ? 1 : 0,
			Unit->GetHealth(), Unit->GetMaxHealth()) : TEXT("no unit");
	}
	else if (What == TEXT("stamina"))
	{
		// stamina <0|1>: the switch, and the hero's own mount component endless (and its charge full) or not.
		// And no other mount component in this world endless (a body he left, a hero before this one): exactly his, or none.
		const UBSMountComponent* Mount = Hero ? Hero->FindComponentByClass<UBSMountComponent>() : nullptr;
		const bool bWant = BSDev::IsOn(W, 1);
		int32 Endless = 0;
		for (TObjectIterator<UBSMountComponent> It; It; ++It)
		{
			if (It->GetWorld() == GetWorld() && It->IsGallopEndless())
			{
				++Endless;
			}
		}
		bYes = bStamina == bWant && Mount && Mount->IsGallopEndless() == bWant && (!bWant || Mount->GetGallopCharge() >= 0.999f)
			&& Endless == (bWant ? 1 : 0);
		Seen = Mount ? FString::Printf(TEXT("stamina %d, the mount endless %d, the charge at %.1f percent, %d endless in the world"), bStamina ? 1 : 0,
			Mount->IsGallopEndless() ? 1 : 0, Mount->GetGallopCharge() * 100.f, Endless) : TEXT("no mount component");
	}
	else if (What == TEXT("faces") && Hero)
	{
		// faces <degrees> (devpanel-001): he faces the point the last place looks at (a stone's middle, the circle's
		// centre), from where he stands now, within so many degrees.
		const FBSDevPlace* Place = FindPlace(LastPlace);
		const float Most = Arg(1).IsNumeric() ? FCString::Atof(*Arg(1)) : 10.f;
		if (Place && Place->bLook)
		{
			const FVector Feet = Hero->GetActorLocation();
			const float Want = static_cast<float>(FVector(Place->Look.X - Feet.X, Place->Look.Y - Feet.Y, 0.0).Rotation().Yaw);
			const float Facing = DevBody(Hero)->GetFacingYaw();
			const float Off = FMath::Abs(FMath::FindDeltaAngleDegrees(Facing, Want));
			bYes = Off <= Most;
			Seen = FString::Printf(TEXT("he faces %.1f, the point %.1f (%.1f off) from %.1f m away"), Facing, Want, Off,
				FVector2D::Distance(FVector2D(Feet.X, Feet.Y), FVector2D(Place->Look.X, Place->Look.Y)) / 100.f);
		}
		else
		{
			Seen = Place ? TEXT("the last place looks at no point") : TEXT("no last place");
		}
	}
	else if (What == TEXT("quests"))
	{
		// quests all (devpanel-001): quests.json read again here, apart from the page; every quest has its own row on the
		// Quests page, labelled with its title, with Take, Key step and Ready for that quest in that order; no other row
		// of the page sends a quest's line.
		TMap<FString, FString> Titles;
		if (const TSharedPtr<FJsonObject> Data = BSDev::ReadData(TEXT("quests.json")))
		{
			for (const TSharedPtr<FJsonObject>& Item : BSDev::Objects(Data, TEXT("quests")))
			{
				Titles.Add(BSDev::Text(Item, TEXT("id")), BSDev::Text(Item, TEXT("title")));
			}
		}
		TArray<FBSDevSection> Sections;
		const int32 QuestPage = PageByWord(TEXT("Quests"));
		if (QuestPage >= 0)
		{
			BuildPage(QuestPage, Sections);
		}
		const FString Lead = TEXT("BSDev quest ");
		TSet<FString> Rowed;
		int32 Rows = 0;
		FString Wrong;
		for (const FBSDevSection& Section : Sections)
		{
			for (const FBSDevRow& Row : Section.Rows)
			{
				bool bQuestRow = false;
				for (const FBSDevButton& Each : Row.Buttons)
				{
					bQuestRow |= Each.Line.StartsWith(Lead);
				}
				if (!bQuestRow)
				{
					continue;
				}
				++Rows;
				FString Id = Row.Buttons[0].Line.Mid(Lead.Len());
				Id.RemoveFromEnd(TEXT(" take"));
				const FString* Title = Titles.Find(Id);
				const bool bRight = Row.Buttons.Num() == 3 && Title && *Title == Row.Label && !Rowed.Contains(Id)
					&& Row.Buttons[0].Line == Lead + Id + TEXT(" take") && Row.Buttons[1].Line == Lead + Id + TEXT(" key")
					&& Row.Buttons[2].Line == Lead + Id + TEXT(" ready");
				if (bRight)
				{
					Rowed.Add(Id);
				}
				else if (Wrong.IsEmpty())
				{
					Wrong = FString::Printf(TEXT("; the row \"%s\" is not right (%d buttons, the first %s)"), *Row.Label, Row.Buttons.Num(), *Row.Buttons[0].Line);
				}
			}
		}
		FString Missing;
		for (const TPair<FString, FString>& Each : Titles)
		{
			if (!Rowed.Contains(Each.Key) && Missing.IsEmpty())
			{
				Missing = FString::Printf(TEXT("; %s has no row"), *Each.Key);
			}
		}
		bYes = Titles.Num() > 0 && Rowed.Num() == Titles.Num() && Rows == Titles.Num() && Arg(1) == TEXT("all");
		Seen = FString::Printf(TEXT("%d quests in quests.json, %d quest rows on the page, %d of them right%s%s"), Titles.Num(), Rows, Rowed.Num(), *Missing, *Wrong);
	}
	else if (What == TEXT("lastsection"))
	{
		// lastsection <page> <n> <line start> (devpanel-001): the page's last group with buttons has exactly n of them,
		// each sending a line that starts so (the Places page's last group: its six places and nothing after them).
		const int32 Wanted = PageByWord(Arg(1));
		const int32 Count = Arg(2).IsNumeric() ? FCString::Atoi(*Arg(2)) : -1;
		const FString Start = BSDev::Rest(W, 3);
		TArray<FBSDevSection> Sections;
		if (Wanted >= 0)
		{
			BuildPage(Wanted, Sections);
		}
		const FBSDevSection* Last = nullptr;
		for (const FBSDevSection& Section : Sections)
		{
			for (const FBSDevRow& Row : Section.Rows)
			{
				if (Row.Buttons.Num() > 0)
				{
					Last = &Section;
				}
			}
		}
		int32 Buttons = 0;
		int32 Starting = 0;
		if (Last)
		{
			for (const FBSDevRow& Row : Last->Rows)
			{
				for (const FBSDevButton& Each : Row.Buttons)
				{
					++Buttons;
					Starting += (!Start.IsEmpty() && Each.Line.StartsWith(Start)) ? 1 : 0;
				}
			}
		}
		bYes = Last && Count >= 0 && Buttons == Count && Starting == Count;
		Seen = Last ? FString::Printf(TEXT("the last group \"%s\": %d buttons, %d of them sending \"%s...\""), *Last->Title, Buttons, Starting, *Start)
			: TEXT("no group with buttons on that page");
	}
	else if (What == TEXT("undying") && Hero)
	{
		// undying <0|1>: his unit's flag as it stands, whoever set it.
		const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
		bYes = Unit && Unit->IsUndying() == BSDev::IsOn(W, 1);
		Seen = Unit ? FString::Printf(TEXT("the unit undying %d, god %d, the panel's flag %d"), Unit->IsUndying() ? 1 : 0, bGod ? 1 : 0, bGodSetFlag ? 1 : 0) : TEXT("no unit");
	}
	else if (What == TEXT("blow") && Hero)
	{
		bool bRefused = false;
		bYes = Blow(W, Seen, bRefused);
	}
	else if (What == TEXT("refused") && Hero)
	{
		// refused <a check's words>: that check, run as it is, is refused for its words and changes nothing (a blow with a
		// misspelt or missing word leaves his health as it was).
		const TArray<FString> Inner = BSDev::Words(BSDev::Rest(W, 1));
		const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
		const float Before = Unit ? Unit->GetHealth() : -1.f;
		bool bRefused = false;
		FString InnerSeen = TEXT("refused knows blow");
		if (Inner.Num() > 0 && Inner[0].Equals(TEXT("blow"), ESearchCase::IgnoreCase))
		{
			Blow(Inner, InnerSeen, bRefused);
		}
		const float After = Unit ? Unit->GetHealth() : -1.f;
		bYes = bRefused && Unit && !Unit->IsDead() && FMath::IsNearlyEqual(Before, After, 0.01f);
		Seen = FString::Printf(TEXT("%s; health %.0f before, %.0f after"), *InnerSeen, Before, After);
	}
	else if (What == TEXT("placeline"))
	{
		// placeline <1|0> <a line>: whether the panel takes that line for a place (the check of LoadData), and the line the
		// move would run (built from the checked values).
		FName Thing;
		int32 Point = 0;
		float Cm = 0.f;
		float Yaw = 0.f;
		const bool bTaken = BSDev::ParseQuestLine(BSDev::Rest(W, 2), Thing, Point, Cm, Yaw);
		bYes = W.Num() > 2 && bTaken == BSDev::IsOn(W, 1);
		Seen = bTaken ? FString::Printf(TEXT("taken: the move runs '%s'"), *BSDev::QuestLine(Thing, Point, Cm, Yaw)) : TEXT("refused: the place would be left out");
	}
	else if (What == TEXT("fly") && Hero)
	{
		const bool bFlying = Hero->GetCharacterMovement()->MovementMode == MOVE_Flying;
		bYes = bFly == BSDev::IsOn(W, 1) && bFlying == bFly;
		Seen = FString::Printf(TEXT("fly %d, flying %d, z %.0f"), bFly ? 1 : 0, bFlying ? 1 : 0, Hero->GetActorLocation().Z);
	}
	else if (What == TEXT("speed") && Hero)
	{
		// speed <x> [cm/s]: the panel's factor, and his run speed that factor of the body's own; at x1 nothing of the panel's on
		// him and the speed it gave back still his; with a number, exactly that run speed.
		const float Wanted = FCString::Atof(*Arg(1));
		const bool bOwn = bSpeedApplied ? FMath::IsNearlyEqual(DevBody(Hero)->GetRunSpeed(), BaseRunSpeed * Wanted, 1.f)
			: FMath::IsNearlyEqual(Wanted, 1.f, 0.01f) && (GivenBackPawn.Get() != Hero || FMath::IsNearlyEqual(DevBody(Hero)->GetRunSpeed(), GivenBackRunSpeed, 1.f));
		const bool bNumber = Arg(2).IsEmpty() || (Arg(2).IsNumeric() && FMath::IsNearlyEqual(DevBody(Hero)->GetRunSpeed(), FCString::Atof(*Arg(2)), 1.f));
		bYes = FMath::IsNearlyEqual(Speed, Wanted, 0.01f) && bOwn && bNumber;
		Seen = FString::Printf(TEXT("speed %.2f, run %.0f cm/s (%s %.0f)"), Speed, DevBody(Hero)->GetRunSpeed(), bSpeedApplied ? TEXT("the body's own") : TEXT("given back"),
			bSpeedApplied ? BaseRunSpeed : GivenBackRunSpeed);
	}
	else if (What == TEXT("window"))
	{
		// window <name> <1|0>: one of the interface's windows (menu, bag, map, character, settings) open or not.
		const UBSUISubsystem* UI = UBSUISubsystem::Get(this);
		const bool bOpen = UI && UI->IsWindowOpen(FName(*Arg(1)));
		bYes = bOpen == BSDev::IsOn(W, 2);
		Seen = FString::Printf(TEXT("%s %s"), *Arg(1), bOpen ? TEXT("open") : TEXT("closed"));
	}
	else if (What == TEXT("ui"))
	{
		const UBSPhotoSubsystem* Photo = UBSPhotoSubsystem::Get(this);
		const bool bHidden = Photo && Photo->IsInterfaceHidden();
		bYes = bHidden == !BSDev::IsOn(W, 1);
		Seen = bHidden ? TEXT("hidden") : TEXT("shown");
	}
	else if (What == TEXT("button"))
	{
		// button <page> <line...> (devpanel-001): the page, as the panel builds it now, has a button that sends exactly
		// this line (a quest's Take, a place's teleport); the page by its word, as "page" takes it.
		const int32 Wanted = PageByWord(Arg(1));
		const FString Want = BSDev::Rest(W, 2);
		TArray<FBSDevSection> Sections;
		if (Wanted >= 0)
		{
			BuildPage(Wanted, Sections);
		}
		FString Label;
		FString Under;
		for (const FBSDevSection& Section : Sections)
		{
			for (const FBSDevRow& Row : Section.Rows)
			{
				for (const FBSDevButton& Each : Row.Buttons)
				{
					if (Label.IsEmpty() && Each.Line == Want)
					{
						Label = Row.Label.IsEmpty() ? Each.Label : Row.Label + TEXT(": ") + Each.Label;
						Under = Section.Title;
					}
				}
			}
		}
		bYes = Wanted >= 0 && !Want.IsEmpty() && !Label.IsEmpty();
		Seen = Wanted < 0 ? FString::Printf(TEXT("no page '%s'"), *Arg(1))
			: Label.IsEmpty() ? FString::Printf(TEXT("no button of the page %s sends it (%d sections)"), *PageName(Wanted), Sections.Num())
			: FString::Printf(TEXT("'%s' under '%s'"), *Label, *Under);
	}
	else
	{
		Seen = TEXT("BSDevExpect knows total, title, idle, panel, page, at, mount, class, level, race, creature, party, sun, god, undying, blow, refused, placeline, fly, speed, window, ui, button");
	}
	if (bYes)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSDevExpect %s: yes (%s)"), *Line, *Seen);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSDevExpect %s: NO (%s)"), *Line, *Seen);
	}
}

// ---------------------------------------------------------------------------------------------- Windows' own key state
// At the file's very end, so that no code of this file meets Windows' header and its macros.

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

bool UBSDevSubsystem::IsFromDesktop(const FKey& Key) const
{
#if PLATFORM_WINDOWS
	int32 Code = 0;
	if (Key == EKeys::LeftMouseButton) { Code = VK_LBUTTON; }
	else if (Key == EKeys::RightMouseButton) { Code = VK_RBUTTON; }
	else if (Key == EKeys::MiddleMouseButton) { Code = VK_MBUTTON; }
	else
	{
		const uint32* KeyCode = nullptr;
		const uint32* CharCode = nullptr;
		FInputKeyManager::Get().GetCodesFromKey(Key, KeyCode, CharCode);
		Code = KeyCode ? static_cast<int32>(*KeyCode) : 0;
	}
	// Windows' own state of the key: down only for what came through Windows (a hand, a remote desktop, SendInput);
	// a key or a press the game makes inside Slate (BSUIKey, BSDevClick, BSCamPress) never reaches it.
	return Code > 0 && Code < 256 && (::GetAsyncKeyState(Code) & 0x8000) != 0;
#else
	return false;
#endif
}
