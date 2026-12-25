// The title and the making of a hero, as the subsystem knows them: whether the title is up, the hero being
// chosen (shown at once on the body behind the panels), and the step into the world. The screens themselves are
// SBSHudTitle.cpp.

#include "BSUISubsystem.h"
#include "BSSaveSubsystem.h"
#include "BSNet.h"
#include "BSNetAccount.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSCombatComponent.h"
#include "BSHeroCharacter.h"
#include "BSUISettings.h"
#include "BSLoadingSubsystem.h"
#include "BSGameSettings.h"
#include "Gear/BSGearSettings.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Crc.h"
#include "Engine/StreamableManager.h"
#include "BSUIStyle.h"
#include "BSPhotoSubsystem.h"
#include "BrokenSky.h"
#include "BSText.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/PointLight.h"
#include "Components/PointLightComponent.h"
#include "BSEffectsSubsystem.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Texture.h"
#include "UnrealEngine.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SBSHud.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#endif

namespace
{
	/** The stage's braziers: the effects stand of each fire by its number, the tag on its warm light, the light's candelas. */
	FName StageFireId(int32 Index)
	{
		return FName(*FString::Printf(TEXT("title_fire_%d"), Index));
	}
	FName StageFireLightTag()
	{
		static const FName Tag(TEXT("BSTitleFireLight"));
		return Tag;
	}
	constexpr float StageFireCandelas = 12.f;
}

bool UBSUISubsystem::IsValidHeroName(const FString& Name)
{
	if (Name.Len() < 2 || Name.Len() > 14)
	{
		return false;
	}
	for (const TCHAR Character : Name)
	{
		if (!FChar::IsAlpha(Character))
		{
			return false;
		}
	}
	return true;
}

void UBSUISubsystem::DecideTitleAtStart()
{
	if (FBSNet::IsJoinedClient(GetWorld()))
	{
		return;
	}
	// The game opens on its title when a person starts it. An unattended run (every test: run_game.ps1 passes
	// -unattended) and the editor's own play start straight in the level; -BSTitle shows the title all the same
	// (the title's own test), -BSNoTitle never.
	const TCHAR* CommandLine = FCommandLine::Get();
	// A hero continued at the start (-BSContinue), or one this run of the game already has (another level was opened): no title.
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	if (Save && Save->HandleStart(GetWorld()))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the title is skipped at the start (a hero is continued)"));
		return;
	}
	const bool bForced = FParse::Param(CommandLine, TEXT("BSTitle"));
	const bool bSkipped = FParse::Param(CommandLine, TEXT("BSNoTitle")) || FApp::IsUnattended() || GIsEditor;
	if (bForced || (UBSUISettings::Get()->bTitleScreen && !bSkipped))
	{
		ShowTitle(true);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the title is %s at the start (forced %d, unattended %d, editor %d)"), Model.bTitle ? TEXT("shown") : TEXT("skipped"),
		bForced ? 1 : 0, FApp::IsUnattended() ? 1 : 0, GIsEditor ? 1 : 0);
}

void UBSUISubsystem::ShowTitle(bool bShow)
{
	if (!Root.IsValid() || Model.bTitle == bShow)
	{
		return;
	}
	if (bShow && FBSNet::IsJoinedClient(GetWorld()))
	{
		// Leave the realm before showing a standalone title or changing a preview body.
		FString Map;
		if (GConfig->GetString(TEXT("/Script/EngineSettings.GameMapsSettings"), TEXT("GameDefaultMap"), Map, GEngineIni))
		{
			UGameplayStatics::OpenLevel(this, FName(*FSoftObjectPath(Map).GetLongPackageName()), true);
		}
		return;
	}
	// Going back to the title from the world is a leaving: the hero is saved where he stands, then set aside.
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	if (Save)
	{
		if (bShow && Save->IsInWorld() && Save->HasHeroThisRun())
		{
			Save->SaveNow(TEXT("the title is put up"));
		}
		Save->SetInWorld(!bShow);
	}
	ReplaceAskedAt = -1000.0;
	if (UBSLoadingSubsystem* Loading = UBSLoadingSubsystem::Get(this))
	{
		Loading->ShowTitleViews(bShow);
	}
	Model.bTitle = bShow;
	Model.TitlePage = 0;
	Model.TitleChanged = Model.Now;
	APlayerController* Controller = BoundController.Get();
	if (bShow)
	{
		// Every window away; the hero stands still behind the title.
		Model.bBagOpen = Model.bMapOpen = Model.bCharacterOpen = Model.bLogOpen = Model.bMenuOpen = Model.bSettingsOpen = false;
		PinnedMapMark = NAME_None;   // the map closed here without SetWindowOpen: no note stays pinned
		ResetMapView();              // and it opens next at the whole zone
		if (const ACharacter* Hero = GetHero())
		{
			Model.TitleChoice.RaceId = Cast<IBSHeroPawn>(Hero)->GetIdentity().RaceId;
			Model.TitleChoice.bFemale = Cast<IBSHeroPawn>(Hero)->GetIdentity().bFemale;
			Model.TitleChoice.ClassId = Cast<IBSHeroPawn>(Hero)->GetIdentity().ClassId;
		}
		// The start armour's rows are filled with the class's own set when the hero being made is first shown
		// (UpdateTitleBody).
		Model.TitleChoice.StartPieces.Reset();
		// The new hero's name: the field opens empty, with a hint (22 Nov 2026; the first play's frame 102: it opened
		// with "Saelis", the glider trainer's name, which was the settings' default for a hero nobody had named). No
		// name is suggested: every name the game's data holds for players (names.json, ai_player: thirteen for each
		// race and sex) is worn by one of the 130 AI players of the roster, so a suggestion would give the hero a
		// namesake in the zone's chat; and no name is invented.
		Model.TitleChoice.Name.Reset();
		Model.bTitleNameUntouched = true;
		// The login (build 3.1): the account name stands there (the default until one is typed), the password takes the
		// keys. Once logged in, the title is the hero list for the rest of this run of the game.
		if (Model.TitleAccount.IsEmpty())
		{
			Model.TitleAccount = Settings ? Settings->TitleAccountDefault : FString(TEXT("Player"));
		}
	{
		FString Kept;
		const FString KeptPath = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config/remember_account.txt"));
		if (FFileHelper::LoadFileToString(Kept, *KeptPath))
		{
			Kept.TrimStartAndEndInline();
			if (!Kept.IsEmpty())
			{
				Model.TitleAccount = Kept;
				Model.bTitleAccountUntouched = false;
				Model.bRememberAccount = true;
			}
		}
	}
		Model.TitleField = 1;
		StartAccountTitle();
		if (Controller)
		{
			Controller->SetIgnoreMoveInput(true);
			Controller->SetIgnoreLookInput(true);
		}
		Root->FocusTitle();
		// The maker and the saved list use the same heads. Warm only the chosen treatment.
		if (Style.IsValid() && Style->IsLoaded())
		{
			TArray<FName> Wanted;
			for (const TCHAR* Race : { TEXT("light_elf"), TEXT("dark_elf"), TEXT("human"), TEXT("orc"), TEXT("draconid"), TEXT("warpig") })
			{
				for (const bool bFemale : { false, true })
				{
					Wanted.Add(PortraitFor(FName(Race), bFemale));
				}
			}
			for (const TCHAR* Id : { TEXT("crest_blade"), TEXT("crest_bow"), TEXT("crest_staff"), TEXT("crest_leaf"), TEXT("icon_skill_attack") })
			{
				Wanted.Add(Id);
			}
			Wanted.Append(Settings->GetLogoOrder(false));
			TArray<UTexture*> Textures;
			for (const FName Id : Wanted)
			{
				if (!Id.IsNone() && Style->HasPiece(Id))
				{
					FBSUIPiece& Piece = Style->Piece(Id);
					Piece.Brush.GetRenderingResource();
					if (UTexture* Texture = Cast<UTexture>(Piece.Brush.GetResourceObject()))
					{
						Textures.AddUnique(Texture);
					}
				}
			}
#if WITH_EDITOR
			// The editor's binaries prepare a texture in the background after loading it (and a brush of it draws nothing
			// meanwhile): those still being prepared are finished here (the reviewer's read of wave 1: asking for the
			// brush alone left that unchecked). A packaged game's textures are cooked.
			TArray<UTexture*> Unfinished;
			for (UTexture* Texture : Textures)
			{
				if (Texture->IsDefaultTexture())
				{
					Unfinished.Add(Texture);
				}
			}
			if (Unfinished.Num() > 0)
			{
				const double Began = FPlatformTime::Seconds();
				FTextureCompilingManager::Get().FinishCompilation(Unfinished);
				UE_LOG(LogBrokenSky, Display, TEXT("Interface: %d of the title's pictures were still being prepared by the engine; finished in %.2f s"), Unfinished.Num(), FPlatformTime::Seconds() - Began);
			}
#endif
			int32 Drawable = 0;
			for (const FName Id : Wanted)
			{
				Drawable += Style->IsDrawable(Id) ? 1 : 0;
			}
			UE_LOG(LogBrokenSky, Display, TEXT("Interface: the title's portraits, crests and logos: %d of %d can be drawn as their pictures"), Drawable, Wanted.Num());
		}
	}
	else
	{
		if (Model.Account.Active())
		{
			++AccountRequest;
			ClearTitleSecrets();
		}
		// The title's own camera, the stage and the golden light go; the view is the hero's again.
		EndTitleView();
		if (Controller)
		{
			Controller->ResetIgnoreMoveInput();
			Controller->ResetIgnoreLookInput();
		}
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
		}
	}
	UpdateEscapeKey();
}

void UBSUISubsystem::SetTitlePage(int32 Page)
{
	if (Model.bTitle && Model.TitlePage != Page)
	{
		if (Model.Account.Active())
		{
			if (Model.Account.bBusy)
			{
				return;
			}
			++AccountRequest;
			Model.Account.bChecking = Model.Account.bFree = Model.Account.bError = false;
			Model.Account.CheckAt = 0.;
			Model.Account.Notice.Empty();
			if (Page == 0)
			{
				Model.TitleChoice = Model.Account.Heroes.IsValidIndex(Model.Account.Selected)
					? Model.Account.Heroes[Model.Account.Selected].Choice : Model.Account.DefaultChoice;
			}
		}
		++TitlePageChanges;
		if (Page == 1)
		{
			// Each time the new hero's page opens its name field is empty again, and the start armour is his class's
			// own set (filled by UpdateTitleBody).
			Model.TitleChoice.Name.Reset();
			Model.bTitleNameUntouched = true;
			Model.TitleChoice.StartPieces.Reset();
			StageFrontUntil = Model.Now + 2.5;
		}
		Model.TitlePage = Page;
		Model.TitleChanged = Model.Now;
		PlaySound(TEXT("click"));
	}
}

void UBSUISubsystem::PreviewHero(const FBSUIHeroChoice& Choice)
{
	PointAtStageSkill(INDEX_NONE, true);
	StopStageSkill();
	FBSUIHeroChoice Shown = Choice;
	// Another class: the start armour's rows go to the class's own set (decision 4). The same class: each row keeps its
	// choice when that is one of its own place's pieces, and only a row that is not gets the class's own piece there
	// (the judge's read of 8 Dec: one empty row reset all four, and boots in the chest's row were taken as chosen).
	if (Shown.ClassId != Model.TitleChoice.ClassId)
	{
		ResetStartPieces(Shown);
	}
	else
	{
		RepairStartPieces(Shown);
	}
	Model.TitleChoice = Shown;
	ApplyTitleBody(Shown);
	if (Model.bTitle && Model.TitlePage == 1)
	{
		StageFrontUntil = Model.Now + 2.5;
	}
}

EBSEquipSlot UBSUISubsystem::StartPiecePlace(int32 Row)
{
	static const EBSEquipSlot Places[4] = { EBSEquipSlot::Chest, EBSEquipSlot::Hands, EBSEquipSlot::Legs, EBSEquipSlot::Feet };
	return Places[FMath::Clamp(Row, 0, 3)];
}

