// The interface's windows as the subsystem knows them: which are open, the bag's contents (a stand-in, see
#include "BSGameState.h"
#include "BSPlayerState.h"
// BSUIBag.h), toasts that follow each other, tooltips, and the pointer a test can stand in for.

#include "BSPrice.h"
#include "BSQuitWindow.h"
#include "BSUISubsystem.h"
#include "BSDemonSubsystem.h"
#include "BSText.h"
#include "BSSaveSubsystem.h"
#include "BSAudioSubsystem.h"
#include "BSCombatComponent.h"
#include "BSQuestSubsystem.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "BSGameSettings.h"
#include "BSHeroCharacter.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSItemSettings.h"
#include "BSEffectsSubsystem.h"
#include "BSGraphics.h"
#include "BSNetGuild.h"
#include "BSNetP2PTrade.h"
#include "BSUIGroupPanel.h"
#include "BSUISettings.h"
#include "BSUIStyle.h"
#include "BrokenSky.h"
#include "Components/InputComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "SBSHud.h"
#include "BSKeyMap.h"

namespace
{
	const FName WindowBag(TEXT("bag"));
	const FName WindowMap(TEXT("map"));
	const FName WindowCharacter(TEXT("character"));
	const FName WindowMenu(TEXT("menu"));
	const FName WindowSettings(TEXT("settings"));
	const FName WindowLog(TEXT("log"));
	const FName WindowQuest(TEXT("quest"));
	const FName WindowMount(TEXT("mount"));
	const FName WindowGuild(TEXT("guild"));
	const FName WindowBoard(TEXT("board"));
	const FName WindowBagWide(TEXT("bag32"));
	const FName WindowCharacterBeside(TEXT("character2"));
	const FName WindowVendor(TEXT("vendor"));
	const FName WindowTrainer(TEXT("trainer"));
	const FName WindowSkills(TEXT("skills"));
	const FName WindowAtlas(TEXT("atlas"));
	const FName WindowPictures(TEXT("pictures"));

	/** "light_elf" as a player reads it: "Light Elf". */
	FString Words(const FString& Id)
	{
		FString Out;
		bool bStart = true;
		for (const TCHAR Character : Id)
		{
			if (Character == TEXT('_') || Character == TEXT(' '))
			{
				Out += TEXT(' ');
				bStart = true;
				continue;
			}
			Out += bStart ? FChar::ToUpper(Character) : Character;
			bStart = false;
		}
		return Out;
	}

	FString Sentence(const FString& Text)
	{
		return Text.IsEmpty() ? Text : FBSText::Upper(Text.Left(1)) + Text.Mid(1);
	}
}

bool UBSUISubsystem::IsPartVisible(FName Part) const
{
	static const FName All(TEXT("all"));
	static const FName Tooltip(TEXT("tooltip"));
	static const FName Toast(TEXT("toast"));
	static const FName Error(TEXT("error"));
	static const FName Pause(TEXT("pause"));
	if (HiddenParts.Contains(Part) || HiddenParts.Contains(All))
	{
		return false;
	}
	// The title has the picture to itself; the settings may lie over it.
	static const FName Title(TEXT("title"));
	if (Part == Title)
	{
		return Model.bTitle;
	}
	if (Model.bTitle)
	{
		return Part == TEXT("pause") ? Model.bSettingsOpen : (Part == Error || Part == Tooltip);
	}
	// The menu and the settings share one layer over everything.
	if (Part == Pause)
	{
		return Model.bMenuOpen || Model.bSettingsOpen;
	}
	// Through a spyglass the lens has the picture: the HUD, the world's plates and every window are away; news stays.
	static const FName Spyglass(TEXT("spyglass"));
	if (Part == Spyglass)
	{
		return Model.bSpyglass;
	}
	if (Model.bSpyglass)
	{
		return Part == Toast || Part == Error;
	}
	// A group's question stands over the map and every window until it is answered or gone.
	static const FName GroupAsk(TEXT("group_ask"));
	static const FName GroupMenu(TEXT("group_menu"));
	static const FName P2PTradePart(TEXT("p2p_trade"));
	if (Part == GroupAsk)
	{
		const UBSUIGroupPanel* Group = UBSUIGroupPanel::Get(this);
		return Group && Group->HoldsAsk();
	}
	if (Part == P2PTradePart)
	{
		const UBSP2PTradeSubsystem* P2P = UBSP2PTradeSubsystem::Get(this);
		const UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(this);
		return (P2P && (P2P->GetClientView().bHasInvite || P2P->GetClientView().bActive))
			|| (Guilds && Guilds->GetClientView().bHasInvite);
	}
	if (Part == TEXT("market")) return bMarketOpen && !Model.bMapOpen && !Model.bMenuOpen && !Model.bSettingsOpen;
	if (Part == WindowMap)
	{
		return Model.bMapOpen;
	}
	// The map takes the whole picture: the HUD hides under it, news and tooltips stay.
	if (Model.bMapOpen)
	{
		return Part == Tooltip || Part == Toast || Part == Error;
	}
	// The menu of a right click on a player. (A part that is never put away takes every click: it has a row here.)
	if (Part == GroupMenu)
	{
		const UBSUIGroupPanel* Group = UBSUIGroupPanel::Get(this);
		return Group && Group->HoldsMenu();
	}
	// The effects under the player's frame and under the target's are there while there are any. (The player's lie over the
	// group's upper frames: with none to show they still took every click on those, beside the portraits, until 14 Dec 2026.)
	static const FName Blessings(TEXT("blessings"));
	static const FName TargetEffects(TEXT("target.effects"));
	if (Part == Blessings || Part == TargetEffects)
	{
		return !(Part == Blessings ? Model.HeroStatuses : Model.TargetStatuses).IsEmpty();
	}
	// The bag is one of two widgets: the sheet's twenty slots, or the same window three columns wider once the
	// Traveller's Pack is opened (32 slots).
	if (Part == WindowBag || Part == WindowBagWide)
	{
		return Model.bBagOpen && (Bag.GetSlotCount() > 20) == (Part == WindowBagWide);
	}
	// A person's window (a quest, the paddock, a vendor, a trainer) has the place at the left; the character window
	// stands beside it meanwhile (the sheet's win.left2), so what is bought can be put on.
	const bool bPerson = Model.bQuestDialog || Model.bMountChoice || Model.bBoardOpen || Model.bGuildOpen || Model.bVendorOpen || Model.bTrainerOpen || Model.bDemonOpen;
	if (Part == WindowCharacter || Part == WindowCharacterBeside)
	{
		return Model.bCharacterOpen && bPerson == (Part == WindowCharacterBeside);
	}
	if (Part == WindowLog)
	{
		// The log lies where a person's window does: it waits under it.
		return Model.bLogOpen && !bPerson;
	}
	if (Part == WindowSkills)
	{
		// The skills window stands where the log does, and waits under a person's window the same way.
		return Model.bSkillsOpen && !bPerson;
	}
	if (Part == WindowAtlas)
	{
		// The atlas stands where the log does, and waits under a person's window the same way.
		return Model.bAtlasOpen && !bPerson;
	}
	static const FName Mail(TEXT("mail"));
	if (Part == Mail)
	{
		return Model.bMailOpen;
	}
	if (Part == WindowVendor)
	{
		return Model.bVendorOpen && !Model.bQuestDialog && !Model.bMountChoice && !Model.bGuildOpen && !Model.bBoardOpen;
	}
	if (Part == WindowTrainer)
	{
		return Model.bTrainerOpen && !Model.bQuestDialog && !Model.bMountChoice && !Model.bGuildOpen && !Model.bBoardOpen;
	}
	if (Part == WindowQuest)
	{
		return Model.bQuestDialog;
	}
	if (Part == WindowMount)
	{
		return Model.bMountChoice && !Model.bQuestDialog;
	}
	if (Part == WindowGuild)
	{
		return Model.bGuildOpen && !Model.bQuestDialog && !Model.bMountChoice;
	}
	if (Part == WindowBoard)
	{
		return Model.bBoardOpen && !Model.bQuestDialog && !Model.bMountChoice && !Model.bGuildOpen;
	}
	if (Part == WindowPictures)
	{
		// A treasure map's pictures: in the middle, under a person's window if one opens meanwhile.
		return !Model.PicturesItem.IsNone() && !bPerson;
	}
	// The demon's two windows lie over the places of a person's windows. Without a row here they were there while closed,
	// painted nothing and took every click meant for the trader's, the trainer's and the quest's window (7 Dec 2026).
	static const FName DemonRiddle(TEXT("demon_riddle"));
	static const FName DemonChoice(TEXT("demon_choice"));
	if (Part == DemonRiddle || Part == DemonChoice)
	{
		return Model.bDemonOpen && bDemonChoiceShown == (Part == DemonChoice);
	}
	return true;
}

