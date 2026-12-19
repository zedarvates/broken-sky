// The player's keys (task controls-001): see BSKeyMap.h.

#include "BSKeyMap.h"
#include "BSKeyWatch.h"
#include "BSKeyCheats.h"
#include "BrokenSky.h"
#include "BSText.h"
#include "DevTools/BSDevSettings.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PlayerMappableKeySettings.h"

// ---------------------------------------------------------------------------------------------- "Press any key"

/**
 * Takes the next key or mouse button while the Controls tab waits for one, before anything else in the game sees it:
 * it is swallowed, so the key that is being set does not also open a window or cast. Its letting go is swallowed too.
 */
namespace
{
	/**
	 * Whether this run reads and writes the player's saved keys and mouse. A test starts at the keys as the game ships
	 * them and saves nothing (as the graphics settings, BSGraphics.cpp), unless -BSUserSettings asks for a person's
	 * game: the two parts of controls_saved use it to see a change kept across a new start.
	 */
	bool bRemember = true;
}

class FBSKeyCapture : public IInputProcessor
{
public:
	explicit FBSKeyCapture(UBSKeyMap* InOwner) : Owner(InOwner) {}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		// A key whose press was taken (Escape that ended the wait, too) is held: its repeats go nowhere either.
		if (Swallowed.Contains(InKeyEvent.GetKey()))
		{
			return true;
		}
		return Take(InKeyEvent.GetKey(), InKeyEvent.IsRepeat());
	}

	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		return Release(InKeyEvent.GetKey());
	}

	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		return Take(MouseEvent.GetEffectingButton(), false);
	}

	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		return Take(MouseEvent.GetEffectingButton(), false);
	}

	virtual bool HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		return Release(MouseEvent.GetEffectingButton());
	}

	virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication& SlateApp, const FPointerEvent& InWheelEvent, const FPointerEvent* InGestureEvent) override
	{
		UBSKeyMap* Map = Owner.Get();
		if (!Map || !Map->IsCapturing() || InGestureEvent)
		{
			return false;
		}
		Map->OfferCapturedKey(InWheelEvent.GetWheelDelta() >= 0.f ? EKeys::MouseScrollUp : EKeys::MouseScrollDown);
		return true;
	}

	virtual const TCHAR* GetDebugName() const override { return TEXT("BSKeyCapture"); }

private:
	bool Take(const FKey& Key, bool bRepeat)
	{
		UBSKeyMap* Map = Owner.Get();
		if (!Map || !Map->IsCapturing() || !Key.IsValid())
		{
			return false;
		}
		if (!bRepeat)
		{
			Map->OfferCapturedKey(Key);
			Swallowed.Add(Key);
		}
		return true;
	}

	bool Release(const FKey& Key)
	{
		return Swallowed.Remove(Key) > 0;
	}

	TWeakObjectPtr<UBSKeyMap> Owner;
	/** Keys whose press was taken: their letting go is taken too. */
	TSet<FKey> Swallowed;
};

// ---------------------------------------------------------------------------------------------- the table

namespace
{
	FBSKeyInfo MakeInfo(EBSKey Key, const TCHAR* Id, const TCHAR* Label, EBSKeyGroup Group, const FKey& First, const FKey& Second = EKeys::Invalid, const TCHAR* Note = TEXT(""))
	{
		FBSKeyInfo Info;
		Info.Key = Key;
		Info.Id = Id;
		Info.Label = Label;
		Info.Group = Group;
		Info.Default[0] = First;
		Info.Default[1] = Second;
		Info.Note = Note;
		return Info;
	}

	const int32 KeyCount = static_cast<int32>(EBSKey::Count);
}

