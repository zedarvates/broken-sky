#include "BSOdycerMode.h"
#include "BSNetCall.h"
#include "BSText.h"
#include "Core/BSGameSettings.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraComponent.h"
#include "Engine/GameViewportClient.h"
#include "UI/BSProfessions.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Materials/MaterialInterface.h"
#include "Engine/PointLight.h"
#include "Components/PointLightComponent.h"

// The buttons only record a choice. TickCrypt checks the current party, target and
// server position again before sending anything. A stale widget owns no game object.
void FBSOdycerDawn::Prompt(APlayerController& PC, const FString& TitleText, const FString& Body, const FString& Confirm, bool Fr)
{
	auto* View = PC.GetWorld()->GetGameViewport();
	if (!View || Dialog) return;
	Answer = MakeShared<int32>(0);
	const auto Choice = Answer;
	const auto Text = [](const FString& S) { return FText::FromString(S); };
	const FLinearColor Gold(.98f, .72f, .32f);
	Dialog = SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
	[
		SNew(SBox).WidthOverride(420.f)
		[
			SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Gold).Padding(2)
			[
				SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(FLinearColor(.015f,.028f,.055f,.98f)).Padding(22)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[ SNew(STextBlock).Text(Text(TitleText)).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",17)) ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,20)
					[ SNew(STextBlock).Text(Text(Body)).ColorAndOpacity(FLinearColor::White).WrapTextAt(358.f) ]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().Padding(0,0,5,0)
						[ SNew(SButton).HAlign(HAlign_Center).ContentPadding(8).Text(Text(Confirm))
						  .OnClicked_Lambda([Choice](){ *Choice=1; return FReply::Handled(); }) ]
						+ SHorizontalBox::Slot().Padding(5,0,0,0)
						[ SNew(SButton).HAlign(HAlign_Center).ContentPadding(8).Text(Text(Fr ? TEXT("Annuler [N]") : TEXT("Cancel [N]")))
						  .OnClicked_Lambda([Choice](){ *Choice=-1; return FReply::Handled(); }) ]
					]
				]
			]
		]
	];
	bHadCursor = PC.bShowMouseCursor;
	PC.SetShowMouseCursor(true);
	PC.SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
	View->AddViewportWidgetContent(Dialog.ToSharedRef(), 150);
}

void FBSOdycerDawn::Close(APlayerController& PC)
{
	if (!Dialog) return;
	if (auto* View=PC.GetWorld()->GetGameViewport()) View->RemoveViewportWidgetContent(Dialog.ToSharedRef());
	Dialog.Reset();
	Answer.Reset();
	PC.SetShowMouseCursor(bHadCursor);
	if (!bHadCursor) PC.SetInputMode(FInputModeGameOnly());
}

// The two-room profile is opt-in. The original film fixture uses E6.
static bool UseDawnCrypt()
{
	return FParse::Param(FCommandLine::Get(),TEXT("BSOdycerDawn"));
}

void ABSOdycerMode::SendCrypt(const FString& Action, int32 Direction)
{
	if (bCryptBusy || bDone) return;
	bCryptBusy = true;
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	Request->SetStringField(TEXT("action"), Action);
	Request->SetNumberField(TEXT("sequence"), ++CryptSequence);
	if (UseDawnCrypt()) Request->SetStringField(TEXT("copy"), CryptCopy.IsEmpty() ? FString(TEXT("0")) : CryptCopy);
	if (Action == TEXT("recruit")) Request->SetStringField(TEXT("npc"), Dawn.Selected);
	if (Direction >= 0) Request->SetNumberField(TEXT("direction"), Direction);
	if (Action == TEXT("attack"))
	{
		Request->SetStringField(TEXT("target"), CryptTarget);
		const auto& Enemy = CryptUnits.FindChecked(CryptTarget);
		Zone.ShowPrimary(Enemy.Feet);
		++CryptAttacks;
		UE_LOG(LogTemp, Display, TEXT("SkyCrypt strike kind=%d target=%s hp=%d"), Enemy.Kind, *CryptTarget, Enemy.HP);
	}
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/crypt"), Request,
		[Weak = TWeakObjectPtr<ABSOdycerMode>(this), Action](const FBSNetAnswer& Reply)
		{
			if (Weak.IsValid()) Weak->ReadCrypt(Reply, Action);
		}, 15.f);
}