void UBSUISubsystem::PlaySound(FName Name) const
{
	++SoundsAsked;
	LastSound = Name;
	if (UBSUISettings::Get()->QuietSounds.Contains(Name))
	{
		return;
	}
	// A name the sound lane's data does not have yet is skipped quietly (the audio subsystem would call it an error).
	const UBSAudioSubsystem* Audio = UBSAudioSubsystem::Get(this);
	if (Audio && Audio->GetData().Events.Contains(FName(*(TEXT("ui.") + Name.ToString()))))
	{
		UBSAudioSubsystem::PlayInterfaceSound(this, Name);
	}
	else
	{
		++SoundsMissing;
	}
}

bool UBSUISubsystem::IsWindowOpen(FName Window) const
{
	return Window == WindowBag ? Model.bBagOpen
		: Window == WindowMap ? Model.bMapOpen
		: Window == WindowCharacter ? Model.bCharacterOpen
		: Window == WindowMenu ? Model.bMenuOpen
		: Window == WindowSettings ? Model.bSettingsOpen
		: Window == WindowLog ? Model.bLogOpen
		: Window == WindowVendor ? Model.bVendorOpen
		: Window == WindowTrainer ? Model.bTrainerOpen
		: Window == WindowSkills ? Model.bSkillsOpen
		: Window == WindowAtlas ? Model.bAtlasOpen
		: false;
}

void UBSUISubsystem::SetWindowOpen(FName Window, bool bOpen)
{
	if (!Root.IsValid())
	{
		return;
	}
	bool* Flag = Window == WindowBag ? &Model.bBagOpen
		: Window == WindowMap ? &Model.bMapOpen
		: Window == WindowCharacter ? &Model.bCharacterOpen
		: Window == WindowMenu ? &Model.bMenuOpen
		: Window == WindowSettings ? &Model.bSettingsOpen
		: Window == WindowLog ? &Model.bLogOpen
		: Window == WindowSkills ? &Model.bSkillsOpen
		: Window == WindowAtlas ? &Model.bAtlasOpen
		: nullptr;
	if (!Flag || *Flag == bOpen)
	{
		return;
	}
	*Flag = bOpen;
	if (Window == WindowMenu || Window == WindowSettings)
	{
		BSQuitWindow::Forget(this);
	}
	// The log, the character window and the skills window share a part of the screen: one at a time.
	if (bOpen && Window == WindowLog)
	{
		Model.bCharacterOpen = false;
		Model.bSkillsOpen = false;
		Model.bAtlasOpen = false;
	}
	else if (bOpen && Window == WindowCharacter)
	{
		Model.bLogOpen = false;
		Model.bSkillsOpen = false;
		Model.bAtlasOpen = false;
	}
	else if (bOpen && Window == WindowSkills)
	{
		Model.bLogOpen = false;
		Model.bCharacterOpen = false;
		Model.bAtlasOpen = false;
	}
	else if (bOpen && Window == WindowAtlas)
	{
		Model.bLogOpen = false;
		Model.bCharacterOpen = false;
		Model.bSkillsOpen = false;
	}
	if (Window == WindowMap)
	{
		PinnedMapMark = NAME_None;   // the map opens and closes with no note pinned
		ResetMapView();              // and at the whole zone
		Model.TravelSign = NAME_None;   // and as the M key opens it (OpenTravelMap makes it the map of a sign afterwards)
		MarksGatheredAt = -1000.0;
	}
	(Window == WindowBag ? Model.BagChanged : Window == WindowMap ? Model.MapChanged : Window == WindowCharacter ? Model.CharacterChanged
		: Window == WindowLog ? Model.LogChanged : Window == WindowSkills ? Model.SkillsChanged : Window == WindowAtlas ? Model.AtlasChanged : Model.MenuChanged) = Model.Now;
	// The settings open from the menu and go back to it; the two are never open together. A key the Controls tab
	// waits for is given up when they close.
	if (Window == WindowSettings && !bOpen)
	{
		if (UBSKeyMap* Keys = UBSKeyMap::Get(this))
		{
			Keys->CancelCapture();
		}
	}
	if (Window == WindowSettings)
	{
		// From the title the settings go back to the title, not to the menu.
		Model.bMenuOpen = !bOpen && !Model.bTitle;
	}
	else if (Window == WindowMenu && bOpen)
	{
		Model.bSettingsOpen = false;
	}
	PlaySound(bOpen ? TEXT("window_open") : TEXT("window_close"));
	if (UBSUISettings::Get()->bDebugLog)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: window %s %s (bag %d, map %d, character %d, menu %d, settings %d)"), *Window.ToString(), bOpen ? TEXT("opens") : TEXT("closes"),
			Model.bBagOpen ? 1 : 0, Model.bMapOpen ? 1 : 0, Model.bCharacterOpen ? 1 : 0, Model.bMenuOpen ? 1 : 0, Model.bSettingsOpen ? 1 : 0);
	}
	UpdateEscapeKey();
}

