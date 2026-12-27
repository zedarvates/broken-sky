#include "BSUISubsystem.h"
#include "Net/BSOdycerIsolation.h"
#include "BSBodyStance.h"
#include "BSUIIcons.h"
#include "BSUICost.h"
#include "BSText.h"
#include "BSSaveSubsystem.h"
#include "BSAIPlayerSubsystem.h"
#include "BSChatSubsystem.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSGameSettings.h"
#include "BSGlideComponent.h"
#include "BSHeroCharacter.h"
#include "BSQuestSubsystem.h"
#include "BSItemSubsystem.h"
#include "BSLoadingSettings.h"
#include "BSLoadingSubsystem.h"
#include "BSNet.h"
#include "BSNetGuild.h"
#include "BSNetP2PTrade.h"
#include "BSNpcCharacter.h"
#include "BSNpcSubsystem.h"
#include "BSUICheats.h"
#include "BSUINews.h"
#include "BSUIGroupPanel.h"
#include "BSUIPartyLines.h"
#include "BSUISettings.h"
#include "BSUIStyle.h"
#include "BSSwimComponent.h"
#include "BrokenSky.h"
#include "SBSHud.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/ObjectKey.h"
#include <algorithm>
#include "BSKeyMap.h"

namespace
{
	TSharedPtr<FJsonObject> ReadDataFile(const TCHAR* Name)
	{
		const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data"), Name);
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			return nullptr;
		}
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Root))
		{
			return nullptr;
		}
		return Root;
	}

	/**
	 * A part of a unit (his combat, his mount), kept once it is found. The plates ask for both for every body in every
	 * frame, and the engine looks through all of a body's parts each time: some thirty for a dressed hero. A part that
	 * is gone is looked for again, and so is one that was never there. Game thread only.
	 */
	template <typename PartType>
	PartType* PartOfUnit(const AActor* Unit)
	{
		if (!Unit)
		{
			return nullptr;
		}
		static TMap<TObjectKey<AActor>, TWeakObjectPtr<PartType>> Known;
		if (const TWeakObjectPtr<PartType>* Found = Known.Find(Unit))
		{
			if (PartType* Part = Found->Get())
			{
				return Part;
			}
		}
		PartType* Part = Unit->FindComponentByClass<PartType>();
		if (Part)
		{
			if (Known.Num() >= 1024)
			{
				Known.Reset();      // units that are gone leave their rows behind
			}
			Known.Add(Unit, Part);
		}
		return Part;
	}

	/**
	 * A fallen body's name comes down with it (task bag-001, the judge's look at lane online's two-window film: a
	 * fallen hero's name stood at standing height). The plate goes to OverBones over the body's highest bone and over
	 * the middle of its bones, as the death clip lays it down (a body lies beside where it stood), never higher than
	 * where it stood: heroes, creatures and people alike, alone or online (a joined client's combat component says who
	 * is down). OverBones keeps the sight test's head point (UBSUISettings::NameplateSightDrop under it) over the ground.
	 */
	void LowerPlateOfFallen(FBSUIPlate& Plate, double OverBones)
	{
		const AActor* Unit = Plate.Actor.Get();
		const UBSCombatComponent* Combat = PartOfUnit<UBSCombatComponent>(Unit);
		if (!Combat || !Combat->IsDead())
		{
			return;
		}
		const ACharacter* Character = Cast<ACharacter>(Unit);
		const USkeletalMeshComponent* Mesh = Character ? Character->GetMesh() : Unit->FindComponentByClass<USkeletalMeshComponent>();
		if (!Mesh)
		{
			return;
		}
		// The pose as it is, not a copy of it (the judge's read, bag-001).
		const TArray<FTransform>& Bones = Mesh->GetComponentSpaceTransforms();
		if (Bones.Num() == 0)
		{
			return;
		}
		const FTransform& ToWorld = Mesh->GetComponentTransform();
		FBox Body(ForceInit);
		for (const FTransform& Bone : Bones)
		{
			Body += ToWorld.TransformPosition(Bone.GetLocation());
		}
		const FVector Middle = Body.GetCenter();
		Plate.Info.WorldLocation = FVector(Middle.X, Middle.Y, FMath::Min(Plate.Info.WorldLocation.Z, Body.Max.Z + OverBones));
	}

	/** "the Riftway" as "The Riftway". */
	FString Capitalised(const FString& Text)
	{
		FString Result = Text;
		if (Result.Len() > 0)
		{
			Result[0] = FChar::ToUpper(Result[0]);
		}
		return Result;
	}
}

UBSUISubsystem* UBSUISubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSUISubsystem>() : nullptr;
}

bool UBSUISubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UBSUISubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSUISubsystem, STATGROUP_Tickables);
}

void UBSUISubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	UBSUICheats::RegisterWithCheatManagers();
	// The hero gets its name here, before the first tick of anything: combat reads the identity when it makes
	// the hero's unit, and whichever subsystem ticks first must find it named.
	LoadDesignData();
	if (ACharacter* Hero = GetHero())
	{
		EnsureIdentity(Hero);
	}
	// The window losing the keyboard gives up a held key of the bar (HandleAppActive, BSUIActionBar.cpp).
	if (FSlateApplication::IsInitialized() && !AppActiveHandle.IsValid())
	{
		AppActiveHandle = FSlateApplication::Get().OnApplicationActivationStateChanged().AddUObject(this, &UBSUISubsystem::HandleAppActive);
	}
}

void UBSUISubsystem::Deinitialize()
{
	++AccountRequest;
	ClearTitleSecrets();
	if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
	{
		Save->UnregisterSection(this);
	}
	UnregisterBarSave();
	if (AppActiveHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(AppActiveHandle);
	}
	AppActiveHandle.Reset();
	DestroyHud();
	Super::Deinitialize();
}

APlayerController* UBSUISubsystem::GetPlayerController() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetFirstPlayerController() : nullptr;
}

ACharacter* UBSUISubsystem::GetHero() const
{
	const APlayerController* Controller = GetPlayerController();
	return Controller ? IBSHeroPawn::CharacterOf(Controller->GetPawn()) : nullptr;
}

UBSMountComponent* UBSUISubsystem::GetHeroMount(const AActor* Hero) const
{
	if (Hero && Hero == BoundHero.Get() && BoundMount.IsValid())
	{
		return BoundMount.Get();
	}
	return PartOfUnit<UBSMountComponent>(Hero);
}

UBSGlideComponent* UBSUISubsystem::GetHeroGlide(const AActor* Hero) const
{
	if (Hero && Hero == BoundHero.Get() && BoundGlide.IsValid())
	{
		return BoundGlide.Get();
	}
	return Hero ? Hero->FindComponentByClass<UBSGlideComponent>() : nullptr;
}

UBSSwimComponent* UBSUISubsystem::GetHeroSwim(const AActor* Hero) const
{
	if (Hero && Hero == BoundHero.Get() && BoundSwim.IsValid())
	{
		return BoundSwim.Get();
	}
	return Hero ? Hero->FindComponentByClass<UBSSwimComponent>() : nullptr;
}

bool UBSUISubsystem::ShouldHaveHud() const
{
	const UBSUISettings* Config = UBSUISettings::Get();
	const UWorld* World = GetWorld();
	if (!Config->bEnabled || !World || IsRunningDedicatedServer() || !FSlateApplication::IsInitialized() || !GEngine || !GEngine->GameViewport)
	{
		return false;
	}
	FString Map = World->GetMapName();
	Map.RemoveFromStart(World->StreamingLevelsPrefix);
	return !Config->MapsWithoutHud.Contains(Map);
}

// ---------------------------------------------------------------------------------------------- making and unmaking

void UBSUISubsystem::CreateHud()
{
	Settings = UBSUISettings::Get();
	UBSUICheats::RegisterWithCheatManagers();
	LoadDesignData();
	// The interface's section of the save: which lines of first-time help this hero has seen.
	if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
	{
		Save->RegisterSection(this, this, 150);
	}
	// The action bar's layout, a section of its own (BSUIActionBar.cpp).
	RegisterBarSave();

	Style = MakeShared<FBSUIStyle>();
	Style->Load(Settings->bPretendKitMissing);

	Model.Slots.SetNum(12);
	for (int32 Index = 0; Index < 12; ++Index)
	{
		Model.Slots[Index].KeyLabel = KeyLabel(UBSKeyMap::SlotKey(Index), true);
	}
	Model.MountSlot.Icon = TEXT("icon_ui_mount");
	// The keys' labels follow the player's keys (UpdateKeyLabels, BSUIKeys.cpp): H on the mount, the Jump key on the glider.
	Model.MountSlot.KeyLabel = TEXT("H");
	// The glider's slot is locked until the hero has one (UpdateAir).
	Model.GliderSlot.Icon = TEXT("icon_ui_glider");
	Model.GliderSlot.bLocked = true;
	Model.MinimapStep = FMath::Clamp(Settings->MinimapStartStep, 0, FMath::Max(Settings->MinimapZoomSteps.Num() - 1, 0));
	Model.MinimapCmPerPixel = Settings->MinimapZoomSteps.IsValidIndex(Model.MinimapStep) ? Settings->MinimapZoomSteps[Model.MinimapStep] : 60.f;

	SAssignNew(Root, SBSHudRoot, this);
	GEngine->GameViewport->AddViewportWidgetContent(Root.ToSharedRef(), 10);

	UWorld* World = GetWorld();
	if (UBSChatSubsystem* GameChat = UBSChatSubsystem::Get(this))
	{
		// What was said before the window existed, then everything from now on.
		for (const FBSChatMessage& Message : GameChat->GetHistory())
		{
			Chat.AddMessage(Message, World->GetTimeSeconds(), Settings->ChatKeptLines);
		}
		GameChat->OnMessage.AddDynamic(this, &UBSUISubsystem::HandleChatMessage);
		BoundChat = GameChat;
	}
	if (UBSAIPlayerSubsystem* AI = UBSAIPlayerSubsystem::Get(this))
	{
		AI->OnInvite.AddDynamic(this, &UBSUISubsystem::HandleInvite);
		BoundAI = AI;
	}

	// Units that implement the name plate interface: those here already, and each one as it spawns.
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		OnActorSpawned(*It);
	}
	SpawnHandle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this, &UBSUISubsystem::OnActorSpawned));

	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the HUD is up on %s"), *World->GetMapName());
	ApplyCursor();
}

void UBSUISubsystem::DestroyHud()
{
	if (Root.IsValid())
	{
		if (GEngine && GEngine->GameViewport)
		{
			GEngine->GameViewport->RemoveViewportWidgetContent(Root.ToSharedRef());
		}
		Root.Reset();
	}
	if (UBSChatSubsystem* GameChat = BoundChat.Get())
	{
		GameChat->OnMessage.RemoveDynamic(this, &UBSUISubsystem::HandleChatMessage);
	}
	if (UBSAIPlayerSubsystem* AI = BoundAI.Get())
	{
		AI->OnInvite.RemoveDynamic(this, &UBSUISubsystem::HandleInvite);
	}
	UnbindCombat();
	if (UBSMountComponent* Mount = BoundHero.IsValid() ? GetHeroMount(BoundHero.Get()) : nullptr)
	{
		Mount->OnStateChanged.RemoveDynamic(this, &UBSUISubsystem::HandleMountState);
	}
	if (UWorld* World = GetWorld())
	{
		World->RemoveOnActorSpawnedHandler(SpawnHandle);
	}
	if (APlayerController* Controller = BoundController.Get())
	{
		if (InputComponent)
		{
			Controller->PopInputComponent(InputComponent);
		}
	}
	InputComponent = nullptr;
	Style.Reset();
}

void UBSUISubsystem::BindInput(APlayerController* Controller)
{
	// The interface's own keys, on top of the controller's: Enter and slash open the chat, Escape clears the
	// target, the twelve keys of the action bar press their slots. The controller's file is not touched.
	// Enter and slash are the interface's alone, and so are the action bar's twelve keys: since 3 Dec 2026 combat no
	// longer binds 1 to 0 for the player (BSCombatSubsystem::HookPlayer) and the bar's layout alone decides what a key
	// uses (PressSlot, BSUIActionBar.cpp); they are consumed, so nothing below can act on them too. Escape is only
	// listened to: it goes on to the controller.
	// Since controls-001 (5 Dec 2026) every key here but Escape is the player's own: an Enhanced Input action of the
	// key map (UBSKeyMap), Enter and B and the rest until he changes them in the Controls tab. Escape stays fixed.
	InputComponent = NewObject<UEnhancedInputComponent>(Controller, TEXT("BSUIInput"));
	InputComponent->bBlockInput = false;
	UBSKeyMap::Bind(this, InputComponent, EBSKey::Chat, ETriggerEvent::Started, this, &UBSUISubsystem::OnKeyChat);
	UBSKeyMap::Bind(this, InputComponent, EBSKey::ChatCommand, ETriggerEvent::Started, this, &UBSUISubsystem::OnKeySlash);
	InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &UBSUISubsystem::OnKeyEscape).bConsumeInput = false;
	UBSKeyMap::Bind(this, InputComponent, EBSKey::Bag, ETriggerEvent::Started, this, &UBSUISubsystem::OnKeyBag);
	UBSKeyMap::Bind(this, InputComponent, EBSKey::Map, ETriggerEvent::Started, this, &UBSUISubsystem::OnKeyMap);
	UBSKeyMap::Bind(this, InputComponent, EBSKey::Character, ETriggerEvent::Started, this, &UBSUISubsystem::OnKeyCharacter);
	UBSKeyMap::Bind(this, InputComponent, EBSKey::QuestLog, ETriggerEvent::Started, this, &UBSUISubsystem::OnKeyLog);
	// The emote wheel's key held opens it, let go it plays what is under the pointer (BSUIEmotes.cpp). The dev
	// flight's sink moved to V for it (BSDevSettings).
	UBSKeyMap::Bind(this, InputComponent, EBSKey::EmoteWheel, ETriggerEvent::Started, this, &UBSUISubsystem::OnKeyEmoteWheel);
	UBSKeyMap::Bind(this, InputComponent, EBSKey::EmoteWheel, ETriggerEvent::Completed, this, &UBSUISubsystem::OnKeyEmoteWheelUp);
	UBSKeyMap::Bind(this, InputComponent, EBSKey::Skills, ETriggerEvent::Started, this, &UBSUISubsystem::OnKeySkills);
	for (int32 Index = 0; Index < 12; ++Index)
	{
		TWeakObjectPtr<UBSUISubsystem> Self(this);
		UBSKeyMap::BindLambda(this, InputComponent, UBSKeyMap::SlotKey(Index), ETriggerEvent::Started, [Self, Index]() { if (Self.IsValid()) { Self->PressSlot(Index, true); } });
		// Let go: mixed aiming's circle on the ground goes then (ReleaseSlot).
		UBSKeyMap::BindLambda(this, InputComponent, UBSKeyMap::SlotKey(Index), ETriggerEvent::Completed, [Self, Index]() { if (Self.IsValid()) { Self->ReleaseSlot(Index); } });
	}
	Controller->PushInputComponent(InputComponent);
	BoundController = Controller;
}