void ABSOdycerMode::ReadCrypt(const FBSNetAnswer& Reply, const FString& Action)
{
	bCryptBusy = false;
	if (bDone) return;
	const FString Status = Reply.Text(TEXT("status"));
	if (!Reply.bOk || !Reply.Body.IsValid() || Status == TEXT("denied") || Status == TEXT("party"))
	{
		CryptError = FBSText::GetLanguage() == TEXT("fr") ? TEXT("Crypte indisponible") : TEXT("Crypt unavailable");
		UE_LOG(LogTemp, Warning, TEXT("SkyCrypt refused %s %s %s"), *Action, *Status, *Reply.Why);
		CryptNext = FPlatformTime::Seconds()+1.;
		return;
	}
	CryptError.Reset();
	if (Action == TEXT("roster") || Action == TEXT("recruit") || Action == TEXT("dismiss"))
	{
		Dawn.bCompanion = Status == TEXT("accompanied");
		if (Action == TEXT("recruit") && !Dawn.bCompanion)
			CryptError = FBSText::GetLanguage() == TEXT("fr") ? TEXT("Chef et trois joueurs requis") : TEXT("Party leader and three players required");
		return;
	}
	if (UseDawnCrypt() && Action == TEXT("recover"))
	{
		const bool French = FBSText::GetLanguage() == TEXT("fr");
		CryptError = Status == TEXT("recovered")
			? (French ? TEXT("Butin récupéré") : TEXT("Loot recovered"))
			: (French ? TEXT("Aucun butin en attente") : TEXT("No pending loot"));
		return;
	}
	if (Status == TEXT("outside") || (UseDawnCrypt() && Status == TEXT("pending")))
	{
		UE_LOG(LogTemp, Display, TEXT("SkyCrypt outside copy=%s"), *CryptCopy);
		ClearCrypt();
		if (Status == TEXT("pending"))
		{
			bPartyOpen = true;
			CryptError = FBSText::GetLanguage() == TEXT("fr") ? TEXT("Libérez le sac · [J] Récupérer") : TEXT("Free bag space · [J] Collect");
		}
		CryptPhase = 6;
		CryptAt = FPlatformTime::Seconds()+2.;
		NextInput = FPlatformTime::Seconds()+.65;
		if (!UseDawnCrypt())
		{
			RequestTitles(TEXT("list"), 0);
			RequestFeats();
		}
		return;
	}
	const FString Copy = Reply.Text(TEXT("instance"));
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if ((Status != TEXT("inside") && Status != TEXT("cleared")) || Copy.IsEmpty() || !Copy.IsNumeric() ||
		Copy == TEXT("0") || (!CryptCopy.IsEmpty() && Copy != CryptCopy) ||
		!Reply.Body->TryGetArrayField(TEXT("actors"), Rows) || Rows->Num() > 16) return Fail();
	TMap<FString, FCryptUnit> Units;
	for (const auto& Value : *Rows)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FString Id;
		FCryptUnit Unit;
		double X, Z;
		if (!Value->TryGetObject(Row) || !Row->IsValid() || !(*Row)->TryGetStringField(TEXT("actor"), Id) ||
			Id.IsEmpty() || Units.Contains(Id) || !(*Row)->TryGetNumberField(TEXT("kind"), Unit.Kind) ||
			Unit.Kind < 0 || Unit.Kind > 2 || !(*Row)->TryGetNumberField(TEXT("x"), X) ||
			!(*Row)->TryGetNumberField(TEXT("z"), Z) || !FMath::IsFinite(X) || !FMath::IsFinite(Z) ||
			!(*Row)->TryGetNumberField(TEXT("hp"), Unit.HP) || !(*Row)->TryGetNumberField(TEXT("maximum"), Unit.MaxHP) ||
			Unit.MaxHP <= 0 || Unit.HP < 0 || Unit.HP > Unit.MaxHP) return Fail();
		Unit.Feet = FVector(Z*100., X*100., 0.);
		if (UseDawnCrypt())
		{
			// Project swaps map axes. The camera faces -Y, screen right is +X.
			Unit.Feet = FVector(X*100., -Z*100., 0.);
			if (!Unit.Kind && (!(*Row)->TryGetNumberField(TEXT("channel"),Unit.Channel) ||
				!(*Row)->TryGetNumberField(TEXT("held"),Unit.Held) ||
				!(*Row)->TryGetNumberField(TEXT("protection"),Unit.Protection))) return Fail();
		}
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
		if (bFilmTake && !Unit.Kind)
		{
			if (!(*Row)->TryGetNumberField(TEXT("look"), Unit.Look) || Unit.Look<0 || Unit.Look>4 ||
				!(*Row)->TryGetNumberField(TEXT("swing"), Unit.Swing) || Unit.Swing<0) return Fail();
		}
#endif
		Units.Add(Id,Unit);
	}
	if (CryptCopy.IsEmpty())
	{
		if (!Units.Contains(ActorId)) return Fail();
		CryptAnchor = UseDawnCrypt() ? FVector::ZeroVector : Units[ActorId].Feet;
		CryptCopy = Copy;
		bPartyOpen = false;
		bCryptWon = false;
		CryptPhase = 2;
		CryptAt = 0.;
		CryptAttacks = 0;
		Dawn.Primary = PrimarySkill.IsEmpty() ? (FBSText::GetLanguage()==TEXT("fr") ? TEXT("Arme requise") : TEXT("Weapon required")) : FBSText::Tr(PrimaryName());
		UE_LOG(LogTemp,Display,TEXT("SkyCrypt entered copy=%s actor=%s party=%d"), *Copy,*ActorId,PartyIds.Num());
	}
	if (UseDawnCrypt())
	{
		if (!Units.Contains(ActorId)) return Fail();
		const bool OldRoom = Dawn.Sanctuary(), OldPaid = Dawn.bPaid;
		const FString OldPhase = Dawn.Phase;
		Dawn.Phase = Reply.Text(TEXT("phase"));
		Dawn.Seconds = int32((Reply.Int(TEXT("remaining"))+999)/1000);
		Dawn.Wipes = int32(Reply.Int(TEXT("wipes")));
		Dawn.Progress = int32(Reply.Int(TEXT("progress")));
		Dawn.Lit = int32(Reply.Int(TEXT("lit")));
		Dawn.Ready = int32(Reply.Int(TEXT("ready")));
		Dawn.Slot = int32(Reply.Int(TEXT("slot")));
		Dawn.bEligible = Reply.Int(TEXT("eligible")) != 0;
		Dawn.bPaid = Reply.Int(TEXT("paid")) != 0;
		Dawn.bBlocked = Reply.Int(TEXT("blocked")) != 0;
		CryptGold = int32(Reply.Int(TEXT("gold")));
		CryptXP = int32(Reply.Int(TEXT("xp")));
		if (OldRoom != Dawn.Sanctuary() || OldPaid != Dawn.bPaid ||
			(OldPhase != Dawn.Phase && (Dawn.Phase == TEXT("chest") || Dawn.Phase == TEXT("gate"))))
		{
			for (auto& Part : CryptRoom) if (Part.IsValid()) Part->Destroy();
			CryptRoom.Reset();
		}
	}
	CryptTarget.Reset();
	int32 Priority = 3;
	// Separate overlapping spawn points visually. Never send these offsets to Zig.
	TArray<FString> Keys;
	Units.GetKeys(Keys);
	Keys.Sort();
	int32 Slot = 0, Guards = 0;
	for (const FString& Id : Keys)
	{
		auto& Unit = Units[Id];
		Unit.Feet = (Unit.Feet-CryptAnchor)*1.65 + FVector(0.,0.,12000.);
		if (UseDawnCrypt())
		{
			if (Unit.Kind && Unit.HP && Unit.Kind < Priority && !(Unit.Kind == 2 && Dawn.Phase == TEXT("shield")))
			{
				Priority = Unit.Kind;
				CryptTarget = Id;
			}
			continue;
		}
		if (!Unit.Kind)
		{
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
			if (!bFilmTake)
#endif
			Unit.Feet += FVector((Slot%2)*182.-91., (Slot/2)*148.-74. + (Slot%2)*54.-27., 0.);
			++Slot;
		}
		if (Unit.Kind == 1 && Guards++) Unit.Feet.X += 148.;
		if (Unit.Kind && Unit.HP && Unit.Kind < Priority) { Priority = Unit.Kind; CryptTarget = Id; }
	}
	if (Action == TEXT("poll") && Units.Contains(ActorId) && CryptUnits.Contains(ActorId) &&
		(CryptPhase == 9 || CryptPhase == 10))
	{
		const double Step = Units[ActorId].Feet.X - CryptUnits[ActorId].Feet.X;
		if (FMath::Abs(Step)>1.) UE_LOG(LogTemp,Display,TEXT("SkyCrypt motion cm=%.1f"),Step/1.65);
	}
	CryptUnits = MoveTemp(Units);
	if (Status == TEXT("cleared") && !bCryptWon)
	{
		CryptGold = int32(Reply.Int(TEXT("gold"),-1));
		CryptXP = int32(Reply.Int(TEXT("xp"),-1));
		if (CryptGold < 0 || CryptXP < 0) return Fail();
		bCryptWon = true;
		CryptAt = FPlatformTime::Seconds() + 1.;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
		if (bFilmTake) CryptAt += 1.4;
#endif
		CryptPhase = 4;
		UE_LOG(LogTemp,Display,TEXT("SkyCrypt cleared copy=%s gold=%d xp=%d strikes=%d"),*Copy,CryptGold,CryptXP,CryptAttacks);
	}
}