void UBSUISubsystem::OpenAtlas(int32 Page)
{
	if (!Root.IsValid())
	{
		return;
	}
	Model.AtlasPage = FMath::Clamp(Page, 0, 5);
	if (!Model.bAtlasOpen)
	{
		SetWindowOpen(TEXT("atlas"), true);
	}
}

void UBSUISubsystem::SetMailOpen(bool bOpen)
{
	if (!Root.IsValid() || Model.bMailOpen == bOpen)
	{
		return;
	}
	Model.bMailOpen = bOpen;
	Model.MailChanged = Model.Now;
	PlaySound(bOpen ? TEXT("window_open") : TEXT("window_close"));
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: mail %s"), bOpen ? TEXT("opens") : TEXT("closes"));
	UpdateEscapeKey();
}

void UBSUISubsystem::SetSettingsTab(int32 Tab)
{
	// General, Graphics, Controls. A key the Controls tab waits for is given up when the tab is left.
	Model.SettingsTab = FMath::Clamp(Tab, 0, 2);
	if (Model.SettingsTab != 2)
	{
		if (UBSKeyMap* Keys = UBSKeyMap::Get(this))
		{
			Keys->CancelCapture();
		}
	}
}

bool UBSUISubsystem::OpenPictures(FName ItemId)
{
	const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
	const FBSItemSpec* Spec = Items ? Items->FindItem(ItemId) : nullptr;
	if (!Spec || Spec->Pictures.Num() == 0)
	{
		return false;
	}
	const bool bWas = Model.PicturesItem == ItemId;
	Model.PicturesItem = ItemId;
	Model.PicturesChanged = Model.Now;
	if (!bWas)
	{
		PlaySound(TEXT("window_open"));
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: %s opens: %d pictures"), *ItemId.ToString(), Spec->Pictures.Num());
	}
	UpdateEscapeKey();
	return true;
}