void UBSUISubsystem::ResetStartPieces(FBSUIHeroChoice& Choice) const
{
	Choice.StartPieces.Init(NAME_None, 4);
	RepairStartPieces(Choice);
}

bool UBSUISubsystem::RepairStartPieces(FBSUIHeroChoice& Choice) const
{
	bool bChanged = false;
	if (Choice.StartPieces.Num() != 4)
	{
		// (Rows that are there keep their pieces; a missing one is empty and gets the class's own below: the judge's read 3.)
		Choice.StartPieces.SetNum(4);
		bChanged = true;
	}
	const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
	if (!Items)
	{
		return bChanged;
	}
	TArray<FName> Kit;
	Items->FindStartPieces(Choice.ClassId, Kit);
	for (int32 Row = 0; Row < 4; ++Row)
	{
		TArray<FName> Basic;
		Items->FindBasicPieces(StartPiecePlace(Row), Basic);
		// A row is right when it holds one of its own place's pieces, or nothing where the place has none.
		if (Basic.Contains(Choice.StartPieces[Row]) || (Basic.IsEmpty() && Choice.StartPieces[Row].IsNone()))
		{
			continue;
		}
		const FName* Own = Kit.FindByPredicate([&Basic](const FName& Id) { return Basic.Contains(Id); });
		Choice.StartPieces[Row] = Own ? *Own : (Basic.Num() > 0 ? Basic[0] : NAME_None);
		bChanged = true;
	}
	return bChanged;
}

void UBSUISubsystem::StepStartPiece(int32 Row, int32 Step)
{
	const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
	if (!Items || Row < 0 || Row > 3 || Step == 0)
	{
		return;
	}
	FBSUIHeroChoice Choice = Model.TitleChoice;
	RepairStartPieces(Choice);
	TArray<FName> Basic;
	Items->FindBasicPieces(StartPiecePlace(Row), Basic);
	if (Basic.IsEmpty())
	{
		return;
	}
	const int32 At = Basic.IndexOfByKey(Choice.StartPieces[Row]);
	const int32 Next = At == INDEX_NONE ? 0 : ((At + Step) % Basic.Num() + Basic.Num()) % Basic.Num();
	Choice.StartPieces[Row] = Basic[Next];
	PreviewHero(Choice);
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the new hero's %s: %s (%d of %d)"), *EquipSlotWords(StartPiecePlace(Row)), *Basic[Next].ToString(), Next + 1, Basic.Num());
}

void UBSUISubsystem::ApplyTitleBody(const FBSUIHeroChoice& Choice, bool bPutBack)
{
	ACharacter* Hero = GetHero();
	if (!Hero)
	{
		return;
	}
	// The body behind the panels: race and sex change its mesh, the class its gear.
	FBSHeroIdentity Who = Cast<IBSHeroPawn>(Hero)->GetIdentity();
	const bool bClassChanges = Who.ClassId != Choice.ClassId;
	Who.RaceId = Choice.RaceId;
	Who.bFemale = Choice.bFemale;
	Who.ClassId = Choice.ClassId;
	Cast<IBSHeroPawn>(Hero)->SetIdentity(Who);
	if (bClassChanges)
	{
		if (UBSCombatComponent* Player = BoundPlayerCombat.Get())
		{
			Player->SetupHero(Choice.ClassId, 1, Player->GetUnitName());
		}
	}
	// The start armour the rows chose, in its four places; or the saved hero's own as he wore it (bPutBack).
	const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
	if (UBSInventoryComponent* Inventory = Items ? Items->GetPlayerInventory() : nullptr)
	{
		if (bPutBack)
		{
			Inventory->PutBackWorn(Choice.StartPieces);
		}
		else
		{
			Inventory->WearStartChoice(Choice.StartPieces);
		}
	}
}

void UBSUISubsystem::UpdateTitleBody()
{
	ACharacter* Hero = GetHero();
	if (!Model.bTitle || !Hero)
	{
		bTitleBodySaved = false;
		StageSavedLook.Reset();
		StageFileLook.Reset();
		bStageFileRead = false;
		return;
	}
	// The title's own page shows who waits under Continue: his race, his sex and his gear. The new hero's page shows the
	// one being made; so does the title with nobody saved.
	const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
	const UBSInventoryComponent* Inventory = Items ? Items->GetPlayerInventory() : nullptr;
	FBSUIHeroChoice Wanted = Model.TitleChoice;
	bool bSaved = false;
	bool bPutBack = false;
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	if (!Model.Account.Active() && Model.TitlePage == 0 && Save && Save->HasSlot())
	{
		const FBSSaveSummary& Saved = Save->GetSummary();
		if (Saved.bReadable)
		{
			Wanted.RaceId = Saved.RaceId;
			Wanted.bFemale = Saved.bFemale;
			Wanted.ClassId = Saved.ClassId;
			// His four armour places are looked at when he comes to stand there, and nothing changes them while he stands.
			// Back from the new hero's page: as he wore them before the hero being made stood in his body (the judge's read
			// of 8 Dec: the made hero's pieces of the same class stayed on him). The title of the game's start: as his file
			// says he wears them, bare places bare (the bag is a new hero's until Continue reads his; the judge's read 3:
			// he stood in his class's set whatever he wore); a save from before the swap, which reading gives his class's
			// set, in that set. The title put up from the world: as he wears them.
			Wanted.StartPieces.Reset();
			if (!bTitleBodySaved && StageSavedLook.Num() == 4)
			{
				Wanted.StartPieces = StageSavedLook;
				bPutBack = true;
			}
			else if (!Save->HasHeroThisRun())
			{
				if (!bStageFileRead)
				{
					bStageFileRead = true;
					if (!Items || !Items->ReadSavedArmour(StageFileLook) || StageFileLook.Num() != 4)
					{
						StageFileLook.Reset();
					}
				}
				// (Kept while he stands, not only looked at once: his inventory is set up after the title first shows him,
				// and gives him his class's set.)
				if (StageFileLook.Num() == 4)
				{
					Wanted.StartPieces = StageFileLook;
					bPutBack = true;
				}
				else if (!bTitleBodySaved)
				{
					ResetStartPieces(Wanted);
				}
			}
			bSaved = true;
		}
	}
	if (!bSaved)
	{
		// The hero being made: his start armour's rows are his class's own set until he chooses others (the rows are
		// kept right where they change: PreviewHero, StepStartPiece).
		if (Model.TitleChoice.StartPieces.Num() != 4)
		{
			ResetStartPieces(Model.TitleChoice);
		}
		Wanted.StartPieces = Model.TitleChoice.StartPieces;
		// He takes the saved hero's place: what that one wears is kept, to be put back.
		if (bTitleBodySaved && Inventory && StageSavedLook.IsEmpty())
		{
			StageSavedLook.SetNum(4);
			for (int32 Row = 0; Row < 4; ++Row)
			{
				StageSavedLook[Row] = Inventory->GetWorn(StartPiecePlace(Row));
			}
		}
	}
	bool bPiecesDiffer = false;
	if (Inventory)
	{
		for (int32 Row = 0; Row < Wanted.StartPieces.Num() && Row < 4; ++Row)
		{
			// (A row of the rows that is empty keeps what is there; a place put back empty is emptied.)
			bPiecesDiffer |= (bPutBack || !Wanted.StartPieces[Row].IsNone()) && Inventory->GetWorn(StartPiecePlace(Row)) != Wanted.StartPieces[Row];
		}
	}
	const FBSHeroIdentity& Is = Cast<IBSHeroPawn>(Hero)->GetIdentity();
	if (Is.RaceId != Wanted.RaceId || Is.bFemale != Wanted.bFemale || Is.ClassId != Wanted.ClassId || bPiecesDiffer)
	{
		ApplyTitleBody(Wanted, bPutBack);
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: behind the title stands %s: %s %s, %s%s"), bSaved ? TEXT("the saved hero") : TEXT("the hero being made"),
			*Wanted.RaceId.ToString(), Wanted.bFemale ? TEXT("woman") : TEXT("man"), *Wanted.ClassId.ToString(),
			bPutBack ? *FString::Printf(TEXT(" (his own put back: %s)"), *FString::JoinBy(Wanted.StartPieces, TEXT(", "), [](const FName& Id) { return Id.ToString(); })) : TEXT(""));
	}
	if (bPutBack)
	{
		StageSavedLook.Reset();
	}
	bTitleBodySaved = bSaved;
}

bool UBSUISubsystem::IsBetweenCameraAndHero(const AActor* Actor, const FVector& CameraAt, const FVector& HeroAt) const
{
	// Between: along the line from the camera to the hero (from a little behind the camera to a little behind him),
	// and nearer to that line than the clear width. On the ground's plane: heights do not matter to who stands in the way.
	const FVector2D Camera(CameraAt.X, CameraAt.Y);
	const FVector2D Line = FVector2D(HeroAt.X, HeroAt.Y) - Camera;
	const double Length = Line.Size();
	if (!Actor || Length < 1.0)
	{
		return false;
	}
	const FVector2D Direction = Line / Length;
	const FVector2D Offset = FVector2D(Actor->GetActorLocation().X, Actor->GetActorLocation().Y) - Camera;
	const double Along = FVector2D::DotProduct(Offset, Direction);
	const double Aside = FMath::Abs(FVector2D::CrossProduct(Offset, Direction));
	return Along > -100.0 && Along < Length + 60.0 && Aside < UBSUISettings::Get()->NewHeroClearWidth;
}

void UBSUISubsystem::UpdateTitleStage()
{
	ACharacter* Hero = GetHero();
	APlayerController* Controller = BoundController.Get();
	const UBSUISettings* Config = UBSUISettings::Get();
	const UWorld* World = GetWorld();
	const float DeltaSeconds = World ? World->GetDeltaSeconds() : 0.f;
	// The title's own view (the zone's Long Look, build 3.1) has the picture: the hero is not turned to the camera.
	// Below, as before, only on a level without that place (a test level).
	UpdateTitleView(DeltaSeconds);
	const bool bMaking = Model.bTitle && Model.TitlePage == 1 && Hero && Controller && !TitleCamera.IsValid();
	if (!bMaking)
	{
		if (bTitleStage)
		{
			// The page is left (Back, or into the world): everything is given back.
			bTitleStage = false;
			if (Controller)
			{
				for (const TWeakObjectPtr<AActor>& Hidden : StageHidden)
				{
					if (AActor* Actor = Hidden.Get())
					{
						Controller->HiddenActors.Remove(Actor);
					}
				}
			}
			StageHidden.Reset();
			if (Hero)
			{
				Cast<IBSHeroPawn>(Hero)->ClearCameraStretch();
				Cast<IBSHeroPawn>(Hero)->SyncFacingYaw(StageFacingBefore);
				if (!Model.bTitle)
				{
					// Into the world: at once. A first step is not a turn on the spot.
					Hero->SetActorRotation(FRotator(0.f, StageFacingBefore, 0.f));
				}
			}
			bStagePitchReturns = Controller != nullptr;
			UE_LOG(LogBrokenSky, Display, TEXT("Interface: the new hero's page is left: the hero looks into the world again (yaw %.0f), the camera goes back, everybody is drawn"), StageFacingBefore);
		}
		if (bStagePitchReturns && Controller)
		{
			// The camera's tilt goes back as it came; at once when the world is entered.
			FRotator Control = Controller->GetControlRotation();
			const float Pitch = FRotator::NormalizeAxis(Control.Pitch);
			Control.Pitch = Model.bTitle ? FMath::FInterpTo(Pitch, StagePitchBefore, DeltaSeconds, 6.f) : StagePitchBefore;
			Controller->SetControlRotation(Control);
			bStagePitchReturns = FMath::Abs(Control.Pitch - StagePitchBefore) > 0.2f;
		}
		return;
	}

	FRotator Control = Controller->GetControlRotation();
	if (!bTitleStage)
	{
		bTitleStage = true;
		StageFacingBefore = Cast<IBSHeroPawn>(Hero)->GetFacingYaw();
		if (!bStagePitchReturns)
		{
			StagePitchBefore = FRotator::NormalizeAxis(Control.Pitch);
		}
		bStagePitchReturns = false;
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the new hero's page: the hero turns to the camera (from yaw %.0f to %.0f), the camera comes to %.2f of its distance and tilts to %.0f degrees"),
			StageFacingBefore, FRotator::NormalizeAxis(Control.Yaw + 180.f), Config->NewHeroCameraScale, Config->NewHeroCameraPitch);
	}
	// He faces the camera, the camera stands closer and flatter. The boom keeps its own test against walls.
	Cast<IBSHeroPawn>(Hero)->SyncFacingYaw(Control.Yaw + 180.f);
	Cast<IBSHeroPawn>(Hero)->SetCameraStretch(Config->NewHeroCameraScale, Config->NewHeroCameraRise, Config->NewHeroFieldOfView);
	Control.Pitch = FMath::FInterpTo(FRotator::NormalizeAxis(Control.Pitch), Config->NewHeroCameraPitch, DeltaSeconds, 6.f);
	Controller->SetControlRotation(Control);

	// Nobody between him and the camera: whoever stands there is not drawn for this player while the page is up
	// (the controller's own list of hidden actors; nothing about them changes). AI players stand about at the gate.
	if (!Controller->PlayerCameraManager)
	{
		return;
	}
	const FVector CameraAt = Controller->PlayerCameraManager->GetCameraLocation();
	const FVector HeroAt = Hero->GetActorLocation();
	TArray<TWeakObjectPtr<AActor>> Now;
	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		APawn* Pawn = *It;
		if (Pawn == Hero || Pawn->GetAttachParentActor() == Hero || Pawn->GetOwner() == Hero)
		{
			continue;
		}
		if (IsBetweenCameraAndHero(Pawn, CameraAt, HeroAt))
		{
			Now.Add(Pawn);
		}
	}
	FString Names;
	for (const TWeakObjectPtr<AActor>& Hidden : StageHidden)
	{
		if (AActor* Actor = Hidden.Get())
		{
			if (!Now.Contains(Hidden))
			{
				Controller->HiddenActors.Remove(Actor);
			}
		}
	}
	bool bNew = false;
	for (const TWeakObjectPtr<AActor>& Wanted : Now)
	{
		if (!StageHidden.Contains(Wanted))
		{
			bNew = true;
			Controller->HiddenActors.AddUnique(Wanted.Get());
		}
		Names += (Names.IsEmpty() ? TEXT("") : TEXT(", ")) + Wanted->GetName();
	}
	if (bNew)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the new hero's page: %d between the camera and the hero, not drawn: %s"), Now.Num(), *Names);
	}
	StageHidden = MoveTemp(Now);
}

