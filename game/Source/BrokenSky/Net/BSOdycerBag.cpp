#include "BSOdycerMode.h"

#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
#include "UI/SBSHud.h"
#include "UI/BSWestWindow.h"
#include "UI/BSProfessions.h"
#include "UI/BSUINews.h"
#include "Items/BSItemTypes.h"
#include "UI/BSUISettings.h"
#include "BSText.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#include "Core/BSGameSettings.h"
#include "Gear/BSWornComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/PointLightComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Rendering/DrawElements.h"

// Mirrored from Zig game/faction_system.zig getReputationRank. The name
// in standing_sync describes membership, not the numerical reputation rank.
namespace BSStanding
{
	constexpr int32 Floors[] = {MIN_int32, -2100, -900, -300, 300, 900, 2100, 5000};
	constexpr int32 RankAt(int32 Score)
	{
		for (int32 I = 7; I > 0; --I)
			if (Score >= Floors[I]) return I;
		return 0;
	}
	constexpr bool Boundaries()
	{
		for (int32 I = 1; I < 8; ++I)
			if (RankAt(Floors[I]) != I || RankAt(Floors[I]-1) != I-1) return false;
		return RankAt(MIN_int32) == 0 && RankAt(MAX_int32) == 7;
	}
	static_assert(Boundaries());

	FString RankName(int32 Rank)
	{
		switch (Rank)
		{
			case 0: return BSLOCX("Hated", "standing");
			case 1: return BSLOCX("Hostile", "standing");
			case 2: return BSLOCX("Unfriendly", "standing");
			case 3: return BSLOCX("Neutral", "standing");
			case 4: return BSLOCX("Friendly", "standing");
			case 5: return BSLOCX("Honored", "standing");
			case 6: return BSLOCX("Revered", "standing");
			case 7: return BSLOCX("Exalted", "standing");
			default: return FString();
		}
	}
}

// A collision-free display actor. Its only inputs are the last accepted inventory
// and the kit catalog. No controller, inventory component or replicated state.
class FBSCharacterPreview
{
public:
	void Clear()
	{
		if (!bTried) return;
		if (Actor.IsValid()) Actor->Destroy();
		Actor.Reset();
		Clothing.Reset();
		Weapons.Reset();
		FramesCaptured = 0;
		Camera.Reset();
		Brush.SetResourceObject(nullptr);
		Target.Reset();
		bTried = false;
	}

	void Update(UWorld* World, FName ClassId, const FBSUICharacterSheet& Data, double Now)
	{
		if (!World || !World->IsGameWorld() || World->bIsTearingDown) return;
		if (bTried && Equipment.Num() != Data.Gear.Num()) Clear();
		for (int32 I = 0; bTried && I < Data.Gear.Num(); ++I)
		{
			const auto& Row = Data.Gear[I];
			if (Equipment[I] == Row.ItemId) continue;
			if (Row.WornSlot == EBSEquipSlot::MainHand || Row.WornSlot == EBSEquipSlot::OffHand ||
				!Clothing.IsValid() || !Actor.IsValid())
			{
				Clear();
				break;
			}
			// The badge is a Slate overlay. Armour uses the live modular body, preserving the idle pose.
			if (Row.WornSlot != EBSEquipSlot::Neck)
			{
				if (!Clothing->SetWorn(Row.ItemId, Row.WornSlot) ||
					Clothing->HasPiece(Row.WornSlot) != !Row.ItemId.IsNone())
				{
					Clear();
					break;
				}
				Isolate(Actor.Get());
				NextFrame = Now;
				UE_LOG(LogTemp, Display, TEXT("SkyClient armour slot=%d visible=%d frame=%llu"),
					I, Clothing->HasPiece(Row.WornSlot), GFrameCounter);
			}
			Equipment[I] = Row.ItemId;
		}
		if (!bTried)
		{
			Equipment.Reset();
			for (const auto& Row : Data.Gear) Equipment.Add(Row.ItemId);
			bTried = true;
			Create(World, ClassId, Data);
			NextFrame = Now + .12;
		}
		if (Camera.IsValid() && Now >= NextFrame)
		{
			if (bPresentWeapons) PresentWeapons(ClassId);
			Camera->CaptureScene();
		if (FramesCaptured < 3) ++FramesCaptured;
			NextFrame = Now + .066;
		}
	}

	int32 Draw(const FGeometry& Frame, FSlateWindowElementList& Elements, int32 Layer, bool Wide) const
	{
		if (!Camera.IsValid() || !Target.IsValid()) return Layer;
		const FVector2f Size = Wide ? FVector2f(252.f, 414.f) : FVector2f(152.f, 250.f);
		const FVector2f Origin = Wide ? FVector2f(102.f, 96.f) : FVector2f((Frame.GetLocalSize().X - Size.X) * .5f, 190.f);
		FSlateDrawElement::MakeBox(Elements, ++Layer, Frame.ToPaintGeometry(Size, FSlateLayoutTransform(Origin)),
			&Brush, ESlateDrawEffect::InvertAlpha);
		return Layer;
	}

	bool ReadyForShot() const { return FramesCaptured >= 3; }
	bool bPresentWeapons = FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWeaponReview"));

private:
	int32 FramesCaptured = 0;
	TWeakObjectPtr<UBSWornComponent> Clothing;
	TArray<TWeakObjectPtr<UStaticMeshComponent>> Weapons;

	static void Isolate(ACharacter* Doll)
	{
		TInlineComponentArray<UPrimitiveComponent*> Parts(Doll);
		for (auto* Part : Parts)
		{
			Part->SetVisibleInSceneCaptureOnly(true);
			Part->SetCastShadow(false);
		}
	}

	// Rotate only the preview meshes around their authored grips. The hand sockets still
	// drive translation. Present the broad face of the bow and blades to the camera.
	void PresentWeapons(FName ClassId)
	{
		const FVector Right = Camera->GetRightVector();
		const FVector Up = Camera->GetUpVector();
		const FVector Forward = Camera->GetForwardVector();
		for (const auto& Ref : Weapons)
		{
			UStaticMeshComponent* Part = Ref.Get();
			if (!Part || !Part->GetStaticMesh()) continue;
			const FBoxSphereBounds Bounds = Part->GetStaticMesh()->GetBounds();
			int32 Long = 0, Thin = 0;
			for (int32 I = 1; I < 3; ++I)
			{
				if (Bounds.BoxExtent[I] > Bounds.BoxExtent[Long]) Long = I;
				if (Bounds.BoxExtent[I] < Bounds.BoxExtent[Thin]) Thin = I;
			}
			if (Long == Thin) continue;
			FVector Axis = FVector::ZeroVector, Normal = FVector::ZeroVector;
			Axis[Long] = Bounds.Origin[Long] < 0. ? -1. : 1.;
			Normal[Thin] = 1.;
			// Staff sockets sit above the midpoint. The long half leads to the foot.
			const bool Staff = ClassId == TEXT("cl_mage") || ClassId == TEXT("cl_mender");
			const bool Bow = ClassId == TEXT("cl_archer");
			const bool Daggers = ClassId == TEXT("cl_skirmisher");
			const double Side = Part->GetAttachSocketName() == TEXT("Gear_HandL") ? 1. : -1.;
			FVector Heading = Up;
			if (Staff) Heading = -Up + Right * .09 - Forward * .82;
			else if (Daggers) Heading = Up * .85 + Right * Side;
			else if (!Bow) Heading = Up - Right * .32 - Forward * .65;
			const FQuat Local = FRotationMatrix::MakeFromXZ(Axis, Normal).ToQuat();
			const FQuat View = FRotationMatrix::MakeFromXZ(Heading, Forward).ToQuat();
			Part->SetWorldRotation(View * Local.Inverse());
		}
	}

	bool bTried = false;
	double NextFrame = 0.;
	TWeakObjectPtr<ACharacter> Actor;
	TWeakObjectPtr<USceneCaptureComponent2D> Camera;
	TStrongObjectPtr<UTextureRenderTarget2D> Target;
	FSlateBrush Brush;
	TArray<FName> Equipment;

	void Create(UWorld* World, FName ClassId, const FBSUICharacterSheet& Data)
	{
		USkeletalMesh* Body = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/BrokenSky/Heroes/HumanMan/SK_HumanMan.SK_HumanMan"));
		UAnimSequence* Idle = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Idle.A_Hero_Idle"));
		const FBSClassGear* Kit = UBSGameSettings::Get()->FindGear(ClassId);
		if (!Body || !Idle || !Kit) return;
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACharacter* Doll = World->SpawnActor<ACharacter>(FVector(0, 0, 12000), FRotator::ZeroRotator, Params);
		if (!Doll) return;
		Actor = Doll;
		Doll->SetActorEnableCollision(false);
		Doll->SetReplicates(false);
		Doll->GetCharacterMovement()->DisableMovement();
		Doll->GetCharacterMovement()->SetComponentTickEnabled(false);
		USkeletalMeshComponent* Mesh = Doll->GetMesh();
		Mesh->SetRelativeLocationAndRotation(FVector::ZeroVector, FRotator::ZeroRotator);
		Mesh->SetSkeletalMesh(Body);
		Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Mesh->PlayAnimation(Idle, true);
		UBSWornComponent* Clothes = NewObject<UBSWornComponent>(Doll);
		Clothing = Clothes;
		Clothes->RegisterComponent();
		Clothes->BodyChanged();
		int32 Hands = 0, Armour = 0;
		auto Attach = [&](const FBSGearPiece& Piece, bool bPose)
		{
			if (!Mesh->DoesSocketExist(Piece.DrawnSocket)) return;
			UStaticMesh* Asset = Cast<UStaticMesh>(Piece.Mesh.TryLoad());
			if (!Asset) return;
			auto* Part = NewObject<UStaticMeshComponent>(Doll);
			Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Part->SetCanEverAffectNavigation(false);
			Part->SetStaticMesh(Asset);
			Part->SetupAttachment(Mesh, Piece.DrawnSocket);
			Part->RegisterComponent();
			if (bPose)
				Weapons.Add(Part);
			++Hands;
		};
		for (const auto& Row : Data.Gear)
		{
			if (Row.ItemId.IsNone()) continue;
			if (Row.WornSlot == EBSEquipSlot::MainHand)
			{
				if (Row.ItemId != Kit->MainHand.ItemId) continue;
				Attach(Kit->MainHand, true);
				if (ClassId == TEXT("cl_skirmisher")) Attach(Kit->OffHand, true);
			}
			else if (Row.WornSlot == EBSEquipSlot::OffHand)
			{
				if (Row.ItemId == Kit->OffHand.ItemId) Attach(Kit->OffHand, false);
			}
			else if (Row.WornSlot != EBSEquipSlot::Neck && Clothes->SetWorn(Row.ItemId, Row.WornSlot) &&
				Clothes->HasPiece(Row.WornSlot)) ++Armour;
		}
		if (ClassId == TEXT("cl_archer") && !FParse::Param(FCommandLine::Get(), TEXT("BSOdycerNarrowSheet")) &&
			Mesh->DoesSocketExist(Kit->Worn.StowedSocket))
		{
			if (auto* Asset = Cast<UStaticMesh>(Kit->Worn.Mesh.TryLoad()))
			{
				auto* Quiver = NewObject<UStaticMeshComponent>(Doll);
				Quiver->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Quiver->SetCanEverAffectNavigation(false);
				Quiver->SetStaticMesh(Asset);
				Quiver->SetupAttachment(Mesh,Kit->Worn.StowedSocket);
				Quiver->RegisterComponent();
			}
		}
		Clothes->SetComponentTickEnabled(false);
		// Local studio lights stay with the isolated mannequin high above the playable area.
		auto Light = [&](FVector Offset, FLinearColor Color, float Power)
		{
			auto* Source = NewObject<UPointLightComponent>(Doll);
			Source->SetupAttachment(Doll->GetRootComponent());
			Source->SetRelativeLocation(Offset);
			Source->SetCastShadows(false);
			Source->SetUseInverseSquaredFalloff(false);
			Source->SetLightFalloffExponent(2.f);
			Source->SetAttenuationRadius(460.f);
			Source->SetLightColor(Color);
			Source->SetIntensity(Power);
			Source->RegisterComponent();
		};
		Light(FVector(125., 175., 230.), FLinearColor(1.f, .87f, .73f), 7.f);
		Light(FVector(-150., 135., 120.), FLinearColor(.61f, .78f, 1.f), 4.f);
		Isolate(Doll);
		Target.Reset(NewObject<UTextureRenderTarget2D>(GetTransientPackage()));
		Target->ClearColor = FLinearColor::Black;
		Target->InitCustomFormat(304, 500, PF_FloatRGBA, true);
		Target->UpdateResourceImmediate(true);
		Brush.SetResourceObject(Target.Get());
		Brush.DrawAs = ESlateBrushDrawType::Image;
		auto* Capture = NewObject<USceneCaptureComponent2D>(Doll);
		Capture->SetupAttachment(Doll->GetRootComponent());
		Capture->bCaptureEveryFrame = false;
		Capture->bCaptureOnMovement = false;
		Capture->TextureTarget = Target.Get();
		Capture->CaptureSource = SCS_SceneColorHDR;
		Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
		Capture->ShowOnlyActors.Add(Doll);
		Capture->ShowFlags.SetAtmosphere(false);
		Capture->ShowFlags.SetFog(false);
		Capture->ShowFlags.SetDynamicShadows(false);
		Capture->ProjectionType = ECameraProjectionMode::Orthographic;
		Capture->OrthoWidth = 145.f;
		const FVector From(135., 370., 111.);
		Capture->SetRelativeLocationAndRotation(From, (FVector(-8, 0, 91) - From).Rotation());
		Capture->RegisterComponent();
		Camera = Capture;
		UE_LOG(LogTemp, Display, TEXT("SkyClient character preview armour=%d hands=%d"), Armour, Hands);
	}
};


