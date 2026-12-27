#include "BSUICheats.h"
#include "BSBodyStance.h"
#include "BSServiceCheats.h"
#include "BSUITipCheats.h"
#include "BSChatSubsystem.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSCombatSettings.h"
#include "BSEffectsSubsystem.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSHeroCharacter.h"
#include "BSNpcCharacter.h"
#include "BSNpcSubsystem.h"
#include "BSNpcTypes.h"
#include "BSPrice.h"
#include "BSQuitWindow.h"
#include "BSUIPaint.h"
#include "BSSaveSubsystem.h"
#include "BSUISettings.h"
#include "BSUIStyle.h"
#include "BSUISubsystem.h"
#include "BrokenSky.h"
#include "Components/CapsuleComponent.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "UObject/UObjectIterator.h"
#include "InputCoreTypes.h"
#include "SBSHud.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"

namespace
{
	/** The word the checks use for a service's mark (BSUIServices.cpp; task items-001): a trader is the older logs' vendor. */
	const TCHAR* ServiceMarkWord(FName Service)
	{
		static const FName Trader(TEXT("trader"));
		static const FName Trainer(TEXT("trainer"));
		static const FName Guild(TEXT("guild"));
		return Service == Trader ? TEXT("vendor") : Service == Trainer ? TEXT("trainer") : Service == Guild ? TEXT("guild") : TEXT("service");
	}

	/** A point of a part (or of the whole picture, for "screen") as a point of the desktop. */
	bool PartPointOf(UBSUISubsystem* Subsystem, FName Part, float ShareX, float ShareY, FVector2f& OutAbsolute)
	{
		static const FName Screen(TEXT("screen"));
		if (!Subsystem || !Subsystem->GetRoot().IsValid())
		{
			return false;
		}
		static const FName Map(TEXT("map"));
		static const FName Pause(TEXT("pause"));
		static const FName SettingsWindow(TEXT("settings"));
		FBox2f Rect(FVector2f::ZeroVector, Subsystem->GetModel().ViewportSize);
		static const FName Quit(TEXT("quit"));
		if (Part == Quit)
		{
			// The question before leaving: in the middle too, its size its own (BSQuitWindow.h).
			const FVector2f Size = BSQuitWindow::Size * Subsystem->GetModel().Scale;
			const FVector2f Min = (Subsystem->GetModel().ViewportSize - Size) * 0.5f;
			Rect = FBox2f(Min, Min + Size);
		}
		else if (Part == Map || Part == Pause || Part == SettingsWindow)
		{
			// A window in the middle of the picture (the map, the menu, the settings): the sheet's size.
			const FName Group = Part == Map ? FName(TEXT("win.map")) : (Part == Pause ? FName(TEXT("win.pause")) : FName(TEXT("win.settings")));
			const FVector2f Size = Subsystem->GetStyle().Group(Group).Size * Subsystem->GetModel().Scale;
			const FVector2f Min = (Subsystem->GetModel().ViewportSize - Size) * 0.5f;
			Rect = FBox2f(Min, Min + Size);
		}
		else if (Part.ToString().Contains(TEXT(".")))
		{
			// The login column follows the actual crest. Its old sheet anchor no longer points at the button.
			if (Part == FName(TEXT("title.login")))
			{
				const float Factor = FMath::Max(Subsystem->GetModel().Scale, 0.01f);
				const FBox2f Button = SBSTitleLayer::LoginTarget(*Subsystem, Subsystem->GetModel().ViewportSize / Factor);
				Rect = FBox2f(Button.Min * Factor, Button.Max * Factor);
			}
			else
			{
				// A group of the sheet by its own name (create.panel, select.enter): where its anchor puts it.
				const FBSUIGroup& Group = Subsystem->GetStyle().Group(Part);
				const float Scale = FMath::Max(Subsystem->GetModel().Scale, 0.01f);
				const FVector2f Design = Subsystem->GetModel().ViewportSize / Scale;
				FVector2f Min = Group.Anchor * Design + Group.Offset - Group.Anchor * Group.Size;
				// Back on the New Hero page stands at the bottom right, the group mirrored (SBSHudTitle.cpp, CreateBackRect).
				static const FName SelectBack(TEXT("select.back"));
				if (Part == SelectBack && Subsystem->GetModel().bTitle && Subsystem->GetModel().TitlePage == 1)
				{
					Min.X = Design.X - Min.X - Group.Size.X;
				}
				Rect = FBox2f(Min * Scale, (Min + Group.Size) * Scale);
			}
		}
		else if (Part != Screen)
		{
			TArray<SBSHudRoot::FPartRect> Rects;
			Subsystem->GetRoot()->GetPartRects(Rects);
			const SBSHudRoot::FPartRect* Found = Rects.FindByPredicate([Part](const SBSHudRoot::FPartRect& Each) { return Each.Part == Part; });
			if (!Found)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("BSUI: no part '%s'"), *Part.ToString());
				return false;
			}
			Rect = Found->Sheet;
			// Existing scenarios address the sheet's eight slots, including unused slots on the left.
			if (Found->MenuPitch > 0.f)
			{
				const FBSUIGroup& Menu = Subsystem->GetStyle().Group(Found->Group);
				const float FromLast = ((1.f - ShareX) * Menu.Size.X - Menu.Part(TEXT("button")).GetSize().X * 0.5f)
					/ FMath::Max(Menu.RepeatPitch.X, 1.f);
				ShareX = 1.f - (Rect.GetSize().Y * 0.5f + FromLast * Found->MenuPitch) / Rect.GetSize().X;
			}
			// The quest window of a person is drawn as large as its words need, inside the room its group gives it: a
			// share is of the window as drawn (Accept at 0.264 0.926 whatever its height).
			static const FName Quest(TEXT("quest"));
			const FVector2f Drawn = Subsystem->GetModel().QuestWindowSize;
			if (Part == Quest && Drawn.X > 0.f && Drawn.Y > 0.f)
			{
				Rect = FBox2f(Rect.Min, Rect.Min + Drawn * FMath::Max(Subsystem->GetModel().Scale, 0.01f));
			}
		}
		OutAbsolute = Subsystem->GetRoot()->PictureToAbsolute(Rect.Min + Rect.GetSize() * FVector2f(ShareX, ShareY));
		return true;
	}
}

void UBSUICheats::RegisterWithCheatManagers()
{
	// The services' markers have commands of their own (BSServiceCheats.h).
	UBSServiceCheats::RegisterWithCheatManagers();
	UBSUITipCheats::RegisterWithCheatManagers();
	static bool bRegistered = false;
	if (bRegistered)
	{
		return;
	}
	bRegistered = true;
	auto Add = [](UCheatManager* Manager)
	{
		if (Manager && !Manager->FindCheatManagerExtension(UBSUICheats::StaticClass()))
		{
			Manager->AddCheatManagerExtension(NewObject<UBSUICheats>(Manager));
		}
	};
	UCheatManager::RegisterForOnCheatManagerCreated(FOnCheatManagerCreated::FDelegate::CreateLambda(Add));
	// The HUD comes up after the player's controller made its cheat manager: add to the ones that exist already.
	for (TObjectIterator<UCheatManager> It; It; ++It)
	{
		if (!It->HasAnyFlags(RF_ClassDefaultObject))
		{
			Add(*It);
		}
	}
}

UBSUISubsystem* UBSUICheats::GetSubsystem() const
{
	UBSUISubsystem* Subsystem = UBSUISubsystem::Get(this);
	if (Subsystem && !Subsystem->HasHud())
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("BSUI: there is no HUD on this level yet"));
		return nullptr;
	}
	return Subsystem;
}

void UBSUICheats::BSUIShow(FName Part, int32 On)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		const FName Name = Part.IsNone() ? FName(TEXT("all")) : Part;
		Subsystem->SetPartVisible(Name, On != 0);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIShow: %s %s"), *Name.ToString(), On != 0 ? TEXT("shown") : TEXT("hidden"));
	}
}

void UBSUICheats::BSUIState()
{
	if (UBSUISubsystem* Subsystem = UBSUISubsystem::Get(this))
	{
		Subsystem->LogState();
	}
}

void UBSUICheats::BSUIScale(float Scale)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->SetInterfaceScale(Scale);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIScale: the player's interface scale is %.2f"), Subsystem->GetInterfaceScale());
	}
}

void UBSUICheats::BSUIQualityCheck()
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	const UBSItemSubsystem* Rules = Subsystem ? UBSItemSubsystem::Get(Subsystem) : nullptr;
	if (!Subsystem || !Rules)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIQualityCheck: no interface or no item rules"));
		return;
	}
	const FBSUIStyle& Style = Subsystem->GetStyle();
	// The colours of design/items.md, "Tiers": what each quality must look like, written out here and not read from
	// the interface's tokens, so that a changed token is caught too. The edge: common has none, and a quest's thing has
	// none. The name in the tooltip: every quality has its colour.
	const TMap<FName, FString> WantedEdge = {
		{ FName(TEXT("rare")), TEXT("6fa8f0") }, { FName(TEXT("epic")), TEXT("b995e8") }, { FName(TEXT("legendary")), TEXT("f2a55a") } };
	const TMap<FName, FString> WantedName = {
		{ FName(TEXT("common")), TEXT("f5eedc") }, { FName(TEXT("rare")), TEXT("6fa8f0") }, { FName(TEXT("epic")), TEXT("b995e8") },
		{ FName(TEXT("legendary")), TEXT("f2a55a") }, { FName(TEXT("quest")), TEXT("e6c274") } };
	static const FName Trophy(TEXT("trophy"));
	const auto Same = [](const FColor& A, const FColor& B)
	{
		return FMath::Abs(A.R - B.R) <= 1 && FMath::Abs(A.G - B.G) <= 1 && FMath::Abs(A.B - B.B) <= 1;
	};
	const auto Hex6 = [](const FColor& Color)
	{
		return FString::Printf(TEXT("#%02x%02x%02x"), Color.R, Color.G, Color.B);
	};
	int32 Checked = 0;
	int32 Wrong = 0;
	int32 NotInRules = 0;
	TMap<FString, int32> ByLook;
	// Every item of the item rules, in the design's order: one the interface does not know is wrong too (it would be
	// shown with no icon of its own and no quality).
	for (const FName& Id : Rules->GetItemOrder())
	{
		const FBSItemSpec* Spec = Rules->FindItem(Id);
		if (!Spec)
		{
			continue;
		}
		++Checked;
		const FBSUIItem* Item = Subsystem->GetBag().FindItem(Id);
		if (!Item)
		{
			++Wrong;
			UE_LOG(LogBrokenSky, Error, TEXT("BSUIQualityCheck: WRONG %s (%s): the item rules have it and the interface's list does not"), *Id.ToString(), *Spec->Kind.ToString());
			continue;
		}
		// What the item's rules say (the tier's quality, or a quest's thing); a trophy is shown blue (design/items.md).
		const FName Quality = Spec->Kind == Trophy ? FName(TEXT("rare")) : Spec->Quality;

		// The edge on the icon: its colour, and solid (a clear edge is no edge).
		const FString* EdgeHex = WantedEdge.Find(Quality);
		FLinearColor Edge = FLinearColor::Transparent;
		const bool bEdge = BSUIItemQualityColor(Style, Item->QualityToken, Edge);
		const FColor Painted = Edge.ToFColor(true);
		const bool bEdgeRight = EdgeHex ? (bEdge && Edge.A >= 0.99f && Same(Painted, FColor::FromHex(**EdgeHex))) : !bEdge;
		const FString Look = bEdge ? FString::Printf(TEXT("%s%s"), *Hex6(Painted), Edge.A >= 0.99f ? TEXT("") : TEXT(" (not solid)")) : FString(TEXT("no edge"));

		// The name in the tooltip, as the tooltip itself is built for this item.
		const FString* NameHex = WantedName.Find(Quality);
		FBSUITooltip Tip;
		const bool bTip = Subsystem->BuildItemTooltipById(Id, 1, Tip);
		const FColor Named = Style.Color(Tip.TitleColor).ToFColor(true);
		const bool bNameRight = bTip && NameHex && Same(Named, FColor::FromHex(**NameHex));

		ByLook.FindOrAdd(FString::Printf(TEXT("%s: edge %s, name %s"), *Quality.ToString(), *Look, bTip ? *Hex6(Named) : TEXT("no tooltip")))++;
		if (!bEdgeRight || !bNameRight)
		{
			++Wrong;
			UE_LOG(LogBrokenSky, Error, TEXT("BSUIQualityCheck: WRONG %s (%s, quality %s): its edge is %s, it should be %s; its name in the tooltip is %s, it should be %s"),
				*Id.ToString(), *Spec->Kind.ToString(), *Quality.ToString(), *Look, EdgeHex ? **EdgeHex : TEXT("no edge"),
				bTip ? *Hex6(Named) : TEXT("no tooltip"), NameHex ? **NameHex : TEXT("a colour the check does not know"));
		}
	}
	// The other way round: what the interface's list holds and the item rules do not.
	for (const TPair<FName, FBSUIItem>& Pair : Subsystem->GetBag().GetItems())
	{
		NotInRules += Rules->FindItem(Pair.Key) ? 0 : 1;
	}
	ByLook.KeySort(TLess<FString>());
	for (const TPair<FString, int32>& Pair : ByLook)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIQualityCheck:   %s, %d items"), *Pair.Key, Pair.Value);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIQualityCheck: %d items checked, %d wrong, %d the interface knows that the item rules do not"), Checked, Wrong, NotInRules);
}

void UBSUICheats::BSUITarget(const FString& Name)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	if (Name.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		Subsystem->SetTarget(nullptr);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUITarget: no target"));
		return;
	}
	AActor* Unit = Name.Equals(TEXT("self"), ESearchCase::IgnoreCase) ? static_cast<AActor*>(Subsystem->GetHero()) : Subsystem->FindUnitByName(Name);
	FBSUIUnitState State;
	if (Unit && Subsystem->ReadUnit(Unit, State))
	{
		Subsystem->SetTarget(Unit);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUITarget: %s, level %d %s"), *State.Name, State.Level, *State.ClassName);
	}
	else
	{
		// Nothing changes: the target stays what it was.
		UE_LOG(LogBrokenSky, Display, TEXT("BSUITarget: nobody called '%s' has a name plate now; the target is unchanged"), *Name);
	}
}

void UBSUICheats::BSUICast(float Seconds, const FString& Name)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->StartCast(Name, Seconds);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUICast: '%s' for %.1f s"), *Name, Seconds);
	}
}

void UBSUICheats::BSUICastStop(int32 Interrupted)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->EndCast(Interrupted != 0);
	}
}

void UBSUICheats::BSUIHit(int32 Amount, FName Kind, FName Over)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	static const FName Crit(TEXT("crit"));
	static const FName Taken(TEXT("taken"));
	static const FName Heal(TEXT("heal"));
	static const FName Miss(TEXT("miss"));
	static const FName Xp(TEXT("xp"));
	static const FName Player(TEXT("player"));
	AActor* Unit = (Over == Player || !Subsystem->GetTarget()) ? static_cast<AActor*>(Subsystem->GetHero()) : Subsystem->GetTarget();
	if (Kind == Miss)
	{
		Subsystem->AddFloatingText(Unit, TEXT("Miss"), EBSFloatingText::Miss);
		return;
	}
	const EBSFloatingText Type = Kind == Crit ? EBSFloatingText::Crit : Kind == Taken ? EBSFloatingText::Taken : Kind == Heal ? EBSFloatingText::Heal
		: Kind == Xp ? EBSFloatingText::Experience : EBSFloatingText::Dealt;
	Subsystem->AddFloatingNumber(Unit, Amount, Type);
}

void UBSUICheats::BSUIVitals(float Health, float Resource)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->SetDebugVitals(Health, Resource);
	}
}

void UBSUICheats::BSUIBanner(const FString& Text)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		FString Sub, Name;
		if (!Text.Split(TEXT(":"), &Sub, &Name))
		{
			Name = Text;
		}
		Subsystem->ShowBanner(Sub.TrimStartAndEnd(), Name.TrimStartAndEnd());
	}
}

void UBSUICheats::BSUIError(const FString& Text)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->ShowError(Text);
	}
}

void UBSUICheats::BSUISay(const FString& Text)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->SubmitChat(Text);
	}
}

void UBSUICheats::BSUIChatOpen()
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->OpenChatInput();
	}
}

void UBSUICheats::BSUIChatClose()
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->CloseChatInput();
	}
}

namespace
{
	/**
	 * A key pressed or let go by a test. With a window it goes through Slate, as the keyboard's do. A run without one
	 * (-NullRHI) has no window that holds the keyboard, and Slate drops every key there without a word (found on
	 * 14 Dec 2026: no such test had ever pressed a key): it goes to the player's controller, where the window's would come.
	 */
	void SendTestKey(APlayerController* Controller, const FKey& Key, const FKeyEvent& Event, const bool bDown)
	{
		if (FApp::CanEverRender() || !Controller)
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			bDown ? Slate.ProcessKeyDownEvent(Event) : Slate.ProcessKeyUpEvent(Event);
			return;
		}
		Controller->InputKey(FInputKeyEventArgs::CreateSimulated(Key, bDown ? IE_Pressed : IE_Released, bDown ? 1.f : 0.f));
	}
}

