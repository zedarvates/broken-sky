#include "BSUIOnlineEnd.h"
#include "BSWindowDrag.h"
#include "Net/BSOdycerIsolation.h"
#include "BSLoadingSubsystem.h"
#include "BSNet.h"
#include "BSNetAccount.h"
#include "BSPlayerKeys.h"
#include "BSSaveSubsystem.h"
#include "BSText.h"
#include "BSUIPaint.h"
#include "BSUISubsystem.h"
#include "BrokenSky.h"
#include "SBSHud.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SViewport.h"

namespace
{
	// What the engine's server says (AGameSession::ApproveLogin; UNetDriver::Shutdown).
	const TCHAR* const WordFull = TEXT("Server full");
	const TCHAR* const WordClosed = TEXT("Host closed the connection");
	// What our realm server says, at its door and when it sends a player away: this and a code of server/CONTRACT.md
	// (UBSNetRealm::DoorWord, which is the server's own).
	const TCHAR* const WordRealm = TEXT("BSJoin:");
	// The engine's words when the server asks for another version (UPendingNetGame, NMT_Upgrade), and when the name of
	// the server leads nowhere.
	const TCHAR* const WordVersion = TEXT("incompatible version");
	const TCHAR* const WordAddress = TEXT("resol");

	/** Seconds the level has had its hero before the message comes: the interface decides about the title in its first frames. */
	constexpr float SettleSeconds = 0.6f;

	/** A test's control, and the pictures of before: as it was, no message, no title, and the save goes on. */
	bool IsOldWay()
	{
#if BS_PUBLIC_BUILD
		return false;
#else
		static const bool bOldWay = FParse::Param(FCommandLine::Get(), TEXT("BSOnlineEndOldWay"));
		return bOldWay;
#endif
	}

	/** The keys while the message is up: Enter, Space and Escape close it, no other key press reaches the game or the
	 *  title. It closes as the key comes up, so that a key held down does not go on to log him in at the title. */
	class FBSOnlineEndKeys : public IInputProcessor
	{
	public:
		explicit FBSOnlineEndKeys(UBSOnlineEndSubsystem* InOwner) : Owner(InOwner) {}
		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
		virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
		{
			const FKey Key = InKeyEvent.GetKey();
			if ((InKeyEvent.IsAltDown() && (Key == EKeys::Enter || Key == EKeys::F4)) || !IsForThisGame(SlateApp))
			{
				return false;   // (the window's own size and its end)
			}
			if (!InKeyEvent.IsRepeat() && (Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Escape ||
				Key == EKeys::Virtual_Gamepad_Accept.GetVirtualKey() || Key == EKeys::Virtual_Gamepad_Back.GetVirtualKey()))
			{
				Closing = Key;
			}
			return true;
		}
		virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
		{
			// (Every other key's end goes on: it may have been pressed before the message came.)
			if (!Closing.IsValid() || InKeyEvent.GetKey() != Closing)
			{
				return false;
			}
			Closing = FKey();
			if (Owner.IsValid())
			{
				Owner->CloseWindow();   // (it takes this object out of Slate: the last thing done here)
			}
			return true;
		}
		virtual const TCHAR* GetDebugName() const override { return TEXT("BSOnlineEndKeys"); }

	private:
		/** In the editor several games and the editor's own windows share one Slate: only this game's window counts. */
		bool IsForThisGame(const FSlateApplication& SlateApp) const
		{
			if (!GIsEditor)
			{
				return true;
			}
			const UGameInstance* Instance = Owner.IsValid() ? Owner->GetGameInstance() : nullptr;
			const UGameViewportClient* Viewport = Instance ? Instance->GetGameViewportClient() : nullptr;
			const TSharedPtr<SViewport> Picture = Viewport ? const_cast<UGameViewportClient*>(Viewport)->GetGameViewportWidget() : nullptr;
			return Picture.IsValid() && (Picture->HasAnyUserFocus().IsSet() || Picture->HasFocusedDescendants());
		}

		TWeakObjectPtr<UBSOnlineEndSubsystem> Owner;
		FKey Closing;
	};
}

