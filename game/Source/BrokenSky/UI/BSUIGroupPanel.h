#pragma once

#include "CoreMinimal.h"
#include "BSNetPartyComponent.h"
#include "BSUIPressMark.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSUIGroupPanel.generated.h"

class APlayerState;
class UBSUISubsystem;
struct FBSUIGroup;

/** What a row of the menu on a player does. */
enum class EBSUIGroupAct : uint8
{
	/** The row only says something. */
	None = 0,
	Invite,
	Join,
	Remove,
	Leave,
	Trade,
	GuildInvite,
};

/** One row of the menu. */
struct FBSUIGroupRow
{
	EBSUIGroupAct Act = EBSUIGroupAct::None;
	FString Text;
};

/** The menu on one player: open at a point of the desktop, until a row is chosen or a click goes elsewhere. */
struct FBSUIGroupMenu
{
	bool bOpen = false;
	double OpenedAt = 0.0;
	FVector2f Absolute = FVector2f::ZeroVector;
	/** Whom it is about: his name, what the second line says of him, and his hero while this window has it. */
	FString Name;
	FString About;
	TWeakObjectPtr<AActor> Hero;
	/** The own group's number when it opened (0: none), and the member's player: what "leave" and "remove" mean. */
	int32 Group = 0;
	TWeakObjectPtr<const APlayerState> Player;
	TArray<FBSUIGroupRow> Rows;
	/** On a hero in the world or the target, or on a member's frame: what can be asked of him can change, or he can go,
	 *  while it is open. (Neither: on the player's own frame.) */
	bool bOnHero = false;
	bool bOnMember = false;
	/** Which menu this is: a press on the rows of the one before it, still in the picture, picks nothing of this one. */
	int32 Serial = 0;
};

/**
 * The player's side of a group of real players, on a client joined to a server only; single player
 * has none of it. The rules are the server's (Party/BSPartySubsystem.h): here is what the player clicks and sees.
 *
 *  - A right click on another player's figure, on his frame or portrait, or on a member's frame opens a menu with what
 *    can be asked of him now: "Invite to group", "Join group" (he leads one), "Remove from group" (this player leads it).
 *    On the player's own frame: "Leave group". Drawn by SBSGroupMenu (SBSHudGroup.cpp).
 *  - Who invites him, or asks to be let in, waits in a window in the middle of the screen with Accept and Decline, one
 *    after another, the oldest first (SBSGroupAsk).
 */