void UBSUICheats::BSUIKey(FName Key)
{
	const FKey Pressed(Key);
	if (!Pressed.IsValid() || !FSlateApplication::IsInitialized())
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("BSUIKey: '%s' is not a key"), *Key.ToString());
		return;
	}
	const uint32* KeyCode = nullptr;
	const uint32* CharCode = nullptr;
	FInputKeyManager::Get().GetCodesFromKey(Pressed, KeyCode, CharCode);
	const FKeyEvent Event(Pressed, FModifierKeysState(), 0, false, CharCode ? *CharCode : 0, KeyCode ? *KeyCode : 0);
	SendTestKey(GetPlayerController(), Pressed, Event, true);
	SendTestKey(GetPlayerController(), Pressed, Event, false);
	// The game takes a key on its next input tick: what it did shows in the next BSUIState.
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIKey: %s pressed and let go"), *Key.ToString());
}

void UBSUICheats::BSUIKeyDown(FName Key)
{
	const FKey Pressed(Key);
	if (!Pressed.IsValid() || !FSlateApplication::IsInitialized())
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIKeyDown: '%s' is not a key"), *Key.ToString());
		return;
	}
	const uint32* KeyCode = nullptr;
	const uint32* CharCode = nullptr;
	FInputKeyManager::Get().GetCodesFromKey(Pressed, KeyCode, CharCode);
	SendTestKey(GetPlayerController(), Pressed, FKeyEvent(Pressed, FModifierKeysState(), 0, false, CharCode ? *CharCode : 0, KeyCode ? *KeyCode : 0), true);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIKeyDown: %s pressed and held"), *Key.ToString());
}

void UBSUICheats::BSUIKeyUp(FName Key)
{
	const FKey Pressed(Key);
	if (!Pressed.IsValid() || !FSlateApplication::IsInitialized())
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIKeyUp: '%s' is not a key"), *Key.ToString());
		return;
	}
	const uint32* KeyCode = nullptr;
	const uint32* CharCode = nullptr;
	FInputKeyManager::Get().GetCodesFromKey(Pressed, KeyCode, CharCode);
	SendTestKey(GetPlayerController(), Pressed, FKeyEvent(Pressed, FModifierKeysState(), 0, false, CharCode ? *CharCode : 0, KeyCode ? *KeyCode : 0), false);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIKeyUp: %s let go"), *Key.ToString());
}

void UBSUICheats::BSUIAppActive(int32 bActive)
{
	UBSUISubsystem* UI = UBSUISubsystem::Get(this);
	if (!UI)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIAppActive %d (TEST ONLY): NO, no interface here"), bActive);
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIAppActive %d (TEST ONLY): the game's window %s the keyboard"), bActive, bActive != 0 ? TEXT("gains") : TEXT("loses"));
	UI->HandleAppActive(bActive != 0);
}

void UBSUICheats::BSUIType(const FString& Text)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	for (const TCHAR Character : Text)
	{
		Slate.ProcessKeyCharEvent(FCharacterEvent(Character, FModifierKeysState(), 0, false));
	}
}

void UBSUICheats::BSUIPost(FName Channel, const FString& NameAndText)
{
	UBSChatSubsystem* Chat = UBSChatSubsystem::Get(this);
	const UBSUISubsystem* Subsystem = UBSUISubsystem::Get(this);
	if (!Chat || !Subsystem)
	{
		return;
	}
	FString Name, Text;
	if (!NameAndText.Split(TEXT(":"), &Name, &Text))
	{
		Text = NameAndText;
	}
	static const TMap<FName, EBSChatChannel> Channels = {
		{ TEXT("say"), EBSChatChannel::Say }, { TEXT("zone"), EBSChatChannel::Zone }, { TEXT("guild"), EBSChatChannel::Guild },
		{ TEXT("party"), EBSChatChannel::Party }, { TEXT("whisper"), EBSChatChannel::Whisper }, { TEXT("system"), EBSChatChannel::System },
		{ TEXT("emote"), EBSChatChannel::Emote } };
	const EBSChatChannel* Found = Channels.Find(Channel);
	if (!Found)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("BSUIPost: no channel '%s'"), *Channel.ToString());
		return;
	}
	if (*Found == EBSChatChannel::System)
	{
		Chat->PostSystem(Text.TrimStartAndEnd());
		return;
	}
	FBSHeroIdentity Sender;
	Sender.Name = Name.TrimStartAndEnd();
	// A say and an emote are heard only near: this one is spoken where the player stands.
	const FVector Where = Subsystem->GetModel().HeroLocation;
	Chat->PostFrom(Sender, *Found, Text.TrimStartAndEnd(), &Where);
}

void UBSUICheats::BSUILine(FName ColorToken, const FString& Text)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->AddChatLine(Text, ColorToken.IsNone() ? FName(TEXT("chat.system")) : ColorToken, false);
	}
}

void UBSUICheats::BSUICombatLine(FName ColorToken, const FString& Text)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->AddChatLine(Text, ColorToken.IsNone() ? FName(TEXT("chat.say")) : ColorToken, true);
	}
}

void UBSUICheats::BSUISlot(int32 Slot, FName Icon, float CooldownLeft, float CooldownTotal, int32 Count)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		static const FName None(TEXT("none"));
		FBSUIActionSlot Made;
		Made.Icon = Icon == None ? FName(NAME_None) : Icon;
		Made.CooldownLeft = CooldownLeft;
		Made.CooldownTotal = CooldownTotal;
		Made.Count = Count;
		Subsystem->SetActionSlot(Slot - 1, Made);
	}
}

void UBSUICheats::BSUIExperience(float Share)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->SetExperience(Share);
	}
}

void UBSUICheats::BSUIMinimap(int32 Step)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->ZoomMinimap(Step - Subsystem->GetModel().MinimapStep);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIMinimap: step %d, %.0f cm a pixel"), Subsystem->GetModel().MinimapStep, Subsystem->GetModel().MinimapCmPerPixel);
	}
}

void UBSUICheats::BSUIKit(FName Mode)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		static const FName None(TEXT("none"));
		Subsystem->ReloadStyle(Mode == None);
	}
}

void UBSUICheats::BSUIOwnPlate(int32 On)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->SetShowOwnNameplate(On != 0);
	}
}

void UBSUICheats::BSUIScroll(int32 Rows)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		if (Subsystem->GetRoot().IsValid() && Subsystem->GetRoot()->GetChat().IsValid())
		{
			Subsystem->GetRoot()->GetChat()->Scroll(Rows);
		}
	}
}

void UBSUICheats::BSUITab(FName Tab)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		static const FName Combat(TEXT("combat"));
		static const FName Group(TEXT("group"));
		Subsystem->GetChat().OpenTab(Tab == Combat ? EBSUIChatTab::Combat : Tab == Group ? EBSUIChatTab::Group : EBSUIChatTab::General);
	}
}

void UBSUICheats::BSUIMount()
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->ToggleMount();
	}
}

namespace
{
	/** Press and let go the left mouse button at a point of the desktop, through Slate's own routing. */
	bool ClickThroughSlate(const FVector2f& Absolute)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const FPointerEvent Down(FSlateApplicationBase::CursorPointerIndex, Absolute, Absolute, TSet<FKey>({ EKeys::LeftMouseButton }), EKeys::LeftMouseButton, 0.f, FModifierKeysState());
		const bool bTaken = Slate.ProcessMouseButtonDownEvent(nullptr, Down);
		const FPointerEvent Up(FSlateApplicationBase::CursorPointerIndex, Absolute, Absolute, TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState());
		Slate.ProcessMouseButtonUpEvent(Up);
		return bTaken;
	}
}

void UBSUICheats::BSUIClick(FName Part, float ShareX, float ShareY)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	FVector2f Absolute;
	if (!Subsystem || !PartPointOf(Subsystem, Part, ShareX, ShareY, Absolute))
	{
		return;
	}
	const bool bTaken = ClickThroughSlate(Absolute);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIClick: %s at %.2f, %.2f of it: %s"), *Part.ToString(), ShareX, ShareY, bTaken ? TEXT("taken by a widget") : TEXT("taken by nothing"));
}

namespace
{
	/** Where BSUIPress pressed, for BSUIRelease. */
	FVector2f PressedAt = FVector2f::ZeroVector;
	bool bPressHeld = false;
}

void UBSUICheats::BSUIPress(FName Part, float ShareX, float ShareY)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	FVector2f Absolute;
	if (!Subsystem || !PartPointOf(Subsystem, Part, ShareX, ShareY, Absolute))
	{
		return;
	}
	const FPointerEvent Down(FSlateApplicationBase::CursorPointerIndex, Absolute, Absolute, TSet<FKey>({ EKeys::LeftMouseButton }), EKeys::LeftMouseButton, 0.f, FModifierKeysState());
	const bool bTaken = FSlateApplication::Get().ProcessMouseButtonDownEvent(nullptr, Down);
	PressedAt = Absolute;
	bPressHeld = true;
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIPress: %s at %.2f, %.2f of it, held: %s"), *Part.ToString(), ShareX, ShareY, bTaken ? TEXT("taken by a widget") : TEXT("taken by nothing"));
}

void UBSUICheats::BSUIRelease()
{
	if (!bPressHeld)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIRelease: no press is held (BSUIPress first)"));
		return;
	}
	const FPointerEvent Up(FSlateApplicationBase::CursorPointerIndex, PressedAt, PressedAt, TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState());
	const bool bTaken = FSlateApplication::Get().ProcessMouseButtonUpEvent(Up);
	bPressHeld = false;
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIRelease: let go where it was pressed: %s"), bTaken ? TEXT("taken by a widget") : TEXT("taken by nothing"));
}

void UBSUICheats::BSUIRightClick(FName Part, float ShareX, float ShareY)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	FVector2f Absolute;
	if (!Subsystem || !PartPointOf(Subsystem, Part, ShareX, ShareY, Absolute))
	{
		return;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const FPointerEvent Down(FSlateApplicationBase::CursorPointerIndex, Absolute, Absolute, TSet<FKey>({ EKeys::RightMouseButton }), EKeys::RightMouseButton, 0.f, FModifierKeysState());
	const bool bTaken = Slate.ProcessMouseButtonDownEvent(nullptr, Down);
	const FPointerEvent Up(FSlateApplicationBase::CursorPointerIndex, Absolute, Absolute, TSet<FKey>(), EKeys::RightMouseButton, 0.f, FModifierKeysState());
	Slate.ProcessMouseButtonUpEvent(Up);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIRightClick: %s at %.2f, %.2f of it: %s"), *Part.ToString(), ShareX, ShareY, bTaken ? TEXT("taken by a widget") : TEXT("taken by nothing"));
}