void UBSUISubsystem::ClosePictures()
{
	if (Model.PicturesItem.IsNone())
	{
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: %s is put away"), *Model.PicturesItem.ToString());
	Model.PicturesItem = NAME_None;
	Model.PicturesChanged = Model.Now;
	PlaySound(TEXT("window_close"));
	UpdateEscapeKey();
}

bool UBSUISubsystem::CloseTopWindow()
{
	// From the top down: the question before leaving and the settings (both back to the menu), the menu, the menu on a
	// player, a person's quest window, the map, the log, the character window, the bag. (The menu on a player is never open
	// under the game's menu: UBSUIGroupPanel::Look closes it.)
	if (BSQuitWindow::IsOpen(this))
	{
		BSQuitWindow::Close(this);
		return true;
	}
	if (UBSUIGroupPanel* Group = UBSUIGroupPanel::Get(this); Group && Group->IsMenuOpen())
	{
		Group->CloseMenu();
		return true;
	}
	if (UBSP2PTradeSubsystem* P2P = UBSP2PTradeSubsystem::Get(this))
	{
		if (P2P->GetClientView().bActive)
		{
			P2P->SendCancel();
			return true;
		}
		if (P2P->GetClientView().bHasInvite)
		{
			P2P->SendDecline();
			return true;
		}
	}
	if (UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(this); Guilds && Guilds->GetClientView().bHasInvite)
	{
		Guilds->SendDecline();
		return true;
	}
	for (const FName Window : { WindowSettings, WindowMenu })
	{
		if (IsWindowOpen(Window))
		{
			SetWindowOpen(Window, false);
			return true;
		}
	}
	if (bMarketOpen && !Model.bMapOpen)
	{
		ShowMarket(false);
		return true;
	}
	if (CloseQuestDialog())
	{
		return true;
	}
	if (Model.bGuildOpen)
	{
		CloseGuild();
		return true;
	}
	if (Model.bMountChoice)
	{
		if (UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(this))
		{
			Quests->CloseMountChoice();
			return true;
		}
	}
	if (Model.bBoardOpen)
	{
		if (UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(this))
		{
			Quests->CloseBoard();
			return true;
		}
	}
	if (Model.bDemonOpen)
	{
		// The pentagram's question marks close; the reward's choice does not (it is chosen, demon-001).
		UBSDemonSubsystem* Demon = UBSDemonSubsystem::Get(this);
		if (Demon && Demon->IsRiddleOpen())
		{
			Demon->CloseRiddle();
			return true;
		}
	}
	if (Model.bVendorOpen || Model.bTrainerOpen)
	{
		CloseShop(true);
		return true;
	}
	if (!Model.PicturesItem.IsNone() && !Model.bMapOpen)
	{
		ClosePictures();
		return true;
	}
	if (Model.bMailOpen)
	{
		SetMailOpen(false);
		return true;
	}
	for (const FName Window : { WindowMap, WindowAtlas, WindowLog, WindowSkills, WindowCharacter, WindowBag })
	{
		if (IsWindowOpen(Window))
		{
			SetWindowOpen(Window, false);
			return true;
		}
	}
	return false;
}

void UBSUISubsystem::OnKeyCharacter()
{
	if (!Model.bMenuOpen && !Model.bSettingsOpen)
	{
		SetWindowOpen(WindowCharacter, !Model.bCharacterOpen);
	}
}

void UBSUISubsystem::OnKeyLog()
{
	if (!Model.bMenuOpen && !Model.bSettingsOpen)
	{
		SetWindowOpen(WindowLog, !Model.bLogOpen);
	}
}

void UBSUISubsystem::QuitGame()
{
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the player leaves the game from the menu"));
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	if (Save && Save->IsInWorld())
	{
		Save->SaveNow(TEXT("leaving by the menu"));
	}
	if (APlayerController* Controller = BoundController.Get())
	{
		Controller->ConsoleCommand(TEXT("quit"));
	}
}

void UBSUISubsystem::GiveMoney(int32 Silver)
{
	if (Silver == 0)
	{
		return;
	}
	Bag.AddMoney(Silver);
	if (Silver > 0)
	{
		AddChatLine(BSFMT("You receive {Price}.", FBSPrice::Amount(Silver)), TEXT("chat.loot"), false);
		PlaySound(TEXT("coins"));
	}
}

void UBSUISubsystem::BuildCharacterSheet(FBSUICharacterSheet& Out) const
{
	Out = FBSUICharacterSheet();
	const ACharacter* Hero = GetHero();
	if (!Hero)
	{
		return;
	}
	const FBSHeroIdentity& Who = Cast<IBSHeroPawn>(Hero)->GetIdentity();
	// With the title he has earned, as the design writes it ("Saelis the Windborne", "Lamplighter Saelis").
	const UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(this);
	Out.Name = Quests ? Quests->GetTitledName(Model.Player.Name) : Model.Player.Name;
	Out.Portrait = Model.Player.Portrait;
	Out.Line = BSFMT("Level {Level} {Race} {Class}", { TEXT("Level"), Model.Player.Level }, { TEXT("Race"), Words(Who.RaceId.ToString()) }, { TEXT("Class"), Model.Player.ClassName }).Replace(TEXT("  "), TEXT(" "));
	const FClassInfo* Class = ClassInfo.Find(Who.ClassId);
	if (Class)
	{
		Out.Role = Sentence(FBSText::Tr(Class->Role));
		Out.Description = Class->Description;
	}

	// What he wears and wields: the inventory's places in its own order, empty ones too. The two hands always; every
	// other place only while the design has something worn there (since the swap of the heroes, armour-swap-light-001,
	// nothing is worn on the wrists or as a tabard; there is no head place since armour-swap-001) or he wears something in it.
	const UBSInventoryComponent* Inventory = Bag.GetSource();
	if (Inventory)
	{
		const UBSItemSubsystem* ItemDesign = UBSItemSubsystem::Get(this);
		TArray<FBSWornPiece> Worn;
		Inventory->GetWornPieces(Worn);
		for (const FBSWornPiece& Piece : Worn)
		{
			if (Piece.Slot > EBSEquipSlot::OffHand && Piece.ItemId.IsNone() && !(ItemDesign && ItemDesign->IsSlotUsed(Piece.Slot)))
			{
				continue;
			}
			FBSUIGearRow Row;
			Row.WornSlot = Piece.Slot;
			Row.Slot = EquipSlotShown(Piece.Slot);
			if (!Piece.ItemId.IsNone())
			{
				const FBSUIItem* Item = Bag.FindItem(Piece.ItemId);
				Row.ItemId = Piece.ItemId;
				Row.Name = Item ? Item->Name : Piece.ItemId.ToString();
				Row.Icon = Item ? Item->Icon : FName(TEXT("icon_ui_bag"));
			}
			Out.Gear.Add(Row);
		}
	}
	else
	{
		// No inventory (a hero the game has not made a unit of combat): what the body carries, by the gear lane's list.
		TArray<FBSCarriedPiece> Carried;
		Cast<IBSHeroPawn>(Hero)->GetCarriedGear(Carried);
		for (const FBSCarriedPiece& Piece : Carried)
		{
			const FBSUIItem* Item = Piece.ItemId.IsNone() ? nullptr : Bag.FindItem(Piece.ItemId);
			if (!Item || Piece.Slot == EBSGearSlot::Worn)
			{
				continue;
			}
			FBSUIGearRow Row;
			Row.WornSlot = Piece.Slot == EBSGearSlot::MainHand ? EBSEquipSlot::MainHand : EBSEquipSlot::OffHand;
			Row.Slot = EquipSlotShown(Row.WornSlot);
			Row.ItemId = Piece.ItemId;
			Row.Name = Item->Name;
			Row.Icon = Item->Icon;
			Out.Gear.Add(Row);
		}
	}

	// His numbers: combat's where combat has them.
	Out.Numbers.Add(TPair<FString, FString>(BSLOC("Health"), FString::Printf(TEXT("%d / %d"), FMath::RoundToInt32(Model.Player.Health), FMath::RoundToInt32(Model.Player.MaxHealth))));
	if (const UBSCombatComponent* Player = BoundPlayerCombat.Get())
	{
		const int32 Next = Player->GetExperienceForNextLevel();
		Out.Numbers.Add(TPair<FString, FString>(BSLOC("Experience"), Next > 0 ? BSFMT("{Experience} of {Next}", { TEXT("Experience"), Player->GetExperience() }, { TEXT("Next"), Next }) : FString(BSLOC("The last level"))));
		Out.ExperienceShare = Next > 0 ? FMath::Clamp(static_cast<float>(Player->GetExperience()) / static_cast<float>(Next), 0.f, 1.f) : 1.f;
	}
	if (Inventory)
	{
		// What is in his hands decides how hard he hits and heals: the design's numbers with a tier 1 weapon.
		Out.Numbers.Add(TPair<FString, FString>(BSLOC("Blows and heals"), FString::Printf(TEXT("%d%%"), FMath::RoundToInt32(Inventory->GetWeaponPower() * 100.f))));
	}
	Out.Numbers.Add(TPair<FString, FString>(BSLOC("Silver"), FString::FromInt(Bag.GetMoney())));
}

void UBSUISubsystem::OnKeyBag()
{
	ToggleBag();
}

void UBSUISubsystem::OnKeyMap()
{
	ToggleMap();
}

void UBSUISubsystem::ShowMarket(bool bOpen, const FString& Search)
{
	auto* Trade = UBSP2PTradeSubsystem::Get(this);
	bMarketOpen = bOpen && Trade;
	if (bMarketOpen)
	{
		MarketSearch = Search.TrimStartAndEnd().Left(48);
		++MarketOpening;
		Trade->MarketRequest(UBSP2PTradeSubsystem::EMarket::Browse);
	}
	UpdateEscapeKey();
}

void UBSUISubsystem::UpdateEscapeKey()
{
	// While a window is open Escape is the interface's alone: it closes the window and must not also clear
	// combat's target. The interface's keys go to the top of the controller's stack and take the key; with no
	// window open the key is only listened to again.
	APlayerController* Controller = BoundController.Get();
	if (!Controller || !InputComponent)
	{
		return;
	}
	const UBSUIGroupPanel* Group = UBSUIGroupPanel::Get(this);
	const UBSP2PTradeSubsystem* P2P = UBSP2PTradeSubsystem::Get(this);
	const UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(this);
	const bool bAny = bMarketOpen || (Group && Group->IsMenuOpen()) || (P2P && (P2P->GetClientView().bActive || P2P->GetClientView().bHasInvite))
		|| (Guilds && Guilds->GetClientView().bHasInvite)
		|| Model.bBagOpen || Model.bMapOpen || Model.bCharacterOpen || Model.bMenuOpen || Model.bSettingsOpen || Model.bLogOpen || Model.bQuestDialog || Model.bMountChoice || Model.bBoardOpen || Model.bGuildOpen || Model.bDemonOpen
		|| Model.bVendorOpen || Model.bTrainerOpen || Model.bSkillsOpen || Model.bAtlasOpen || Model.bMailOpen || !Model.PicturesItem.IsNone();
	for (FInputKeyBinding& Binding : InputComponent->KeyBindings)
	{
		if (Binding.Chord.Key == EKeys::Escape)
		{
			Binding.bConsumeInput = bAny;
		}
	}
	if (bAny)
	{
		Controller->PopInputComponent(InputComponent);
		Controller->PushInputComponent(InputComponent);
	}
}

void UBSUISubsystem::QueueToast(const FString& Title, const FString& Line, FName Icon, float Seconds, FName Quality)
{
	if (Model.Now - Model.ToastStart >= Model.ToastSeconds && ToastQueue.Num() == 0)
	{
		ShowToastWithQuality(Title, Line, Icon, Seconds, Quality);
		return;
	}
	if (ToastQueue.Num() < 8)
	{
		ToastQueue.Add({ Title, Line, Icon, Seconds, Quality });
	}
}

void UBSUISubsystem::QueueLootToast(const FString& Line, FName Icon, FName Quality)
{
	const UBSUISettings* Config = UBSUISettings::Get();
	const int32 MostRows = FMath::Clamp(Config->LootToastRows, 1, 4);
	const FBSUIModel::FToastRow Row{ Line, Icon, Quality };
	// It joins the loot toast that came up a moment ago, if nothing waits behind that one and it has room.
	// The moment is from when its first thing was received, though it came up later (it waited behind another toast).
	if (ToastQueue.Num() == 0 && !bToastHeld && Model.bToastLoot && !Model.ToastTitle.IsEmpty() && Model.Now - ToastMadeAt <= Config->LootToastJoinSeconds
		&& Model.Now - Model.ToastStart < Model.ToastSeconds && 1 + Model.ToastMore.Num() < MostRows)
	{
		Model.ToastMore.Add(Row);
		Model.ToastSeconds += Config->LootToastRowSeconds;
		return;
	}
	// Or the last one waiting, if it was made a moment ago.
	if (ToastQueue.Num() > 0)
	{
		FQueuedToast& Last = ToastQueue.Last();
		if (Last.bLoot && Model.Now - Last.At <= Config->LootToastJoinSeconds && 1 + Last.More.Num() < MostRows)
		{
			Last.More.Add(Row);
			Last.Seconds += Config->LootToastRowSeconds;
			return;
		}
	}
	FQueuedToast Toast;
	Toast.Title = BSLOC("You receive");
	Toast.Line = Line;
	Toast.Icon = Icon;
	Toast.Seconds = Config->LootToastSeconds;
	Toast.Quality = Quality;
	Toast.bLoot = true;
	Toast.At = Model.Now;
	if (Model.Now - Model.ToastStart >= Model.ToastSeconds && ToastQueue.Num() == 0)
	{
		ShowToastEntry(Toast);
		return;
	}
	if (ToastQueue.Num() < 8)
	{
		ToastQueue.Add(Toast);
	}
}

void UBSUISubsystem::GiveItem(FName ItemId, int32 Count)
{
	if (ItemId.IsNone() || Count <= 0)
	{
		return;
	}
	if (UBSInventoryComponent* Inventory = Bag.GetSource())
	{
		Inventory->AddItem(ItemId, Count, EBSItemWhy::Other);   // HandleBagItemAdded writes the line and the toast
		return;
	}
	const FBSUIItem* Item = Bag.FindItem(ItemId);
	const FString Name = ItemName(ItemId);
	int32 Slot = INDEX_NONE;
	const int32 Left = Bag.AddItem(ItemId, Count, Slot);
	const int32 Taken = Count - Left;
	if (Taken > 0)
	{
		const FString What = Taken > 1 ? BSFMT("{Item} x{Count}", { TEXT("Item"), Name }, { TEXT("Count"), Taken }) : Name;
		AddChatLine(Taken > 1 ? BSFMT("You receive: {Item} x{Count}.", { TEXT("Item"), Name }, { TEXT("Count"), Taken }) : BSFMT("You receive: {Item}.", { TEXT("Item"), Name }), TEXT("chat.loot"), false);
		QueueLootToast(What, Item ? Item->Icon : FName(TEXT("icon_ui_bag")), Item ? Item->QualityToken : NAME_None);
	}
	if (Left > 0)
	{
		ShowError(BSLOC("Your bag is full"));
		AddChatLine(BSFMT("Your bag is full: {Item} is left behind.", { TEXT("Item"), Name }), TEXT("chat.error"), false);
	}
}

void UBSUISubsystem::BindInventory()
{
	// Asked every frame, like the player's combat component: no event can be missed, and a new hero's bag is found.
	const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
	UBSInventoryComponent* Inventory = Items ? Items->GetPlayerInventory() : nullptr;
	if (Inventory == BoundInventory.Get())
	{
		return;
	}
	if (UBSInventoryComponent* Old = BoundInventory.Get())
	{
		Old->OnBagChanged.RemoveDynamic(this, &UBSUISubsystem::HandleBagChanged);
		Old->OnMoneyChanged.RemoveDynamic(this, &UBSUISubsystem::HandleBagMoney);
		Old->OnItemAdded.RemoveDynamic(this, &UBSUISubsystem::HandleBagItemAdded);
		Old->OnBagFull.RemoveDynamic(this, &UBSUISubsystem::HandleBagFull);
	}
	BoundInventory = Inventory;
	Bag.SetSource(Inventory);
	if (Inventory)
	{
		Inventory->OnBagChanged.AddDynamic(this, &UBSUISubsystem::HandleBagChanged);
		Inventory->OnMoneyChanged.AddDynamic(this, &UBSUISubsystem::HandleBagMoney);
		Inventory->OnItemAdded.AddDynamic(this, &UBSUISubsystem::HandleBagItemAdded);
		Inventory->OnBagFull.AddDynamic(this, &UBSUISubsystem::HandleBagFull);
	}
}

void UBSUISubsystem::HandleBagChanged()
{
	Bag.Mirror();
}

void UBSUISubsystem::HandleBagMoney(int32 Silver, int32 Change)
{
	Bag.Mirror();
}

void UBSUISubsystem::HandleBagItemAdded(FName ItemId, int32 Count, int32 Slot, EBSItemWhy Why)
{
	Bag.Mirror();
	// The first thing in the bag, however it came: which key opens it.
	ShowHelp(TEXT("bag"), BSFMT("Something for your bag. Press {Key} to open it.", UBSKeyMap::Arg(this, TEXT("Key"), EBSKey::Bag)), 8.f);
	// The first bag in the bag (the Traveller's Pack): it gives room only when it is opened there.
	const UBSItemSubsystem* ItemData = UBSItemSubsystem::Get(this);
	const FBSItemSpec* Added = ItemData ? ItemData->FindItem(ItemId) : nullptr;
	if (Added && Added->BagSlots > 0)
	{
		ShowHelp(TEXT("pack"), BSFMT("A pack for more room. Right click it in your bag to open it: {Slots} more slots.", { TEXT("Slots"), Added->BagSlots }), 10.f);
	}
	if (Why == EBSItemWhy::Quest || Why == EBSItemWhy::Bought)
	{
		return;   // the quests write their own line, and so does a purchase (HandleTraded)
	}
	const FBSUIItem* Item = Bag.FindItem(ItemId);
	const FString Name = ItemName(ItemId);
	const FString What = Count > 1 ? BSFMT("{Item} x{Count}", { TEXT("Item"), Name }, { TEXT("Count"), Count }) : Name;
	AddChatLine(Count > 1 ? BSFMT("You receive: {Item} x{Count}.", { TEXT("Item"), Name }, { TEXT("Count"), Count }) : BSFMT("You receive: {Item}.", { TEXT("Item"), Name }), TEXT("chat.loot"), false);
	QueueLootToast(What, Item ? Item->Icon : FName(TEXT("icon_ui_bag")), Item ? Item->QualityToken : NAME_None);
}

void UBSUISubsystem::HandleBagFull(FName ItemId, int32 Waiting)
{
	ShowError(BSLOC("Your bag is full"));
	AddChatLine(BSFMT("Your bag is full: {Item} waits until there is room.", { TEXT("Item"), ItemName(ItemId) }), TEXT("chat.error"), false);
}

void UBSUISubsystem::UseBagSlot(int32 Slot)
{
	UBSInventoryComponent* Inventory = Bag.GetSource();
	if (!Inventory)
	{
		ShowError(BSLOC("You cannot use that yet"));
		return;
	}
	if (Model.bVendorOpen && IsPartVisible(WindowVendor))
	{
		// One piece; the whole stack is the right button held (BeginSellHold, BSUIActionBar.cpp).
		SellBagSlot(Slot, 1);
		return;
	}
	const EBSItemResult Result = Inventory->UseSlot(Slot);
	if (Result != EBSItemResult::Done)
	{
		ShowError(UBSInventoryComponent::ResultText(Result));
	}
}

FVector2f UBSUISubsystem::GetPointerAbsolute() const
{
	if (bPointerOverride)
	{
		return PointerOverride;
	}
	if (!FSlateApplication::IsInitialized())
	{
		return FVector2f(-100000.f, -100000.f);
	}
	// A pointer that has not moved since the game began is parked, not pointing: it lights nothing and brings
	// no tooltip up until a hand moves it.
	const FVector2f Cursor(FSlateApplication::Get().GetCursorPos());
	if (!bPointerSeen)
	{
		bPointerSeen = true;
		PointerAtStart = Cursor;
	}
	if (!bPointerMoved)
	{
		if (FVector2f::DistSquared(Cursor, PointerAtStart) < 9.f)
		{
			return FVector2f(-100000.f, -100000.f);
		}
		bPointerMoved = true;
	}
	return Cursor;
}

void UBSUISubsystem::OfferTooltip(const FBSUITooltip& Tip) const
{
	if (Tip.Key != TipKey)
	{
		TipKey = Tip.Key;
		TipSince = Model.Now;
	}
	OfferedTip = Tip;
	bTipOffered = true;
}

void UBSUISubsystem::OfferTooltipAt(const FBSUITooltip& Tip, int32 Side, const FBox2f& Anchor) const
{
	OfferTooltip(Tip);
	OfferedTip.Side = Side;
	OfferedTip.Anchor = Anchor;
}

void UBSUISubsystem::NoteDrawn(FName What, FName Piece) const
{
	const FName* Was = DrawnPieces.Find(What);
	if (!Was || *Was != Piece)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: %s is drawn as %s"), *What.ToString(), Piece.IsNone() ? TEXT("none (the name in letters, or no mark)") : *Piece.ToString());
		DrawnPieces.Add(What, Piece);
	}
}