UCLASS()
class BROKENSKY_API UBSUIGroupPanel : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	static UBSUIGroupPanel* Get(const UObject* WorldContext);

	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	/** Is this window a client's that is joined to a server (else there is nothing to ask and nobody to ask it of)? */
	bool IsOnline() const;

	// ---------------------------------------------------------------- the menu

	/** The menu on that hero (another player's, or the AI player's who may fill a place). False: he is no player. */
	bool OpenOnHero(AActor* Hero, const FVector2f& Absolute);

	/** The menu on that member of the own group (an index into the interface's frames), wherever he is. */
	bool OpenOnMember(int32 Frame, const FVector2f& Absolute);

	/** The menu on the own frame: "Leave group". False: he is in no group. */
	bool OpenOnSelf(const FVector2f& Absolute);

	void CloseMenu();
	/** The menu opened or closed: the interface takes its Escape key, or gives it back, at once (UBSUISubsystem::UpdateParty). */
	TFunction<void()> MenuChanged;
	bool IsMenuOpen() const { return Menu.bOpen; }
	const FBSUIGroupMenu& GetMenu() const { return Menu; }

	/** The menu's layer had a press. Its own: on the menu, also on a row that can't be chosen, or beside it to close it. The
	 *  second press of that double click is nobody's then, whatever the menu has become. */
	void NoteMenuPress(bool bOwn);
	/** Since the last press was the menu's own, by the real clock; long, if it was another's. */
	double SecondsSinceMenuPress() const { return MenuPress.Seconds(); }
	/** The menu's own press was within so many seconds (FBSUIPressMark::Within). */
	bool MenuPressWithin(double Most) const { return MenuPress.Within(Most); }
	/** The window took a press: its place stays as long after it as after the last frame with a question. */
	void NoteAskPress() { CallSeen.Note(); }

	/** The menu's layer is there: while it is open, and for the machine's double click time after a press of its own (FBSUIPressMark; the second press of that
	 *  double click is not the world's, also if the menu has closed by itself between the two). */
	bool HoldsMenu() const;

	/** A row is chosen: the server is asked, and the menu closes. False: that row asks nothing. */
	bool Pick(int32 Row);

	// ---------------------------------------------------------------- the right button

	/** The right button went down on the world at this pixel of the picture: who is under it now is the one he means, even
	 *  if the figure has moved on when the button is let go. */
	void NotePress(const FVector2D& Pixel);

	/** It was a click: the menu on the player it was made on. False: it was made on no player, and is the others'. */
	bool ClickWorld(const FVector2D& Pixel);

	/** The right button on a part of the interface: the menu, if it is a player's frame or portrait (the target's, the own
	 *  one, a member's) and the point lies on it. */
	bool ClickPart(FName Part, const FBSUIGroup& Group, const FVector2f& Local, const FVector2f& Absolute);

	/** The player whose figure, his mount with it, is under this pixel of the picture: the nearest one the camera sees. */
	AActor* HeroAt(const FVector2D& Pixel) const;

	// ---------------------------------------------------------------- the window in the middle

	/** Once a frame, before anything is drawn (UBSUISubsystem::UpdateParty): who waits for an answer, and whether what the
	 *  open menu offers still stands. ClassName: a class's id in words. */
	void Look(TFunctionRef<FString(FName)> ClassName);

	/** Who waits for an answer, the oldest of them, as this frame saw it. */
	bool HasCall() const { return bCall; }
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	bool bDragTestCall = false;
#endif
	const FBSNetPartyCall* GetCall() const { return bCall ? &Call : nullptr; }
	/** The window's place takes the mouse: while somebody waits, and for the machine's double click time after (FBSUIPressMark). */
	bool HoldsAsk() const;
	/** His class, in words. */
	const FString& GetCallClass() const { return CallClass; }

	/** Accept or Decline on the one of that number. */
	void Answer(int32 Number, bool bAccept);

	/** Where the last frame drew the menu's rows and the window's two buttons, in the desktop's pixels: the tests click there. */
	mutable TArray<FBox2f> DrawnRows;
	/** Which question that window shows, and whether its buttons answer already. */
	mutable int32 DrawnNumber = 0;
	mutable bool bDrawnReady = false;
	mutable FBox2f DrawnButtons[2] = { FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector), FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector) };

	/** The own group's members who are not here himself, with their places (the maps' marks). */
	void GetMemberPlaces(TArray<FVector, TInlineAllocator<8>>& Out) const;

private:
	UBSUISubsystem* GetInterface() const;
	void Open(const FVector2f& Absolute);
	/** The line under his own name: does he lead the group? */
	FString AboutSelf() const;
	/** What can be asked of that hero now, or why nothing can. False: he is no player. */
	bool RowsOn(const AActor* Hero, TArray<FBSUIGroupRow>& Out) const;
	void RowsOnMember(const FBSNetPartyMember& Member, TArray<FBSUIGroupRow>& Out) const;
	/** What the open menu offers now. False: nothing any more, he has gone or left the group. */
	bool RowsNow(TArray<FBSUIGroupRow>& Out) const;

	FBSUIGroupMenu Menu;
	TWeakObjectPtr<AActor> Pressed;
	/** The press was on a player, also if he has gone since. */
	bool bPressedPlayer = false;
	int32 LastSerial = 0;
	FBSUIPressMark MenuPress;
	/** The last frame that had somebody waiting for an answer. */
	FBSUIPressMark CallSeen;
	bool bCall = false;
	FBSNetPartyCall Call;
	FString CallClass;
};

/** Which of the group's frames is at this point of their widget (SBSHudParty.cpp); INDEX_NONE: none. */
int32 BSUIPartyFrameAt(UBSUISubsystem& Interface, const FBSUIGroup& Group, const FVector2f& Local);