const TArray<FBSKeyInfo>& UBSKeyMap::Infos()
{
	// The keys the game had in code until 5 Dec 2026, each now an action: the player controller's (moving, Space,
	// Num Lock, H), the interface's (the bar, the windows, the chat, the emote wheel), combat's (Tab), the people's (F),
	// the quests' (Y, N) and the mount's Shift. In the Controls tab's order.
	static const TArray<FBSKeyInfo> Table = {
		MakeInfo(EBSKey::MoveForward, TEXT("MoveForward"), BSLOC("Move forward"), EBSKeyGroup::Movement, EKeys::W, EKeys::Up),
		MakeInfo(EBSKey::MoveBack, TEXT("MoveBack"), BSLOC("Move back"), EBSKeyGroup::Movement, EKeys::S, EKeys::Down),
		MakeInfo(EBSKey::TurnLeft, TEXT("TurnLeft"), BSLOC("Turn left"), EBSKeyGroup::Movement, EKeys::A, EKeys::Left,
			BSLOC("Steps to the left instead while the right mouse button is held.")),
		MakeInfo(EBSKey::TurnRight, TEXT("TurnRight"), BSLOC("Turn right"), EBSKeyGroup::Movement, EKeys::D, EKeys::Right,
			BSLOC("Steps to the right instead while the right mouse button is held.")),
		MakeInfo(EBSKey::StrafeLeft, TEXT("StrafeLeft"), BSLOC("Step left"), EBSKeyGroup::Movement, EKeys::Q),
		MakeInfo(EBSKey::StrafeRight, TEXT("StrafeRight"), BSLOC("Step right"), EBSKeyGroup::Movement, EKeys::E),
		MakeInfo(EBSKey::Jump, TEXT("Jump"), BSLOC("Jump"), EBSKeyGroup::Movement, EKeys::SpaceBar, EKeys::Invalid,
			BSLOC("In the air it opens the glider, and folds it again.")),
		MakeInfo(EBSKey::AutoRun, TEXT("AutoRun"), BSLOC("Run on by itself"), EBSKeyGroup::Movement, EKeys::NumLock, EKeys::Invalid,
			BSLOC("Moving forward or back stops it.")),
		MakeInfo(EBSKey::Slot1, TEXT("Slot1"), BSLOC("Action bar 1"), EBSKeyGroup::ActionBar, EKeys::One),
		MakeInfo(EBSKey::Slot2, TEXT("Slot2"), BSLOC("Action bar 2"), EBSKeyGroup::ActionBar, EKeys::Two),
		MakeInfo(EBSKey::Slot3, TEXT("Slot3"), BSLOC("Action bar 3"), EBSKeyGroup::ActionBar, EKeys::Three),
		MakeInfo(EBSKey::Slot4, TEXT("Slot4"), BSLOC("Action bar 4"), EBSKeyGroup::ActionBar, EKeys::Four),
		MakeInfo(EBSKey::Slot5, TEXT("Slot5"), BSLOC("Action bar 5"), EBSKeyGroup::ActionBar, EKeys::Five),
		MakeInfo(EBSKey::Slot6, TEXT("Slot6"), BSLOC("Action bar 6"), EBSKeyGroup::ActionBar, EKeys::Six),
		MakeInfo(EBSKey::Slot7, TEXT("Slot7"), BSLOC("Action bar 7"), EBSKeyGroup::ActionBar, EKeys::Seven),
		MakeInfo(EBSKey::Slot8, TEXT("Slot8"), BSLOC("Action bar 8"), EBSKeyGroup::ActionBar, EKeys::Eight),
		MakeInfo(EBSKey::Slot9, TEXT("Slot9"), BSLOC("Action bar 9"), EBSKeyGroup::ActionBar, EKeys::Nine),
		MakeInfo(EBSKey::Slot10, TEXT("Slot10"), BSLOC("Action bar 10"), EBSKeyGroup::ActionBar, EKeys::Zero),
		MakeInfo(EBSKey::Slot11, TEXT("Slot11"), BSLOC("Action bar 11"), EBSKeyGroup::ActionBar, EKeys::Hyphen),
		MakeInfo(EBSKey::Slot12, TEXT("Slot12"), BSLOC("Action bar 12"), EBSKeyGroup::ActionBar, EKeys::Equals),
		MakeInfo(EBSKey::TargetNext, TEXT("TargetNext"), BSLOC("Next target"), EBSKeyGroup::Targeting, EKeys::Tab, EKeys::Invalid,
			BSLOC("The nearest foe in front of you, then the next. With Shift held, the one before.")),
		MakeInfo(EBSKey::Interact, TEXT("Interact"), BSLOC("Talk, use or pick up"), EBSKeyGroup::Interaction, EKeys::F, EKeys::Invalid,
			BSLOC("What the small plate over the action bar names: a person, a thing, a waystone. It also puts a spyglass down.")),
		MakeInfo(EBSKey::QuestAccept, TEXT("QuestAccept"), BSLOC("Accept a quest"), EBSKeyGroup::Interaction, EKeys::Y, EKeys::Invalid,
			BSLOC("Also hands a finished quest in.")),
		MakeInfo(EBSKey::QuestDecline, TEXT("QuestDecline"), BSLOC("Decline a quest"), EBSKeyGroup::Interaction, EKeys::N),
		MakeInfo(EBSKey::Mount, TEXT("Mount"), BSLOC("Call or send off the mount"), EBSKeyGroup::MountGlider, EKeys::H),
		MakeInfo(EBSKey::Gallop, TEXT("Gallop"), BSLOC("Gallop (hold, riding)"), EBSKeyGroup::MountGlider, EKeys::LeftShift, EKeys::RightShift),
		MakeInfo(EBSKey::Bag, TEXT("Bag"), BSLOC("Bag"), EBSKeyGroup::Windows, EKeys::B, EKeys::I),
		MakeInfo(EBSKey::Map, TEXT("Map"), BSLOC("Map"), EBSKeyGroup::Windows, EKeys::M),
		MakeInfo(EBSKey::Character, TEXT("Character"), BSLOC("Character"), EBSKeyGroup::Windows, EKeys::C),
		MakeInfo(EBSKey::QuestLog, TEXT("QuestLog"), BSLOC("Quest log"), EBSKeyGroup::Windows, EKeys::L, EKeys::J),
		MakeInfo(EBSKey::Skills, TEXT("Skills"), BSLOC("Skills and talents"), EBSKeyGroup::Windows, EKeys::P),
		MakeInfo(EBSKey::Chat, TEXT("Chat"), BSLOC("Open the chat line"), EBSKeyGroup::ChatEmotes, EKeys::Enter, EKeys::Invalid,
			BSLOC("In the chat line, Enter sends what you wrote and Escape closes it.")),
		MakeInfo(EBSKey::ChatCommand, TEXT("ChatCommand"), BSLOC("Open the chat line with /"), EBSKeyGroup::ChatEmotes, EKeys::Slash),
		MakeInfo(EBSKey::EmoteWheel, TEXT("EmoteWheel"), BSLOC("Emote wheel (hold)"), EBSKeyGroup::ChatEmotes, EKeys::X, EKeys::Invalid,
			BSLOC("Let go over an emote to play it.")),
	};
	return Table;
}

const FBSKeyInfo& UBSKeyMap::Info(EBSKey Key)
{
	const TArray<FBSKeyInfo>& Table = Infos();
	const int32 Index = static_cast<int32>(Key);
	static const FBSKeyInfo None;
	return Table.IsValidIndex(Index) ? Table[Index] : None;
}