FName UBSUISubsystem::GetDrawn(FName What) const
{
	const FName* Found = DrawnPieces.Find(What);
	return Found ? (Found->IsNone() ? FName(TEXT("none")) : *Found) : FName(TEXT("never"));
}

const FBSUITooltip* UBSUISubsystem::GetTooltip() const
{
	if (!bTipOffered || Model.Now - TipSince < UBSUISettings::Get()->TooltipDelay)
	{
		return nullptr;
	}
	return &OfferedTip;
}

bool UBSUISubsystem::BuildMountTooltip(FBSUITooltip& Out) const
{
	const ACharacter* Hero = GetHero();
	if (!Hero)
	{
		return false;
	}
	// The mount under the hero, or the one the key calls.
	const UBSMountComponent* Mount = GetHeroMount(Hero);
	const UBSGameSettings* Game = UBSGameSettings::Get();
	const FBSMountSpec* Spec = Mount->HasMount() ? &Mount->GetSpec() : Game->FindMount(Mount->GetOwnMountId());
	Out.Key = TEXT("mount");
	Out.Title = Spec ? Spec->DisplayName.ToString() : FString(BSLOC("Mount"));
	if (Out.Title.IsEmpty() && Spec)
	{
		Out.Title = Spec->Id.ToString();
	}
	Out.Add(Mount->HasMount() ? BSFMT("Click or press {Key} to get off.", UBSKeyMap::Arg(this, TEXT("Key"), EBSKey::Mount)) : (Mount->MayPlayerRide() || Mount->GetNotYetText().IsEmpty()) ? BSFMT("Click or press {Key} to ride.", UBSKeyMap::Arg(this, TEXT("Key"), EBSKey::Mount)) : Mount->GetNotYetText(), TEXT("ivory.dim"));
	return true;
}