bool ABSOdycerMode::TickCrypt(APlayerController& PC, double Now, float Delta)
{
	const bool Fr = FBSText::GetLanguage() == TEXT("fr");
	auto InviteDialog = [&]()
	{
		bPartyOpen=true;
		NextPartyPoll=0.;
		const bool Npc=Dawn.bInviteNPC;
		const bool Dismiss=Npc && Dawn.bCompanion;
		const FString Who=Npc ? TEXT("Hegga") : (Fr ? TEXT("Aventurier ") : TEXT("Adventurer ")) + Dawn.Selected;
		Dawn.Prompt(PC,Who, Dismiss ? (Fr ? TEXT("Libérer la quatrième place ?") : TEXT("Free the fourth slot?")) :
			Npc ? (Fr ? TEXT("À trois joueurs, votre chef peut me recruter à moins de 3 m. Je combattrai à vos côtés.") :
				TEXT("Leading a party of three? Invite me within 3 m and I’ll fight beside you in the crypt.")) :
			(Fr ? TEXT("Inviter cet aventurier dans votre groupe ?") : TEXT("Invite this adventurer to your party?")),
			Dismiss ? (Fr ? TEXT("Libérer [U]") : TEXT("Dismiss [U]")) : (Fr ? TEXT("Inviter [U]") : TEXT("Invite [U]")),Fr);
	};
	bool Probe = false;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	Probe = HonorRole >= 0 && FParse::Param(FCommandLine::Get(),TEXT("BSOdycerCryptProbe"));
	bFilmTake = Probe && HonorRole < 4 && FParse::Param(FCommandLine::Get(),TEXT("BSCryptFilm"));
	auto Shot = [&](const TCHAR* Name)
	{
		if (HonorRole < 2 || bFilmTake)
			FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ScreenShotDir(),FString(Name)+TEXT(".png")),true,false);
	};
	if (Probe)
	{
		if (Now-Started > (bFilmTake ? 480. : 300.) || !CryptError.IsEmpty()) { Fail(); return true; }
		const bool Trio = UseDawnCrypt() && FParse::Param(FCommandLine::Get(),TEXT("BSHeggaProbe"));
		if (CryptPhase == 0 && Dawn.Dialog)
		{
			if (Now<CryptAt || FScreenshotRequest::IsScreenshotRequested()) return true;
			*Dawn.Answer=1;
		}
		if (CryptPhase == 0 && !Dawn.Dialog && (Peers.Num() == (Trio ? 2 : 3) || PartyIds.Num() == (Trio ? 3 : 4)) &&
			!bPartyPoll && !bCryptBusy && Now >= CryptNext)
		{
			bPartyOpen = true;
			NextPartyPoll = Now + 3.;
			CryptNext = Now + .75;
			if (Trio && PartyIds.Num()==3 && !Dawn.bCompanion)
			{
				if (HonorRole==0 && !Contacts[0].Actor.IsEmpty())
				{
					Dawn.Selected=Contacts[0].Actor;
					Dawn.bInviteNPC=true;
					InviteDialog();
					Shot(TEXT("Crypt-recruit"));
					CryptAt=Now+1.;
					return true;
				}
				else SendCrypt(TEXT("roster"));
			}
			else if (PartyIds.Num()==4 || (Trio && PartyIds.Num()==3 && Dawn.bCompanion))
			{
				if (Dawn.bCompanion && PartyRows.Num()==3) PartyRows.Add(TEXT("Hegga   ·   PNJ"));
				UE_LOG(LogTemp,Display,TEXT("SkyCrypt party ready role=%d"),HonorRole);
				CryptPhase = 1;
				CryptAt = Now + 1.5;
				Shot(TEXT("Crypt-party"));
			}
			else if (HonorRole == 0)
			{
				TArray<FString> Ids;
				Peers.GetKeys(Ids);
				Ids.Sort();
				if (Now >= CryptAt)
				{
					for (const auto& Id : Ids)
						if (!PartyIds.Contains(Id))
						{
							if (UseDawnCrypt())
							{
								Dawn.Selected=Id;
								Dawn.bInviteNPC=false;
								InviteDialog();
								Shot(*FString::Printf(TEXT("Crypt-invite-%d"), PartyIds.Num()));
								CryptAt=Now+1.;
								return true;
							}
							SendParty(TEXT("invite"),Id);
							CryptAt = Now + 2.5;
							break;
						}
				}
				if (!bPartyPoll) RequestParty();
			}
			else if (!PartyIds.Contains(ActorId) && bCryptInvited) SendParty(TEXT("accept"),FString());
			else RequestParty();
		}
		if (CryptPhase == 1 && !bCryptBusy && Now >= CryptAt) bCryptEnter = true;
		if (CryptPhase == 6 && Now >= CryptAt && !bFeatsPending && !bTitlesPending)
		{
			if (UseDawnCrypt())
			{
				if (!DawnProbePaid) { Fail(); return true; }
				Shot(TEXT("Crypt-return"));
				CryptPhase = 11;
				CryptAt = Now + 1.;
				return true;
			}
			if (Feats.Num()!=5 || !Feats[3].Earned || Feats[3].Title!=710004 || !TitleIds.Contains(710004))
			{ Fail(); return true; }
			Shot(TEXT("Crypt-return"));
			CryptPhase = 7;
			CryptAt = Now+2.;
			RequestTitles(TEXT("equip"),710004);
		}
		if (UseDawnCrypt() && CryptPhase == 11 && Now >= CryptAt && !FScreenshotRequest::IsScreenshotRequested())
		{
			UE_LOG(LogTemp,Display,TEXT("SkyDawn complete role=%d"), HonorRole);
			Finish();
			return true;
		}
		if (CryptPhase == 7 && Now >= CryptAt && !bTitlesPending && ActiveTitle == 710004)
		{
			UE_LOG(LogTemp,Display,TEXT("SkyCrypt complete role=%d title=%d"),HonorRole,ActiveTitle);
			Finish();
			return true;
		}
	}
