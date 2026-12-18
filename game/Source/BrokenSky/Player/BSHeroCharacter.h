#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "BSTypes.h"
#include "BSUITypes.h"
#include "BSHeroPawn.h"
#include "BSHeroCharacter.generated.h"

class USpringArmComponent;
class UCameraComponent;
class UStaticMeshComponent;
class UBSMountComponent;
class UBSGlideComponent;
class UBSSwimComponent;
class UBSCombatComponent;
class UBSNetHeroComponent;
class UBSNetUnitComponent;
class UBSNetBagComponent;
class UBSNetQuestComponent;
class UBSEmoteComponent;
class UNiagaraComponent;

/**
 * A hero of the zone: the player's character, and the body of every AI player.
 *
 * The player's controller steers it the classic MMO way (BSPlayerController): the hero faces where it
 * is told to (FacingYaw), moves relative to its own facing, and the camera orbits it on a boom.
 * A hero nobody steers by facing (an AI player on a path) turns to where it is going.
 * Riding is part of the hero (BSMountComponent): the mount changes its speed, capsule, turn rate and camera.
 * Distances are centimetres, speeds centimetres a second, angles degrees.
 */
UCLASS()
class BROKENSKY_API ABSHeroCharacter : public ACharacter, public IBSNameplateUnit, public IBSHeroPawn
{
	GENERATED_BODY()

public:
	ABSHeroCharacter(const FObjectInitializer& ObjectInitializer);

	/** The names of the camera's arm and the camera, for a subclass that has none (a person: FObjectInitializer::DoNotCreateDefaultSubobject). */
	static const FName CameraBoomName;
	static const FName FollowCameraName;

	virtual void Tick(float DeltaSeconds) override;
	virtual void BeginPlay() override;

	/** Move relative to the hero's own facing: forward and right in -1..1. Going backwards is slower. */
	virtual void MoveByFacing(float Forward, float Right) override;

	/** The yaw the hero should face. The body turns to it at the turn smoothing of the hero or its mount. */
	virtual void SetFacingYaw(float Yaw) override { FacingYaw = FRotator::NormalizeAxis(Yaw); bSteeredByFacing = true; }
	virtual float GetFacingYaw() const override { return FacingYaw; }

	/** Mouse wheel: positive zooms in. One notch is ZoomStep centimetres. */
	virtual void AddZoom(float Notches) override;

	/** Share of the on-foot key turn rate: 1 on foot, less on a mount. */
	virtual float GetTurnRateShare() const override;

	/** Top speed right now: on foot or on the mount. */
	UFUNCTION(BlueprintPure, Category = "Hero|Movement")
	virtual float GetTopSpeed() const override;

	/** Degrees a second the facing changed over the last frame, right positive (for leans and turn animations). */
	UFUNCTION(BlueprintPure, Category = "Hero|Movement")
	virtual float GetTurnRate() const override { return TurnRate; }

	/** True while a draw or a stow moves his gear (a person ticks until it is done). */
	bool IsGearInMotion() const { return GearPlaceLeft >= 0.f || GearCarries.Num() > 0; }

	/** The turn's rate set to rest (a person that stops ticking stands with no turn left in its pose). */
	void ResetTurnRate() { TurnRate = 0.f; }

	/** Called by the mount component after the hero's body changed (got on or off). */
	virtual void OnMountChanged() override;

	USpringArmComponent* GetCameraBoom() const { return CameraBoom; }
	UCameraComponent* GetFollowCamera() const { return FollowCamera; }

	UFUNCTION(BlueprintPure, Category = "Hero|Mount")
	UBSMountComponent* GetMountComponent() const { return MountComponent; }

	/** Gliding is part of the hero too (BSGlideComponent): with a glider, Space in the air opens the wing. */
	UFUNCTION(BlueprintPure, Category = "Hero|Glide")
	UBSGlideComponent* GetGlideComponent() const { return GlideComponent; }

	/** Water is part of the hero too (BSSwimComponent): he wades, and where it is deep he swims at the surface. */
	UFUNCTION(BlueprintPure, Category = "Hero|Swim")
	UBSSwimComponent* GetSwimComponent() const { return SwimComponent; }

	/**
	 * Seated on a chair or a bench (the quests' seats, BSQuestSeats.cpp): the body keeps this yaw whatever the keys and
	 * the mouse ask, and the keys do not move it. The camera stays the player's. Unlocked, he faces as he sat.
	 */
	virtual void SetSeatLock(bool bLocked, float Yaw = 0.f) override;
	virtual bool IsSeatLocked() const override { return bSeatLocked; }