bool UBSUISubsystem::BuildExperienceTooltip(FBSUITooltip& Out) const
{
	const UBSCombatComponent* Player = BoundPlayerCombat.Get();
	if (!Player)
	{
		return false;
	}
	// The experience bar: how far to the next level.
	const int32 Level = Player->GetLevel();
	const int32 Need = Player->GetExperienceForNextLevel();
	Out.Key = TEXT("experience");
	Out.Title = BSLOC("Experience");
	if (Player->GetClassId() == TEXT("cl_mage") && GetWorld()->GetNetMode() == NM_Client && ABSGameState::Rule(this, TEXT("mana"), 0))
	{
		const auto* Controller = GetWorld()->GetFirstPlayerController();
		if (const auto* Owner = Controller ? Controller->GetPlayerState<ABSPlayerState>() : nullptr)
			Out.AddStrong(FString::Printf(TEXT("Mana  %d / 100"), FMath::FloorToInt(Owner->SpellMana)));
	}
	if (Need > 0)
	{
		Out.AddStrong(BSFMT("{Experience} / {Need} to level {Next}", { TEXT("Experience"), Player->GetExperience() }, { TEXT("Need"), Need }, { TEXT("Next"), Level + 1 }));
		Out.Fact(TEXT("xp.now"), static_cast<float>(Player->GetExperience()));
		Out.Fact(TEXT("xp.need"), static_cast<float>(Need));
		if (ABSGameState::Rule(this, TEXT("rest_enabled"), 0) && ABSGameState::Rule(this, TEXT("rest_hud"), 1))
		{
			const auto* PC = GetWorld()->GetFirstPlayerController();
			const auto* State = PC ? PC->GetPlayerState<ABSPlayerState>() : nullptr;
			if (State && State->RestedBonus > 0)
			{
				Out.AddStrong(FString::Printf(TEXT("Rested XP  +%d"), State->RestedBonus));
				Out.Fact(TEXT("xp.rested"), float(State->RestedBonus));
			}
		}
	}
	else
	{
		Out.AddStrong(BSFMT("Level {Level}: the last level.", { TEXT("Level"), Level }));
	}
	Out.Fact(TEXT("xp.level"), static_cast<float>(Level));
	Out.Section();
	Out.Add(BSLOC("Quests teach the most. A kill teaches more from a creature above your level, less from one below, and almost nothing from one far below."), TEXT("ivory.dim"));
	return true;
}