// The layout maps visible cells to rows of one validated response. Only the
// mode may issue commands, always by instance id. No solo inventory component.
class SBSOdycerBag final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBSOdycerBag) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&, ABSOdycerMode* InMode)
	{
		Owner = InMode;
		Position.Pose = {.98f, .97f, 1.f};
		if (!InMode->bResumeProbe && !InMode->bBagInputProbe && InMode->HonorRole < 0)
			Position.Load(InMode->Hero, TEXT("Bag"), FVector2f(.98f, .97f),
				InMode->BagLayout.IsEmpty() ? &InMode->BagLayout : nullptr);
		SetVisibility(InMode->bResumeProbe ? EVisibility::HitTestInvisible : EVisibility::Visible);
		Kit.Load(false);
		CharacterGroup = Kit.Group(TEXT("win.character"));
		CharacterGroup.Size.X = 566.f;
		if (!FParse::Param(FCommandLine::Get(), TEXT("BSOdycerNarrowSheet"))) UseWideLayout();
		if (InMode->bSheetEnabled)
		{
			FString Data;
			TSharedPtr<FJsonObject> Classes;
			const TArray<TSharedPtr<FJsonValue>>* RowsByClass = nullptr;
			if (FFileHelper::LoadFileToString(Data, *FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data/classes.json"))) &&
				FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Data), Classes) && Classes->TryGetArrayField(TEXT("classes"), RowsByClass))
			{
				for (const auto& Entry : *RowsByClass)
				{
					const auto& ClassRow = Entry->AsObject();
					if (ClassRow.IsValid() && ClassRow->GetStringField(TEXT("id")) == InMode->SheetClass)
						ClassLabel = ClassRow->GetStringField(TEXT("name"));
				}
			}
		}
		FString Text;
		TSharedPtr<FJsonObject> Root;
		if (Group().RepeatCount != 48 ||
			!FFileHelper::LoadFileToString(Text, *FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data/items.json"))) ||
			!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root)) return;
		const UBSUISettings* Config = UBSUISettings::Get();
		// The workshop has its own catalogue. Add visual records only, never
		// manufacture inventory entries or derive an action id from an icon.
		TMap<FName,FName> Icons = Config->ItemIcons;
		TArray<TSharedPtr<FJsonValue>> Records = Root->GetArrayField(TEXT("items"));
		auto AddIcon = [&](FName Key, const FString& Label, FName Icon)
		{
			auto Record = MakeShared<FJsonObject>();
			Record->SetStringField(TEXT("id"), Key.ToString());
			Record->SetStringField(TEXT("name"), Label);
			Records.Add(MakeShared<FJsonValueObject>(Record));
			Icons.Add(Key, Icon);
		};
		AddIcon(TEXT("west_unknown"), FString(), TEXT("icon_ui_bag"));
		const TCHAR* Books[] = {TEXT("professions.json"), TEXT("professions_practice.json")};
		for (int32 Book = 0; Book < 2; ++Book)
		{
			TSharedPtr<FJsonObject> Jobs;
			TArray<FString> Products;
			if (!FFileHelper::LoadFileToString(Text, *(FPaths::ProjectContentDir()/TEXT("BrokenSky/Data")/Books[Book])) ||
				!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Jobs) || !Jobs ||
				!Jobs->TryGetStringArrayField(TEXT("items"), Products) || Products.Num() != 16) continue;
			for (int32 I = 0; I < Products.Num(); ++I)
				AddIcon(FName(*FString::Printf(TEXT("west_product_%d"), Book*16+I)), Products[I], BSProfessions::RecipeIcon(Book*16+I));
		}
		Root->SetArrayField(TEXT("items"), Records);
		Catalog.Load(Root, Config->ItemIconByKind, Icons, 1, Config->BagStack);
		for (const auto& Pair : Catalog.GetItems())
		{
			// Ambiguous artwork uses a neutral icon with the server label in the tooltip.
			const FString& Name = Pair.Value.Name;
			if (FName* Match = Art.Find(Name)) *Match = NAME_None;
			else Art.Add(Name, Pair.Key);
		}
	}

	virtual void Tick(const FGeometry& Geometry, const double Now, const float Delta) override
	{
		SLeafWidget::Tick(Geometry, Now, Delta);
		if (!ShowSheet())
		{
			Page = EPage::Hero;
			bDetailsOpen = false;
			Preview.Clear();
		}
		else if (Owner->bFeatsOpen) Page = EPage::Feats;
		else if (Page == EPage::Feats) Page = EPage::Hero;
		else if (DrawHero())
			Preview.Update(Owner->GetWorld(), FName(*Owner->SheetClass), CharacterSheet, Now);
		else if (Page == EPage::Reputation && !Owner->bFactionOpen && !Owner->bFactionPoll && Now >= NextStandingRead)
		{
			NextStandingRead = Now + 3.;
			Owner->RequestFaction();
		}
	}

	bool Read(const TArray<TSharedPtr<FJsonValue>>& Items, ABSOdycerMode& Mode)
	{
		Selection.Clear();
		if (Group().RepeatCount != BSWestInput::PageSize || !Catalog.NumItems()) return false;
		Dragged.Reset();
		PaintedSale.Reset();
		Focus = INDEX_NONE;
		View = FBSBagReview();
		View.Silver = Mode.BagSilver;
		int32 Used = 0;
		for (bool Equipped : Mode.BagWorn) if (!Equipped) ++Used;
		View.Slots.SetNum(BSWestInput::DisplayCells(Used));
		Loose.Init(INDEX_NONE, View.Slots.Num());
		Worn.Reset();
		Materials.Reset();
		bSheetPainted = false;
		SheetRows.Reset();
		SheetSlots.Reset();
		CharacterSheet = FBSUICharacterSheet();
		if (Mode.bSheetEnabled)
		{
			CharacterSheet.Name = FBSText::Raw(Mode.SheetName);
			CharacterSheet.Description = BSLOC("Right-click to take off");
			CharacterSheet.Role = ClassLabel;
			// Zig core/inventory_types.zig InventorySlot, in the original UI order.
			auto AddSlot = [&](int32 Wire, EBSEquipSlot Slot)
			{
				SheetSlots.Add(Wire);
				auto& Piece = CharacterSheet.Gear.AddDefaulted_GetRef();
				Piece.WornSlot = Slot;
				Piece.Slot = UBSUISubsystem::EquipSlotShown(Slot);
			};
			AddSlot(13, EBSEquipSlot::MainHand);
			if (Mode.SheetClass == TEXT("cl_knight")) AddSlot(14, EBSEquipSlot::OffHand);
			AddSlot(8, EBSEquipSlot::Hands);
			AddSlot(1, EBSEquipSlot::Neck);
			AddSlot(3, EBSEquipSlot::Chest);
			AddSlot(5, EBSEquipSlot::Legs);
			AddSlot(6, EBSEquipSlot::Feet);
			if (bWide)
			{
				const bool French = FBSText::GetLanguage() == TEXT("fr");
				// Display-only slots have no client item until a real template is supplied.
				auto Reserve = [&](int32 Wire, const TCHAR* Fr, const TCHAR* En)
				{
					SheetSlots.Add(Wire);
					auto& Piece = CharacterSheet.Gear.AddDefaulted_GetRef();
					Piece.WornSlot = EBSEquipSlot::None;
					Piece.Slot = French ? Fr : En;
				};
				Reserve(0,TEXT("Casque"),TEXT("Head"));
				Reserve(2,TEXT("Épaules"),TEXT("Shoulders"));
				Reserve(4,TEXT("Taille"),TEXT("Waist"));
				Reserve(7,TEXT("Poignets"),TEXT("Wrists"));
				Reserve(9,TEXT("Bague 1"),TEXT("Ring 1"));
				Reserve(10,TEXT("Bague 2"),TEXT("Ring 2"));
				Reserve(11,TEXT("Artefact"),TEXT("Artifact"));
				Reserve(12,TEXT("Bijou"),TEXT("Trinket"));
				// The class quiver is a worn accessory. Do not equate it with Zig ranged (15).
				if (Mode.SheetClass == TEXT("cl_archer")) Reserve(-2,TEXT("Carquois"),TEXT("Quiver"));
				else if (!SheetSlots.Contains(14)) Reserve(14,TEXT("Main gauche"),TEXT("Off hand"));
			}
			SheetRows.Init(INDEX_NONE, CharacterSheet.Gear.Num());
		}
		TArray<FBSUIBagSlot> Rows;
		for (int32 I = 0; I < Items.Num(); ++I)
		{
			const FJsonObject& Row = *Items[I]->AsObject();
			FName IconId = Art.FindRef(Row.GetStringField(TEXT("name")));
			if (IconId.IsNone()) IconId = TEXT("west_unknown");
			int32 Count = 0;
			if (!Row.TryGetNumberField(TEXT("quantity"), Count) || Count < 1) return false;
			// Inventory v5, ItemType.material. Art and translated labels are not action IDs.
			if (Row.GetIntegerField(TEXT("kind")) == 3 && !Mode.BagWorn[I]) Materials.Add(I);
			Rows.Add(FBSUIBagSlot{IconId, Count});
			if (Mode.BagWorn[I])
			{
				if (Count != 1) return false;
				View.Worn.Add(IconId);
				Worn.Add(I);
				if (!SheetRows.IsEmpty())
				{
					int32 Slot = INDEX_NONE;
					Row.TryGetNumberField(TEXT("slot"), Slot);
					const int32 Index = SheetSlots.IndexOfByKey(Slot);
					const FBSUIItem* Item = Catalog.FindItem(IconId);
					if (Index == INDEX_NONE || SheetRows[Index] != INDEX_NONE || !Item)
					{
						SheetRows.Reset(); // Never partially display an unsupported loadout.
						continue;
					}
					SheetRows[Index] = I;
					auto& Piece = CharacterSheet.Gear[Index];
					Piece.ItemId = IconId;
					Piece.Name = Item->Name.IsEmpty() ? Row.GetStringField(TEXT("name")) : Item->Name;
					Piece.Icon = Item->Icon;
				}
			}
			else if (++View.Used > Loose.Num()) return false;
		}

		// Restore surviving ids first, then fill holes with new stacks. Never merge stacks.
		TMap<FString, int32> Next;
		for (int32 I = 0; I < Items.Num(); ++I)
		{
			if (Mode.BagWorn[I]) continue;
			const FString& Id = Mode.BagIds[I];
			const int32* Saved = Mode.BagLayout.Find(Id);
			if (Saved && BSWestInput::Place(Loose.GetData(), Loose.Num(), I, *Saved, false) != INDEX_NONE)
				Next.Add(Id, *Saved);
		}
		for (int32 I = 0; I < Items.Num(); ++I)
		{
			if (Mode.BagWorn[I]) continue;
			const FString& Id = Mode.BagIds[I];
			if (!Next.Contains(Id))
			{
				const int32 Cell = BSWestInput::Place(Loose.GetData(), Loose.Num(), I, INDEX_NONE, true);
				if (Cell == INDEX_NONE) return false;
				Next.Add(Id, Cell);
			}
			View.Slots[Next[Id]] = Rows[I];
		}
		Mode.BagLayout = MoveTemp(Next);
		if (Mode.bResumeProbe || Mode.bBagInputProbe)
			UE_LOG(LogTemp, Display, TEXT("SkyClient Slate bag loose=%d worn=%d silver=%s"), View.Used, Worn.Num(), *View.Silver);
		Invalidate(EInvalidateWidgetReason::Paint);
		return true;
	}

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }

	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override
	{
		if (Position.bDragging && HasMouseCapture())
		{
			Position.Move(FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition())), FVector2f(G.GetLocalSize()), Group().Size, ScaleFor(G));
			Invalidate(EInvalidateWidgetReason::Paint);
			return FReply::Handled();
		}
		const FVector2f P = LocalPoint(G, E);
		Focus = Hit(P);
		SheetPointer = SheetPoint(G, E);
		VendorPointer = VendorPoint(G, E);
		Pointer = P;
		Invalidate(EInvalidateWidgetReason::Paint);
		return Inside(P) || InSheet(SheetPointer) || InVendor(VendorPointer) || !Dragged.IsEmpty() ? FReply::Handled() : FReply::Unhandled();
	}

	virtual void OnMouseLeave(const FPointerEvent& E) override
	{
		SLeafWidget::OnMouseLeave(E);
		SheetPointer = VendorPointer = FVector2f(-1.f, -1.f);
		Focus = INDEX_NONE;
		Pointer = FVector2f(-1.f, -1.f);
	}

	virtual FReply OnMouseButtonDoubleClick(const FGeometry& G, const FPointerEvent& E) override
	{
		if (E.GetEffectingButton() != EKeys::LeftMouseButton) return OnMouseButtonDown(G, E);
		auto* Mode = Owner.Get();
		const FVector2f P = LocalPoint(G, E);
		const bool OnBag = Inside(P) && !InSheet(SheetPoint(G, E)) && !InVendor(VendorPoint(G, E));
		const int32 Row = OnBag ? Hit(P) : INDEX_NONE;
		if (Selection.Take(Row, Mode && !Materials.Contains(Row) && Mode->BagCanAct() && Dragged.IsEmpty() &&
			Mode->BagCursor == Row && Mode->BagIds.IsValidIndex(Row)))
			Mode->ActOnItem(Row, false);
		return OnBag ? FReply::Handled() : FReply::Unhandled();
	}

	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override
	{
		Selection.Clear();
		const FVector2f P = LocalPoint(G, E);
		ABSOdycerMode* Mode = Owner.Get();
		if (!Mode || Mode->bResumeProbe) return FReply::Unhandled();
		const FVector2f At = SheetPoint(G, E);
		if (InSheet(At))
		{
			const int32 Index = GearAt(At);
			if (E.GetEffectingButton() == EKeys::LeftMouseButton &&
				BSUIWindowCloseButton(SheetBounds()).IsInside(At)) Mode->ToggleSheet();
			else if (TabClick(At, E.GetEffectingButton())) return FReply::Handled();
			else if (bSheetPainted && SheetRows.IsValidIndex(Index) && SheetRows[Index] != INDEX_NONE && Dragged.IsEmpty() && Mode->BagCanAct())
			{
				const int32 Row = SheetRows[Index];
				const bool Remove = E.GetEffectingButton() == EKeys::RightMouseButton && Mode->BagWorn[Row];
				if (E.GetEffectingButton() == EKeys::LeftMouseButton || (Remove && Mode->ActOnItem(Row, false)))
				{
					Focus = INDEX_NONE;
					SelectRow(*Mode, Row);
				}
			}
			return FReply::Handled();
		}
		const FVector2f MarketPoint = VendorPoint(G, E);
		if (InVendor(MarketPoint)) return VendorClick(*Mode, MarketPoint, E.GetEffectingButton());
		if (!Inside(P)) return FReply::Unhandled();
		const bool Left = E.GetEffectingButton() == EKeys::LeftMouseButton;
		if (Left && SBSBagWindow::CloseRect(Group()).IsInside(P))
		{
			Mode->ToggleBag();
			return FReply::Handled();
		}
		if (Left && !ShowSheet() && !Mode->HasVendorPanel() &&
			Position.Begin(FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition())), P, Group().Size, Layout(G).GetTranslation()))
			return FReply::Handled().CaptureMouse(SharedThis(this));
		const int32 Row = Hit(P);
		if (!Mode->BagCanAct() || !Mode->BagIds.IsValidIndex(Row) || !Dragged.IsEmpty()) return FReply::Handled();
		Focus = Row;
		SelectRow(*Mode, Row);
		if (Left) Selection.Select(Row);
		if (E.GetEffectingButton() == EKeys::RightMouseButton && !Materials.Contains(Row)) Mode->ActOnItem(Row, false);
		if (Left && !Mode->BagWorn[Row])
		{
			Dragged = Mode->BagIds[Row];
			Pointer = P;
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
		return FReply::Handled();
	}

	virtual FReply OnMouseButtonUp(const FGeometry& G, const FPointerEvent& E) override
	{
		if (E.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
		const FString Id = Dragged;
		Dragged.Reset();
		ABSOdycerMode* Mode = Owner.Get();
		if (Position.bDragging)
		{
			Position.bDragging = false;
			if (Mode) Position.Save(&Mode->BagLayout);
			return FReply::Handled().ReleaseMouseCapture();
		}
		if (!Id.IsEmpty() && Mode && Mode->BagCanAct())
		{
			const int32 From = Loose.IndexOfByKey(Mode->BagIds.IndexOfByKey(Id));
			const int32 To = CellAt(LocalPoint(G, E));
			if (To != From) Selection.Clear();
			if (Loose.IsValidIndex(From) && Loose[From] != INDEX_NONE && Loose.IsValidIndex(To) && To != From)
			{
				Loose.Swap(From, To);
				View.Slots.Swap(From, To);
				Mode->BagLayout.Add(Id, To);
				if (Loose[From] != INDEX_NONE) Mode->BagLayout.Add(Mode->BagIds[Loose[From]], From);
				Focus = Loose[To];
				Position.Save(&Mode->BagLayout);
			}
		}
		return !Id.IsEmpty() || HasMouseCapture() ? FReply::Handled().ReleaseMouseCapture() : FReply::Unhandled();
	}

	virtual void OnMouseCaptureLost(const FCaptureLostEvent& E) override
	{
		Position.bDragging = false;
		if (!Dragged.IsEmpty()) Selection.Clear();
		Dragged.Reset();
		SLeafWidget::OnMouseCaptureLost(E);
	}

	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle&, bool) const override
	{
		const ABSOdycerMode* Mode = Owner.Get();
		if (!Mode || ScaleFor(G) <= 0.f) return Layer;
		const FGeometry Local = G.MakeChild(Group().Size, Layout(G));
		FBSUIPaint Paint(Kit, Local, Elements, Layer + 1);
		if (Loose.Num() > BSWestInput::PageSize)
		{
			FBSBagReview Visible = View;
			Visible.Slots.Reset();
			Visible.Slots.Append(View.Slots.GetData() + FirstCell(), BSWestInput::PageSize);
			SBSBagWindow::PaintContents(Paint, Group(), Catalog, &Visible, nullptr, nullptr, Pointer, INDEX_NONE);
			const FString Counter = FString::Printf(TEXT("%d / %d"), 1 + FirstCell() / BSWestInput::PageSize, Loose.Num() / BSWestInput::PageSize);
			Paint.Text(Counter, Kit.Type(TEXT("small")), FBox2f(FVector2f(Group().Size.X - 129.f, 8.f),
				FVector2f(Group().Size.X - 50.f, 41.f)), Kit.Color(TEXT("thread.300")));
		}
		else SBSBagWindow::PaintContents(Paint, Group(), Catalog, &View, nullptr, nullptr, Pointer, INDEX_NONE);
		const FVector2f Corner = Group().Size - FVector2f(8.f, 8.f);
		Paint.Line(Corner - FVector2f(10.f,0.f), Corner - FVector2f(0.f,10.f), Paint.Hairline(), Kit.Color(TEXT("thread.300")));
		int32 VendorLayer = Layer;
		if (ShowSheet())
		{
			const FGeometry Frame = SheetGeometry(G);
			FBSUIPaint Canvas(Kit, Frame, Elements, Paint.GetLayer() + 1);
			FBSUICharacterSheet Live = CharacterSheet;
			FBSUIUnitState Player;
			Player.Level = Mode->HeroLevel;
			Player.Health = Mode->PlayerHP;
			Player.MaxHealth = Mode->PlayerMaxHP;
			if (Player.MaxHealth > 0)
				Live.Numbers.Emplace(BSLOC("Health"), FString::Printf(TEXT("%u / %u"), Mode->PlayerHP, Mode->PlayerMaxHP));
			if (Mode->HeroLevelCap)
			{
				Live.Line = BSFMT("Level {Level}", { TEXT("Level"), Player.Level });
				const bool Cap = Mode->HeroLevel == Mode->HeroLevelCap;
				Live.ExperienceShare = Cap ? 1.f : float(Mode->HeroXP) / FMath::Max(1u, Mode->HeroNextXP);
				Live.Numbers.Emplace(BSLOC("Experience"), Cap ? FString(BSLOC("The last level")) :
					FString::Printf(TEXT("%u / %u"), Mode->HeroXP, Mode->HeroNextXP));
			}
			if (Page == EPage::Feats) PaintFeats(Canvas, *Mode);
			else if (Page == EPage::Reputation) PaintReputations(Canvas, *Mode);
			else if (Page != EPage::Hero) PaintCollection(Canvas, *Mode);
			else if (bWide) PaintWide(Canvas, Live, Player);
			else SBSCharacterWindow::PaintSheet(Canvas, SheetGroup(), SheetPointer, Live, Player, Catalog, View.Silver, nullptr, INDEX_NONE);
			bSheetPainted = true;
			if (bWide)
			{
				auto DrawTab = [&](EPage Tab, const FString& Label)
				{
					const FBox2f Bounds = TabBox(Tab);
					if (CompactHero())
						Canvas.Button(Bounds, Label, Bounds.IsInside(SheetPointer), false, true, Page == Tab, true);
					else BSUIPaintButton(Canvas, Bounds, Label, SheetPointer, true, Page == Tab);
				};
				DrawTab(EPage::Hero, BSLOC("Character"));
				DrawTab(EPage::Reputation, BSLOCX("Reputations", "standing"));
				if (bExtraTabs)
				{
					DrawTab(EPage::Wallet, BSLOCX("Currencies", "wallet"));
					DrawTab(EPage::Titles, BSLOCX("Titles", "wallet"));
				}
			}
			VendorLayer = !DrawHero() ? Canvas.GetLayer() : Preview.Draw(Frame, Elements, Canvas.GetLayer(), bWide);
			// A small pin from the original icon atlas. It has no mesh in WornLooks.
			const auto* Badge = Live.Gear.FindByPredicate([](const FBSUIGearRow& Row) { return Row.ItemId == TEXT("it_reeves_badge"); });
			if (Badge && VendorLayer > Canvas.GetLayer())
			{
				FBSUIPaint Pin(Kit, Frame, Elements, VendorLayer + 1);
				const FVector2f Centre = bWide ? FVector2f(225.f,225.f) : FVector2f(SheetGroup().Size.X * .5f - 2.f, 268.f);
				Pin.Piece(Badge->Icon, FBox2f(Centre - FVector2f(5.f), Centre + FVector2f(5.f)));
				VendorLayer = Pin.GetLayer();
			}
		}
		if (Mode->HasVendorPanel())
		{
			const int32 Top = PaintVendor(*Mode, G, Elements, Paint.GetLayer() + 1);
			if (Mode->bResumeProbe) return Top;
			// Both panels are siblings. Continue the bag highlight and tooltip
			// on the bag layers, returning the highest layer of either panel.
			VendorLayer = Top;
		}
		if (Mode->bResumeProbe) return Paint.GetLayer();
		const int32 Selected = Mode->BagCursor;
		if (Mode->BagIds.IsValidIndex(Selected))
		{
			const FBox2f Cell = Rect(Selected);
			Paint.Piece(TEXT("slot_line_hover"), Cell);
			if (!Dragged.IsEmpty() && Dragged == Mode->BagIds[Selected] && Inside(Pointer) && !Cell.IsInside(Pointer))
			{
				const int32 Index = Loose.IndexOfByKey(Selected);
				const FBSUIItem* Item = View.Slots.IsValidIndex(Index) ? Catalog.FindItem(View.Slots[Index].ItemId) : nullptr;
				if (Item) Paint.Item(Item->Icon, FBox2f(Pointer - FVector2f(18.f, 18.f), Pointer + FVector2f(18.f, 18.f)), Item->QualityToken, false);
			}
		}
		const bool VisibleFocus = Focus != INDEX_NONE && (Worn.Contains(Focus) ||
			Loose.IndexOfByKey(Focus) / BSWestInput::PageSize == FirstCell() / BSWestInput::PageSize);
		const int32 Row = VisibleFocus && Dragged.IsEmpty() ? Focus : Selected;
		if (Page == EPage::Hero && Mode->BagRows.IsValidIndex(Row))
		{
			const float Y = FMath::Clamp(Rect(Row).Min.Y, 0.f, Group().Size.Y - 86.f);
			// The wide equipment panel occupies the usual space to the left of the bag.
			const FVector2f Origin = bWide && ShowSheet() ? FVector2f(0.f, -98.f) :
				FVector2f(Layout(G).GetTranslation().X < 275.f * Layout(G).GetScale() ? Group().Size.X + 12.f : -275.f, Y);
			const FBox2f Box(Origin, Origin + FVector2f(263.f, 86.f));
			Paint.WindowPanel(Box);
			Paint.Text(Mode->BagRows[Row], Kit.Type(TEXT("small.bold")), FBox2f(Box.Min + FVector2f(12.f, 7.f), Box.Max - FVector2f(12.f, 44.f)), Kit.Color(TEXT("ivory")));
			const FString Action = Materials.Contains(Row)
				? (FBSText::GetLanguage() == TEXT("fr") ? TEXT("Composant d’artisanat") : TEXT("Crafting material"))
				: Mode->BagConsumable[Row] ? BSLOCX("Use", "west") :
				Mode->BagWorn[Row] ? BSLOCX("Unequip", "west") : BSLOCX("Equip", "west");
			const FString& Line = ShowFeedback(*Mode, Row) ? Mode->GearResult : Action;
			Paint.Text(Line, Kit.Type(TEXT("small")), FBox2f(Box.Min + FVector2f(12.f, 40.f), Box.Max - FVector2f(12.f, 8.f)), Kit.Color(TEXT("thread.300")));
		}
		return FMath::Max(VendorLayer, Paint.GetLayer());
	}

	bool CanDisplayMarket(const ABSOdycerMode& Mode) const
	{
		if (!Mode.bVendorWindow || !Mode.bShopOpen || Mode.OfferIds.Num() != 3 ||
			Mode.OfferNames.Num() != 3 || Mode.OfferPrices.Num() != 3 || VendorGroup().Size.Y <= 0.f) return false;
		for (int32 I = 0; I < 3; ++I)
		{
			if (Art.FindRef(Mode.OfferNames[I]).IsNone() || Mode.OfferNames.IndexOfByKey(Mode.OfferNames[I]) != I) return false;
		}
		return true;
	}