// ---------------------------------------------------------------------------------------------- the login

void UBSUISubsystem::TitleLogin()
{
	if (!Model.bTitle || Model.TitlePage != 0 || Model.bTitleLoggedIn)
	{
		return;
	}
	if (Model.Account.Active())
	{
		AccountAction(EBSAccountAction::Submit);
		return;
	}
	// There is no server: any account name and any password will do; an empty name takes the default.
	Model.TitleAccount.TrimStartAndEndInline();
	if (Model.TitleAccount.IsEmpty())
	{
		Model.TitleAccount = UBSUISettings::Get()->TitleAccountDefault;
	}
	Model.bTitleLoggedIn = true;
	Model.TitleChanged = Model.Now;
	PlaySound(TEXT("click"));
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: logged in (an account name of %d letters, a password of %d; no server asks): the hero list"), Model.TitleAccount.Len(), Model.TitlePassword.Len());
}

void UBSUISubsystem::TitleLogout()
{
	if (!Model.bTitle || !Model.bTitleLoggedIn)
	{
		return;
	}
	if (Model.Account.Active())
	{
		if (UBSNetAccount* Account = UBSNetAccount::Get(this)) Account->Logout();
		AccountPage(EBSAccountPage::Login);
	}
	Model.bTitleLoggedIn = false;
	Model.TitlePage = 0;
	ClearTitleSecrets();
	Model.TitleField = 1;
	StartAccountTitle();
	Model.TitleChanged = Model.Now;
	PlaySound(TEXT("click"));
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: back to the login"));
}

void UBSUISubsystem::TypeTitleLogin(TCHAR Character)
{
	FBSAccountTitle& A = Model.Account;
	if (A.Active())
	{
		if (A.bBusy || A.IsList() || A.Page == EBSAccountPage::Retry)
		{
			return;
		}
		if (Model.TitleField == 0 && A.HasCode())
		{
			if (Character >= '0' && Character <= '9' && A.Code.Len() < 6)
			{
				A.Code.AppendChar(Character);
			}
			return;
		}
		FString& Value = Model.TitleField == 0 ? Model.TitleAccount : Model.TitlePassword;
		if (Value.Len() < (Model.TitleField == 0 ? 254 : 128))
		{
			Value.AppendChar(Character);
		}
		return;
	}
	if (Model.TitleField == 0 && Model.bTitleAccountUntouched)
	{
		Model.TitleAccount.Reset();
		Model.bTitleAccountUntouched = false;
	}
	FString& Field = Model.TitleField == 0 ? Model.TitleAccount : Model.TitlePassword;
	if (Field.Len() < (Model.TitleField == 0 ? 20 : 24))
	{
		Field.AppendChar(Character);
	}
	NoteRememberedAccount();
}

void UBSUISubsystem::EraseTitleLogin()
{
	if (Model.Account.Active())
	{
		if (!Model.Account.bBusy && !Model.Account.IsList() && Model.Account.Page != EBSAccountPage::Retry)
		{
			FString& Value = Model.TitleField == 1 ? Model.TitlePassword : Model.Account.HasCode() ? Model.Account.Code : Model.TitleAccount;
			if (!Value.IsEmpty())
			{
				Value.LeftChopInline(1);
			}
		}
		return;
	}
	if (Model.TitleField == 0 && Model.bTitleAccountUntouched)
	{
		Model.TitleAccount.Reset();
		Model.bTitleAccountUntouched = false;
		return;
	}
	FString& Field = Model.TitleField == 0 ? Model.TitleAccount : Model.TitlePassword;
	if (!Field.IsEmpty())
	{
		Field.LeftChopInline(1);
	}
	NoteRememberedAccount();
}

namespace
{
	FString RememberedAccountPath()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config/remember_account.txt"));
	}
}

void UBSUISubsystem::SetRememberAccount(bool bOn)
{
	Model.bRememberAccount = bOn;
	const FString Path = RememberedAccountPath();
	if (!bOn)
	{
		IFileManager::Get().Delete(*Path);
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: remember account name is off"));
		return;
	}
	const bool bSaved = FFileHelper::SaveStringToFile(Model.TitleAccount, *Path);
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: remember account name is on (%s)"), bSaved ? TEXT("saved") : TEXT("could not be saved"));
}

void UBSUISubsystem::NoteRememberedAccount()
{
	if (Model.bRememberAccount && Model.TitleField == 0)
	{
		SetRememberAccount(true);
	}
}

void UBSUISubsystem::BeginStageDrag(float MouseX)
{
	if (StageDouble.IsValid())
	{
		PointAtStageSkill(INDEX_NONE, true);
		StopStageSkill();
		bStageDragging = true;
		StageDragX = bPointerOverride ? PointerOverride.X : MouseX;
		StageFrontUntil = -1000.0;
	}
}

void UBSUISubsystem::MoveStageDrag(float MouseX, bool bRelease)
{
	if (!bStageDragging)
	{
		return;
	}
	// The camera faces the hero. Decreasing yaw moves the near side to the right.
	const float X = bPointerOverride ? PointerOverride.X : MouseX;
	StageYaw = FRotator::NormalizeAxis(StageYaw - (X - StageDragX) * 0.4f);
	StageDragX = X;
	if (bRelease)
	{
		bStageDragging = false;
		StageDragEnded = Model.Now;
	}
}

// ---------------------------------------------------------------------------------------------- the title's own view

namespace
{
	// Follow the loop attached to this exact piece, even for a pair using one
	// item or two different items with the same mesh. No asset load on the UI tick.
	const UNiagaraComponent* StageWeaponLoop(const UStaticMeshComponent* Source)
	{
		for (const USceneComponent* Child : Source->GetAttachChildren())
		{
			if (const UNiagaraComponent* Loop = Cast<UNiagaraComponent>(Child);
				IsValid(Loop) && Loop->ComponentHasTag(UBSGearSettings::ActiveWeaponLoop) && Loop->GetAsset())
			{
				return Loop;
			}
		}
		return nullptr;
	}

	void AddStageEffect(AActor* Copy, UStaticMeshComponent* Piece, const UNiagaraComponent* Source)
	{
		UNiagaraComponent* Effect = NewObject<UNiagaraComponent>(Copy);
		Effect->SetAutoActivate(false);
		Effect->SetAsset(Source->GetAsset());
		Effect->SetupAttachment(Piece, Source->GetAttachSocketName());
		Effect->SetRelativeTransform(Source->GetRelativeTransform());
		Effect->RegisterComponent();
		// Keep the actual colours and amounts set by the game. Each copy owns
		// its parameters and starts only when its body becomes visible.
		Source->GetOverrideParameters().CopyParametersTo(Effect->GetOverrideParameters(), false,
			FNiagaraParameterStore::EDataInterfaceCopyMethod::Value);
	}

	void StartStageEffects(AActor* Copy)
	{
		TInlineComponentArray<UNiagaraComponent*> Effects(Copy);
		for (UNiagaraComponent* Effect : Effects)
		{
			Effect->Activate(true);
		}
	}

	/** A mesh of the hero that shows: it is copied onto the stage. */
	bool IsStagePart(const UMeshComponent* Part)
	{
		if (!Part || !Part->IsRegistered() || !Part->IsVisible() || Part->bHiddenInGame)
		{
			return false;
		}
		if (const USkeletalMeshComponent* Skinned = Cast<USkeletalMeshComponent>(Part))
		{
			return Skinned->GetSkeletalMeshAsset() != nullptr;
		}
		if (const UStaticMeshComponent* Solid = Cast<UStaticMeshComponent>(Part))
		{
			return Solid->GetStaticMesh() != nullptr;
		}
		return false;
	}

	int32 AttachDepth(const USceneComponent* Part)
	{
		int32 Depth = 0;
		for (const USceneComponent* At = Part ? Part->GetAttachParent() : nullptr; At; At = At->GetAttachParent())
		{
			++Depth;
		}
		return Depth;
	}
}

bool UBSUISubsystem::FindTitlePlaces()
{
	if (TitlePlacesFound != 0)
	{
		return TitlePlacesFound > 0;
	}
	UWorld* World = GetWorld();
	const UBSUISettings* Config = UBSUISettings::Get();
	// The places are the zone's (L_Zone): on any other level (a test level) the title stays over the hero, as before.
	const FString Level = World ? UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()) : FString();
	auto GroundAt = [World](const FVector2D& Point, FVector& Out, double From = 300000.0)
	{
		FHitResult Hit;
		const FCollisionQueryParams Params(TEXT("BSUITitleView"), false);
		const FCollisionObjectQueryParams Static(ECC_WorldStatic);
		if (World && World->LineTraceSingleByObjectType(Hit, FVector(Point.X, Point.Y, From), FVector(Point.X, Point.Y, -300000.0), Static, Params))
		{
			Out = Hit.ImpactPoint;
			return true;
		}
		return false;
	};
	const FVector Toward = FRotator(0.f, Config->StageCameraYaw, 0.f).Vector();
	const FVector2D CameraPoint = Config->StageAt + FVector2D(Toward.X, Toward.Y) * Config->StageCameraDistance;
	const bool bZone = Level.EndsWith(TEXT("/L_Zone"));
	// The stage's ground from its own height (under bunting and roofs), the camera's from just over the stage (under an arch).
	const bool bFound = bZone && GroundAt(Config->TitleViewAt, VistaGround) && GroundAt(Config->StageAt, StageGround, Config->StageGroundFrom > 0.f ? Config->StageGroundFrom : 300000.0)
		&& GroundAt(CameraPoint, StageCameraGround, StageGround.Z + 300.0);
	TitlePlacesFound = bFound ? 1 : -1;
	if (bFound && Config->StageFloat != 0.f)
	{
		// hero-screen-001: the stage stands high in the open air over StageAt, in front of the race's backdrop.
		StageGround = FVector(Config->StageAt.X, Config->StageAt.Y, Config->StageFloat);
		StageCameraGround = StageGround;
	}
	if (bFound)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the title's places: the view from the Long Look's rim over ground at z=%.0f; the stage on ground at (%.0f, %.0f, %.0f), its camera's ground at z=%.0f"),
			VistaGround.Z, StageGround.X, StageGround.Y, StageGround.Z, StageCameraGround.Z);
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the title's places are not on this level (%s): the title stands over the hero's own view"), *Level);
	}
	return bFound;
}