void UBSUICheats::BSUIDragTo(FName FromPart, float FromX, float FromY, FName ToPart, float ToX, float ToY)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	FVector2f From, To;
	if (!Subsystem || !PartPointOf(Subsystem, FromPart, FromX, FromY, From) || !PartPointOf(Subsystem, ToPart, ToX, ToY, To))
	{
		return;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSet<FKey> Held({ EKeys::LeftMouseButton });
	Slate.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(FSlateApplicationBase::CursorPointerIndex, From, From, Held, EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
	Slate.ProcessMouseMoveEvent(FPointerEvent(FSlateApplicationBase::CursorPointerIndex, To, From, Held, EKeys::Invalid, 0.f, FModifierKeysState()));
	Slate.ProcessMouseButtonUpEvent(FPointerEvent(FSlateApplicationBase::CursorPointerIndex, To, To, TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIDragTo: from %s at %.2f, %.2f to %s at %.2f, %.2f"), *FromPart.ToString(), FromX, FromY, *ToPart.ToString(), ToX, ToY);
}

void UBSUICheats::BSUIShop(FName NpcId)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	static const FName None(TEXT("none"));
	if (NpcId.IsNone() || NpcId == None)
	{
		Subsystem->CloseShop(true);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIShop: closed"));
		return;
	}
	const bool bOpen = Subsystem->OpenShop(NpcId);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIShop: %s: %s"), *NpcId.ToString(), bOpen ? (Subsystem->GetModel().bVendorOpen ? TEXT("the vendor's window is open") : TEXT("the trainer's window is open")) : TEXT("no window (he neither sells nor teaches this hero)"));
}

void UBSUICheats::BSUITrainerRule(int32 On)
{
	GetMutableDefault<UBSCombatSettings>()->bTrainerTeaches = On != 0;
	UE_LOG(LogBrokenSky, Display, TEXT("BSUITrainerRule: skills beyond level 1 %s"), On != 0 ? TEXT("wait for the class trainer") : TEXT("come with the level"));
}

void UBSUICheats::BSUIExpect(const FString& What, const FString& Value)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	const FBSUIModel& Model = Subsystem->GetModel();
	const UBSInventoryComponent* Inventory = Subsystem->GetBag().GetSource();
	auto OpenWord = [](bool bOpen) { return FString(bOpen ? TEXT("open") : TEXT("closed")); };
	auto OnWord = [](bool bOn) { return FString(bOn ? TEXT("on") : TEXT("off")); };
	FString Is;
	FString Key = What;
	FString Rest;
	What.Split(TEXT("."), &Key, &Rest);
	if (Key == TEXT("vendor"))
	{
		Is = OpenWord(Model.bVendorOpen && Subsystem->IsPartVisible(TEXT("vendor")));
	}
	else if (Key == TEXT("trainer"))
	{
		Is = OpenWord(Model.bTrainerOpen && Subsystem->IsPartVisible(TEXT("trainer")));
	}
	else if (Key == TEXT("quest"))
	{
		Is = OpenWord(Model.bQuestDialog);
	}
	else if (Key == TEXT("quit"))
	{
		// The question before leaving.
		Is = OpenWord(BSQuitWindow::IsOpen(Subsystem));
	}
	else if (Key == TEXT("menu"))
	{
		// The pause menu as the player sees it: not while the question stands in its place.
		Is = OpenWord(Model.bMenuOpen && !BSQuitWindow::IsOpen(Subsystem));
	}
	else if (Key == TEXT("bag") || Key == TEXT("character") || Key == TEXT("settings"))
	{
		Is = OpenWord(Subsystem->IsWindowOpen(FName(*Key)));
	}
	else if (Key == TEXT("shop"))
	{
		Is = Model.ShopNpc.ToString();
	}
	else if (Key == TEXT("chosen"))
	{
		Is = Model.ShopSelected.ToString();
	}
	else if (Key == TEXT("count"))
	{
		Is = FString::FromInt(Model.ShopCount);
	}
	else if (Key == TEXT("slots"))
	{
		Is = FString::FromInt(Subsystem->GetBag().GetSlotCount());
	}
	else if (Key == TEXT("moved") && Subsystem->GetRoot())
	{
		TArray<SBSHudRoot::FPartRect> Rects;
		Subsystem->GetRoot()->GetPartRects(Rects);
		const FName Name(*Rest);
		for (const auto& Rect : Rects)
		{
			if (Rect.Part == Name && Rect.bVisible && Rect.Widget.Min.Equals(Rect.Sheet.Min, 2.f))
			{
				const FBSUIGroup& Sheet = Subsystem->GetStyle().Group(Rect.Group);
				const FVector2f Home = (Sheet.Anchor * (Model.DesignSize - Sheet.Size) + Sheet.Offset) * Model.Scale;
				Is = Rect.Widget.Min.Equals(Home, 2.f) ? TEXT("no") : TEXT("yes");
				break;
			}
		}
	}
	else if (Key == TEXT("part"))
	{
		// part.bag32 shown: is the widget of that name on the picture?
		Is = Subsystem->IsPartVisible(FName(*Rest)) ? TEXT("shown") : TEXT("hidden");
	}
	else if (Key == TEXT("silver"))
	{
		Is = FString::FromInt(Subsystem->GetBag().GetMoney());
	}
	else if (Key == TEXT("has"))
	{
		// has.it_road_biscuit 3: how many the bag holds.
		Is = FString::FromInt(Subsystem->GetBag().CountOf(FName(*Rest)));
	}
	else if (Key == TEXT("worn") && Inventory)
	{
		// worn.main_hand it_emberwing_blade; "none" for an empty place.
		TArray<FBSWornPiece> Worn;
		Inventory->GetWornPieces(Worn);
		Is = TEXT("no such place");
		for (const FBSWornPiece& Piece : Worn)
		{
			if (UBSUISubsystem::EquipSlotWords(Piece.Slot).ToLower().Replace(TEXT(" "), TEXT("_")) == Rest)
			{
				Is = Piece.ItemId.IsNone() ? FString(TEXT("none")) : Piece.ItemId.ToString();
			}
		}
	}
	else if (Key == TEXT("known"))
	{
		const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
		const UBSCombatComponent* Player = Combat ? Combat->GetPlayerCombat() : nullptr;
		Is = Player && Player->IsSkillKnown(FName(*Rest)) ? TEXT("1") : TEXT("0");
	}
	else if (Key == TEXT("shake"))
	{
		Is = OnWord(UBSEffectsSubsystem::IsCameraShakeOn());
	}
	else if (Key == TEXT("hold"))
	{
		Is = OnWord(UBSEffectsSubsystem::IsHitHoldOn());
	}
	else if (Key == TEXT("prompt"))
	{
		// prompt F:Talk_to_Ossenka, prompt Space:Open_the_glider, prompt none: the key and the words, spaces as underscores.
		Is = !Model.AirPromptText.IsEmpty() ? Model.AirPromptKey + TEXT(":") + Model.AirPromptText : Model.PromptText.IsEmpty() ? FString(TEXT("none")) : Model.PromptKey + TEXT(":") + Model.PromptText;
		Is.ReplaceInline(TEXT(" "), TEXT("_"));
	}
	else if (Key == TEXT("target"))
	{
		// target Yrvane, target none: the name in the target frame (spaces as underscores).
		Is = Model.Target.bValid ? Model.Target.Name : FString(TEXT("none"));
		Is.ReplaceInline(TEXT(" "), TEXT("_"));
	}
	else if (Key == TEXT("choice"))
	{
		// choice ob_guild_ledger, choice none: the thing chosen with a left click.
		Is = Subsystem->GetChosenThing().IsNone() ? FString(TEXT("none")) : Subsystem->GetChosenThing().ToString();
	}
	else if (Key == TEXT("platemark"))
	{
		// platemark.Haathek icon_ui_trainer: the mark over the head of whoever has that name (spaces as underscores); none; noplate if he has no name plate now.
		Is = TEXT("noplate");
		if (const FBSUIPlate* Plate = Subsystem->FindPlateByName(Rest, true))
		{
			Is = Plate->Info.Marker.IsNone() ? FString(TEXT("none")) : Plate->Info.Marker.ToString();
		}
	}
	else if (Key == TEXT("onland"))
	{
		// onland yes: the hero's feet are on the land itself (within 40 cm of the Landscape's surface under him);
		// no: he stands on something over it (a roof, a tree's crown), under it, or the level has no land.
		const ACharacter* Hero = Subsystem->GetHero();
		Is = TEXT("no");
		if (Hero)
		{
			const float HalfHeight = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
			FVector Land = FVector::ZeroVector;
			bool bLand = false;
			bool bOpen = false;
			FString Over;
			if (UBSSaveSubsystem::FindLandAt(Hero->GetWorld(), Hero, FVector2D(Hero->GetActorLocation()), HalfHeight, Hero->GetCapsuleComponent()->GetScaledCapsuleRadius(), Land, bLand, bOpen, &Over) && bLand)
			{
				const double Up = Hero->GetActorLocation().Z - HalfHeight - Land.Z;
				Is = FMath::Abs(Up) <= 40.0 ? TEXT("yes") : TEXT("no");
				UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect onland: his feet are %.2f m over the land at (%.0f, %.0f, %.0f); over the land there: %s; open ground %d"), Up / 100.0,
					Land.X, Land.Y, Land.Z, Over.IsEmpty() ? TEXT("nothing") : *Over, bOpen ? 1 : 0);
			}
			else
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect onland: this level has no land under him"));
			}
		}
	}
	else if (Key == TEXT("cameraclear"))
	{
		// cameraclear yes: nothing of the world stands IN THE PICTURE within 3 m of the play camera (a post, a wall, a
		// trunk beside the lens fills a fifth of the picture): 35 rays across the picture, each 300 cm long. What is
		// near the lens and out of the picture (the arch's beam over the camera) is named and does not count: the first
		// measure, a ball of 120 cm round the lens, said no to a clear picture (22 Nov 2026). no: the log names it.
		Is = TEXT("no");
		const APlayerController* Controller = Subsystem->GetWorld() ? Subsystem->GetWorld()->GetFirstPlayerController() : nullptr;
		if (Controller && Controller->PlayerCameraManager)
		{
			const FVector Lens = Controller->PlayerCameraManager->GetCameraLocation();
			const FRotationMatrix Axes(Controller->PlayerCameraManager->GetCameraRotation());
			const FVector Forward = Axes.GetUnitAxis(EAxis::X);
			const FVector Right = Axes.GetUnitAxis(EAxis::Y);
			const FVector Up = Axes.GetUnitAxis(EAxis::Z);
			int32 SizeX = 16;
			int32 SizeY = 9;
			Controller->GetViewportSize(SizeX, SizeY);
			const float HalfWide = FMath::Tan(FMath::DegreesToRadians(Controller->PlayerCameraManager->GetFOVAngle() * 0.5f));
			const float HalfHigh = SizeX > 0 && SizeY > 0 ? HalfWide * float(SizeY) / float(SizeX) : HalfWide * 0.5625f;
			FCollisionQueryParams Params(TEXT("BSUICameraClear"), true, Controller->GetPawn());
			TArray<FString> InPicture;
			float Nearest = 300.f;
			for (int32 Column = -3; Column <= 3; ++Column)
			{
				for (int32 Row = -2; Row <= 2; ++Row)
				{
					const FVector Along = (Forward + Right * (HalfWide * 0.95f * Column / 3.f) + Up * (HalfHigh * 0.95f * Row / 2.f)).GetSafeNormal();
					FHitResult Hit;
					if (Subsystem->GetWorld()->LineTraceSingleByObjectType(Hit, Lens, Lens + Along * 300.f, FCollisionObjectQueryParams(ECC_WorldStatic), Params))
					{
						const AActor* Actor = Hit.GetActor();
						if (Actor && !Actor->GetClass()->GetName().Contains(TEXT("Landscape")))
						{
							InPicture.AddUnique(Actor->GetActorNameOrLabel());
							Nearest = FMath::Min(Nearest, Hit.Distance);
						}
					}
				}
			}
			TArray<FOverlapResult> Near;
			Subsystem->GetWorld()->OverlapMultiByObjectType(Near, Lens, FQuat::Identity, FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionShape::MakeSphere(120.f), Params);
			TArray<FString> Beside;
			for (const FOverlapResult& Each : Near)
			{
				const AActor* Actor = Each.GetActor();
				if (Actor && !Actor->GetClass()->GetName().Contains(TEXT("Landscape")))
				{
					Beside.AddUnique(Actor->GetActorNameOrLabel());
				}
			}
			Is = InPicture.IsEmpty() ? TEXT("yes") : TEXT("no");
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect cameraclear: the camera at (%.0f, %.0f, %.0f); in the picture within 300 cm of it: %s%s; within 120 cm of it, in the picture or not: %s"),
				Lens.X, Lens.Y, Lens.Z, InPicture.IsEmpty() ? TEXT("nothing") : *FString::Join(InPicture, TEXT(", ")),
				InPicture.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (the nearest %.0f cm off)"), Nearest),
				Beside.IsEmpty() ? TEXT("nothing") : *FString::Join(Beside, TEXT(", ")));
		}
	}
	else if (Key == TEXT("party"))
	{
		// party 2: how many AI players are in the player's party.
		Is = FString::FromInt(Model.Party.Num());
	}
	else if (Key == TEXT("inparty"))
	{
		Is = Model.Party.Num() > 0 ? TEXT("yes") : TEXT("no");
	}
	else if (Key == TEXT("leader"))
	{
		// player, or the name of the member who leads (online, a real player's party), or none.
		Is = Model.bPlayerLeads ? TEXT("player") : TEXT("none");
		for (const FBSUIPartyMember& Member : Model.Party)
		{
			Is = !Model.bPlayerLeads && Member.bLeader ? Member.Unit.Name.Replace(TEXT(" "), TEXT("_")) : Is;
		}
	}
	else if (Key == TEXT("targetinparty"))
	{
		// yes: the target is a member of the party (a click on a frame made it so).
		Is = TEXT("no");
		for (const FBSUIPartyMember& Member : Model.Party)
		{
			if (Member.Body.IsValid() && Member.Body.Get() == Subsystem->GetTarget())
			{
				Is = TEXT("yes");
			}
		}
	}
	else if (Key == TEXT("helpon"))
	{
		Is = OnWord(Subsystem->IsHelpOn());
	}
	else if (Key == TEXT("promptkey"))
	{
		// promptkey F: the key the prompt names (F, Space, or the player's own: controls-001), whatever its words; none.
		Is = !Model.AirPromptText.IsEmpty() ? Model.AirPromptKey : Model.PromptText.IsEmpty() ? FString(TEXT("none")) : Model.PromptKey;
	}
	else if (Key == TEXT("help"))
	{
		// help glide: the line of first-time help that stands now, by what it is about; none.
		const FName Showing = Subsystem->GetHelpShowing();
		Is = Showing.IsNone() ? FString(TEXT("none")) : Showing.ToString();
	}
	else if (Key == TEXT("seen"))
	{
		Is = Subsystem->WasHelpShown(FName(*Rest)) ? TEXT("1") : TEXT("0");
	}
	else if (Key == TEXT("titlebody"))
	{
		// saved (the hero under Continue stands behind the title), new (the one being made), down (no title).
		Is = Subsystem->GetTitleBodyWords();
	}
	else if (Key == TEXT("titlepage"))
	{
		// title (the title's own page), new (the new hero's page), none (no title up).
		Is = !Model.bTitle ? TEXT("none") : Model.TitlePage == 0 ? TEXT("title") : TEXT("new");
	}
	else if (Key == TEXT("body"))
	{
		// body dark_elf_man_cl_skirmisher: the hero's body as it stands.
		const ACharacter* Hero = Subsystem->GetHero();
		Is = Hero ? FString::Printf(TEXT("%s_%s_%s"), *Cast<IBSHeroPawn>(Hero)->GetIdentity().RaceId.ToString(), Cast<IBSHeroPawn>(Hero)->GetIdentity().bFemale ? TEXT("woman") : TEXT("man"), *Cast<IBSHeroPawn>(Hero)->GetIdentity().ClassId.ToString()) : FString(TEXT("no hero"));
	}
	else if (Key == TEXT("mark"))
	{
		// mark.Ossenka vendor: the kind of mark the maps draw for a name (spaces as underscores): quest, goal, vendor, trainer, guild; none.
		Is = TEXT("none");
		for (const FBSUIMapMark& Mark : Model.Marks)
		{
			if (Mark.Name.Replace(TEXT(" "), TEXT("_")) == Rest)
			{
				// (A service's mark says which: trainer, vendor for a trader, guild; BSServiceExpect mini.<Name> names the piece.)
				Is = Mark.Kind == 2 ? ServiceMarkWord(Mark.Service) : Mark.Kind == 1 ? TEXT("goal") : TEXT("quest");
				break;
			}
		}
	}
	else if (Key == TEXT("glider"))
	{
		Is = Model.GliderSlot.bLocked ? TEXT("locked") : TEXT("open");
	}
	else if (Key == TEXT("guild"))
	{
		// guild open|closed: the ledger's window.
		Is = Model.bGuildOpen ? TEXT("open") : TEXT("closed");
	}
	else if (Key == TEXT("guildrows"))
	{
		Is = FString::FromInt(Model.GuildRows.Num());
	}
	else if (Key == TEXT("guildchosen"))
	{
		// The guild chosen in the ledger, spaces as underscores; none.
		Is = Model.GuildRows.IsValidIndex(Model.GuildSelected) ? Model.GuildRows[Model.GuildSelected].Name.Replace(TEXT(" "), TEXT("_")) : FString(TEXT("none"));
	}
	else if (Key == TEXT("heroguild"))
	{
		// The hero's guild as his identity holds it, spaces as underscores; none.
		const ACharacter* Hero = Subsystem->GetHero();
		Is = (Hero && !Cast<IBSHeroPawn>(Hero)->GetIdentity().Guild.IsEmpty()) ? Cast<IBSHeroPawn>(Hero)->GetIdentity().Guild.Replace(TEXT(" "), TEXT("_")) : FString(TEXT("none"));
	}
	else if (Key == TEXT("sheetname"))
	{
		// The name the character window heads its sheet with (the title with it), spaces as underscores.
		FBSUICharacterSheet Sheet;
		Subsystem->BuildCharacterSheet(Sheet);
		Is = Sheet.Name.Replace(TEXT(" "), TEXT("_"));
	}
	else if (Key == TEXT("sheetworn"))
	{
		// The worn places the character window lists, in its order, by the save's words with commas between
		// (armour-swap-light-001: every place something is worn in, and none that nothing is).
		FBSUICharacterSheet Sheet;
		Subsystem->BuildCharacterSheet(Sheet);
		TArray<FString> Places;
		for (const FBSUIGearRow& Row : Sheet.Gear)
		{
			Places.Add(UBSInventoryComponent::SlotWord(Row.WornSlot));
		}
		Is = Places.Num() > 0 ? FString::Join(Places, TEXT(",")) : FString(TEXT("none"));
	}
	else if (Key == TEXT("ownplate"))
	{
		// The name on the player's own name plate (BSUIOwnPlate 1 shows it), spaces as underscores; none if it is not shown.
		Is = TEXT("none");
		for (const FBSUIPlate& Plate : Model.Plates)
		{
			if (Plate.Info.Relation == EBSUnitRelation::Player)
			{
				Is = Plate.Info.Name.Replace(TEXT(" "), TEXT("_"));
			}
		}
	}
	else if (Key == TEXT("guildname"))
	{
		Is = Model.GuildName.IsEmpty() ? FString(TEXT("none")) : Model.GuildName.Replace(TEXT(" "), TEXT("_"));
	}
	else if (Key == TEXT("guilderror"))
	{
		// yes: the ledger shows a red line; no.
		Is = Model.GuildError.IsEmpty() ? TEXT("no") : TEXT("yes");
	}
	else if (Key == TEXT("guildfocus"))
	{
		Is = Model.bGuildNameFocus ? TEXT("yes") : TEXT("no");
	}
	else if (Key == TEXT("floatsapart"))
	{
		// floatsapart yes: numbers over the hero and numbers over another unit were drawn in one frame, and never one on
		// the other since the game began; no (the count is in the log); unseen when the two were never drawn together.
		int32 Pairs = 0;
		bool bBoth = false;
		Subsystem->GetFloatCheck(Pairs, bBoth);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect floatsapart: numbers over the hero lay on numbers over another unit %d times (a pair counts once a frame); both were drawn in one frame: %s"),
			Pairs, bBoth ? TEXT("yes") : TEXT("no"));
		Is = !bBoth ? TEXT("unseen") : Pairs == 0 ? TEXT("yes") : TEXT("no");
	}
	else if (Key == TEXT("bannersub"))
	{
		// bannersub the_Skysteps: the small line of the title that shows now (spaces as underscores); none when the
		// title is the large line alone; notitle when no title shows.
		Is = Subsystem->GetBannerShowing().IsEmpty() ? FString(TEXT("notitle")) : Model.BannerSub.IsEmpty() ? FString(TEXT("none")) : Model.BannerSub.Replace(TEXT(" "), TEXT("_"));
	}
	else if (Key == TEXT("bubblesinside"))
	{
		// bubblesinside yes: a bubble was moved inside the picture's edge at least once, and no bubble of a speaker in
		// the picture was drawn across the edge since the game began; no; unseen when none had to be moved.
		int32 Moved = 0, Across = 0;
		Subsystem->GetBubbleCheck(Moved, Across);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect bubblesinside: bubbles moved inside the edge %d times (each frame counts); drawn across the edge all the same: %d"), Moved, Across);
		Is = Across > 0 ? TEXT("no") : Moved > 0 ? TEXT("yes") : TEXT("unseen");
	}
	else if (Key == TEXT("bubblesclear") || Key == TEXT("bubbleside"))
	{
		// bubblesclear yes: a bubble was moved aside from a frame, a toast, a bar or a window at least once since the
		// game began, and none was ever drawn on one; no; unseen when none had to be moved.
		// bubbleside left: where the first bubble of the last frame stands: home (where it always did), left or right
		// of the part it met, under it, over it, out (no room: not drawn), none (no bubble).
		int32 Aside = 0, OnFrames = 0, NoRoom = 0, Side = -1;
		FName Part;
		Subsystem->GetBubbleFrameCheck(Aside, OnFrames, NoRoom, Side, Part);
		static const TCHAR* Sides[] = { TEXT("home"), TEXT("left"), TEXT("right"), TEXT("under"), TEXT("over"), TEXT("out") };
		const FString Where = Side >= 0 && Side <= 5 ? Sides[Side] : TEXT("none");
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect %s: bubbles moved aside from a frame, a toast or a window %d times (each frame counts); drawn on one all the same: %d; left out for want of room: %d; the first bubble now: %s%s"),
			*Key, Aside, OnFrames, NoRoom, *Where, Part.IsNone() ? TEXT("") : *FString::Printf(TEXT(" (it met '%s')"), *Part.ToString()));
		Is = Key == TEXT("bubbleside") ? Where : OnFrames > 0 ? FString(TEXT("no")) : Aside > 0 ? FString(TEXT("yes")) : FString(TEXT("unseen"));
	}
	else if (Key == TEXT("bannersleft"))
	{
		// bannersleft 1: how many banners of a place the hero had just left were ended as the loading screen came at once.
		Is = FString::FromInt(Subsystem->GetBannersLeftBehind());
	}
	else if (Key == TEXT("drawn"))
	{
		// drawn.title_logo logo_woo_g, drawn.menu_mark mark_woo_g: the kit's piece a picture with stand-ins was last
		// drawn as; none (the name in letters, or no mark); never (not painted since the game began).
		Is = Subsystem->GetDrawn(FName(*Rest)).ToString();
	}
	else if (Key == TEXT("tooltip"))
	{
		// tooltip Road_Biscuit: the title of the tooltip the last frame drew (spaces as underscores); none.
		const FString Showing = Subsystem->GetTooltipShowing();
		Is = Showing.IsEmpty() ? FString(TEXT("none")) : Showing.Replace(TEXT(" "), TEXT("_"));
	}
	else if (Key == TEXT("tooltipfoot"))
	{
		// tooltipfoot clear: the last tooltip drawn lies wholly on the picture with at least TooltipEdgeMargin to each
		// edge (polish-002: a bag's tooltip at the foot stood 8 px off it); tight; none when no tooltip shows.
		const FBox2f Box = Subsystem->GetTooltipDrawnBox();
		const FVector2f Screen = Subsystem->GetTooltipDrawnScreen();
		const float Margin = UBSUISettings::Get()->TooltipEdgeMargin - 0.5f;
		const bool bClear = Box.Min.X >= Margin && Box.Min.Y >= Margin && Screen.X - Box.Max.X >= Margin && Screen.Y - Box.Max.Y >= Margin;
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect tooltipfoot: '%s' drawn at %.0f,%.0f to %.0f,%.0f on a picture of %.0f by %.0f: %.0f px from the foot, %.0f from the right"),
			*Subsystem->GetTooltipShowing(), Box.Min.X, Box.Min.Y, Box.Max.X, Box.Max.Y, Screen.X, Screen.Y, Screen.Y - Box.Max.Y, Screen.X - Box.Max.X);
		Is = Subsystem->GetTooltipShowing().IsEmpty() ? FString(TEXT("none")) : FString(bClear ? TEXT("clear") : TEXT("tight"));
	}
	else if (Key == TEXT("bubbleover"))
	{
		// bubbleover.npc_corran yes: that person has a bubble over his head now; no.
		const UBSNpcSubsystem* People = UBSNpcSubsystem::Get(Subsystem);
		const AActor* Speaker = People ? People->FindNpc(FName(*Rest)) : nullptr;
		const FBSUIBubble* Bubble = Speaker ? Model.Bubbles.FindByPredicate([Speaker](const FBSUIBubble& Each) { return Each.Speaker.Get() == Speaker; }) : nullptr;
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect bubbleover.%s: %s"), *Rest, !Speaker ? TEXT("no such person in the world") : Bubble ? *FString::Printf(TEXT("'%s'"), *Bubble->Text) : TEXT("no bubble"));
		// "nobody" when that person is not in the world, so a wrong name can never pass as "no".
		Is = !Speaker ? TEXT("nobody") : Bubble ? TEXT("yes") : TEXT("no");
	}
	else if (Key == TEXT("stagelooks"))
	{
		// stagelooks 2: how many new looks came onto the stage after waiting for their textures (polish-002).
		Is = FString::FromInt(Subsystem->GetStageNewLooks());
	}
	else if (Key == TEXT("stagestreamed"))
	{
		// stagestreamed 2: of them, how many came in with their textures in (the others when their time was up).
		Is = FString::FromInt(Subsystem->GetStageNewLooksStreamed());
	}
	else if (Key == TEXT("stagewaiting"))
	{
		// stagewaiting yes: a new look's copy waits hidden now, and the old one stays on the stage.
		Is = Subsystem->IsStageLookWaiting() ? TEXT("yes") : TEXT("no");
	}
	else if (Key == TEXT("titlepagechanges"))
	{
		// titlepagechanges 1: how many times the title's page changed since the game began (a click on New hero is one).
		Is = FString::FromInt(Subsystem->GetTitlePageChanges());
	}
	else if (Key == TEXT("titlename"))
	{
		// titlename Sorvel: the name on the new hero's page as it stands (none when empty).
		Is = Model.TitleChoice.Name.IsEmpty() ? FString(TEXT("none")) : Model.TitleChoice.Name.Replace(TEXT(" "), TEXT("_"));
	}
	else if (Key == TEXT("bannersunder"))
	{
		// bannersunder 0: how many titles began while the loading screen showed, its fade-out too (nobody saw them).
		Is = FString::FromInt(Subsystem->GetBannersUnderScreen());
	}
	else if (Key == TEXT("bannerbegun"))
	{
		// bannerbegun.Valley_Gate 1: how many titles with that large line began since the game began.
		Is = FString::FromInt(Subsystem->GetBannerCount(Rest.Replace(TEXT("_"), TEXT(" "))));
	}
	else if (Key == TEXT("banner"))
	{
		// banner The_Lantern_Wood: the title that shows now (spaces as underscores); none.
		const FString Showing = Subsystem->GetBannerShowing();
		Is = Showing.IsEmpty() ? FString(TEXT("none")) : Showing.Replace(TEXT(" "), TEXT("_"));
	}
	else if (Key == TEXT("plate"))
	{
		// plate.Haathek shown: the plate of whoever has that name (spaces as underscores) is drawn; world: the world
		// hides his head; bubble, title: one lies over it; window: an open window lies over it; noroom: a stronger plate
		// has its place; fading: it comes or goes, or stands half shown for as long as it is far off or the picture's
		// side cuts it; none: he has no plate in the picture.
		Is = TEXT("none");
		if (const FBSUIPlate* Plate = Subsystem->FindPlateByName(Rest, true))
		{
			float Alpha = 0.f;
			int32 Why = 5;
			FBox2f Box(ForceInit);
			Subsystem->GetPlateShown(Plate->Actor.Get(), Alpha, Why, Box);
			static const TCHAR* Words[] = { TEXT("shown"), TEXT("bubble"), TEXT("title"), TEXT("noroom"), TEXT("world"), TEXT("none"), TEXT("hero"), TEXT("window") };
			const TCHAR* Reason = Words[FMath::Clamp(Why, 0, 7)];
			const bool bSettled = Why == 0 ? Alpha > 0.5f : Alpha < 0.05f;
			Is = (Why == 5 || bSettled) ? Reason : TEXT("fading");
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect plate: '%s' is %.0f cm away; its plate shows %.0f percent at %.0f,%.0f to %.0f,%.0f; %s"), *Plate->Info.Name, Plate->Distance,
				Alpha * 100.f, Box.Min.X, Box.Min.Y, Box.Max.X, Box.Max.Y, Reason);
		}
	}
	else if (Key == TEXT("plateshidden"))
	{
		// plateshidden 2: so many plates the world hides now; plateshidden.some yes: at least one.
		const int32 Hidden = Subsystem->GetPlateWork().HiddenNow;
		Is = Rest == TEXT("some") ? FString(Hidden > 0 ? TEXT("yes") : TEXT("no")) : FString::FromInt(Hidden);
		FString Names;
		for (const FBSUIPlate& Plate : Model.Plates)
		{
			if (Plate.bHiddenByWorld)
			{
				Names += (Names.IsEmpty() ? TEXT("") : TEXT(", ")) + Plate.Info.Name;
			}
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect plateshidden: %d of %d plates near have their heads hidden by the world: %s"), Hidden, Model.Plates.Num(), Names.IsEmpty() ? TEXT("nobody") : *Names);
	}
	else if (Key == TEXT("platesapart"))
	{
		// platesapart yes: since the count began (BSUIPlates 1) two plates or more were drawn in a frame, no plate was
		// ever off its own place, and none stayed drawn whole although nearly all of it lay under nearer plates (since
		// hud-001 plates may meet: the nearer one is on top and the farther one fades, in the fade's own time); no (the count is in the log);
		// unseen when never two were drawn.
		const FBSUIPlateCheck Check = Subsystem->GetPlateCheck();
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect platesapart: in %d frames (%.1f s) at most %d plates were drawn at once; plates that stayed drawn whole under another: %lld, in %d frames; most plates off their own place: %d"),
			Check.Frames, Model.Now - Check.Since, Check.Most.Drawn, Check.Pairs, Check.FramesWithPairs, Check.Most.Lifted);
		Is = Check.Most.Drawn < 2 ? TEXT("unseen") : Check.Pairs == 0 && Check.Most.Lifted == 0 ? TEXT("yes") : TEXT("no");
	}
	else if (Key == TEXT("platescene"))
	{
		Is = CheckPlateScene(Rest) ? TEXT("yes") : TEXT("no");
	}
	else if (Key == TEXT("chatclear"))
	{
		// chatclear yes: an open window stands over the chat's rows and no row is drawn under it; no; nowindow.
		int32 Held = 0;
		float Clear = 0.f;
		const TSharedPtr<SBSChatWindow> Window = Subsystem->GetRoot().IsValid() ? Subsystem->GetRoot()->GetChat() : nullptr;
		const bool bWindow = Window.IsValid() && Window->GetWindowCheck(Held, Clear);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect chatclear: %s; %d rows drawn, %d held back; the highest row's top is %.0f design pixels under the window's bottom edge"),
			bWindow ? TEXT("an open window stands over the chat's rows") : TEXT("no open window stands over the chat's rows"), Window.IsValid() ? Window->GetRowsDrawn() : 0, Held, Clear);
		Is = !bWindow ? TEXT("nowindow") : Clear >= 0.f ? TEXT("yes") : TEXT("no");
	}
	else if (Key == TEXT("accepted"))
	{
		// accepted party, accepted guild: what the last /accept took; none.
		Is = Subsystem->GetLastAccepted().IsEmpty() ? FString(TEXT("none")) : Subsystem->GetLastAccepted();
	}
	else if (Key == TEXT("acceptleft"))
	{
		// acceptleft one: the last /accept left another invite waiting (and said so); none.
		Is = Subsystem->DidLastAcceptLeaveOne() ? TEXT("one") : TEXT("none");
	}
	else if (Key == TEXT("inviteorder"))
	{
		// inviteorder yes: the rule /accept goes by, asked about every case: the older of two, the one named, the only one.
		struct FCase { bool bParty; double PartyAt; bool bGuild; double GuildAt; const TCHAR* Word; int32 Wanted; const TCHAR* Says; };
		static const FCase Cases[] = {
			{ true, 8.0, true, 7.5, TEXT(""), 2, TEXT("the guild's came first: /accept takes the guild's") },
			{ true, 7.0, true, 7.5, TEXT(""), 1, TEXT("the party's came first: /accept takes the party's") },
			{ true, 8.0, true, 7.5, TEXT("party"), 1, TEXT("the guild's came first: /accept party takes the party's") },
			{ true, 7.0, true, 7.5, TEXT("guild"), 2, TEXT("the party's came first: /accept guild takes the guild's") },
			{ true, 7.0, true, 8.0, TEXT("Gilde"), 0, TEXT("unknown invite target must not accept the older invite") },
			{ true, 8.0, false, 0.0, TEXT(""), 1, TEXT("the party's alone: /accept takes it") },
			{ false, 0.0, true, 7.5, TEXT(""), 2, TEXT("the guild's alone: /accept takes it") },
			{ false, 0.0, true, 7.5, TEXT("party"), 0, TEXT("the guild's alone: /accept party takes nothing") },
			{ true, 8.0, false, 0.0, TEXT("Guild"), 0, TEXT("the party's alone: /accept Guild takes nothing") },
			{ false, 0.0, false, 0.0, TEXT(""), 0, TEXT("none waits: /accept takes nothing") },
		};
		int32 Wrong = 0;
		for (const FCase& Case : Cases)
		{
			const int32 Got = UBSUISubsystem::ChooseInvite(Case.bParty, Case.PartyAt, Case.bGuild, Case.GuildAt, Case.Word);
			Wrong += Got != Case.Wanted ? 1 : 0;
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect inviteorder: %s: %s"), Case.Says, Got == Case.Wanted ? TEXT("so it is") : TEXT("IT IS NOT"));
		}
		Is = Wrong == 0 ? TEXT("yes") : TEXT("no");
	}
	else if (Key == TEXT("levelbanner"))
	{
		// levelbanner waits: a level's banner is held back while a person's window is open; none.
		Is = Subsystem->IsLevelBannerWaiting() ? TEXT("waits") : TEXT("none");
	}
	else if (Key == TEXT("chathas"))
	{
		// chathas.You_have_learned_Iron_Patience. yes: a line of the chat says those words (underscores for spaces), the
		// interface's own lines and the game's; no when none does. The last lines are logged with it.
		const FString Words = Rest.Replace(TEXT("_"), TEXT(" "));
		bool bFound = false;
		FString Last;
		const TArray<FBSUIChatLine>& Lines = Subsystem->GetChat().Lines;
		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			const FBSUIChatLine& Line = Lines[Index];
			const FString Whole = Line.Prefix + Line.Name + Line.Body;
			bFound |= Whole.Contains(Words, ESearchCase::CaseSensitive);
			if (Index >= Lines.Num() - 6)
			{
				Last += FString::Printf(TEXT("%s'%s'"), Last.IsEmpty() ? TEXT("") : TEXT(" | "), *Whole);
			}
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect chathas: the chat's last lines: %s"), *Last);
		Is = bFound ? TEXT("yes") : TEXT("no");
	}
	else if (Key == TEXT("whispername"))
	{
		// whispername.sir_loaf_are_you_there? Sir_Loaf: whom "/w sir loaf are you there?" goes to (underscores for spaces);
		// waits while the name is not whole yet. Nothing is sent.
		FString To;
		FString Words;
		Is = FBSUIChatModel::ReadWhisper(Rest.Replace(TEXT("_"), TEXT(" ")), To, Words) ? To.Replace(TEXT(" "), TEXT("_")) : FString(TEXT("waits"));
	}
	else if (Key == TEXT("chatcount"))
	{
		// chatcount.You_receive:_Drift_Pebble. 1: so many lines of the chat say those words (underscores for spaces).
		// A line said twice shows as 2 (online-h: a quest's reward item online was said by the quest and by the bag).
		// {coin} is the coin a price ends with: chatcount.You_receive_6{coin}. 1.
		const FString Words = Rest.Replace(TEXT("_"), TEXT(" ")).Replace(TEXT("{coin}"), *FString::Chr(FBSPrice::Coin));
		int32 Count = 0;
		for (const FBSUIChatLine& Line : Subsystem->GetChat().Lines)
		{
			Count += (Line.Prefix + Line.Name + Line.Body).Contains(Words, ESearchCase::CaseSensitive) ? 1 : 0;
		}
		Is = FString::FromInt(Count);
	}
	else if (Key == TEXT("errorline"))
	{
		// errorline.A_notice_you_hold 1: the red line of a refusal says those words (underscores for spaces), told once
		// in its run (a second telling within its two seconds says 2); 0: it does not say them (online-h).
		const FString Words = Rest.Replace(TEXT("_"), TEXT(" "));
		const bool bSays = Model.ErrorText.Contains(Words, ESearchCase::CaseSensitive) && Model.Now - Model.ErrorStart < 2.0;
		Is = !bSays ? TEXT("0") : Model.ErrorStart == Model.ErrorFirst ? TEXT("1") : TEXT("2");
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect errorline: the red line says \"%s\", %.1f s ago"), *Model.ErrorText, Model.Now - Model.ErrorStart);
	}
	else if (Key == TEXT("toastrows") || Key == TEXT("toasthas"))
	{
		// toastrows <n>: the toast showing has n rows (a loot toast grows one for each thing received with the first,
		// polish-002), 0 when none shows. toasthas.<words, underscores for spaces> yes|no: one of its rows says them.
		const float Elapsed = static_cast<float>(Model.Now - Model.ToastStart);
		const bool bShows = !Model.ToastTitle.IsEmpty() && Elapsed >= 0.f && Elapsed <= Model.ToastSeconds;
		TArray<FString> Rows;
		if (bShows)
		{
			Rows.Add(Model.ToastLine);
			for (const FBSUIModel::FToastRow& Row : Model.ToastMore)
			{
				Rows.Add(Row.Line);
			}
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect %s: the toast '%s' has %d rows: %s"), *Key, *Model.ToastTitle, Rows.Num(), *FString::Join(Rows, TEXT(" | ")));
		if (Key == TEXT("toastrows"))
		{
			Is = FString::FromInt(Rows.Num());
		}
		else
		{
			const FString Words = Rest.Replace(TEXT("_"), TEXT(" "));
			Is = Rows.ContainsByPredicate([&Words](const FString& Row) { return Row.Contains(Words); }) ? TEXT("yes") : TEXT("no");
		}
	}
	else if (Key == TEXT("toastclear"))
	{
		// toastclear yes: a toast shows and its box lies on no open window's title row or close control;
		// no (with the window's name in the log); notoast when none shows.
		const float Elapsed = static_cast<float>(Model.Now - Model.ToastStart);
		if (Model.ToastTitle.IsEmpty() || Elapsed < 0.f || Elapsed > Model.ToastSeconds)
		{
			Is = TEXT("notoast");
		}
		else
		{
			const FBox2f Toast = Subsystem->GetToastBox();
			TArray<TPair<FName, FBox2f>> Rows;
			Subsystem->GatherWindowTitleRows(Rows);
			FString Covered, Open;
			for (const TPair<FName, FBox2f>& Row : Rows)
			{
				const FBox2f& Box = Row.Value;
				Open += FString::Printf(TEXT("%s%s %.0f,%.0f to %.0f,%.0f"), Open.IsEmpty() ? TEXT("") : TEXT("; "), *Row.Key.ToString(), Box.Min.X, Box.Min.Y, Box.Max.X, Box.Max.Y);
				if (Toast.Min.X < Box.Max.X && Box.Min.X < Toast.Max.X && Toast.Min.Y < Box.Max.Y && Box.Min.Y < Toast.Max.Y)
				{
					Covered += (Covered.IsEmpty() ? TEXT("") : TEXT(", ")) + Row.Key.ToString();
				}
			}
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect toastclear: the toast '%s' is at %.0f,%.0f to %.0f,%.0f (design pixels; %.0f, %.0f off its place); title rows of open windows: %s; it lies on: %s"),
				*Model.ToastTitle, Toast.Min.X, Toast.Min.Y, Toast.Max.X, Toast.Max.Y, Model.ToastShift.X, Model.ToastShift.Y, Open.IsEmpty() ? TEXT("none open") : *Open, Covered.IsEmpty() ? TEXT("none") : *Covered);
			Is = Covered.IsEmpty() ? TEXT("yes") : TEXT("no");
		}
	}
	else if (Key == TEXT("facescamera") || Key == TEXT("between"))
	{
		// facescamera yes: the hero's front is within 25 degrees of the way to the camera (the new hero's page); no.
		// between 0: other bodies between the camera and the hero that are drawn.
		float DegreesOff = 0.f;
		int32 Drawn = 0, Hidden = 0;
		if (!Subsystem->MeasureTitleStage(DegreesOff, Drawn, Hidden))
		{
			Is = TEXT("no hero");
		}
		else
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect %s: the body's front is %.0f degrees off the way to the camera; between them %d drawn, %d not drawn"), *Key, DegreesOff, Drawn, Hidden);
			Is = Key == TEXT("between") ? FString::FromInt(Drawn) : FString(DegreesOff <= 25.f ? TEXT("yes") : TEXT("no"));
		}
	}
	else if (Key == TEXT("mappiece") || Key == TEXT("mappiecegone"))
	{
		// mappiece.marker_quest_available marker_quest_available_map: the piece the minimap and the map draw for a model's
		// piece (UBSUISettings::MapMarkPieces). mappiecegone.<piece> <piece>: the same with its replacement named as a
		// piece the kit does not have, so the model's own is drawn (hero-screen-001, part 2).
		const FName Piece(*Rest);
		if (Key == TEXT("mappiece"))
		{
			Is = BSUIMapPiece(Subsystem->GetStyle(), Piece).ToString();
		}
		else
		{
			TMap<FName, FName> Gone;
			Gone.Add(Piece, FName(TEXT("bs_test_no_such_piece")));
			Is = BSUIMapPieceIn(Subsystem->GetStyle(), Piece, Gone).ToString();
		}
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIExpect: '%s' is nothing this command knows"), *What);
		return;
	}
	if (Is == Value)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect %s %s: yes"), *What, *Value);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIExpect %s %s: NO, it is %s"), *What, *Value, *Is);
	}
}