/** The message's window, over everything but the loading screen: the windows' own frame, a sentence and one button. */
class SBSOnlineEnd : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBSOnlineEnd) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UBSOnlineEndSubsystem* InOwner, EBSOnlineEnd InReason)
	{
		Owner = InOwner;
		Reason = InReason;
		Since = FPlatformTime::Seconds();
		SetVisibility(EVisibility::Visible);
	}

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override { return FVector2D::ZeroVector; }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const UBSUISubsystem* UI = Interface();
		if (!UI)
		{
			return LayerId;
		}
		FBSUIStyle& Style = UI->GetStyle();
		const FGeometry Design = DesignGeometry(AllottedGeometry);
		FBSUIPaint Paint(Style, Design, OutDrawElements, LayerId + 1, InWidgetStyle.GetColorAndOpacityTint().A);
		Paint.Alpha *= FMath::Clamp(static_cast<float>(FPlatformTime::Seconds() - Since) / 0.16f, 0.f, 1.f);

		const FVector2f Screen(Design.GetLocalSize());
		Paint.Fill(FBox2f(FVector2f::ZeroVector, Screen), Style.Color(TEXT("cloak.950"), Style.Opacity(TEXT("scrim.modal"), 0.45f)));

		TArray<FString> Rows;
		const FBox2f Frame = FrameIn(Screen, Style, Paint.GetScale(), Rows);
		Paint.WindowPanel(Frame);
		Paint.WindowHeader(Frame, UBSOnlineEndSubsystem::TitleOf(Reason));
		const FBSUITypeStyle& Read = Style.Type(TEXT("read"));
		float Y = Frame.Min.Y + HeaderHeight + Pad;
		for (const FString& Row : Rows)
		{
			Paint.Text(FBSText::Raw(Row), Read, FBox2f(FVector2f(Frame.Min.X + Side, Y), FVector2f(Frame.Max.X - Side, Y + RowHeight)), Style.Color(TEXT("ivory")), EBSUIAlign::Centre);
			Y += RowHeight;
		}
		const FVector2f Pointer(Design.AbsoluteToLocal(UI->GetPointerAbsolute()));
		BSUIPaintButton(Paint, ButtonIn(Frame), BSLOC("Close"), Pointer, true, true);
		return Paint.GetLayer();
	}

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (Drag.Begin(DesignGeometry(MyGeometry), MouseEvent))
		{
			bPressed = false;
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
		bPressed = MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && IsOnButton(MyGeometry, MouseEvent);
		return FReply::Handled();
	}

	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (HasMouseCapture() && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			return FReply::Handled().ReleaseMouseCapture();
		}
		const bool bClicked = bPressed && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && IsOnButton(MyGeometry, MouseEvent);
		bPressed = false;
		if (bClicked && Owner.IsValid())
		{
			Owner->CloseWindow();
		}
		return FReply::Handled();
	}

	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override { return OnMouseButtonDown(MyGeometry, MouseEvent); }
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override { return FReply::Handled(); }
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (HasMouseCapture())
		{
			Drag.Move(DesignGeometry(MyGeometry), MouseEvent);
			Invalidate(EInvalidateWidgetReason::Paint);
		}
		return FReply::Handled();
	}

private:
	mutable FBSWindowDrag Drag;
	static constexpr float Width = 600.f;
	static constexpr float Side = 44.f;
	static constexpr float HeaderHeight = 52.f;
	static constexpr float Pad = 28.f;
	static constexpr float RowHeight = 26.f;
	static constexpr float ButtonWidth = 220.f;
	static constexpr float ButtonHeight = 46.f;

	const UBSUISubsystem* Interface() const
	{
		const UGameInstance* Instance = Owner.IsValid() ? Owner->GetGameInstance() : nullptr;
		const UBSUISubsystem* UI = Instance ? UBSUISubsystem::Get(Instance->GetWorld()) : nullptr;
		return UI && UI->HasHud() ? UI : nullptr;
	}

	/** The interface's own design pixels (SBSHudRoot's scale), whatever scale the engine laid this out at. */
	FGeometry DesignGeometry(const FGeometry& Mine) const
	{
		const UBSUISubsystem* UI = Interface();
		const float Scale = UI && UI->GetModel().Scale > 0.01f ? UI->GetModel().Scale / FMath::Max(Mine.Scale, 0.01f) : 1.f;
		return Mine.MakeChild(Mine.GetLocalSize() / Scale, FSlateLayoutTransform(Scale));
	}

	FBox2f FrameIn(const FVector2f& Screen, const FBSUIStyle& Style, float Scale, TArray<FString>& OutRows) const
	{
		const float Wide = FMath::Min(Width, Screen.X - 24.f);
		FBSUIPaint::WrapText(FBSText::Tr(UBSOnlineEndSubsystem::WordsOf(Reason)), Style.Type(TEXT("read")).Font, Wide - 2.f * Side, Scale, 0, OutRows);
		const float Tall = HeaderHeight + Pad + RowHeight * static_cast<float>(OutRows.Num()) + Pad + ButtonHeight + Pad;
		const FVector2f Middle(Screen.X * 0.5f, Screen.Y * 0.45f);
		return Drag.Place(Middle - FVector2f(Wide, Tall) * 0.5f, FVector2f(Wide, Tall), Screen);
	}

	static FBox2f ButtonIn(const FBox2f& Frame)
	{
		const float Left = (Frame.Min.X + Frame.Max.X - ButtonWidth) * 0.5f;
		return FBox2f(FVector2f(Left, Frame.Max.Y - Pad - ButtonHeight), FVector2f(Left + ButtonWidth, Frame.Max.Y - Pad));
	}

	bool IsOnButton(const FGeometry& Mine, const FPointerEvent& MouseEvent) const
	{
		const UBSUISubsystem* UI = Interface();
		if (!UI)
		{
			return false;
		}
		const FGeometry Design = DesignGeometry(Mine);
		TArray<FString> Rows;
		const FBox2f Button = ButtonIn(FrameIn(FVector2f(Design.GetLocalSize()), UI->GetStyle(), Design.Scale, Rows));
		return Button.IsInside(FVector2f(Design.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition())));
	}

	TWeakObjectPtr<UBSOnlineEndSubsystem> Owner;
	EBSOnlineEnd Reason = EBSOnlineEnd::None;
	double Since = 0.0;
	bool bPressed = false;
};

