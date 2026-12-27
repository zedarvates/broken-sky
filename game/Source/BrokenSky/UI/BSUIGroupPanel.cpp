// The player's side of a group of real players: the menu of a right click on a player, and the answers to who invites or
// asks to be let in (BSUIGroupPanel.h). The widgets are SBSHudGroup.cpp's; the group's frames, its lines in the chat and
// /invite are BSUIParty.cpp's; the rules are the server's (Party/BSPartySubsystem.h).

#include "BSUIGroupPanel.h"
#include "Net/BSOdycerIsolation.h"
#include "BSBodyTop.h"
#include "BSMountComponent.h"
#include "BSNet.h"
#include "BSNetGuild.h"
#include "BSNetP2PTrade.h"
#include "BSPartySubsystem.h"
#include "BSPlayerState.h"
#include "BSText.h"
#include "BSUIProjector.h"
#include "BSUISettings.h"
#include "BSUISubsystem.h"
#include "BrokenSky.h"
#include "Camera/PlayerCameraManager.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "SBSHud.h"

namespace
{
	/** So long after a click on the menu or on the window their place still takes the mouse, though nothing is drawn there: the
	 *  second press of a double click is not meant for the world (the machine's own time for it, FBSUIPressMark). */
	double GroupHoldSeconds() { return FBSUIPressMark::DoubleClickSeconds(); }
}

UBSUIGroupPanel* UBSUIGroupPanel::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSUIGroupPanel>() : nullptr;
}

bool UBSUIGroupPanel::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

bool UBSUIGroupPanel::IsOnline() const
{
	return FBSNet::IsJoinedClient(GetWorld());
}

UBSUISubsystem* UBSUIGroupPanel::GetInterface() const
{
	return UBSUISubsystem::Get(this);
}

// -------------------------------------------------------------------------------------------------------- the menu