const TArray<FBSFixedKey>& UBSKeyMap::FixedKeys()
{
	auto Fixed = [](const TCHAR* Label, const TCHAR* KeyWords, EBSKeyGroup Group, const TCHAR* Why, EBSKey Follows = EBSKey::Count, bool bShift = false)
	{
		FBSFixedKey Row;
		Row.Label = Label;
		Row.Keys = KeyWords;
		Row.Group = Group;
		Row.Why = Why;
		Row.Follows = Follows;
		Row.bShiftWith = bShift;
		return Row;
	};
	static const TCHAR* MouseWhy = BSLOC("The mouse's buttons and wheel work the camera and the clicks in the world. They stay as they are.");
	static const TArray<FBSFixedKey> Table = {
		Fixed(BSLOC("Target the one before"), TEXT(""), EBSKeyGroup::Targeting, BSLOC("Shift held with the Next target key. Change that key to change this."), EBSKey::TargetNext, true),
		Fixed(BSLOC("Open or fold the glider"), TEXT(""), EBSKeyGroup::MountGlider, BSLOC("The Jump key, while you fall. Change Jump to change this."), EBSKey::Jump),
		Fixed(BSLOC("Hide the interface"), TEXT("Alt+Z"), EBSKeyGroup::Windows, BSLOC("For a picture of the world. Escape brings the interface back. It stays as it is: the game's keys are single keys, and this is the one with Alt held.")),
		Fixed(BSLOC("Menu, close a window, clear the target"), BSLOC("Escape"), EBSKeyGroup::Windows, BSLOC("Escape always closes a window, stops a cast, clears the target or opens the menu, so there is always a way back. It stays as it is.")),
		Fixed(BSLOC("Turn the camera"), BSLOC("Left mouse button (hold)"), EBSKeyGroup::Mouse, MouseWhy),
		Fixed(BSLOC("Turn the camera and the hero"), BSLOC("Right mouse button (hold)"), EBSKeyGroup::Mouse, MouseWhy),
		Fixed(BSLOC("Run forward"), BSLOC("Both mouse buttons"), EBSKeyGroup::Mouse, MouseWhy),
		Fixed(BSLOC("Choose a target or a person"), BSLOC("Left click"), EBSKeyGroup::Mouse, MouseWhy),
		Fixed(BSLOC("Talk, use or attack"), BSLOC("Right click"), EBSKeyGroup::Mouse, MouseWhy),
		Fixed(BSLOC("Zoom the camera"), BSLOC("Mouse wheel"), EBSKeyGroup::Mouse, MouseWhy),
	};
	return Table;
}

const TCHAR* UBSKeyMap::GroupLabel(EBSKeyGroup Group)
{
	switch (Group)
	{
	case EBSKeyGroup::Movement: return BSLOC("Movement");
	case EBSKeyGroup::ActionBar: return BSLOC("Action bar");
	case EBSKeyGroup::Targeting: return BSLOC("Targeting");
	case EBSKeyGroup::Interaction: return BSLOC("Talking and using");
	case EBSKeyGroup::MountGlider: return BSLOC("Mount and glider");
	case EBSKeyGroup::Windows: return BSLOC("Windows");
	case EBSKeyGroup::ChatEmotes: return BSLOC("Chat and emotes");
	case EBSKeyGroup::Mouse: return BSLOC("Mouse and camera");
	default: return TEXT("");
	}
}

EBSKey UBSKeyMap::FromId(const FString& Id)
{
	for (const FBSKeyInfo& Row : Infos())
	{
		if (Id.Equals(Row.Id, ESearchCase::IgnoreCase))
		{
			return Row.Key;
		}
	}
	return EBSKey::Count;
}

// ---------------------------------------------------------------------------------------------- the subsystem

UBSKeyMap* UBSKeyMap::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UBSKeyMap>() : nullptr;
}

bool UBSKeyMap::ShouldCreateSubsystem(UObject* Outer) const
{
	// A dedicated server has no player's keys: no actions, no mapping context, no settings read (the judge's read,
	// controls-001). Every caller allows for no key map, and a label there names the shipped key.
	return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

void UBSKeyMap::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	check(Infos().Num() == KeyCount);

	// One action for each key, made here rather than as assets: the table above is the one place that names them.
	// Each is player-mappable in Enhanced Input's own sense (its PlayerMappableKeySettings, set through the property
	// because the engine keeps the member protected), so the engine's tools see it as a key a player may change.
	FObjectProperty* SettingsProperty = FindFProperty<FObjectProperty>(UInputAction::StaticClass(), TEXT("PlayerMappableKeySettings"));
	Actions.Reset();
	for (const FBSKeyInfo& Row : Infos())
	{
		UInputAction* Action = NewObject<UInputAction>(this, FName(*FString::Printf(TEXT("IA_BS_%s"), Row.Id)));
		Action->ValueType = EInputActionValueType::Boolean;
		// The keys are left to anything else that listens too (the developers' keys, a test's own): as BindKey did,
		// with bConsumeInput false at every player key.
		Action->bConsumeInput = false;
		UPlayerMappableKeySettings* Settings = NewObject<UPlayerMappableKeySettings>(Action);
		Settings->Name = FName(*FString::Printf(TEXT("BS.%s"), Row.Id));
		Settings->DisplayName = FText::FromString(Row.Label);
		Settings->DisplayCategory = FText::FromString(GroupLabel(Row.Group));
		if (SettingsProperty)
		{
			SettingsProperty->SetObjectPropertyValue_InContainer(Action, Settings);
		}
		Actions.Add(Action);
	}
	if (!SettingsProperty)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("BSKeys: UInputAction has no PlayerMappableKeySettings in this engine; the actions work, unnamed for the engine's tools"));
	}
	Context = NewObject<UInputMappingContext>(this, TEXT("IMC_BS_Player"));
	bRemember = !FApp::IsUnattended() || FParse::Param(FCommandLine::Get(), TEXT("BSUserSettings"));
	if (!bRemember)
	{
		UBSKeyUserSettings* Settings = UBSKeyUserSettings::Get();
		Settings->Keys.Reset();
		Settings->MouseSpeed = 1.f;
		Settings->bInvertMouseY = false;
		UE_LOG(LogBrokenSky, Display, TEXT("BSKeys: a test: the keys as the game ships them, nothing saved (-BSUserSettings uses what is saved)"));
	}
	LoadKeys();
	RebuildContext();

	UBSKeyCheats::RegisterWithCheatManagers();

	if (FSlateApplication::IsInitialized())
	{
		Capture = MakeShared<FBSKeyCapture>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(Capture, 0);
		AppActiveHandle = FSlateApplication::Get().OnApplicationActivationStateChanged().AddUObject(this, &UBSKeyMap::HandleAppActive);
	}
}