// ---------------------------------------------------------------------------------------------- what an event means

EBSOnlineEnd UBSOnlineEndSubsystem::ReasonOf(ENetworkFailure::Type Type, const FString& Words, bool bReached, bool bPlayed)
{
	// What the server says comes before what the engine makes of it.
	if (Words.StartsWith(WordRealm))
	{
		const FString Code = Words.Mid(FCString::Strlen(WordRealm));
		if (Code == TEXT("realm_full"))
		{
			return EBSOnlineEnd::Full;
		}
		if (Code == TEXT("realm_down") || Code == TEXT("realm_refused") || Code == TEXT("realm_replaced") || Code == TEXT("unavailable"))
		{
			return EBSOnlineEnd::Closed;
		}
		// (not_here: his visit is over at the service while he played on. He was let in, so the connection is what ended.)
		return Code == TEXT("not_here") && bPlayed ? EBSOnlineEnd::Lost : EBSOnlineEnd::NotLetIn;
	}
	if (Type == ENetworkFailure::OutdatedClient || Type == ENetworkFailure::OutdatedServer || Words.Contains(WordVersion))
	{
		return EBSOnlineEnd::OtherVersion;
	}
	if (Words.StartsWith(WordFull))
	{
		return EBSOnlineEnd::Full;
	}
	if (Words.StartsWith(WordClosed))
	{
		return EBSOnlineEnd::Closed;
	}
	switch (Type)
	{
	case ENetworkFailure::NetGuidMismatch:
	case ENetworkFailure::NetChecksumMismatch:
		return EBSOnlineEnd::OtherVersion;
	case ENetworkFailure::ConnectionLost:
	case ENetworkFailure::ConnectionTimeout:
		return bReached ? EBSOnlineEnd::Lost : EBSOnlineEnd::NoAnswer;
	case ENetworkFailure::FailureReceived:
		// (Words this game does not know: a player who had his hero there was not refused, and the server may go on.)
		return bPlayed ? EBSOnlineEnd::Lost : EBSOnlineEnd::NotLetIn;
	default:
		return Words.Contains(WordAddress) ? EBSOnlineEnd::NoAnswer : EBSOnlineEnd::NotLetIn;
	}
}

EBSOnlineEnd UBSOnlineEndSubsystem::ReasonOf(ETravelFailure::Type Type)
{
	switch (Type)
	{
	case ETravelFailure::PackageMissing:
	case ETravelFailure::PackageVersion:
	case ETravelFailure::NoDownload:
		return EBSOnlineEnd::OtherVersion;   // (the server's level is not in this build)
	case ETravelFailure::PendingNetGameCreateFailure:
	case ETravelFailure::InvalidURL:
		return EBSOnlineEnd::NoAnswer;       // (the address leads nowhere)
	default:
		return EBSOnlineEnd::NotLetIn;
	}
}