void UBSUISubsystem::LoadDesignData()
{
	if (bDesignLoaded)
	{
		return;
	}
	bDesignLoaded = true;

	// Places and regions: where a banner is due and what the minimap's plate says.
	if (const TSharedPtr<FJsonObject> Places = ReadDataFile(TEXT("places.json")))
	{
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (Places->TryGetArrayField(TEXT("regions"), List) && List)
		{
			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				const TSharedPtr<FJsonObject>* Object = nullptr;
				if (Value.IsValid() && Value->TryGetObject(Object) && Object)
				{
					RegionNames.Add(FName(*(*Object)->GetStringField(TEXT("id"))), (*Object)->GetStringField(TEXT("name")));
				}
			}
		}
		if (Places->TryGetArrayField(TEXT("places"), List) && List)
		{
			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				const TSharedPtr<FJsonObject>* Object = nullptr;
				if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object)
				{
					continue;
				}
				// A quest's rough area (quests-002: where the treasure map's cross is) is no place of the world: no banner.
				if ((*Object)->GetStringField(TEXT("kind")) == TEXT("area"))
				{
					continue;
				}
				FPlace Place;
				Place.Id = FName(*(*Object)->GetStringField(TEXT("id")));
				Place.Name = (*Object)->GetStringField(TEXT("name"));
				Place.Region = FName(*(*Object)->GetStringField(TEXT("region")));
				const TArray<TSharedPtr<FJsonValue>>* Point = nullptr;
				if ((*Object)->TryGetArrayField(TEXT("cm"), Point) && Point && Point->Num() >= 2)
				{
					Place.Centre = FVector2f(static_cast<float>((*Point)[0]->AsNumber()), static_cast<float>((*Point)[1]->AsNumber()));
				}
				double Radius = 0.0;
				(*Object)->TryGetNumberField(TEXT("radius_cm"), Radius);
				Place.Radius = static_cast<float>(Radius);
				DesignPlaces.Add(MoveTemp(Place));
			}
		}
	}

	// Class names for the unit frames.
	if (const TSharedPtr<FJsonObject> Classes = ReadDataFile(TEXT("classes.json")))
	{
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (Classes->TryGetArrayField(TEXT("classes"), List) && List)
		{
			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				const TSharedPtr<FJsonObject>* Object = nullptr;
				if (Value.IsValid() && Value->TryGetObject(Object) && Object)
				{
					ClassNames.Add(FName(*(*Object)->GetStringField(TEXT("id"))), (*Object)->GetStringField(TEXT("name")));
					FClassInfo Info;
					(*Object)->TryGetStringField(TEXT("role"), Info.Role);
					(*Object)->TryGetStringField(TEXT("weapon"), Info.Weapon);
					(*Object)->TryGetStringField(TEXT("armour"), Info.Armour);
					(*Object)->TryGetStringField(TEXT("description"), Info.Description);
					ClassInfo.Add(FName(*(*Object)->GetStringField(TEXT("id"))), Info);
					ClassOrder.AddUnique(FName(*(*Object)->GetStringField(TEXT("id"))));
				}
			}
		}
	}

	// The emotes the input line knows: "/wave" and what the chat says for it.
	if (const TSharedPtr<FJsonObject> Lines = ReadDataFile(TEXT("lines.json")))
	{
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (Lines->TryGetArrayField(TEXT("emotes"), List) && List)
		{
			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				const TSharedPtr<FJsonObject>* Object = nullptr;
				if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object)
				{
					continue;
				}
				FString Command = (*Object)->GetStringField(TEXT("command")).ToLower();
				Command.RemoveFromStart(TEXT("/"));
				FEmote Emote;
				(*Object)->TryGetStringField(TEXT("you"), Emote.You);
				(*Object)->TryGetStringField(TEXT("you_at"), Emote.YouAt);
				(*Object)->TryGetStringField(TEXT("other"), Emote.Other);
				(*Object)->TryGetStringField(TEXT("other_at_you"), Emote.OtherAtYou);
				Emote.Animation = FName(*Command);
				if (!Command.IsEmpty())
				{
					Emotes.Add(Command, MoveTemp(Emote));
				}
			}
		}
	}
	// The design's items, and a bag to put them in until the combat lane's inventory exists (BSUIBag.h).
	const UBSUISettings* Config = UBSUISettings::Get();
	Bag.Load(ReadDataFile(TEXT("items.json")), Config->ItemIconByKind, Config->ItemIcons, Config->BagSlots, Config->BagStack);

	// The map's names: a region's over one of its places, a few landmarks in small letters, and every place
	// for the pointer to find. Always the design's own points: they are what the map's picture was drawn from.
	MapLabels.Reset();
	for (const FPlace& Place : DesignPlaces)
	{
		FMapLabel Label;
		Label.Text = Place.Name;
		Label.Region = RegionDisplayName(Place.Region);
		Label.World = Place.Centre;
		Label.Radius = Place.Radius;
		// A place on both lists is named only while its goal is open: the goal's list comes first.
		Label.Rank = Config->MapNamedGoalPlaces.Contains(Place.Id) ? 3 : (Config->MapNamedPlaces.Contains(Place.Id) ? 1 : 0);
		Label.Id = Place.Id;
		MapLabels.Add(Label);
		for (const auto& Pair : Config->MapRegionLabelPlace)
		{
			if (Pair.Value == Place.Id)
			{
				FMapLabel Region;
				Region.Text = RegionDisplayName(Pair.Key);
				Region.Region = Region.Text;
				Region.World = Place.Centre;
				Region.Rank = 2;
				MapLabels.Add(Region);
			}
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: %d places in %d regions, %d classes, %d emotes, %d items from the design data"),
		DesignPlaces.Num(), RegionNames.Num(), ClassNames.Num(), Emotes.Num(), Bag.NumItems());
}

void UBSUISubsystem::ReloadStyle(bool bPretendMissing)
{
	if (Style.IsValid())
	{
		Style->Load(bPretendMissing);
		// Lines laid out with the old fonts are laid out again.
		for (FBSUIChatLine& Line : Chat.Lines)
		{
			Line.LaidWidth = -1.f;
		}
	}
}

// ---------------------------------------------------------------------------------------------- every frame

void UBSUISubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World || !World->HasBegunPlay())
	{
		return;
	}
	if (!Root.IsValid())
	{
		if (bTriedHud)
		{
			return;
		}
		// The HUD goes up once the player has a hero.
		if (!GetHero())
		{
			return;
		}
		bTriedHud = true;
		if (!ShouldHaveHud())
		{
			return;
		}
		CreateHud();
	}

	Model.Now = World->GetTimeSeconds();
	// A tooltip lives one frame: whatever is under the pointer offers it again while it is painted.
	bLastTip = bTipOffered && Model.Now - TipSince >= UBSUISettings::Get()->TooltipDelay;
	if (bLastTip)
	{
		LastTipTitle = OfferedTip.Title;
		LastTipLines = OfferedTip.Lines.Num();
	}
	if (!bTipOffered)
	{
		TipKey = NAME_None;
	}
	bTipOffered = false;
	APlayerController* Controller = GetPlayerController();
	if (Controller && BoundController.Get() != Controller)
	{
		BindInput(Controller);
	}
	ACharacter* Hero = GetHero();
	BSUI_COST("tick");
	BindCombat();
	UpdateHero(Hero);
	UpdateEmotes();
	UpdateFromCombat();
	UpdateAir(Hero);
	UpdateHelp();
	UpdateTargetKeeping();
	UpdatePlateWatch();
	UpdateQuests();
	UpdateTrade();
	// The right button held on a bag slot at a trader (BSUIActionBar.cpp).
	UpdateSellHold();
	// A circle on the ground held by a key, given up under the title or a spyglass (BSUIActionBar.cpp).
	UpdateHeldKey();
	UpdateSave();
	if (!bTitleDecided && Root.IsValid() && Hero)
	{
		bTitleDecided = true;
		DecideTitleAtStart();
	}
	if (Model.bTitle && Root.IsValid())
	{
		if (Model.Account.CheckAt > 0. && Model.Now >= Model.Account.CheckAt && Model.Now >= Model.Account.RetryAt)
		{
			Model.Account.CheckAt = 0.;
			CallAccount(EBSAccountCall::Name);
		}
		// The title keeps the keyboard while it is up.
		Root->FocusTitle();
	}
	UpdateTitleBody();
	UpdateTitleStage();
#if !BS_PUBLIC_BUILD
	extern void BSLoginProofTick(UBSUISubsystem*);
	BSLoginProofTick(this);
#endif

	// The target: gone when its actor is gone.
	if (AActor* Target = TargetActor.Get())
	{
		Model.Target = FBSUIUnitState();
		ReadUnit(Target, Model.Target);
	}
	else
	{
		Model.Target.bValid = false;
	}

	UpdateStatuses(Hero, TargetActor.Get());
	if (Model.Now >= NextPlaceCheck)
	{
		NextPlaceCheck = Model.Now + 0.3;
		UpdatePlace();
	}
	UpdatePlates(Hero);
	UpdateDots();
	UpdateParty();
	UpdateInvites();
	ExpireTransient();
	UpdateBanner();
	UpdateToastPlace();
	UpdateKeyLabels();
}

void UBSUISubsystem::EnsureIdentity(ACharacter* Hero)
{
	// The player's own name is drawn as it was typed, also when it is a word of the game.
	FBSText::Protect(Cast<IBSHeroPawn>(Hero)->GetIdentity().Name);
	// Until a character screen names the hero, the player's hero is the settings' default: a name from the run's list.
	if (Cast<IBSHeroPawn>(Hero)->GetIdentity().Name.IsEmpty())
	{
		const UBSUISettings* Config = UBSUISettings::Get();
		Cast<IBSHeroPawn>(Hero)->EditIdentity().Name = Config->DefaultHeroName;
		Cast<IBSHeroPawn>(Hero)->EditIdentity().RaceId = Config->DefaultHeroRace;
		Cast<IBSHeroPawn>(Hero)->EditIdentity().ClassId = Config->DefaultHeroClass;
		Cast<IBSHeroPawn>(Hero)->EditIdentity().Level = Config->DefaultHeroLevel;
		Cast<IBSHeroPawn>(Hero)->EditIdentity().bIsPlayer = true;
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the player's hero had no name; it is %s, level %d %s (the settings' default)"),
			*Cast<IBSHeroPawn>(Hero)->GetIdentity().Name, Cast<IBSHeroPawn>(Hero)->GetIdentity().Level, *ClassDisplayName(Cast<IBSHeroPawn>(Hero)->GetIdentity().ClassId));
	}
}

void UBSUISubsystem::UpdateHero(ACharacter* Hero)
{
	Model.bHasHero = Hero != nullptr;
	if (!Hero)
	{
		Model.Player.bValid = false;
		return;
	}
	if (BoundHero.Get() != Hero)
	{
		UBSMountComponent* OldMount = BoundHero.IsValid() ? GetHeroMount(BoundHero.Get()) : nullptr;
		if (OldMount)
		{
			OldMount->OnStateChanged.RemoveDynamic(this, &UBSUISubsystem::HandleMountState);
		}
		if (UBSMountComponent* NewMount = GetHeroMount(Hero))
		{
			NewMount->OnStateChanged.AddDynamic(this, &UBSUISubsystem::HandleMountState);
		}
		BoundHero = Hero;
		BoundMount = Hero->FindComponentByClass<UBSMountComponent>();
		BoundGlide = Hero->FindComponentByClass<UBSGlideComponent>();
		BoundSwim = Hero->FindComponentByClass<UBSSwimComponent>();
		EnsureIdentity(Hero);
	}
	// The name can be given later than the hero (the title's New Hero, a save read): it is kept as typed whenever it changes.
	{
		static FString KeptName;
		const FString& HeroName = Cast<IBSHeroPawn>(Hero)->GetIdentity().Name;
		if (!HeroName.Equals(KeptName, ESearchCase::CaseSensitive))
		{
			KeptName = HeroName;
			FBSText::Protect(HeroName);
		}
	}
	Model.HeroLocation = Hero->GetActorLocation();
	Model.HeroYaw = Hero->GetActorRotation().Yaw;
	Model.bMounted = GetHeroMount(Hero)->HasMount();
	Model.MountSlot.bActive = Model.bMounted;
	Model.MountSlot.bLocked = !GetHeroMount(Hero)->MayPlayerRide() && !Model.bMounted;

	Model.Player = FBSUIUnitState();
	ReadUnit(Hero, Model.Player);
	Model.Player.bIsPlayer = true;
	if (DebugHealth >= 0.f)
	{
		Model.Player.Health = Model.Player.MaxHealth * DebugHealth;
		Model.Player.bDead = DebugHealth <= 0.f;
	}
	if (DebugResource >= 0.f)
	{
		Model.Player.Resource = Model.Player.MaxResource * DebugResource;
	}
}

bool UBSUISubsystem::ReadUnit(const AActor* Unit, FBSUIUnitState& OutState) const
{
	// A unit of combat is read from its combat component; a hero keeps its identity's name, race and guild.
	const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Unit);
	const IBSNameplateUnit* Plated = Cast<IBSNameplateUnit>(Unit);
	if (const FBSHeroIdentity* Who = Plated ? Plated->GetHeroIdentity() : nullptr)
	{
		const FBSHeroIdentity& Identity = *Who;
		OutState.bValid = true;
		OutState.Name = Identity.Name;
		OutState.Level = Identity.Level;
		OutState.ClassName = ClassDisplayName(Identity.ClassId);
		OutState.Portrait = PortraitFor(Identity.RaceId, Identity.bFemale);
		OutState.Relation = EBSUnitRelation::Player;
		if (const UBSAIPlayerSubsystem* AI = BoundAI.Get())
		{
			const int32 Id = AI->GetIdOfHero(Unit);
			if (AI->GetPlayers().IsValidIndex(Id) && AI->GetPlayers()[Id].bInPlayerParty)
			{
				OutState.Relation = EBSUnitRelation::Party;
			}
		}
		// Full bars until combat exists. The numbers are the design's: 100 health at level 1 and 20 a level.
		OutState.MaxHealth = 100.f + 20.f * static_cast<float>(FMath::Max(Identity.Level, 1) - 1);
		OutState.Health = OutState.MaxHealth;
		const UBSUISettings* Config = UBSUISettings::Get();
		OutState.bHasResource = Config->bShowResourceBar;
		OutState.MaxResource = 100.f;
		OutState.Resource = 100.f;
		const FName* Token = Config->ResourceTokenByClass.Find(Identity.ClassId);
		OutState.ResourceToken = Token ? *Token : FName(TEXT("focus"));
		// A town outfit can have a different head, including age and hair, from the race default.
		FName TownHead;
		if (Plated->HasOwnNameplate())
		{
			FBSNameplateInfo Info;
			if (Plated->GetNameplateInfo(Info))
			{
				OutState.Relation = Info.Relation;
				TownHead = Info.PortraitModel;
				OutState.bHasResource = false;
			}
		}
		if (Combat)
		{
			// The numbers are combat's from here on: level, health, the resource (none in the design's first build).
			const EBSUnitRelation Relation = OutState.Relation;
			const FString Name = OutState.Name;
			ReadCombatUnit(Unit, Combat, OutState);
			OutState.Name = Name;
			if (!OutState.bDead)
			{
				OutState.Relation = Relation;
			}
		}
		if (Style.IsValid() && !TownHead.IsNone())
		{
			OutState.Portrait = Style->Portrait(TownHead, OutState.Portrait);
		}
		return true;
	}
	if (Combat)
	{
		return ReadCombatUnit(Unit, Combat, OutState);
	}
	if (Plated)
	{
		FBSNameplateInfo Info;
		if (Plated->GetNameplateInfo(Info))
		{
			OutState.bValid = true;
			OutState.Name = Info.Name;
			OutState.Level = Info.Level;
			OutState.Relation = Info.Relation;
			OutState.Portrait = Style.IsValid() ? Style->Portrait(Info.PortraitModel, Info.Portrait) : Info.Portrait;
			OutState.MaxHealth = Info.MaxHealth > 0.f ? Info.MaxHealth : 1.f;
			OutState.Health = Info.MaxHealth > 0.f ? Info.Health : 1.f;
			OutState.bDead = Info.Relation == EBSUnitRelation::Dead;
			return true;
		}
	}
	return false;
}

FString UBSUISubsystem::ClassDisplayName(FName ClassId) const
{
	const FString* Name = ClassNames.Find(ClassId);
	return Name ? *Name : FString();
}

FName UBSUISubsystem::PortraitFor(FName RaceId, bool bFemale) const
{
	if (RaceId.IsNone() || !Style.IsValid())
	{
		return NAME_None;
	}
	return Style->HeroPortrait(RaceId, bFemale);
}

FString UBSUISubsystem::RegionDisplayName(FName Region) const
{
	const FString* Name = RegionNames.Find(Region);
	return Name ? Capitalised(*Name) : FString();
}

void UBSUISubsystem::GatherPlaces(TArray<FPlace>& Out) const
{
	// Where the AI players' routes are built, their places are the level's own (on the test level the same places
	// are laid out on its floor); otherwise the design's places as written.
	const UBSAIPlayerSubsystem* AI = BoundAI.Get();
	if (AI && AI->IsRunning() && AI->GetGraph().Places.Num() > 0)
	{
		for (const FBSRoutePlace& Place : AI->GetGraph().Places)
		{
			// A quest's rough area is no place of the world (LoadDesignData leaves it out too): no banner, no "entered".
			if (Place.Kind == FName(TEXT("area")))
			{
				continue;
			}
			FPlace Made;
			Made.Id = Place.Id;
			Made.Name = Place.DisplayName;
			Made.Region = Place.Region;
			Made.Centre = FVector2f(static_cast<float>(Place.Centre.X), static_cast<float>(Place.Centre.Y));
			Made.Radius = Place.Radius;
			Out.Add(MoveTemp(Made));
		}
		return;
	}
	Out = DesignPlaces;
}