void UBSKeyMap::Deinitialize()
{
	if (Capture.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(Capture);
		FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(AppActiveHandle);
	}
	Capture.Reset();
	Applied.Reset();
	Super::Deinitialize();
}

const UInputAction* UBSKeyMap::GetAction(EBSKey Key) const
{
	const int32 Index = static_cast<int32>(Key);
	return Actions.IsValidIndex(Index) ? Actions[Index].Get() : nullptr;
}

FKey UBSKeyMap::KeyOf(EBSKey Key, int32 Place) const
{
	const int32 Index = static_cast<int32>(Key) * 2 + FMath::Clamp(Place, 0, 1);
	return Keys.IsValidIndex(Index) ? Keys[Index] : EKeys::Invalid;
}

FString UBSKeyMap::KeyName(EBSKey Key, bool bShort) const
{
	for (int32 Place = 0; Place < 2; ++Place)
	{
		const FKey Bound = KeyOf(Key, Place);
		if (Bound.IsValid())
		{
			return NameOfKey(Bound, bShort);
		}
	}
	return FString();
}

FString UBSKeyMap::NameOfKey(const FKey& Key, bool bShort)
{
	if (!Key.IsValid())
	{
		return FString();
	}
	// Words go through the painter's lookup (BSLOC marks them); letters, digits and signs are the same in every language.
	struct FName2 { FKey Key; const TCHAR* Long; const TCHAR* Short; };
	static const FName2 Names[] = {
		{ EKeys::SpaceBar, BSLOC("Space"), BSLOC("Space") },
		{ EKeys::Enter, BSLOC("Enter"), BSLOC("Enter") },
		{ EKeys::Tab, BSLOC("Tab"), BSLOC("Tab") },
		{ EKeys::Escape, BSLOC("Escape"), BSLOC("Esc") },
		{ EKeys::BackSpace, BSLOC("Backspace"), BSLOC("Bksp") },
		{ EKeys::CapsLock, BSLOC("Caps Lock"), BSLOC("Caps") },
		{ EKeys::NumLock, BSLOC("Num Lock"), BSLOC("NumLk") },
		{ EKeys::ScrollLock, BSLOC("Scroll Lock"), BSLOC("ScrLk") },
		{ EKeys::Pause, BSLOC("Pause"), BSLOC("Pause") },
		{ EKeys::LeftShift, BSLOC("Left Shift"), BSLOC("Shift") },
		{ EKeys::RightShift, BSLOC("Right Shift"), BSLOC("Shift") },
		{ EKeys::LeftControl, BSLOC("Left Ctrl"), BSLOC("Ctrl") },
		{ EKeys::RightControl, BSLOC("Right Ctrl"), BSLOC("Ctrl") },
		{ EKeys::LeftAlt, BSLOC("Left Alt"), BSLOC("Alt") },
		{ EKeys::RightAlt, BSLOC("Right Alt"), BSLOC("Alt") },
		{ EKeys::Up, BSLOC("Up arrow"), BSLOC("Up") },
		{ EKeys::Down, BSLOC("Down arrow"), BSLOC("Down") },
		{ EKeys::Left, BSLOC("Left arrow"), BSLOC("Left") },
		{ EKeys::Right, BSLOC("Right arrow"), BSLOC("Right") },
		{ EKeys::Insert, BSLOC("Insert"), BSLOC("Ins") },
		{ EKeys::Delete, BSLOC("Delete"), BSLOC("Del") },
		{ EKeys::Home, BSLOC("Home"), BSLOC("Home") },
		{ EKeys::End, BSLOC("End"), BSLOC("End") },
		{ EKeys::PageUp, BSLOC("Page Up"), BSLOC("PgUp") },
		{ EKeys::PageDown, BSLOC("Page Down"), BSLOC("PgDn") },
		{ EKeys::MiddleMouseButton, BSLOC("Middle mouse button"), BSLOC("M3") },
		{ EKeys::ThumbMouseButton, BSLOC("Mouse button 4"), BSLOC("M4") },
		{ EKeys::ThumbMouseButton2, BSLOC("Mouse button 5"), BSLOC("M5") },
		{ EKeys::LeftMouseButton, BSLOC("Left mouse button"), BSLOC("LMB") },
		{ EKeys::RightMouseButton, BSLOC("Right mouse button"), BSLOC("RMB") },
		{ EKeys::MouseScrollUp, BSLOC("Wheel up"), BSLOC("Wheel") },
		{ EKeys::MouseScrollDown, BSLOC("Wheel down"), BSLOC("Wheel") },
	};
	for (const FName2& Name : Names)
	{
		if (Name.Key == Key)
		{
			return bShort ? Name.Short : Name.Long;
		}
	}
	struct FSign { FKey Key; const TCHAR* Sign; };
	static const FSign Signs[] = {
		{ EKeys::Zero, TEXT("0") }, { EKeys::One, TEXT("1") }, { EKeys::Two, TEXT("2") }, { EKeys::Three, TEXT("3") }, { EKeys::Four, TEXT("4") },
		{ EKeys::Five, TEXT("5") }, { EKeys::Six, TEXT("6") }, { EKeys::Seven, TEXT("7") }, { EKeys::Eight, TEXT("8") }, { EKeys::Nine, TEXT("9") },
		{ EKeys::Hyphen, TEXT("-") }, { EKeys::Equals, TEXT("=") }, { EKeys::Slash, TEXT("/") }, { EKeys::Backslash, TEXT("\\") },
		{ EKeys::Comma, TEXT(",") }, { EKeys::Period, TEXT(".") }, { EKeys::Semicolon, TEXT(";") }, { EKeys::Apostrophe, TEXT("'") },
		{ EKeys::LeftBracket, TEXT("[") }, { EKeys::RightBracket, TEXT("]") }, { EKeys::Tilde, TEXT("`") },
		{ EKeys::Multiply, BSLOC("Num *") }, { EKeys::Add, BSLOC("Num +") }, { EKeys::Subtract, BSLOC("Num -") }, { EKeys::Divide, BSLOC("Num /") },
		{ EKeys::Decimal, BSLOC("Num .") },
	};
	for (const FSign& Sign : Signs)
	{
		if (Sign.Key == Key)
		{
			return Sign.Sign;
		}
	}
	const FString Name = Key.GetFName().ToString();
	// Letters and F1 to F12 as they are.
	if (Name.Len() == 1 || (Name.Len() <= 3 && Name[0] == TEXT('F') && FChar::IsDigit(Name[1])))
	{
		return Name;
	}
	// The number pad's digits: "Num 1".
	if (Name.StartsWith(TEXT("NumPad")))
	{
		const FString Digit = Name.RightChop(6);
		const int32 Value = Digit == TEXT("Zero") ? 0 : Digit == TEXT("One") ? 1 : Digit == TEXT("Two") ? 2 : Digit == TEXT("Three") ? 3 : Digit == TEXT("Four") ? 4
			: Digit == TEXT("Five") ? 5 : Digit == TEXT("Six") ? 6 : Digit == TEXT("Seven") ? 7 : Digit == TEXT("Eight") ? 8 : Digit == TEXT("Nine") ? 9 : -1;
		if (Value >= 0)
		{
			return BSFMT("Num {Digit}", { TEXT("Digit"), FString::FromInt(Value) });
		}
	}
	// Anything else in the engine's own words.
	return Key.GetDisplayName(false).ToString();
}