private:
	friend class ABSOdycerMode;
	// ReceiveBag follows the selected instance ID when equipment changes rows.
	static void SelectRow(ABSOdycerMode& Mode, int32 Row)
	{
		Mode.BagCursor = Row;
		Mode.BagPage = Row / Mode.BagPageSize;
		Mode.GearResult.Reset();
	}
	static bool ShowFeedback(const ABSOdycerMode& Mode, int32 Row)
	{
		return Row == Mode.BagCursor && !Mode.GearResult.IsEmpty();
	}
	bool bExtraTabs = !FParse::Param(FCommandLine::Get(), TEXT("BSOdycerTwoTabs"));
	int32 TitleOffset = 0;
	static FBox2f TitleRow(int32 Index)
	{
		const float Y = 251.f + 53.f * Index;
		return FBox2f(FVector2f(482,Y), FVector2f(760,Y+46));
	}
	static FBox2f TitlePage(bool Next)
	{
		const float X = Next ? 698.f : 484.f;
		return FBox2f(FVector2f(X,468),FVector2f(X+60,506));
	}
	static FBox2f ClearTitle() { return FBox2f(FVector2f(493,520),FVector2f(750,567)); }
	bool bWide = false;
	bool bDetailsOpen = false;
	int32 DetailsProbeStep = 0;
	void UseWideLayout()
	{
		bWide = true;
		CharacterGroup.Size = FVector2f(800.f, 620.f);
		Preview.bPresentWeapons = true;
	}
	mutable bool bSheetPainted = false;
	FString ClassLabel;
	FBSUICharacterSheet CharacterSheet;
	TArray<int32> SheetSlots, SheetRows;
	FVector2f SheetPointer = FVector2f(-1.f, -1.f);
	FBSCharacterPreview Preview;
	FBSUIGroup CharacterGroup;
	const FBSUIGroup& SheetGroup() const { return CharacterGroup; }
	bool ShowSheet() const
	{
		return Owner.IsValid() && Owner->bSheetOpen && !Owner->bShopOpen && !SheetRows.IsEmpty() &&
			SheetGroup().Size.X > 0 && SheetGroup().Size.Y > 0;
	}
	enum class EPage : uint8 { Hero, Reputation, Wallet, Titles, Feats };
	EPage Page = EPage::Hero;
	bool bExpanded = true;
	bool bGems = false;
	double NextStandingRead = 0.;

	bool DrawHero() const { return Page == EPage::Hero || Page == EPage::Titles; }

	bool CompactHero() const { return bWide && Page == EPage::Hero; }
	bool DetailsVisible() const { return CompactHero() && bDetailsOpen; }
	FBox2f SheetBounds() const
	{
		return FBox2f(FVector2f::ZeroVector, CompactHero() ? FVector2f(460,620) : SheetGroup().Size);
	}
	static FBox2f DetailsButton() { return FBox2f(FVector2f(300,68),FVector2f(433,111)); }
	static FBox2f DetailsFrame() { return FBox2f(FVector2f(468,0),FVector2f(800,620)); }

	FBox2f TabBox(EPage Tab) const
	{
		if (CompactHero())
		{
			constexpr float Start[] = { 10.f, 132.f, 258.f, 373.f, 454.f };
			const int32 Index = static_cast<int32>(Tab);
			return FBox2f(FVector2f(Start[Index],615), FVector2f(Start[Index+1]-3.f,657));
		}
		const float X = 26.f + 192.f * static_cast<int32>(Tab);
		return FBox2f(FVector2f(X, 615), FVector2f(X + 187.f, 657));
	}

	bool HasTab(EPage Tab) const { return bExtraTabs || Tab == EPage::Hero || Tab == EPage::Reputation; }

	static FBox2f FactionHeader() { return FBox2f(FVector2f(32, 158), FVector2f(445, 204)); }
	static FBox2f CurrencyRow(bool Gems)
	{
		const float Y = Gems ? 339.f : 190.f;
		return FBox2f(FVector2f(40,Y), FVector2f(446,Y+104));
	}
	static FBox2f RefreshButton() { return FBox2f(FVector2f(524,496), FVector2f(730,542)); }

	bool TabClick(FVector2f At, FKey Key)
	{
		if (!bWide) return false;
		if (CompactHero() && (DetailsButton().IsInside(At) ||
			(DetailsVisible() && BSUIWindowCloseButton(DetailsFrame()).IsInside(At))))
		{
			if (Key == EKeys::LeftMouseButton)
			{
				bDetailsOpen = !bDetailsOpen;
				Invalidate(EInvalidateWidgetReason::Paint);
			}
			return true;
		}
		for (EPage Tab : {EPage::Hero, EPage::Reputation, EPage::Wallet, EPage::Titles})
		{
			if (!HasTab(Tab) || !TabBox(Tab).IsInside(At)) continue;
			if (Key == EKeys::LeftMouseButton)
			{
				Owner->bFeatsOpen = false;
				Page = Tab;
				if (Page == EPage::Titles)
				{
					TitleOffset = 0;
					Owner->RequestTitles(TEXT("list"));
				}
				if (Page == EPage::Wallet && Owner->BagCanAct()) Owner->bBagRefresh = true;
				NextStandingRead = 0.;
				bSheetPainted = false;
				Invalidate(EInvalidateWidgetReason::Paint);
			}
			return true;
		}
		if (Page == EPage::Feats)
		{
			if (Key == EKeys::LeftMouseButton)
			{
				for (int32 I = 0; I < 5; ++I)
					if (FeatRow(I).IsInside(At)) Owner->FeatIndex = I;
				if (RefreshButton().IsInside(At)) Owner->RequestFeats();
			}
			return true;
		}
		if (Page == EPage::Hero) return false;
		if (Key == EKeys::LeftMouseButton)
		{
			if (Page == EPage::Titles && Owner->bTitlesReady && !Owner->bTitlesPending)
			{
				if (TitlePage(false).IsInside(At) && TitleOffset >= 4) TitleOffset -= 4;
				if (TitlePage(true).IsInside(At) && TitleOffset+4 < Owner->TitleIds.Num()) TitleOffset += 4;
				if (ClearTitle().IsInside(At) && Owner->ActiveTitle) Owner->RequestTitles(TEXT("clear"));
				for (int32 I = 0; I < 4; ++I)
				{
					if (!TitleRow(I).IsInside(At) || !Owner->TitleIds.IsValidIndex(I+TitleOffset)) continue;
					const int32 Id = Owner->TitleIds[I+TitleOffset];
					if (Id != Owner->ActiveTitle) Owner->RequestTitles(TEXT("equip"), Id);
				}
			}
			if (Page == EPage::Reputation && FactionHeader().IsInside(At)) bExpanded = !bExpanded;
			if (Page == EPage::Wallet)
			{
				if (CurrencyRow(true).IsInside(At)) bGems = true;
				if (CurrencyRow(false).IsInside(At)) bGems = false;
				if (RefreshButton().IsInside(At) && Owner->BagCanAct()) Owner->bBagRefresh = true;
			}
			Invalidate(EInvalidateWidgetReason::Paint);
		}
		return true;
	}

	static FBox2f FeatRow(int32 I)
	{
		const float Y = 130.f + 91.f*I;
		return FBox2f(FVector2f(37,Y),FVector2f(431,Y+83.f));
	}

	void PaintFeats(FBSUIPaint& Paint, const ABSOdycerMode& Mode) const
	{
		auto& Style = Paint.Style;
		const FLinearColor Gold = Style.Color(TEXT("thread.400"));
		const FLinearColor Ivory = Style.Color(TEXT("ivory"));
		const FLinearColor Dim = Style.Color(TEXT("ivory.dim"));
		auto Box = [](float X,float Y,float W,float H) { return FBox2f(FVector2f(X,Y),FVector2f(X+W,Y+H)); };
		const FString Labels[] = {BSLOCX("Quests", "feats"), BSLOCX("Level", "feats"), BSLOCX("Reputations", "standing"), BSLOCX("Dungeons", "feats"), BSLOCX("Feats", "feats")};
		const FString Goals[] = {BSLOCX("Finish the welcome quest.", "feats"), BSLOCX("Reach the target level.", "feats"), BSLOCX("Gain standing with a faction.", "feats"), BSLOCX("Defeat the dungeon boss.", "feats"), BSLOCX("Trade with another player.", "feats")};
		BSUIPaintWindowFrame(Paint, FBox2f(FVector2f::ZeroVector,SheetGroup().Size), BSLOCX("Achievements and feats", "feats"), SheetPointer);
		Paint.Fill(Box(23,70,420,522),Style.Color(TEXT("cloak.900"),.74f));
		Paint.Fill(Box(454,70,323,522),Style.Color(TEXT("cloak.900"),.62f));
		BSUIPaintButton(Paint,RefreshButton(),BSLOCX("Refresh", "wallet"),SheetPointer,!Mode.bFeatsPending,false);
		if (Mode.Feats.Num() != 5)
		{
			Paint.Text(Mode.bFeatsPending ? TEXT("…") : BSLOCX("Unavailable", "wallet"),Style.Type(TEXT("body")),Box(38,260,382,32),Dim,EBSUIAlign::Centre);
			return;
		}
		int32 Count = 0;
		for (int32 I=0; I<5; ++I)
		{
			const auto& F = Mode.Feats[I];
			const FBox2f R = FeatRow(I);
			const float Y = R.Min.Y;
			if (F.Earned) ++Count;
			if (I == Mode.FeatIndex || R.IsInside(SheetPointer))
				Paint.Fill(R.ExpandBy(-5.f), Style.Color(TEXT("thread.400"), I == Mode.FeatIndex ? .18f : .07f));
			Paint.Piece(I == Mode.FeatIndex ? TEXT("slot_line_hover") : TEXT("slot_line"),R);
			Paint.Text(Labels[I],Style.Type(TEXT("body.bold")),Box(59,Y+10,230,31),Gold);
			Paint.Text(FString::Printf(TEXT("%d / %d"),F.Progress,F.Goal),Style.Type(TEXT("body")),Box(285,Y+10,120,31),Ivory,EBSUIAlign::Centre);
			Paint.Fill(Box(59,Y+51,348,8),Style.Color(TEXT("cloak.900")));
			const float Width = 348.f * (float(F.Progress)/F.Goal);
			if (Width > 0) Paint.Fill(Box(59,Y+51,Width,8),F.Earned ? Gold : FLinearColor(.12f,.46f,.72f));
		}
		Paint.Text(BSLOCX("Completed", "feats"),Style.Type(TEXT("label")),Box(54,85,228,27),Gold);
		Paint.Text(FString::Printf(TEXT("%d / 5"),Count),Style.Type(TEXT("heading")),Box(300,82,103,34),Ivory,EBSUIAlign::Centre);
		const int32 N = Mode.FeatIndex;
		const auto& Selected = Mode.Feats[N];
		Paint.Piece(TEXT("pip_quest_gem"),Box(580,110,68,68));
		Paint.Text(Labels[N],Style.Type(TEXT("heading")),Box(467,196,295,36),Gold,EBSUIAlign::Centre);
		Paint.Text(Goals[N],Style.Type(TEXT("small")),Box(467,244,295,32),Ivory,EBSUIAlign::Centre);
		Paint.Fill(Box(486,297,257,1),Style.Color(TEXT("thread.400"),.52f));
		Paint.Text(BSLOCX("Title reward", "feats"),Style.Type(TEXT("label")),Box(467,333,295,26),Dim,EBSUIAlign::Centre);
		Paint.Text(Selected.Reward,Style.Type(TEXT("body.bold")),Box(467,368,295,33),Gold,EBSUIAlign::Centre);
		Paint.Text(Selected.Earned ? BSLOCX("Earned", "feats") : BSLOCX("In progress", "feats"),Style.Type(TEXT("small")),Box(467,415,295,26),Ivory,EBSUIAlign::Centre);
	}

	void PaintCollection(FBSUIPaint& Paint, const ABSOdycerMode& Mode) const
	{
		auto& Style = Paint.Style;
		const FLinearColor Gold = Style.Color(TEXT("thread.400"));
		const FLinearColor Light = Style.Color(TEXT("ivory"));
		const FLinearColor Dim = Style.Color(TEXT("ivory.dim"));
		auto Box = [](float X, float Y, float W, float H)
		{
			return FBox2f(FVector2f(X,Y), FVector2f(X+W,Y+H));
		};
		const bool Titles = Page == EPage::Titles;
		const FString Title = Titles ? BSLOCX("Titles", "wallet") : BSLOCX("Currencies", "wallet");
		BSUIPaintWindowFrame(Paint, FBox2f(FVector2f::ZeroVector, SheetGroup().Size), Title, SheetPointer);
		Paint.Fill(Box(23,70,432,523), Style.Color(TEXT("cloak.900"), .73f));
		Paint.Fill(Box(467,70,310,523), Style.Color(TEXT("cloak.900"), .62f));
		const FString Unknown = BSLOCX("Unavailable", "wallet");
		if (Titles)
		{
			Paint.Text(CharacterSheet.Name, Style.Type(TEXT("heading")), Box(32,82,395,32), Light, EBSUIAlign::Centre);
			Paint.Text(ClassLabel, Style.Type(TEXT("body.bold")), Box(36,515,390,32), Gold, EBSUIAlign::Centre);
			Paint.Text(BSLOCX("Active title", "wallet"), Style.Type(TEXT("label")), Box(490,104,264,26), Gold);
			const int32 Active = Mode.TitleIds.IndexOfByKey(Mode.ActiveTitle);
			const bool Ready = Mode.bTitlesReady && !Mode.bTitlesPending;
			const FString Current = Mode.bTitlesPending ? TEXT("…") : !Ready ? Unknown :
				Active == INDEX_NONE ? BSLOCX("No title", "titles") : Mode.TitleNames[Active];
			Paint.Text(Current, Style.Type(TEXT("body.bold")), Box(490,142,264,36), Light);
			if (Ready && Active != INDEX_NONE)
				Paint.Text(Current, Style.Type(TEXT("body.bold")), Box(32,115,395,32), Gold, EBSUIAlign::Centre);
			Paint.Fill(Box(490,189,264,1), Style.Color(TEXT("thread.400"), .4f));
			Paint.Text(BSLOCX("Title collection", "wallet"), Style.Type(TEXT("label")), Box(490,210,264,26), Gold);
			if (Mode.bTitlesPending) return;
			if (!Ready || Mode.TitleIds.IsEmpty())
			{
				Paint.Text(Ready ? BSLOCX("No titles earned yet.", "titles") : BSLOCX("Titles are unavailable on this server.", "wallet"), Style.Type(TEXT("small")), Box(490,296,270,32), Dim);
				return;
			}
			for (int32 I = 0; I < 4 && Mode.TitleIds.IsValidIndex(TitleOffset+I); ++I)
				BSUIPaintButton(Paint, TitleRow(I), Mode.TitleNames[TitleOffset+I], SheetPointer, true, Active == TitleOffset+I);
			if (Mode.TitleIds.Num() > 4)
			{
				BSUIPaintButton(Paint, TitlePage(false), TEXT("<"), SheetPointer, TitleOffset > 0, false);
				BSUIPaintButton(Paint, TitlePage(true), TEXT(">"), SheetPointer, TitleOffset+4 < Mode.TitleIds.Num(), false);
				Paint.Text(FString::Printf(TEXT("%d / %d"), TitleOffset/4+1, (Mode.TitleIds.Num()+3)/4), Style.Type(TEXT("body")), Box(551,469,140,34), Light, EBSUIAlign::Centre);
			}
			BSUIPaintButton(Paint, ClearTitle(), BSLOCX("Remove title", "titles"), SheetPointer, Active != INDEX_NONE, false);
			if (Mode.bTitleDenied) Paint.Text(Unknown, Style.Type(TEXT("small")), Box(490,568,260,22), Dim);
			return;
		}
		Paint.Text(CharacterSheet.Name, Style.Type(TEXT("heading")), Box(48,94,384,32), Light);
		Paint.Text(ClassLabel, Style.Type(TEXT("body")), Box(48,129,384,24), Dim);
		const FString Silver = FBSText::Tr(BSLOC("Silver"));
		const FString Gems = BSLOCX("Gems", "wallet");
		const FString Character = BSLOCX("Character balance", "wallet");
		const FString Shop = BSLOCX("Premium shop", "wallet");
		const FString Balance = Mode.BagGems.IsEmpty() ? Unknown : Mode.BagGems;
		for (bool Gem : {false,true})
		{
			const auto Row = CurrencyRow(Gem);
			const float Y = Row.Min.Y;
			Paint.WindowPanel(Row);
			if (Gem == bGems || Row.IsInside(SheetPointer))
				Paint.Fill(Row.ExpandBy(-6.f), Style.Color(TEXT("thread.400"), Gem == bGems ? .18f : .08f));
			Paint.Piece(Gem ? TEXT("pip_quest_gem") : TEXT("coin_silver"), Box(63,Y+32,40,40));
			Paint.Text(Gem ? Gems : Silver, Style.Type(TEXT("body.bold")), Box(121,Y+17,285,26), Gold);
			Paint.Text(Gem ? Balance : View.Silver, Style.Type(TEXT("heading")), Box(121,Y+48,298,32), Light);
		}
		Paint.Text(BSLOCX("Select a currency for details.", "wallet"), Style.Type(TEXT("small")), Box(44,498,396,28), Dim, EBSUIAlign::Centre);
		Paint.Piece(bGems ? TEXT("pip_quest_gem") : TEXT("coin_silver"), Box(587,124,70,70));
		Paint.Text(bGems ? Gems : Silver, Style.Type(TEXT("heading")), Box(483,219,279,32), Gold, EBSUIAlign::Centre);
		Paint.Text(bGems ? Shop : Character, Style.Type(TEXT("body")), Box(483,257,279,28), Dim, EBSUIAlign::Centre);
		Paint.Fill(Box(490,321,264,1), Style.Color(TEXT("thread.400"), .4f));
		Paint.Text(BSLOCX("Last reported balance", "wallet"), Style.Type(TEXT("label")), Box(483,359,279,26), Gold, EBSUIAlign::Centre);
		Paint.Text(bGems ? Balance : View.Silver, Style.Type(TEXT("heading")), Box(478,403,289,32), Light, EBSUIAlign::Centre);
		BSUIPaintButton(Paint, RefreshButton(), BSLOCX("Refresh", "wallet"), SheetPointer, Mode.BagCanAct(), true);
	}

	void PaintReputations(FBSUIPaint& Paint, const ABSOdycerMode& Mode) const
	{
		using namespace BSStanding;
		auto& Style = Paint.Style;
		const FLinearColor Gold = Style.Color(TEXT("thread.400"));
		const FLinearColor Light = Style.Color(TEXT("ivory"));
		const FLinearColor Dim = Style.Color(TEXT("ivory.dim"));
		auto Box = [](float X, float Y, float W, float H)
		{
			return FBox2f(FVector2f(X,Y), FVector2f(X+W,Y+H));
		};
		BSUIPaintWindowFrame(Paint, FBox2f(FVector2f::ZeroVector, SheetGroup().Size),
			BSLOCX("Reputations", "standing"), SheetPointer);
		Paint.Fill(Box(23, 70, 432, 523), Style.Color(TEXT("cloak.900"), .73f));
		Paint.Fill(Box(467, 70, 310, 523), Style.Color(TEXT("cloak.900"), .62f));
		Paint.DiscPiece(BSUIShownPortrait(Style, CharacterSheet.Portrait), FVector2f(75, 112), 33.f);
		Paint.Piece(TEXT("ring_portrait_76"), Box(37, 74, 76, 76));
		Paint.Text(CharacterSheet.Name, Style.Type(TEXT("heading")), Box(124, 84, 312, 28), Light);
		Paint.Text(ClassLabel, Style.Type(TEXT("body")), Box(124, 115, 312, 22), Dim);
		Paint.WindowPanel(FactionHeader());
		Paint.Text(BSLOCX("Current faction", "standing"), Style.Type(TEXT("body.bold")), Box(48, 166, 325, 29),
			FactionHeader().IsInside(SheetPointer) ? Light : Gold);
		Paint.Text(bExpanded ? TEXT("−") : TEXT("+"), Style.Type(TEXT("heading")), Box(394, 165, 40, 30), Gold, EBSUIAlign::Centre);

		const bool Known = Mode.FactionResult.IsEmpty() && !Mode.FactionId.IsEmpty();
		const int32 Score = Mode.FactionStanding;
		const int32 Rank = Known ? RankAt(Score) : INDEX_NONE;
		Paint.Text(BSLOCX("Reputation ranks", "standing"), Style.Type(TEXT("heading")), Box(483, 90, 280, 32), Gold);
		for (int32 I = 7; I >= 0; --I)
		{
			const float Y = 151.f + (7 - I) * 53.f;
			const bool Current = Rank == I;
			Paint.Fill(Box(480,Y,284,44), Style.Color(Current ? TEXT("health") : TEXT("thread.400"), Current ? .32f : .07f));
			Paint.Text(RankName(I), Style.Type(TEXT("body.bold")), Box(492,Y+4,162,36), Current ? Light : Dim);
			const FString Limit = I ? FString::FromInt(Floors[I]) : TEXT("< -2100");
			Paint.Text(Limit, Style.Type(TEXT("body.bold")), Box(653,Y+4,98,36), Current ? Light : Gold, EBSUIAlign::Right);
		}
		if (!bExpanded) return;
		if (!Known)
		{
			Paint.Text(Mode.FactionResult.IsEmpty() ? BSLOCX("Loading…", "standing") :
				BSLOCX("Reputation unavailable", "standing"), Style.Type(TEXT("body")), Box(48, 234, 376, 30), Dim);
			return;
		}
		const FString Label = Mode.FactionId == TEXT("neutral") ? RankName(3) : FBSText::Raw(Mode.FactionId);
		const FString Membership = Mode.FactionName == TEXT("Member") ? BSLOCX("Member", "standing") :
			Mode.FactionName == TEXT("Neutral") ? RankName(3) : FBSText::Raw(Mode.FactionName);
		Paint.Text(BSLOCX("Faction", "standing"), Style.Type(TEXT("label")), Box(50,232,175,20), Gold);
		Paint.Text(Label, Style.Type(TEXT("heading")), Box(50,258,245,30), Light);
		if (Membership != Label) Paint.Text(Membership, Style.Type(TEXT("body")), Box(297,258,126,30), Dim, EBSUIAlign::Right);
		Paint.Fill(Box(49, 306, 376, 1), Style.Color(TEXT("thread.400"), .35f));
		Paint.Text(BSLOCX("Reputation", "standing"), Style.Type(TEXT("label")), Box(50,329,246,24), Gold);
		Paint.Text(RankName(Rank), Style.Type(TEXT("heading")), Box(50,359,209,32), Light);
		Paint.Text(FString::FromInt(Score), Style.Type(TEXT("body.bold")), Box(260,359,163,32), Light, EBSUIAlign::Right);
		// No artificial floor for hated or ceiling for exalted.
		if (Rank > 0 && Rank < 7)
		{
			const int32 Lo = Floors[Rank], Hi = Floors[Rank + 1];
			Paint.Bar(TEXT("bar_track_16"), TEXT("bar_fill_12_tint"), Box(50,405,374,18),
				float(Score - Lo) / float(Hi - Lo), Style.Color(TEXT("health")));
			Paint.Text(FString::FromInt(Lo), Style.Type(TEXT("small")), Box(50,428,140,21), Dim);
			Paint.Text(FString::FromInt(Hi), Style.Type(TEXT("small")), Box(264,428,160,21), Dim, EBSUIAlign::Right);
		}
		Paint.Text(Rank == 7 ? BSLOCX("Highest rank", "standing") : BSLOCX("Next rank", "standing"),
			Style.Type(TEXT("label")), Box(50,484,370,23), Gold);
		if (Rank < 7)
		{
			Paint.Text(RankName(Rank + 1), Style.Type(TEXT("body.bold")), Box(50,518,210,26), Light);
			Paint.Text(FString::FromInt(Floors[Rank + 1]), Style.Type(TEXT("body.bold")), Box(262,518,162,26), Light, EBSUIAlign::Right);
		}
	}

	FBox2f GearBox(int32 Index) const
	{
		if (!bWide) return SBSCharacterWindow::WornRect(SheetGroup(), Index, SheetRows.Num());
		if (bWide)
		{
			// One layout shared by rendering, hit testing and removal.
			constexpr int32 Left[] = {0, 1, 2, 3, 7, 8};
			constexpr int32 Right[] = {4, 5, 6, 9, 10, 12};
			const int32 Wire = SheetSlots[Index];
			for (int32 Row = 0; Row < 6; ++Row)
			{
				if (Wire != Left[Row] && Wire != Right[Row]) continue;
				const FVector2f Mid(Wire == Left[Row] ? 63.f : 392.f, 149.f + 77.f*Row);
				return FBox2f(Mid-FVector2f(25,25),Mid+FVector2f(25,25));
			}
			const FVector2f Mid(Wire == 11 ? 134.f : Wire == 13 ? 228.f : 322.f, 539.f);
			return FBox2f(Mid-FVector2f(29,29),Mid+FVector2f(29,29));
		}
		const bool Shield = SheetSlots.Contains(14);
		FVector2f Centre;
		switch (SheetSlots[Index])
		{
		case 3: Centre = FVector2f(67, 205); break;
		case 5: Centre = FVector2f(67, 355); break;
		case 8: Centre = FVector2f(389, 205); break;
		case 6: Centre = FVector2f(389, 355); break;
		case 1: Centre = FVector2f(Shield ? 115 : 156, 531); break;
		case 13: Centre = FVector2f(Shield ? 228 : 300, 531); break;
		case 14: Centre = FVector2f(341, 531); break;
		default: return FBox2f(ForceInit);
		}
		return FBox2f(Centre - FVector2f(31, 31), Centre + FVector2f(31, 31));
	}

	int32 GearAt(FVector2f At) const
	{
		if (!bWide) return SBSCharacterWindow::WornAt(SheetGroup(), At, SheetRows.Num());
		for (int32 I = 0; I < SheetRows.Num(); ++I)
			if (GearBox(I).IsInside(At)) return I;
		return INDEX_NONE;
	}

	void PaintWide(FBSUIPaint& Paint, const FBSUICharacterSheet& Sheet, const FBSUIUnitState& Player) const
	{
		FBSUIStyle& Style = Paint.Style;
		const FLinearColor Gold = Style.Color(TEXT("thread.400"));
		const FLinearColor Light = Style.Color(TEXT("ivory"));
		const FLinearColor Dim = Style.Color(TEXT("ivory.dim"));
		auto Box = [](float X, float Y, float W, float H)
		{
			return FBox2f(FVector2f(X,Y), FVector2f(X+W,Y+H));
		};
		BSUIPaintWindowFrame(Paint, SheetBounds(), Sheet.Name, SheetPointer);
		Paint.Fill(Box(22, 118, 416, 476), Style.Color(TEXT("cloak.900"), .65f));
		const bool Compact = CompactHero();
		const bool ShowDetails = !Compact || DetailsVisible();
		const float X = Compact ? 492.f : 478.f;
		const float Width = Compact ? 284.f : 287.f;
		Paint.Text(Sheet.Role, Style.Type(TEXT("heading")), Box(32,75,Compact ? 150 : 235,30), Light, EBSUIAlign::Left);
		Paint.Text(Sheet.Line, Style.Type(TEXT("body.bold")), Compact ? Box(183,75,104,30) : Box(266,75,160,30), Gold, EBSUIAlign::Right);
		if (Compact)
		{
			BSUIPaintButton(Paint, DetailsButton(), BSLOC("Details"), SheetPointer, true, bDetailsOpen);
			if (DetailsVisible())
			{
				BSUIPaintWindowFrame(Paint, DetailsFrame(), BSLOC("Details"), SheetPointer);
				Paint.Text(BSLOC("Silver"), Style.Type(TEXT("body.bold")), Box(X,75,160,30), Gold, EBSUIAlign::Left);
			}
		}
		else
		{
			Paint.Fill(Box(464,68,314,526), Style.Color(TEXT("cloak.900"), .62f));
			Paint.Fill(Box(452,73,1,522), Style.Color(TEXT("thread.400"), .55f));
			Paint.Text(BSLOC("Details"), Style.Type(TEXT("heading")), Box(X,75,196,30), Gold, EBSUIAlign::Left);
		}
		float Y = 119;
		if (ShowDetails)
		{
			Paint.Piece(TEXT("coin_silver"), Box(X+Width-21,81,21,21));
			Paint.Text(View.Silver, Style.Type(TEXT("body.bold")), Box(X+Width-100,75,73,30), Light, EBSUIAlign::Right);
			for (const auto& Value : Sheet.Numbers)
			{
				Paint.Text(Value.Key, Style.Type(TEXT("body")), Box(X,Y,141,22), Dim, EBSUIAlign::Left);
				Paint.Text(Value.Value, Style.Type(TEXT("body.bold")), Box(X+142,Y,Width-142,22), Light, EBSUIAlign::Right);
				const bool Health = Player.MaxHealth > 0 && &Value == Sheet.Numbers.GetData();
				const float Share = Health ? Player.Health / FMath::Max(Player.MaxHealth, 1.f) : Sheet.ExperienceShare;
				Paint.Bar(TEXT("bar_track_16"), TEXT("bar_fill_12_tint"), Box(X,Y+25,Width,16),
					FMath::Clamp(Share, 0.f, 1.f), Style.Color(Health ? TEXT("health") : TEXT("xp")));
				Y += 55;
			}
			Paint.Fill(Box(X,236,Width,1), Style.Color(TEXT("thread.400"), .42f));
			Paint.Text(BSLOC("Worn"), Style.Type(TEXT("heading")), Box(X,244,Width,28), Gold, EBSUIAlign::Left);
			Y = 282;
		}
		for (int32 I = 0; I < Sheet.Gear.Num(); ++I)
		{
			const auto& Row = Sheet.Gear[I];
			const FBox2f Slot = GearBox(I);
			const bool Hover = Slot.IsInside(SheetPointer);
			const FBSUIItem* Item = Row.ItemId.IsNone() ? nullptr : Catalog.FindItem(Row.ItemId);
			Paint.Piece(Item ? TEXT("slot_normal") : TEXT("slot_empty"), Slot);
			if (Item)
			{
				Paint.Item(Row.Icon, Slot.ExpandBy(-4.f), Item->QualityToken, true, FLinearColor::White);
				BSUIPaintItemQuality(Paint, Slot, Item->QualityToken);
			}
			Paint.Piece(Hover ? TEXT("slot_line_hover") : TEXT("slot_line"), Slot);
			Paint.Text(Row.Slot, Style.Type(TEXT("small.bold")), Box(Slot.GetCenter().X-54,Slot.Max.Y+3,108,20),
				Hover ? Gold : Dim, EBSUIAlign::Centre);
			if (!ShowDetails || !Item || Y > 525) continue;
			if (Hover) Paint.Fill(Box(X-6,Y-1,Width+12,38), Style.Color(TEXT("thread.400"), .14f));
			Paint.Text(Row.Slot, Style.Type(TEXT("small")), Box(X,Y,Width,17), Gold, EBSUIAlign::Left);
			Paint.Text(Row.Name, Style.Type(TEXT("body.bold")), Box(X,Y+16,Width,22), Light, EBSUIAlign::Left);
			Y += 40;
		}
		if (ShowDetails) Paint.Text(Sheet.Description, Style.Type(TEXT("small")), Box(X,572,Width,20), Dim, EBSUIAlign::Centre);
	}

	FGeometry SheetGeometry(const FGeometry& G) const
	{
		const FVector2f Size(G.GetLocalSize());
		const FVector2f PanelSize = SheetGroup().Size;
		const float Scale = FMath::Min(Size.X * (bWide ? .655f : .441f) / PanelSize.X, Size.Y * (bWide ? .78f : .81f) / PanelSize.Y);
		return G.MakeChild(PanelSize, FSlateLayoutTransform(Scale, FVector2f(22.f, Size.Y * .151f)));
	}
	FVector2f SheetPoint(const FGeometry& G, const FPointerEvent& E) const
	{
		return ShowSheet() ? FVector2f(SheetGeometry(G).AbsoluteToLocal(E.GetScreenSpacePosition())) : FVector2f(-1.f, -1.f);
	}
	bool InSheet(FVector2f P) const
	{
		return ShowSheet() && (SheetBounds().IsInside(P) || (DetailsVisible() && DetailsFrame().IsInside(P)) ||
			(bWide && (TabBox(EPage::Hero).IsInside(P) || TabBox(EPage::Reputation).IsInside(P) ||
				(bExtraTabs && (TabBox(EPage::Wallet).IsInside(P) || TabBox(EPage::Titles).IsInside(P))))));
	}
	const FBSUIGroup& VendorGroup() const { return Kit.Group(TEXT("win.left")); }
	FGeometry VendorGeometry(const FGeometry& G) const
	{
		const FVector2f PanelSize = VendorGroup().Size;
		const FVector2f Size(G.GetLocalSize());
		const float Scale = FMath::Min(Size.X * .36f / PanelSize.X, Size.Y * .85f / PanelSize.Y);
		return G.MakeChild(PanelSize, FSlateLayoutTransform(Scale, FVector2f(22.f, Size.Y * .115f)));
	}
	FVector2f VendorPoint(const FGeometry& G, const FPointerEvent& E) const
	{
		if (!Owner.IsValid() || !CanDisplayMarket(*Owner.Get())) return FVector2f(-1.f, -1.f);
		return FVector2f(VendorGeometry(G).AbsoluteToLocal(E.GetScreenSpacePosition()));
	}
	bool InVendor(FVector2f P) const
	{
		return Owner.IsValid() && CanDisplayMarket(*Owner.Get()) &&
			FBox2f(FVector2f::ZeroVector, VendorGroup().Size).IsInside(P);
	}

	// A name is only an art/eligibility hint. Purchases send the offer key
	// from browse. Sales send the instance id from the last inventory reply.
	bool CanOffer(const ABSOdycerMode& Mode, int32 I) const
	{
		uint64 Balance = 0;
		return Mode.OfferPrices.IsValidIndex(I) && LexTryParseString(Balance, *View.Silver) &&
			Balance >= static_cast<uint64>(Mode.OfferPrices[I]);
	}
	bool CanSell(const ABSOdycerMode& Mode) const
	{
		const int32 Index = Loose.IndexOfByKey(Mode.BagCursor);
		if (Index == INDEX_NONE || !Mode.BagIds.IsValidIndex(Mode.BagCursor)) return false;
		const FBSUIItem* Item = Catalog.FindItem(View.Slots[Index].ItemId);
		return Item && Mode.OfferNames.Contains(Item->Name);
	}

	int32 PaintVendor(const ABSOdycerMode& Mode, const FGeometry& G, FSlateWindowElementList& Elements, int32 Layer) const
	{
		const FGeometry Local = VendorGeometry(G);
		FBSUIPaint Paint(Kit, Local, Elements, Layer);
		FBSVendorSheet Sheet;
		Sheet.Name = Mode.Vendor.Name;
		Sheet.Purse = View.Silver;
		Sheet.Note = Mode.ShopResult;
		Sheet.bSingleUnit = true;
		Sheet.bPending = !Mode.BagCanAct() || !Dragged.IsEmpty();
		Sheet.bCanSell = CanSell(Mode);
		if (Sheet.bCanSell)
		{
			const int32 Cell = Loose.IndexOfByKey(Mode.BagCursor);
			const FBSUIItem* Item = Catalog.FindItem(View.Slots[Cell].ItemId);
			Sheet.Sale = FBSText::Raw(TEXT("1   ") + FBSText::Tr(Item->Name));
		}
		else if (Mode.BagRows.IsValidIndex(Mode.BagCursor)) Sheet.Sale = Mode.BagRows[Mode.BagCursor];
		PaintedSale = Sheet.bCanSell && !Sheet.bPending ? Mode.BagIds[Mode.BagCursor] : FString();

		TArray<FBSVendorOffer> Stock;
		Stock.Reserve(Mode.OfferIds.Num());
		for (int32 I = 0; I < Mode.OfferIds.Num(); ++I)
		{
			auto& Offer = Stock.AddDefaulted_GetRef();
			Offer.ItemId = Art.FindRef(Mode.OfferNames[I]);
			Offer.PriceSilver = Mode.OfferPrices[I];
			Offer.bCanAfford = CanOffer(Mode, I);
			Offer.bFits = true; // No capacity on the wire. Zig checks space at commit.
			Offer.MaxBuy = Offer.bCanAfford ? 1 : 0;
			if (Mode.OfferIds[I] == SelectedOffer) Sheet.Selected = Offer.ItemId;
		}
		SBSVendorWindow::PaintStock(Paint, VendorGroup(), VendorPointer, Catalog, Stock, Sheet, nullptr, 0, nullptr);
		return Paint.GetLayer();
	}

	FReply VendorClick(ABSOdycerMode& Mode, FVector2f P, FKey Key)
	{
		const FBSUIGroup& Panel = VendorGroup();
		const bool Left = Key == EKeys::LeftMouseButton;
		if (Left && BSUIWindowCloseButton(FBox2f(FVector2f::ZeroVector, Panel.Size)).IsInside(P))
		{
			Mode.bShopOpen = false;
			SelectedOffer.Reset();
			PaintedSale.Reset();
			return FReply::Handled();
		}
		if (!Mode.BagCanAct() || !Dragged.IsEmpty()) return FReply::Handled();
		for (int32 I = 0; I < Mode.OfferIds.Num(); ++I)
		{
			if (!SBSVendorWindow::StockRow(Panel, I).IsInside(P)) continue;
			if (Left || Key == EKeys::RightMouseButton)
			{
				SelectedOffer = Mode.OfferIds[I];
				Mode.ShopResult.Reset();
				if (!Left && CanOffer(Mode, I)) Mode.BuyOffer(I);
			}
			return FReply::Handled();
		}
		if (Left && SBSVendorWindow::BuyButton(Panel).IsInside(P))
		{
			const int32 I = Mode.OfferIds.IndexOfByKey(SelectedOffer);
			if (CanOffer(Mode, I)) Mode.BuyOffer(I);
		}
		if (Left && SBSVendorWindow::SellButton(Panel).IsInside(P) && CanSell(Mode) &&
			!PaintedSale.IsEmpty() && PaintedSale == Mode.BagIds[Mode.BagCursor])
		{
			if (Mode.ActOnItem(Mode.BagCursor, true)) PaintedSale.Reset();
		}
		return FReply::Handled();
	}
	FString SelectedOffer;
	mutable FString PaintedSale;
	FVector2f VendorPointer = FVector2f(-1.f, -1.f);

	const FBSUIGroup& Group() const { return Kit.Group(TEXT("win.bag32")); }
	float ScaleFor(const FGeometry& G) const
	{
		const FVector2f Size(G.GetLocalSize());
		return FMath::Min(Size.X * .43f / Group().Size.X, Size.Y * .51f / Group().Size.Y);
	}
	FSlateLayoutTransform Layout(const FGeometry& G) const
	{
		const float Scale = ScaleFor(G);
		if (!ShowSheet() && (!Owner.IsValid() || !Owner->HasVendorPanel()))
			return Position.Layout(FVector2f(G.GetLocalSize()), Group().Size, Scale);
		return FSlateLayoutTransform(Scale, FVector2f(G.GetLocalSize()) - Group().Size * Scale - FVector2f(22.f, 18.f));
	}
	FVector2f LocalPoint(const FGeometry& G, const FPointerEvent& E) const
	{
		return FVector2f(G.MakeChild(Group().Size, Layout(G)).AbsoluteToLocal(E.GetScreenSpacePosition()));
	}
	bool Inside(FVector2f P) const { return FBox2f(FVector2f::ZeroVector, Group().Size).IsInside(P); }
	FVector2f CloseCentre() const { return SBSBagWindow::CloseRect(Group()).GetCenter(); }
	FVector2f CellCentre(int32 Index) const { return SBSBagWindow::SlotRect(Group(), Index).GetCenter(); }
	FBox2f WornBox(int32 I) const { return SBSBagWindow::WornRect(Group().Part(TEXT("money")), Worn.Num(), I); }
	FBox2f Rect(int32 Row) const
	{
		const int32 W = Worn.IndexOfByKey(Row);
		return W != INDEX_NONE ? WornBox(W) : SBSBagWindow::SlotRect(Group(), Loose.IndexOfByKey(Row) - FirstCell());
	}
	int32 FirstCell() const
	{
		if (Loose.Num() <= BSWestInput::PageSize || !Owner.IsValid()) return 0;
		const int32 Index = Loose.IndexOfByKey(Owner->BagCursor);
		return FMath::Max(0, Index) / BSWestInput::PageSize * BSWestInput::PageSize;
	}
	int32 CellAt(FVector2f P) const
	{
		const int32 Local = SBSBagWindow::SlotAt(Group(), P, BSWestInput::PageSize);
		return Local == INDEX_NONE ? INDEX_NONE : FirstCell() + Local;
	}
	FReply OnMouseWheel(const FGeometry& G, const FPointerEvent& E) override
	{
		auto* Mode = Owner.Get();
		if (!Mode || !Mode->BagCanAct() || !Inside(LocalPoint(G,E)) || !Dragged.IsEmpty() ||
			Loose.Num() <= BSWestInput::PageSize) return FReply::Unhandled();
		const int32 Start = FirstCell() + (E.GetWheelDelta() < 0 ? 1 : -1) * BSWestInput::PageSize;
		for (int32 I = Start; Loose.IsValidIndex(I) && I < Start + BSWestInput::PageSize; ++I)
			if (Loose[I] != INDEX_NONE)
			{
				Selection.Clear();
				Focus = INDEX_NONE;
				SelectRow(*Mode, Loose[I]);
				Invalidate(EInvalidateWidgetReason::Paint);
				break;
			}
		return FReply::Handled();
	}
	int32 Hit(FVector2f P) const
	{
		const int32 Slot = CellAt(P);
		if (Loose.IsValidIndex(Slot)) return Loose[Slot];
		for (int32 I = 0; I < Worn.Num(); ++I) if (WornBox(I).IsInside(P)) return Worn[I];
		return INDEX_NONE;
	}

	TWeakObjectPtr<ABSOdycerMode> Owner;
	mutable FBSUIStyle Kit;
	FBSUIBag Catalog;
	TMap<FString, FName> Art;
	FBSBagReview View;
	TArray<int32> Loose, Worn;
	TSet<int32> Materials;
	int32 Focus = INDEX_NONE;
	FVector2f Pointer = FVector2f(-1.f, -1.f);
	FString Dragged;
	FBSWestWindow Position;
	BSWestInput::FSelection Selection;
};