UBSUISubsystem::FPlacesAt UBSUISubsystem::FindPlacesAt(const TArray<FPlace>& Places, const FVector2f& Point) const
{
	FPlacesAt At;
	float NearestGap = TNumericLimits<float>::Max();
	for (const FPlace& Place : Places)
	{
		const float Gap = FVector2f::Distance(Point, Place.Centre) - Place.Radius;
		if (Gap < NearestGap)
		{
			NearestGap = Gap;
			At.Nearest = &Place;
		}
		if (Gap > 0.f)
		{
			continue;
		}
		if (!At.Smallest || Place.Radius < At.Smallest->Radius)
		{
			At.Smallest = &Place;
		}
		if (Place.Radius >= Settings->PlaceBannerMinRadius && (!At.BannerWorthy || Place.Radius < At.BannerWorthy->Radius))
		{
			At.BannerWorthy = &Place;
		}
	}
	const FPlace* ForRegion = At.BannerWorthy ? At.BannerWorthy : At.Smallest ? At.Smallest : At.Nearest;
	At.Region = ForRegion ? ForRegion->Region : FName(NAME_None);
	return At;
}

bool UBSUISubsystem::DescribePlaceAt(const FVector& Where, FString& OutName, FString& OutRegion) const
{
	OutName.Reset();
	OutRegion.Reset();
	TArray<FPlace> Places;
	GatherPlaces(Places);
	if (Places.Num() == 0)
	{
		return false;
	}
	// The banner's own rule (FindPlacesAt): the smallest place big enough for a banner that holds the point names it.
	const FPlacesAt At = FindPlacesAt(Places, FVector2f(static_cast<float>(Where.X), static_cast<float>(Where.Y)));
	OutName = At.BannerWorthy ? At.BannerWorthy->Name : FString();
	OutRegion = At.Region.IsNone() ? FString() : RegionDisplayName(At.Region);
	return true;
}

void UBSUISubsystem::UpdatePlace()
{
	if (!Model.bHasHero)
	{
		return;
	}
	TArray<FPlace> Places;
	GatherPlaces(Places);
	const FPlacesAt At = FindPlacesAt(Places, FVector2f(static_cast<float>(Model.HeroLocation.X), static_cast<float>(Model.HeroLocation.Y)));
	const FPlace* BannerWorthy = At.BannerWorthy;  // the smallest place the hero is inside that is big enough for a banner

	Model.PlaceName = At.Smallest ? At.Smallest->Name : FString();
	Model.RegionName = At.Region.IsNone() ? FString() : RegionDisplayName(At.Region);

	// Under the loading screen nobody sees a banner (it names the place over its plate meanwhile): the place's title
	// waits until the screen is gone, its fade-out too (22 Nov 2026: in a packaged game it had faded under the screen;
	// the reviewer's read of wave 1: begun as the screen began to lift, its first 0.7 s were under the fade).
	// A far move nobody announced (a console's teleport): the loading screen comes for it at once, in this frame or the
	// next, so the banner waits a frame after such a jump (wave 1's fault 9: it showed for a frame before the screen
	// came, then played out under it).
	const bool bJumped = bPlaceSeen && FVector::Dist(Model.HeroLocation, PlaceSeenAt) > UBSLoadingSettings::Get()->FarMoveDistance;
	PlaceSeenAt = Model.HeroLocation;
	bPlaceSeen = true;
	if (UBSLoadingSubsystem::IsShowing(this) || bJumped)
	{
		return;
	}
	const FName NewBannerPlace = BannerWorthy ? BannerWorthy->Id : FName(NAME_None);
	if (NewBannerPlace != BannerPlace)
	{
		BannerPlace = NewBannerPlace;
		if (BannerWorthy)
		{
			const double* Last = PlaceBannerTimes.Find(BannerPlace);
			if (!Last || Model.Now - *Last >= Settings->PlaceBannerAgainSeconds)
			{
				PlaceBannerTimes.Add(BannerPlace, Model.Now);
				ShowPlaceBanner(RegionDisplayName(BannerWorthy->Region), BannerWorthy->Name);
				if (!DiscoveredPlaces.Contains(BannerPlace))
				{
					DiscoveredPlaces.Add(BannerPlace);
				}
				if (Settings->bDebugLog)
				{
					UE_LOG(LogBrokenSky, Display, TEXT("Interface: entered %s (%s)"), *BannerWorthy->Name, *Model.RegionName);
				}
				if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
				{
					Save->RequestSave(TEXT("a place entered"));
				}
			}
		}
	}
}

void UBSUISubsystem::OnActorSpawned(AActor* Actor)
{
	if (const IBSNameplateUnit* Plated = Cast<IBSNameplateUnit>(Actor); Plated && Plated->HasOwnNameplate()
		&& !Units.ContainsByPredicate([Actor](const FPlateUnit& Unit) { return Unit.Actor.Get() == Actor; }))
	{
		Units.Add(FPlateUnit{ TWeakObjectPtr<AActor>(Actor), Plated });
	}
}

void UBSUISubsystem::UpdatePlates(ACharacter* Hero)
{
	BSUI_COST("plates: gathered");
	Model.Plates.Reset();
	if (!Hero || !Settings->bShowNameplates)
	{
		return;
	}
	const FVector Origin = Hero->GetActorLocation();
	const float Reach = FMath::Max(Settings->NameplateTargetDistance, Settings->NameplateFadeEnd);
	const AActor* Target = TargetActor.Get();

	// AI players, from their subsystem: it knows who is in the party, in the guild, on a mount.
	if (const UBSAIPlayerSubsystem* AI = BoundAI.Get())
	{
		TArray<FBSNearbyHero> Near;
		AI->GetHeroesNear(Origin, Reach, Near, true);
		for (const FBSNearbyHero& Found : Near)
		{
			const bool bIsTarget = Target && Found.Hero.Get() == Target;
			if (!bIsTarget && Found.Distance > Settings->NameplateFadeEnd)
			{
				continue;
			}
			FBSUIPlate Plate;
			Plate.Info.Name = Found.Identity.Name;
			Plate.Info.SubLine = Found.Identity.Guild;
			Plate.Info.bSubLineIsGuild = true;
			Plate.Info.Level = Found.Identity.Level;
			Plate.Info.Relation = Found.bInPlayerParty ? EBSUnitRelation::Party : EBSUnitRelation::Player;
			Plate.Info.WorldLocation = Found.PlateLocation;
			Plate.Actor = Found.Hero.Get();
			Plate.AIPlayerId = Found.Id;
			Plate.Distance = Found.Distance;
			Plate.bIsTarget = bIsTarget;
			Model.Plates.Add(MoveTemp(Plate));
		}
	}

	// Online: the other players' heroes, each under his own name as the server gave it, in the players' colour as an
	// AI player's plate is (lane online, stage 1; Net/BSPlayerState.h). In single player the list holds only the
	// player himself, who is left out.
	if (FBSNet::IsJoinedClient(GetWorld()))
	{
		const AGameStateBase* GameState = GetWorld()->GetGameState();
		for (int32 Index = 0; GameState && Index < GameState->PlayerArray.Num(); ++Index)
		{
			const APlayerState* State = GameState->PlayerArray[Index];
			ACharacter* Other = State ? IBSHeroPawn::CharacterOf(State->GetPawn()) : nullptr;
			if (!Other || Other == Hero)
			{
				continue;
			}
			const FBSHeroIdentity& Who = Cast<IBSHeroPawn>(Other)->GetIdentity();
			const float Distance = static_cast<float>(FVector::Dist(Origin, Other->GetActorLocation()));
			const bool bIsTarget = Other == Target;
			if (Who.Name.IsEmpty() || (!bIsTarget && Distance > Settings->NameplateFadeEnd))
			{
				continue;
			}
			const UBSMountComponent* OtherMount = GetHeroMount(Other);
			FBSUIPlate Plate;
			Plate.Info.Name = Who.Name;
			Plate.Info.SubLine = Who.Guild;
			Plate.Info.bSubLineIsGuild = true;
			Plate.Info.Level = Who.Level;
			Plate.Info.Relation = EBSUnitRelation::Player;
			Plate.Info.WorldLocation = Other->GetActorLocation() + FVector(0.0, 0.0, Other->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + ((OtherMount && OtherMount->HasMount()) ? 95.0 : 28.0));
			Plate.Actor = Other;
			Plate.Distance = Distance;
			Plate.bIsTarget = bIsTarget;
			Model.Plates.Add(MoveTemp(Plate));
		}
	}

	// Units that speak for themselves: creatures and people of the world.
	for (int32 Index = Units.Num() - 1; Index >= 0; --Index)
	{
		AActor* Unit = Units[Index].Actor.Get();
		if (!Unit)
		{
			Units.RemoveAtSwap(Index);
			continue;
		}
		const float Distance = static_cast<float>(FVector::Dist(Origin, Unit->GetActorLocation()));
		const bool bIsTarget = Unit == Target;
		// Beyond the plates' reach only a unit that says its plate is seen from farther is asked (IBSNameplateUnit::GetNameplateReach).
		const IBSNameplateUnit* Plated = Units[Index].Plated;
		if (Distance > Reach && Distance > Plated->GetNameplateReach() * Settings->WorldIconOwnHideShare + 800.f)
		{
			continue;
		}
		FBSUIPlate Plate;
		if (!Plated->GetNameplateInfo(Plate.Info))
		{
			continue;
		}
		// A person who offers a service (a trader, a trainer, the guild book) carries its small marker over his head; a
		// quest's marker comes first, and the service then goes into the line under the name (BSUIServices.cpp).
		AddServiceToPlate(Plated->GetPersonId(), Plate);
		// What carries an icon is kept until the icon has gone (UBSUIIconSubsystem::Follow); a name shows to its own distance.
		const float Limit = !Plate.Info.Marker.IsNone() ? UBSUIIconSubsystem::RangeOf(Plate.Info, *Settings).Y + 800.f
			: Plate.Info.VisibleDistance > 0.f ? Plate.Info.VisibleDistance : Settings->NameplateFadeEnd;
		if (!bIsTarget && Distance > Limit)
		{
			continue;
		}
		Plate.Actor = Unit;
		Plate.Distance = Distance;
		Plate.bIsTarget = bIsTarget;
		Model.Plates.Add(MoveTemp(Plate));
	}

	// Creatures and every other unit of combat that is not a hero.
	AddCombatPlates(Origin, Reach, Target);

	// The player's own name, if the player wants to see it.
	if (bOwnPlateChosen ? bOwnPlate : Settings->bShowOwnNameplate)
	{
		FBSUIPlate Plate;
		// His name with the title he has earned ("Saelis the Windborne").
		const UBSQuestSubsystem* TitleQuests = UBSQuestSubsystem::Get(this);
		Plate.Info.Name = TitleQuests ? TitleQuests->GetTitledName(Cast<IBSHeroPawn>(Hero)->GetIdentity().Name) : Cast<IBSHeroPawn>(Hero)->GetIdentity().Name;
		Plate.Info.SubLine = Cast<IBSHeroPawn>(Hero)->GetIdentity().Guild;
		Plate.Info.bSubLineIsGuild = true;
		Plate.Info.Level = Cast<IBSHeroPawn>(Hero)->GetIdentity().Level;
		Plate.Info.Relation = EBSUnitRelation::Player;
		Plate.Info.WorldLocation = Origin + FVector(0.0, 0.0, Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + (Model.bMounted ? 95.0 : 28.0));
		Plate.Actor = Hero;
		Plate.bIsTarget = Hero == Target;
		Model.Plates.Add(MoveTemp(Plate));
	}

	if (Model.Plates.Num() > Settings->MaxNameplates)
	{
		// Apply the existing range budget without sorting the off-screen population. A plate with a quest's marker is
		// kept like the target's: in the square eighty AI players stand nearer than the reeve, and until 2 Dec 2026
		// her plate, and her marker with it, fell out of the nearest sixty.
		// (icons-001: and whoever carries any icon, a trader's or a trainer's too: sixty players nearer than a stall took
		// its icon away.)
		auto Kept = [bPin = Settings->bPinQuestMarkers](const FBSUIPlate& Plate) { return Plate.IsPinned(bPin) || !Plate.Info.Marker.IsNone(); };
		int32 Anchored = 0;
		for (const FBSUIPlate& Plate : Model.Plates)
		{
			Anchored += Kept(Plate) ? 1 : 0;
		}
		const int32 Keep = FMath::Max(Anchored, Settings->MaxNameplates);
		FBSUIPlate* Begin = Model.Plates.GetData();
		std::nth_element(Begin, Begin + Keep, Begin + Model.Plates.Num(), [&Kept](const FBSUIPlate& A, const FBSUIPlate& B)
		{
			return Kept(A) != Kept(B) ? Kept(A) : A.Distance < B.Distance;
		});
		Model.Plates.SetNum(Keep, EAllowShrinking::No);
	}
	// Only the plates that are kept: the limit above goes by distance, which a fallen body does not change.
	HangPlatesOverHeads();
	for (FBSUIPlate& Plate : Model.Plates)
	{
		LowerPlateOfFallen(Plate, Settings->FallenPlateOverBones);
	}
	UpdatePlateSight(Hero);
	if (UBSUIIconSubsystem* Icons = UBSUIIconSubsystem::Get(this))
	{
		Icons->Follow(Model.Plates, *Settings, Model.Now);
	}
}

void UBSUISubsystem::HangPlatesOverHeads()
{
	// One height for everyone (task hud-001; 4 Dec 2026), and it follows no animation (icons-001, 14 Dec). Each
	// system gives its plate a point over its capsule (a hero's 28 cm over it, a rider's 95, a person's by his size, a
	// creature's by its row), and the same capsule holds a short body and a tall one: measured, plates hung 8 to 46 cm over
	// the heads of heroes on foot and 91 to 97 cm over riders'. Here every plate of a body is put NameplateOverHead over
	// the top of that body as it stands (FBSBodyStance); the point's place across (over the body's middle, or a seated
	// hero's head) stays the system's, and is the animal's own where the plate is an animal's name. A thing without a
	// body keeps its own point, and so does a fallen body, which LowerPlateOfFallen lays down (bag-001).
	BSUI_COST("plates: heads");
	const double Now = Model.Now;
	for (FBSUIPlate& Plate : Model.Plates)
	{
		const AActor* Named = Plate.Actor.Get();
		// (A thing that is only an animal's name: the animal's own body, wherever it has walked.)
		const AActor* Unit = Plate.Info.BodyOf.IsValid() ? Plate.Info.BodyOf.Get() : Named;
		double Standing = 0.0;
		double Trunk = 0.0;
		if (!Unit || !FBSBodyStance::Of(Unit, Standing, Trunk))
		{
			continue;
		}
		const UBSCombatComponent* Combat = PartOfUnit<UBSCombatComponent>(Unit);
		if (Combat && Combat->IsDead())
		{
			PlateStances.Remove(Unit->GetUniqueID());
			continue;
		}
		// A beast's icon and name never follow what the beast does: the paddock's lizard and wyrmling crouch for five
		// seconds and stand up again, and what hung over them went down and up with them. Nor do a person's whom nothing in
		// the game has sit, lie or ride: a smith bows over the anvil for as long as he likes.
		const bool bOnFeet = Plate.Info.bStands || !Cast<IBSHeroPawn>(Unit);
		if (bOnFeet)
		{
			Trunk = 0.0;
		}
		// Over: how far its stance is from standing (0 for everybody on his feet: then all hang at one height exactly).
		const double Band = Settings->NameplateStanceBand;
		FPlateStance& Stance = PlateStances.FindOrAdd(Unit->GetUniqueID());
		if (Stance.Seen < Now - 1.0)
		{
			Stance = FPlateStance();
			Stance.AwayCount = -1;
		}
		Stance.Seen = Now;
		// The first pose seen of one who sits, lies or rides is where what hangs over him is at once (a count under zero
		// until then: the pose of a body nobody has drawn yet comes with the first look at it, and is nought before).
		if (Stance.AwayCount < 0 && (bOnFeet || Trunk != 0.0))
		{
			Stance.AwayCount = 0;
			Stance.Over = FMath::Abs(Trunk) <= Band ? 0.0 : Trunk;
		}
		if (Stance.MoveStart >= 0.0)
		{
			const double Share = FMath::Clamp((Now - Stance.MoveStart) / FMath::Max(static_cast<double>(Settings->NameplateStanceMove), 0.01), 0.0, 1.0);
			Stance.Over = FMath::Lerp(Stance.From, Stance.To, FMath::SmoothStep(0.0, 1.0, Share));
			if (Share >= 1.0)
			{
				Stance.MoveStart = -1.0;
			}
		}
		else if (FMath::Abs(Trunk - Stance.Over) > Band)
		{
			// The trunk has left its stance. A step, a jump or a bow brings it back before the hold is over and nothing has
			// moved; a body that sat down, mounted or lay down stays away, and what hangs over it glides to where the trunk
			// has been on average since.
			if (Stance.AwaySince < 0.0)
			{
				Stance.AwaySince = Now;
				Stance.AwaySum = 0.0;
				Stance.AwayCount = 0;
			}
			Stance.AwaySum += Trunk;
			++Stance.AwayCount;
			if (Now - Stance.AwaySince >= Settings->NameplateStanceHold)
			{
				const double Mean = Stance.AwaySum / Stance.AwayCount;
				Stance.From = Stance.Over;
				Stance.To = FMath::Abs(Mean) <= Band ? 0.0 : Mean;
				Stance.MoveStart = Now;
				Stance.AwaySince = -1.0;
			}
		}
		else
		{
			Stance.AwaySince = -1.0;
		}
		const FVector Body = Unit->GetActorLocation();
		if (Unit != Named)
		{
			Plate.Info.WorldLocation.X = Body.X;
			Plate.Info.WorldLocation.Y = Body.Y;
		}
		Plate.Info.WorldLocation.Z = Body.Z + Standing + Stance.Over + Settings->NameplateOverHead;
		Plate.Info.AboveTop = Settings->NameplateOverHead;
	}
	for (auto It = PlateStances.CreateIterator(); It; ++It)
	{
		if (It.Value().Seen < Now - 5.0)
		{
			It.RemoveCurrent();
		}
	}
}