	/** What the keys asked of the legs in the last frame, forward and right, each -1 to 1 (a seated hero stands up on any). */
	virtual FVector2D GetMoveIntent() const override { return MoveIntent; }

	/** Set the facing without claiming the steering, for what turns a hero nobody steers by facing (the glide's own steering). */
	virtual void SyncFacingYaw(float Yaw) override { FacingYaw = FRotator::NormalizeAxis(Yaw); }

	/** A wider view for a way of moving (the glide): the boom's length times DistanceScale, the pivot PivotRise higher,
	 *  this field of view, all eased. ClearCameraStretch gives the usual view back. */
	virtual void SetCameraStretch(float DistanceScale, float PivotRise, float FieldOfView) override;
	virtual void ClearCameraStretch() override { SetCameraStretch(1.f, 0.f, 0.f); }

	/** A point the head should look at (a greeting, a talk), for the animation. The body does not turn by it. */
	virtual void SetLookAt(const FVector& WorldPoint) override { LookAtPoint = WorldPoint; bHasLookAt = true; }
	virtual void ClearLookAt() override { bHasLookAt = false; }

	/** True, with the point, while the hero looks at something. */
	UFUNCTION(BlueprintPure, Category = "Hero|Look")
	bool GetLookAt(FVector& OutWorldPoint) const { OutWorldPoint = LookAtPoint; return bHasLookAt; }

	// IBSNameplateUnit: a hero has no plate of its own (the interface plates the AI players itself), only its identity.
	virtual bool GetNameplateInfo(FBSNameplateInfo& Out) const override { return false; }
	virtual bool HasOwnNameplate() const override { return false; }
	virtual const FBSHeroIdentity* GetHeroIdentity() const override { return &Identity; }

	/** Who this hero is: name, guild, race, class, level. Set it before play begins, or with SetIdentity. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Identity")
	FBSHeroIdentity Identity;

	/** Change who this hero is while the game runs: a new race, sex or class also changes the body. */
	UFUNCTION(BlueprintCallable, Category = "Hero|Identity")
	virtual void SetIdentity(const FBSHeroIdentity& NewIdentity) override;

	// IBSHeroPawn: the identity, as it is and to change in place
	virtual const FBSHeroIdentity& GetIdentity() const override { return Identity; }
	virtual FBSHeroIdentity& EditIdentity() override { return Identity; }

	/** This body's stride against the shared clips' (its leg length against the light elf man's). */
	UFUNCTION(BlueprintPure, Category = "Hero|Identity")
	virtual float GetStrideScale() const override { return StrideScale; }

	/**
	 * Weapons in the hands (true) or put away on the hip and the back (false). The hero does this by itself when a
	 * fight or a skill begins and SheatheDelay after they are over; this call is for anything else (a talk, a test)
	 * and holds until the next fight begins or ends.
	 */
	UFUNCTION(BlueprintCallable, Category = "Hero|Gear")
	virtual void SetWeaponsDrawn(bool bDrawn) override;

	UFUNCTION(BlueprintPure, Category = "Hero|Gear")
	virtual bool AreWeaponsDrawn() const override { return bWeaponsDrawn; }

	/** Carry the gear row of this id (+ClassGear= in the game settings) instead of the class's own. None: the class's again. */
	UFUNCTION(BlueprintCallable, Category = "Hero|Gear")
	virtual void SetGearId(FName Id) override;

	/** For the log: the gear row in use, drawn or stowed, and each piece with the socket it is on and where that is. */
	virtual FString DescribeGear() const override;
	virtual FString GetLastGearTake() const override { return GearLastTake; }
	virtual bool GetGearFallTurn(FQuat& OutNow, FQuat& OutWhole) const override;
	virtual bool ExpectGearDrop(const FString& Value, FString& OutIs) const override;

	/** What he carries now: one entry for each slot that holds something (main hand, off hand, worn), in that order. */
	UFUNCTION(BlueprintCallable, Category = "Hero|Gear")
	virtual void GetCarriedGear(TArray<FBSCarriedPiece>& OutPieces) const override;