void UBSUICheats::BSUIPlaceTitle(const FString& Text)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		FString Region, Name;
		if (!Text.Split(TEXT(":"), &Region, &Name))
		{
			Name = Text;
		}
		Subsystem->ShowPlaceBanner(Region.TrimStartAndEnd(), Name.TrimStartAndEnd());
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIPlaceTitle: region '%s', place '%s': the small line is '%s', the large one '%s'"), *Region.TrimStartAndEnd(), *Name.TrimStartAndEnd(),
			*Subsystem->GetModel().BannerSub, *Subsystem->GetModel().BannerName);
	}
}

void UBSUICheats::BSUIBubble(const FString& Text)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		AActor* Speaker = Subsystem->GetTarget() ? Subsystem->GetTarget() : static_cast<AActor*>(Subsystem->GetHero());
		Subsystem->AddTestBubble(Speaker, Text);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIBubble: over %s: '%s'"), Speaker ? *Speaker->GetName() : TEXT("nobody"), *Text);
	}
}

void UBSUICheats::BSUILookAtHero(float Around, float Pitch)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	const ACharacter* Hero = Subsystem ? Subsystem->GetHero() : nullptr;
	APlayerController* Controller = Hero ? Cast<APlayerController>(Hero->GetController()) : nullptr;
	if (!Controller)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUILookAtHero: no hero with a player's controller"));
		return;
	}
	// The camera looks along the control rotation at the hero: 0 is from behind him, 180 from before him.
	Controller->SetControlRotation(FRotator(Pitch, Hero->GetActorRotation().Yaw + Around, 0.f));
	UE_LOG(LogBrokenSky, Display, TEXT("BSUILookAtHero: the camera stands %.0f degrees round the hero (0 behind him, 180 before him), tilted %.0f"), Around, Pitch);
}