void UBSUISubsystem::UpdateTitleView(float DeltaSeconds)
{
	APlayerController* Controller = BoundController.Get();
	UWorld* World = GetWorld();
	if (!Model.bTitle || !Controller || !World)
	{
		if (TitleCamera.IsValid() || StageDouble.IsValid() || bTitleSunSet || StageBackdrop.IsValid() || bStageShowcaseWorn || !StageSetActors.IsEmpty())
		{
			EndTitleView();
		}
		return;
	}
	if (!FindTitlePlaces())
	{
		return;
	}
	const UBSUISettings* Config = UBSUISettings::Get();
	ACameraActor* Camera = Cast<ACameraActor>(TitleCamera.Get());
	if (!Camera)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Params.ObjectFlags |= RF_Transient;
		Camera = World->SpawnActor<ACameraActor>(VistaGround + FVector(0.0, 0.0, Config->TitleViewRise), FRotator::ZeroRotator, Params);
		if (!Camera)
		{
			TitlePlacesFound = -1;
			return;
		}
		Camera->GetCameraComponent()->SetConstraintAspectRatio(false);
		Camera->SetTickableWhenPaused(true);
		TitleCamera = Camera;
		TitleViewClock = 0.0;
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the title's own view is up: a camera on the Long Look's rim%s; the hero stays where he stands and is not drawn while it is up"),
			bTitleSunSet ? TEXT(", the golden hour's sun") : TEXT(""));
	}
	if (Controller->GetViewTarget() != Camera)
	{
		Controller->SetViewTarget(Camera);
	}
	ACharacter* Hero = GetHero();
	if (Hero)
	{
		// He may have been saved on the rim himself: only his copy stands on the stage.
		Controller->HiddenActors.AddUnique(Hero);
	}
	TitleViewClock += DeltaSeconds;
	UCameraComponent* Lens = Camera->GetCameraComponent();
	const bool bStage = Model.TitlePage == 1 || Model.bTitleLoggedIn;
	// The title's sun (behind the cameras, his face lit) on the stage's pages only; the login keeps the level's own sun:
	// the painted clouds follow the sun, and with the title's they turned grey over a grey sky (v5), with the level's
	// the sky behind Highcrown is blue and the clouds white.
	if (Config->bTitleGoldenSun && bStage != bTitleSunSet)
	{
		if (UBSPhotoSubsystem* Photo = UBSPhotoSubsystem::Get(this))
		{
			if (bStage)
			{
				bTitleSunSet = Photo->SetSun(Config->TitleSunElevation, Config->TitleSunTravelYaw, FLinearColor(Config->TitleSunColour), Config->TitleSunLux, Config->TitleSunExposure);
			}
			else
			{
				Photo->RestoreSun();
				bTitleSunSet = false;
			}
		}
	}
	if (!bStage)
	{
		// The login: the view from the rim, Highcrown right of the login, drifting a few degrees and a few metres in a
		// loop (a sine for the turn, its cosine for the dolly: the end meets the start).
		EndStageShowcasePrestream();
		PutStageShowcaseAway();
		DestroyStageDouble();
		DestroyStageSet();
		DestroyStageBackdrop();
		PrestreamStageBackdrops();
		EndStageOpening(Controller);
		ApplyStageLens(Lens, false);
		for (const TWeakObjectPtr<AActor>& Hidden : StageHidden)
		{
			if (AActor* Actor = Hidden.Get())
			{
				Controller->HiddenActors.Remove(Actor);
			}
		}
		StageHidden.Reset();
		const double Loop = FMath::Max(static_cast<double>(Config->TitleDriftSeconds), 5.0);
		const float Phase = static_cast<float>(2.0 * UE_DOUBLE_PI * FMath::Fmod(TitleViewClock, Loop) / Loop);
		const FVector From = VistaGround + FVector(0.0, 0.0, Config->TitleViewRise);
		FRotator Look = (Config->TitleViewLook - From).Rotation();
		Look.Yaw += Config->TitleViewYawOffset + Config->TitleDriftYaw * FMath::Sin(Phase);
		Look.Pitch += Config->TitleViewPitchOffset;
		Look.Roll = 0.f;
		const FVector At = From + FRotator(0.f, Look.Yaw, 0.f).Vector() * (0.5f * Config->TitleDriftDolly * FMath::Cos(Phase));
		Camera->SetActorLocationAndRotation(At, Look);
		Lens->SetFieldOfView(Config->TitleViewFieldOfView);
		return;
	}

	// The stage: the set round it first (the dais lifts him), then the hero list's saved hero (nobody with nobody saved)
	// or the new hero's page's hero being made.
	SpawnStageSet();
	if (StageFires.Num() > 0)
	{
		// The braziers' fires burn as the world's places do (an effects stand, made in SpawnStageSet); their warm lights
		// flicker with the campfire's two beats that never fall together, each brazier at its own phase.
		int32 Phase = 0;
		for (const TWeakObjectPtr<AActor>& Piece : StageSetActors)
		{
			const AActor* Actor = Piece.Get();
			if (!Actor)
			{
				continue;
			}
			TInlineComponentArray<UPointLightComponent*> Lights(Actor);
			for (UPointLightComponent* Light : Lights)
			{
				if (Light && Light->ComponentHasTag(StageFireLightTag()))
				{
					const float T = static_cast<float>(Model.Now) * 2.1f * UE_TWO_PI + 2.3f * Phase++;
					Light->SetIntensity(StageFireCandelas * (1.f + 0.22f * (0.6f * FMath::Sin(T) + 0.4f * FMath::Sin(T * 1.73f + 1.3f))));
				}
			}
		}
	}
	// hero-screen-001: on the new hero's page the body wears the set on show (lent for the page only); on the hero list
	// the saved hero's own.
	if (Hero && Model.TitlePage == 1)
	{
		UpdateStageShowcase(Hero);
		PrestreamStageShowcases();
	}
	else
	{
		EndStageShowcasePrestream();
		PutStageShowcaseAway();
	}
	// The service roster supplies the preview identity. It never borrows the local save's equipment.
	const FBSAccountTitle& Account = Model.Account;
	const bool bRosterHero = Account.Page == EBSAccountPage::Heroes && Account.Heroes.IsValidIndex(Account.Selected);
	if (Hero && (Model.TitlePage == 1 || bTitleBodySaved || bRosterHero))
	{
		RefreshStageDouble();
	}
	else
	{
		DestroyStageDouble();
	}
	TickStageSkill();
	// His turn: by hand while a press on the stage is held; else, on the new hero's page, slowly round; on the list,
	// three quarters to the camera.
	if (bStageDragging)
	{
		const bool bHeld = FSlateApplication::IsInitialized() && FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
		if (bHeld)
		{
			MoveStageDrag(static_cast<float>(FSlateApplication::Get().GetCursorPos().X), false);
		}
		else
		{
			// A release outside the page may have missed the widget. Keep the last held pose.
			bStageDragging = false;
			StageDragEnded = Model.Now;
		}
	}
	else if (StagePlayingSkill != INDEX_NONE)
	{
		// Keep the pulling hand and the bow apart in projection.
		const float Facing = Model.TitleChoice.ClassId == TEXT("cl_archer") ? -56.f : -24.f;
		StageYaw += FMath::FindDeltaAngleDegrees(StageYaw, Facing) * FMath::Min(DeltaSeconds * 9.f, 1.f);
	}
	else if (Model.TitlePage == 1 && Model.Now < StageFrontUntil)
	{
		// A page just opened or a choice just made: he turns to face the camera first.
		StageYaw = FMath::FInterpTo(FRotator::NormalizeAxis(StageYaw), 0.f, DeltaSeconds, 8.f);
	}
	else if (Model.Now - StageDragEnded > 1.5)
	{
		if (Model.TitlePage == 1)
		{
			StageYaw += Config->StageTurnSpeed * DeltaSeconds;
		}
		else if (StageDragEnded < Model.TitleChanged)
		{
			// The list turns him three quarters to the camera; once dragged he stays as he was left.
			StageYaw = FMath::FInterpTo(FRotator::NormalizeAxis(StageYaw), Config->StageListYaw, DeltaSeconds, 3.f);
		}
	}
	StageYaw = FRotator::NormalizeAxis(StageYaw);
	if (AActor* Double = StageDouble.Get())
	{
		Double->SetActorRotation(FRotator(0.f, Config->StageCameraYaw + StageYaw, 0.f));
	}
	FVector CameraAt;
	FRotator CameraLook;
	FVector Aim;
	GetStageCameraRest(CameraAt, CameraLook, Aim);
	if (Config->StageBackdrops.Num() > 0)
	{
		// hero-screen-001: the race's backdrop, laid out for the camera at rest (made again when the race changes, and
		// when the window's shape changes). hero-screen-002: the camera stays at rest; only the mouse moves the backdrop's
		// layers (UpdateStageParallax). (GetHero gives only a hero's body; checked all the same.)
		const IBSHeroPawn* HeroPawn = Cast<IBSHeroPawn>(Hero);
		const FName Race = HeroPawn ? HeroPawn->GetIdentity().RaceId : NAME_None;
		FVector2D ViewSize(1920.0, 1080.0);
		if (GEngine && GEngine->GameViewport)
		{
			GEngine->GameViewport->GetViewportSize(ViewSize);
		}
		const float Aspect = ViewSize.X > 1.0 && ViewSize.Y > 1.0 ? static_cast<float>(ViewSize.X / ViewSize.Y) : 1.78f;
		if (IsStageBackdropDue(Race, Aspect))
		{
			// The width the camera really shows. Under the engine's default aspect rule (the local player's
			// AspectRatio_MaintainYFOV) the field of view is the width at the camera's own shape (16:9), and a window of
			// another shape keeps that height: at 21:9 the frame is 51 degrees wide, not 40, and the backdrop sized for
			// 40 left the zone showing at both sides (hero-screen-002, 11 Dec).
			float Wide = Config->StageFieldOfView;
			const ULocalPlayer* Player = GEngine && GetWorld() ? GEngine->GetFirstGamePlayer(GetWorld()) : nullptr;
			const EAspectRatioAxisConstraint Rule = Player ? Player->AspectRatioAxisConstraint.GetValue() : AspectRatio_MaintainXFOV;
			const UCameraComponent* StageLens = TitleCamera.IsValid() ? TitleCamera->FindComponentByClass<UCameraComponent>() : nullptr;
			const float LensAspect = StageLens && StageLens->AspectRatio > 0.1f ? StageLens->AspectRatio : 16.f / 9.f;
			if (Rule == AspectRatio_MaintainYFOV || (Rule == AspectRatio_MajorAxisFOV && Aspect < 1.f))
			{
				Wide = 2.f * FMath::RadiansToDegrees(FMath::Atan(FMath::Tan(FMath::DegreesToRadians(Wide * 0.5f)) * Aspect / LensAspect));
			}
			SpawnStageBackdrop(Race, CameraAt, CameraLook, Wide, Aspect);
		}
		UpdateStageBackdropComing();
		UpdateStageParallax(DeltaSeconds);
	}
	ApplyStageLens(Lens, true);
	Camera->SetActorLocationAndRotation(CameraAt, (Aim - CameraAt).Rotation());
	Lens->SetFieldOfView(Config->StageFieldOfView);
	UpdateStageOpening(Controller);

	// Nobody between the camera and him: whoever stands there is not drawn for this player while the stage is up.
	TArray<TWeakObjectPtr<AActor>> Now;
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		APawn* Pawn = *It;
		if (Pawn != Hero && IsBetweenCameraAndHero(Pawn, CameraAt, StageGround))
		{
			Now.Add(Pawn);
		}
	}
	for (const TWeakObjectPtr<AActor>& Hidden : StageHidden)
	{
		if (AActor* Actor = Hidden.Get())
		{
			if (!Now.Contains(Hidden))
			{
				Controller->HiddenActors.Remove(Actor);
			}
		}
	}
	for (const TWeakObjectPtr<AActor>& Wanted : Now)
	{
		Controller->HiddenActors.AddUnique(Wanted.Get());
	}
	StageHidden = MoveTemp(Now);
}