	/** The piece in one slot: its item id, its mesh, whether it is in the hand, the socket it is on. False if he
	 *  carries nothing there. */
	UFUNCTION(BlueprintPure, Category = "Hero|Gear")
	virtual bool GetCarriedPiece(EBSGearSlot Slot, FBSCarriedPiece& OutPiece) const override;

	/**
	 * Carry these pieces in place of his class's row: what the inventory says is in his hands, piece by piece
	 * (agents/reports/INVENTORY.md). A row given with SetGearId still comes first. ClearGearPieces: the row again.
	 */
	virtual void SetGearPieces(const struct FBSClassGear& Pieces) override;
	virtual void ShowGearList(const TArray<FName>& Ids) override;
	void ClearGearPieces();

	/** The gear row in use: his class's id, or the id he was given with SetGearId. None: he has no class yet. */
	UFUNCTION(BlueprintPure, Category = "Hero|Gear")
	virtual FName GetGearId() const override { return GearIdInUse; }

	/** Seconds the weapons stay in the hands after the fight and the last skill are over. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Gear", meta = (ClampMin = "0", Units = "s"))
	float SheatheDelay = 1.f;

	/** Seconds a piece takes from one socket to the other when it is drawn or put away. 0: it jumps. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Gear", meta = (ClampMin = "0", Units = "s"))
	float GearCarrySeconds = 0.12f;

	/**
	 * A draw with keys for the piece (the staff over the shoulder) eases away what this body's hand differs from them
	 * at the take: a few centimetres and degrees on every body tried. Further off than this (a piece that hangs where
	 * the keys were not made for), it goes the short way over GearCarrySeconds instead.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Gear", meta = (ClampMin = "0", Units = "cm"))
	float GearKeysMostOffCm = 20.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Gear", meta = (ClampMin = "0", ClampMax = "180", Units = "deg"))
	float GearKeysMostOffDeg = 30.f;

	/**
	 * A stowed piece whose socket has a twin named <socket>Run on the body (the shield: Gear_BackShieldRun) is carried
	 * at the twin while he runs on foot: the shield hangs off the back by its upper rim, and the swinging arms pass
	 * under it instead of through it. From GearRunFrom of ground speed (the stow socket) to GearRunTo (the twin).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Gear", meta = (ClampMin = "0", Units = "cm/s"))
	float GearRunFrom = 250.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Gear", meta = (ClampMin = "0", Units = "cm/s"))
	float GearRunTo = 450.f;

	/** Seconds from the one place to the other. 0: it jumps. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Gear", meta = (ClampMin = "0", Units = "s"))
	float GearRunSeconds = 0.3f;

	/**
	 * How far of the way to the twin a piece goes at a full run: 1 all of it (the fit that the gear's tools measured), 0 none.
	 * 0.4 chosen by eye in the game on 22 Nov 2026 (review/gear/p9_game_shield_run_settings.webp): at 1 the shield stands off
	 * the back like a lid, at 0 the thin body's hand meets its rim; at 0.4 it reads as slung and the arm passes under it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Gear", meta = (ClampMin = "0", ClampMax = "1"))
	float GearRunMost = 0.4f;

	/**
	 * In the saddle the stowed shield (a piece whose socket has a <socket>Run twin, as for the run) is turned this far
	 * about the line across his back (the piece's own Y axis, through its own origin, not the socket's), its lower rim
	 * towards his back and its top away from his head: seated, a round
	 * shield's lower rim stood off his back (polish-001, the list point 14). Eased in and out over
	 * GearRunSeconds. Fitted through the camera (Tools/Tests/gear_eaglewall_stow.txt): seated, the Watchman's Shield's
	 * lower rim stood about three times as far off his back as its upper; at 20 degrees the upper stood off instead and the
	 * Eaglewall's foot went into his seat; 8 lays the round one along his back.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Gear", meta = (ClampMin = "-60", ClampMax = "60", Units = "deg"))
	float GearRideTilt = 8.f;

	/**
	 * Seconds over which the piece in his right hand turns in the grip as his body's row says (FBSHeroBody::FallGrip)
	 * when he falls dead, eased in from the fall's start, and back as he stands up (pig-fall-001). The shared fall
	 * brings the blade to the face 0.52 s in; at 0.4 it is turned before that on both War Pigs (bl_fall.py, ease=0.4).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Gear", meta = (ClampMin = "0", Units = "s"))
	float GearFallSeconds = 0.4f;

	/** 0 to 1: how far the stowed pieces are at their run sockets now. */
	UFUNCTION(BlueprintPure, Category = "Hero|Gear")
	float GetGearRunShare() const { return GearRunShare; }