void UBSUICheats::BSUIInviteNearest()
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		const bool bJoined = Subsystem->InviteNearestToParty();
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIInviteNearest: %s"), bJoined ? TEXT("the nearest player joins the party") : TEXT("nobody joined"));
	}
}

void UBSUICheats::BSUIHelpForget(int32 On)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		if (On >= 0)
		{
			Subsystem->SetHelpOn(On != 0);
		}
		Subsystem->ForgetHelp();
		// (And what this machine keeps of the heroes of its realms.)
		UBSUIUserSettings* User = UBSUIUserSettings::Get();
		User->HelpReadOnline.Reset();
		User->SaveConfig();
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIHelpForget: every line of first-time help may come once more; help is %s"), Subsystem->IsHelpOn() ? TEXT("on") : TEXT("off"));
	}
}

void UBSUICheats::BSUIClickPlate(const FString& Name)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem || !Subsystem->GetRoot().IsValid() || !Subsystem->GetRoot()->GetWorldLayer().IsValid())
	{
		return;
	}
	const AActor* Unit = Subsystem->FindUnitByName(Name);
	FVector2f Absolute;
	if (!Unit || !Subsystem->GetRoot()->GetWorldLayer()->GetPlateCentre(Unit, Absolute))
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("BSUIClickPlate: no name plate of '%s' is on the picture"), *Name);
		return;
	}
	ClickThroughSlate(Absolute);
	FBSUIUnitState State;
	const bool bTargeted = Subsystem->GetTarget() == Unit && Subsystem->ReadUnit(Unit, State);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIClickPlate: clicked the plate of '%s': %s"), *Name, bTargeted ? *FString::Printf(TEXT("the target is %s"), *State.Name) : TEXT("it did not become the target"));
}

void UBSUICheats::BSUIPlates(int32 Reset)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	const FBSUIPlateCheck Check = Subsystem->GetPlateCheck();
	const UBSUISubsystem::FPlateWork& Work = Subsystem->GetPlateWork();
	const FBSUIModel& Model = Subsystem->GetModel();
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIPlates: over %.1f s, %d frames: %d plates near now; drawn %.1f on average, %d at most; off their own place at most %d; put away under nearer plates at most %d; under a bubble or the title at most %d; hidden by the world at most %d (now %d); drawn whole under another: %lld, in %d frames"),
		Model.Now - Check.Since, Check.Frames, Model.Plates.Num(), Check.Frames > 0 ? static_cast<double>(Check.DrawnSum) / Check.Frames : 0.0, Check.Most.Drawn, Check.Most.Lifted,
		Check.Most.NoRoom, Check.Most.Covered, Work.HiddenMost, Work.HiddenNow, Check.Pairs, Check.FramesWithPairs);
	const double Tick = Work.Ticks > 0 ? Work.TickSeconds / Work.Ticks * 1000.0 : 0.0;
	const double Paint = Check.Paints > 0 ? Check.PaintSeconds / Check.Paints * 1000.0 : 0.0;
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIPlates: the work a frame: %.3f ms looking for heads behind the world (%.1f looks a frame; worst %.3f ms), %.3f ms laying out and drawing plates and bubbles (worst %.3f ms); %.3f ms together"),
		Tick, Work.Ticks > 0 ? static_cast<double>(Work.Looks) / Work.Ticks : 0.0, Work.TickWorst * 1000.0, Paint, Check.PaintWorst * 1000.0, Tick + Paint);
	if (Reset != 0)
	{
		Subsystem->ResetPlateCheck();
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIPlates: the count begins again"));
	}
}

void UBSUICheats::BSUIPlateHeights(float LimitCm)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	const TSharedPtr<SBSWorldLayer> Layer = Subsystem && Subsystem->GetRoot().IsValid() ? Subsystem->GetRoot()->GetWorldLayer() : nullptr;
	const ACharacter* Hero = Subsystem ? Subsystem->GetHero() : nullptr;
	APlayerController* Controller = Hero ? Cast<APlayerController>(Hero->GetController()) : nullptr;
	if (!Layer || !Controller)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIPlateHeights: no hero with a player's controller, or no picture"));
		return;
	}
	const UBSUISettings* Settings = Subsystem->GetSettings();
	const float PixelsToLocal = Layer->GetPixelsToLocal();
	FVector Eye;
	FRotator Look;
	Controller->GetPlayerViewPoint(Eye, Look);
	struct FRow { FString Name; const TCHAR* Kind; double Metres, Point, Edge, X, Y; float Pushed, Alpha; };
	TArray<FRow> Rows;
	int32 NotDrawn = 0, NoBody = 0;
	for (const FBSUIPlate& Plate : Subsystem->GetModel().Plates)
	{
		const AActor* Unit = Plate.Actor.Get();
		float Alpha = 0.f;
		int32 Why = 5;
		FBox2f Drawn(ForceInit), Natural(ForceInit);
		if (!Unit || !Layer->GetPlateShown(Unit, Alpha, Why, Drawn, &Natural) || Alpha <= 0.05f)
		{
			++NotDrawn;
			continue;
		}
		// The top of the body as it stands in its stance, not of this frame's pose: plates follow no animation (icons-001).
		double Top = 0.0;
		double Trunk = 0.0;
		if (!FBSBodyStance::Of(Unit, Top, Trunk))
		{
			++NoBody;      // a thing of a quest: it has no head
			continue;
		}
		Top += Unit->GetActorLocation().Z + (FMath::Abs(Trunk) <= Settings->NameplateStanceBand ? 0.0 : Trunk);
		// How many centimetres of the world one unit of the picture is, where this plate hangs.
		const FVector Point = Plate.Info.WorldLocation;
		FVector2D At, Above;
		if (!Controller->ProjectWorldLocationToScreen(Point, At, false) || !Controller->ProjectWorldLocationToScreen(Point + FVector(0.0, 0.0, 100.0), Above, false)
			|| FMath::Abs(At.Y - Above.Y) * PixelsToLocal < 0.01)
		{
			++NotDrawn;
			continue;
		}
		const double CmPerUnit = 100.0 / (FMath::Abs(At.Y - Above.Y) * PixelsToLocal);
		FRow Row;
		Row.Name = Plate.Info.Name;
		Row.Kind = Unit == Hero ? TEXT("own hero") : Plate.AIPlayerId != INDEX_NONE || Plate.Info.Relation == EBSUnitRelation::Player || Plate.Info.Relation == EBSUnitRelation::Party ? TEXT("hero")
			: Plate.Info.Relation == EBSUnitRelation::Npc ? TEXT("person") : TEXT("creature");
		Row.Metres = FVector::Dist(Eye, Point) / 100.0;
		Row.Pushed = Natural.Min.Y - Drawn.Min.Y;
		Row.Point = Point.Z - Top;
		Row.Edge = Row.Point + (Settings->NameplateLift + Row.Pushed) * CmPerUnit;
		Row.Alpha = Alpha;
		Row.X = Unit->GetActorLocation().X;
		Row.Y = Unit->GetActorLocation().Y;
		Rows.Add(MoveTemp(Row));
	}
	if (Rows.IsEmpty())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIPlateHeights: no plate of a body is drawn (%d not drawn, %d of things without a body)"), NotDrawn, NoBody);
		return;
	}
	Rows.Sort([](const FRow& A, const FRow& B) { return A.Metres < B.Metres; });
	TArray<double> Edges;
	for (const FRow& Row : Rows)
	{
		Edges.Add(Row.Edge);
	}
	Edges.Sort();
	const double Middle = Edges[Edges.Num() / 2];
	int32 Off = 0, PushedUp = 0;
	for (const FRow& Row : Rows)
	{
		const bool bOff = FMath::Abs(Row.Edge - Middle) > LimitCm;
		Off += bOff ? 1 : 0;
		PushedUp += Row.Pushed > 0.5f ? 1 : 0;
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIPlateHeights: %-9s %-28s %5.1f m: hangs %5.1f cm over the head, lower edge %6.1f cm over it, pushed up %5.1f px, shows %3.0f percent (x=%.0f y=%.0f)%s"),
			Row.Kind, *Row.Name, Row.Metres, Row.Point, Row.Edge, Row.Pushed, Row.Alpha * 100.f, Row.X, Row.Y, bOff ? TEXT("   <-- differs") : TEXT(""));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIPlateHeights: %d plates of bodies in the picture (%d more not drawn, %d of things without a body): lower edge %.1f to %.1f cm over the head, middle %.1f; %d differ from the middle by more than %.0f cm; %d are pushed up on the screen"),
		Rows.Num(), NotDrawn, NoBody, Edges[0], Edges.Last(), Middle, Off, LimitCm, PushedUp);
}

void UBSUICheats::BSUIWall(const FString& Name, float Gap, float Width, float Height)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World)
	{
		return;
	}
	static const FName WallTag(TEXT("BSUITestWall"));
	if (Name.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		int32 Gone = 0;
		for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
		{
			if (It->ActorHasTag(WallTag))
			{
				It->Destroy();
				++Gone;
			}
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIWall: %d of the test's walls taken away"), Gone);
		return;
	}
	const FBSUIPlate* Plate = Subsystem->FindPlateByName(Name, true);
	const AActor* Unit = Plate ? Plate->Actor.Get() : nullptr;
	const APlayerController* Controller = Subsystem->GetPlayerController();
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Unit || !Controller || !Controller->PlayerCameraManager || !Cube)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIWall: %s"), !Cube ? TEXT("this build has no cube to make a wall of") : *FString::Printf(TEXT("nobody called '%s' has a name plate now"), *Name));
		return;
	}
	// Between him and the camera, across the line of sight, standing on the ground under his feet.
	FVector Origin, Extent;
	Unit->GetActorBounds(true, Origin, Extent);
	const FVector Feet(Unit->GetActorLocation().X, Unit->GetActorLocation().Y, Origin.Z - Extent.Z);
	FVector Towards = Controller->PlayerCameraManager->GetCameraLocation() - Feet;
	Towards.Z = 0.0;
	Towards = Towards.GetSafeNormal();
	const FVector Centre = Feet + Towards * Gap + FVector(0.0, 0.0, Height * 0.5 - 10.0);
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AStaticMeshActor* Wall = World->SpawnActor<AStaticMeshActor>(Centre, Towards.Rotation(), Spawn);
	if (!Wall)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIWall: the wall could not be made"));
		return;
	}
	Wall->Tags.Add(WallTag);
	Wall->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
	Wall->GetStaticMeshComponent()->SetStaticMesh(Cube);
	Wall->SetActorScale3D(FVector(0.2, Width / 100.0, Height / 100.0));
	Wall->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("BlockAll"));
	Wall->GetStaticMeshComponent()->SetCollisionObjectType(ECC_WorldStatic);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIWall: a wall %.0f cm wide and %.0f high stands %.0f cm before '%s', between him and the camera (at x=%.0f y=%.0f z=%.0f)"),
		Width, Height, Gap, *Name, Centre.X, Centre.Y, Centre.Z);
}

void UBSUICheats::BSUILineUp(const FString& Near, const FString& Far, float Back, float Pitch)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	ACharacter* Hero = Subsystem ? Subsystem->GetHero() : nullptr;
	APlayerController* Controller = Hero ? Cast<APlayerController>(Hero->GetController()) : nullptr;
	const AActor* First = Subsystem ? Subsystem->FindUnitByName(Near) : nullptr;
	const AActor* Second = Subsystem ? Subsystem->FindUnitByName(Far) : nullptr;
	if (!Controller || !First || !Second)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUILineUp: %s"), !Controller ? TEXT("no hero with a player's controller") : *FString::Printf(TEXT("nobody called '%s' has a name plate now"), First ? *Far : *Near));
		return;
	}
	FVector Along = Second->GetActorLocation() - First->GetActorLocation();
	Along.Z = 0.0;
	Along = Along.GetSafeNormal();
	FVector Place = First->GetActorLocation() - Along * Back;
	Place.Z = Hero->GetActorLocation().Z;
	const FRotator Facing(0.f, Along.Rotation().Yaw, 0.f);
	Hero->TeleportTo(Place, Facing, false, true);
	Controller->SetControlRotation(FRotator(Pitch, Facing.Yaw, 0.f));
	UE_LOG(LogBrokenSky, Display, TEXT("BSUILineUp: the hero stands %.0f cm behind '%s' and looks past him at '%s' (%.0f cm further), tilted %.0f"), Back, *Near, *Far,
		FVector::Dist2D(First->GetActorLocation(), Second->GetActorLocation()), Pitch);
}

void UBSUICheats::BSUIPlateScene(FName Scene)
{
	for (const TWeakObjectPtr<ABSNpcCharacter>& Body : PlateSceneBodies)
	{
		if (Body.IsValid())
		{
			Body->Destroy();
		}
	}
	PlateSceneBodies.Reset();
	bWalkerStartedLeft = false;
	if (Scene == TEXT("clear"))
	{
		return;
	}
	UBSUISubsystem* UI = GetSubsystem();
	ACharacter* Hero = UI ? UI->GetHero() : nullptr;
	const APlayerController* Controller = UI ? UI->GetPlayerController() : nullptr;
	const UBSNpcSubsystem* People = Hero ? Hero->GetWorld()->GetSubsystem<UBSNpcSubsystem>() : nullptr;
	const int32 Count = Scene == TEXT("crowd") ? 20 : 2;
	if (!Controller || !People || People->GetData().Npcs.Num() < Count || (Count == 2 && Scene != TEXT("pair") && Scene != TEXT("walk")))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIPlateScene %s: missing hero, townspeople or scene"), *Scene.ToString());
		return;
	}
	const FRotator Facing(0, Controller->GetControlRotation().Yaw, 0);
	const FVector Right = Facing.RotateVector(FVector::RightVector);
	for (int32 I = 0; I < Count; ++I)
	{
		// Five groups of four share screen space across the level floor; the pair stands to the rider's left.
		const float Forward = Count == 20 ? 1350.f + 100.f * (I / 5) : 1350.f + 80.f * I;
		float Side = Count == 20 ? (I % 5 - 2) * 440.f + ((I / 5) % 2) * 45.f : -600.f + 75.f * I;
		if (Scene == TEXT("walk") && I == 1)
		{
			Side = -1150.f;
		}
		const FTransform Where(Facing, Hero->GetActorLocation() + Facing.Vector() * Forward + Right * Side);
		ABSNpcCharacter* Body = Hero->GetWorld()->SpawnActorDeferred<ABSNpcCharacter>(ABSNpcCharacter::StaticClass(), Where, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Body)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSUIPlateScene: could only place %d of %d bodies"), I, Count);
			return;
		}
		const FBSNpcSpec& Person = People->GetData().Npcs[I];
		Body->InitNpc(Person, INDEX_NONE, Person.RaceId, Person.Sex == TEXT("female"));
		Body->FinishSpawning(Where);
		PlateSceneBodies.Add(Body);
		if (Scene == TEXT("walk") && I == 1)
		{
			UCharacterMovementComponent* Move = Body->GetCharacterMovement();
			Move->bRunPhysicsWithNoController = true;
			Move->SetComponentTickEnabled(true);
			Move->SetMovementMode(MOVE_Walking);
			Move->BrakingDecelerationWalking = 0.f;
			Move->GroundFriction = 0.f;
			Move->Velocity = Right * 160.f;
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIPlateScene %s: %d townspeople placed in front of the camera"), *Scene.ToString(), PlateSceneBodies.Num());
}