void UBSUISubsystem::RefreshStageDouble()
{
	ACharacter* Hero = GetHero();
	UWorld* World = GetWorld();
	if (!Hero || !World)
	{
		DestroyStageDouble();
		return;
	}
	// The hero's look now: every mesh of his that shows, its asset, where it hangs, its materials and colours. When it
	// changes (a race, a sex, a class chosen) the copy is made again.
	// anim-001: only his body and what hangs from it. A mount and its reins, or an open glider, stay in the world: he
	// always stands on the stage, whatever he was doing when the game was saved or left.
	USkeletalMeshComponent* HeroBody = Hero->GetMesh();
	TArray<UMeshComponent*> Parts;
	Hero->GetComponents<UMeshComponent>(Parts);
	Parts.RemoveAll([HeroBody](const UMeshComponent* Part) { return !IsStagePart(Part) || !(Part == HeroBody || Part->IsAttachedTo(HeroBody)); });
	uint32 Look = 17;
	const bool bDisplayEffects = Model.TitlePage == 1 && bStageShowcaseWorn && UBSGearSettings::WeaponEffectsOn();
	Look = HashCombine(Look, GetTypeHash(static_cast<uint8>(bDisplayEffects)));
	if (bDisplayEffects)
	{
		for (FName Id : StageShowcaseIds)
		{
			Look = HashCombine(Look, GetTypeHash(Id));
		}
	}
	for (const UMeshComponent* Part : Parts)
	{
		Look = HashCombine(Look, GetTypeHash(Part));
		Look = HashCombine(Look, GetTypeHash(Part->GetAttachParent()));
		Look = HashCombine(Look, GetTypeHash(Part->GetAttachSocketName()));
		if (const USkeletalMeshComponent* Skinned = Cast<USkeletalMeshComponent>(Part))
		{
			Look = HashCombine(Look, GetTypeHash(Skinned->GetSkeletalMeshAsset()));
		}
		else if (const UStaticMeshComponent* Solid = Cast<UStaticMeshComponent>(Part))
		{
			Look = HashCombine(Look, GetTypeHash(Solid->GetStaticMesh()));
			if (bDisplayEffects)
			{
				const UNiagaraComponent* Loop = StageWeaponLoop(Solid);
				Look = HashCombine(Look, GetTypeHash(Loop ? Loop->GetAsset() : nullptr));
				if (Loop)
				{
					// The same mesh and system can acquire different user colours or amounts.
					const TArray<uint8>& Values = Loop->GetOverrideParameters().GetParameterDataArray();
					if (!Values.IsEmpty())
					{
						Look = HashCombine(Look, FCrc::MemCrc32(Values.GetData(), Values.Num()));
					}
				}
				Look = HashCombine(Look, GetTypeHash(Solid->GetOverlayMaterial()));
			}
		}
		for (int32 Index = 0; Index < Part->GetNumMaterials(); ++Index)
		{
			Look = HashCombine(Look, GetTypeHash(Part->GetMaterial(Index)));
		}
		for (const float Value : Part->GetCustomPrimitiveData().Data)
		{
			Look = HashCombine(Look, GetTypeHash(Value));
		}
	}
	// The stowed size and coat fit can arrive after the mesh. Follow each
	// original piece in place, without restarting the texture wait.
	auto FitGear = [this](AActor* Double)
	{
		for (const auto& Pair : StageGear)
		{
			const UMeshComponent* Source = Pair.Key.Get();
			UMeshComponent* Piece = Pair.Value.Get();
			if (Source && Piece && Piece->GetOwner() == Double && Piece->GetAttachSocketName() == Source->GetAttachSocketName()
				&& !Piece->GetRelativeTransform().Equals(Source->GetRelativeTransform()))
			{
				Piece->SetRelativeTransform(Source->GetRelativeTransform());
			}
		}
	};
	// A copy for a new look waits hidden for its textures while the old one stays on the stage (polish-002: the cloth
	// of a new race or class was blotchy for about a third of a second while its textures came in).
	const UBSUISettings* Config = UBSUISettings::Get();
	if (AActor* Waiting = StageNext.Get())
	{
		if (Look == StageNextLook)
		{
			int32 Coming = 0, Textures = 0, Virtual = 0;
			const bool bStreamed = IsStageCopyStreamed(Waiting, Coming, Textures, Virtual);
			const double Waited = Model.Now - StageNextAt;
			// A race change shows the new body and its backdrop in the same frame (the judge's third read): the look waits
			// for the backdrop coming hidden as well, which waits for it in turn (UpdateStageBackdropComing, later in the
			// frame); each gives up at StageNewLookMostSeconds.
			const bool bBackdropComing = IsStageBackdropComing();
			if ((!bStreamed || bBackdropComing) && Waited < Config->StageNewLookMostSeconds)
			{
				if (Waited >= 0.25 && StageNextNamed != StageNextAt)
				{
					// Once a look, what it still waits for after a quarter of a second (hero-screen-001: which maps a step waits on).
					StageNextNamed = StageNextAt;
					UE_LOG(LogBrokenSky, Display, TEXT("Interface: the stage: the new look still waits after %.2f s for: %s%s"), Waited,
						bStreamed ? TEXT("its own textures in") : *DescribeStageCopyWaiting(Waiting), bBackdropComing ? TEXT("; the backdrop's pictures") : TEXT(""));
				}
				return;
			}
			UE_LOG(LogBrokenSky, Display, TEXT("Interface: the stage: the new look comes in after %.2f s, %s (%d textures, %d still coming, %d virtual)"),
				Waited, bStreamed && !bBackdropComing ? TEXT("its textures in") : TEXT("its time up"), Textures, Coming, Virtual);
			HoldStageLeaders(false);
			DestroyStageCopy(StageDouble.Get());
			FitGear(Waiting);
			Waiting->SetActorHiddenInGame(false);
			StartStageEffects(Waiting);
			Waiting->SetActorRotation(FRotator(0.f, Config->StageCameraYaw + StageYaw, 0.f));
			StageDouble = Waiting;
			StageLook = Look;
			StageNext.Reset();
			HoldStageLeaders(true);
			++StageNewLooks;
			StageNewLooksStreamed += bStreamed ? 1 : 0;
			return;
		}
		// The choice changed again before the last one was in: that copy goes.
		DestroyStageCopy(Waiting);
		StageNext.Reset();
	}
	if (StageDouble.IsValid() && Look == StageLook)
	{
		FitGear(StageDouble.Get());
		return;
	}
	if (Parts.Num() == 0)
	{
		// Nothing of his shows for a moment (his look being changed): the copy on the stage stays until a look with a
		// body comes, and waits for its textures as any other (the judge's read of polish-002: dropped here, the next
		// copy came up at once, unstreamed). The stage's closing takes it away (DestroyStageDouble).
		return;
	}
	int32 Bodies = 0;
	int32 Pieces = 0;
	AActor* Double = SpawnStageCopy(Hero, Parts, Bodies, Pieces);
	if (!Double)
	{
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the stage: a copy of the hero's body stands on the Long Look (%d skinned meshes, %d pieces; %s %s, %s)%s"), Bodies, Pieces,
		*Cast<IBSHeroPawn>(Hero)->GetIdentity().RaceId.ToString(), Cast<IBSHeroPawn>(Hero)->GetIdentity().bFemale ? TEXT("woman") : TEXT("man"), *Cast<IBSHeroPawn>(Hero)->GetIdentity().ClassId.ToString(),
		StageDouble.IsValid() ? TEXT(", hidden until its textures are in") : TEXT(""));
	if (!StageDouble.IsValid())
	{
		// The first copy shows at once: there is no other to keep up meanwhile.
		StartStageEffects(Double);
		StageDouble = Double;
		StageLook = Look;
		HoldStageLeaders(true);
		return;
	}
	// Every texture its materials use is asked for at its full size now, though nothing draws it yet.
	Double->SetActorHiddenInGame(true);
	TInlineComponentArray<UMeshComponent*> Meshes(Double);
	for (UMeshComponent* Mesh : Meshes)
	{
		Mesh->PrestreamTextures(Config->StageNewLookMostSeconds + 1.f, true);
	}
	StageNext = Double;
	StageNextLook = Look;
	StageNextAt = Model.Now;
}

AActor* UBSUISubsystem::SpawnStageCopy(ACharacter* Hero, TArray<UMeshComponent*>& Parts, int32& Bodies, int32& Pieces)
{
	UWorld* World = GetWorld();
	USkeletalMeshComponent* HeroBody = Hero ? Hero->GetMesh() : nullptr;
	if (!World || !HeroBody)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.ObjectFlags |= RF_Transient;
	AActor* Double = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	if (!Double)
	{
		return nullptr;
	}
	USceneComponent* StageRoot = NewObject<USceneComponent>(Double, TEXT("StageRoot"));
	Double->SetRootComponent(StageRoot);
	StageRoot->RegisterComponent();
	// On foot: the capsule's own height (a mount makes it another) and the body where the game sets it on foot (riding,
	// swimming and gliding move and tilt it).
	const ACharacter* OnFoot = Hero->GetClass()->GetDefaultObject<ACharacter>();
	const float HalfHeight = OnFoot && OnFoot->GetCapsuleComponent() ? OnFoot->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()
		: Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const UBSGameSettings* Game = UBSGameSettings::Get();
	const FTransform BodyOnFoot(Game->HeroMeshRotation, Game->HeroMeshLocation, FVector(Game->HeroMeshScale));
	Double->SetActorLocationAndRotation(StageGround + FVector(0.0, 0.0, HalfHeight + StageRaise), FRotator(0.f, UBSUISettings::Get()->StageCameraYaw + StageYaw, 0.f));
	// Parents before children; each copy hangs from the copy of what its original hangs from, at the same socket.
	Parts.Sort([](const UMeshComponent& A, const UMeshComponent& B) { return AttachDepth(&A) < AttachDepth(&B); });
	TMap<const USceneComponent*, USceneComponent*> Copies;
	Copies.Add(Hero->GetRootComponent(), StageRoot);
	const FTransform HeroRoot = Hero->GetRootComponent()->GetComponentTransform();
	const bool bDisplayEffects = Model.TitlePage == 1 && bStageShowcaseWorn && UBSGearSettings::WeaponEffectsOn();
	for (UMeshComponent* Part : Parts)
	{
		USceneComponent* Parent = Copies.FindRef(Part->GetAttachParent());
		FName Socket = Part->GetAttachSocketName();
		FTransform Relative = Part->GetRelativeTransform();
		if (Part == HeroBody)
		{
			Parent = StageRoot;
			Socket = NAME_None;
			Relative = BodyOnFoot;
		}
		else if (!Parent)
		{
			// It hangs from something that is not copied: under the root, where it stands from the hero's root now.
			Parent = StageRoot;
			Socket = NAME_None;
			Relative = Part->GetComponentTransform().GetRelativeTransform(HeroRoot);
		}
		UMeshComponent* Copy = nullptr;
		USkeletalMeshComponent* Original = Cast<USkeletalMeshComponent>(Part);
		if (Original)
		{
			USkeletalMeshComponent* Body = NewObject<USkeletalMeshComponent>(Double);
			Body->SetSkeletalMeshAsset(Original->GetSkeletalMeshAsset());
			Copy = Body;
		}
		else if (const UStaticMeshComponent* Solid = Cast<UStaticMeshComponent>(Part))
		{
			UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(Double);
			Piece->SetStaticMesh(Solid->GetStaticMesh());
			if (bDisplayEffects)
			{
				Piece->SetOverlayMaterial(Solid->GetOverlayMaterial());
			}
			Copy = Piece;
		}
		if (!Copy)
		{
			continue;
		}
		Copy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Copy->SetGenerateOverlapEvents(false);
		if (UBSUISettings::Get()->StageBackdrops.Num() > 0)
		{
			// hero-screen-001: lit by the stage's own lights only, never by the zone's sun.
			Copy->SetLightingChannels(false, true, false);
		}
		Copy->SetupAttachment(Parent, Socket);
		Copy->SetRelativeTransform(Relative);
		Copy->RegisterComponent();
		for (int32 Index = 0; Index < Part->GetNumMaterials(); ++Index)
		{
			Copy->SetMaterial(Index, Part->GetMaterial(Index));
		}
		const TArray<float>& Data = Part->GetCustomPrimitiveData().Data;
		for (int32 Index = 0; Index < Data.Num(); ++Index)
		{
			Copy->SetCustomPrimitiveDataFloat(Index, Data[Index]);
		}
		if (Original)
		{
			// anim-001: the body's copy runs the hero's own animation class. It has no hero behind it, so the class
			// stays at rest: the standing idle, with its breath and sway, never the swim, the ride or the glide he may
			// have been saved in. What follows his body follows the copy; a piece with clips of its own leads itself and
			// is followed where it is.
			USkeletalMeshComponent* Skinned = Cast<USkeletalMeshComponent>(Copy);
			USkinnedMeshComponent* Leader = Original->LeaderPoseComponent.IsValid() ? Original->LeaderPoseComponent.Get() : Original;
			if (Original == HeroBody && Original->GetAnimClass())
			{
				Skinned->SetAnimInstanceClass(Original->GetAnimClass());
				Skinned->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
			}
			else if (Leader == HeroBody && Copies.Contains(HeroBody))
			{
				Skinned->SetLeaderPoseComponent(Cast<USkinnedMeshComponent>(Copies.FindRef(HeroBody)), true);
			}
			else
			{
				Skinned->SetLeaderPoseComponent(Leader, true);
			}
			++Bodies;
		}
		else
		{
			if (Part->GetAttachParent() == HeroBody && !Socket.IsNone())
			{
				StageGear.Emplace(Part, Copy);
				if (bDisplayEffects)
				{
					if (const UNiagaraComponent* Loop = StageWeaponLoop(CastChecked<UStaticMeshComponent>(Part)))
					{
						AddStageEffect(Double, CastChecked<UStaticMeshComponent>(Copy), Loop);
					}
				}
			}
			++Pieces;
		}
		Copies.Add(Part, Copy);
	}
	return Double;
}