void UBSUISubsystem::UpdatePlateSight(ACharacter* Hero)
{
	BSUI_COST("plates: sight");
	const double Began = FPlatformTime::Seconds();
	const APlayerController* Controller = GetPlayerController();
	const UWorld* World = GetWorld();
	const bool bLook = Settings->bNameplatesHideBehindWorld && World && Controller && Controller->PlayerCameraManager;
	const FVector Eye = bLook ? Controller->PlayerCameraManager->GetCameraLocation() : FVector::ZeroVector;
	const float Step = PlateSightAt < 0.0 ? 0.f : FMath::Clamp(static_cast<float>(Model.Now - PlateSightAt), 0.f, 0.1f);
	PlateSightAt = Model.Now;
	const float FadeSpeed = 1.f / FMath::Max(Settings->NameplateFadeSeconds, 0.01f);

	// The world is what stands still: ground, walls, rocks, trees. People do not hide each other's names.
	const FCollisionObjectQueryParams Things(ECC_WorldStatic);
	int32 Hidden = 0;
	for (FBSUIPlate& Plate : Model.Plates)
	{
		const AActor* Unit = Plate.Actor.Get();
		Plate.Key = Unit ? Unit->GetUniqueID() : (GetTypeHash(Plate.Info.Name) | 0x80000000u);
		FPlateSight& Sight = PlateSights.FindOrAdd(Plate.Key);
		const bool bNew = Sight.Seen < Model.Now - 0.5;
		if (bNew)
		{
			Sight = FPlateSight();
		}
		Sight.Seen = Model.Now;
		// One rule for everybody: the target's plate and a party member's are hidden by a house, a
		// wall or the ground like any other. Until then they were never looked for and showed through everything.
		const bool bNeverHidden = !Settings->bTargetHidesBehindWorld && Plate.IsAnchored();
		if (!bLook || Unit == Hero || bNeverHidden)
		{
			if (bNeverHidden)
			{
				Sight.Shown = 1.f;
			}
			Sight.bRaw = false;
			Sight.bHidden = false;
			Sight.NextLook = 0.0;
		}
		else if (bNew || Model.Now >= Sight.NextLook
			|| (Sight.NextLook - Model.Now > Settings->NameplateSightInterval
				&& FVector::DistSquared(Eye, Plate.Info.WorldLocation) <= FMath::Square(static_cast<double>(Settings->NameplateSightNearDistance))))
		{
			// The plates take turns: each is looked for again after the interval, the first time at a moment of its own.
			const bool bFar = FVector::DistSquared(Eye, Plate.Info.WorldLocation) > FMath::Square(static_cast<double>(Settings->NameplateSightNearDistance));
			Sight.NextLook = Model.Now + Settings->NameplateSightInterval * (bFar ? Settings->NameplateSightFarFactor : 1.f) * (bNew ? FMath::FRandRange(0.3f, 1.f) : 1.f);
			FCollisionQueryParams Params(SCENE_QUERY_STAT(BSUIPlateSight), Settings->bNameplateSightComplex);
			Params.AddIgnoredActor(Hero);
			Params.AddIgnoredActor(Unit);
			if (const UPrimitiveComponent* Own = Plate.Info.OwnModel.Get())
			{
				Params.AddIgnoredComponent(Own);
			}
			// Hidden means the head and the chest both: somebody whose body shows under an awning keeps his name,
			// somebody behind a wall does not.
			const FVector Head = Plate.Info.WorldLocation - FVector(0.0, 0.0, Settings->NameplateSightDrop);
			bool bBlocked = World->LineTraceTestByObjectType(Eye, Head, Things, Params);
			++PlateWork.Looks;
			if (bBlocked && Settings->NameplateSightChestDrop > Settings->NameplateSightDrop)
			{
				const FVector Chest = Plate.Info.WorldLocation - FVector(0.0, 0.0, Settings->NameplateSightChestDrop);
				bBlocked = World->LineTraceTestByObjectType(Eye, Chest, Things, Params);
				++PlateWork.Looks;
			}
			if (bBlocked && !Plate.Info.Marker.IsNone())
			{
				// A name over an icon stands higher: in plain view over the awning that hides head and chest.
				bBlocked = World->LineTraceTestByObjectType(Eye, Plate.Info.WorldLocation + FVector(0.0, 0.0, 60.0), Things, Params);
				++PlateWork.Looks;
			}
			if (bNew)
			{
				Sight.bRaw = Sight.bHidden = bBlocked;
				Sight.RawSince = Model.Now;
				Sight.Shown = bBlocked ? 0.f : 1.f;
			}
			else if (bBlocked != Sight.bRaw)
			{
				Sight.bRaw = bBlocked;
				Sight.RawSince = Model.Now;
			}
		}
		if (Sight.bRaw != Sight.bHidden && Model.Now - Sight.RawSince >= Settings->NameplateSightHoldSeconds)
		{
			Sight.bHidden = Sight.bRaw;
		}
		Sight.Shown = FMath::FInterpConstantTo(Sight.Shown, Sight.bHidden ? 0.f : 1.f, Step, FadeSpeed);
		Plate.Sight = Sight.Shown;
		Plate.bHiddenByWorld = Sight.bHidden;
		Hidden += Sight.bHidden ? 1 : 0;
	}
	for (auto It = PlateSights.CreateIterator(); It; ++It)
	{
		if (It.Value().Seen < Model.Now - 1.0)
		{
			It.RemoveCurrent();
		}
	}
	PlateWork.HiddenNow = Hidden;
	PlateWork.HiddenMost = FMath::Max(PlateWork.HiddenMost, Hidden);
	const double Took = FPlatformTime::Seconds() - Began;
	PlateWork.TickSeconds += Took;
	PlateWork.TickWorst = FMath::Max(PlateWork.TickWorst, Took);
	++PlateWork.Ticks;
}

FBSUIPlateCheck UBSUISubsystem::GetPlateCheck() const
{
	const TSharedPtr<SBSWorldLayer> World = Root.IsValid() ? Root->GetWorldLayer() : nullptr;
	return World.IsValid() ? World->GetPlateCheck() : FBSUIPlateCheck();
}

void UBSUISubsystem::ResetPlateCheck()
{
	const int32 HiddenNow = PlateWork.HiddenNow;
	PlateWork = FPlateWork();
	PlateWork.HiddenNow = PlateWork.HiddenMost = HiddenNow;
	if (const TSharedPtr<SBSWorldLayer> World = Root.IsValid() ? Root->GetWorldLayer() : nullptr)
	{
		World->ResetPlateCheck();
	}
}

void UBSUISubsystem::GetPlateShown(const AActor* Unit, float& OutAlpha, int32& OutWhy, FBox2f& OutBox) const
{
	OutAlpha = 0.f;
	OutWhy = 5;
	OutBox = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	for (const FBSUIPlate& Plate : Model.Plates)
	{
		if (Plate.Actor.Get() == Unit)
		{
			const TSharedPtr<SBSWorldLayer> World = Root.IsValid() ? Root->GetWorldLayer() : nullptr;
			const bool bInPicture = World.IsValid() && World->GetPlateShown(Unit, OutAlpha, OutWhy, OutBox);
			if (Plate.bHiddenByWorld)
			{
				OutWhy = 4;
			}
			else if (!bInPicture)
			{
				OutWhy = 5;
			}
			return;
		}
	}
}

void UBSUISubsystem::UpdateDots()
{
	Model.Dots.Reset();
	// Online the members of his group are shown wherever they are, before anybody else: the minimap
	// keeps the one who is out of its circle on its rim.
	const bool bOnline = FBSNet::IsJoinedClient(GetWorld());
	TArray<FVector, TInlineAllocator<8>> Members;
	if (const UBSUIGroupPanel* Group = bOnline && Model.bHasHero ? UBSUIGroupPanel::Get(this) : nullptr)
	{
		Group->GetMemberPlaces(Members);
	}
	for (const FVector& Place : Members)
	{
		FBSUIMinimapDot Dot;
		Dot.World = FVector2f(static_cast<float>(Place.X), static_cast<float>(Place.Y));
		Dot.Relation = EBSUnitRelation::Party;
		Model.Dots.Add(Dot);
	}
	const UBSAIPlayerSubsystem* AI = BoundAI.Get();
	if (!AI || !Model.bHasHero || !Style.IsValid())
	{
		return;
	}
	// Everyone inside the minimap's circle, body or not.
	const float Radius = Style->Group(TEXT("hud.minimap")).Part(TEXT("map")).GetSize().X * 0.5f * Model.MinimapCmPerPixel;
	TArray<FBSMinimapPoint> Points;
	// Round the minimap's middle: the hero, or where a test says he stands (BSUIMapAt).
	const FVector2f Middle = GetMapHero();
	AI->GetMinimapPoints(FVector(Middle.X, Middle.Y, Model.HeroLocation.Z), Radius, Points);
	for (const FBSMinimapPoint& Point : Points)
	{
		if (Model.Dots.Num() >= Settings->MaxMinimapDots)
		{
			break;
		}
		if (bOnline && Point.bInPlayerParty)
		{
			continue;      // (He has his dot already, from the group.)
		}
		FBSUIMinimapDot Dot;
		Dot.World = FVector2f(static_cast<float>(Point.Location.X), static_cast<float>(Point.Location.Y));
		Dot.Relation = Point.bInPlayerParty ? EBSUnitRelation::Party : EBSUnitRelation::Player;
		Dot.bGuildMate = Point.bGuildMate;
		Model.Dots.Add(Dot);
	}
}

void UBSUISubsystem::UpdateInvites()
{
	// A recruiter's whispered guild invite has no event of its own: watch for it and say how to answer.
	const UBSAIPlayerSubsystem* AI = BoundAI.Get();
	const int32 Pending = AI ? AI->GetPendingGuildInvite() : INDEX_NONE;
	if (Pending != LastGuildInvite)
	{
		LastGuildInvite = Pending;
		FBSHeroIdentity Who;
		if (AI && AI->GetIdentity(Pending, Who))
		{
			GuildInviteAt = StampInvite();
			// With a group's invite already waiting, the line says how to answer this one by name.
			FBSHeroIdentity Other;
			if (AI->GetPendingInvite() == LastPartyInvite && AI->GetIdentity(AI->GetPendingInvite(), Other))
			{
				AddChatLine(BSFMT("{Name} invites you to join <{Guild}>. Type /accept guild or /decline; {Other}'s group invite waits too, and /accept alone answers that older one.",
					FBSArg::Plain(TEXT("Name"), Who.Name), { TEXT("Guild"), Who.Guild }, FBSArg::Plain(TEXT("Other"), Other.Name)), TEXT("chat.system"), false);
			}
			else
			{
				AddChatLine(BSFMT("{Name} invites you to join <{Guild}>. Type /accept or /decline.", FBSArg::Plain(TEXT("Name"), Who.Name), { TEXT("Guild"), Who.Guild }), TEXT("chat.system"), false);
			}
		}
	}
	// The group's invite has an event (HandleInvite); the time it came is kept here as well, should the event be missed.
	const int32 Party = AI ? AI->GetPendingInvite() : INDEX_NONE;
	if (Party != LastPartyInvite)
	{
		LastPartyInvite = Party;
		if (Party != INDEX_NONE)
		{
			PartyInviteAt = StampInvite();
		}
	}
}

double UBSUISubsystem::StampInvite()
{
	LastInviteStamp = FMath::Max(Model.Now, LastInviteStamp + 0.001);
	return LastInviteStamp;
}

int32 UBSUISubsystem::ChooseInvite(bool bParty, double PartyAt, bool bGuild, double GuildAt, const FString& Word)
{
	const FString Named = Word.TrimStartAndEnd().ToLower();
	if (Named == TEXT("party") || Named == TEXT("group") || Named == TEXT("p"))
	{
		return bParty ? 1 : 0;
	}
	if (Named == TEXT("guild") || Named == TEXT("g"))
	{
		return bGuild ? 2 : 0;
	}
	if (!Named.IsEmpty()) return 0;
	if (bParty && bGuild)
	{
		return PartyAt <= GuildAt ? 1 : 2;
	}
	return bParty ? 1 : bGuild ? 2 : 0;
}

void UBSUISubsystem::AnswerInvite(const FString& Word)
{
	if (FBSUIPartyLines::AnswerOnline(this, true, Word))
	{
		return;   // online: a real player's party; the server takes the answer (BSUIParty.cpp)
	}
	UBSAIPlayerSubsystem* AI = BoundAI.Get();
	FBSHeroIdentity PartyWho, GuildWho;
	const bool bParty = AI && AI->GetIdentity(AI->GetPendingInvite(), PartyWho);
	const bool bGuild = AI && AI->GetIdentity(AI->GetPendingGuildInvite(), GuildWho);
	const int32 Choice = ChooseInvite(bParty, PartyInviteAt, bGuild, GuildInviteAt, Word);
	LastAccepted.Reset();
	bLastAcceptLeftOne = false;
	if (Choice == 1 && AI->AcceptInvite())
	{
		LastAccepted = TEXT("party");
		bLastAcceptLeftOne = bGuild;
		AddChatLine(bGuild
			? BSFMT("You have joined {Name}'s group. {Other}'s invite to <{Guild}> still waits: /accept guild, or /decline.", FBSArg::Plain(TEXT("Name"), PartyWho.Name), FBSArg::Plain(TEXT("Other"), GuildWho.Name), { TEXT("Guild"), GuildWho.Guild })
			: BSFMT("You have joined {Name}'s group.", FBSArg::Plain(TEXT("Name"), PartyWho.Name)), TEXT("chat.system"), false);
	}
	else if (Choice == 2 && GuildInviteRefused())
	{
		// Not before the guild quest is taken, nor during the wait after a leave (BSUIGuild.cpp): the chat says why.
	}
	else if (Choice == 2 && AI->AcceptGuildInvite())
	{
		LastAccepted = TEXT("guild");
		bLastAcceptLeftOne = bParty;
		AddChatLine(bParty
			? BSFMT("You have joined <{Guild}>. {Other}'s group invite still waits: /accept group, or /decline.", { TEXT("Guild"), GuildWho.Guild }, FBSArg::Plain(TEXT("Other"), PartyWho.Name))
			: BSFMT("You have joined <{Guild}>.", { TEXT("Guild"), GuildWho.Guild }), TEXT("chat.system"), false);
		// An invitation accepted is one of the three ways into a guild the quest names: it counts at once.
		NoteGuildChanged();
	}
	else if (Choice != 0)
	{
		AddLocalError(BSLOC("Whoever asked is no longer there."));
	}
	else
	{
		const FString Named = Word.TrimStartAndEnd().ToLower();
		AddLocalError(Named == TEXT("guild") || Named == TEXT("g") ? BSLOC("No guild has invited you.")
			: (Named == TEXT("party") || Named == TEXT("group") || Named == TEXT("p")) ? BSLOC("No group has invited you.") : BSLOC("Nobody has invited you."));
	}
	if (Settings->bDebugLog)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: /accept%s%s: waiting were %s (since %.1f) and %s (since %.1f); taken: %s; left waiting: %s"),
			Word.IsEmpty() ? TEXT("") : TEXT(" "), *Word, bParty ? *FString::Printf(TEXT("%s's group invite"), *PartyWho.Name) : TEXT("no group invite"), PartyInviteAt,
			bGuild ? *FString::Printf(TEXT("%s's guild invite"), *GuildWho.Name) : TEXT("no guild invite"), GuildInviteAt,
			LastAccepted.IsEmpty() ? TEXT("none") : *LastAccepted, bLastAcceptLeftOne ? TEXT("one") : TEXT("none"));
	}
}