const TCHAR* UBSOnlineEndSubsystem::TitleOf(EBSOnlineEnd Reason)
{
	switch (Reason)
	{
	case EBSOnlineEnd::Lost: return BSLOC("Connection lost");
	case EBSOnlineEnd::Closed: return BSLOC("Server closed");
	case EBSOnlineEnd::Full: return BSLOC("Server full");
	case EBSOnlineEnd::OtherVersion: return BSLOC("Another version");
	case EBSOnlineEnd::NotLetIn: return BSLOC("Not let in");
	case EBSOnlineEnd::NoAnswer: return BSLOC("No answer");
	default: return TEXT("");
	}
}

const TCHAR* UBSOnlineEndSubsystem::WordsOf(EBSOnlineEnd Reason)
{
	switch (Reason)
	{
	case EBSOnlineEnd::Lost: return BSLOC("The connection to the server was lost. Check your network, then join again.");
	case EBSOnlineEnd::Closed: return BSLOC("The server has closed. Try to join again later.");
	case EBSOnlineEnd::Full: return BSLOC("There is no room for another player on this server. Try to join again later.");
	case EBSOnlineEnd::OtherVersion: return BSLOC("The server runs another version of the game. Update the game, then join again.");
	case EBSOnlineEnd::NotLetIn: return BSLOC("The server did not let your hero in. Try to join again later.");
	case EBSOnlineEnd::NoAnswer: return BSLOC("The server does not answer. Check the address and your network, then try again.");
	default: return TEXT("");
	}
}

const TCHAR* UBSOnlineEndSubsystem::IdOf(EBSOnlineEnd Reason)
{
	switch (Reason)
	{
	case EBSOnlineEnd::Lost: return TEXT("lost");
	case EBSOnlineEnd::Closed: return TEXT("closed");
	case EBSOnlineEnd::Full: return TEXT("full");
	case EBSOnlineEnd::OtherVersion: return TEXT("version");
	case EBSOnlineEnd::NotLetIn: return TEXT("refused");
	case EBSOnlineEnd::NoAnswer: return TEXT("silent");
	default: return TEXT("none");
	}
}

// ---------------------------------------------------------------------------------------------- the engine's events

UBSOnlineEndSubsystem* UBSOnlineEndSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
	UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UBSOnlineEndSubsystem>() : nullptr;
}

bool UBSOnlineEndSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient()) return false;
	return Super::ShouldCreateSubsystem(Outer) && !IsRunningDedicatedServer() && !IsRunningCommandlet();
}

void UBSOnlineEndSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (GEngine)
	{
		GEngine->OnNetworkFailure().AddUObject(this, &UBSOnlineEndSubsystem::WhenNetworkFails);
		GEngine->OnTravelFailure().AddUObject(this, &UBSOnlineEndSubsystem::WhenTravelFails);
	}
	LoadedHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(this, &UBSOnlineEndSubsystem::WhenLevelLoaded);
}

void UBSOnlineEndSubsystem::Deinitialize()
{
	if (GEngine)
	{
		GEngine->OnNetworkFailure().RemoveAll(this);
		GEngine->OnTravelFailure().RemoveAll(this);
	}
	FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(LoadedHandle);
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	TickHandle.Reset();
	Pending = EBSOnlineEnd::None;
	CloseWindow();
	Super::Deinitialize();
}

bool UBSOnlineEndSubsystem::IsOurs(const UWorld* World, const UNetDriver* Driver) const
{
	const UGameInstance* Instance = GetGameInstance();
	if (World)
	{
		return World->GetGameInstance() == Instance;
	}
	// (A connection that was still being made has no world: the context that makes it has.)
	const FWorldContext* Context = Instance && GEngine ? Instance->GetWorldContext() : nullptr;
	if (!Context || Driver)
	{
		return Context && Context->PendingNetGame && Context->PendingNetGame->NetDriver == Driver;
	}
	// (Neither: it is ours only when no other game runs in this process, as in the editor.)
	int32 Games = 0;
	for (const FWorldContext& Any : GEngine->GetWorldContexts())
	{
		Games += Any.OwningGameInstance ? 1 : 0;
	}
	return Games == 1;
}

void UBSOnlineEndSubsystem::WhenLevelLoaded(UWorld* World)
{
	if (!World || World->GetGameInstance() != GetGameInstance())
	{
		return;
	}
	if (FBSNet::IsJoinedClient(World))
	{
		// In a server's world the hero is the server's. From here on the slot is left alone, whatever ends this.
		bOnline = true;
		bPlayed = false;
		bBack = false;
		Pending = EBSOnlineEnd::None;
		CloseWindow();
		HoldSave();
		StartTicking();
	}
	else if (bOnline)
	{
		bOnline = false;
		bBack = true;
		HeroSeconds = 0.f;
		bScriptStarted = false;
		HoldSave();
		StartTicking();
	}
}