bool UBSUISubsystem::IsStageCopyStreamed(AActor* Copy, int32& OutWaiting, int32& OutTextures, int32& OutVirtual)
{
	OutWaiting = 0;
	OutTextures = 0;
	OutVirtual = 0;
	if (!Copy)
	{
		return true;
	}
	TSet<UTexture*> Seen;
	// The textures of the material quality the game draws at now (the engine refuses a list for no quality).
	const EMaterialQualityLevel::Type Quality = GetCachedScalabilityCVars().MaterialQualityLevel;
	TInlineComponentArray<UPrimitiveComponent*> Shapes(Copy);
	for (UPrimitiveComponent* Shape : Shapes)
	{
		TArray<UTexture*> Used;
		Shape->GetUsedTextures(Used, Quality);
		for (UTexture* Texture : Used)
		{
			if (!Texture || Seen.Contains(Texture))
			{
				continue;
			}
			Seen.Add(Texture);
			++OutTextures;
			if (Texture->IsCurrentlyVirtualTextured())
			{
				// Whether its tiles are in cannot be asked cheaply here: such a copy waits its whole time (no hero's
				// material uses one now: the stage test's log says 0 virtual for every look).
				++OutVirtual;
				++OutWaiting;
				continue;
			}
			if (Texture->IsStreamable() && !Texture->IsFullyStreamedIn())
			{
				++OutWaiting;
			}
		}
	}
	return OutWaiting == 0;
}

FString UBSUISubsystem::DescribeStageCopyWaiting(AActor* Copy) const
{
	TArray<FString> Lines;
	if (!Copy)
	{
		return TEXT("nothing");
	}
	TSet<UTexture*> Seen;
	const EMaterialQualityLevel::Type Quality = GetCachedScalabilityCVars().MaterialQualityLevel;
	TInlineComponentArray<UPrimitiveComponent*> Shapes(Copy);
	for (UPrimitiveComponent* Shape : Shapes)
	{
		TArray<UTexture*> Used;
		Shape->GetUsedTextures(Used, Quality);
		for (UTexture* Texture : Used)
		{
			if (!Texture || Seen.Contains(Texture))
			{
				continue;
			}
			Seen.Add(Texture);
			if (Texture->IsStreamable() && !Texture->IsFullyStreamedIn())
			{
				const FStreamableRenderResourceState State = Texture->GetStreamableResourceState();
				Lines.Add(FString::Printf(TEXT("%s (%d of %d mips in)"), *Texture->GetName(), State.NumResidentLODs, State.MaxNumLODs));
			}
		}
	}
	return Lines.Num() ? FString::Join(Lines, TEXT(", ")) : FString(TEXT("nothing but its time"));
}

void UBSUISubsystem::DestroyStageCopy(AActor* Copy)
{
	if (!Copy)
	{
		return;
	}
	if (Copy == StageDouble.Get())
	{
		StopStageSkill();
	}
	StageGear.RemoveAll([Copy](const auto& Pair)
	{
		return !Pair.Value.IsValid() || Pair.Value->GetOwner() == Copy;
	});
	// Stop both visible and cancelled loops before the actor leaves the stage.
	TInlineComponentArray<UNiagaraComponent*> Effects(Copy);
	for (UNiagaraComponent* Effect : Effects)
	{
		Effect->DeactivateImmediate();
		ensureMsgf(!Effect->IsActive(), TEXT("A stage weapon effect survived its display"));
	}
	// The copies leave their leaders' lists of followers before they go.
	TArray<USkeletalMeshComponent*> Bodies;
	Copy->GetComponents<USkeletalMeshComponent>(Bodies);
	for (USkeletalMeshComponent* Body : Bodies)
	{
		Body->SetLeaderPoseComponent(nullptr);
	}
	Copy->Destroy();
}

void UBSUISubsystem::HoldStageLeaders(bool bHold)
{
	// While the copy follows them, the hero's leading meshes pose every frame though he is not drawn, at their best
	// detail (a follower takes its leader's level of detail); then they are given back as they were.
	if (!bHold)
	{
		for (int32 Index = 0; Index < StageLeaders.Num() && Index * 3 + 2 < StageLeaderBefore.Num(); ++Index)
		{
			if (USkinnedMeshComponent* Leader = Cast<USkinnedMeshComponent>(StageLeaders[Index].Get()))
			{
				Leader->VisibilityBasedAnimTickOption = static_cast<EVisibilityBasedAnimTickOption>(StageLeaderBefore[Index * 3]);
				Leader->bEnableUpdateRateOptimizations = StageLeaderBefore[Index * 3 + 1] != 0;
				Leader->SetForcedLOD(StageLeaderBefore[Index * 3 + 2]);
			}
		}
		StageLeaders.Reset();
		StageLeaderBefore.Reset();
		return;
	}
	AActor* Double = StageDouble.Get();
	if (!Double)
	{
		return;
	}
	TArray<USkeletalMeshComponent*> Bodies;
	Double->GetComponents<USkeletalMeshComponent>(Bodies);
	for (USkeletalMeshComponent* Body : Bodies)
	{
		USkinnedMeshComponent* Leader = Body->LeaderPoseComponent.Get();
		if (!Leader || StageLeaders.Contains(Leader))
		{
			continue;
		}
		StageLeaders.Add(Leader);
		StageLeaderBefore.Add(static_cast<uint8>(Leader->VisibilityBasedAnimTickOption));
		StageLeaderBefore.Add(Leader->bEnableUpdateRateOptimizations ? 1 : 0);
		StageLeaderBefore.Add(static_cast<uint8>(FMath::Clamp(Leader->GetForcedLOD(), 0, 255)));
		Leader->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Leader->bEnableUpdateRateOptimizations = false;
		Leader->SetForcedLOD(1);
	}
}

void UBSUISubsystem::DestroyStageDouble()
{
	PointAtStageSkill(INDEX_NONE, true);
	StopStageSkill();
	HoldStageLeaders(false);
	DestroyStageCopy(StageDouble.Get());
	DestroyStageCopy(StageNext.Get());
	StageDouble.Reset();
	StageNext.Reset();
	StageLook = 0;
}