	// IBSHeroPawn: the tuning other systems change (the worn gear's camera, a test's run fit)
	virtual void SetGearRunMost(float Most) override { GearRunMost = Most; }
	virtual float GetGearRunMost() const override { return GearRunMost; }
	virtual float GetRunSpeed() const override { return RunSpeed; }
	virtual void SetRunSpeed(float Speed) override { RunSpeed = Speed; }
	virtual float GetGearSpeedScale() const override { return GearSpeedScale; }
	virtual void SetGearSpeedScale(float Scale) override { GearSpeedScale = FMath::Max(Scale, 0.f); }
	virtual float GetGearMountSpeedScale() const override { return GearMountSpeedScale; }
	virtual void SetGearMountSpeedScale(float Scale) override { GearMountSpeedScale = FMath::Max(Scale, 0.f); }
	virtual float GetMaxCameraDistance() const override { return MaxCameraDistance; }
	virtual void SetMaxCameraDistance(float Distance) override { MaxCameraDistance = Distance; }

	/** Run speed on foot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Movement", meta = (ClampMin = "0", Units = "cm/s"))
	float RunSpeed = 600.f;

	/** Run speed times this while Shift is held (fast run / sprint). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Movement", meta = (ClampMin = "1"))
	float SprintSpeedScale = 1.55f;

	/** What he wears makes his run on foot this many times as fast (a worn thing's speed_pct; UBSInventoryComponent::Refit sets it). */
	float GearSpeedScale = 1.f;

	/** What he wears makes his mount this many times as fast (an accessory's "mounted speed"; UBSInventoryComponent::Refit sets it). */
	float GearMountSpeedScale = 1.f;

	/** Share of the top speed when going backwards on foot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Movement", meta = (ClampMin = "0", ClampMax = "1"))
	float BackwardSpeedShare = 0.6f;

	/** How fast the body turns to its facing on foot, in degrees a second. 0 turns at once. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Movement", meta = (ClampMin = "0"))
	float TurnSmoothing = 900.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Camera", meta = (ClampMin = "0", Units = "cm"))
	float MinCameraDistance = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Camera", meta = (ClampMin = "0", Units = "cm"))
	float MaxCameraDistance = 1600.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Camera", meta = (ClampMin = "0", Units = "cm"))
	float StartCameraDistance = 600.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Camera", meta = (ClampMin = "0", Units = "cm"))
	float ZoomStep = 90.f;

	/** How fast the boom reaches the wanted distance (higher is snappier). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Camera", meta = (ClampMin = "0"))
	float ZoomSmoothing = 9.f;

	/** Height of the camera's pivot above the capsule's centre, on foot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hero|Camera", meta = (Units = "cm"))
	float CameraPivotHeight = 60.f;

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Camera")
	TObjectPtr<USpringArmComponent> CameraBoom;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Camera")
	TObjectPtr<UCameraComponent> FollowCamera;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Mount")
	TObjectPtr<UBSMountComponent> MountComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Glide")
	TObjectPtr<UBSGlideComponent> GlideComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Swim")
	TObjectPtr<UBSSwimComponent> SwimComponent;

	/** The hero's part in the online game (Net/BSNetHeroComponent.h): what the other machines must know of him. It does
	 *  nothing in single player. His movement component is the online one too (Net/BSHeroMovementComponent.h). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Online")
	TObjectPtr<UBSNetHeroComponent> NetHeroComponent;

	/** His combat online (Net/BSNetUnitComponent.h): the server's unit, shown on every client. Nothing in single player. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Online")
	TObjectPtr<UBSNetUnitComponent> NetUnitComponent;

	/** His bag online (Net/BSNetBagComponent.h): the server's, shown on his own client; what shows of it, on the others. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Online")
	TObjectPtr<UBSNetBagComponent> NetBagComponent;

	/** His quests online (Net/BSNetQuestComponent.h): his book on the server, shown on his own client. Nothing in single
	 *  player. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Online")
	TObjectPtr<UBSNetQuestComponent> NetQuestComponent;

	/** His emotes (Player/BSEmoteComponent.h): the wheel on X and the chat's /dance; the server's word online. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Emotes")
	TObjectPtr<UBSEmoteComponent> EmoteComponent;

	/** What the hero carries (the game settings' ClassGear row of its class): empty until the class has a row. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Gear")
	TObjectPtr<UStaticMeshComponent> GearMainHand;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Gear")
	TObjectPtr<UStaticMeshComponent> GearOffHand;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Gear")
	TObjectPtr<UStaticMeshComponent> GearWorn;

	/** The effect of the weapon in each hand (a rare weapon's, +WeaponLooks= Effect, weapons-001), fixed to the piece; null
	 *  for a weapon with none. */
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraComponent> GearMainEffect;