bool UBSUICheats::CheckPlateScene(const FString& Which)
{
	const UBSUISubsystem* UI = GetSubsystem();
	const TSharedPtr<SBSWorldLayer> Layer = UI && UI->GetRoot().IsValid() ? UI->GetRoot()->GetWorldLayer() : nullptr;
	const int32 Count = Which == TEXT("crowd") ? 20 : 2;
	if (!Layer || PlateSceneBodies.Num() != Count)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect platescene: expected %d bodies, found %d"), Count, PlateSceneBodies.Num());
		return false;
	}
	struct FSample { FBox2f Head, Drawn; float Alpha = 0.f; };
	TArray<FSample, TInlineAllocator<20>> Samples;
	// Since hud-001 no plate moves out of another's way: where two meet the nearer one is drawn on top and the
	// farther one fades. So the scenes ask: is every plate on its own place, and does the one behind give way.
	int32 Visible = 0, Moved = 0, NaturalPairs = 0;
	auto Intersect = [](const FBox2f& A, const FBox2f& B)
	{
		return FMath::Max(A.Min.X, B.Min.X) < FMath::Min(A.Max.X, B.Max.X) && FMath::Max(A.Min.Y, B.Min.Y) < FMath::Min(A.Max.Y, B.Max.Y);
	};
	for (const TWeakObjectPtr<ABSNpcCharacter>& Body : PlateSceneBodies)
	{
		FSample S;
		int32 Why = 0;
		if (!Layer->GetPlateShown(Body.Get(), S.Alpha, Why, S.Drawn, &S.Head))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect platescene: missing on-screen rectangle for body %d of %d"), Samples.Num() + 1, Count);
			return false;
		}
		for (const FSample& Other : Samples)
		{
			NaturalPairs += Intersect(Other.Head, S.Head) ? 1 : 0;
		}
		Moved += S.Drawn.Min.Equals(S.Head.Min, 0.5f) && S.Drawn.Max.Equals(S.Head.Max, 0.5f) ? 0 : 1;
		Visible += S.Alpha > 0.f ? 1 : 0;
		Samples.Add(S);
	}
	const FBSUIPlateCheck& Check = Layer->GetPlateCheck();
	if (Count == 20)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect platescene.crowd: %d on screen, %d visible, %d put away; %d pairs of boxes meet; %d plates off their own place; over %d frames: most off their place %d, drawn whole under another %lld, at least %d visible"),
			Count, Visible, Count - Visible, NaturalPairs, Moved, Check.Frames, Check.Most.Lifted, Check.Pairs, Check.FewestDrawn);
		return NaturalPairs > 0 && Visible >= 10 && Moved == 0 && Check.Most.Lifted == 0 && Check.Pairs == 0 && Check.FewestDrawn >= 10 && Check.Frames > 1;
	}
	const FSample& A = Samples[0];
	const FSample& B = Samples[1];
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect platescene.%s: the nearer A [%.1f %.1f, %.1f %.1f] shows %.0f percent, the farther B [%.1f %.1f, %.1f %.1f] shows %.0f percent; visible %d, boxes that meet %d, plates off their own place %d"),
		*Which, A.Drawn.Min.X, A.Drawn.Min.Y, A.Drawn.Max.X, A.Drawn.Max.Y, A.Alpha * 100.f, B.Drawn.Min.X, B.Drawn.Min.Y, B.Drawn.Max.X, B.Drawn.Max.Y, B.Alpha * 100.f,
		Visible, NaturalPairs, Moved);
	if (Which == TEXT("target"))
	{
		// The farther one is the target: its plate is pinned and shows whole, and the nearer one gives way to it.
		return UI->GetTarget() == PlateSceneBodies[1].Get() && NaturalPairs == 1 && Moved == 0 && B.Alpha > 0.85f && A.Alpha < B.Alpha - 0.02f;
	}
	if (Which == TEXT("pair"))
	{
		// One behind the other: neither moves, the nearer shows whole, the farther fades behind it and still shows.
		return Visible == 2 && NaturalPairs == 1 && Moved == 0 && A.Alpha > 0.85f && B.Alpha < A.Alpha - 0.02f;
	}
	if (Which == TEXT("left"))
	{
		bWalkerStartedLeft = Visible == 2 && B.Head.GetCenter().X < A.Head.GetCenter().X && NaturalPairs == 0;
		return bWalkerStartedLeft;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpect platescene.walk: %d frames; most plates off their own place %d; a plate drawn faded behind another %lld times; drawn whole under another %lld times"),
		Check.Frames, Check.Most.Lifted, Check.FadedSamples, Check.Pairs);
	return Which == TEXT("walk") && bWalkerStartedLeft && Visible == 2 && B.Head.GetCenter().X > A.Head.GetCenter().X && NaturalPairs == 0
		&& Moved == 0 && Check.Most.Lifted == 0 && Check.Pairs == 0 && Check.FadedSamples > 0;
}

void UBSUICheats::BSUIMapAt(float X, float Y, int32 On)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		const FVector Hero = Subsystem->GetModel().HeroLocation;
		Subsystem->SetDebugMapOffset(On != 0 ? FVector2f(X - static_cast<float>(Hero.X), Y - static_cast<float>(Hero.Y)) : FVector2f::ZeroVector);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIMapAt: the minimap %s"), On != 0 ? *FString::Printf(TEXT("shows the zone at %.0f, %.0f, its dots and marks round that point"), X, Y) : TEXT("follows the hero again"));
	}
}

void UBSUICheats::BSUIChatFade(float LineSeconds, float BackingSeconds)
{
	UBSUISettings* Settings = GetMutableDefault<UBSUISettings>();
	Settings->ChatLineSeconds = FMath::Max(LineSeconds, 0.f);
	Settings->ChatBackingSeconds = FMath::Max(BackingSeconds, 0.f);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIChatFade: a line fades after %.0f s, the backing after %.0f s"), Settings->ChatLineSeconds, Settings->ChatBackingSeconds);
}

void UBSUICheats::BSUIToast(const FString& Text)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		FString Title, Line;
		if (!Text.Split(TEXT(":"), &Title, &Line))
		{
			Title = Text;
		}
		Subsystem->ShowToast(Title.TrimStartAndEnd(), Line.TrimStartAndEnd(), TEXT("icon_ui_viewpoint"), 4.f);
	}
}

void UBSUICheats::BSUIGainExperience(int32 Amount)
{
	const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	if (UBSCombatComponent* Player = Combat ? Combat->GetPlayerCombat() : nullptr)
	{
		Player->GiveExperience(Amount);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIGainExperience: %d given; level %d, %d of %d to the next"), Amount, Player->GetLevel(), Player->GetExperience(), Player->GetExperienceForNextLevel());
	}
}

void UBSUICheats::BSUIUnseen(const FString& Line)
{
	APlayerController* Player = GetPlayerController();
	const bool bDraws = FApp::CanEverRender();
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIUnseen: %s (%s)"), *Line, bDraws ? TEXT("this run draws: left to the keys and the pointer") : TEXT("nothing is drawn in this run: done"));
	if (Player && !bDraws)
	{
		Player->ConsoleCommand(Line, true);
	}
}

void UBSUICheats::BSUIWindow(FName Window, int32 Open)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->SetWindowOpen(Window, Open != 0);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIWindow: %s is %s"), *Window.ToString(), Subsystem->IsWindowOpen(Window) ? TEXT("open") : TEXT("closed"));
	}
}

void UBSUICheats::BSUIGive(FName ItemId, int32 Count)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		if (!Subsystem->GetBag().FindItem(ItemId))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIGive: the design has no item '%s'; it goes in under its id"), *ItemId.ToString());
		}
		Subsystem->GiveItem(ItemId, Count);
	}
}

void UBSUICheats::BSUIMoney(int32 Silver)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->GiveMoney(Silver);
	}
}

void UBSUICheats::BSUIHover(FName Part, float ShareX, float ShareY)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	static const FName Off(TEXT("off"));
	FVector2f Absolute;
	if (Part == Off || !PartPointOf(Subsystem, Part, ShareX, ShareY, Absolute))
	{
		Subsystem->SetPointerOverride(false, FVector2f::ZeroVector);
		return;
	}
	Subsystem->SetPointerOverride(true, Absolute);
}

void UBSUICheats::BSUIDrag(FName Part, float FromX, float FromY, float ToX, float ToY)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	FVector2f From, To;
	if (!Subsystem || !PartPointOf(Subsystem, Part, FromX, FromY, From) || !PartPointOf(Subsystem, Part, ToX, ToY, To))
	{
		return;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSet<FKey> Held({ EKeys::LeftMouseButton });
	Slate.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(FSlateApplicationBase::CursorPointerIndex, From, From, Held, EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
	Slate.ProcessMouseMoveEvent(FPointerEvent(FSlateApplicationBase::CursorPointerIndex, To, From, Held, EKeys::Invalid, 0.f, FModifierKeysState()));
	Slate.ProcessMouseButtonUpEvent(FPointerEvent(FSlateApplicationBase::CursorPointerIndex, To, To, TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIDrag: %s from %.2f, %.2f to %.2f, %.2f"), *Part.ToString(), FromX, FromY, ToX, ToY);
}

void UBSUICheats::BSUIDebug(int32 On)
{
	GetMutableDefault<UBSUISettings>()->bDebugLog = On != 0;
}

void UBSUICheats::BSUITitle(int32 Show)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->ShowTitle(Show != 0);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUITitle: the title is %s"), Subsystem->GetModel().bTitle ? TEXT("up") : TEXT("down"));
	}
}

void UBSUICheats::BSUIStage(const FString& Settings)
{
	UBSUISettings* Config = GetMutableDefault<UBSUISettings>();
	TArray<FString> Pairs;
	Settings.ParseIntoArrayWS(Pairs);
	for (const FString& Pair : Pairs)
	{
		FString Name, Value;
		FProperty* Property = Pair.Split(TEXT("="), &Name, &Value) ? FindFProperty<FProperty>(UBSUISettings::StaticClass(), *Name) : nullptr;
		if (!Property)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSUIStage: '%s' is not a setting of the interface"), *Pair);
			continue;
		}
		void* Where = Property->ContainerPtrToValuePtr<void>(Config);
		Property->ImportText_Direct(*Value, Where, Config, PPF_None);
		FString Now;
		Property->ExportTextItem_Direct(Now, Where, nullptr, Config, PPF_None);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIStage: %s = %s"), *Name, *Now);
	}
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->RebuildStage();
	}
}

void UBSUICheats::BSUIShowcase(int32 Step)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->StepStageShowcase(Step);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIShowcase: the set on show is %s"), *Subsystem->GetStageShowcaseSet().ToString());
	}
}

void UBSUICheats::BSUIBackdropBrightness(float Brightness)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	const int32 Planes = Subsystem ? Subsystem->SetStageBackdropBrightness(Brightness) : 0;
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIBackdropBrightness: %.2f on %d plane%s of the backdrop"), FMath::Max(Brightness, 0.f), Planes,
		Planes == 1 ? TEXT("") : TEXT("s"));
}

// ---------------------------------------------------------------------------------------------- saving

void UBSUICheats::BSSaveNow()
{
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	const bool bWritten = Save && Save->SaveNow(TEXT("the test command"));
	UE_LOG(LogBrokenSky, Display, TEXT("BSSaveNow: %s"), bWritten ? TEXT("written") : TEXT("nothing written (no slot, or no hero)"));
}

void UBSUICheats::BSSaveLoad()
{
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	const bool bRead = Save && Save->Continue();
	UE_LOG(LogBrokenSky, Display, TEXT("BSSaveLoad: %s"), bRead ? TEXT("the saved hero is in the world") : TEXT("nothing to load"));
}

void UBSUICheats::BSSaveDump()
{
	if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
	{
		Save->Dump();
	}
}

void UBSUICheats::BSSaveWipe()
{
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	const bool bWiped = Save && Save->Wipe();
	UE_LOG(LogBrokenSky, Display, TEXT("BSSaveWipe: %s"), bWiped ? TEXT("the slot is empty") : TEXT("refused (only a slot whose name begins with Test is wiped)"));
}

void UBSUICheats::BSSaveSlot(const FString& Name)
{
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	if (!Save)
	{
		return;
	}
	if (Name.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		Save->SetSlot(FString());
	}
	else if (UBSSaveSubsystem::IsTestSlot(Name))
	{
		Save->SetSlot(Name);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSSaveSlot: '%s' refused: a test's slot begins with Test"), *Name);
	}
}

void UBSUICheats::BSSaveNote(const FString& Key, const FString& Text)
{
	if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
	{
		Save->SetNote(Key, Text);
		UE_LOG(LogBrokenSky, Display, TEXT("BSSaveNote: %s = %s"), *Key, *Text);
	}
}

void UBSUICheats::BSSaveExpect(const FString& Key, const FString& Text)
{
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	UBSUISubsystem* Subsystem = UBSUISubsystem::Get(this);
	const ACharacter* Hero = Subsystem ? Subsystem->GetHero() : nullptr;
	if (!Save || !Subsystem || !Hero)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSSaveExpect %s %s: no hero to ask"), *Key, *Text);
		return;
	}
	const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const UBSCombatComponent* Player = Combat ? Combat->GetPlayerCombat() : nullptr;
	FString Is;
	if (Key == TEXT("name"))
	{
		Is = Cast<IBSHeroPawn>(Hero)->GetIdentity().Name;
	}
	else if (Key == TEXT("race"))
	{
		Is = Cast<IBSHeroPawn>(Hero)->GetIdentity().RaceId.ToString();
	}
	else if (Key == TEXT("sex"))
	{
		Is = Cast<IBSHeroPawn>(Hero)->GetIdentity().bFemale ? TEXT("f") : TEXT("m");
	}
	else if (Key == TEXT("class"))
	{
		// The hero's identity and combat's unit must agree.
		Is = Cast<IBSHeroPawn>(Hero)->GetIdentity().ClassId.ToString();
		if (Player && Player->GetClassId() != Cast<IBSHeroPawn>(Hero)->GetIdentity().ClassId)
		{
			Is += TEXT(" (but combat says ") + Player->GetClassId().ToString() + TEXT(")");
		}
	}
	else if (Key == TEXT("level"))
	{
		Is = FString::FromInt(Player ? Player->GetLevel() : Cast<IBSHeroPawn>(Hero)->GetIdentity().Level);
	}
	else if (Key == TEXT("experience"))
	{
		// Into his level, as combat counts it (online: as the server gave it, online-h).
		Is = Player ? FString::FromInt(Player->GetExperience()) : FString(TEXT("(no unit)"));
	}
	else if (Key == TEXT("mounted"))
	{
		Is = Subsystem->GetHeroMount(Hero)->HasMount() ? TEXT("1") : TEXT("0");
	}
	else if (Key == TEXT("yaw"))
	{
		// To the nearest ten degrees, 0 to 350.
		Is = FString::FromInt((FMath::RoundToInt32(FRotator::ClampAxis(Hero->GetActorRotation().Yaw) / 10.f) * 10) % 360);
	}
	else if (Key == TEXT("silver"))
	{
		Is = FString::FromInt(Subsystem->GetBag().GetMoney());
	}
	else if (Key.StartsWith(TEXT("item.")))
	{
		Is = FString::FromInt(Subsystem->GetBag().CountOf(FName(*Key.RightChop(5))));
	}
	else if (Key.StartsWith(TEXT("note.")))
	{
		const FString* Note = Save->FindNote(Key.RightChop(5));
		Is = Note ? *Note : FString(TEXT("(no such note)"));
	}
	else if (Key.StartsWith(TEXT("section.")))
	{
		Is = Save->FileHasSection(FName(*Key.RightChop(8))) ? TEXT("yes") : TEXT("no");
	}
	else if (Key == TEXT("continue"))
	{
		bool bCanContinue = false;
		FString Button, Line, Second;
		Subsystem->GetSavedHeroWords(bCanContinue, Button, Line, Second);
		Is = bCanContinue ? TEXT("lit") : TEXT("grey");
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSSaveExpect: '%s' is not a key (name, race, sex, class, level, mounted, yaw, silver, item.<id>, note.<key>, section.<name>, continue)"), *Key);
		return;
	}
	if (Is.Equals(Text, ESearchCase::IgnoreCase))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSSaveExpect %s %s: yes"), *Key, *Text);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSSaveExpect %s %s: no, it is %s"), *Key, *Text, *Is);
	}
}