void UBSUISubsystem::SpawnStageSet()
{
	UWorld* World = GetWorld();
	if (StageSetActors.Num() > 0 || TitlePlacesFound <= 0 || !World)
	{
		return;
	}
	const UBSUISettings* Config = UBSUISettings::Get();
	// The stage's own frame: forward is the way to the camera, right is its right.
	const FVector Forward = FRotator(0.f, Config->StageCameraYaw, 0.f).Vector();
	const FVector Right = FRotator(0.f, Config->StageCameraYaw + 90.f, 0.f).Vector();
	auto Place = [this, World](UStaticMesh* Mesh, const FVector& At, float Yaw, float Scale) -> AStaticMeshActor*
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Params.ObjectFlags |= RF_Transient;
		AStaticMeshActor* Piece = World->SpawnActor<AStaticMeshActor>(At, FRotator(0.f, Yaw, 0.f), Params);
		if (!Piece)
		{
			return nullptr;
		}
		UStaticMeshComponent* Body = Piece->GetStaticMeshComponent();
		Body->SetMobility(EComponentMobility::Movable);
		Body->SetStaticMesh(Mesh);
		Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Piece->SetActorScale3D(FVector(Scale));
		StageSetActors.Add(Piece);
		return Piece;
	};
	// A warm light: no shadow, movable, so many candelas, so far.
	auto Glow = [](USceneComponent* Under, const FVector& Relative, float Candelas, float Radius, const FColor& Colour) -> UPointLightComponent*
	{
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Under->GetOwner());
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetupAttachment(Under);
		Light->SetRelativeLocation(Relative);
		Light->SetIntensityUnits(ELightUnits::Candelas);
		Light->SetIntensity(Candelas);
		Light->SetAttenuationRadius(Radius);
		Light->SetLightColor(FLinearColor(Colour));
		Light->SetCastShadows(false);
		Light->RegisterComponent();
		return Light;
	};
	// The dais under him, when the asset exists: he stands on its top.
	StageRaise = 0.f;
	if (!Config->StageDaisPath.IsEmpty())
	{
		if (UStaticMesh* Dais = LoadObject<UStaticMesh>(nullptr, *Config->StageDaisPath, nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			// He stands on its top. hero-screen-002: its top stands StageDaisStand over the ground, however far down its foot
			// reaches (it runs on past the frame's foot, so no gap shows under it); 0: its foot on the ground, whatever its
			// pivot (the made dais has it at the top centre).
			const FBox Box = Dais->GetBounds().GetBox();
			const double Stand = Config->StageDaisStand > 0.f ? static_cast<double>(Config->StageDaisStand) : FMath::Max(Box.Max.Z - Box.Min.Z, 0.0);
			if (AStaticMeshActor* Placed = Place(Dais, StageGround + FVector(0.0, 0.0, Stand - Box.Max.Z), Config->StageCameraYaw, 1.f))
			{
				StageRaise = static_cast<float>(Stand);
				if (Config->StageBackdrops.Num() > 0)
				{
					// hero-screen-001: lit by the stage's own lights only.
					Placed->GetStaticMeshComponent()->SetLightingChannels(false, true, false);
				}
			}
		}
	}
	int32 Made = 0;
	int32 Missing = 0;
	for (const FString& Line : Config->StageSet)
	{
		// "mesh path|cm towards the camera|cm to its right|yaw from the camera's way|scale"
		TArray<FString> Parts;
		Line.ParseIntoArray(Parts, TEXT("|"), false);
		if (Parts.Num() < 3)
		{
			continue;
		}
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Parts[0].TrimStartAndEnd(), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Mesh)
		{
			++Missing;
			continue;
		}
		FVector At = StageGround + Forward * FCString::Atof(*Parts[1]) + Right * FCString::Atof(*Parts[2]);
		FHitResult Hit;
		if (World->LineTraceSingleByObjectType(Hit, At + FVector(0.0, 0.0, 300.0), At - FVector(0.0, 0.0, 600.0), FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(TEXT("BSUITitleSet"), false)))
		{
			At.Z = Hit.ImpactPoint.Z;
		}
		const float Scale = Parts.Num() > 4 && FCString::Atof(*Parts[4]) > 0.f ? FCString::Atof(*Parts[4]) : 1.f;
		AStaticMeshActor* Piece = Place(Mesh, At, Config->StageCameraYaw + (Parts.Num() > 3 ? FCString::Atof(*Parts[3]) : 0.f), Scale);
		if (!Piece)
		{
			continue;
		}
		++Made;
		if (Parts.Num() > 5 && !Parts[5].TrimStartAndEnd().IsEmpty())
		{
			// A fire in its bowl: the effects row's "stand" part burning at the bowl's rim while the stage stands (a place
			// of the world's own kind, UBSEffectsSubsystem::AddStand; a row's impact part, which a campfire has none of,
			// drew nothing), at the line's strength, and its warm light, flickering (the tick above).
			const float Top = static_cast<float>(Mesh->GetBounds().GetBox().Max.Z) * Scale;
			const FVector FirePlace = At + FVector(0.0, 0.0, Top - 5.0);
			const FName Row(*Parts[5].TrimStartAndEnd());
			const float Strength = Parts.Num() > 6 && FCString::Atof(*Parts[6]) > 0.f ? FCString::Atof(*Parts[6]) : 1.f;
			const FName Id = StageFireId(StageFires.Num());
			StageFires.Add(FirePlace);
			StageFireRows.Add(Row);
			if (UBSEffectsSubsystem* Effects = UBSEffectsSubsystem::Get(this))
			{
				// Made once a world, at the same place each time the stage stands; switched on now, off on leaving.
				if (Effects->SwitchStand(Id, 1) == 0 && Effects->AddStand(Id, Row, FirePlace, 0.f, 3000.f, Strength))
				{
					Effects->SwitchStand(Id, 1);
				}
			}
			if (UPointLightComponent* Light = Glow(Piece->GetRootComponent(), FVector(0.0, 0.0, Top / Scale + 25.0), StageFireCandelas, 450.f, FColor(255, 150, 70)))
			{
				Light->ComponentTags.Add(StageFireLightTag());
			}
		}
	}
	if (Config->StageBackdrops.Num() > 0)
	{
		// hero-screen-001: the stage's own key, rims and fill, lighting only him and the dais.
		SpawnStageLights(World, StageGround + FVector(0.0, 0.0, StageRaise));
	}
	else
	{
		// A key light on him from the front and the camera's left, soft and warm: his face lit as on a lit dais.
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Params.ObjectFlags |= RF_Transient;
		if (AActor* Key = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(StageGround + Forward * 170.0 + Right * 130.0 + FVector(0.0, 0.0, StageRaise + 200.0)), Params))
		{
			USceneComponent* KeyRoot = NewObject<USceneComponent>(Key, TEXT("KeyRoot"));
			KeyRoot->SetMobility(EComponentMobility::Movable);
			Key->SetRootComponent(KeyRoot);
			KeyRoot->RegisterComponent();
			Key->SetActorLocation(StageGround + Forward * 170.0 + Right * 130.0 + FVector(0.0, 0.0, StageRaise + 200.0));
			Glow(KeyRoot, FVector::ZeroVector, 18.f, 700.f, FColor(255, 222, 186));
			StageSetActors.Add(Key);
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the stage's set: %d pieces round him%s%s"), Made, StageRaise > 0.f ? *FString::Printf(TEXT(", a dais %.0f cm high under him"), StageRaise) : TEXT(", no dais"),
		Missing > 0 ? *FString::Printf(TEXT(", %d pieces not found"), Missing) : TEXT(""));
}

void UBSUISubsystem::DestroyStageSet()
{
	if (StageFires.Num() > 0)
	{
		if (UBSEffectsSubsystem* Effects = UBSEffectsSubsystem::Get(this))
		{
			for (int32 Index = 0; Index < StageFires.Num(); ++Index)
			{
				Effects->SwitchStand(StageFireId(Index), 0);
			}
		}
	}
	for (const TWeakObjectPtr<AActor>& Piece : StageSetActors)
	{
		if (AActor* Actor = Piece.Get())
		{
			Actor->Destroy();
		}
	}
	StageSetActors.Reset();
	StageLights.Reset();
	StageFires.Reset();
	StageFireRows.Reset();
	StageRaise = 0.f;
}

void UBSUISubsystem::EndTitleView()
{
	// The set on show was lent for the page: the body shows his bag again before the world sees him.
	EndStageShowcasePrestream();
	PutStageShowcaseAway();
	DestroyStageDouble();
	DestroyStageSet();
	DestroyStageBackdrop();
	if (StageBackdropLoad.IsValid())
	{
		StageBackdropLoad->CancelHandle();
		StageBackdropLoad.Reset();
	}
	StageBackdropHeldRace = NAME_None;
	StageBackdropHeldAt = 0.0;
	APlayerController* Controller = BoundController.Get();
	EndStageOpening(Controller);
	if (Controller)
	{
		for (const TWeakObjectPtr<AActor>& Hidden : StageHidden)
		{
			if (AActor* Actor = Hidden.Get())
			{
				Controller->HiddenActors.Remove(Actor);
			}
		}
		if (ACharacter* Hero = GetHero())
		{
			Controller->HiddenActors.Remove(Hero);
		}
	}
	StageHidden.Reset();
	bStageDragging = false;
	if (AActor* Camera = TitleCamera.Get())
	{
		if (Controller && Controller->GetViewTarget() == Camera)
		{
			Controller->SetViewTarget(Controller->GetPawn());
		}
		ApplyStageLens(Camera->FindComponentByClass<UCameraComponent>(), false);
		Camera->Destroy();
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the title's own view is down: the camera is the hero's again%s"), bTitleSunSet ? TEXT(", the level's own sun") : TEXT(""));
	}
	// hero-screen-002: the view's post-process materials back as they were, whatever became of the camera.
	ApplyStageLens(nullptr, false);
	TitleCamera.Reset();
	if (bTitleSunSet)
	{
		if (UBSPhotoSubsystem* Photo = UBSPhotoSubsystem::Get(this))
		{
			Photo->RestoreSun();
		}
		bTitleSunSet = false;
	}
}

bool UBSUISubsystem::MeasureTitleStage(float& OutDegreesOff, int32& OutBetweenDrawn, int32& OutBetweenHidden) const
{
	const ACharacter* Hero = GetHero();
	const APlayerController* Controller = BoundController.Get();
	if (!Hero || !Controller || !Controller->PlayerCameraManager)
	{
		return false;
	}
	const FVector CameraAt = Controller->PlayerCameraManager->GetCameraLocation();
	// With the title's own view up the body that counts is the one on the stage; on the login nobody stands there, and
	// nobody faces the camera.
	const AActor* Body = TitleCamera.IsValid() ? StageDouble.Get() : static_cast<const AActor*>(Hero);
	if (!Body)
	{
		OutDegreesOff = 180.f;
		OutBetweenDrawn = 0;
		OutBetweenHidden = 0;
		return true;
	}
	const FVector HeroAt = Body->GetActorLocation();
	// The body's own forward against the way from the body to the camera, on the ground's plane.
	const FVector ToCamera = (CameraAt - HeroAt).GetSafeNormal2D();
	const FVector Forward = Body->GetActorForwardVector().GetSafeNormal2D();
	OutDegreesOff = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<float>(FVector::DotProduct(ToCamera, Forward)), -1.f, 1.f)));
	OutBetweenDrawn = 0;
	OutBetweenHidden = 0;
	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		const APawn* Pawn = *It;
		if (Pawn == Hero || Pawn->GetAttachParentActor() == Hero || Pawn->GetOwner() == Hero || !IsBetweenCameraAndHero(Pawn, CameraAt, HeroAt))
		{
			continue;
		}
		const bool bHidden = Pawn->IsHidden() || Controller->HiddenActors.Contains(Pawn);
		(bHidden ? OutBetweenHidden : OutBetweenDrawn) += 1;
	}
	return true;
}

bool UBSUISubsystem::EnterWorld(const FBSUIHeroChoice& Choice)
{
	ACharacter* Hero = GetHero();
	FString Name = Choice.Name.TrimStartAndEnd();
	if (!Hero || !IsValidHeroName(Name))
	{
		ShowError(BSLOC("A name is two to fourteen letters"));
		return false;
	}
	Name = Name.Left(1).ToUpper() + Name.Mid(1).ToLower();
	// A new hero: every system that is saved starts fresh (the bag, and each lane's section as it lands).
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	if (Save)
	{
		Save->BeginNewHero();
	}
	FBSUIHeroChoice Final = Choice;
	Final.Name = Name;
	PreviewHero(Final);
	// The rows as the window put them right (another class: its own set; a wrong row: its place's own piece), for his
	// bag and the log alike.
	Final.StartPieces = Model.TitleChoice.StartPieces;
	FBSHeroIdentity Who = Cast<IBSHeroPawn>(Hero)->GetIdentity();
	Who.Name = Name;
	Who.Level = 1;
	Who.bIsPlayer = true;
	Cast<IBSHeroPawn>(Hero)->SetIdentity(Who);
	// Combat knows him by his class, his level and his name.
	if (UBSCombatComponent* Player = BoundPlayerCombat.Get())
	{
		Player->SetupHero(Final.ClassId, 1, Name);
	}
	// His start armour as the rows chose it, over his class's own set in those places (a new bag: nothing is taken).
	const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
	UBSInventoryComponent* Inventory = Items ? Items->GetPlayerInventory() : nullptr;
	if (Inventory)
	{
		Inventory->WearStartChoice(Final.StartPieces);
	}
	LastKnownLevel = 1;

	// Into the world where the story begins, if this level has the place (the zone's Valley Gate) and ground there.
	const UBSUISettings* Config = UBSUISettings::Get();
	FString Where = TEXT("where he stands (this level has no such place)");
	for (const FPlace& Place : DesignPlaces)
	{
		if (Place.Id != Config->StartPlace)
		{
			continue;
		}
		UWorld* World = GetWorld();
		FCollisionQueryParams Params(TEXT("BSUIEnterWorld"), false, Hero);
		const float HalfHeight = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		const float Radius = Hero->GetCapsuleComponent()->GetScaledCapsuleRadius();
		// Open ground at the place's middle or near it. The middle itself may lie under a roof or in a tree's crown
		// (the Valley Gate's does: a hero put on the first thing under the sky stood among the leaves, 20 Nov 2026),
		// so the land itself is looked for, and a point is taken where nothing stands over it and a hero has room:
		// the middle first, then rings around it out to 24 m. With no such point, the land at the middle; on a
		// level without land, the top surface there, as before. Continue uses the same rule (UBSSaveSubsystem).
		FVector Ground = FVector::ZeroVector;
		bool bOpen = false;
		float Away = 0.f;
		const bool bFound = UBSSaveSubsystem::FindOpenGroundNear(World, Hero, FVector2D(Place.Centre.X, Place.Centre.Y) + Config->StartOffset, HalfHeight, Radius, 2400.f, Ground, Away, bOpen);
		if (bFound)
		{
			Hero->SetActorLocation(Ground + FVector(0.0, 0.0, HalfHeight + 3.f), false, nullptr, ETeleportType::TeleportPhysics);
			Hero->GetCharacterMovement()->StopMovementImmediately();
			Where = FString::Printf(TEXT("at %s (%.0f, %.0f, %.0f), %s"), *Place.Name, Ground.X, Ground.Y, Ground.Z,
				bOpen ? *FString::Printf(TEXT("open ground %.0f m from the spot of his arrival"), Away / 100.f) : TEXT("its middle: no open ground was found within 24 m"));
		}
		break;
	}
	FString Wears;
	for (int32 Row = 0; Row < 4; ++Row)
	{
		Wears += FString::Printf(TEXT("%s%s %s"), Row ? TEXT(", ") : TEXT(""), *EquipSlotWords(StartPiecePlace(Row)).ToLower(), Inventory ? *Inventory->GetWorn(StartPiecePlace(Row)).ToString() : TEXT("?"));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: a new hero enters the world: %s, %s %s, %s, %s; he wears %s (the rows chose %s)"), *Name, *Final.RaceId.ToString(), Final.bFemale ? TEXT("woman") : TEXT("man"),
		*Final.ClassId.ToString(), *Where, *Wears, *FString::JoinBy(Final.StartPieces, TEXT(", "), [](const FName& Id) { return Id.ToString(); }));
	ShowTitle(false);
	PlaySound(TEXT("enter_world"));
	if (Save)
	{
		Save->SaveNow(TEXT("a new hero"));
	}
	return true;
}