bool ABSOdycerMode::HasVendorPanel() const
{
	return BagPanel && BagPanel->CanDisplayMarket(*this);
}

void ABSOdycerMode::HideBagPanel()
{
	if (BagPanel && GetWorld() && GetWorld()->GetGameViewport())
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(BagPanel.ToSharedRef());
	if (BagPanel) BagPanel->Preview.Clear();
	BagPanel.Reset();
	if (bBagMouse && GetWorld())
	{
		if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			PC->SetShowMouseCursor(bPreviousCursor);
			PC->SetInputMode(FInputModeGameOnly());
		}
		bBagMouse = false;
	}
}

void ABSOdycerMode::ShowBagPanel(const TArray<TSharedPtr<FJsonValue>>& Items)
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport) return;
	const bool bNew = !BagPanel;
	if (bNew) BagPanel = SNew(SBSOdycerBag, this);
	if (!BagPanel->Read(Items, *this)) return HideBagPanel();
	if (bBagInputProbe && bSheetOpen)
		UE_LOG(LogTemp, Display, TEXT("SkyClient sheet read frame=%llu"), GFrameCounter);
	if (!bNew) return;
	Viewport->AddViewportWidgetContent(BagPanel.ToSharedRef(), 90);
	if (!bResumeProbe)
	{
		if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			bPreviousCursor = PC->bShowMouseCursor;
			bBagMouse = true;
			PC->SetShowMouseCursor(true);
			PC->SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
		}
	}
}