FBSArg UBSKeyMap::Arg(const UObject* WorldContext, const TCHAR* Name, EBSKey Key, bool bShort)
{
	const UBSKeyMap* Map = Get(WorldContext);
	FString Words = Map ? Map->KeyName(Key, bShort) : FString();
	if (Words.IsEmpty())
	{
		// No key map (a server, a commandlet): the game's own key; an emptied place: say so.
		Words = Map ? FString(BSLOC("no key")) : NameOfKey(Info(Key).Default[0], bShort);
	}
	return FBSArg(Name, Words);
}

FString UBSKeyMap::FillKeys(const UObject* WorldContext, const FString& Pattern)
{
	FString Line = FBSText::Tr(Pattern);
	if (!Line.Contains(TEXT("{")))
	{
		return Line;
	}
	const UBSKeyMap* Map = Get(WorldContext);
	for (const FBSKeyInfo& Row : Infos())
	{
		const FString Mark = FString::Printf(TEXT("{%s}"), Row.Id);
		if (Line.Contains(Mark))
		{
			FString Words = Map ? Map->KeyName(Row.Key) : NameOfKey(Row.Default[0]);
			Line = Line.Replace(*Mark, *FBSText::Tr(Words.IsEmpty() ? FString(BSLOC("no key")) : Words), ESearchCase::CaseSensitive);
		}
	}
	return Line;
}

bool UBSKeyMap::IsDown(const APlayerController* Controller, EBSKey Key) const
{
	const UInputAction* Action = GetAction(Key);
	const UEnhancedPlayerInput* Input = Controller ? Cast<UEnhancedPlayerInput>(Controller->PlayerInput) : nullptr;
	// Not the action's value alone: when the engine lets all keys go (the chat takes the keyboard, the window is left), it
	// ends the action but leaves its value at "on", and he would walk or turn by himself until the key is pressed again. Its last event says whether it goes on; and one of its keys must be down.
	const FInputActionInstance* Going = Action && Input ? Input->FindActionInstanceData(Action) : nullptr;
	auto Held = [Input](const FKey& Each) { return Input->IsPressed(Each) && !Input->IsKeyIgnored(Each); };
	return Going && Going->GetValue().Get<bool>() && (FBSKeyWatch::IsOldWay()
		|| (Going->GetTriggerEvent() == ETriggerEvent::Triggered && (Held(KeyOf(Key, 0)) || Held(KeyOf(Key, 1)))));
}

bool UBSKeyMap::IsLeftOn(const APlayerController* Controller, EBSKey Key) const
{
	const UInputAction* Action = GetAction(Key);
	const UEnhancedPlayerInput* Input = Controller ? Cast<UEnhancedPlayerInput>(Controller->PlayerInput) : nullptr;
	return Action && Input && Input->GetActionValue(Action).Get<bool>() && !IsDown(Controller, Key);
}

FString UBSKeyMap::KeyForLog(const FKey& Key) const
{
	const FBSKeyInfo* Does = Infos().FindByPredicate([this, &Key](const FBSKeyInfo& Row) { return KeyOf(Row.Key, 0) == Key || KeyOf(Row.Key, 1) == Key; });
	return Does ? FString::Printf(TEXT("%s (%s)"), *Key.ToString(), Does->Id) : Key.ToString();
}

bool UBSKeyMap::IsKeyDown(const APlayerController* Controller, EBSKey Key)
{
	const UBSKeyMap* Map = Get(Controller);
	return Map && Map->IsDown(Controller, Key);
}

UEnhancedInputComponent* UBSKeyMap::AsEnhanced(UInputComponent* Component)
{
	UEnhancedInputComponent* Enhanced = Cast<UEnhancedInputComponent>(Component);
	if (Component && !Enhanced)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSKeys: %s is not an enhanced input component; its player keys are not bound"), *Component->GetName());
	}
	return Enhanced;
}

void UBSKeyMap::ApplyTo(APlayerController* Controller)
{
	ULocalPlayer* Local = Controller ? Controller->GetLocalPlayer() : nullptr;
	UEnhancedInputLocalPlayerSubsystem* Input = Local ? Local->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
	if (!Input || !Context)
	{
		return;
	}
	if (!Input->HasMappingContext(Context))
	{
		Input->AddMappingContext(Context, 0);
	}
	Applied.AddUnique(Controller);
}