void UBSOnlineEndSubsystem::HoldSave()
{
	UBSSaveSubsystem* Save = GetGameInstance()->GetSubsystem<UBSSaveSubsystem>();
	if (Save && !IsOldWay())
	{
		Save->SetInWorld(false);
	}
}

void UBSOnlineEndSubsystem::StartTicking()
{
	if (!TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UBSOnlineEndSubsystem::Tick));
	}
}

void UBSOnlineEndSubsystem::WhenNetworkFails(UWorld* World, UNetDriver* Driver, ENetworkFailure::Type Type, const FString& Words)
{
	// Only this game's connection to a server, the one it has or the one it is making: not a server's to its players, not
	// a driver beside the game's, and not an old one whose end was told already (the game's own level is there since).
	const bool bReached = bOnline && Driver && Driver->NetDriverName == NAME_GameNetDriver;
	if (!Driver || (!bReached && Driver->NetDriverName != NAME_PendingNetDriver) || !IsOurs(World, Driver))
	{
		return;
	}
	// A player who is sent away hears why while he is still connected; the engine's event then has no words.
	UBSNetAccount* Account = GetGameInstance()->GetSubsystem<UBSNetAccount>();
	const FString LastWord = Account && !Words.StartsWith(WordRealm) ? Account->TakeLastWord() : FString();
	const FString& Said = LastWord.IsEmpty() ? Words : LastWord;
	Note(ReasonOf(Type, Said, bReached, bReached && bPlayed), FString::Printf(TEXT("%s, %s"), ENetworkFailure::ToString(Type),
		!bReached ? TEXT("he was not in its world yet") : bPlayed ? TEXT("he played there") : TEXT("he had no hero there yet")));
}

void UBSOnlineEndSubsystem::WhenTravelFails(UWorld* World, ETravelFailure::Type Type, const FString& Words)
{
	if (!IsOurs(World, nullptr))
	{
		return;
	}
	// A level of the single-player game that will not load is no connection's end.
	const FWorldContext* Context = GetGameInstance()->GetWorldContext();
	const UBSUISubsystem* UI = UBSUISubsystem::Get(GetGameInstance()->GetWorld());
	const bool bJoining = bOnline || (UI && UI->GetModel().Account.bJoining) ||
		(Context && Context->PendingNetGame) || Type == ETravelFailure::PendingNetGameCreateFailure;
	if (bJoining)
	{
		Note(ReasonOf(Type), FString(ETravelFailure::ToString(Type)));
	}
}

void UBSOnlineEndSubsystem::Note(EBSOnlineEnd Reason, const FString& From)
{
	// The first event says why; what follows is the engine taking the connection down.
	if (Pending != EBSOnlineEnd::None)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Online: the connection ended, and more of it: %s (the message stays '%s')"), *From, IdOf(Pending));
		return;
	}
	if (UBSUISubsystem* UI = UBSUISubsystem::Get(GetGameInstance()->GetWorld()))
	{
		UI->AccountJoinFailed();
	}
	Pending = Last = Reason;
	HeroSeconds = 0.f;
	bScriptStarted = false;
	// The level that comes now is the single-player world, with the game's default hero in it.
	HoldSave();
	StartTicking();
	UE_LOG(LogBrokenSky, Display, TEXT("Online: the connection ended: %s (%s)"), IdOf(Reason), *From);
}