	UPROPERTY(Transient)
	TObjectPtr<UNiagaraComponent> GearOffEffect;

public:
	/** Make the weapons' effects again from their looks (on, off: bs.WeaponEffects). Returns how many he shows. */
	int32 RefreshGearEffects();

	/** The body his race and sex give him now, put on again (the rows changed, a test's command). */
	void RefreshBody();

protected:
	/** A stand-in body until the hero has a mesh: a pillar with a nose that shows the facing. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Stand-in")
	TObjectPtr<UStaticMeshComponent> StandInBody;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hero|Stand-in")
	TObjectPtr<UStaticMeshComponent> StandInNose;

private:
	/** Give the hero the body the game settings name for his race and sex (or the default) and the animation class.
	 *  bPlaceMesh also sets the mesh's place on the capsule: not while he sits on a mount. */
	void ApplySettingsMesh(bool bPlaceMesh = true);

	/** Follow the class (it can change under a hero at any time) and the fight: called every frame. */
	void TickGear(float DeltaSeconds);

	/**
	 * The death fall's pieces (pig-fall-003): a piece on a hand's socket with a row in UBSGearSettings::DeathDrops leaves
	 * the hand DeathDropAt after the blow and comes to rest flat on the ground beside him over DeathDropSeconds; as he
	 * stands again it goes back to its socket (from the ground over DeathPickSeconds when he stands up beside it).
	 */
	void TickGearDrop(float DeltaSeconds);

	/** Where a piece of his comes to rest for this row: flat on the ground's real height and slope, never in it; false
	 *  when the static world under its face is missing anywhere or too uneven (then it stays in the hand). */
	bool FindDropRest(const UStaticMeshComponent* Piece, const struct FBSDeathDrop& Row, FTransform& OutRest, bool* bOutNoGround = nullptr) const;

	/** The socket the piece of a hand's slot (0 main, 1 off) belongs on now: in the hand while drawn, else stowed; None
	 *  when it is not shown. */
	FName GearSocketNow(int32 Slot) const;

	/** A piece that left his hand in the death fall: one per hand's slot (main, off). */
	struct FGearDrop
	{
		bool bDown = false;        // off the hand: on its way to its rest, or lying there
		bool bAtRest = false;      // ... and come to rest
		float Seconds = 0.f;       // since it left the hand
		FTransform From;           // in the world, as it left the hand
		FTransform Rest;           // in the world, at rest beside him
		FName Socket;              // the socket it left
		TWeakObjectPtr<class UStaticMesh> Mesh;   // the mesh that left the hand: another put on the slot meanwhile is not laid there
		float PickLeft = -1.f;     // 0 or more: on its way back into the hand, seconds left
		bool bRefused = false;     // no even place where it would lie: it stays in the hand, tried once a death
		float RetryLeft = 0.f;     // no ground under its place yet (the world still loading, an edge): seconds to the next look
		bool bNoGroundSaid = false;   // ... and that was written to the log in this death
		FTransform PickFrom;       // in the world, as it left the ground
	};
	FGearDrop GearDrops[2];

	/** Take the gear row of the id in use: give each piece its mesh, then put it in its place. */
	void ApplyGear();

	/** Put each piece on its socket: in the hand while drawn, stowed otherwise. bCarry: a piece that changes socket
	 *  is taken from the one to the other over GearCarrySeconds instead of jumping (a draw, a stow). */
	void PlaceGear(bool bCarry = false);

	/** The effect of a piece's weapon: made, kept, or taken away, and as strong as its place says (drawn or put away). */
	void SetGearEffect(TObjectPtr<UNiagaraComponent>& Effect, UStaticMeshComponent* Piece, FName ItemId);
	void ShowGearEffects();

	/** A piece's overlay (a shield's own light, +WeaponLooks= Overlay, shields-001): the look's material for the effects'
	 *  quality now, or none. */
	void SetGearOverlay(UStaticMeshComponent* Piece, FName ItemId);