void UBSUIGroupPanel::Open(const FVector2f& Absolute)
{
	UBSUISubsystem* Interface = GetInterface();
	Menu.bOpen = true;
	MenuPress.Clear();      // (the press that opened it was no menu's: the next double click beside it is whole)
	Menu.Serial = ++LastSerial;
	Menu.Absolute = Absolute;
	Menu.OpenedAt = Interface ? Interface->GetModel().Now : 0.0;
	const FBSNetPartyState* Party = UBSPartySubsystem::LocalParty(GetWorld());
	Menu.Group = Party ? Party->Party : 0;
	if (MenuChanged)
	{
		MenuChanged();
	}
	if (Interface)
	{
		Interface->PlaySound(TEXT("click"));
	}
	FString Says;
	for (const FBSUIGroupRow& Row : Menu.Rows)
	{
		Says += (Says.IsEmpty() ? TEXT("") : TEXT(" | ")) + Row.Text;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the menu on %s: %s"), *Menu.Name, *Says);
}

bool UBSUIGroupPanel::OpenOnHero(AActor* Hero, const FVector2f& Absolute)
{
	UBSUISubsystem* Interface = GetInterface();
	if (!IsOnline() || !Interface || !Hero)
	{
		return false;
	}
	if (Hero == Interface->GetHero())
	{
		return OpenOnSelf(Absolute);
	}
	TArray<FBSUIGroupRow> Rows;
	if (!RowsOn(Hero, Rows))
	{
		return false;
	}
	FBSUIUnitState Unit;
	if (!Interface->ReadUnit(Hero, Unit))
	{
		return false;
	}
	Menu = FBSUIGroupMenu();
	const APawn* Body = Cast<APawn>(Hero);      // Cast kept: the engine's own class
	Menu.Hero = Hero;
	Menu.Player = Body ? Body->GetPlayerState() : nullptr;
	Menu.bOnHero = true;
	Menu.Name = Unit.Name;
	Menu.About = BSFMT("Level {Level} {Class}", { TEXT("Level"), Unit.Level }, { TEXT("Class"), Unit.ClassName });
	Menu.Rows = MoveTemp(Rows);
	Open(Absolute);
	return true;
}

bool UBSUIGroupPanel::RowsOn(const AActor* Hero, TArray<FBSUIGroupRow>& Out) const
{
	const FBSPartyMenu May = UBSPartySubsystem::MenuOf(GetWorld(), Hero);
	if (!May.bPlayer)
	{
		return false;
	}
	if (May.bMayInvite)
	{
		Out.Add({ EBSUIGroupAct::Invite, BSLOC("Invite to group") });
	}
	if (May.bMayAskToJoin)
	{
		Out.Add({ EBSUIGroupAct::Join, BSLOC("Join group") });
	}
	if (May.bMayRemove)
	{
		Out.Add({ EBSUIGroupAct::Remove, BSLOC("Remove from group") });
	}
	if (UBSP2PTradeSubsystem::Get(this))
	{
		Out.Add({ EBSUIGroupAct::Trade, BSLOC("Trade") });
	}
	if (const UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(this); Guilds && Guilds->CanInviteFromClient())
	{
		Out.Add({ EBSUIGroupAct::GuildInvite, BSLOC("Invite to guild") });
	}
	if (Out.IsEmpty())
	{
		// Nothing can be asked of him now: the menu says why, so that the click is not a riddle.
		const APawn* Body = Cast<APawn>(Hero);      // Cast kept: the engine's own class
		const ABSPlayerState* His = Body ? Body->GetPlayerState<ABSPlayerState>() : nullptr;
		const bool bElsewhere = His && His->GetGroupPart() != EBSPartyPart::None;
		Out.Add({ EBSUIGroupAct::None, May.bMine ? BSLOC("In your group") : bElsewhere ? BSLOC("In another group")
			: UBSPartySubsystem::LeadsHere(GetWorld()) ? BSLOC("Your group is full.") : BSLOC("Only the group's leader can invite.") });
	}
	return true;
}

void UBSUIGroupPanel::RowsOnMember(const FBSNetPartyMember& Member, TArray<FBSUIGroupRow>& Out) const
{
	const bool bRemove = UBSPartySubsystem::MenuOf(GetWorld(), Member).bMayRemove;
	Out.Add({ bRemove ? EBSUIGroupAct::Remove : EBSUIGroupAct::None, bRemove ? BSLOC("Remove from group") : BSLOC("In your group") });
	if (UBSP2PTradeSubsystem::Get(this))
	{
		Out.Add({ EBSUIGroupAct::Trade, BSLOC("Trade") });
	}
	if (const UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(this); Guilds && Guilds->CanInviteFromClient())
	{
		Out.Add({ EBSUIGroupAct::GuildInvite, BSLOC("Invite to guild") });
	}
}

bool UBSUIGroupPanel::RowsNow(TArray<FBSUIGroupRow>& Out) const
{
	if (Menu.bOnHero)
	{
		return Menu.Hero.IsValid() && RowsOn(Menu.Hero.Get(), Out);
	}
	if (Menu.bOnMember)
	{
		const FBSNetPartyState* Party = UBSPartySubsystem::LocalParty(GetWorld());
		const FBSNetPartyMember* Member = Party ? Party->Members.FindByPredicate([this](const FBSNetPartyMember& Each) { return Each.Name == Menu.Name; }) : nullptr;
		if (Member)
		{
			RowsOnMember(*Member, Out);
		}
		return Member != nullptr;
	}
	return false;
}

bool UBSUIGroupPanel::OpenOnMember(int32 Frame, const FVector2f& Absolute)
{
	UBSUISubsystem* Interface = GetInterface();
	const FBSNetPartyState* Party = IsOnline() ? UBSPartySubsystem::LocalParty(GetWorld()) : nullptr;
	if (!Interface || !Party || !Interface->GetModel().Party.IsValidIndex(Frame))
	{
		return false;
	}
	const FBSUIPartyMember& Shown = Interface->GetModel().Party[Frame];
	// (Found by his name, which is one hero's alone on a server: the order can have changed since the frames were drawn.)
	const FBSNetPartyMember* Member = Party->Members.FindByPredicate([&Shown](const FBSNetPartyMember& Each) { return Each.Name == Shown.Unit.Name; });
	if (!Member)
	{
		return false;
	}
	Menu = FBSUIGroupMenu();
	Menu.Hero = Shown.Body;
	Menu.Player = Member->Player;
	Menu.bOnMember = true;
	Menu.Name = Shown.Unit.Name;
	Menu.About = BSFMT("Level {Level} {Class}", { TEXT("Level"), Shown.Unit.Level }, { TEXT("Class"), Shown.Unit.ClassName });
	RowsOnMember(*Member, Menu.Rows);
	Open(Absolute);
	return true;
}

bool UBSUIGroupPanel::OpenOnSelf(const FVector2f& Absolute)
{
	UBSUISubsystem* Interface = GetInterface();
	if (!Interface || !IsOnline() || !UBSPartySubsystem::LocalParty(GetWorld()))
	{
		return false;
	}
	const FBSUIUnitState& Unit = Interface->GetModel().Player;
	Menu = FBSUIGroupMenu();
	Menu.Hero = Interface->GetHero();
	Menu.Name = Unit.Name;
	Menu.About = AboutSelf();
	Menu.Rows.Add({ EBSUIGroupAct::Leave, BSLOC("Leave group") });
	Open(Absolute);
	return true;
}

FString UBSUIGroupPanel::AboutSelf() const
{
	return UBSPartySubsystem::LeadsHere(GetWorld()) ? BSLOC("You lead your group") : BSLOC("In your group");
}

void UBSUIGroupPanel::CloseMenu()
{
	const bool bWas = Menu.bOpen;
	Menu.bOpen = false;
	if (bWas && MenuChanged)
	{
		MenuChanged();
	}
}

void UBSUIGroupPanel::NoteMenuPress(bool bOwn)
{
	if (bOwn)
	{
		MenuPress.Note();
	}
	else
	{
		MenuPress.Clear();
	}
}

bool UBSUIGroupPanel::HoldsMenu() const
{
	return Menu.bOpen || MenuPress.Within(GroupHoldSeconds());
}

bool UBSUIGroupPanel::HoldsAsk() const
{
	return bCall || CallSeen.Within(GroupHoldSeconds());
}

bool UBSUIGroupPanel::Pick(int32 Row)
{
	UBSPartySubsystem* Parties = UBSPartySubsystem::Get(this);
	if (!Menu.bOpen || !Parties || !Menu.Rows.IsValidIndex(Row) || Menu.Rows[Row].Act == EBSUIGroupAct::None)
	{
		return false;
	}
	const EBSUIGroupAct Act = Menu.Rows[Row].Act;
	AActor* Hero = Menu.Hero.Get();
	CloseMenu();
	if (UBSUISubsystem* Interface = GetInterface())
	{
		Interface->PlaySound(TEXT("click"));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the menu on %s: row %d is chosen"), *Menu.Name, Row + 1);
	// What may be asked can have changed since the menu opened: the server judges it, and says why not.
	switch (Act)
	{
	case EBSUIGroupAct::Invite:
		Parties->SendInvite(Hero, Hero ? FString() : Menu.Name);
		return true;
	case EBSUIGroupAct::Join:
		Parties->SendJoin(Hero, Hero ? FString() : Menu.Name);
		return true;
	case EBSUIGroupAct::Remove:
	case EBSUIGroupAct::Leave:
	{
		// Of the group the menu was opened on, and of nobody else who is in it by now.
		const FBSNetPartyState* Party = UBSPartySubsystem::LocalParty(GetWorld());
		if (!Party || Party->Party != Menu.Group)
		{
			return false;
		}
		if (Act == EBSUIGroupAct::Leave)
		{
			Parties->SendLeave();
			return true;
		}
		const FBSNetPartyMember* Member = Party->Members.FindByPredicate([this](const FBSNetPartyMember& Each)
		{
			return Each.Name == Menu.Name && (Menu.Player.IsExplicitlyNull() || !Each.Player || Each.Player == Menu.Player.Get());
		});
		if (Member)
		{
			Parties->SendRemove(*Member);
		}
		return Member != nullptr;
	}
	case EBSUIGroupAct::Trade:
		if (UBSP2PTradeSubsystem* P2P = UBSP2PTradeSubsystem::Get(this))
		{
			P2P->SendInvite(Menu.Name);
			return true;
		}
		return false;
	case EBSUIGroupAct::GuildInvite:
		if (UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(this))
		{
			Guilds->SendInvite(Menu.Name);
			return true;
		}
		return false;
	default:
		return false;
	}
}

// -------------------------------------------------------------------------------------------------------- the right button

void UBSUIGroupPanel::NotePress(const FVector2D& Pixel)
{
	Pressed = IsOnline() ? HeroAt(Pixel) : nullptr;
	bPressedPlayer = Pressed.IsValid();
	if (IsOnline() && UBSUISettings::Get()->bDebugLog)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: the right button went down at %.0f, %.0f on %s"), Pixel.X, Pixel.Y, Pressed.IsValid() ? *Pressed->GetName() : TEXT("no player"));
	}
}

bool UBSUIGroupPanel::ClickWorld(const FVector2D& Pixel)
{
	const UBSUISubsystem* Interface = GetInterface();
	const TSharedPtr<SBSHudRoot> Root = Interface ? Interface->GetRoot() : nullptr;
	AActor* Hero = Pressed.Get();
	const bool bOnPlayer = bPressedPlayer;
	Pressed.Reset();
	bPressedPlayer = false;
	if (!IsOnline() || !bOnPlayer)
	{
		return false;
	}
	// (A player who has gone between the press and the release: the click was meant for him, not for who stands behind.)
	if (Hero && Root.IsValid() && !Interface->GetModel().bTitle)
	{
		OpenOnHero(Hero, Root->PictureToAbsolute(FVector2f(Pixel)));
	}
	return true;
}

bool UBSUIGroupPanel::ClickPart(FName Part, const FBSUIGroup& Group, const FVector2f& Local, const FVector2f& Absolute)
{
	static const FName Own(TEXT("player"));
	static const FName Target(TEXT("target"));
	static const FName Members(TEXT("party"));
	UBSUISubsystem* Interface = GetInterface();
	if (!Interface || !IsOnline())
	{
		return false;
	}
	if (Part == Own || Part == Target)
	{
		// On the frame's plate, or on the round portrait that stands out beside it.
		static const FName Plate(TEXT("plate"));
		static const FName Ring(TEXT("ring"));
		if (!Group.Part(Plate).IsInside(Local) && !Group.Part(Ring).IsInside(Local))
		{
			return false;
		}
	}
	if (Part == Own)
	{
		return OpenOnSelf(Absolute);
	}
	if (Part == Target)
	{
		return OpenOnHero(Interface->GetTarget(), Absolute);
	}
	return Part == Members && OpenOnMember(BSUIPartyFrameAt(*Interface, Group, Local), Absolute);
}

AActor* UBSUIGroupPanel::HeroAt(const FVector2D& Pixel) const
{
	const UWorld* World = GetWorld();
	const UBSUISubsystem* Interface = GetInterface();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (!Interface || !Controller || !Controller->PlayerCameraManager)
	{
		return nullptr;
	}
	const AActor* Own = Interface->GetHero();
	const FVector Eye = Controller->PlayerCameraManager->GetCameraLocation();
	const double Reach = FMath::Square(static_cast<double>(UBSUISettings::Get()->CursorHoverRange));
	const FBSUIProjector Project(Controller);
	FVector Origin;
	FVector Direction;
	if (!Controller->DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Origin, Direction))
	{
		return nullptr;
	}
	AActor* Found = nullptr;
	double Best = Reach;
	double FoundNear = 0.0;      // (how far along the pointer's ray his body begins)
	for (TActorIterator<ACharacter> It(World); It; ++It)
	{
		ACharacter* Body = *It;
		if (Body == Own || Body->IsHidden())
		{
			continue;
		}
		const double Far = FVector::DistSquared(Body->GetActorLocation(), Eye);
		if (Far >= Best)
		{
			continue;
		}
		// His figure in the picture: from his feet (his mount's) to the top of his head, and as wide as a body is.
		const FVector Middle = Body->GetActorLocation();
		const double Half = Body->GetSimpleCollisionHalfHeight();
		double Top = Middle.Z + Half;
		FBSBodyTop::Now(Body, Top);
		FVector2D Feet;
		FVector2D Head;
		if (!Project.ToScreen(FVector(Middle.X, Middle.Y, Middle.Z - Half), Feet) || !Project.ToScreen(FVector(Middle.X, Middle.Y, Top), Head))
		{
			continue;
		}
		const UBSMountComponent* Mount = Body->FindComponentByClass<UBSMountComponent>();
		const double Height = FMath::Max(FMath::Abs(Feet.Y - Head.Y), 12.0);
		const double Wide = Height * (Mount && Mount->IsMounted() ? 0.5 : 0.28);
		const double MiddleX = (Feet.X + Head.X) * 0.5;
		if (FMath::Abs(Pixel.X - MiddleX) > Wide || Pixel.Y < FMath::Min(Feet.Y, Head.Y) - Height * 0.06 || Pixel.Y > FMath::Max(Feet.Y, Head.Y) + Height * 0.06)
		{
			continue;
		}
		// What is clicked is he, and not a wall or a hill before him: nothing of the world stands under the pointer before his
		// body begins. (What hides him is what hides his name plate: SBSHudPlates asks for the same things.)
		// (A round body: a man's width, or his mount's. At its edge the ray meets it later than in its middle. A hand's breadth
		// is given for the ground at his feet.)
		const double Beside = FVector::DotProduct(Middle - Origin, Direction);
		const double Round = FMath::Square(Body->GetSimpleCollisionRadius() + (Mount && Mount->IsMounted() ? 60.0 : 0.0));
		const double Near = FMath::Max(Beside - FMath::Sqrt(FMath::Max(Round - FVector::DistSquared2D(Origin + Direction * Beside, Middle), 0.0)) - 15.0, 0.0);
		FCollisionQueryParams Params(SCENE_QUERY_STAT(BSUIGroupFigure), false, Own);
		Params.AddIgnoredActor(Body);
		if (World->LineTraceTestByObjectType(Origin, Origin + Direction * Near, FCollisionObjectQueryParams(ECC_WorldStatic), Params))
		{
			continue;
		}
		if (!UBSPartySubsystem::MenuOf(World, Body).bPlayer)
		{
			continue;
		}
		Best = Far;
		Found = Body;
		FoundNear = Near;
	}
	// Somebody else who stands before him (a person, a creature) has the click.
	if (Found)
	{
		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(BSUIGroupFigure), false, Own);
		if (World->LineTraceSingleByObjectType(Hit, Origin, Origin + Direction * FoundNear, FCollisionObjectQueryParams(ECC_Pawn), Params) && Hit.GetActor() != Found)
		{
			return nullptr;
		}
	}
	return Found;
}