void UBSUISubsystem::ExpireTransient()
{
	Model.Floating.RemoveAll([this](const FBSUIFloatingText& Float) { return Model.Now - Float.Start > 1.0; });
	// The next toast of a row comes when the one showing has had its time; none while the death's toast is held (it
	// stands until the hero is back, and what came meanwhile follows it). A hero gone while dead (a new level, the
	// title) lets go of it too.
	if (bToastHeld)
	{
		const UBSCombatComponent* Player = BoundPlayerCombat.Get();
		if (!Player || !Player->IsDead())
		{
			bToastHeld = false;
		}
	}
	// The next toast waits at least 0.9 s, and a moment longer for each row of a loot toast (polish-002).
	const float ToastLeast = 0.9f + UBSUISettings::Get()->LootToastRowSeconds * Model.ToastMore.Num();
	if (ToastQueue.Num() > 0 && !bToastHeld && Model.Now - Model.ToastStart >= FMath::Min(Model.ToastSeconds, ToastLeast))
	{
		const FQueuedToast Next = ToastQueue[0];
		ToastQueue.RemoveAt(0);
		ShowToastEntry(Next);
	}
	Model.Bubbles.RemoveAll([this](const FBSUIBubble& Bubble) { return !Bubble.Speaker.IsValid() || Model.Now - Bubble.Start > Bubble.HoldSeconds + 0.35; });
	if (Model.Cast.EndKind == 0 && Model.Cast.Seconds > 0.f && Model.Now - Model.Cast.Start >= Model.Cast.Seconds + (bCastFromCombat ? 0.5 : 0.0))
	{
		// A cast nobody ended ends by itself when its time is up (combat's own gets half a second of grace).
		EndCast(false);
		bCastFromCombat = false;
	}
}

// ---------------------------------------------------------------------------------------------- for combat

void UBSUISubsystem::SetTarget(AActor* Unit)
{
	if (TargetActor.Get() == Unit)
	{
		return;
	}
	TargetActor = Unit;
	Model.TargetSince = Model.Now;
	TargetLostSince = -1.0;
	// Somebody was chosen since a click on nothing: that click no longer clears anything (a Tab in the same frame).
	if (Unit)
	{
		bClickPending = false;
	}
	// Somebody chosen: a thing chosen before is forgotten, and the prompt follows at once.
	if (Unit)
	{
		ChosenThing = NAME_None;
	}
	MarksGatheredAt = -1000.0;
	// Combat aims where the interface does: a unit of combat becomes the hero's target, anything else (an AI
	// player with no combat component yet, nothing) clears it.
	if (UBSCombatComponent* Player = BoundPlayerCombat.Get())
	{
		UBSCombatComponent* Aimed = UBSCombatSubsystem::GetCombatOf(Unit);
		if (Player->GetTarget() != Aimed)
		{
			bSettingTarget = true;
			Player->SetTarget(Aimed != Player ? Aimed : nullptr);
			bSettingTarget = false;
		}
	}
	if (Settings && Settings->bDebugLog)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: target %s"), Unit ? *Unit->GetName() : TEXT("none"));
	}
}

void UBSUISubsystem::StartCast(const FString& Name, float Seconds)
{
	bCastFromCombat = false;
	Model.Cast.Name = Name;
	Model.Cast.Start = Model.Now;
	Model.Cast.Seconds = FMath::Max(Seconds, 0.f);
	Model.Cast.EndKind = 0;
}

void UBSUISubsystem::EndCast(bool bInterrupted)
{
	if (Model.Cast.EndKind != 0)
	{
		return;
	}
	const float Elapsed = static_cast<float>(Model.Now - Model.Cast.Start);
	Model.Cast.EndFraction = bInterrupted && Model.Cast.Seconds > 0.f ? FMath::Clamp(Elapsed / Model.Cast.Seconds, 0.f, 1.f) : 1.f;
	Model.Cast.EndKind = bInterrupted ? 2 : 1;
	Model.Cast.End = Model.Now;
}

void UBSUISubsystem::GetFloatCheck(int32& OutPairs, bool& bOutBothSeen) const
{
	const TSharedPtr<SBSWorldLayer> World = Root.IsValid() ? Root->GetWorldLayer() : nullptr;
	OutPairs = World.IsValid() ? World->GetFloatsOnEachOther() : 0;
	bOutBothSeen = World.IsValid() && World->WereFloatsOfBothSeen();
}

void UBSUISubsystem::AddFloatingNumber(AActor* Over, int32 Amount, EBSFloatingText Kind)
{
	FString Text = FString::FromInt(FMath::Abs(Amount));
	if (Kind == EBSFloatingText::Heal)
	{
		Text = FString(TEXT("+")) + Text;
	}
	else if (Kind == EBSFloatingText::Experience)
	{
		Text = BSFMT("+{Amount} xp", { TEXT("Amount"), FMath::Abs(Amount) });
	}
	AddFloatingText(Over, Text, Kind);
}

void UBSUISubsystem::AddFloatingText(AActor* Over, const FString& Text, EBSFloatingText Kind)
{
	FBSUIFloatingText Float;
	Float.Text = Text;
	Float.Kind = Kind;
	Float.Over = Over;
	Float.WorldLocation = Over ? Over->GetActorLocation() + FVector(0.0, 0.0, 30.0) : Model.HeroLocation;
	Float.Start = Model.Now;
	// Numbers alternate sides so two in a row do not cover each other.
	FloatingSide = -FloatingSide;
	float Side = FloatingSide;
	float FirstLane = 14.f;
	bool bSided = false;
	// What the hero takes and what he deals. When he and the other stand at nearly one place of the picture (the
	// creature between him and the camera, or right before him), each one's numbers go to their own side, away from
	// the other's, and start further out: no number of the one lies on a number of the other.
	const UBSUISettings* Config = UBSUISettings::Get();
	const AActor* Hero = GetHero();
	const APlayerController* Controller = BoundController.Get();
	if (Over && Hero && Over != Hero)
	{
		FloatingOther = Over;
		FloatingOtherAt = Model.Now;
	}
	const AActor* Other = Over != Hero ? Hero : (FloatingOther.IsValid() && Model.Now - FloatingOtherAt < 3.0) ? FloatingOther.Get() : TargetActor.Get();
	FVector2D Mine, Theirs;
	if (Over && Hero && Controller && Other && Other != Over
		&& Controller->ProjectWorldLocationToScreen(Over->GetActorLocation() + FVector(0.0, 0.0, 30.0), Mine, false)
		&& Controller->ProjectWorldLocationToScreen(Other->GetActorLocation() + FVector(0.0, 0.0, 30.0), Theirs, false))
	{
		const float Scale = FMath::Max(Model.Scale, 0.01f);
		const float Across = static_cast<float>(Mine.X - Theirs.X) / Scale;
		const float Up = static_cast<float>(Mine.Y - Theirs.Y) / Scale;
		if (FMath::Abs(Across) < Config->FloatingSplitWidth && FMath::Abs(Up) < Config->FloatingSplitHeight)
		{
			// Away from the other; with the two in one line, the hero's to the left and the other's to the right.
			Side = Across > 12.f ? 1.f : Across < -12.f ? -1.f : (Over == Hero ? -1.f : 1.f);
			FirstLane = Config->FloatingSplitStart;
			bSided = true;
		}
	}
	Float.Side = Side;
	if (bSided)
	{
		// All of one unit's numbers are on one side now: each unit counts its own lanes, and the next lane starts
		// further out and lower. Lower, because a number rises: one that starts higher than the number before it
		// would meet it on its way up (seen 21 Nov: 14 on 18).
		int32& Count = Over == Hero ? FloatingCountHero : FloatingCountOther;
		const float Lane = static_cast<float>(Count++ % 3);
		Float.StartOffset = FVector2f(Side * (FirstLane + Config->FloatingSplitLane.X * Lane), Config->FloatingSplitLane.Y * Lane);
	}
	else
	{
		const int32 Lane = FloatingCount++ % 3;
		Float.StartOffset = FVector2f(Side * (FirstLane + 20.f * static_cast<float>(Lane)), -14.f * static_cast<float>(Lane));
	}
	Model.Floating.Add(MoveTemp(Float));
	if (Model.Floating.Num() > 40)
	{
		Model.Floating.RemoveAt(0);
	}
}

void UBSUISubsystem::ShowError(const FString& Text)
{
	// The same refusal again while its line is up (a key held, or pressed on and on at a skill that is not ready) is one
	// run: the line stays up from the run's first showing for ErrorLineMostSeconds at most, then fades and stays away,
	// silent, while the refusal keeps coming (polish-002: "error lines stay on the screen"). A pause of the line's two
	// seconds, or another text, begins a new run.
	const float Most = UBSUISettings::Get()->ErrorLineMostSeconds;
	const bool bSameRun = Model.ErrorText == Text && Model.Now - Model.ErrorStart < 2.0;
	if (!bSameRun)
	{
		Model.ErrorFirst = Model.Now;
	}
	const bool bShown = Model.Now - Model.ErrorFirst < Most;
	// A refusal repeated at once (a key held down) sounds once.
	if (bShown && (!bSameRun || Model.Now - Model.ErrorStart > 0.4))
	{
		PlaySound(TEXT("error"));
	}
	Model.ErrorText = Text;
	Model.ErrorStart = Model.Now;
}

void UBSUISubsystem::HideError(const FString& Text)
{
	// SBSErrorLine draws the line for two seconds and fades it over the last 0.4: skip to the fade.
	if (Model.ErrorText == Text && Model.Now - Model.ErrorStart < 1.6)
	{
		Model.ErrorStart = Model.Now - 1.6;
	}
}

void UBSUISubsystem::ShowToast(const FString& Title, const FString& Line, FName Icon, float Seconds)
{
	ShowToastWithQuality(Title, Line, Icon, Seconds, NAME_None);
}

void UBSUISubsystem::ShowToastWithQuality(const FString& Title, const FString& Line, FName Icon, float Seconds, FName Quality)
{
	FQueuedToast Toast;
	Toast.Title = Title;
	Toast.Line = Line;
	Toast.Icon = Icon;
	Toast.Seconds = Seconds;
	Toast.Quality = Quality;
	ShowToastEntry(Toast);
}

void UBSUISubsystem::ShowToastEntry(const FQueuedToast& Toast)
{
	// While the death's toast is held (UpdateFromCombat, until the hero stands again) other news waits behind it.
	if (bToastHeld)
	{
		if (ToastQueue.Num() < 8)
		{
			ToastQueue.Add(Toast);
		}
		return;
	}
	Model.ToastTitle = Toast.Title;
	Model.ToastLine = Toast.Line;
	Model.ToastIcon = Toast.Icon;
	Model.ToastQuality = Toast.Quality;
	Model.ToastStart = Model.Now;
	Model.ToastSeconds = FMath::Max(Toast.Seconds, 0.2f);
	Model.ToastMore = Toast.More;
	Model.bToastLoot = Toast.bLoot;
	ToastMadeAt = Toast.bLoot && Toast.At > -999.0 ? Toast.At : Model.Now;
}

bool UBSUISubsystem::IsBannerHeld() const
{
	// Asked for in this frame or the last one: whoever holds it asks every frame, before or after this one's own tick.
	return !BannerHeld.IsEmpty() && Model.BannerName == BannerHeld && GFrameCounter - BannerHeldFrame <= 1;
}

void UBSUISubsystem::LetBannerGo()
{
	BannerHeld.Reset();
}

void UBSUISubsystem::ShowBanner(const FString& SubLine, const FString& Name)
{
	// A held banner keeps its place: this one waits (the latest that asked) and shows when the place is free (UpdateBanner).
	if (Name != BannerHeld && IsBannerHeld())
	{
		BannerAfterHold.Sub = SubLine;
		BannerAfterHold.Name = Name;
		BannerAfterHold.bSet = true;
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the banner '%s' waits: '%s' is held in its place"), *Name, *BannerHeld);
		return;
	}
	// Counted for the tests: each title by its large line, and those begun while the loading screen showed (nobody saw them).
	BannerCounts.FindOrAdd(Name)++;
	if (UBSLoadingSubsystem::IsShowing(this))
	{
		++BannersUnderScreen;
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the banner '%s' begins while the loading screen shows"), *Name);
	}
	Model.BannerSub = SubLine;
	Model.BannerName = Name;
	Model.BannerStart = Model.Now;
}

bool UBSUISubsystem::HoldBanner(const FString& Name)
{
	const double Elapsed = Model.Now - Model.BannerStart;
	const double Whole = UBSUISettings::Get()->BannerSeconds;
	if (Name.IsEmpty() || Model.BannerName != Name || Elapsed < 0.0 || Elapsed >= Whole)
	{
		return false;
	}
	// Held a second before its end: its letters have come in, and its fade (the last 0.9 s, SBSBanner) has not begun.
	const double HoldAt = FMath::Max(Whole - 1.0, 0.0);
	if (Elapsed > HoldAt)
	{
		Model.BannerStart = Model.Now - HoldAt;
	}
	BannerHeld = Name;
	BannerHeldFrame = GFrameCounter;
	return true;
}

void UBSUISubsystem::TakeBackPlaceBanner(float WithinSeconds, const FVector& Destination)
{
	// The loading screen came at once for a far move nobody announced. A banner that shows now is either the
	// destination's own, begun in this frame or the last one before the screen came (nobody saw it: it is taken back
	// and the place forgotten, so that it is shown when the screen is gone), or the banner of the place he left. The
	// reviewer's read of 22 Nov 2026: a teleport from the admin panel within a quarter second of a place's title took
	// that title back as if it were the destination's, with its count and its wait, so the place he had left would
	// greet him again at once. The banner of the place he left is ended (it names where he no longer is, and would
	// stand on under the screen and after it) and keeps its count and its wait.
	if (BannerPlace.IsNone() || Model.BannerName.IsEmpty() || Model.Now - Model.BannerStart >= UBSUISettings::Get()->BannerSeconds)
	{
		return;
	}
	FString There, ThereRegion;
	DescribePlaceAt(Destination, There, ThereRegion);
	if (!There.Equals(Model.BannerName, ESearchCase::IgnoreCase))
	{
		++BannersLeftBehind;
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the banner '%s' began %.2f s before a far move to %s: it is not the destination's and is ended; its count and its wait are kept"),
			*Model.BannerName, Model.Now - Model.BannerStart, There.IsEmpty() ? TEXT("a place with no title") : *FString::Printf(TEXT("'%s'"), *There));
		Model.BannerName.Reset();
		Model.BannerSub.Reset();
		Model.BannerStart = -1000.0;
		return;
	}
	if (Model.Now - Model.BannerStart > WithinSeconds)
	{
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the banner '%s' began %.2f s before the loading screen came at once: it is shown again after the screen"),
		*Model.BannerName, Model.Now - Model.BannerStart);
	if (int32* Count = BannerCounts.Find(Model.BannerName))
	{
		*Count = FMath::Max(0, *Count - 1);
	}
	PlaceBannerTimes.Remove(BannerPlace);
	BannerPlace = NAME_None;
	Model.BannerName.Reset();
	Model.BannerSub.Reset();
	Model.BannerStart = -1000.0;
}

void UBSUISubsystem::ShowPlaceBanner(const FString& Region, const FString& Name)
{
	// The small line is the region, the large one the place. A place that carries its region's own name (the
	// Skysteps in the Skysteps) would say it twice: the large line stands alone then.
	auto Plain = [](const FString& Words)
	{
		FString Out = Words.ToLower().TrimStartAndEnd();
		Out.RemoveFromStart(TEXT("the "));
		return Out;
	};
	ShowBanner(Plain(Region) == Plain(Name) ? FString() : Region, Name);
}

bool UBSUISubsystem::IsQuestDialogSpeaker(const AActor* Speaker) const
{
	if (!Speaker || !Model.bQuestDialog || DialogNpc.IsNone())
	{
		return false;
	}
	const UBSNpcSubsystem* People = UBSNpcSubsystem::Get(this);
	return People && People->FindNpc(DialogNpc) == Speaker;
}