// Private unattended fixture only. Exercise the same hit tests and pointer
// handlers as the live widget. The resume probe remains strictly read-only.
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
void ABSOdycerMode::TickFeatProbe(double Now)
{
	if (Now-Started > 340.) return Fail();
	if (Now < HonorAt || bPending || bTitlesPending || bFeatsPending) return;
	if (!HonorStep)
	{
		if (Peers.Num() != 3 || !bTitlesReady) return;
		ToggleSheet();
	}
	else if (HonorStep == 13)
	{
		UE_LOG(LogTemp, Display, TEXT("SkyClient feats complete role=%d"), HonorRole);
		return Finish();
	}
	else if (HonorRole < 2)
	{
		if (!BagPanel || !BagPanel->ShowSheet() || !BagPanel->bSheetPainted) return;
		auto Shot = [](FString Name) { FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ScreenShotDir(),Name+TEXT(".png")),true,false); };
		if (HonorStep == 1) Shot(TEXT("Feats-before"));
		else if (HonorStep == 2) ToggleFeats();
		else
		{
			if (Feats.Num()!=5 || !Feats[3].Earned || Feats[3].Title!=710004 || ActiveTitle!=710004) return Fail();
			if (HonorStep % 2 == 0) Shot(FString::Printf(TEXT("Feats-%d"),FeatIndex));
			else if (!BagPanel->TabClick(BagPanel->FeatRow((HonorStep-3)/2).GetCenter(),EKeys::LeftMouseButton)) return Fail();
		}
	}
	HonorAt = Now+1.;
	++HonorStep;
}
#endif