#endif
	if (UseDawnCrypt() && CryptCopy.IsEmpty() && (!Probe || Dawn.Dialog) && !bPartyProbe && !TestDirection && !bResumeProbe)
	{
		const bool Free = !bShopOpen && !bBagOpen && !bFactionOpen && !bSheetOpen && !bFeatsOpen && !IsFallen()
			&& !BSProfessions::IsOpen(GetWorld())
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
			&& !RulesPanel && !MarketWidget && !EveningPanel
#endif
			;
		if (Dawn.Dialog)
		{
			if (!Free || PC.WasInputKeyJustPressed(EKeys::N) || PC.WasInputKeyJustPressed(EKeys::Escape))
				*Dawn.Answer = -1;
			else if (PC.WasInputKeyJustPressed(EKeys::U)) *Dawn.Answer = 1;
			if (*Dawn.Answer && ((!bPartyPoll && !bCryptBusy) || *Dawn.Answer < 0))
			{
				const bool Yes = *Dawn.Answer > 0;
				Dawn.Close(PC);
				if (Yes && Dawn.bInviteNPC && Dawn.Selected==Contacts[0].Actor &&
					FVector::Dist2D(Confirmed,Contacts[0].Feet)<=300.)
					SendCrypt(Dawn.bCompanion ? TEXT("dismiss") : TEXT("recruit"));
				else if (Yes && !Dawn.bInviteNPC && Peers.Contains(Dawn.Selected) && !PartyIds.Contains(Dawn.Selected))
				{
					SendParty(TEXT("invite"),Dawn.Selected);
					if (Probe) CryptAt=Now+2.;
				}
				else if (Yes) CryptError=Fr ? TEXT("Cible hors de portée") : TEXT("Target unavailable");
			}
			return true;
		}
		if (Free && bPartyOpen && !PC.bShowMouseCursor)
		{
			Dawn.bPartyCursor=true;
			PC.SetShowMouseCursor(true);
			PC.SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
		}
		if (Dawn.bPartyCursor && Free && !bPartyOpen)
		{
			PC.SetShowMouseCursor(false);
			PC.SetInputMode(FInputModeGameOnly());
			Dawn.bPartyCursor=false;
		}
		if (Free && PC.WasInputKeyJustPressed(EKeys::RightMouseButton))
		{
			float X=0.f,Y=0.f;
			if (!PC.GetMousePosition(X,Y)) return false;
			double Best=1.;
			Dawn.Selected.Reset();
			auto Pick=[&](const FString& Id, const FVector& Position, bool Npc)
			{
				if (Id.IsEmpty() || PartyIds.Contains(Id)) return;
				FVector2D Chest,Feet;
				const FVector Base=Zone.Project(Position);
				if (!PC.ProjectWorldLocationToScreen(Base,Feet) || !PC.ProjectWorldLocationToScreen(Base+FVector(0,0,95),Chest)) return;
				const double Height=FMath::Max(14.,FVector2D::Distance(Chest,Feet));
				const double Error=FMath::Square((X-Chest.X)/(.55*Height))+FMath::Square((Y-Chest.Y)/Height);
				if (Error<Best) { Best=Error; Dawn.Selected=Id; Dawn.bInviteNPC=Npc; }
			};
			for (const auto& Pair: Peers) Pick(Pair.Key,Pair.Value,false);
			Pick(Contacts[0].Actor,Contacts[0].Feet,true);
			if (!Dawn.Selected.IsEmpty())
			{
				InviteDialog();
				return true;
			}
		}
		if (PartyIds.Num()!=3)
		{
			if (Dawn.bCompanion && PartyRows.Num()==4 && PartyRows.Last().StartsWith(TEXT("Hegga"))) PartyRows.SetNum(3);
			Dawn.bCompanion=false;
		}
		if (bPartyOpen && PartyIds.Num()==3)
		{
			if (Dawn.bCompanion && PartyRows.Num()==3)
				PartyRows.Add(Fr ? TEXT("Hegga   ·   PNJ de la crypte") : TEXT("Hegga   ·   Crypt companion"));
			if (PartyRows.Num()==4 && !Dawn.bCompanion) PartyRows.SetNum(3);
			if (Now>=Dawn.NextRoster && !bCryptBusy && !PC.WasInputKeyJustPressed(EKeys::K) && !PC.WasInputKeyJustPressed(EKeys::J))
			{
				Dawn.NextRoster=Now+2.;
				SendCrypt(TEXT("roster"));
			}
		}
	}
	if (UseDawnCrypt() && !Probe && bPartyOpen && CryptCopy.IsEmpty() && !bCryptBusy && PC.WasInputKeyJustPressed(EKeys::J))
	{
		SendCrypt(TEXT("recover"));
		return true;
	}
	if (!Probe && bPartyOpen && (PartyIds.Num()==4 || (Dawn.bCompanion && PartyIds.Num()==3)) && PC.WasInputKeyJustPressed(EKeys::K) &&
		(UseDawnCrypt() || FParse::Param(FCommandLine::Get(),TEXT("BSOdycerCrypt")))) bCryptEnter = true;
	if (bCryptEnter)
	{
		if (!bPending && !bPartyPoll && !bCryptBusy)
		{
			bCryptEnter = false;
			SendCrypt(TEXT("enter"));
		}
		return true;
	}
	// Do not send an overworld input while the server is moving this actor
	// to the private copy. A stale snapshot would retire the transport.
	if (CryptCopy.IsEmpty()) return bCryptBusy;
	if (Dawn.bPartyCursor)
	{
		PC.SetShowMouseCursor(false);
		PC.SetInputMode(FInputModeGameOnly());
		Dawn.bPartyCursor=false;
	}
	if (!RenderCrypt(Delta)) { Fail(); return true; }
	bool Attack = false;
	const FVector Mine = CryptUnits.FindRef(ActorId).Feet;
	if (!Probe && !bCryptWon && PC.WasInputKeyJustPressed(EKeys::One) && !CryptTarget.IsEmpty() && Now>=CryptStrike)
	{
		Dawn.QueuedTarget=CryptTarget;
		Dawn.QueueUntil=Now+.5;
	}
	Attack = !Dawn.QueuedTarget.IsEmpty() && Dawn.QueuedTarget==CryptTarget && Now<=Dawn.QueueUntil;
	if (!bCryptWon && PC.WasInputKeyJustPressed(EKeys::K)) bCryptExit = true;
	if (bCryptWon && (!Probe || (UseDawnCrypt() && CryptPhase>=5)))
	{
		const FVector Exit = UseDawnCrypt() ? FBSOdycerDawn::ExitFeet() : FVector(0.,0.,12000.);
		Dawn.bNear = FVector::Dist2D(Mine,Exit)<=85.*1.65;
		// Record a tap even while a poll owns the request lane. A portal tap
		// must never turn into a chest request when the player walks away.
		if (Dawn.bNear || Dawn.bPaid) Dawn.bChestRequested = false;
		if (!Probe && !Dawn.Dialog && PC.WasInputKeyJustPressed(EKeys::E))
		{
			if (Dawn.bNear) Dawn.bSuppressed = false;
			else if (!Dawn.bPaid) Dawn.bChestRequested = true;
		}
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
		if (Probe && CryptPhase==13 && Now>=CryptAt && !bCryptBusy)
		{
			if (!Dawn.bNear || !Dawn.bSuppressed || Dawn.Dialog) { Fail(); return true; }
			Dawn.bSuppressed=false;
			CryptPhase=14;
			CryptAt=Now+1.;
		}
#endif
		if (!Dawn.bNear)
		{
			Dawn.bSuppressed=false;
			Dawn.Close(PC);
		}
		else if (!Dawn.Dialog && !Dawn.bSuppressed && !bCryptExit && !bCryptBusy)
		{
			Dawn.Prompt(PC,Fr ? TEXT("Retour dans la vallée ?") : TEXT("Return to the valley?"),
				Fr ? TEXT("Vos alliés peuvent rester ici et ouvrir leur coffre.") :
					 TEXT("Your allies can stay here to open their chests."),
				Fr ? TEXT("Retour [Y]") : TEXT("Return [Y]"),Fr);
		}
		if (Dawn.Dialog)
		{
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
			if (Probe && CryptPhase==5) { Shot(TEXT("Crypt-portal")); CryptPhase=12; CryptAt=Now+1.; }
			if (Probe && CryptPhase==12 && Now>CryptAt)
			{
				*Dawn.Answer=-1;
				CryptPhase=13;
				CryptAt=Now+1.;
			}
			if (Probe && CryptPhase==14 && Now>CryptAt) *Dawn.Answer=1;
#endif
			if (PC.WasInputKeyJustPressed(EKeys::N) || PC.WasInputKeyJustPressed(EKeys::Escape)) *Dawn.Answer=-1;
			else if (PC.WasInputKeyJustPressed(EKeys::Y)) *Dawn.Answer=1;
			if (*Dawn.Answer)
			{
				bCryptExit=*Dawn.Answer>0;
				Dawn.bSuppressed=true;
				Dawn.Close(PC);
				UE_LOG(LogTemp,Display,TEXT("SkyDawn portal choice=%d"),int32(bCryptExit));
			}
			if (!bCryptExit)
			{
				if (!bCryptBusy && Now>=CryptNext) { CryptNext=Now+.4; SendCrypt(TEXT("poll")); }
				return true;
			}
		}
	}
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (Probe)
	{
		int32 Players = 0;
		for (const auto& Pair : CryptUnits) if (!Pair.Value.Kind) ++Players;
		const FCryptUnit* Enemy = CryptUnits.Find(CryptTarget);
		if (CryptPhase == 2 && Players == 4 && Enemy && Enemy->Kind == 1 && !bCryptBusy)
		{
			CryptPhase = 9;
			CryptAt = Now + .9;
			SendCrypt(TEXT("move"),2);
		}
		if (CryptPhase == 9 && Now >= CryptAt && !bCryptBusy)
		{
			const double Offset = CryptUnits.FindRef(ActorId).Feet.X;
			UE_LOG(LogTemp,Display,TEXT("SkyCrypt step projected=%.1f"),Offset);
			SendCrypt(TEXT("move"),3);
			CryptPhase = 10;
			CryptAt = Now + 2.;
		}
		if (CryptPhase == 10 && Now >= CryptAt)
		{
			Shot(TEXT("Crypt-watch"));
			CryptPhase=3;
			CryptAt=Now+(bFilmTake ? 5. : 1.5);
		}
		if (CryptPhase == 3 && Enemy && Enemy->Kind == 2)
		{
			Shot(TEXT("Crypt-boss"));
			CryptPhase=8;
			CryptAt=Now+(bFilmTake ? 3.2 : 2.);
		}
		Attack = (CryptPhase==3 || CryptPhase==8) && Now >= CryptAt;
		if (UseDawnCrypt())
		{
			if (Dawn.Phase == TEXT("gate") && !bCryptBusy && Now>=CryptNext)
			{
				CryptNext = Now+.2;
				SendCrypt(TEXT("use"));
				return true;
			}
			if (Dawn.Phase == TEXT("shield") && Dawn.Slot < 2)
			{
				if (!bCryptBusy && Now>=CryptNext)
				{
					CryptNext = Now+.2;
					if (FMath::Abs(Mine.X)>140.) SendCrypt(TEXT("move"), Mine.X>0 ? 1:0);
					else if (Mine.Y*(Dawn.Slot==0 ? 1. : -1.) < 225.) SendCrypt(TEXT("move"),Dawn.Slot==0 ? 2 : 3);
					else SendCrypt(TEXT("use"));
				}
				return true;
			}
			if (!bCryptWon && Attack && Enemy && !IsRangedPrimary() && !bCryptBusy && Now>=CryptNext)
			{
				const FVector Diff=Enemy->Feet-Mine;
				if (Diff.Size2D()>200.*1.65)
				{
					CryptNext=Now+.2;
					SendCrypt(TEXT("move"), FMath::Abs(Diff.X)>FMath::Abs(Diff.Y) ? (Diff.X<0 ? 1:0) : (Diff.Y<0 ? 3:2));
					return true;
				}
			}
			if (bCryptWon && !Dawn.bPaid)
			{
				if (!bCryptBusy && Now>=CryptNext) { CryptNext=Now+.5; SendCrypt(TEXT("use")); }
				return true;
			}
			if (Dawn.bPaid) DawnProbePaid = true;
		}
		if (CryptPhase==4 && Now>=CryptAt) { Shot(TEXT("Crypt-victory")); CryptPhase=5; CryptAt=Now+2.; }
		if (CryptPhase==5 && Now>=CryptAt)
		{
			if (!UseDawnCrypt()) bCryptExit=true;
			else if (!Dawn.bNear && !bCryptBusy && Now>=CryptNext)
			{
				const FVector Diff=FBSOdycerDawn::ExitFeet()-Mine;
				CryptNext=Now+.2;
				SendCrypt(TEXT("move"), FMath::Abs(Diff.X)>FMath::Abs(Diff.Y) ? (Diff.X<0 ? 1:0) : (Diff.Y<0 ? 3:2));
				return true;
			}
		}
	}