// -------------------------------------------------------------------------------------------------------- the window in the middle

void UBSUIGroupPanel::Look(TFunctionRef<FString(FName)> ClassName)
{
	const bool bHad = bCall;
	const int32 Before = Call.Number;
	const bool bOnline = IsOnline();
	const UBSPartySubsystem* Parties = bOnline ? UBSPartySubsystem::Get(this) : nullptr;
	TArray<FBSNetPartyCall> Calls = Parties ? Parties->GetCalls() : TArray<FBSNetPartyCall>();
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (bDragTestCall && !bOnline)
	{
		auto& Sample = Calls.AddDefaulted_GetRef();
		Sample.Number = 1;
		Sample.Name = TEXT("Local preview");
	}
#endif
	bCall = !Calls.IsEmpty();
	const UBSUISubsystem* Interface = GetInterface();
	if (bCall)
	{
		CallSeen.Note();
	}
	if (bCall && (!bHad || Before != Calls[0].Number))
	{
		Call = Calls[0];
		CallClass = ClassName(Call.ClassId);
	}
	if (Menu.bOpen)
	{
		// He has come to another group, or out of his: what the menu offers is of before. And the map, the game's menu or the
		// settings opened by a key lie over it: the next Escape is theirs.
		static const FName MenuPart(TEXT("group_menu"));
		const FBSNetPartyState* Party = bOnline ? UBSPartySubsystem::LocalParty(GetWorld()) : nullptr;
		if (!bOnline || Menu.Group != (Party ? Party->Party : 0) || !Interface || !Interface->IsPartVisible(MenuPart) || Interface->GetModel().bMenuOpen || Interface->GetModel().bSettingsOpen)
		{
			CloseMenu();
			return;
		}
		// He has gone, or left this group: the menu goes too. What can be asked of him has changed (he has found a group, his
		// own has ended), or why nothing can: the rows say so.
		// (On the player's own frame only the group counts, and that was looked at above. He can have come to lead it.)
		if (!Menu.bOnHero && !Menu.bOnMember)
		{
			Menu.About = AboutSelf();
			return;
		}
		TArray<FBSUIGroupRow> Rows;
		if (!RowsNow(Rows))
		{
			CloseMenu();
			return;
		}
		bool bSame = Rows.Num() == Menu.Rows.Num();
		for (int32 Index = 0; bSame && Index < Rows.Num(); ++Index)
		{
			bSame = Rows[Index].Act == Menu.Rows[Index].Act && Rows[Index].Text == Menu.Rows[Index].Text;
		}
		if (!bSame)
		{
			Menu.Rows = MoveTemp(Rows);
			Menu.Serial = ++LastSerial;
		}
	}
}

void UBSUIGroupPanel::Answer(int32 Number, bool bAccept)
{
	UBSPartySubsystem* Parties = UBSPartySubsystem::Get(this);
	if (!Parties)
	{
		return;
	}
	const bool bSent = Parties->SendAnswer(Number, bAccept);
	// (The next one shows from the next frame on.)
	bCall = bCall && Call.Number != Number;
	UE_LOG(LogBrokenSky, Display, TEXT("Interface: the group's question %d: %s%s"), Number, bAccept ? TEXT("accepted") : TEXT("declined"), bSent ? TEXT("") : TEXT(" (it waits no longer)"));
}

void UBSUIGroupPanel::GetMemberPlaces(TArray<FVector, TInlineAllocator<8>>& Out) const
{
	Out.Reset();
	const UWorld* World = GetWorld();
	const FBSNetPartyState* Party = IsOnline() ? UBSPartySubsystem::LocalParty(World) : nullptr;
	if (!Party)
	{
		return;
	}
	for (const FBSNetPartyMember& Member : Party->Members)
	{
		FVector Place;
		if (!UBSPartySubsystem::IsSelf(World, Member) && UBSPartySubsystem::WhereIs(Member, Place))
		{
			Out.Add(Place);
		}
	}
}