void UBSKeyMap::RebuildContext()
{
	if (!Context)
	{
		return;
	}
	Context->UnmapAll();
	for (int32 Index = 0; Index < KeyCount; ++Index)
	{
		for (int32 Place = 0; Place < 2; ++Place)
		{
			const FKey& Bound = Keys[Index * 2 + Place];
			if (Bound.IsValid())
			{
				Context->MapKey(Actions[Index], Bound);
			}
		}
	}
	++Serial;
	// Every player who has the context takes the change with the next frame (a key held now is ignored until let go).
	for (int32 Index = Applied.Num() - 1; Index >= 0; --Index)
	{
		APlayerController* Controller = Applied[Index].Get();
		ULocalPlayer* Local = Controller ? Controller->GetLocalPlayer() : nullptr;
		UEnhancedInputLocalPlayerSubsystem* Input = Local ? Local->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
		if (!Input)
		{
			Applied.RemoveAt(Index);
			continue;
		}
		Input->RequestRebuildControlMappings();
	}
}

// ---------------------------------------------------------------------------------------------- saved keys

void UBSKeyMap::LoadKeys()
{
	Keys.SetNum(KeyCount * 2);
	for (const FBSKeyInfo& Row : Infos())
	{
		const int32 Index = static_cast<int32>(Row.Key);
		Keys[Index * 2] = Row.Default[0];
		Keys[Index * 2 + 1] = Row.Default[1];
	}
	// "Bag=I,None": a line the game cannot read, or a key another action has already (a new build's default taken
	// by a key the player chose), is logged and left as the default.
	int32 Read = 0;
	TBitArray<> Chosen(false, KeyCount * 2);
	for (const FString& Line : UBSKeyUserSettings::Get()->Keys)
	{
		FString Id, Value;
		if (!Line.Split(TEXT("="), &Id, &Value))
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("BSKeys: a saved line the game cannot read: '%s'"), *Line);
			continue;
		}
		const EBSKey Key = FromId(Id.TrimStartAndEnd());
		if (Key == EBSKey::Count)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("BSKeys: a saved key for an action the game no longer has: '%s'"), *Line);
			continue;
		}
		TArray<FString> Parts;
		Value.ParseIntoArray(Parts, TEXT(","), false);
		const int32 Index = static_cast<int32>(Key);
		for (int32 Place = 0; Place < 2; ++Place)
		{
			const FString Name = Parts.IsValidIndex(Place) ? Parts[Place].TrimStartAndEnd() : FString(TEXT("None"));
			const FKey Saved = (Name.IsEmpty() || Name == TEXT("None")) ? EKeys::Invalid : FKey(FName(*Name));
			if (Saved.IsValid() && !ReservedWhy(Saved).IsEmpty())
			{
				// A key the game keeps (a file written by hand, or a key a later build keeps): the default stays.
				UE_LOG(LogBrokenSky, Warning, TEXT("BSKeys: %s was saved for %s, but the game keeps it; the default stays"), *Saved.ToString(), Infos()[Index].Id);
				continue;
			}
			if (Saved.IsValid() || Name == TEXT("None"))
			{
				Keys[Index * 2 + Place] = Saved;
				Chosen[Index * 2 + Place] = true;
			}
		}
		++Read;
	}
	// A key in two places after a new build: the place the player chose keeps it, a default is emptied (two the
	// player chose, or two defaults: the later is emptied).
	for (int32 Index = 0; Index < Keys.Num(); ++Index)
	{
		if (!Keys[Index].IsValid())
		{
			continue;
		}
		for (int32 Other = Index + 1; Other < Keys.Num(); ++Other)
		{
			if (Keys[Other] != Keys[Index])
			{
				continue;
			}
			const int32 Emptied = Chosen[Other] && !Chosen[Index] ? Index : Other;
			UE_LOG(LogBrokenSky, Warning, TEXT("BSKeys: %s was in two places, %s and %s; %s's is emptied"), *Keys[Index].ToString(),
				Infos()[Index / 2].Id, Infos()[Other / 2].Id, Infos()[Emptied / 2].Id);
			Keys[Emptied] = EKeys::Invalid;
			if (Emptied == Index)
			{
				break;
			}
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSKeys: %d actions, %d changed by the player"), KeyCount, Read);
}

void UBSKeyMap::SaveKeys() const
{
	UBSKeyUserSettings* Settings = UBSKeyUserSettings::Get();
	Settings->Keys.Reset();
	for (const FBSKeyInfo& Row : Infos())
	{
		const int32 Index = static_cast<int32>(Row.Key);
		if (Keys[Index * 2] == Row.Default[0] && Keys[Index * 2 + 1] == Row.Default[1])
		{
			continue;
		}
		auto Name = [](const FKey& Bound) { return Bound.IsValid() ? Bound.GetFName().ToString() : FString(TEXT("None")); };
		Settings->Keys.Add(FString::Printf(TEXT("%s=%s,%s"), Row.Id, *Name(Keys[Index * 2]), *Name(Keys[Index * 2 + 1])));
	}
	if (bRemember)
	{
		Settings->SaveConfig();
	}
}

// ---------------------------------------------------------------------------------------------- changing a key

FString UBSKeyMap::ReservedWhy(const FKey& Key)
{
	if (Key == EKeys::Escape)
	{
		return BSLOC("Escape stays as it is: it always closes a window or opens the menu.");
	}
	if (Key == EKeys::LeftMouseButton || Key == EKeys::RightMouseButton)
	{
		return BSLOC("The left and right mouse buttons turn the camera and choose in the world. They stay as they are.");
	}
	if (Key == EKeys::MouseScrollUp || Key == EKeys::MouseScrollDown || Key == EKeys::MouseWheelAxis)
	{
		return BSLOC("The mouse wheel zooms the camera. It stays as it is.");
	}
	if (Key.IsGamepadKey() || Key.IsTouch() || Key.IsAxis1D() || Key.IsAxis2D() || Key.IsAxis3D())
	{
		return BSLOC("The game takes keys and mouse buttons only.");
	}
	const UBSDevSettings* Dev = UBSDevSettings::Get();
	if (Dev && Dev->bEnabled && Key == Dev->OpenKey)
	{
		return BSLOC("This key opens the developers' panel.");
	}
#if !UE_BUILD_SHIPPING
	if (const UInputSettings* Input = GetDefault<UInputSettings>(); Input && Input->ConsoleKeys.Contains(Key))
	{
		return BSLOC("This key opens the console.");
	}
	// The engine's own test keys in a development build (F1 a wireframe, F9 a picture, the semicolon a free camera): a
	// player's game has none of them. Shift's two are left: they act only while the engine's debug columns show.
	if (Key != EKeys::LeftShift && Key != EKeys::RightShift)
	{
		for (const FKeyBind& Bind : GetDefault<UPlayerInput>()->DebugExecBindings)
		{
			if (Bind.Key == Key && !Bind.bDisabled && !Bind.Control && !Bind.Alt && !Bind.Cmd && !Bind.Shift)
			{
				return BSLOC("In a test build the engine uses this key for its own tests.");
			}
		}
	}
#endif
	return FString();
}

EBSKey UBSKeyMap::WhoHas(const FKey& Key, EBSKey IgnoreKey, int32 IgnorePlace) const
{
	if (!Key.IsValid())
	{
		return EBSKey::Count;
	}
	for (int32 Index = 0; Index < Keys.Num(); ++Index)
	{
		if (Keys[Index] == Key && !(static_cast<EBSKey>(Index / 2) == IgnoreKey && (IgnorePlace == INDEX_NONE || Index % 2 == IgnorePlace)))
		{
			return static_cast<EBSKey>(Index / 2);
		}
	}
	return EBSKey::Count;
}

void UBSKeyMap::Say(const FString& Words, bool bRefusal)
{
	Message = Words;
	MessageTime = FPlatformTime::Seconds();
	bMessageRefusal = bRefusal;
	RefusedHolder = EBSKey::Count;
}

EBSKeyChange UBSKeyMap::SetKey(EBSKey Key, int32 Place, const FKey& NewKey, FString& OutWhy)
{
	OutWhy.Reset();
	const int32 Index = static_cast<int32>(Key);
	if (Index < 0 || Index >= KeyCount || !NewKey.IsValid())
	{
		return EBSKeyChange::Cancelled;
	}
	Place = FMath::Clamp(Place, 0, 1);
	const FBSKeyInfo& Mine = Infos()[Index];
	const FString Reserved = ReservedWhy(NewKey);
	if (!Reserved.IsEmpty())
	{
		OutWhy = FBSText::Tr(Reserved);
		Say(OutWhy, true);
		UE_LOG(LogBrokenSky, Display, TEXT("BSKeys: %s refused for %s: kept by the game"), *NewKey.ToString(), Mine.Id);
		return EBSKeyChange::Reserved;
	}
	if (Keys[Index * 2 + Place] == NewKey)
	{
		Say(FString(), false);
		return EBSKeyChange::Same;
	}
	const EBSKey Holder = WhoHas(NewKey, Key);
	if (Holder != EBSKey::Count)
	{
		// Nothing changes; the line names the action that has the key (both looked up here: the line is drawn as it is).
		OutWhy = BSFMT("{Key} is taken by {Action}.", { TEXT("Key"), NameOfKey(NewKey) }, { TEXT("Action"), FString(Info(Holder).Label) });
		Say(OutWhy, true);
		RefusedHolder = Holder;
		RefusedPlace = Keys[static_cast<int32>(Holder) * 2] == NewKey ? 0 : 1;
		UE_LOG(LogBrokenSky, Display, TEXT("BSKeys: %s refused for %s: taken by %s"), *NewKey.ToString(), Mine.Id, Info(Holder).Id);
		return EBSKeyChange::Taken;
	}
	// The action's own other key changes places with this one.
	const int32 Other = Index * 2 + (1 - Place);
	if (Keys[Other] == NewKey)
	{
		Keys[Other] = Keys[Index * 2 + Place];
	}
	// Each place keeps what the player put in it (the labels name the first place that has a key).
	Keys[Index * 2 + Place] = NewKey;
	SaveKeys();
	RebuildContext();
	Say(BSFMT("{Action}: {Key}.", { TEXT("Action"), FString(Mine.Label) }, { TEXT("Key"), NameOfKey(NewKey) }), false);
	UE_LOG(LogBrokenSky, Display, TEXT("BSKeys: %s place %d is %s now"), Mine.Id, Place + 1, *NewKey.ToString());
	return EBSKeyChange::Done;
}

void UBSKeyMap::ClearKey(EBSKey Key, int32 Place)
{
	const int32 Index = static_cast<int32>(Key);
	if (Index < 0 || Index >= KeyCount)
	{
		return;
	}
	Place = FMath::Clamp(Place, 0, 1);
	if (!Keys[Index * 2 + Place].IsValid())
	{
		return;
	}
	Keys[Index * 2 + Place] = EKeys::Invalid;
	SaveKeys();
	RebuildContext();
	const FBSKeyInfo& Mine = Infos()[Index];
	Say(Keys[Index * 2].IsValid() || Keys[Index * 2 + 1].IsValid() ? FString() : BSFMT("{Action} has no key now.", { TEXT("Action"), FString(Mine.Label) }), false);
	UE_LOG(LogBrokenSky, Display, TEXT("BSKeys: %s place %d emptied"), Mine.Id, Place + 1);
}

void UBSKeyMap::ResetAll()
{
	CancelCapture();
	UBSKeyUserSettings::Get()->Keys.Reset();
	if (bRemember)
	{
		UBSKeyUserSettings::Get()->SaveConfig();
	}
	LoadKeys();
	RebuildContext();
	Say(FBSText::Tr(BSLOC("Every key is as the game ships it.")), false);
	UE_LOG(LogBrokenSky, Display, TEXT("BSKeys: every key back to its default"));
}

bool UBSKeyMap::IsAllDefault() const
{
	for (const FBSKeyInfo& Row : Infos())
	{
		const int32 Index = static_cast<int32>(Row.Key);
		if (Keys[Index * 2] != Row.Default[0] || Keys[Index * 2 + 1] != Row.Default[1])
		{
			return false;
		}
	}
	return true;
}

void UBSKeyMap::BeginCapture(EBSKey Key, int32 Place)
{
	if (static_cast<int32>(Key) >= KeyCount)
	{
		return;
	}
	CaptureKey = Key;
	CapturePlace = FMath::Clamp(Place, 0, 1);
	Say(FString(), false);
	UE_LOG(LogBrokenSky, Display, TEXT("BSKeys: waiting for a key for %s place %d"), Info(Key).Id, CapturePlace + 1);
}

void UBSKeyMap::HandleAppActive(bool bActive)
{
	// The game's window loses the keyboard (Alt+Tab, another program in front): the wait for a key ends, so that the
	// keys that took it away are not taken (the judge's read, controls-001).
	if (!bActive && IsCapturing())
	{
		CancelCapture();
		Say(FBSText::Tr(BSLOC("Nothing changed.")), false);
	}
}

void UBSKeyMap::CancelCapture()
{
	if (IsCapturing())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSKeys: no key taken for %s (cancelled)"), Info(CaptureKey).Id);
	}
	CaptureKey = EBSKey::Count;
}