#endif
	if (bCryptBusy || Now < CryptNext) return true;
	CryptNext = Now+.16;
	if (bCryptExit) { bCryptExit=false; SendCrypt(TEXT("leave")); }
	else if (UseDawnCrypt() && !Probe && bCryptWon && Dawn.bChestRequested)
	{
		Dawn.bChestRequested = false;
		SendCrypt(TEXT("use"));
	}
	else if (UseDawnCrypt() && !Probe && !bCryptWon && (PC.IsInputKeyDown(EKeys::R) || PC.IsInputKeyDown(EKeys::E)))
	{
		Dawn.bHolding = true;
		SendCrypt(PC.IsInputKeyDown(EKeys::R) ? TEXT("revive") : TEXT("use"));
	}
	else if (Dawn.bHolding)
	{
		Dawn.bHolding = false;
		SendCrypt(TEXT("cancel"));
	}
	else if (!bCryptWon && Attack && !CryptTarget.IsEmpty() && Now>=CryptStrike)
	{
		Dawn.QueuedTarget.Reset();
		CryptStrike=Now+1.;
		SendCrypt(TEXT("attack"));
	}
	else
	{
		const FKey Keys[] = { EKeys::Right, EKeys::Left, EKeys::Down, EKeys::Up };
		for (int32 I=0; I<4; ++I)
			if (!Probe && PC.IsInputKeyDown(Keys[I])) { SendCrypt(TEXT("move"),UseDawnCrypt() ? (I+2)%4 : I); return true; }
		SendCrypt(TEXT("poll"));
	}
	return true;
}