	/** The effects' quality the overlays were chosen for (they are chosen again when it changes). */
	int32 GearOverlayQuality = -1;

	FName GearOverrideId;
	/** The row or the pieces he carries now, or nullptr. */
	const struct FBSClassGear* GearRow() const;
	TSharedPtr<struct FBSClassGear> GearPieces;
	FName GearIdInUse;
	bool bWeaponsDrawn = false;

	/** A draw or a stow plays: seconds until the pieces change socket (the clip's switch time). Below 0: nothing waits. */
	float GearPlaceLeft = -1.f;

	/** The draw or stow clip the pieces wait for (DrawHip, StowBack, ...). */
	FName GearClip;

	/** Seconds since that clip began, and whether it takes the main piece its own way (hero_clips.json piece_keys:
	 *  the staff over the shoulder, anim-001). Such a piece changes socket on the switch itself, when the hand is on it. */
	float GearClipTime = 0.f;
	bool bGearClipKeyed = false;
	/** PlaceGear is called on a keyed clip's switch: the main piece's carry follows the clip's keys. */
	bool bGearKeysNow = false;

	/** Why PlaceGear is called, for GearLastTake: 0 with no clip waited for, 1 on the clip's own switch, 2 the clip
	 *  gone before its switch (cut short). */
	uint8 GearPlaceWhy = 0;

	/** A keyed stow's keys have moved the piece in the hand since the clip began (before the hand lets go). */
	bool bGearStowFollowed = false;

	/** How the main piece last changed socket, for BSGearExpect take (polish-002, the judge's read): the word (keyed,
	 *  short, plain, cut or now), the clip, and how far it was from where it went: "keyed DrawBackLeft 3 deg 4.1 cm". */
	FString GearLastTake = TEXT("none - 0 deg 0.0 cm");

	/** The keys a clip takes the main piece along, or nullptr. */
	const struct FBSPieceKeys* PieceKeysOf(FName Clip) const;