void UBSUISubsystem::AddTestBubble(AActor* Speaker, const FString& Text)
{
	// The person whose quest window is open says nothing over his head meanwhile (polish-002), as in AddBubble.
	if (!Speaker || IsQuestDialogSpeaker(Speaker))
	{
		return;
	}
	Model.Bubbles.RemoveAll([Speaker](const FBSUIBubble& Bubble) { return Bubble.Speaker.Get() == Speaker; });
	FBSUIBubble Bubble;
	Bubble.Text = Text;
	Bubble.Speaker = Speaker;
	Bubble.ColorToken = FBSUIChatModel::ChannelColor(EBSChatChannel::Say);
	Bubble.Start = Model.Now;
	Bubble.HoldSeconds = 2.5f + 0.06f * static_cast<float>(Text.Len());
	Bubble.bOverPlate = Speaker != GetHero();
	Model.Bubbles.Add(MoveTemp(Bubble));
}

void UBSUISubsystem::GetBubbleCheck(int32& OutMovedInside, int32& OutAcrossTheEdge) const
{
	const TSharedPtr<SBSWorldLayer> World = Root.IsValid() ? Root->GetWorldLayer() : nullptr;
	OutMovedInside = World.IsValid() ? World->GetBubblesMovedInside() : 0;
	OutAcrossTheEdge = World.IsValid() ? World->GetBubblesAcrossTheEdge() : 0;
}

void UBSUISubsystem::GetBubbleFrameCheck(int32& OutAside, int32& OutOnFrames, int32& OutNoRoom, int32& OutSide, FName& OutPart) const
{
	const TSharedPtr<SBSWorldLayer> World = Root.IsValid() ? Root->GetWorldLayer() : nullptr;
	OutAside = World.IsValid() ? World->GetBubblesMovedAside() : 0;
	OutOnFrames = World.IsValid() ? World->GetBubblesOnFrames() : 0;
	OutNoRoom = World.IsValid() ? World->GetBubblesNoRoom() : 0;
	OutPart = NAME_None;
	OutSide = World.IsValid() ? World->GetBubbleSide(OutPart) : -1;
}

FString UBSUISubsystem::GetBannerShowing() const
{
	const double Elapsed = Model.Now - Model.BannerStart;
	return (!Model.BannerName.IsEmpty() && Elapsed >= 0.0 && Elapsed < UBSUISettings::Get()->BannerSeconds) ? Model.BannerName : FString();
}

void UBSUISubsystem::UpdateBanner()
{
	const UBSUISettings* Config = UBSUISettings::Get();
	// A banner that waited for a held one shows once the hold is over and the banner's place is free.
	if (BannerAfterHold.bSet && !IsBannerHeld() && GetBannerShowing().IsEmpty())
	{
		const FWaitingBanner Waited = BannerAfterHold;
		BannerAfterHold = FWaitingBanner();
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the banner '%s' shows: it waited for a held one"), *Waited.Name);
		ShowBanner(Waited.Sub, Waited.Name);
	}
	// A level's banner lies in the middle of the picture, where a person's speech and name are while his window is
	// open (most levels come with a quest handed in): it waits for the window, and a moment more, since a vendor's
	// trade may follow a quest's window a frame later.
	const bool bPerson = Model.bQuestDialog || Model.bMountChoice || Model.bBoardOpen || Model.bGuildOpen || Model.bVendorOpen || Model.bTrainerOpen;
	if (bPerson)
	{
		PersonWindowSeenAt = Model.Now;
	}
	if (!HeldLevelBanner.bSet || bPerson || Model.Now - PersonWindowSeenAt < Config->LevelBannerAfterWindowSeconds)
	{
		return;
	}
	// His parting words stand where the banner does (a bubble over his head, his name under it): the banner waits
	// for the speech of anybody as near as a talk is, though never longer than LevelBannerSpeechSeconds after the window.
	bool bSpeech = false;
	if (Model.Now - PersonWindowSeenAt < Config->LevelBannerSpeechSeconds)
	{
		for (const FBSUIBubble& Bubble : Model.Bubbles)
		{
			const AActor* Speaker = Bubble.Speaker.Get();
			if (Speaker && Speaker != GetHero() && Model.Now - Bubble.Start <= Bubble.HoldSeconds
				&& FVector::DistSquared(Speaker->GetActorLocation(), Model.HeroLocation) < FMath::Square(Config->LevelBannerSpeechDistance))
			{
				bSpeech = true;
				break;
			}
		}
	}
	if (!bSpeech)
	{
		const FWaitingBanner Held = HeldLevelBanner;
		HeldLevelBanner = FWaitingBanner();
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the level's banner shows: '%s' (no person's window is open, nobody near is speaking)"), *Held.Name);
		ShowBanner(Held.Sub, Held.Name);
	}
}

void UBSUISubsystem::ShowLevelBanner(int32 Level)
{
	HeldLevelBanner.Sub = BSLOC("Level up");
	HeldLevelBanner.Name = BSFMT("Level {Level}", { TEXT("Level"), Level });
	HeldLevelBanner.bSet = true;
	if (Model.bQuestDialog || Model.bMountChoice || Model.bBoardOpen || Model.bGuildOpen || Model.bVendorOpen || Model.bTrainerOpen)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the level's banner waits: a person's window is open ('%s' shows when it closes)"), *HeldLevelBanner.Name);
	}
}

void UBSUISubsystem::GatherWindowTitleRows(TArray<TPair<FName, FBox2f>>& Out) const
{
	Out.Reset();
	if (!Root.IsValid() || !Style.IsValid())
	{
		return;
	}
	const float RowHeight = UBSUISettings::Get()->WindowTitleRowHeight;
	const float Scale = FMath::Max(Model.Scale, 0.01f);
	auto Add = [&Out, RowHeight](FName Name, const FVector2f& Min, const FVector2f& Max)
	{
		Out.Emplace(Name, FBox2f(Min, FVector2f(Max.X, FMath::Min(Max.Y, Min.Y + RowHeight))));
	};
	// The windows that are parts of the HUD (the sheet's win.* groups), where they stand now.
	TArray<SBSHudRoot::FPartRect> Rects;
	Root->GetPartRects(Rects);
	for (const SBSHudRoot::FPartRect& Rect : Rects)
	{
		if (Rect.bVisible && Rect.Group.ToString().StartsWith(TEXT("win.")))
		{
			Add(Rect.Part, Rect.Sheet.Min / Scale, Rect.Sheet.Max / Scale);
		}
	}
	// The layers over the whole picture: the map, the settings or the menu.
	auto Layer = [this, &Add](const TCHAR* Name, const TCHAR* GroupName)
	{
		const FBSUIGroup& Group = Style->Group(GroupName);
		const FVector2f Min = Group.Anchor * Model.DesignSize + Group.Offset - Group.Anchor * Group.Size;
		Add(FName(Name), Min, Min + Group.Size);
	};
	if (Model.bMapOpen)
	{
		Layer(TEXT("map"), TEXT("win.map"));
	}
	if (Model.bSettingsOpen)
	{
		Layer(TEXT("settings"), TEXT("win.settings"));
	}
	else if (Model.bMenuOpen)
	{
		Layer(TEXT("menu"), TEXT("win.pause"));
	}
}

FBox2f UBSUISubsystem::GetToastBox() const
{
	if (!Style.IsValid())
	{
		return FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	}
	const FBSUIGroup& Toast = Style->Group(TEXT("hud.toast"));
	const FVector2f Min = Toast.Anchor * Model.DesignSize + Toast.Offset - Toast.Anchor * Toast.Size + Model.ToastShift;
	// A loot toast's further rows hang under its sheet's place (polish-002).
	return FBox2f(Min, Min + Toast.Size + FVector2f(0.f, Model.ToastHeightMore()));
}

void UBSUISubsystem::UpdateToastPlace()
{
	Model.ToastShift = FVector2f::ZeroVector;
	if (!Root.IsValid() || !Style.IsValid() || Model.ToastTitle.IsEmpty() || Model.Now - Model.ToastStart > Model.ToastSeconds + 0.5)
	{
		return;
	}
	const UBSUISettings* Config = UBSUISettings::Get();
	const FBSUIGroup& Toast = Style->Group(TEXT("hud.toast"));
	const FVector2f Home = Toast.Anchor * Model.DesignSize + Toast.Offset - Toast.Anchor * Toast.Size;
	// Its height with a loot toast's further rows (polish-002); they hang under the sheet's place.
	const FVector2f Size = Toast.Size + FVector2f(0.f, Model.ToastHeightMore());
	FVector2f Shift = FVector2f::ZeroVector;
	// On a narrow sheet the toast's left end would lie on the target's frame: it moves right by as much.
	const FBSUIGroup& TargetGroup = Style->Group(TEXT("hud.target"));
	const float TargetRight = TargetGroup.Offset.X + TargetGroup.Size.X + 12.f;
	if (Model.Target.bValid && Home.X < TargetRight)
	{
		Shift.X = TargetRight - Home.X;
	}
	// A window beside a person's reaches up under the red line and the toast: the red line goes just over it and the
	// toast over the red line (the painter of the red line has the same numbers: NewsLift in SBSHud.cpp).
	if (IsPartVisible(TEXT("character2")))
	{
		const FBSUIGroup& Beside = Style->Group(TEXT("win.left2"));
		const FBSUIGroup& Error = Style->Group(TEXT("hud.error"));
		const float ErrorTop = Beside.Offset.Y - 6.f - Error.Size.Y;
		Shift.Y = FMath::Min((ErrorTop - 4.f - Size.Y) - Toast.Offset.Y, 0.f);
	}
	// No window's title row and close control under the toast, whichever window is open: the toast goes over the
	// highest window it would lie on; where that would take it off the picture (the map), under the title rows.
	TArray<TPair<FName, FBox2f>> Rows;
	GatherWindowTitleRows(Rows);
	// The title at the top is one more thing the toast must not lie on (a toast lifted over a window beside a
	// person's would reach up to it): it goes under the title's plates then.
	FBSUIBannerLayout Banner;
	BSUILayBanner(*Style, FMath::Max(Model.Scale, 0.01f), Model, BSUIBannerMin(*Style, Model.DesignSize), Banner);
	if (Banner.bShown)
	{
		Rows.Emplace(TEXT("banner"), Banner.bSub ? (Banner.SubPlate + Banner.NamePlate) : Banner.NamePlate);
	}
	const float Gap = Config->ToastWindowGap;
	bool bUnder = false;
	for (int32 Try = 0; Try < 4 && Rows.Num() > 0; ++Try)
	{
		const FVector2f Min = Home + Shift;
		const FVector2f Max = Min + Size;
		float Over = TNumericLimits<float>::Max();
		float Under = -TNumericLimits<float>::Max();
		bool bCovers = false;
		for (const TPair<FName, FBox2f>& Row : Rows)
		{
			const FBox2f& Box = Row.Value;
			if (Min.X < Box.Max.X + Gap - 0.05f && Box.Min.X - Gap + 0.05f < Max.X && Min.Y < Box.Max.Y + Gap - 0.05f && Box.Min.Y - Gap + 0.05f < Max.Y)
			{
				bCovers = true;
				Over = FMath::Min(Over, Box.Min.Y - Gap - Size.Y);
				Under = FMath::Max(Under, Box.Max.Y + Gap);
			}
		}
		if (!bCovers)
		{
			break;
		}
		bUnder = bUnder || Over < 4.f;
		Shift.Y = (bUnder ? Under : Over) - Home.Y;
	}
	Model.ToastShift = Shift;
}

void UBSUISubsystem::AddChatLine(const FString& Text, FName ColorToken, bool bCombat)
{
	Chat.AddLocal(Text, ColorToken, bCombat, Model.Now, Settings ? Settings->ChatKeptLines : 300);
}

void UBSUISubsystem::AddLocalError(const FString& Text)
{
	AddChatLine(Text, TEXT("chat.error"), false);
}

void UBSUISubsystem::SetActionSlot(int32 Index, const FBSUIActionSlot& Slot)
{
	if (Model.Slots.IsValidIndex(Index))
	{
		const double Pressed = Model.Slots[Index].PressedAt;
		Model.Slots[Index] = Slot;
		Model.Slots[Index].PressedAt = FMath::Max(Pressed, Slot.PressedAt);
		if (Model.Slots[Index].KeyLabel.IsEmpty())
		{
			Model.Slots[Index].KeyLabel = KeyLabel(UBSKeyMap::SlotKey(Index), true);
		}
	}
}

// ---------------------------------------------------------------------------------------------- the player's side

float UBSUISubsystem::GetInterfaceScale() const
{
	const UBSUISettings* Config = UBSUISettings::Get();
	return FMath::Clamp(UBSUIUserSettings::Get()->InterfaceScale, Config->MinInterfaceScale, Config->MaxInterfaceScale);
}

void UBSUISubsystem::SetInterfaceScale(float NewScale)
{
	const UBSUISettings* Config = UBSUISettings::Get();
	UBSUIUserSettings* User = UBSUIUserSettings::Get();
	User->InterfaceScale = FMath::Clamp(NewScale, Config->MinInterfaceScale, Config->MaxInterfaceScale);
	User->SaveConfig();
}

void UBSUISubsystem::SetPartVisible(FName Part, bool bVisible)
{
	if (bVisible)
	{
		HiddenParts.Remove(Part);
	}
	else
	{
		HiddenParts.Add(Part);
	}
}

void UBSUISubsystem::ReportScale(float Scale, const FVector2f& ViewportSize, const FVector2f& DesignSize)
{
	Model.Scale = Scale;
	Model.ViewportSize = ViewportSize;
	Model.DesignSize = DesignSize;
}

FVector2f UBSUISubsystem::WorldToMapUV(const FVector2f& World, bool bAsHero) const
{
	const UBSUISettings* Config = UBSUISettings::Get();
	const float PerPixel = FMath::Max(Config->MapCmPerPlanPixel, 1.f);
	// A test may pretend the hero stands elsewhere in the zone; the map's own names stay where they are.
	const FVector2f At = bAsHero ? World + DebugMapOffset : World;
	return FVector2f(
		(At.X / PerPixel + static_cast<float>(Config->MapPlanOrigin.X)) / static_cast<float>(Config->MapPlanSize.X),
		(At.Y / PerPixel + static_cast<float>(Config->MapPlanOrigin.Y)) / static_cast<float>(Config->MapPlanSize.Y));
}

namespace BSMapView
{
	/** The middle of the shown part, kept so that the part never reaches past the picture's edges, axis by axis. */
	FVector2f KeepInside(const FVector2f& Centre, float Zoom)
	{
		const float Half = 0.5f / FMath::Max(Zoom, 1.f);
		return FVector2f(FMath::Clamp(Centre.X, Half, 1.f - Half), FMath::Clamp(Centre.Y, Half, 1.f - Half));
	}
}

UBSUISubsystem::FMapView UBSUISubsystem::GetMapView() const
{
	const UBSUISettings* Config = UBSUISettings::Get();
	FMapView View;
	const float Seconds = Config->MapZoomSeconds;
	const float Done = Seconds > 0.f ? FMath::Clamp(static_cast<float>(Model.Now - MapZoomSince) / Seconds, 0.f, 1.f) : 1.f;
	// Eased out, and even in the zoom's logarithm: a notch looks the same size near and far.
	const float Eased = 1.f - FMath::Pow(1.f - Done, 3.f);
	View.Zoom = FMath::Exp(FMath::Lerp(FMath::Loge(FMath::Max(MapZoomFrom, 1.f)), FMath::Loge(FMath::Max(MapZoomTo, 1.f)), Eased));
	// The anchor (the place under the pointer when the wheel turned) stays where it was on the screen, unless an edge stops it.
	View.Centre = BSMapView::KeepInside(MapAnchorUV - (MapAnchorAt - FVector2f(0.5f, 0.5f)) / View.Zoom, View.Zoom);
	return View;
}

FVector2f UBSUISubsystem::WorldToMapView(const FVector2f& World, bool bAsHero) const
{
	return GetMapView().ToShown(WorldToMapUV(World, bAsHero));
}

void UBSUISubsystem::ZoomMap(float Notches, const FVector2f& At)
{
	const UBSUISettings* Config = UBSUISettings::Get();
	const float Target = FMath::Clamp(MapZoomTo * FMath::Pow(FMath::Max(Config->MapZoomStep, 1.01f), Notches), 1.f, FMath::Max(Config->MapZoomMax, 1.f));
	if (FMath::IsNearlyEqual(Target, MapZoomTo, 1.e-4f))
	{
		return;   // at an end of the range the wheel does nothing more
	}
	// The ease starts from the view as it is shown now, so a notch during another's ease does not jump.
	const FMapView Now = GetMapView();
	MapAnchorAt = FVector2f(FMath::Clamp(At.X, 0.f, 1.f), FMath::Clamp(At.Y, 0.f, 1.f));
	MapAnchorUV = Now.ToUV(MapAnchorAt);
	MapZoomFrom = Now.Zoom;
	MapZoomTo = Target;
	MapZoomSince = Model.Now;
	if (Config->bDebugLog)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the map's zoom goes from %.3f to %.3f towards %.3f, %.3f of the shown picture"), Now.Zoom, Target, MapAnchorAt.X, MapAnchorAt.Y);
	}
}