void UBSUICheats::BSSaveExpectAt(float X, float Y, float Metres)
{
	const UBSUISubsystem* Subsystem = UBSUISubsystem::Get(this);
	const ACharacter* Hero = Subsystem ? Subsystem->GetHero() : nullptr;
	if (!Hero)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSSaveExpectAt: no hero to ask"));
		return;
	}
	const FVector At = Hero->GetActorLocation();
	const float Distance = static_cast<float>(FVector2D::Distance(FVector2D(At.X, At.Y), FVector2D(X, Y))) / 100.f;
	if (Distance <= Metres)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSSaveExpectAt %.0f %.0f within %.1f m: yes (%.1f m; he is at x=%.0f y=%.0f z=%.0f yaw=%.0f)"), X, Y, Metres, Distance, At.X, At.Y, At.Z, Hero->GetActorRotation().Yaw);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSSaveExpectAt %.0f %.0f within %.1f m: no, he is %.1f m away at x=%.0f y=%.0f"), X, Y, Metres, Distance, At.X, At.Y);
	}
}

void UBSUICheats::BSSaveDamage()
{
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	const bool bDone = Save && Save->Damage();
	UE_LOG(LogBrokenSky, Display, TEXT("BSSaveDamage: %s"), bDone ? TEXT("the slot now holds rubbish") : TEXT("refused (only a slot whose name begins with Test)"));
}

void UBSUICheats::BSUICuts(FName What, int32 MostRows, int32 MostLines)
{
	static const FName Start(TEXT("start"));
	static const FName Stop(TEXT("stop"));
	static const FName List(TEXT("list"));
	static const FName Expect(TEXT("expect"));
	if (What == Start || What == Stop)
	{
		FBSUIPaint::CountCuts(What == Start);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUICuts: %s"), What == Start ? TEXT("counting the texts that are cut, from none") : TEXT("no longer counting (what was counted is kept)"));
		return;
	}
	TArray<FString> Rows, Lines;
	const int32 RowCuts = FBSUIPaint::GetCuts(true, &Rows);
	const int32 LineCuts = FBSUIPaint::GetCuts(false, &Lines);
	if (What == List || What == Expect)
	{
		for (const FString& Text : Rows)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSUICuts: lost rows: '%s'"), *Text);
		}
		for (const FString& Text : Lines)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSUICuts: a line shortened: '%s'"), *Text);
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUICuts: %d texts lost rows, %d single lines were shortened"), RowCuts, LineCuts);
	if (What == Expect && (RowCuts > MostRows || LineCuts > MostLines))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUICuts: expected at most %d texts with lost rows and %d shortened lines, found %d and %d"), MostRows, MostLines, RowCuts, LineCuts);
	}
}

void UBSUICheats::BSUITargetNames(int32 MostCut)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const UBSNpcSubsystem* People = UBSNpcSubsystem::Get(this);
	if (!Subsystem || !Subsystem->GetStyle().IsLoaded() || !Combat || !People)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUITargetNames: no interface, style, combat or people to measure with"));
		return;
	}
	const FBSUIStyle& Style = Subsystem->GetStyle();
	const FBSUIGroup& Group = Style.Group(TEXT("hud.target"));
	const float Scale = FMath::Max(Subsystem->GetModel().Scale, 0.01f);
	const float MinPx = UBSUISettings::Get()->TargetNameMinPx;
	const float FullPx = Style.Type(TEXT("unit.name")).SizePx;
	int32 Names = 0, Smaller = 0, KindGone = 0, Cut = 0;
	auto Measure = [&](const FString& Name, const FString& Kind, int32 Level, const TCHAR* What)
	{
		++Names;
		const float LevelWidth = Level > 0 ? FBSUIPaint::MeasureAtScale(FString::FromInt(Level), Style.Type(TEXT("small.bold")).Font, Scale) : 0.f;
		const FBSUITargetNameFit Fit = BSUIFitTargetName(Style, Group, Name, Kind, LevelWidth, Scale, MinPx);
		const bool bSmaller = Fit.NameType.SizePx < FullPx - 0.01f;
		const bool bKindGone = !Kind.IsEmpty() && !Fit.bKind;
		// The name's and the kind's rows end before the level's number, with its gap (the judge's read: never into it).
		const float LevelLeft = Group.Part(TEXT("level")).Max.X - LevelWidth;
		const float RowEnd = FMath::Max(Fit.NameRect.Max.X, Fit.bKind ? Fit.KindRect.Max.X : 0.f);
		const bool bOver = Level > 0 && RowEnd > LevelLeft - 5.99f;
		Smaller += bSmaller ? 1 : 0;
		KindGone += bKindGone ? 1 : 0;
		Cut += (Fit.bFits && !bOver) ? 0 : 1;
		if (bSmaller || bKindGone || !Fit.bFits || bOver)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSUITargetNames: %s '%s'%s, level %d: %.0f px in a row of %.0f%s%s%s"), What, *Name,
				Kind.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *Kind), Level, Fit.NameType.SizePx, Fit.NameRect.GetSize().X,
				bKindGone ? TEXT(", the kind gives its room") : TEXT(""), Fit.bFits ? TEXT("") : TEXT(", STILL CUT"),
				bOver ? *FString::Printf(TEXT(", INTO ITS LEVEL (the row ends %.0f px, the number begins %.0f)"), RowEnd, LevelLeft) : TEXT(""));
		}
	};
	for (const TPair<FName, FBSCreatureSpec>& Pair : Combat->GetData().Creatures)
	{
		const FString Kind = Pair.Value.Kind.IsNone() ? FString() : Pair.Value.Kind.ToString();
		Measure(Pair.Value.Name.IsEmpty() ? Pair.Key.ToString() : Pair.Value.Name, Kind.IsEmpty() ? Kind : Kind.Left(1).ToUpper() + Kind.Mid(1), Pair.Value.Level, TEXT("creature"));
	}
	for (const FBSNpcSpec& Npc : People->GetData().Npcs)
	{
		if (!Npc.Name.IsEmpty())
		{
			Measure(Npc.Name, FString(), 10, TEXT("person"));
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUITargetNames: %d names; %d at a smaller size, %d without their kind, %d still cut (the smallest size %.0f px of %.0f)"),
		Names, Smaller, KindGone, Cut, MinPx, FullPx);
	if (Names == 0 || Cut > MostCut)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUITargetNames: %d names would still be cut in the target frame (at most %d allowed)%s"), Cut, MostCut, Names == 0 ? TEXT("; no names were found") : TEXT(""));
	}
}

void UBSUICheats::BSUIWatch(const FString& Name)
{
	if (UBSUISubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->WatchPlate(Name);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIWatch: %s"), Subsystem->GetPlateWatch().bOn ? *FString::Printf(TEXT("the plate of '%s', from now"), *Subsystem->GetPlateWatch().Name) : TEXT("off"));
	}
}

void UBSUICheats::BSUIWatchReport(int32 MostCoveredShown, int32 MostClearMissing, int32 MostMarkerMissing, float MostHeightSpread)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	const FBSUIPlateWatch& Watch = Subsystem->GetPlateWatch();
	const bool bHeights = Watch.MarkerDrawn > 0;
	const float Spread = bHeights ? Watch.HeightMax - Watch.HeightMin : 0.f;
	const int32 MarkerMissing = Watch.MarkerDue - Watch.MarkerDrawn;
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIWatchReport '%s' over %.1f s, %d frames (%d away or out of the picture): covered by the world %d frames, the name drawn in %d of them; in plain view %d frames, the name missing in %d of them"),
		*Watch.Name, Subsystem->GetModel().Now - Watch.Since, Watch.Frames, Watch.Away, Watch.Covered, Watch.CoveredShown, Watch.Clear, Watch.ClearMissing);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIWatchReport '%s': with an icon and near enough for it %d frames, the icon missing in %d of them, the plate moved up in %d; the icon's lower edge over the top of its unit: %.1f to %.1f px (a spread of %.1f)"),
		*Watch.Name, Watch.MarkerDue, MarkerMissing, Watch.Lifted, bHeights ? Watch.HeightMin : 0.f, bHeights ? Watch.HeightMax : 0.f, Spread);
	if (Watch.Covered + Watch.Clear == 0)
	{
		// (The judge's read of 2 Dec 2026: a watch whose unit was never in the picture passed with nothing counted.)
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIWatchReport '%s': NOTHING WAS JUDGED: its unit was away or out of the picture in all %d frames"), *Watch.Name, Watch.Frames);
	}
	if (Watch.CoveredShown > MostCoveredShown || Watch.ClearMissing > MostClearMissing || MarkerMissing > MostMarkerMissing || Spread > MostHeightSpread)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIWatchReport '%s': over a limit (drawn while covered %d of at most %d; missing in plain view %d of at most %d; marker missing %d of at most %d; height spread %.1f of at most %.1f)"),
			*Watch.Name, Watch.CoveredShown, MostCoveredShown, Watch.ClearMissing, MostClearMissing, MarkerMissing, MostMarkerMissing, Spread, MostHeightSpread);
	}
}

void UBSUICheats::BSUIOldPlates(int32 On)
{
	UBSUISettings* Settings = GetMutableDefault<UBSUISettings>();
	Settings->bPinQuestMarkers = On == 0;
	Settings->bTargetHidesBehindWorld = On == 0;
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIOldPlates: %s"), On != 0 ? TEXT("the rules of before 2 Dec 2026: a marker's plate moves and is put away like any other, the target's plate shows through the world")
		: TEXT("the game's own rules: a marker's plate is pinned, every plate is hidden by the world"));
}

// ---------------------------------------------------------------------------------------------- the marks on the maps

namespace
{
	/** A quest's id as the quest cheats take it: supper_round or q_supper_round. */
	FName MarkQuestId(const FString& Quest)
	{
		const FString Lower = Quest.ToLower();
		return FName(*(Lower.StartsWith(TEXT("q_")) ? Lower : FString(TEXT("q_")) + Lower));
	}

	/** Does the mark's name or one of its steps hold the words (spaces as underscores, any case)? */
	bool MarkMatches(const FBSUIMapMark& Mark, const FString& NamePart)
	{
		const FString Words = NamePart.Replace(TEXT("_"), TEXT(" "));
		if (Mark.Name.Contains(Words, ESearchCase::IgnoreCase) || Mark.Step.Contains(Words, ESearchCase::IgnoreCase))
		{
			return true;
		}
		return Mark.MoreNotes.ContainsByPredicate([&Words](const FBSUIMapNote& Note) { return Note.Step.Contains(Words, ESearchCase::IgnoreCase); });
	}

	/** The mark of that name, one with a quest first; null for none. */
	const FBSUIMapMark* FindMark(const FBSUIModel& Model, const FString& NamePart)
	{
		const FBSUIMapMark* Found = nullptr;
		for (const FBSUIMapMark& Mark : Model.Marks)
		{
			if (MarkMatches(Mark, NamePart) && (!Found || (Found->QuestId.IsNone() && !Mark.QuestId.IsNone())))
			{
				Found = &Mark;
			}
		}
		return Found;
	}

	const TCHAR* MarkKindWord(const FBSUIMapMark& Mark)
	{
		return Mark.bTurnIn ? TEXT("hand-in") : Mark.Kind == 1 ? TEXT("goal") : Mark.Kind == 2 ? ServiceMarkWord(Mark.Service) : TEXT("person");
	}

	/** How many quests the mark's note lists: two objectives of one quest are one quest. */
	int32 MarkNoteCount(const FBSUIMapMark& Mark)
	{
		TArray<FName, TInlineAllocator<8>> Quests;
		if (!Mark.QuestId.IsNone())
		{
			Quests.Add(Mark.QuestId);
			for (const FBSUIMapNote& Note : Mark.MoreNotes)
			{
				Quests.AddUnique(Note.QuestId);
			}
		}
		return Quests.Num();
	}

	/** The mark's quests, for a log line: "q_supper_round o1, q_a_mount_of_your_own waits". */
	FString MarkQuestWords(const FBSUIMapMark& Mark)
	{
		if (Mark.QuestId.IsNone())
		{
			return FString(TEXT("no quest"));
		}
		FString Words = Mark.QuestId.ToString() + TEXT(" ") + Mark.NoteWhat.ToString();
		for (const FBSUIMapNote& Note : Mark.MoreNotes)
		{
			Words += TEXT(", ") + Note.QuestId.ToString() + TEXT(" ") + Note.What.ToString();
		}
		return Words;
	}

	/**
	 * Where the two maps draw a mark against where it stands in the world, axis by axis. World: the mark less the hero in
	 * centimetres (X east, Y south). Minimap: the drawn offset from the disc's middle in design pixels, times the zoom's
	 * centimetres to a pixel. Map: the mark's pixel less the arrow's on the picture, times the picture's centimetres to a
	 * pixel across and down (each from the plan's size, its centimetres to a plan pixel and the picture's size; not
	 * through WorldToMapUV), so a mirrored or shifted picture shows here.
	 */
	struct FMarkMeasure
	{
		FVector2f World = FVector2f::ZeroVector;
		FVector2f MinimapOffset = FVector2f::ZeroVector;
		FVector2f Minimap = FVector2f::ZeroVector;
		bool bOnMinimap = false;
		bool bOnRim = false;
		FVector2f MapPixel = FVector2f::ZeroVector;
		FVector2f Map = FVector2f::ZeroVector;
	};

	FMarkMeasure MeasureMark(const UBSUISubsystem* Subsystem, const FBSUIMapMark& Mark)
	{
		FMarkMeasure Out;
		const FBSUIModel& Model = Subsystem->GetModel();
		const UBSUISettings* Config = Subsystem->GetSettings();
		const FVector2f Hero = Subsystem->GetMapHero();
		Out.World = Mark.World - Hero;
		float Size = 1.f;
		Out.bOnMinimap = Subsystem->GetMinimapMarkOffset(Mark, Out.MinimapOffset, Size, &Out.bOnRim);
		Out.Minimap = Out.MinimapOffset * FMath::Max(Model.MinimapCmPerPixel, 1.f);
		// The picture as the open map shows it (zoomed and moved; task hud-001): its centimetres to a pixel shrink with the zoom.
		const FVector2f Picture = Subsystem->GetMapPictureSize();
		const UBSUISubsystem::FMapView View = Subsystem->GetMapView();
		Out.MapPixel = View.ToShown(Subsystem->WorldToMapUV(Mark.World, false)) * Picture;
		const FVector2f Arrow = View.ToShown(Subsystem->WorldToMapUV(Hero, false)) * Picture;
		const float PerPlan = FMath::Max(Config->MapCmPerPlanPixel, 1.f);
		const FVector2f CmPerPicturePixel(static_cast<float>(Config->MapPlanSize.X) * PerPlan / FMath::Max(Picture.X * View.Zoom, 1.f),
			static_cast<float>(Config->MapPlanSize.Y) * PerPlan / FMath::Max(Picture.Y * View.Zoom, 1.f));
		Out.Map = (Out.MapPixel - Arrow) * CmPerPicturePixel;
		return Out;
	}
}

void UBSUICheats::BSUIMarks()
{
	const UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	const FBSUIModel& Model = Subsystem->GetModel();
	const FVector2f Hero = Subsystem->GetMapHero();
	const FVector2f Picture = Subsystem->GetMapPictureSize();
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIMarks: %d marks; the minimap at step %d, %.0f cm a design pixel, its middle at %.0f, %.0f; the map's picture %.0f x %.0f design pixels, shown at the zoom %.3f"),
		Model.Marks.Num(), Model.MinimapStep, Model.MinimapCmPerPixel, Hero.X, Hero.Y, Picture.X, Picture.Y, Subsystem->GetMapView().Zoom);
	for (const FBSUIMapMark& Mark : Model.Marks)
	{
		const FMarkMeasure Measure = MeasureMark(Subsystem, Mark);
		const FString Minimap = !Measure.bOnMinimap ? FString(TEXT("not drawn (farther than it shows)"))
			: FString::Printf(TEXT("%.1f, %.1f px from the middle, standing for %.1f, %.1f m%s"), Measure.MinimapOffset.X, Measure.MinimapOffset.Y, Measure.Minimap.X / 100.f,
				Measure.Minimap.Y / 100.f, Measure.bOnRim ? TEXT(" (held on the rim)") : TEXT(""));
		const FString Ground = Mark.Radius > 0.f ? FString::Printf(TEXT("; a ground %.0f m across"), Mark.Radius * 2.f / 100.f) : FString();
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIMarks: '%s' %s (%s) at %.0f, %.0f: %.1f, %.1f m from the hero (%.1f m); minimap %s; map at %.1f, %.1f of the picture, standing for %.1f, %.1f m%s"),
			*Mark.Name, MarkKindWord(Mark), *MarkQuestWords(Mark), Mark.World.X, Mark.World.Y, Measure.World.X / 100.f, Measure.World.Y / 100.f, Measure.World.Size() / 100.f,
			*Minimap, Measure.MapPixel.X, Measure.MapPixel.Y, Measure.Map.X / 100.f, Measure.Map.Y / 100.f, *Ground);
		if (!Mark.QuestId.IsNone())
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIMarks:     note: '%s' | '%s' | '%s'"), *Mark.QuestTitle, *Mark.Step, *Mark.Progress);
			for (const FBSUIMapNote& Note : Mark.MoreNotes)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSUIMarks:     note: '%s' | '%s' | '%s'"), *Note.QuestTitle, *Note.Step, *Note.Progress);
			}
		}
	}
	for (const FString& Unmarked : Subsystem->GetUnmarkedObjectives())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIMarks: unmarked: %s"), *Unmarked);
	}
}