	/** A piece on its way to its new socket: where it was against that socket when it left, and the seconds left.
	 *  A keyed carry (KeysClip) follows the clip's keys instead, from ClipTime on; FixRotation and FixLocation are how
	 *  far this body's hand had it from the first key when it took it, eased away over the keys. */
	struct FGearCarry
	{
		TWeakObjectPtr<UStaticMeshComponent> Piece;
		FVector FromLocation = FVector::ZeroVector;
		FQuat FromRotation = FQuat::Identity;
		FVector FromSize = FVector::OneVector;   // scale at the socket it left
		float Left = 0.f;
		FName KeysClip;
		float ClipTime = 0.f;
		float KeysFrom = 0.f;
		FQuat FixRotation = FQuat::Identity;
		FVector FixLocation = FVector::ZeroVector;
		/** The frame it was made in (GFrameCounter), where it already is: TickGear moves it from the next frame on, or
		 *  its clip time would count that frame twice (the draw's time already has). */
		uint64 MadeFrame = 0;
	};
	TArray<FGearCarry> GearCarries;
	float GearRunShare = 0.f;
	/** 0 to GearRunMost: how far the stowed pieces are to their run places now (the share, eased). */
	float GearRunApplied = 0.f;
	/** 0 to 1: how far the saddle's turn (GearRideTilt) is applied now, and that eased. */
	float GearRideShare = 0.f;
	float GearRideApplied = 0.f;
	/** His body's turn of the piece in his right hand while he is dead (FBSHeroBody::FallGrip), identity for none; and
	 *  0 to 1, how far it is turned now (GearFallShare moves at 1 / GearFallSeconds, GearFallApplied is that eased). */
	FQuat GearFallGrip = FQuat::Identity;
	float BodyGearScale = 1.f;
	float GearFallShare = 0.f;
	float GearFallApplied = 0.f;
	/**
	 * A stowed piece's run place on this body, found when its socket, the body or the cloak changes, not every frame.
	 * One per slot (main hand, off hand, worn), kept for good: a slot's component made again reuses its entry.
	 */
	struct FGearRunFit
	{
		TWeakObjectPtr<UStaticMeshComponent> Piece;
		TWeakObjectPtr<UObject> Body;
		FName Stow;
		FName Run;            // None: no twin on this body, or a twin without its stow socket
		bool bKnown = false;
		bool bOneBone = false;
		FTransform There;     // the twin seen from the stow socket (the sockets' own, when both are on one bone)
		bool bCloak = false;  // he wore a cloak that shows on this body when the fit was found
		bool bOver = false;   // ... and the body has "<stow>Cloak": the piece sits Over that, its run place with it
		FTransform Over;      // "<stow>Cloak" seen from the stow socket
		FName Jacket;         // the jacket's fit when the fit was found ("Ord2"); with no cloak, "<stow><Jacket>" is Over
		TWeakObjectPtr<UObject> Mesh;   // the piece's mesh when the fit was found: another weapon on the same socket has its own shift
		FVector Own = FVector::ZeroVector;   // the weapon's own shift off its stowed socket (FBSGearPiece::StowedOffset)
		FVector Ride = FVector::ZeroVector;  // ... and more of it in the saddle (FBSWeaponLook::StowedRideOffset)
		FVector BaseSize = FVector::OneVector; // scale before fitting the lower rim, part of the cache key
		FVector Size = FVector::OneVector;     // final scale at this socket
		bool bMeasured = false;               // Over is the complete rest transform, There the run delta
		float HipTurn = 0.f;   // a stowed dagger shows part of its broad side
		float Roll = 0.f;     // a shield's own turn about its face in the hand (FBSWeaponLook::DrawnRoll), degrees
		bool bRightHand = false;   // the main hand's piece in his right hand (Gear_HandR): it turns in the grip while he is dead (GearFallGrip)
		TWeakObjectPtr<UObject> With;   // the main hand's mesh on the back when the fit was found (another piece): the quiver lies over that bow
		int32 CarryStamp = -1; // FBSBackCarry::Stamp when the fit was found: the table read again or the switch changed finds it again
		FTransform Carry;     // over a worn cloak on one of the modular bodies: the turn and move onto the cloth (FBSBackCarry), else none
	};
	FGearRunFit GearRunFits[3];
	int32 GearSlotOf(const UStaticMeshComponent* Piece) const;
	const FGearRunFit& GearRunFitOf(UStaticMeshComponent* Piece, bool* bOutFresh = nullptr);
	/** Where a piece at rest goes on its socket now; bFallTurn false leaves out the turn in the grip while he is dead
	 *  (GearFallGrip), for BSGearExpect fall to measure the turn the piece really has. */
	FTransform GearRunPlace(const FGearRunFit& Fit, bool bFallTurn = true) const;
	/** A piece's size on its socket (FGearRunFit::Size); written only when it differs. */
	static void SizeGear(UStaticMeshComponent* Piece, const FVector& Size);
	/** What he wears (made at BeginPlay if he has none): a worn cloak sends the stowed shield to its place over it. */
	TWeakObjectPtr<class UBSWornComponent> GearWornLook;
	bool bFightDrew = false;
	float SheatheLeft = 0.f;
	float GearCombatLookLeft = 0.f;
	TWeakObjectPtr<UBSCombatComponent> GearCombat;

	float StrideScale = 1.f;

	/**
	 * The race and sex the body was last chosen for (ApplySettingsMesh). SetIdentity chooses again when the new identity
	 * differs from these, not from the identity it replaces: a hero's own client could have its identity written in
	 * between, and kept the first row's body (armour-swap-001, online_basic in two windows).
	 */
	FName BodyRaceAsked;
	bool bBodyFemaleAsked = false;
	bool bBodyAsked = false;

	float FacingYaw = 0.f;
	float TurnRate = 0.f;
	/** Online, a hero another machine moves: his yaw of the last frame, to read the turn's rate off what the network brings. */
	float NetLastYaw = 0.f;
	bool bNetYawKnown = false;
	float WantedCameraDistance = 600.f;
	float WantedPivotHeight = 60.f;
	float CameraDistanceScale = 1.f;
	/** The glide's wider view (SetCameraStretch): on top of the mount's scale and rise. A field of view of 0 is the camera's own. */
	float CameraStretchScale = 1.f;
	float CameraStretchRise = 0.f;
	float CameraStretchFieldOfView = 0.f;
	float OwnFieldOfView = 80.f;
	bool bSteeredByFacing = false;
	bool bSeatLocked = false;
	float SeatYaw = 0.f;
	FVector2D MoveIntent = FVector2D::ZeroVector;
	FVector LookAtPoint = FVector::ZeroVector;
	bool bHasLookAt = false;
};