void UBSUISubsystem::DragMap(const FVector2f& Moved)
{
	// From the view as shown (kept inside), so that a drag back from beyond an edge moves the picture at once.
	const FMapView Now = GetMapView();
	MapAnchorUV = Now.ToUV(MapAnchorAt) - Moved / Now.Zoom;
}

void UBSUISubsystem::ResetMapView()
{
	MapZoomFrom = MapZoomTo = 1.f;
	MapZoomSince = -1000.0;
	MapAnchorUV = MapAnchorAt = FVector2f(0.5f, 0.5f);
}

bool UBSUISubsystem::IsMapZoomed() const
{
	return MapZoomTo > 1.0001f || GetMapView().Zoom > 1.0001f;
}

void UBSUISubsystem::ZoomMinimap(int32 Steps)
{
	if (!Settings || Settings->MinimapZoomSteps.Num() == 0)
	{
		return;
	}
	Model.MinimapStep = FMath::Clamp(Model.MinimapStep + Steps, 0, Settings->MinimapZoomSteps.Num() - 1);
	Model.MinimapCmPerPixel = Settings->MinimapZoomSteps[Model.MinimapStep];
}

void UBSUISubsystem::ToggleMount()
{
	ACharacter* Hero = GetHero();
	if (!Hero)
	{
		return;
	}
	Model.MountSlot.PressedAt = Model.Now;
	// The same call as the H key's and the whistle's: his own mount (until 30 Nov 2026 the button always called the
	// stable's default, whatever he had chosen), and only once he may ride.
	UBSMountComponent* Mount = GetHeroMount(Hero);
	const EBSMountCall Did = Mount->CallFromPlayer();
	if (Did == EBSMountCall::NotYet || Did == EBSMountCall::Refused)
	{
		ShowError(Did == EBSMountCall::NotYet && !Mount->GetNotYetText().IsEmpty() ? Mount->GetNotYetText() : FString(BSLOC("You cannot mount now")));
	}
}

// PressSlot is in BSUIActionBar.cpp, with the bar's layout.

void UBSUISubsystem::HandleMountState(EBSMountState NewState, FName MountId)
{
	// The slot flashes when the hero gets on or off, whatever asked for it: the button, the H key, a test.
	if (NewState == EBSMountState::GettingOn || NewState == EBSMountState::GettingOff)
	{
		Model.MountSlot.PressedAt = Model.Now;
	}
}

void UBSUISubsystem::SetDebugVitals(float HealthFraction, float ResourceFraction)
{
	DebugHealth = HealthFraction;
	DebugResource = ResourceFraction;
}

AActor* UBSUISubsystem::FindUnitByName(const FString& Name) const
{
	const FBSUIPlate* Plate = FindPlateByName(Name, false);
	return Plate ? Plate->Actor.Get() : nullptr;
}

const FBSUIPlate* UBSUISubsystem::FindPlateByName(const FString& Name, bool bIncludeHero) const
{
	const bool bNearest = Name.IsEmpty() || Name.Equals(TEXT("nearest"), ESearchCase::IgnoreCase);
	// A test names somebody of two words with an underscore (the console cuts at a space).
	const FString Spaced = Name.Replace(TEXT("_"), TEXT(" "));
	const AActor* Exclude = bIncludeHero ? nullptr : GetHero();
	const FBSUIPlate* Nearest = nullptr;
	for (const FBSUIPlate& Plate : Model.Plates)
	{
		if (Plate.Actor.IsValid() && Plate.Actor.Get() != Exclude && (!Nearest || Plate.Distance < Nearest->Distance)
			&& (bNearest || Plate.Info.Name.Equals(Name, ESearchCase::IgnoreCase) || Plate.Info.Name.Equals(Spaced, ESearchCase::IgnoreCase)))
		{
			Nearest = &Plate;
		}
	}
	return Nearest;
}

// ---------------------------------------------------------------------------------------------- chat

void UBSUISubsystem::HandleChatMessage(const FBSChatMessage& Message)
{
	Chat.AddMessage(Message, Model.Now, Settings ? Settings->ChatKeptLines : 300);

	// A say near the player also rises as a bubble over the speaker's head.
	if (!Settings || !Settings->bChatBubbles || Message.Channel != EBSChatChannel::Say || Settings->MaxBubbles <= 0)
	{
		return;
	}
	// Online, a player's line names his hero (BSNetChat.cpp): another player's bubble rises over him, not over ours. A
	// line from the server without his hero (not on this machine) rises over nobody: never over a namesake.
	AActor* Speaker = Message.Speaker.Get();
	if (!Speaker && !Message.bTyped)
	{
		if (Message.Sender.bIsPlayer)
		{
			Speaker = GetHero();
		}
		else if (const UBSAIPlayerSubsystem* AI = BoundAI.Get())
		{
			if (AI->GetPlayers().IsValidIndex(Message.AIPlayerId))
			{
				Speaker = AI->GetPlayers()[Message.AIPlayerId].Hero.Get();
			}
		}
	}
	if (!Speaker && !Message.bTyped && !Message.Sender.bIsPlayer && Message.AIPlayerId < 0)
	{
		// A person of the world (an NPC) speaks: the unit of that name on a name plate.
		Speaker = FindUnitByName(Message.Sender.Name);
	}
	if (!Speaker || FVector::Dist(Speaker->GetActorLocation(), Model.HeroLocation) > Settings->BubbleDistance)
	{
		return;
	}
	// The person whose quest window is open has no bubble while it is (polish-002): his words are in the window. Kept
	// out here as they come, and swept each update besides (UpdateQuestWindows), so none is left when it closes.
	if (IsQuestDialogSpeaker(Speaker))
	{
		return;
	}
	// One bubble a speaker: a new line takes the old one's place.
	Model.Bubbles.RemoveAll([Speaker](const FBSUIBubble& Bubble) { return Bubble.Speaker.Get() == Speaker; });
	FBSUIBubble Bubble;
	Bubble.Text = Message.Text;
	Bubble.Speaker = Speaker;
	Bubble.ColorToken = FBSUIChatModel::ChannelColor(Message.Channel);
	Bubble.Start = Model.Now;
	Bubble.HoldSeconds = 2.5f + 0.06f * static_cast<float>(Message.Text.Len());
	Bubble.bOverPlate = !Message.Sender.bIsPlayer || (bOwnPlateChosen ? bOwnPlate : Settings->bShowOwnNameplate);
	Model.Bubbles.Add(MoveTemp(Bubble));
	while (Model.Bubbles.Num() > Settings->MaxBubbles)
	{
		Model.Bubbles.RemoveAt(0);
	}
}

void UBSUISubsystem::HandleInvite(int32 AIPlayerId, const FString& Text)
{
	FBSHeroIdentity Who;
	const UBSAIPlayerSubsystem* AI = BoundAI.Get();
	if (AI && AI->GetIdentity(AIPlayerId, Who))
	{
		// A guild's invite that came since the last look (it has no event) came before this one: see it first.
		if (AI->GetPendingGuildInvite() != LastGuildInvite)
		{
			UpdateInvites();
		}
		LastPartyInvite = AIPlayerId;
		PartyInviteAt = StampInvite();
		// With a guild's invite already waiting, the line says how to answer this one by name.
		FBSHeroIdentity Other;
		if (AI->GetIdentity(AI->GetPendingGuildInvite(), Other))
		{
			AddChatLine(BSFMT("{Name} invites you to a group. Type /accept group or /decline; {Other}'s guild invite waits too, and /accept alone answers that older one.",
				FBSArg::Plain(TEXT("Name"), Who.Name), FBSArg::Plain(TEXT("Other"), Other.Name)), TEXT("chat.system"), false);
		}
		else
		{
			AddChatLine(BSFMT("{Name} invites you to a group. Type /accept or /decline.", FBSArg::Plain(TEXT("Name"), Who.Name)), TEXT("chat.system"), false);
		}
	}
}

void UBSUISubsystem::OpenChatInput(const FString& StartText)
{
	if (Root.IsValid() && Root->GetChat().IsValid() && IsPartVisible(TEXT("chat")))
	{
		Chat.LastActivity = Model.Now;
		Root->GetChat()->OpenInput(StartText);
	}
}

void UBSUISubsystem::CloseChatInput()
{
	if (Root.IsValid() && Root->GetChat().IsValid())
	{
		Root->GetChat()->CloseInput(true);
	}
}

void UBSUISubsystem::OnKeyChat()
{
	OpenChatInput();
}

void UBSUISubsystem::OnKeySlash()
{
	// The slash itself arrives as a typed character once the line has the keyboard.
	OpenChatInput();
}

void UBSUISubsystem::OnKeyEscape()
{
	if (UBSUISettings::Get()->bDebugLog)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: Escape (bag %d, map %d, character %d, menu %d, settings %d, target %s)"), Model.bBagOpen ? 1 : 0, Model.bMapOpen ? 1 : 0,
			Model.bCharacterOpen ? 1 : 0, Model.bMenuOpen ? 1 : 0, Model.bSettingsOpen ? 1 : 0, TargetActor.IsValid() ? *TargetActor->GetName() : TEXT("none"));
	}
	// A window first: Escape closes the one on top and does nothing else (while one is open this key is the
	// interface's alone, see UpdateEscapeKey).
	if (CloseTopWindow())
	{
		return;
	}
	// Combat hears Escape too: it stops a cast if one runs, else clears its target. One press does one thing:
	// if a cast is running, or combat ended one on this very press, the target stays.
	if (Model.Cast.EndKind == 0)
	{
		if (!bCastFromCombat)
		{
			EndCast(true);
		}
		return;
	}
	if (Model.Now - Model.Cast.End < 0.05 && Model.Cast.EndKind == 2)
	{
		return;
	}
	if (TargetActor.IsValid() || !ChosenThing.IsNone())
	{
		ChosenThing = NAME_None;
		SetTarget(nullptr);
		MarksGatheredAt = -1000.0;
		return;
	}
	// Combat may have cleared the target on this very press, before the interface heard the key.
	if (Model.Now - Model.TargetSince < 0.05)
	{
		return;
	}
	// Nothing left to put away: the menu.
	SetWindowOpen(TEXT("menu"), true);
}

bool UBSUISubsystem::ConsumeChannelCommand(FString& InOutText)
{
	// "/g hello": once the space after the command is typed the channel is chosen and the command goes.
	if (!InOutText.StartsWith(TEXT("/")))
	{
		return false;
	}
	int32 Space = INDEX_NONE;
	if (!InOutText.FindChar(TEXT(' '), Space))
	{
		return false;
	}
	const FString Command = InOutText.Mid(1, Space - 1).ToLower();
	FString Rest = InOutText.Mid(Space + 1);
	if (Command == TEXT("s") || Command == TEXT("say"))
	{
		Chat.TypeChannel = EBSChatChannel::Say;
	}
	else if (Command == TEXT("z") || Command == TEXT("zone"))
	{
		Chat.TypeChannel = EBSChatChannel::Zone;
	}
	else if (Command == TEXT("g") || Command == TEXT("guild"))
	{
		Chat.TypeChannel = EBSChatChannel::Guild;
	}
	else if (Command == TEXT("p") || Command == TEXT("party"))
	{
		Chat.TypeChannel = EBSChatChannel::Party;
	}
	else if (Command == TEXT("r") || Command == TEXT("reply"))
	{
		if (Chat.LastWhisperFrom.IsEmpty())
		{
			return false;
		}
		Chat.TypeChannel = EBSChatChannel::Whisper;
		Chat.WhisperTo = Chat.LastWhisperFrom;
	}
	else if (Command == TEXT("w") || Command == TEXT("whisper") || Command == TEXT("tell") || Command == TEXT("t"))
	{
		// A whisper needs its name too: "/w Corin ".
		FString To;
		FString Words;
		if (!FBSUIChatModel::ReadWhisper(Rest, To, Words))
		{
			return false;
		}
		Chat.TypeChannel = EBSChatChannel::Whisper;
		Chat.WhisperTo = To;
		Rest = Words;
	}
	else
	{
		return false;
	}
	InOutText = Rest;
	return true;
}

bool UBSUISubsystem::RunEmote(const FEmote& Emote, FName Command)
{
	// The hero plays it first, as the wheel's choice does (BSUIEmotes.cpp): one refused says why in red and posts nothing.
	if (!RequestPlayerEmote(Command))
	{
		return false;
	}
	UBSChatSubsystem* GameChat = UBSChatSubsystem::Get(this);
	if (!GameChat)
	{
		return true;
	}
	// "You wave." or, with someone targeted, "You wave at Corin." (Online the server sends the emote to the players near
	// him, and this line comes back from it: BSNetChat.)
	FString Line = Emote.You;
	const bool bAimed = Model.Target.bValid && !Emote.YouAt.IsEmpty() && TargetActor.Get() != GetHero();
	if (bAimed)
	{
		Line = Emote.YouAt.Replace(TEXT("{target}"), *Model.Target.Name);
	}
	GameChat->PostEmoteCommandFromPlayer(Command, Line, bAimed ? TargetActor.Get() : nullptr, bAimed ? Model.Target.Name : FString());
	// The AI players answer where the design has them answer (a wave back, a bow).
	if (UBSAIPlayerSubsystem* AI = BoundAI.Get())
	{
		AI->PlayerEmoted(Command);
	}
	return true;
}

FString UBSUISubsystem::EmoteLineFor(const FString& Command, bool bOwn, bool bAtYou, const FString& Name, const FString& TargetName) const
{
	const FEmote* Emote = Emotes.Find(Command.ToLower());
	if (!Emote)
	{
		return FString();
	}
	// (The line comes as words a person typed, never looked up again: its sentence is put into this client's language
	// here, before the names go in.)
	if (bOwn)
	{
		return TargetName.IsEmpty() || Emote->YouAt.IsEmpty() ? FBSText::Tr(Emote->You)
			: FBSText::Tr(Emote->YouAt).Replace(TEXT("{target}"), *TargetName);
	}
	const FString& Told = bAtYou && !Emote->OtherAtYou.IsEmpty() ? Emote->OtherAtYou : Emote->Other;
	return Told.IsEmpty() ? FString() : FBSText::Tr(Told).Replace(TEXT("{name}"), *Name);
}