void UBSUISubsystem::LogWindowState() const
{
	FString Contents;
	for (int32 Index = 0; Index < Bag.GetSlots().Num(); ++Index)
	{
		const FBSUIBagSlot& Slot = Bag.GetSlots()[Index];
		if (!Slot.ItemId.IsNone())
		{
			Contents += FString::Printf(TEXT("%d=%s x%d "), Index + 1, *Slot.ItemId.ToString(), Slot.Count);
		}
	}
	auto OpenWord = [](bool bOpen) { return bOpen ? TEXT("open") : TEXT("closed"); };
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: windows: bag %s, map %s, character %s, log %s, menu %s, settings %s; the bag holds %d of %d slots: %s; %d silver; toasts waiting %d"),
		OpenWord(Model.bBagOpen), OpenWord(Model.bMapOpen), OpenWord(Model.bCharacterOpen), OpenWord(Model.bLogOpen), OpenWord(Model.bMenuOpen), OpenWord(Model.bSettingsOpen),
		Bag.UsedSlots(), Bag.GetSlotCount(), Contents.IsEmpty() ? TEXT("nothing") : *Contents, Bag.GetMoney(), ToastQueue.Num());
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: mail %s"), OpenWord(Model.bMailOpen));
	LogTradeState();
	{
		FBSUICharacterSheet Sheet;
		BuildCharacterSheet(Sheet);
		FString Gear;
		for (const FBSUIGearRow& Row : Sheet.Gear)
		{
			if (Row.ItemId.IsNone() && Row.Name.IsEmpty())
			{
				continue;   // an empty place
			}
			Gear +=FString::Printf(TEXT("%s%s: %s%s"), Gear.IsEmpty() ? TEXT("") : TEXT(", "), *Row.Slot, *Row.Name, Row.ItemId.IsNone() ? TEXT(" (not an item of the design)") : TEXT(""));
		}
		FString Numbers;
		for (const TPair<FString, FString>& Number : Sheet.Numbers)
		{
			Numbers += FString::Printf(TEXT("%s%s %s"), Numbers.IsEmpty() ? TEXT("") : TEXT(", "), *Number.Key, *Number.Value);
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: character: '%s', '%s', portrait %s; carries %s; %s"), *Sheet.Name, *Sheet.Line, *Sheet.Portrait.ToString(),
			Gear.IsEmpty() ? TEXT("nothing") : *Gear, *Numbers);
	}
	if (const UBSAudioSubsystem* Audio = UBSAudioSubsystem::Get(this))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: settings: interface size %.2f; sound master %.2f, music %.2f, ambience %.2f, effects %.2f, interface %.2f; camera shake %s, hit pause %s; first-time help %s"), GetInterfaceScale(),
			Audio->GetUserVolume(EBSAudioClass::Master), Audio->GetUserVolume(EBSAudioClass::Music), Audio->GetUserVolume(EBSAudioClass::Ambience),
			Audio->GetUserVolume(EBSAudioClass::Effects), Audio->GetUserVolume(EBSAudioClass::Interface),
			UBSEffectsSubsystem::IsCameraShakeOn() ? TEXT("on") : TEXT("off"), UBSEffectsSubsystem::IsHitHoldOn() ? TEXT("on") : TEXT("off"), IsHelpOn() ? TEXT("on") : TEXT("off"));
	}
	{
		const UBSGraphicsSubsystem* Graphics = UBSGraphicsSubsystem::Get(this);
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: settings' tab: %s; graphics: %s"), Model.SettingsTab == 2 ? TEXT("controls") : Model.SettingsTab == 1 ? TEXT("graphics") : TEXT("general"),
			Graphics ? *Graphics->Describe() : TEXT("no graphics subsystem"));
	}
	if (Style.IsValid())
	{
		// Where the arrow stands on the map's picture, and the nearest name of the design: is the hero where the map says?
		const FBox2f Part = Style->Group(TEXT("win.map")).Part(TEXT("map"));
		const FVector2f Size = Part.GetSize();
		const FVector2f Arrow = WorldToMapUV(FVector2f(static_cast<float>(Model.HeroLocation.X), static_cast<float>(Model.HeroLocation.Y)), true) * Size;
		const FMapLabel* Nearest = nullptr;
		const FMapLabel* NearestWritten = nullptr;
		float Best = TNumericLimits<float>::Max();
		float BestWritten = TNumericLimits<float>::Max();
		for (const FMapLabel& Label : MapLabels)
		{
			const float Distance = FVector2f::Distance(WorldToMapUV(Label.World, false) * Size, Arrow);
			if (Label.Rank != 2 && Distance < Best)
			{
				Best = Distance;
				Nearest = &Label;
			}
			if (Label.Rank == 1 && Distance < BestWritten)
			{
				BestWritten = Distance;
				NearestWritten = &Label;
			}
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: map: the arrow at %.0f, %.0f of the picture's %.0f x %.0f design pixels (hero at %.0f, %.0f); nearest place '%s' %.0f px from it; nearest written name '%s' %.0f px"),
			Arrow.X, Arrow.Y, Size.X, Size.Y, Model.HeroLocation.X + DebugMapOffset.X, Model.HeroLocation.Y + DebugMapOffset.Y,
			Nearest ? *Nearest->Text : TEXT("none"), Nearest ? Best : 0.f, NearestWritten ? *NearestWritten->Text : TEXT("none"), NearestWritten ? BestWritten : 0.f);
		// The big map's view (task hud-001): the zoom shown and asked for, and the part of the whole picture in view.
		const FMapView View = GetMapView();
		const FVector2f ShownMin = View.ToUV(FVector2f(0.f, 0.f));
		const FVector2f ShownMax = View.ToUV(FVector2f(1.f, 1.f));
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: map view: zoom %.3f (asked %.3f, largest %.2f); the middle at %.4f, %.4f of the whole picture; in view %.4f to %.4f across, %.4f to %.4f down; \"Whole map\" %s"),
			View.Zoom, MapZoomTo, Settings ? Settings->MapZoomMax : 0.f, View.Centre.X, View.Centre.Y, ShownMin.X, ShownMax.X, ShownMin.Y, ShownMax.Y, IsMapZoomed() ? TEXT("shown") : TEXT("hidden"));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: sounds asked for %d, the last '%s'; %d of them not in the sound data"), SoundsAsked, *LastSound.ToString(), SoundsMissing);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: tooltip: %s"), bLastTip ? *FString::Printf(TEXT("'%s' with %d lines"), *LastTipTitle, LastTipLines) : TEXT("none"));
}