bool UBSOnlineEndSubsystem::Tick(float DeltaSeconds)
{
	UWorld* World = GetGameInstance()->GetWorld();
	APlayerController* Controller = World && World->HasBegunPlay() ? World->GetFirstPlayerController() : nullptr;
	const bool bHero = Controller && Controller->GetPawn();
	if (bOnline)
	{
		// (Remembered for the whole connection: a hero who is dead or between two bodies has played as well.)
		bPlayed = bHero;
		if (bPlayed)
		{
			TickHandle.Reset();   // (the next level or the connection's end starts it again)
		}
		return !bPlayed;
	}
	if (Pending == EBSOnlineEnd::None && !bBack)
	{
		TickHandle.Reset();
		return false;
	}
	if (!bHero || !FBSNet::IsSinglePlayer(World) || !GetGameInstance()->GetGameViewportClient())
	{
		HeroSeconds = 0.f;
		return true;
	}
	if (!bScriptStarted)
	{
		bScriptStarted = true;
#if !BS_PUBLIC_BUILD
		// A test's second script: the controller of this level has begun the first one again (-BSTest=), which is over.
		FString After;
		if (FParse::Value(FCommandLine::Get(), TEXT("BSTestAfterEnd="), After))
		{
			Controller->ConsoleCommand(FString::Printf(TEXT("BSTest %s"), *After));
		}
#endif
	}
	if (IsOldWay())
	{
		Pending = EBSOnlineEnd::None;
		bBack = false;
		TickHandle.Reset();
		return false;
	}
	HeroSeconds += DeltaSeconds;
	UBSUISubsystem* UI = UBSUISubsystem::Get(World);
	if (HeroSeconds < SettleSeconds || !UI || !UI->HasHud())
	{
		return true;
	}
	// A player comes back to the title, also when he joined with -BSNoTitle or had played his own hero before. A test
	// run stays in the level, as it does at the start (-BSTitleAfterEnd: the title for it too).
	bool bPerson = !FApp::IsUnattended();
#if !BS_PUBLIC_BUILD
	bPerson |= FParse::Param(FCommandLine::Get(), TEXT("BSTitleAfterEnd"));
#endif
	if (bPerson && !GIsEditor && !UI->GetModel().bTitle)
	{
		UI->ShowTitle(true);
	}
	if (UBSLoadingSubsystem::IsCovering(World))
	{
		return true;
	}
	// (No reason: he left the server himself. The title alone says where he is.)
	const EBSOnlineEnd Reason = Pending;
	Pending = EBSOnlineEnd::None;
	bBack = false;
	if (UBSNetAccount* Account = GetGameInstance()->GetSubsystem<UBSNetAccount>())
	{
		Account->TakeLastWord();   // (told now: it is not the next connection's)
	}
	Show(Reason);
	TickHandle.Reset();
	return false;
}

// ---------------------------------------------------------------------------------------------- the window

void UBSOnlineEndSubsystem::Show(EBSOnlineEnd Reason)
{
	UGameViewportClient* Viewport = GetGameInstance()->GetGameViewportClient();
	if (!Viewport || !FSlateApplication::IsInitialized() || Reason == EBSOnlineEnd::None)
	{
		return;
	}
	CloseWindow();
	Window = SNew(SBSOnlineEnd, this, Reason);
	// Over the interface and the title (10), under the loading screen (10000).
	Viewport->AddViewportWidgetContent(Window.ToSharedRef(), 9000);
	Keys = MakeShared<FBSOnlineEndKeys>(this);
	FSlateApplication::Get().RegisterInputPreProcessor(Keys, 0);
	UE_LOG(LogBrokenSky, Display, TEXT("Online: the message is up: %s: '%s' '%s'"), IdOf(Reason), *FBSText::Tr(TitleOf(Reason)), *FBSText::Tr(WordsOf(Reason)));
}

void UBSOnlineEndSubsystem::ShowForTest(EBSOnlineEnd Reason)
{
	Last = Reason;
	Show(Reason);
}

void UBSOnlineEndSubsystem::CloseWindow()
{
	if (Keys.IsValid())
	{
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().UnregisterInputPreProcessor(Keys);
		}
		Keys.Reset();
	}
	if (Window.IsValid())
	{
		if (UGameViewportClient* Viewport = GetGameInstance() ? GetGameInstance()->GetGameViewportClient() : nullptr)
		{
			Viewport->RemoveViewportWidgetContent(Window.ToSharedRef());
		}
		Window.Reset();
		UE_LOG(LogBrokenSky, Display, TEXT("Online: the message is closed"));
	}
}

// ---------------------------------------------------------------------------------------------- for tests

#if !BS_PUBLIC_BUILD
namespace
{
	EBSOnlineEnd ReasonNamed(const FString& Id)
	{
		for (const EBSOnlineEnd Reason : { EBSOnlineEnd::Lost, EBSOnlineEnd::Closed, EBSOnlineEnd::Full, EBSOnlineEnd::OtherVersion, EBSOnlineEnd::NotLetIn, EBSOnlineEnd::NoAnswer })
		{
			if (Id.Equals(UBSOnlineEndSubsystem::IdOf(Reason), ESearchCase::IgnoreCase))
			{
				return Reason;
			}
		}
		return EBSOnlineEnd::None;
	}