void UBSUICheats::BSUIExpectMark(const FString& NamePart, FName What, const FString& Value)
{
	const UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	const FBSUIModel& Model = Subsystem->GetModel();
	const FString Check = What.ToString();
	bool bYes = false;
	FString Is;
	if (Check == TEXT("within"))
	{
		const float Within = FCString::Atof(*Value);
		const FBSUIMapMark* Mark = FindMark(Model, NamePart);
		if (!Mark)
		{
			Is = TEXT("there is no such mark");
		}
		else
		{
			// Axis by axis: a picture turned over, mirrored or moved fails, not only one drawn at the wrong distance.
			const FMarkMeasure Measure = MeasureMark(Subsystem, *Mark);
			const bool bMinimap = Measure.bOnMinimap && !Measure.bOnRim && FMath::Abs(Measure.Minimap.X - Measure.World.X) <= Within && FMath::Abs(Measure.Minimap.Y - Measure.World.Y) <= Within;
			const bool bMap = FMath::Abs(Measure.Map.X - Measure.World.X) <= Within && FMath::Abs(Measure.Map.Y - Measure.World.Y) <= Within;
			bYes = bMinimap && bMap;
			const FString Drawn = !Measure.bOnMinimap ? FString(TEXT("not at all")) : Measure.bOnRim ? FString(TEXT("on its rim"))
				: FString::Printf(TEXT("at %.0f, %.0f cm"), Measure.Minimap.X, Measure.Minimap.Y);
			Is = FString::Printf(TEXT("'%s' stands %.0f, %.0f cm from the hero (east, south); the minimap draws it %s, the map at %.0f, %.0f cm"), *Mark->Name,
				Measure.World.X, Measure.World.Y, *Drawn, Measure.Map.X, Measure.Map.Y);
		}
	}
	else if (Check == TEXT("quest") || Check == TEXT("gone"))
	{
		// Any of the mark's notes counts.
		const FName Quest = MarkQuestId(Value);
		const FBSUIMapMark* Mark = Model.Marks.FindByPredicate([&](const FBSUIMapMark& Each) { return Each.HasQuest(Quest) && MarkMatches(Each, NamePart); });
		bYes = Check == TEXT("quest") ? Mark != nullptr : Mark == nullptr;
		Is = Mark ? FString::Printf(TEXT("'%s' (%s) belongs to it: %s"), *Mark->Name, MarkKindWord(*Mark), *MarkQuestWords(*Mark)) : FString(TEXT("no mark of that name belongs to it"));
	}
	else if (Check == TEXT("notes"))
	{
		// notes 2: the mark's note lists so many quests.
		const FBSUIMapMark* Mark = FindMark(Model, NamePart);
		const int32 Count = Mark ? MarkNoteCount(*Mark) : 0;
		bYes = Mark && Count == FCString::Atoi(*Value);
		Is = Mark ? FString::Printf(TEXT("the note of '%s' lists %d: %s"), *Mark->Name, Count, *MarkQuestWords(*Mark)) : FString(TEXT("there is no such mark"));
	}
	else if (Check == TEXT("first"))
	{
		// first <quest>: the quest whose step stands first in the mark's note (one ready to hand in comes first).
		const FBSUIMapMark* Mark = FindMark(Model, NamePart);
		bYes = Mark && !Mark->QuestId.IsNone() && Mark->QuestId == MarkQuestId(Value);
		Is = Mark ? FString::Printf(TEXT("the note of '%s' lists: %s"), *Mark->Name, *MarkQuestWords(*Mark)) : FString(TEXT("there is no such mark"));
	}
	else if (Check == TEXT("pinned"))
	{
		const FBSUIMapMark* Pinned = Subsystem->GetPinnedMapMark();
		bYes = Pinned && MarkMatches(*Pinned, NamePart) && Pinned->HasQuest(MarkQuestId(Value));
		Is = Pinned ? FString::Printf(TEXT("the note of '%s' is pinned: %s"), *Pinned->Name, *MarkQuestWords(*Pinned)) : FString(TEXT("no note is pinned"));
	}
	else
	{
		Is = TEXT("not a check of marks (within, quest, gone, notes, first, pinned)");
	}
	if (bYes)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpectMark %s %s %s: yes (%s)"), *NamePart, *Check, *Value, *Is);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIExpectMark %s %s %s: NO, %s"), *NamePart, *Check, *Value, *Is);
	}
}

void UBSUICheats::BSUIExpectMarks(const FString& Quest, int32 Count)
{
	const UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	const FName QuestId = MarkQuestId(Quest);
	FString Names;
	int32 Found = 0;
	for (const FBSUIMapMark& Mark : Subsystem->GetModel().Marks)
	{
		if (Mark.HasQuest(QuestId))
		{
			++Found;
			Names += FString::Printf(TEXT("%s'%s' (%s)"), Names.IsEmpty() ? TEXT("") : TEXT(", "), *Mark.Name, MarkKindWord(Mark));
		}
	}
	if (Found == Count)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpectMarks %s %d: yes (%s)"), *QuestId.ToString(), Count, Names.IsEmpty() ? TEXT("none") : *Names);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIExpectMarks %s %d: NO, %d: %s"), *QuestId.ToString(), Count, Found, Names.IsEmpty() ? TEXT("none") : *Names);
	}
}

void UBSUICheats::BSUIMapPoint(float X, float Y)
{
	const UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	const FVector2f UV = Subsystem->WorldToMapUV(FVector2f(X, Y), false);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIMapPoint: the world's %.1f, %.1f is drawn at %.6f, %.6f of the map's picture"), X, Y, UV.X, UV.Y);
}

void UBSUICheats::BSUIMapClick(const FString& NamePart, float Moved)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	const FBSUIModel& Model = Subsystem->GetModel();
	if (!Model.bMapOpen)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIMapClick %s: NO, the map is not open"), *NamePart);
		return;
	}
	const FBSUIMapMark* Mark = FindMark(Model, NamePart);
	if (!Mark)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIMapClick %s: NO, there is no such mark"), *NamePart);
		return;
	}
	// The mark's point on the screen, worked out apart from the window's own code: the window is the sheet's size times
	// the scale, centred (PartPointOf "map"), the picture its part "map", the mark at its share of the picture as shown
	// (zoomed; task hud-001). The click goes through Slate, so SBSMapWindow turns it back into a point of the picture as
	// for a real one.
	const FBSUIGroup& Group = Subsystem->GetStyle().Group(TEXT("win.map"));
	const FBox2f Part = Group.Part(TEXT("map"));
	const FVector2f Shown = Subsystem->WorldToMapView(Mark->World, false);
	if (Shown.X < 0.f || Shown.Y < 0.f || Shown.X > 1.f || Shown.Y > 1.f)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIMapClick %s: NO, '%s' is outside the part of the map in view (at %.3f, %.3f of the shown picture)"), *NamePart, *Mark->Name, Shown.X, Shown.Y);
		return;
	}
	const FVector2f InWindow = Part.Min + Shown * Part.GetSize();
	// Moved above 0: the button goes down on the mark and comes up so many design pixels to the right (a short press
	// still clicks, a longer one drags: UBSUISettings::MapDragPixels).
	const FVector2f UpInWindow = InWindow + FVector2f(FMath::Max(Moved, 0.f), 0.f);
	FVector2f Absolute, UpAbsolute;
	if (Group.Size.X <= 0.f || Group.Size.Y <= 0.f || !PartPointOf(Subsystem, TEXT("map"), InWindow.X / Group.Size.X, InWindow.Y / Group.Size.Y, Absolute)
		|| !PartPointOf(Subsystem, TEXT("map"), UpInWindow.X / Group.Size.X, UpInWindow.Y / Group.Size.Y, UpAbsolute))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIMapClick %s: NO, the map's window has no place on the screen"), *NamePart);
		return;
	}
	const FString Name = Mark->Name;
	bool bTaken = false;
	if (Moved > 0.f)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const TSet<FKey> Held({ EKeys::LeftMouseButton });
		bTaken = Slate.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(FSlateApplicationBase::CursorPointerIndex, Absolute, Absolute, Held, EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
		Slate.ProcessMouseMoveEvent(FPointerEvent(FSlateApplicationBase::CursorPointerIndex, UpAbsolute, Absolute, Held, EKeys::Invalid, 0.f, FModifierKeysState()));
		Slate.ProcessMouseButtonUpEvent(FPointerEvent(FSlateApplicationBase::CursorPointerIndex, UpAbsolute, UpAbsolute, TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIMapClick %s: the button went down on '%s' and came up %.0f design pixels to the right"), *NamePart, *Name, Moved);
	}
	else
	{
		bTaken = ClickThroughSlate(Absolute);
	}
	FBSUITooltip Note;
	const FBSUIMapMark* Pinned = Subsystem->GetPinnedMapMark();
	if (Pinned && Subsystem->MakeMapNote(*Pinned, Note))
	{
		// The note as it is drawn: its title, then each line (who or where when the step does not name it, the step, the
		// progress, and the same for every other quest at the mark).
		FString Lines = FString::Printf(TEXT("'%s'"), *Note.Title);
		for (const FBSUITooltipLine& Line : Note.Lines)
		{
			Lines += FString::Printf(TEXT(" | '%s'"), *Line.Text);
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIMapClick %s: a click on '%s' at %.1f, %.1f of the window (%.0f, %.0f on the desktop, %s) pins the note of '%s': %s"), *NamePart, *Name,
			InWindow.X, InWindow.Y, Absolute.X, Absolute.Y, bTaken ? TEXT("taken by a widget") : TEXT("taken by nothing"), *Pinned->Name, *Lines);
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIMapClick %s: a click on '%s' at %.1f, %.1f of the window (%.0f, %.0f on the desktop, %s) leaves no note pinned"), *NamePart, *Name,
			InWindow.X, InWindow.Y, Absolute.X, Absolute.Y, bTaken ? TEXT("taken by a widget") : TEXT("taken by nothing"));
	}
}

void UBSUICheats::BSUIWheel(FName Part, float ShareX, float ShareY, float Notches)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	FVector2f Absolute;
	if (!Subsystem || !PartPointOf(Subsystem, Part, ShareX, ShareY, Absolute))
	{
		return;
	}
	// One event a notch, as a wheel sends them; what is left of a part notch goes as one more.
	FSlateApplication& Slate = FSlateApplication::Get();
	const float Sign = Notches < 0.f ? -1.f : 1.f;
	float Left = FMath::Abs(Notches);
	bool bTaken = false;
	while (Left > 0.001f)
	{
		const float Delta = Sign * FMath::Min(Left, 1.f);
		bTaken |= Slate.ProcessMouseWheelOrGestureEvent(FPointerEvent(FSlateApplicationBase::CursorPointerIndex, Absolute, Absolute, TSet<FKey>(), EKeys::MouseWheelAxis, Delta, FModifierKeysState()), nullptr);
		Left -= FMath::Abs(Delta);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIWheel: %s at %.4f, %.4f of it, %.1f notches: %s"), *Part.ToString(), ShareX, ShareY, Notches, bTaken ? TEXT("taken by a widget") : TEXT("taken by nothing"));
}

void UBSUICheats::BSUIDragSlow(FName Part, float FromX, float FromY, float ToX, float ToY, float Seconds)
{
	UBSUISubsystem* Subsystem = GetSubsystem();
	FVector2f From, To;
	if (!Subsystem || !PartPointOf(Subsystem, Part, FromX, FromY, From) || !PartPointOf(Subsystem, Part, ToX, ToY, To))
	{
		return;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSet<FKey> Held({ EKeys::LeftMouseButton });
	Slate.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(FSlateApplicationBase::CursorPointerIndex, From, From, Held, EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIDragSlow: %s from %.3f, %.3f to %.3f, %.3f over %.2f s"), *Part.ToString(), FromX, FromY, ToX, ToY, Seconds);
	// The pointer moves a step every frame on the real clock (a film's frames come from the game's), then lets go.
	const double Start = FPlatformTime::Seconds();
	const float Over = FMath::Max(Seconds, 0.01f);
	FVector2f Last = From;
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([From, To, Start, Over, Last](float) mutable
	{
		if (!FSlateApplication::IsInitialized())
		{
			return false;
		}
		FSlateApplication& App = FSlateApplication::Get();
		const float Done = FMath::Clamp(static_cast<float>(FPlatformTime::Seconds() - Start) / Over, 0.f, 1.f);
		// Eased in and out, as a hand moves.
		const FVector2f At = FMath::Lerp(From, To, FMath::SmoothStep(0.f, 1.f, Done));
		const TSet<FKey> StillHeld({ EKeys::LeftMouseButton });
		App.ProcessMouseMoveEvent(FPointerEvent(FSlateApplicationBase::CursorPointerIndex, At, Last, StillHeld, EKeys::Invalid, 0.f, FModifierKeysState()));
		Last = At;
		if (Done < 1.f)
		{
			return true;
		}
		App.ProcessMouseButtonUpEvent(FPointerEvent(FSlateApplicationBase::CursorPointerIndex, To, To, TSet<FKey>(), EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIDragSlow: let go"));
		return false;
	}));
}

namespace
{
	/** The place BSUIExpectMap pin remembered: a point of the whole picture and the share of the shown picture it was at. */
	FVector2f MapPinUV = FVector2f::ZeroVector;
	FVector2f MapPinShown = FVector2f::ZeroVector;
	bool bMapPinned = false;
}

void UBSUICheats::BSUIExpectMap(const FString& What, const FString& A, const FString& B, const FString& C)
{
	const UBSUISubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}
	const UBSUISettings* Config = Subsystem->GetSettings();
	const UBSUISubsystem::FMapView View = Subsystem->GetMapView();
	const FVector2f Picture = Subsystem->GetMapPictureSize();
	const FString Asked = FString::Printf(TEXT("%s %s %s %s"), *What, *A, *B, *C).TrimEnd();
	bool bPass = false;
	FString Is;
	if (What == TEXT("zoom"))
	{
		const float Want = A == TEXT("max") ? Config->MapZoomMax : FCString::Atof(*A);
		const float Within = B.IsEmpty() ? 0.001f : FCString::Atof(*B);
		bPass = FMath::Abs(View.Zoom - Want) <= Within;
		Is = FString::Printf(TEXT("the zoom shown is %.4f (asked %.4f, largest %.2f)"), View.Zoom, Subsystem->GetMapZoomTarget(), Config->MapZoomMax);
	}
	else if (What == TEXT("inside"))
	{
		const FVector2f Min = View.ToUV(FVector2f(0.f, 0.f));
		const FVector2f Max = View.ToUV(FVector2f(1.f, 1.f));
		const float Slack = 1.e-4f;
		bPass = Min.X >= -Slack && Min.Y >= -Slack && Max.X <= 1.f + Slack && Max.Y <= 1.f + Slack;
		Is = FString::Printf(TEXT("in view %.4f to %.4f across, %.4f to %.4f down of the whole picture, at the zoom %.3f"), Min.X, Max.X, Min.Y, Max.Y, View.Zoom);
	}
	else if (What == TEXT("pin"))
	{
		MapPinShown = FVector2f(FCString::Atof(*A), FCString::Atof(*B));
		MapPinUV = View.ToUV(MapPinShown);
		bMapPinned = true;
		const float PerPlan = FMath::Max(Config->MapCmPerPlanPixel, 1.f);
		const FVector2f World((MapPinUV.X * static_cast<float>(Config->MapPlanSize.X) - static_cast<float>(Config->MapPlanOrigin.X)) * PerPlan,
			(MapPinUV.Y * static_cast<float>(Config->MapPlanSize.Y) - static_cast<float>(Config->MapPlanOrigin.Y)) * PerPlan);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpectMap pin: the place under %.4f, %.4f of the shown picture is %.5f, %.5f of the whole picture (the world's %.0f, %.0f) at the zoom %.3f"),
			MapPinShown.X, MapPinShown.Y, MapPinUV.X, MapPinUV.Y, World.X, World.Y, View.Zoom);
		return;
	}
	else if (What == TEXT("stays"))
	{
		const FVector2f Now = View.ToShown(MapPinUV);
		const float Off = ((Now - MapPinShown) * Picture).Size();
		bPass = bMapPinned && Off <= FCString::Atof(*A);
		Is = !bMapPinned ? FString(TEXT("nothing was pinned (BSUIExpectMap pin first)"))
			: FString::Printf(TEXT("the place pinned is drawn %.2f design pixels from where it was pinned (at %.4f, %.4f of the shown picture) at the zoom %.3f"), Off, Now.X, Now.Y, View.Zoom);
	}
	else if (What == TEXT("centre"))
	{
		const FVector2f Want(FCString::Atof(*A), FCString::Atof(*B));
		const float Within = C.IsEmpty() ? 0.001f : FCString::Atof(*C);
		bPass = FMath::Abs(View.Centre.X - Want.X) <= Within && FMath::Abs(View.Centre.Y - Want.Y) <= Within;
		Is = FString::Printf(TEXT("the middle of the part in view is %.5f, %.5f of the whole picture at the zoom %.3f"), View.Centre.X, View.Centre.Y, View.Zoom);
	}
	else if (What == TEXT("shown"))
	{
		const FBSUIMapMark* Mark = FindMark(Subsystem->GetModel(), A);
		if (Mark)
		{
			const FVector2f Shown = Subsystem->WorldToMapView(Mark->World, false);
			const bool bIn = Shown.X >= 0.f && Shown.Y >= 0.f && Shown.X <= 1.f && Shown.Y <= 1.f;
			bPass = (bIn ? TEXT("yes") : TEXT("no")) == B;
			Is = FString::Printf(TEXT("'%s' is at %.4f, %.4f of the shown picture: %s"), *Mark->Name, Shown.X, Shown.Y, bIn ? TEXT("in view") : TEXT("out of view"));
		}
		else
		{
			Is = TEXT("there is no such mark");
		}
	}
	else
	{
		Is = TEXT("not a check of the map's view (zoom, inside, pin, stays, centre, shown)");
	}
	if (bPass)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIExpectMap %s: PASS (%s)"), *Asked, *Is);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSUIExpectMap %s: FAIL, %s"), *Asked, *Is);
	}
}