void UBSUISubsystem::SubmitChat(const FString& Typed)
{
	FString Text = Typed.TrimStartAndEnd();
	if (Text.IsEmpty())
	{
		return;
	}
	UBSChatSubsystem* GameChat = UBSChatSubsystem::Get(this);
	UBSAIPlayerSubsystem* AI = BoundAI.Get();
	if (!GameChat)
	{
		return;
	}
	Chat.ScrollRows = 0;
	Chat.bCombatTab = false;

	if (Text.StartsWith(TEXT("/")))
	{
		// A channel command with text after it: "/z anyone for the tower?"
		FString WithSpace = Text + TEXT(" ");
		if (ConsumeChannelCommand(WithSpace))
		{
			Text = WithSpace.TrimStartAndEnd();
			if (Text.IsEmpty())
			{
				return;   // only the channel was chosen
			}
		}
		else
		{
			FString Command = Text.Mid(1);
			FString Rest;
			int32 Space = INDEX_NONE;
			if (Command.FindChar(TEXT(' '), Space))
			{
				Rest = Command.Mid(Space + 1).TrimStartAndEnd();
				Command = Command.Left(Space);
			}
			Command = Command.ToLower();

			if (const FEmote* Emote = Emotes.Find(Command))
			{
				RunEmote(*Emote, Emote->Animation);
			}
			else if (Command == TEXT("e") || Command == TEXT("em") || Command == TEXT("me"))
			{
				if (!Rest.IsEmpty())
				{
					GameChat->PostEmoteFromPlayer(Rest);
				}
			}
			else if (Command == TEXT("accept") || Command == TEXT("join") || Command == TEXT("yes"))
			{
				// The older of two waiting invites, or the one named: /accept party, /accept guild.
				AnswerInvite(Rest);
			}
			else if ((Command == TEXT("decline") || Command == TEXT("no")) && FBSUIPartyLines::AnswerOnline(this, false, Rest))
			{
				// Online: a real player's party; the server takes the answer (BSUIParty.cpp).
			}
			else if (Command == TEXT("decline") || Command == TEXT("no"))
			{
				if (AI)
				{
					AI->DeclineInvite();
				}
				AddChatLine(BSLOC("You decline."), TEXT("chat.system"), false);
			}
			else if (Command == TEXT("invite") || Command == TEXT("inv"))
			{
				// /invite Maera asks her into the group; /invite alone asks the target.
				InviteToParty(Rest);
			}
			else if (Command == TEXT("hdv") || Command == TEXT("auction"))
			{
				ShowMarket(true, Rest);
				if (!bMarketOpen) AddLocalError(BSLOC("The auction house is unavailable on this server."));
			}
			else if (Command == TEXT("trade"))
			{
				UBSP2PTradeSubsystem* P2P = UBSP2PTradeSubsystem::Get(this);
				FString TargetName = Rest.TrimStartAndEnd();
				if (TargetName.IsEmpty() && Model.Target.bValid)
				{
					TargetName = Model.Target.Name;
				}
				if (!P2P || !FBSNet::IsJoinedClient(GetWorld()))
				{
					AddLocalError(BSLOC("Player trading is only available online."));
				}
				else if (TargetName.IsEmpty())
				{
					AddLocalError(BSLOC("Trade with whom? Type /trade and a name, or target a player first."));
				}
				else
				{
					P2P->SendInvite(TargetName);
				}
			}
			else if (Command == TEXT("gfound") || Command == TEXT("ginvite") || Command == TEXT("gaccept") || Command == TEXT("gdecline") || Command == TEXT("gleave") || Command == TEXT("gkick") || Command == TEXT("groster"))
			{
				UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(this);
				if (!Guilds || !FBSNet::IsJoinedClient(GetWorld()))
				{
					AddLocalError(BSLOC("Player guilds are only available online."));
				}
				else if (Command == TEXT("gfound"))
				{
					const FString Name = Rest.TrimStartAndEnd();
					if (Name.IsEmpty())
					{
						AddLocalError(BSLOC("Usage: /gfound <guild name>"));
					}
					else
					{
						Guilds->SendFound(Name);
					}
				}
				else if (Command == TEXT("ginvite"))
				{
					FString TargetName = Rest.TrimStartAndEnd();
					if (TargetName.IsEmpty() && Model.Target.bValid)
					{
						TargetName = Model.Target.Name;
					}
					if (TargetName.IsEmpty())
					{
						AddLocalError(BSLOC("Invite whom? Type /ginvite and a name, or target a player first."));
					}
					else
					{
						Guilds->SendInvite(TargetName);
					}
				}
				else if (Command == TEXT("gaccept"))
				{
					Guilds->SendAccept();
				}
				else if (Command == TEXT("gdecline"))
				{
					Guilds->SendDecline();
				}
				else if (Command == TEXT("gleave"))
				{
					Guilds->SendLeave();
				}
				else if (Command == TEXT("gkick"))
				{
					const FString TargetName = Rest.TrimStartAndEnd();
					if (!TargetName.IsEmpty())
					{
						Guilds->SendKick(TargetName);
					}
				}
				else if (Command == TEXT("groster"))
				{
					const FBSGuildClientView& GV = Guilds->GetClientView();
					if (!GV.bInGuild)
					{
						AddLocalError(BSLOC("You are not in a guild."));
					}
					else
					{
						FString List;
						for (int32 I = 0; I < GV.Members.Num(); ++I)
						{
							if (I > 0) { List += TEXT(", "); }
							List += FString::Printf(TEXT("%s (%s)"), *GV.Members[I].Name, *GV.Members[I].Rank);
						}
						AddChatLine(BSFMT("<{Guild}> ({Count}): {Members}",
							FBSArg::Plain(TEXT("Guild"), GV.GuildName),
							{ TEXT("Count"), GV.Members.Num() },
							FBSArg::Plain(TEXT("Members"), List)), TEXT("chat.system"), false);
					}
				}
			}
			else if (Command == TEXT("leave") && FBSUIPartyLines::LeaveOnline(this))
			{
				// Online: the server is asked (BSUIParty.cpp).
			}
			else if (Command == TEXT("leave"))
			{
				int32 Left = 0;
				if (AI)
				{
					TArray<int32> Members;
					for (const FBSAIPlayer& Player : AI->GetPlayers())
					{
						if (Player.bInPlayerParty)
						{
							Members.Add(Player.Id);
						}
					}
					for (int32 Id : Members)
					{
						AI->SetInPlayerParty(Id, false);
						++Left;
					}
				}
				if (Left > 0)
				{
					AddChatLine(BSLOC("You leave the group."), TEXT("chat.system"), false);
				}
				else
				{
					AddLocalError(BSLOC("You are not in a group."));
				}
			}
			else if (Command == TEXT("w") || Command == TEXT("whisper") || Command == TEXT("tell") || Command == TEXT("t") || Command == TEXT("r") || Command == TEXT("reply"))
			{
				AddLocalError(Command.StartsWith(TEXT("r")) ? BSLOC("Nobody has whispered to you.") : BSLOC("Whisper to whom? /w name text"));
			}
			else
			{
				AddLocalError(BSFMT("There is no command /{Command}.", FBSArg::Typed(TEXT("Command"), Command)));
			}
			return;
		}
	}

	// Plain text, to the channel in use. (Online the server judges a guild line and a whisper's name: BSNetChat.)
	const FBSHeroIdentity Me = GameChat->GetPlayerIdentity();
	switch (FBSNet::IsJoinedClient(GetWorld()) ? EBSChatChannel::Say : Chat.TypeChannel)
	{
	case EBSChatChannel::Guild:
		if (Me.Guild.IsEmpty())
		{
			AddLocalError(BSLOC("You are not in a guild."));
			return;
		}
		break;
	case EBSChatChannel::Whisper:
	{
		// A whisper reaches only someone who is in the zone now.
		bool bOnline = false;
		if (AI)
		{
			for (const FBSAIPlayer& Player : AI->GetPlayers())
			{
				if (Player.bOnline && Player.Entry.Identity.Name.Equals(Chat.WhisperTo, ESearchCase::IgnoreCase))
				{
					Chat.WhisperTo = Player.Entry.Identity.Name;
					bOnline = true;
					break;
				}
			}
		}
		if (!bOnline)
		{
			AddLocalError(BSFMT("No player named {Name} is in the zone.", FBSArg::Typed(TEXT("Name"), Chat.WhisperTo)));
			// The next line is not whispered to nobody.
			Chat.TypeChannel = EBSChatChannel::Say;
			Chat.WhisperTo.Reset();
			return;
		}
		break;
	}
	default:
		break;
	}
	GameChat->PostFromPlayer(Chat.TypeChannel, Text, Chat.TypeChannel == EBSChatChannel::Whisper ? Chat.WhisperTo : FString());

	// "yes" to an open invite, said in any channel, is taken as yes.
	const FString Lower = Text.ToLower();
	if (AI && (Lower == TEXT("yes") || Lower == TEXT("y") || Lower == TEXT("ok") || Lower == TEXT("sure") || Lower == TEXT("inv")))
	{
		if (AI->GetPendingGuildInvite() != INDEX_NONE && GuildInviteRefused())
		{
			// (Not before the guild quest, nor during the wait after a leave: the chat has said why.)
		}
		else if (AI->GetPendingGuildInvite() != INDEX_NONE && AI->AcceptGuildInvite())
		{
			AddChatLine(BSFMT("You have joined <{Guild}>.", { TEXT("Guild"), GameChat->GetPlayerIdentity().Guild }), TEXT("chat.system"), false);
			NoteGuildChanged();
		}
		else if (AI->GetPendingInvite() != INDEX_NONE && AI->AcceptInvite())
		{
			AddChatLine(BSLOC("You have joined the group."), TEXT("chat.system"), false);
		}
	}
}

// ---------------------------------------------------------------------------------------------- the report

void UBSUISubsystem::LogState() const
{
	if (!Root.IsValid() || !Style.IsValid())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: no HUD (enabled %d, hero %d)"), UBSUISettings::Get()->bEnabled ? 1 : 0, GetHero() ? 1 : 0);
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: picture %.0f x %.0f, scale %.3f (the player's %.2f), sheet %.0f x %.0f design pixels"),
		Model.ViewportSize.X, Model.ViewportSize.Y, Model.Scale, GetInterfaceScale(), Model.DesignSize.X, Model.DesignSize.Y);

	int32 Assets = 0, Files = 0, Missing = 0, NotLoaded = 0;
	Style->CountPieces(Assets, Files, Missing, NotLoaded);
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: kit %d pieces: %d drawn from assets, %d from files, %d as plain boxes, %d not needed yet; fonts %s"),
		Style->NumPieces(), Assets, Files, Missing, NotLoaded, *Style->DescribeFonts());

	if (Missing > 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: plain boxes: %s"), *Style->DescribeMissing());
	}

	// Every group: where the sheet puts it, where its widget is, and whether any two lie over each other.
	TArray<SBSHudRoot::FPartRect> Rects;
	Root->GetPartRects(Rects);
	for (const SBSHudRoot::FPartRect& Rect : Rects)
	{
		const FString Widget = Rect.bVisible
			? FString::Printf(TEXT("widget %.0f,%.0f to %.0f,%.0f"), Rect.Widget.Min.X, Rect.Widget.Min.Y, Rect.Widget.Max.X, Rect.Widget.Max.Y)
			: FString(TEXT("hidden"));
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: part %-10s %-14s sheet %.0f,%.0f to %.0f,%.0f  %s"),
			*Rect.Part.ToString(), *Rect.Group.ToString(), Rect.Sheet.Min.X, Rect.Sheet.Min.Y, Rect.Sheet.Max.X, Rect.Sheet.Max.Y, *Widget);
	}
	int32 Overlaps = 0;
	int32 OffScreen = 0;
	FString Covers;
	static const TSet<FName> Passing = { TEXT("banner"), TEXT("error"), TEXT("toast") };   // news in the upper middle, there for seconds
	for (int32 A = 0; A < Rects.Num(); ++A)
	{
		const FBox2f& First = Rects[A].Sheet;
		if (First.Min.X < -0.5f || First.Min.Y < -0.5f || First.Max.X > Model.ViewportSize.X + 0.5f || First.Max.Y > Model.ViewportSize.Y + 0.5f)
		{
			++OffScreen;
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: OFF THE PICTURE: %s"), *Rects[A].Part.ToString());
		}
		if (Passing.Contains(Rects[A].Part))
		{
			continue;
		}
		for (int32 B = A + 1; B < Rects.Num(); ++B)
		{
			if (Passing.Contains(Rects[B].Part))
			{
				continue;
			}
			const FBox2f& Second = Rects[B].Sheet;
			if (First.Min.X < Second.Max.X && Second.Min.X < First.Max.X && First.Min.Y < Second.Max.Y && Second.Min.Y < First.Max.Y)
			{
				// A window is a layer over the HUD: it may cover a part of it while it is open. Two parts of the HUD
				// must not touch, and neither must two windows.
				// The character window, the log and a person's window are never on the screen together.
				// Nor are a vendor's and a trainer's, which share that place; and the bag is one of its two widths.
				static const TSet<FName> OneAtATime = { TEXT("character"), TEXT("log"), TEXT("quest"), TEXT("mount"), TEXT("vendor"), TEXT("trainer"), TEXT("character2"), TEXT("bag"), TEXT("bag32") };
				if (OneAtATime.Contains(Rects[A].Part) && OneAtATime.Contains(Rects[B].Part))
				{
					continue;
				}
				const bool bFirstWindow = Rects[A].Group.ToString().StartsWith(TEXT("win."));
				const bool bSecondWindow = Rects[B].Group.ToString().StartsWith(TEXT("win."));
				if (bFirstWindow != bSecondWindow)
				{
					Covers += FString::Printf(TEXT("%s%s over %s"), Covers.IsEmpty() ? TEXT("") : TEXT(", "),
						*Rects[bFirstWindow ? A : B].Part.ToString(), *Rects[bFirstWindow ? B : A].Part.ToString());
					continue;
				}
				++Overlaps;
				UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: OVERLAP: %s and %s"), *Rects[A].Part.ToString(), *Rects[B].Part.ToString());
			}
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: %d groups, %d overlaps, %d off the picture"), Rects.Num(), Overlaps, OffScreen);
	// The title at the top (the overlaps above leave it out, as news): where it stands and what it lies on.
	BSUICheckBanner(*this, false);
	if (!Covers.IsEmpty())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: windows that cover a part of the HUD while open: %s"), *Covers);
	}

	FString Hidden;
	for (const FName& Part : HiddenParts)
	{
		Hidden += Part.ToString() + TEXT(" ");
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: hidden parts: %s"), Hidden.IsEmpty() ? TEXT("none") : *Hidden);

	const FBSUIUnitState& Player = Model.Player;
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: player '%s' level %d %s, health %.0f/%.0f, resource %s %.0f/%.0f, portrait %s, mounted %d"),
		*Player.Name, Player.Level, *Player.ClassName, Player.Health, Player.MaxHealth,
		Player.bHasResource ? *Player.ResourceToken.ToString() : TEXT("none"), Player.Resource, Player.MaxResource, *Player.Portrait.ToString(), Model.bMounted ? 1 : 0);
	if (Model.Target.bValid)
	{
		if (Model.Target.bCasting)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: the target casts '%s', %.0f %% done"), *Model.Target.CastName, Model.Target.CastShare * 100.f);
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: target '%s' level %d %s, health %.0f/%.0f, portrait %s"),
			*Model.Target.Name, Model.Target.Level, *Model.Target.ClassName, Model.Target.Health, Model.Target.MaxHealth, *Model.Target.Portrait.ToString());
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: target none (the frame is hidden)"));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: place '%s', region '%s'; minimap %.0f cm a pixel (step %d), %d dots; hero at %.0f, %.0f yaw %.0f"),
		*Model.PlaceName, *Model.RegionName, Model.MinimapCmPerPixel, Model.MinimapStep, Model.Dots.Num(), Model.HeroLocation.X, Model.HeroLocation.Y, Model.HeroYaw);
	LogCombatState();
	LogWindowState();
	LogQuestState();
	LogTitleState();
	LogSaveState();
	LogHelpState();
	LogPartyState();
	const TSharedPtr<SBSWorldLayer> World = Root->GetWorldLayer();
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: name plates %d near, %d drawn; bubbles %d; floating texts %d; cast %s"),
		Model.Plates.Num(), World.IsValid() ? World->GetPlatesDrawn() : 0, Model.Bubbles.Num(), Model.Floating.Num(),
		Model.Cast.EndKind == 0 ? *FString::Printf(TEXT("'%s' %.1f s"), *Model.Cast.Name, Model.Cast.Seconds) : TEXT("none"));
	const FBSUIPlateCheck Plates = GetPlateCheck();
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: name plates in the crowd: %d hidden by the world, %d under a bubble or the title, %d put away under nearer plates, %d off their own place; %d drawn whole under another"),
		PlateWork.HiddenNow, Plates.Now.Covered, Plates.Now.NoRoom, Plates.Now.Lifted, Plates.Now.Pairs);

	int32 General = 0, Combat = 0;
	for (const FBSUIChatLine& Line : Chat.Lines)
	{
		(Line.bCombat ? Combat : General) += 1;
	}
	const TSharedPtr<SBSChatWindow> Window = Root->GetChat();
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: chat %d lines on General, %d on Combat; tab %s; %d rows drawn, scrolled %d; input %s; typing to %s%s; %d emotes known"),
		General, Combat, Chat.bCombatTab ? TEXT("Combat") : TEXT("General"), Window.IsValid() ? Window->GetRowsDrawn() : 0, Chat.ScrollRows,
		Window.IsValid() && Window->IsInputOpen() ? *FString::Printf(TEXT("open with '%s'"), *Window->GetInputText()) : TEXT("closed"),
		*UBSChatSubsystem::ChannelName(Chat.TypeChannel), Chat.TypeChannel == EBSChatChannel::Whisper ? *(FString(TEXT(" ")) + Chat.WhisperTo) : TEXT(""), Emotes.Num());
	const int32 First = FMath::Max(Chat.Lines.Num() - 6, 0);
	for (int32 Index = First; Index < Chat.Lines.Num(); ++Index)
	{
		const FBSUIChatLine& Line = Chat.Lines[Index];
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: chat line [%s] %s%s%s"), *Line.ColorToken.ToString(), *Line.Prefix, *Line.Name, *Line.Body);
	}
}