void ABSOdycerMode::TickBagProbe(double Now)
{
	const bool ArmourProbe = FParse::Param(FCommandLine::Get(), TEXT("BSOdycerArmourProbe"));
	if (bPending || Now < BagProbeAt || (!ArmourProbe && (OfferIds.Num() != 3 || QuestPhase != TEXT("completed")))) return;
	if (BagProbeStep == 0)
	{
		if (Peers.IsEmpty() || PlayerHP != 100 || PlayerMaxHP != 100) return;
		if (ArmourProbe)
		{
			ToggleSheet();
			BagProbeAt = Now + 1.5;
		}
		else ToggleBag();
		++BagProbeStep;
		return;
	}
	if (!BagCanAct()) return;
	if (!BagPanel) return Fail();
	const auto Panel = BagPanel;
	const FGeometry G = Panel->GetCachedGeometry();
	if (G.GetLocalSize().X <= 1.f) return;
	const FGeometry Local = G.MakeChild(Panel->Group().Size, Panel->Layout(G));
	auto Point = [&](FVector2f P, FKey Key, bool Down)
	{
		const FVector2D At(Local.LocalToAbsolute(P));
		const TSet<FKey> Keys{Key};
		const FPointerEvent E(0, At, At, Keys, Key, 0.f, FModifierKeysState());
		Panel->OnMouseMove(G, E);
		return (Down ? Panel->OnMouseButtonDown(G, E) : Panel->OnMouseButtonUp(G, E)).IsEventHandled();
	};
	auto MarketClick = [&](const FBox2f& Box, FKey Key)
	{
		const FVector2D At(Panel->VendorGeometry(G).LocalToAbsolute(Box.GetCenter()));
		return Point(FVector2f(Local.AbsoluteToLocal(At)), Key, true);
	};
	auto Click = [&](int32 Row, FKey Key)
	{
		if (!BagIds.IsValidIndex(Row)) return false;
		const FVector2f P = Panel->Rect(Row).GetCenter();
		if (!Point(P, Key, true)) return false;
		if (Key == EKeys::LeftMouseButton) Point(P, Key, false);
		return BagCursor == Row;
	};
	auto DoubleLeft = [&](int32 Row)
	{
		if (!Click(Row, EKeys::LeftMouseButton) || !GearIntent.IsEmpty() || !FoodIntent.IsEmpty()) return false;
		const FVector2D At(Local.LocalToAbsolute(Panel->Rect(Row).GetCenter()));
		const FPointerEvent E(0, At, At, TSet<FKey>{EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0.f, FModifierKeysState());
		if (!Panel->OnMouseButtonDoubleClick(G, E).IsEventHandled()) return false;
		const bool Food = BagConsumable[Row];
		if ((Food ? FoodIntent : GearIntent) != BagIds[Row] || !(Food ? GearIntent : FoodIntent).IsEmpty()) return false;
		UE_LOG(LogTemp, Display, TEXT("SkyClient single select then double left %s"), Food ? TEXT("use") : TEXT("equip"));
		return true;
	};
	if (ArmourProbe)
	{
		if (!Panel->ShowSheet() || !Panel->bSheetPainted || !Panel->Preview.ReadyForShot()) return;
		if (FScreenshotRequest::IsScreenshotRequested()) return;
		auto Shot = [&](const FString& Name)
		{
			FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ScreenShotDir(), Name + TEXT(".png")), true, false);
		};
		BagProbeAt = Now + .65;
		if (BagProbeStep == 1)
		{
			if (Panel->CompactHero() && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerDetailsProbe")))
			{
				const int32 Step = Panel->DetailsProbeStep++;
				const FBox2f Side = Panel->DetailsFrame();
				if (Panel->InSheet(Side.GetCenter()) != Panel->bDetailsOpen) return Fail();
				if (Step == 0 || Step == 2 || Step == 4)
				{
					if (Panel->bDetailsOpen != (Step == 2)) return Fail();
					Shot(Step == 0 ? TEXT("Compact") : Step == 2 ? TEXT("Details") : TEXT("Closed"));
					return;
				}
				if (Step == 1 || Step == 3 || Step == 5 || Step == 6)
				{
					const FBox2f Button = Step == 3 ? BSUIWindowCloseButton(Side) : Panel->DetailsButton();
					const FVector2D At = Panel->SheetGeometry(G).LocalToAbsolute(Button.GetCenter());
					if (!Point(FVector2f(Local.AbsoluteToLocal(At)), EKeys::LeftMouseButton, true) ||
						Panel->bDetailsOpen != (Step == 1 || Step == 5) || !Panel->ShowSheet()) return Fail();
					return;
				}
				UE_LOG(LogTemp, Display, TEXT("SkyClient details toggle and close passed"));
			}
			Shot(TEXT("Armour-before"));
			++BagProbeStep;
			return;
		}
		if (BagProbeStep == 2)
		{
			if (FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWalletProbe"))) Panel->bExtraTabs = true;
			++BagProbeStep;
			return;
		}
		if (BagProbeStep == 3)
		{
			Shot(TEXT("Armour-after"));
			++BagProbeStep;
			return;
		}
		using EPage = SBSOdycerBag::EPage;
		const bool Wallet = Panel->bWide && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWalletProbe"));
		const bool Reputation = Panel->bWide && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerReputationProbe"));
		const bool TitleProbe = Wallet && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerTitleProbe"));
		const int32 Start = TitleProbe ? 21 : Wallet ? 17 : Reputation ? 10 : 4;
		if (BagProbeStep < Start)
		{
			auto Press = [&](const FBox2f& Box)
			{
				const FVector2D At = Panel->SheetGeometry(G).LocalToAbsolute(Box.GetCenter());
				return Point(FVector2f(Local.AbsoluteToLocal(At)), EKeys::LeftMouseButton, true);
			};
			switch (BagProbeStep)
			{
			case 4:
				if (!Press(Panel->TabBox(EPage::Reputation)) || Panel->Page != EPage::Reputation) return Fail();
				break;
			case 5:
				if (bFactionPoll || FactionId.IsEmpty()) return;
				UE_LOG(LogTemp, Display, TEXT("SkyClient reputation score=%d rank=%d"), FactionStanding, BSStanding::RankAt(FactionStanding));
				Shot(TEXT("Reputation-open"));
				break;
			case 6:
				if (!Press(Panel->FactionHeader()) || Panel->bExpanded) return Fail();
				break;
			case 7:
				Shot(TEXT("Reputation-collapsed"));
				break;
			case 8:
				if (!Press(Panel->FactionHeader()) || !Panel->bExpanded) return Fail();
				break;
			case 9:
				if (!Press(Panel->TabBox(EPage::Hero)) || Panel->Page != EPage::Hero) return Fail();
				UE_LOG(LogTemp, Display, TEXT("SkyClient reputation returned"));
				break;
			case 10:
				if (!Press(Panel->TabBox(EPage::Wallet)) || Panel->Page != EPage::Wallet) return Fail();
				break;
			case 11:
				UE_LOG(LogTemp, Display, TEXT("SkyClient wallet silver=%s gems=%s"), *BagSilver, *BagGems);
				Shot(TEXT("Wallet-silver"));
				break;
			case 12:
				if (!Press(Panel->CurrencyRow(true)) || !Panel->bGems || !Press(Panel->RefreshButton()) || !bBagRefresh) return Fail();
				break;
			case 13:
				UE_LOG(LogTemp, Display, TEXT("SkyClient refreshed silver=%s gems=%s"), *BagSilver, *BagGems);
				Shot(TEXT("Wallet-gems"));
				break;
			case 14:
				if (!Press(Panel->TabBox(EPage::Titles)) || Panel->Page != EPage::Titles) return Fail();
				break;
			case 15:
				if (bTitlesPending) return;
				if (TitleProbe && (!bTitlesReady || ActiveTitle || TitleIds.IsEmpty())) return Fail();
				Shot(TEXT("Wallet-titles"));
				break;
			case 16:
				if (!TitleProbe)
				{
					if (!Press(Panel->TabBox(EPage::Hero))) return Fail();
					break;
				}
				if (!Press(Panel->TitleRow(0))) return Fail();
				break;
			case 17:
				if (bTitlesPending) return;
				if (!bTitlesReady || TitleIds.IsEmpty() || ActiveTitle != TitleIds[0]) return Fail();
				Shot(TEXT("Title-equipped"));
				break;
			case 18:
				if (!Press(Panel->ClearTitle())) return Fail();
				break;
			case 19:
				if (bTitlesPending) return;
				if (!bTitlesReady || ActiveTitle) return Fail();
				Shot(TEXT("Title-cleared"));
				break;
			case 20:
				if (!Press(Panel->TitleRow(0))) return Fail();
				break;
				if (!Press(Panel->TabBox(EPage::Hero)) || Panel->Page != EPage::Hero) return Fail();
				break;
			}
			++BagProbeStep;
			return;
		}
		constexpr int32 Slots[] = {8, 3, 5, 6};
		if (TitleProbe && Panel->Page == EPage::Titles)
		{
			if (bTitlesPending) return;
			if (!bTitlesReady || TitleIds.IsEmpty() || ActiveTitle != TitleIds[0]) return Fail();
			const FVector2D At = Panel->SheetGeometry(G).LocalToAbsolute(Panel->TabBox(EPage::Hero).GetCenter());
			if (!Point(FVector2f(Local.AbsoluteToLocal(At)), EKeys::LeftMouseButton, true)) return Fail();
			return;
		}
		const int32 Piece = (BagProbeStep - Start) / 4;
		if (Piece == UE_ARRAY_COUNT(Slots))
		{
			if (GearSequence != 8) return Fail();
			UE_LOG(LogTemp, Display, TEXT("SkyClient armour complete class=%s"), *SheetClass);
			return Finish();
		}
		const int32 Wire = Slots[Piece];
		const int32 Index = Panel->SheetSlots.IndexOfByKey(Wire);
		if (!Panel->SheetRows.IsValidIndex(Index)) return Fail();
		const int32 Row = Panel->SheetRows[Index];
		const int32 Phase = (BagProbeStep++ - Start) % 4;
		if (Phase == 0)
		{
			if (!BagIds.IsValidIndex(Row) || !BagWorn[Row]) return Fail();
			ProbeItem = BagIds[Row];
			const FVector2D At = Panel->SheetGeometry(G).LocalToAbsolute(
				Panel->GearBox(Index).GetCenter());
			if (!Point(FVector2f(Local.AbsoluteToLocal(At)), EKeys::RightMouseButton, true) ||
				!bRemoveGear || GearIntent != ProbeItem) return Fail();
		}
		else if (Phase == 2)
		{
			if (!Click(BagIds.IndexOfByKey(ProbeItem), EKeys::RightMouseButton) ||
				bRemoveGear || GearIntent != ProbeItem) return Fail();
		}
		else
		{
			const int32 Item = BagIds.IndexOfByKey(ProbeItem);
			const bool On = Phase == 3;
			if (!BagWorn.IsValidIndex(Item) || BagWorn[Item] != On || Row != (On ? Item : INDEX_NONE)) return Fail();
			UE_LOG(LogTemp, Display, TEXT("SkyClient armour checked wire=%d index=%d on=%d"), Wire, Index, On);
			Shot(FString::Printf(TEXT("Armour-%d-%s"), Wire, On ? TEXT("on") : TEXT("off")));
		}
		return;
	}
	auto Find = [&](const TCHAR* Name)
	{
		return BagRows.IndexOfByPredicate([&](const FString& Row) { return Row.EndsWith(FBSText::Tr(Name)); });
	};
	// Only the knight has a separate off-hand instance in the Zig starter kits.
	const bool Knight = SheetClass == TEXT("cl_knight");
	const int32 Slots = Knight ? 7 : 6;
	const int32 Stacks = Slots + 2; // The quest and market fixture also holds two food stacks.
	const int32 Hand = Panel->SheetSlots.IndexOfByKey(Knight ? 14 : 13);
	const bool EquipmentOnly = bSheetEnabled && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerEquipmentOnly"));
	const int32 Badge = Find(TEXT("Reeve's Badge"));
	const int32 Bread = Find(TEXT("Millwheel Loaf"));
	if (Badge == INDEX_NONE || Bread == INDEX_NONE) return Fail();
	UE_LOG(LogTemp, Display, TEXT("SkyClient bag input step=%d silver=%s stacks=%d"), BagProbeStep, *BagSilver, BagIds.Num());
	BagProbeAt = Now + .33;
	switch (BagProbeStep++)
	{
	case 1:
		if (BagIds.Num() != Stacks || BagSilver != TEXT("3") || BagWorn[Badge] || Find(TEXT("Glade Cider")) != INDEX_NONE) return Fail();
		ProbeItem = BagIds[Badge];
		if (!Point(Panel->Rect(Badge).GetCenter(), EKeys::LeftMouseButton, true) ||
			!Point(Panel->CellCentre(10), EKeys::LeftMouseButton, false) || Panel->Loose[10] != Badge) return Fail();
		ToggleBag();
		ToggleBag();
		break;
	case 2:
		if (Panel->Loose[10] != Badge || BagIds[Badge] != ProbeItem || !DoubleLeft(Badge) ||
			GearIntent != ProbeItem || ActOnItem(Badge, false)) return Fail();
		break;
	case 3:
		if (!BagWorn[Badge] || BagIds[Badge] != ProbeItem) return Fail();
		if (bSheetEnabled)
		{
			FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ScreenShotDir(), TEXT("Dawnglade-before.png")), true, false);
			BagProbeAt = Now + 1.;
			BagProbeStep = 31;
		}
		else if (!Click(Badge, EKeys::RightMouseButton) || !bRemoveGear) return Fail();
		break;
	case 31:
		ToggleSheet();
		UE_LOG(LogTemp, Display, TEXT("SkyClient character class=%s slots=%d worn=%d"),
			*SheetClass, Panel->SheetRows.Num(), Panel->Worn.Num());
		if (!Panel->ShowSheet() || Panel->SheetRows.Num() != (Panel->bWide ? 15 : Slots) || Panel->Worn.Num() != Slots ||
			Panel->SheetSlots.IndexOfByKey(1) != Panel->SheetRows.IndexOfByKey(Badge) || !Panel->SheetRows.Contains(Badge) || Panel->ClassLabel.IsEmpty()) return Fail();
		BagProbeAt = Now + 1.5;
		break;
	case 32:
		FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ScreenShotDir(), TEXT("Dawnglade-sheet.png")), true, false);
		BagProbeAt = Now + 1.;
		break;
	case 33:
	{
		const int32 Index = Panel->SheetRows.IndexOfByKey(Badge);
		if (Index == INDEX_NONE || !BagWorn[Badge] || BagIds[Badge] != ProbeItem) return Fail();
		const FVector2D At = Panel->SheetGeometry(G).LocalToAbsolute(Panel->GearBox(Index).GetCenter());
		if (!Point(FVector2f(Local.AbsoluteToLocal(At)), EKeys::RightMouseButton, true) ||
			!bRemoveGear || GearIntent != ProbeItem || ActOnItem(Badge, false)) return Fail();
		UE_LOG(LogTemp, Display, TEXT("SkyClient character unequip by instance"));
		BagProbeStep = 4;
		break;
	}
	case 34:
	{
		if (!Panel->SheetRows.IsValidIndex(Hand)) return Fail();
		const int32 Weapon = Panel->SheetRows[Hand];
		if (!BagIds.IsValidIndex(Weapon) || !BagWorn[Weapon]) return Fail();
		ProbeItem = BagIds[Weapon];
		const FVector2D At = Panel->SheetGeometry(G).LocalToAbsolute(Panel->GearBox(Hand).GetCenter());
		if (!Point(FVector2f(Local.AbsoluteToLocal(At)), EKeys::RightMouseButton, true) ||
			!bRemoveGear || GearIntent != ProbeItem) return Fail();
		BagProbeAt = Now + 1.;
		break;
	}
	case 35:
		if (!Panel->ShowSheet() || !Panel->SheetRows.IsValidIndex(Hand) ||
			Panel->SheetRows[Hand] != INDEX_NONE || Panel->Worn.Num() != Slots - 2) return Fail();
		if (!BagIds.IsValidIndex(BagCursor) || BagIds[BagCursor] != ProbeItem || BagWorn[BagCursor] ||
			!Panel->ShowFeedback(*this, BagCursor) || Panel->ShowFeedback(*this, Bread)) return Fail();
		UE_LOG(LogTemp, Display, TEXT("SkyClient gear tooltip confirmed off slot=%d"), Panel->SheetSlots[Hand]);
		FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ScreenShotDir(), TEXT("Dawnglade-unarmed.png")), true, false);
		BagProbeAt = Now + 1.;
		break;
	case 36:
		if (!Click(BagIds.IndexOfByKey(ProbeItem), EKeys::RightMouseButton) || bRemoveGear || GearIntent != ProbeItem) return Fail();
		break;
	case 37:
		if (!Panel->ShowSheet() || !Panel->SheetRows.IsValidIndex(Hand) ||
			!BagIds.IsValidIndex(Panel->SheetRows[Hand]) || BagIds[Panel->SheetRows[Hand]] != ProbeItem ||
			Panel->Worn.Num() != Slots - 1) return Fail();
		if (!Panel->ShowFeedback(*this, Panel->SheetRows[Hand]) || Panel->ShowFeedback(*this, Bread)) return Fail();
		UE_LOG(LogTemp, Display, TEXT("SkyClient gear tooltip confirmed on slot=%d"), Panel->SheetSlots[Hand]);
		UE_LOG(LogTemp, Display, TEXT("SkyClient character restored class=%s worn=%d"), *SheetClass, Panel->Worn.Num());
		BagProbeAt = Now + 1.;
		break;
	case 38:
		FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ScreenShotDir(), TEXT("Dawnglade-restored.png")), true, false);
		BagProbeAt = Now + 1.;
		break;
	case 39:
		ToggleSheet();
		if (bSheetOpen) return Fail();
		if (EquipmentOnly)
		{
			ToggleBag();
			if (bBagOpen || BagPanel) return Fail();
			UE_LOG(LogTemp, Display, TEXT("SkyClient bag input complete"));
			return Finish();
		}
		BagProbeStep = 5;
		break;
	case 4:
		if (bSheetEnabled)
		{
			if (!Panel->ShowSheet() || Panel->SheetRows.Contains(Badge)) return Fail();
			BagProbeStep = 34;
		}
		if (BagWorn[Badge] || BagIds[Badge] != ProbeItem) return Fail();
		if (!EquipmentOnly && (!DoubleLeft(Bread) || FoodIntent != BagIds[Bread])) return Fail();
		break;
	case 5:
		if (FoodSequence != 1 || BagIds.Num() != Stacks) return Fail();
		bShopOpen = true;
		if (bVendorWindow)
		{
			if (!HasVendorPanel()) return Fail();
			const auto& Group = Panel->VendorGroup();
			const bool Quick = FParse::Param(FCommandLine::Get(), TEXT("BSOdycerQuickBuy"));
			if (!MarketClick(SBSVendorWindow::StockRow(Group, 1), Quick ? EKeys::RightMouseButton : EKeys::LeftMouseButton)) return Fail();
			if (!Quick && (!ShopAction.IsEmpty() || !MarketClick(SBSVendorWindow::BuyButton(Group), EKeys::LeftMouseButton))) return Fail();
			if (ShopAction != TEXT("buy") || ShopSelector != OfferIds[1] || BuyOffer(1)) return Fail();
			UE_LOG(LogTemp, Display, TEXT("SkyClient vendor click buy quick=%d"), Quick);
		}
		else if (!BuyOffer(1) || BuyOffer(1)) return Fail();
		break;
	case 6:
	{
		const int32 Cider = Find(TEXT("Glade Cider"));
		if (BagSilver != TEXT("1") || BagIds.Num() != Stacks + 1 || !Click(Cider, EKeys::LeftMouseButton)) return Fail();
		if (bVendorWindow)
		{
			const FBox2f Sell = SBSVendorWindow::SellButton(Panel->VendorGroup());
			// A different selection from the one last painted must never sell.
			if (!MarketClick(Sell, EKeys::LeftMouseButton) || !ShopAction.IsEmpty()) return Fail();
			BagProbeStep = 60;
		}
		else if (!ActOnItem(BagCursor, true) || ShopSelector != BagIds[Cider]) return Fail();
		break;
	}
	case 60:
	{
		const int32 Cider = Find(TEXT("Glade Cider"));
		if (Cider == INDEX_NONE || !MarketClick(SBSVendorWindow::SellButton(Panel->VendorGroup()), EKeys::LeftMouseButton) ||
			ShopAction != TEXT("sell") || ShopSelector != BagIds[Cider] || ActOnItem(BagCursor, true)) return Fail();
		UE_LOG(LogTemp, Display, TEXT("SkyClient vendor click sell after repaint"));
		BagProbeStep = 7;
		break;
	}
	case 7:
		if (BagSilver != TEXT("2") || BagIds.Num() != Stacks || Find(TEXT("Glade Cider")) != INDEX_NONE ||
			!Click(Bread, EKeys::LeftMouseButton)) return Fail();
		BagProbeAt = Now + 1.;
		break;
	case 8:
		FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ScreenShotDir(),
			TEXT("Dawnglade-input.png"))), true, false);
		BagProbeAt = Now + 2.;
		break;
	case 9:
		if (bVendorWindow && (!MarketClick(BSUIWindowCloseButton(FBox2f(FVector2f::ZeroVector, Panel->VendorGroup().Size)),
			EKeys::LeftMouseButton) || bShopOpen || !bBagOpen)) return Fail();
		if (!Point(Panel->CloseCentre(), EKeys::LeftMouseButton, true) || bBagOpen || bShopOpen || BagPanel) return Fail();
		UE_LOG(LogTemp, Display, TEXT("SkyClient bag input complete"));
		Finish();
		break;
	default:
		Fail();
	}
}
#endif