bool UBSKeyMap::OfferCapturedKey(const FKey& Key)
{
	if (!IsCapturing())
	{
		return false;
	}
	const EBSKey For = CaptureKey;
	const int32 Place = CapturePlace;
	CaptureKey = EBSKey::Count;
	if (Key == EKeys::Escape)
	{
		Say(FBSText::Tr(BSLOC("Nothing changed.")), false);
		UE_LOG(LogBrokenSky, Display, TEXT("BSKeys: Escape: no key taken for %s"), Info(For).Id);
		return true;
	}
	FString Why;
	SetKey(For, Place, Key, Why);
	return true;
}

// ---------------------------------------------------------------------------------------------- the mouse

float UBSKeyMap::GetMouseSpeed()
{
	return FMath::Clamp(UBSKeyUserSettings::Get()->MouseSpeed, 0.25f, 2.f);
}

void UBSKeyMap::SetMouseSpeed(float Speed)
{
	UBSKeyUserSettings* Settings = UBSKeyUserSettings::Get();
	Settings->MouseSpeed = FMath::Clamp(Speed, 0.25f, 2.f);
	if (bRemember)
	{
		Settings->SaveConfig();
	}
}

bool UBSKeyMap::IsMouseYInverted()
{
	return UBSKeyUserSettings::Get()->bInvertMouseY;
}