bool ABSOdycerMode::RenderCrypt(float Delta)
{
	UWorld* World = GetWorld();
	const FVector Floor = Zone.Project(FVector(0,0,12000));
	if (CryptRoom.IsEmpty())
	{
		// Keep a continuous floor beneath the whole camera frustum.
		auto* Tile = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
		auto* Stone = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/BrokenSky/Demon/MI_DemonArenaFloor.MI_DemonArenaFloor"));
		if (!Tile || !Stone) return false;
		for (int32 X=-3;X<=3;++X)
			for (int32 Y=-3;Y<=3;++Y)
			{
				auto* Slab = World->SpawnActor<AStaticMeshActor>();
				if (!Slab) return false;
				CryptRoom.Add(Slab);
				Slab->SetActorEnableCollision(false);
				auto* Surface = Slab->GetStaticMeshComponent();
				Surface->SetMobility(EComponentMobility::Movable);
				Surface->SetStaticMesh(Tile);
				Surface->SetMaterial(0,Stone);
				Slab->SetActorScale3D(FVector(2.51,2.51,.35));
				Slab->SetActorLocation(Floor+FVector(X*250.,Y*250.,-19.));
			}
		auto Piece = [&](const FString& Name, FVector Center, FVector Size, double Yaw=0.)
		{
			const bool Quest = Name.StartsWith(TEXT("TreasureChest")) || Name == TEXT("BeaconBrazier");
			const FString Asset = Quest ? TEXT("/Game/BrokenSky/Environment/Quest/SM_")+Name+TEXT(".SM_")+Name :
				TEXT("/Game/BrokenSky/Environment/Highcrown/Meshes/SM_Highcrown_")+Name+TEXT(".SM_Highcrown_")+Name;
			auto* Mesh = LoadObject<UStaticMesh>(nullptr,*Asset);
			if (!Mesh) return false;
			const FBox Box = Mesh->GetBoundingBox();
			const FVector Scale = Size / Box.GetSize().ComponentMax(FVector(1.));
			const FRotator Rotation(0.,Yaw,0.);
			auto* Part = World->SpawnActor<AStaticMeshActor>();
			if (!Part) return false;
			CryptRoom.Add(Part);
			Part->SetActorEnableCollision(false);
			Part->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
			Part->GetStaticMeshComponent()->SetStaticMesh(Mesh);
			Part->SetActorTransform(FTransform(Rotation,Floor+Center-Rotation.RotateVector(Box.GetCenter()*Scale),Scale));
			return true;
		};
		if (!Piece(TEXT("Wall"),FVector(0,-580,350),FVector(1650,100,700)) ||
			!Piece(Dawn.Sanctuary() ? TEXT("Armillary") : TEXT("Gatehouse"),FVector(0,-535,275),FVector(510,180,550))) return false;
		if (UseDawnCrypt())
		{
			if (!Dawn.Sanctuary() && Dawn.Phase != TEXT("gate") &&
				!Piece(TEXT("MooringDoor"),FVector(0,-425,170),FVector(258,48,340))) return false;
			if (Dawn.Phase == TEXT("chest") &&
				!Piece(Dawn.bPaid ? TEXT("TreasureChest_Open") : TEXT("TreasureChest"),FVector(0,-220,74),FVector(206,140,148))) return false;
			if (Dawn.Sanctuary())
				for (int32 Side : {-1,1})
					if (!Piece(TEXT("BeaconBrazier"),FVector(Side*350,0,66),FVector(102,102,132))) return false;
		}
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
		if (bFilmTake && (!Piece(TEXT("Wall"),FVector(0,830,350),FVector(1650,100,700),180.) ||
			!Piece(TEXT("Gatehouse"),FVector(0,785,275),FVector(510,180,550),180.))) return false;
#endif
		for (int32 Side : {-1,1})
		{
			if (!Piece(TEXT("Wall"),FVector(Side*730,0,320),FVector(1540,110,640),Side*90.) ||
				!Piece(TEXT("BannerPier"),FVector(Side*370,-430,220),FVector(130,130,440)) ||
				!Piece(TEXT("LampPost"),FVector(Side*490,160,169),FVector(84,84,338))) return false;
			auto* Torch = World->SpawnActor<APointLight>();
			if (!Torch) return false;
			CryptRoom.Add(Torch);
			auto* Light = CastChecked<UPointLightComponent>(Torch->GetLightComponent());
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetCastShadows(false);
			Light->SetLightColor(Side < 0 ? FLinearColor(.29f,.58f,1.f) : FLinearColor(1.f,.54f,.18f));
			Light->SetAttenuationRadius(740.f);
			Light->SetIntensity(4700.f);
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
			if (bFilmTake) Light->SetIntensity(11200.f);
#endif
			Torch->SetActorLocation(Floor+FVector(Side*415,95,260));
		}
	}
	if (bCryptWon && (!Dawn.Portal.IsValid() || !Dawn.Portal->IsActive()))
	{
		auto* FX=LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/BrokenSky/VFX/Skills/Demon/NS_Demon_Portal.NS_Demon_Portal"));
		if (!FX) return false;
		const FVector Point=UseDawnCrypt() ? Zone.Project(FBSOdycerDawn::ExitFeet()) : Floor;
		Dawn.Portal=UNiagaraFunctionLibrary::SpawnSystemAtLocation(World,FX,Point+FVector(0,0,5),FRotator::ZeroRotator,FVector(1.25));
	}
	for (auto It=CryptModels.CreateIterator();It;++It)
		if (!CryptUnits.Contains(It.Key()))
		{
			if (It.Value().IsValid()) It.Value()->Destroy();
			It.RemoveCurrent();
		}
	TMap<FString,FVector> Group;
	for (const auto& Pair : CryptUnits)
	{
		const auto& Unit = Pair.Value;
		if (!Unit.Kind)
		{
			if (Pair.Key==FBSOdycerDawn::CompanionId())
			{
				auto& Archer=CryptModels.FindOrAdd(Pair.Key);
				const FVector Feet=Zone.Project(Unit.Feet);
				if (!Archer.IsValid())
				{
					auto* Mesh=LoadObject<USkeletalMesh>(nullptr,TEXT("/Game/BrokenSky/Characters/TownWardenOrcF/SK_TownWardenOrcF.SK_TownWardenOrcF"));
					const FBSClassGear* Gear=UBSGameSettings::Get()->FindGear(FName(TEXT("cl_archer")));
					if (!Mesh || !Gear) return false;
					Archer=World->SpawnActor<ASkeletalMeshActor>(Feet,FRotator::ZeroRotator);
					if (!Archer.IsValid()) return false;
					Archer->SetActorEnableCollision(false);
					auto* Body=Archer->GetSkeletalMeshComponent();
					Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
					Body->SetSkeletalMesh(Mesh);
					if (auto* Bow=Cast<UStaticMesh>(Gear->MainHand.Mesh.TryLoad()))
					{
						auto* Part=NewObject<UStaticMeshComponent>(Archer.Get());
						Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
						Part->SetStaticMesh(Bow);
						Part->SetupAttachment(Body,Gear->MainHand.DrawnSocket);
						Part->RegisterComponent();
					}
					Dawn.ShotUntil=1.;
				}
				auto* Body=Archer->GetSkeletalMeshComponent();
				const double Now=FPlatformTime::Seconds();
				Archer->SetActorLocation(Feet);
				// For the NPC only, the last byte carries a confirmed shot and its target.
				if (Unit.Held && Unit.Held!=Dawn.LastShot && Unit.HP>0)
				{
					Dawn.LastShot=Unit.Held;
					const int32 Aim=Unit.Held%4;
					const FVector Impact=Floor+FVector(Aim==1 ? 235. : Aim==2 ? -235. : 0.,Aim==3 ? -185. : -132.,0.)*1.65;
					Archer->SetActorRotation(FRotator(0.,(Impact-Feet).Rotation().Yaw-90.,0.));
					if (auto* Clip=LoadObject<UAnimSequence>(nullptr,TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Shoot.A_Hero_Shoot")))
					{
						Body->PlayAnimation(Clip,false);
						Dawn.ShotUntil=Now+Clip->GetPlayLength();
					}
					if (auto* Hit=LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/BrokenSky/VFX/Skills/Archer/NS_QuickShot_Hit.NS_QuickShot_Hit")))
						UNiagaraFunctionLibrary::SpawnSystemAtLocation(World,Hit,Impact+FVector(0,0,85));
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
					UE_LOG(LogTemp,Display,TEXT("SkyDawn Hegga Quick Shot target=%d"),Aim);
#endif
				}
				else if (Dawn.ShotUntil>0. && Now>=Dawn.ShotUntil)
				{
					Dawn.ShotUntil=0.;
					if (auto* Idle=LoadObject<UAnimSequence>(nullptr,TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Idle.A_Hero_Idle")))
						Body->PlayAnimation(Idle,true);
				}
			}
			else if (Pair.Key!=ActorId) Group.Add(Pair.Key,Unit.Feet);
			continue;
		}
		auto& View = CryptModels.FindOrAdd(Pair.Key);
		if (!View.IsValid())
		{
			const FString Model = Unit.Kind==2 ? TEXT("Demon") : TEXT("GreyWolf");
			const FString Path = TEXT("/Game/BrokenSky/Mounts/")+Model;
			auto* Mesh = LoadObject<USkeletalMesh>(nullptr,*(Path+TEXT("/SK_")+Model+TEXT(".SK_")+Model));
			auto* Idle = LoadObject<UAnimSequence>(nullptr,*(Path+TEXT("/Animations/A_")+Model+TEXT("_Idle.A_")+Model+TEXT("_Idle")));
			if (!Mesh || !Idle) return false;
			View = World->SpawnActor<ASkeletalMeshActor>(Zone.Project(Unit.Feet),FRotator::ZeroRotator);
			if (!View.IsValid()) return false;
			View->SetActorEnableCollision(false);
			auto* Body = View->GetSkeletalMeshComponent();
			Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Body->SetSkeletalMesh(Mesh);
			Body->PlayAnimation(Idle,true);
			const double Height = FMath::Max(1.,double(Mesh->GetBounds().BoxExtent.Z)*2.);
			View->SetActorScale3D(FVector((Unit.Kind==2 ? 310. : 170.)/Height));
		}
		const FVector Point = Zone.Project(Unit.Feet);
		View->SetActorLocationAndRotation(Point,FRotator(0.,(Floor-Point).Rotation().Yaw-90.,0.));
	}
	if (!CryptUnits.Contains(ActorId)) return true;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (bFilmTake) return RenderCryptTake(Delta,Floor);
#endif
	if (!Zone.UpdateView(World,CryptUnits[ActorId].Feet,Group,Delta)) return false;
	if (!Camera.IsValid()) RenderPlayers();
	if (!Camera.IsValid()) return false;
	const FVector Eye = Floor+(Dawn.Sanctuary() ? FVector(0,685,730) : FVector(0,600,555));
	Camera->SetActorLocationAndRotation(Eye,(Floor+FVector(0,0,90)-Eye).Rotation());
	return true;
}

void ABSOdycerMode::ClearCrypt()
{
	for (auto& View : CryptModels) if (View.Value.IsValid()) View.Value->Destroy();
	for (auto& Part : CryptRoom) if (Part.IsValid()) Part->Destroy();
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (bFilmTake && Camera.IsValid()) Camera->GetCameraComponent()->SetFieldOfView(90.f);
	TakeStates.Reset();
	TakeStart = 0.;
#endif
	CryptModels.Reset();
	CryptRoom.Reset();
	if (Dawn.Portal.IsValid()) Dawn.Portal->DestroyComponent();
	if (Dawn.Dialog && GetWorld())
		if (auto* PC=GetWorld()->GetFirstPlayerController()) Dawn.Close(*PC);
	Dawn = {};
	CryptUnits.Reset();
	CryptCopy.Reset();
	CryptTarget.Reset();
	bCryptWon = false;
	bCryptExit = false;
}

// Private capture view. The fixture binds each look to the authenticated
// character and forwards attack attempts. Only Zig decides HP and rewards.
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
bool ABSOdycerMode::RenderCryptTake(float Delta, const FVector& Floor)
{
	UWorld* World = GetWorld();
	const double Now = World->GetTimeSeconds();
	if (!TakeStart) TakeStart = Now;
	const double Age = Now - TakeStart;
	if (!Camera.IsValid()) RenderPlayers();
	if (!Camera.IsValid()) return false;
	const FString Bodies[] = { TEXT("LightElfF"), TEXT("OrcM"), TEXT("HumanF"), TEXT("DraconidM") };
	const FName Kits[] = { TEXT("cl_archer"), TEXT("cl_knight"), TEXT("cl_mage"), TEXT("cl_skirmisher") };
	const FString Clips[] = { TEXT("Shoot"), TEXT("Attack1HShield"), TEXT("Cast"), TEXT("Attack1HTwin") };
	const FString Sparks[] = { TEXT("Archer/NS_QuickShot_Hit"), TEXT("Knight/NS_Hew_Hit"),
		TEXT("Mage/NS_RuneBolt_Impact"), TEXT("Skirmisher/NS_LowCut_Hit") };
	// Offset the four overlapping entries on the same display plane as the
	// stock view. Never pass these cinematic offsets to movement or attacks.
	const FVector Formation[] = { FVector(-89,169,0), FVector(15,-22,0), FVector(125,154,0), FVector(-65,-154,0) };
	auto Play = [](ASkeletalMeshActor* Model, const FString& Body, const FString& Clip, bool bLoop)
	{
		const FString Prefix = Body == TEXT("Hero") ? TEXT("Characters/") : TEXT("Mounts/");
		const FString Anim = TEXT("A_")+Body+TEXT("_")+Clip;
		const FString Ref = TEXT("/Game/BrokenSky/")+Prefix+Body+TEXT("/Animations/")+Anim+TEXT(".")+Anim;
		auto* Sequence = LoadObject<UAnimSequence>(nullptr,*Ref);
		if (!Sequence) return 0.f;
		Model->GetSkeletalMeshComponent()->PlayAnimation(Sequence,bLoop);
		return Sequence->GetPlayLength();
	};
	for (const auto& Pair : CryptUnits)
	{
		const FCryptUnit& U = Pair.Value;
		if (U.Kind || !U.Look) continue;
		const int32 N = U.Look - 1;
		FVector Feet = Zone.Project(U.Feet) + Formation[N];
		auto& View = CryptModels.FindOrAdd(Pair.Key);
		if (!View.IsValid())
		{
			const FString Asset = TEXT("/Game/BrokenSky/Characters/")+Bodies[N]+TEXT("/SK_")+Bodies[N]+TEXT(".SK_")+Bodies[N];
			auto* Skin = LoadObject<USkeletalMesh>(nullptr,*Asset);
			const auto* Gear = UBSGameSettings::Get()->FindGear(Kits[N]);
			if (!Gear || !Skin) return false;
			View = World->SpawnActor<ASkeletalMeshActor>(Feet,FRotator::ZeroRotator);
			if (!View.IsValid()) return false;
			View->SetActorEnableCollision(false);
			auto* Mesh = View->GetSkeletalMeshComponent();
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetSkeletalMesh(Skin);
			auto Attach = [&](const FBSGearPiece& Slot)
			{
				auto* Object = Cast<UStaticMesh>(Slot.Mesh.TryLoad());
				if (!Object || !Mesh->DoesSocketExist(Slot.DrawnSocket)) return false;
				auto* Part = NewObject<UStaticMeshComponent>(View.Get());
				Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Part->SetCanEverAffectNavigation(false);
				Part->SetStaticMesh(Object);
				Part->SetupAttachment(Mesh,Slot.DrawnSocket);
				Part->RegisterComponent();
				return true;
			};
			if (!Attach(Gear->MainHand) || ((N==1 || N==3) && !Attach(Gear->OffHand))) return false;
			if (!Play(View.Get(),TEXT("Hero"),TEXT("Idle"),true)) return false;
			UE_LOG(LogTemp,Display,TEXT("CryptTake look=%s kit=%s main=%s off=%s"),*Bodies[N],*Kits[N].ToString(),
				*Gear->MainHand.ItemId.ToString(),*Gear->OffHand.ItemId.ToString());
		}
		auto* Model = View.Get();
		auto& State = TakeStates.FindOrAdd(Pair.Key);
		if (const auto* Victim = CryptUnits.Find(CryptTarget))
			State.Aim = Zone.Project(Victim->Feet);
		if (U.Swing > State.Swing)
		{
			State.Swing = U.Swing;
			float Duration = Play(Model,TEXT("Hero"),Clips[N],false);
			if (!Duration) return false;
			State.Began = Now;
			State.End = Now + Duration;
			State.Flash = Now + FMath::Min(.32, Duration * .4);
			UE_LOG(LogTemp,Display,TEXT("CryptTake action=%s count=%d"),*Clips[N],U.Swing);
		}
		if (State.Flash && Now >= State.Flash)
		{
			State.Flash = 0.;
			const FString Ref = TEXT("/Game/BrokenSky/VFX/Skills/")+Sparks[N]+TEXT(".")+FPaths::GetCleanFilename(Sparks[N]);
			if (auto* FX = LoadObject<UNiagaraSystem>(nullptr,*Ref))
				UNiagaraFunctionLibrary::SpawnSystemAtLocation(World,FX,State.Aim+FVector(0,0,90+N*13));
		}
		if (State.End && Now >= State.End)
		{
			State.End = 0.;
			Play(Model,TEXT("Hero"),TEXT("Idle"),true);
		}
		if (!State.Aim.IsZero())
		{
			const FVector Dir = State.Aim - Feet;
			if ((N==1 || N==3) && State.End > Now)
			{
				const double Beat = FMath::Clamp((Now-State.Began)/.82,0.,1.);
				Feet += Dir.GetSafeNormal2D()*FMath::Max(0.,Dir.Size2D()-123.)*FMath::Square(FMath::Sin(PI*Beat));
			}
			Model->SetActorRotation(FMath::RInterpTo(Model->GetActorRotation(),FRotator(0,Dir.Rotation().Yaw-90.,0),Delta,14.f));
		}
		Model->SetActorLocation(FMath::VInterpTo(Model->GetActorLocation(),Feet,Delta,19.f));
	}
	for (const auto& Pair : CryptUnits)
	{
		const auto& U = Pair.Value;
		if (!U.Kind) continue;
		const auto View = CryptModels.FindRef(Pair.Key);
		if (!View.IsValid()) continue;
		auto& State = TakeStates.FindOrAdd(Pair.Key);
		const FString Name = U.Kind==2 ? TEXT("Demon") : TEXT("GreyWolf");
		if (!U.HP && State.Swing>=0)
		{
			State.Swing=-1;
			Play(View.Get(),Name,TEXT("Death"),false);
		}
		else if (U.HP && Now >= State.End)
		{
			const FString Clip = U.Kind==1 ? TEXT("Bite") : (Age < 4. ? TEXT("Awakening") : TEXT("Attack"));
			State.End = Now + FMath::Max(.5f,Play(View.Get(),Name,Clip,false));
		}
	}
	const double Sweep = FMath::Sin(.37*Age);
	const FVector Eyes[] = { FVector(138*Sweep,626,480-60*Sweep), FVector(-510,288+65*Sweep,198),
		FVector(470,367+70*Sweep,254), FVector(258*Sweep,-345,277+40*Sweep) };
	const FVector Eye = Floor+Eyes[HonorRole];
	const FVector Focus = Floor+FVector(0,12,105);
	Camera->GetCameraComponent()->SetFieldOfView(HonorRole==3 ? 91.f : 75.f);
	Camera->SetActorLocationAndRotation(Eye,(Focus-Eye).Rotation());
	return true;
}
#endif