	FAutoConsoleCommandWithWorldAndArgs GBSOnlineEndShow(TEXT("BSOnlineEndShow"),
		TEXT("BSOnlineEndShow <lost|closed|full|version|refused|silent>: put that message up, with no connection behind it. Anything else closes it."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (UBSOnlineEndSubsystem* End = UBSOnlineEndSubsystem::Get(World))
			{
				const EBSOnlineEnd Reason = ReasonNamed(Args.Num() > 0 ? Args[0] : FString());
				if (Reason == EBSOnlineEnd::None)
				{
					End->CloseWindow();
				}
				else
				{
					End->ShowForTest(Reason);
				}
			}
		}));

	FAutoConsoleCommandWithWorldAndArgs GBSOnlineEndExpect(TEXT("BSOnlineEndExpect"),
		TEXT("BSOnlineEndExpect reason|window|title|save|online <value>: an error line unless it is so. reason: lost closed full version refused silent none. window, title: up down. save: still (nothing is written now), runs. online: playing (he has his hero in a server's world), no."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const UBSOnlineEndSubsystem* End = UBSOnlineEndSubsystem::Get(World);
			const UBSUISubsystem* UI = UBSUISubsystem::Get(World);
			const UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(World);
			const FString What = Args.Num() > 0 ? Args[0] : FString();
			const FString Want = Args.Num() > 1 ? Args[1] : FString();
			const FString Is = !End || !UI || !Save ? FString(TEXT("not here"))
				: What == TEXT("reason") ? FString(UBSOnlineEndSubsystem::IdOf(End->GetLast()))
				: What == TEXT("window") ? FString(End->IsShown() ? TEXT("up") : TEXT("down"))
				: What == TEXT("title") ? FString(UI->GetModel().bTitle ? TEXT("up") : TEXT("down"))
				: What == TEXT("online") ? FString(FBSNet::IsJoinedClient(World) && End->HasPlayed() ? TEXT("playing") : TEXT("no"))
				: What == TEXT("save") ? FString(Save->IsInWorld() && Save->HasSlot() ? TEXT("runs") : TEXT("still"))
				: FString(TEXT("no such thing to ask"));
			if (Is.Equals(Want, ESearchCase::IgnoreCase))
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSOnlineEndExpect %s %s: yes"), *What, *Want);
			}
			else
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSOnlineEndExpect %s %s: NO, it is %s"), *What, *Want, *Is);
			}
		}));

	FAutoConsoleCommandWithWorldAndArgs GBSOnlineEndMeanings(TEXT("BSOnlineEndMeanings"),
		TEXT("BSOnlineEndMeanings: what each of the engine's events means to a player, held to a table, one line for each."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			struct FRow { ENetworkFailure::Type Type; const TCHAR* Words; bool bReached; bool bPlayed; EBSOnlineEnd Means; };
			const FRow Rows[] = {
				{ ENetworkFailure::ConnectionLost, TEXT(""), true, true, EBSOnlineEnd::Lost },
				{ ENetworkFailure::ConnectionTimeout, TEXT(""), true, true, EBSOnlineEnd::Lost },
				{ ENetworkFailure::ConnectionTimeout, TEXT(""), true, false, EBSOnlineEnd::Lost },
				{ ENetworkFailure::ConnectionTimeout, TEXT(""), false, false, EBSOnlineEnd::NoAnswer },
				{ ENetworkFailure::ConnectionLost, TEXT("BSJoin:realm_down"), true, true, EBSOnlineEnd::Closed },
				{ ENetworkFailure::ConnectionLost, TEXT("BSJoin:not_here"), true, true, EBSOnlineEnd::Lost },
				{ ENetworkFailure::ConnectionLost, TEXT("BSJoin:hero_refused"), true, true, EBSOnlineEnd::NotLetIn },
				{ ENetworkFailure::FailureReceived, TEXT("Host closed the connection."), true, true, EBSOnlineEnd::Closed },
				{ ENetworkFailure::FailureReceived, TEXT("words this game does not know"), true, true, EBSOnlineEnd::Lost },
				{ ENetworkFailure::FailureReceived, TEXT("words this game does not know"), true, false, EBSOnlineEnd::NotLetIn },
				{ ENetworkFailure::PendingConnectionFailure, TEXT("BSJoin:realm_down"), false, false, EBSOnlineEnd::Closed },
				{ ENetworkFailure::PendingConnectionFailure, TEXT("Server full."), false, false, EBSOnlineEnd::Full },
				{ ENetworkFailure::PendingConnectionFailure, TEXT("BSJoin:realm_full"), false, false, EBSOnlineEnd::Full },
				{ ENetworkFailure::PendingConnectionFailure, TEXT("BSJoin:ticket_old"), false, false, EBSOnlineEnd::NotLetIn },
				{ ENetworkFailure::PendingConnectionFailure, TEXT("the server runs an incompatible version of the game"), false, false, EBSOnlineEnd::OtherVersion },
				{ ENetworkFailure::PendingConnectionFailure, TEXT("Failure"), false, false, EBSOnlineEnd::NotLetIn },
				{ ENetworkFailure::OutdatedClient, TEXT(""), false, false, EBSOnlineEnd::OtherVersion },
				{ ENetworkFailure::OutdatedServer, TEXT(""), false, false, EBSOnlineEnd::OtherVersion },
				{ ENetworkFailure::NetGuidMismatch, TEXT(""), true, true, EBSOnlineEnd::OtherVersion },
				{ ENetworkFailure::NetChecksumMismatch, TEXT(""), true, false, EBSOnlineEnd::OtherVersion },
			};
			for (const FRow& Row : Rows)
			{
				const EBSOnlineEnd Is = UBSOnlineEndSubsystem::ReasonOf(Row.Type, Row.Words, Row.bReached, Row.bPlayed);
				const FString Case = FString::Printf(TEXT("BSOnlineEndMeanings %s '%s'%s%s"), ENetworkFailure::ToString(Row.Type), Row.Words, Row.bReached ? TEXT(", in its world") : TEXT(""), Row.bPlayed ? TEXT(", with his hero") : TEXT(""));
				if (Is == Row.Means)
				{
					UE_LOG(LogBrokenSky, Display, TEXT("%s: yes, %s"), *Case, UBSOnlineEndSubsystem::IdOf(Is));
				}
				else
				{
					UE_LOG(LogBrokenSky, Error, TEXT("%s: NO, it is %s and should be %s"), *Case, UBSOnlineEndSubsystem::IdOf(Is), UBSOnlineEndSubsystem::IdOf(Row.Means));
				}
			}
		}));

	/** The slot's file as it is on the disk, in one word; "no file" when there is none. */
	FString SlotFileNow(const UWorld* World)
	{
		const UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(World);
		const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("SaveGames"), (Save ? Save->GetSlot() : FString()) + TEXT(".sav"));
		return IFileManager::Get().FileExists(*Path) ? LexToString(FMD5Hash::HashFile(*Path)) : FString(TEXT("no file"));
	}

	FAutoConsoleCommandWithWorldAndArgs GBSOnlineEndSlot(TEXT("BSOnlineEndSlot"),
		TEXT("BSOnlineEndSlot same|changed: an error line unless the single-player save's file is (changed: is no longer) the one the runner gave the game (-BSOnlineEndFile=<its MD5 before the game began>)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const FString Now = SlotFileNow(World);
			FString Was;
			FParse::Value(FCommandLine::Get(), TEXT("BSOnlineEndFile="), Was);
			const FString Want = Args.Num() > 0 ? Args[0] : FString(TEXT("same"));
			const FString Is = Now.Equals(Was, ESearchCase::IgnoreCase) ? TEXT("same") : TEXT("changed");
			if (!Was.IsEmpty() && Is == Want)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSOnlineEndSlot %s: yes, %s"), *Want, *Now);
			}
			else
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSOnlineEndSlot %s: NO, it was %s and is %s"), *Want, *Was, *Now);
			}
		}));

	FAutoConsoleCommandWithWorldAndArgs GBSOnlineEndWait(TEXT("BSOnlineEndWait"),
		TEXT("BSOnlineEndWait window: the script waits until the message is up. BSOnlineEndWait <name>: until the runner makes the file Saved/Online/<name> (Tools/Online/online_end.ps1)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			IBSPlayerKeys* Controller = World ? Cast<IBSPlayerKeys>(World->GetFirstPlayerController()) : nullptr;
			const FString File = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Online"), Args.Num() > 0 ? Args[0] : FString());
			if (Controller && Args.Num() > 0 && Args[0] == TEXT("window"))
			{
				const TWeakObjectPtr<UBSOnlineEndSubsystem> End = UBSOnlineEndSubsystem::Get(World);
				Controller->HoldTestUntil([End]() { return End.IsValid() && End->IsShown(); }, 0.2f, 180.f, TEXT("the message"));
			}
			else if (Controller && Args.Num() > 0)
			{
				Controller->HoldTestUntil([File]() { return IFileManager::Get().FileExists(*File); }, 0.2f, 600.f, FString::Printf(TEXT("the runner's file %s"), *File));
			}
		}));
}
#endif