void UBSKeyMap::SetMouseYInverted(bool bInverted)
{
	UBSKeyUserSettings* Settings = UBSKeyUserSettings::Get();
	Settings->bInvertMouseY = bInverted;
	if (bRemember)
	{
		Settings->SaveConfig();
	}
}

void UBSKeyMap::LogKeys(const TCHAR* Why) const
{
	// The log stays English: ids and the keys' own names.
	UE_LOG(LogBrokenSky, Display, TEXT("BSKeysList %s: %d actions"), Why, KeyCount);
	for (const FBSKeyInfo& Row : Infos())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSKeysList | %s | %s | %s | %s"), Row.Id, Row.Label, *KeyOf(Row.Key, 0).ToString(), *KeyOf(Row.Key, 1).ToString());
	}
}

FString UBSKeyMap::WriteTextList(const FString& FileName) const
{
	// What the Controls tab shows, in the language the game is in, as text: the check of a language's words reads this
	// list, never a picture. A line the language has no words for is marked "(English)".
	TArray<FString> Lines;
	const FString Language = FBSText::GetLanguage();
	Lines.Add(FString::Printf(TEXT("# The Controls tab's words in the language %s"), *Language));
	auto Put = [&Lines, &Language](const TCHAR* Kind, const FString& English)
	{
		if (English.IsEmpty())
		{
			return;
		}
		const FString Shown = FBSText::Tr(English);
		const bool bSame = Shown == English && !Language.StartsWith(TEXT("en"));
		Lines.Add(FString::Printf(TEXT("%s\t%s\t%s%s"), Kind, *English, *Shown, bSame ? TEXT("\t(English)") : TEXT("")));
	};
	for (int32 Group = 0; Group < static_cast<int32>(EBSKeyGroup::Count); ++Group)
	{
		Put(TEXT("heading"), GroupLabel(static_cast<EBSKeyGroup>(Group)));
	}
	for (const FBSKeyInfo& Row : Infos())
	{
		Put(TEXT("action"), Row.Label);
		Put(TEXT("note"), Row.Note);
		Put(TEXT("key"), NameOfKey(KeyOf(Row.Key, 0)));
		Put(TEXT("key"), NameOfKey(KeyOf(Row.Key, 0), true));
		Put(TEXT("key"), NameOfKey(KeyOf(Row.Key, 1)));
	}
	for (const FBSFixedKey& Row : FixedKeys())
	{
		Put(TEXT("fixed"), Row.Label);
		Put(TEXT("fixed key"), Row.Keys);
		Put(TEXT("why"), Row.Why);
	}
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Loc"), FileName));
	FFileHelper::SaveStringArrayToFile(Lines, *Path, FFileHelper::EEncodingOptions::ForceUTF8);
	return Path;
}