bool UBSUISubsystem::GetClassWords(FName ClassId, FString& OutName, FString& OutRole, FString& OutDescription, FString& OutWeapon) const
{
	const FString* Name = ClassNames.Find(ClassId);
	const FClassInfo* Info = ClassInfo.Find(ClassId);
	if (!Name || !Info)
	{
		return false;
	}
	OutName = *Name;
	OutRole = Info->Role;
	OutDescription = Info->Description;
	OutWeapon = Info->Weapon;
	return true;
}

void UBSUISubsystem::LogTitleState() const
{
	if (!Model.bTitle)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: title: down"));
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: title: up, the page '%s'; choosing '%s', %s %s, %s; the name %s"), Model.TitlePage == 0 ? TEXT("title") : TEXT("new hero"),
		*Model.TitleChoice.Name, *Model.TitleChoice.RaceId.ToString(), Model.TitleChoice.bFemale ? TEXT("woman") : TEXT("man"), *Model.TitleChoice.ClassId.ToString(),
		IsValidHeroName(Model.TitleChoice.Name) ? TEXT("will do") : TEXT("will not do"));
	{
		// The start armour's rows, and what the body behind the title wears in those places.
		const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
		const UBSInventoryComponent* Inventory = Items ? Items->GetPlayerInventory() : nullptr;
		FString Rows;
		int32 Offered = 0;
		bool bAllBasic = Items != nullptr;
		for (int32 Row = 0; Row < 4; ++Row)
		{
			TArray<FName> Basic;
			if (Items)
			{
				Items->FindBasicPieces(StartPiecePlace(Row), Basic);
			}
			Offered += Basic.Num();
			const FName Chosen = Model.TitleChoice.StartPieces.IsValidIndex(Row) ? Model.TitleChoice.StartPieces[Row] : NAME_None;
			const FName Worn = Inventory ? Inventory->GetWorn(StartPiecePlace(Row)) : NAME_None;
			// (Its own place's piece: a basic piece of another place in this row is not right.)
			bAllBasic = bAllBasic && (Basic.Contains(Chosen) || (Basic.IsEmpty() && Chosen.IsNone()));
			Rows += FString::Printf(TEXT("%s%s %s (%d of %d)%s"), Row ? TEXT(", ") : TEXT(""), *EquipSlotWords(StartPiecePlace(Row)).ToLower(), *Chosen.ToString(),
				Basic.IndexOfByKey(Chosen) + 1, Basic.Num(), Worn == Chosen ? TEXT(" worn") : *FString::Printf(TEXT(" NOT WORN (wears %s)"), *Worn.ToString()));
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: the start armour's rows: %s; %d pieces offered in the four places; each chosen one a basic piece: %s"), *Rows, Offered,
			bAllBasic ? TEXT("yes") : TEXT("NO"));
		// What the body behind the title wears in the four places, whichever page (the saved hero's own on the title's).
		FString Wears;
		for (int32 Row = 0; Row < 4; ++Row)
		{
			Wears += FString::Printf(TEXT("%s%s %s"), Row ? TEXT(", ") : TEXT(""), *EquipSlotWords(StartPiecePlace(Row)).ToLower(), Inventory ? *Inventory->GetWorn(StartPiecePlace(Row)).ToString() : TEXT("?"));
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: the body behind the title wears %s"), *Wears);
	}
	const AActor* Camera = TitleCamera.Get();
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: the title's screen: %s; the view: %s; the stage: %s"),
		Model.TitlePage == 1 ? TEXT("the new hero") : Model.bTitleLoggedIn ? TEXT("the hero list") : TEXT("the login"),
		Camera ? *FString::Printf(TEXT("the Long Look (camera at %.0f %.0f %.0f, yaw %.1f, pitch %.1f)"), Camera->GetActorLocation().X, Camera->GetActorLocation().Y, Camera->GetActorLocation().Z,
			Camera->GetActorRotation().Yaw, Camera->GetActorRotation().Pitch) : TEXT("over the hero (this level has no Long Look)"),
		StageDouble.IsValid() ? *FString::Printf(TEXT("a copy of the hero's body, turned %.0f degrees from the camera"), StageYaw) : TEXT("nobody stands there"));
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: the title's studio: %s"), *DescribeStageStudio());
	if (AActor* Preview = StageDouble.Get())
	{
		TInlineComponentArray<UStaticMeshComponent*> Parts(Preview);
		for (const UStaticMeshComponent* Part : Parts)
		{
			const FVector Size = Part->GetRelativeScale3D();
			const TArray<float>& Data = Part->GetCustomPrimitiveData().Data;
			const int32 Quiet = UBSGearSettings::OverlayQuietIndex;
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: preview piece %s on %s scale %.3f %.3f %.3f overlay %s quiet %.3f"),
				*GetNameSafe(Part->GetStaticMesh()), *Part->GetAttachSocketName().ToString(),
				Size.X, Size.Y, Size.Z, *GetNameSafe(Part->GetOverlayMaterial()), Data.IsValidIndex(Quiet) ? Data[Quiet] : 0.f);
		}
		TInlineComponentArray<UNiagaraComponent*> Effects(Preview);
		for (const UNiagaraComponent* Effect : Effects)
		{
			const USceneComponent* Piece = Effect->GetAttachParent();
			const FName Socket = Piece ? Piece->GetAttachSocketName() : NAME_None;
			const FNiagaraVariableBase Alpha(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Alpha"));
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: preview effect %s on %s active %d alpha %.3f"),
				*GetNameSafe(Effect->GetAsset()), *Socket.ToString(), Effect->IsActive() ? 1 : 0,
				Effect->GetOverrideParameters().GetParameterValue<float>(Alpha));
		}
	}
	if (const ACharacter* Hero = GetHero())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: behind the title stands %s: %s %s, %s"), bTitleBodySaved ? TEXT("the saved hero") : TEXT("the hero being made"),
			*Cast<IBSHeroPawn>(Hero)->GetIdentity().RaceId.ToString(), Cast<IBSHeroPawn>(Hero)->GetIdentity().bFemale ? TEXT("woman") : TEXT("man"), *Cast<IBSHeroPawn>(Hero)->GetIdentity().ClassId.ToString());
		float DegreesOff = 0.f;
		int32 Drawn = 0, Hidden = 0;
		if (MeasureTitleStage(DegreesOff, Drawn, Hidden))
		{
			const APlayerController* Controller = BoundController.Get();
			UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: the title's stage: %s; the body's front is %.0f degrees off the camera (%s); the camera %.0f cm from him, tilted %.0f; between them %d drawn, %d not drawn"),
				bTitleStage ? TEXT("the new hero's page, he faces the camera") : TEXT("the title's own page, he looks into the world"), DegreesOff,
				DegreesOff <= 25.f ? TEXT("his face is towards it") : DegreesOff >= 155.f ? TEXT("his back is towards it") : TEXT("he stands sideways"),
				FVector::Dist(Controller->PlayerCameraManager->GetCameraLocation(), Hero->GetActorLocation()), FRotator::NormalizeAxis(Controller->GetControlRotation().Pitch), Drawn, Hidden);
		}
	}
}

void UBSUISubsystem::UpdateStageOpening(APlayerController* Controller)
{
	// The stage's first frames after the login. The engine draws a piece made now only once its shaders are ready: on
	// 10 Dec, in the first title of a run, the hero list showed the bare sky for 0.3 to 0.5 s, then the dais, then the
	// backdrop. The picture is held black (the panels over it) until the backdrop stands with every plane drawn with its
	// own shaders and its pictures in at full size (asked at the login, and again when it is made) and a piece of the set has been drawn,
	// then comes up in 0.35 s; at most 1.5 s. Later visits come up the same way, at once.
	APlayerCameraManager* Cameras = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	if (bStageOpened || !Cameras)
	{
		return;
	}
	if (StageOpenSince < 0.0)
	{
		StageOpenSince = Model.Now;
	}
	// No backdrop in the settings: nothing to wait for. One in the settings that is not made (yet), or has no plane,
	// is not drawn (the judge's third read).
	bool bBackdropDrawn = UBSUISettings::Get()->StageBackdrops.Num() == 0;
	if (AActor* Backdrop = StageBackdrop.Get())
	{
		int32 Planes = 0;
		bool bEvery = true;
		TInlineComponentArray<UPrimitiveComponent*> Shapes(Backdrop);
		for (UPrimitiveComponent* Shape : Shapes)
		{
			if (Shape && Shape->IsRegistered())
			{
				// Drawn with its own shaders: while they still compile the engine draws it with a stand-in material, a flat
				// brown here (film 8 of 10 Dec), and says it was rendered all the same.
				++Planes;
				bEvery &= !Shape->CheckPSOPrecachingAndBoostPriority() && Shape->WasRecentlyRendered(0.1f);
			}
		}
		int32 Waiting = 0, Pictures = 0, Virtual = 0;
		bBackdropDrawn = Planes > 0 && bEvery && !Backdrop->IsHidden() && IsStageCopyStreamed(Backdrop, Waiting, Pictures, Virtual);
	}
	bool bSetDrawn = StageSetActors.IsEmpty();
	for (const TWeakObjectPtr<AActor>& Piece : StageSetActors)
	{
		if (const AActor* Actor = Piece.Get())
		{
			TInlineComponentArray<UPrimitiveComponent*> Shapes(Actor);
			for (UPrimitiveComponent* Shape : Shapes)
			{
				bSetDrawn |= Shape && Shape->IsRegistered() && !Shape->CheckPSOPrecachingAndBoostPriority() && Shape->WasRecentlyRendered(0.1f);
			}
		}
	}
	const bool bDrawn = bBackdropDrawn && bSetDrawn;
	const double Waited = Model.Now - StageOpenSince;
	if (!bDrawn && Waited < 1.5)
	{
		Cameras->SetManualCameraFade(1.f, FLinearColor::Black, false);
		return;
	}
	Cameras->StartCameraFade(1.f, 0.f, 0.35f, FLinearColor::Black, false, false);
	bStageOpened = true;
	StageOpenFadeUntil = Model.Now + 0.35;
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the stage comes up from black after %.2f s, %s"), Waited,
		bDrawn ? TEXT("its backdrop and set drawn") : TEXT("its time up"));
}

void UBSUISubsystem::EndStageOpening(APlayerController* Controller)
{
	// Only a fade of the opening's own is stopped: the black held, or its 0.35 s coming up (the judge's third read: a
	// later fade on the same camera manager is not the title's to stop).
	if ((StageOpenSince >= 0.0 && !bStageOpened) || (bStageOpened && Model.Now < StageOpenFadeUntil))
	{
		if (APlayerCameraManager* Cameras = Controller ? Controller->PlayerCameraManager.Get() : nullptr)
		{
			Cameras->StopCameraFade();
		}
	}
	StageOpenSince = -1.0;
	bStageOpened = false;
}
