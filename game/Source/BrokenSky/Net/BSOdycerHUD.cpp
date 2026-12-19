#include "BSOdycerHUD.h"
#include "BSOdycerMode.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

void ABSOdycerHUD::DrawHUD()
{
	Super::DrawHUD();
	const ABSOdycerMode* Mode = GetWorld()->GetAuthGameMode<ABSOdycerMode>();
	if (!Mode || !Mode->Zone.bLoaded || !Canvas || !GEngine) return;
	const float U = FMath::Clamp(Canvas->SizeY / 800.f, .75f, 2.f);
	const FLinearColor Ink(.009f, .021f, .037f, .90f);
	const FLinearColor Gold(1.f, .71f, .28f);
	const FLinearColor Mist(.62f, .86f, .95f);
	const FLinearColor White(.99f, .96f, .84f);
	const float Left = 25 * U;
	auto Label = [&](const FString& Text, float X, float Y, float Size, FLinearColor Color)
	{
		DrawText(Text, Color, X, Y, GEngine->GetMediumFont(), Size * U, false);
	};
	const bool bReady = !Mode->ActorId.IsEmpty() && !Mode->bDone;
	const FString Status = Mode->bDone ? TEXT("Connection closed") : !bReady ? TEXT("Joining Dawnglade...") :
		FString::Printf(TEXT("Dawnglade    /    %d nearby"), Mode->Peers.Num());
	DrawRect(Ink, Left, Left, U * 238, U * 39);
	DrawRect(Mist, Left, Left, U * 3, U * 39);
	Label(Status, Left + 14 * U, Left + 9 * U, 1.1f, White);
	if (bReady && Mode->PlayerMaxHP)
	{
		const float W = 238 * U;
		const float L = (Canvas->SizeX - W) * .5f;
		const bool bHurt = FPlatformTime::Seconds() < Mode->HurtUntil;
		const FLinearColor Red(1.f, .28f, .18f);
		const bool bProgress = Mode->HeroLevelCap != 0;
		DrawRect(Ink, L, Left, W, (bProgress ? 82 : 45) * U);
		const FString Vitals = Mode->IsFallen() ? TEXT("Fallen  /  Returning to Dawnglade") :
			FString::Printf(TEXT("Health     %u / %u"), Mode->PlayerHP, Mode->PlayerMaxHP);
		Label(Vitals, L + 12 * U, Left + 6 * U, Mode->IsFallen() ? .85f : 1.f, bHurt ? Red : White);
		DrawRect(Ink, L + 12 * U, Left + 31 * U, 214 * U, 6 * U);
		DrawRect(bHurt ? Red : FLinearColor(.19f, .83f, .58f), L + 12 * U, Left + 31 * U,
			214 * U * float(Mode->PlayerHP) / Mode->PlayerMaxHP, 6 * U);
		if (bProgress)
		{
			const bool bCapped = Mode->HeroLevel == Mode->HeroLevelCap;
			const FString Progress = bCapped
				? FString::Printf(TEXT("Level %u  /  Max level"), Mode->HeroLevel)
				: FString::Printf(TEXT("Level %u  /  %u / %u XP"), Mode->HeroLevel, Mode->HeroXP, Mode->HeroNextXP);
			Label(Progress, L + 12 * U, Left + 43 * U, .94f, Gold);
			const float Fraction = bCapped ? 1.f : float(Mode->HeroXP) / Mode->HeroNextXP;
			DrawRect(Ink, L + 12 * U, Left + 68 * U, 214 * U, 5 * U);
			DrawRect(Gold, L + 12 * U, Left + 68 * U, 214 * U * Fraction, 5 * U);
		}
	}
	if (bReady && !Mode->bBagOpen)
	{
		DrawRect(Ink, Left, Left + 44 * U, 112 * U, 32 * U);
		Label(TEXT("[I]   Inventory"), Left + 14 * U, Left + 50 * U, .94f, Mist);
	}
	if (bReady && Mode->bBagOpen)
	{
		const float Top = Left + 46 * U;
		const int32 Size = ABSOdycerMode::BagPageSize;
		const int32 Start = Mode->BagPage * Size;
		const int32 Count = FMath::Clamp(Mode->BagRows.Num() - Start, 0, Size);
		const int32 Pages = FMath::Max(1, FMath::DivideAndRoundUp(Mode->BagRows.Num(), Size));
		const float Footer = Top + (54 + 27 * FMath::Max(Count, 1)) * U;
		DrawRect(Ink, Left, Top, 320 * U, Footer - Top + 60 * U);
		DrawRect(Gold, Left, Top, 320 * U, 2 * U);
		Label(TEXT("INVENTORY"), Left + 15 * U, Top + 14 * U, 1.05f, Gold);
		if (!Mode->BagSilver.IsEmpty())
			Label(Mode->BagSilver + TEXT(" silver"), Left + 153 * U, Top + 15 * U, .92f, White);
		if (!Count)
			Label(Mode->BagSilver.IsEmpty() ? TEXT("Loading...") : TEXT("Empty bag"), Left + 15 * U, Top + 49 * U, 1.f, Mist);
		for (int32 Row = 0; Row < Count; ++Row)
		{
			const float RowY = Top + (45 + Row * 27) * U;
			const bool bSelected = Start + Row == Mode->BagCursor;
			if (bSelected)
			{
				DrawRect(FLinearColor(.26f, .15f, .04f, .9f), Left + 8 * U, RowY, 304 * U, 26 * U);
				DrawRect(Gold, Left + 8 * U, RowY, 3 * U, 26 * U);
			}
			else if (Row % 2 == 0) DrawRect(FLinearColor(.08f, .22f, .27f, .4f), Left + 8 * U, RowY, 304 * U, 26 * U);
			const FString& Item = Mode->BagRows[Start + Row];
			float Width, Height;
			GetTextSize(Item, Width, Height, GEngine->GetMediumFont(), 1.f);
			Label(Item, Left + 15 * U, RowY + 3 * U, FMath::Min(1.f, 288.f / FMath::Max(1.f, Width)), bSelected ? Gold : White);
		}
		if (Count)
		{
			const FString Action = Mode->BagConsumable[Mode->BagCursor] ? TEXT("Use") :
				Mode->BagWorn[Mode->BagCursor] ? TEXT("Unequip") : TEXT("Equip");
			Label(TEXT("Up / Down     [Enter] ") + Action + TEXT("     [I] Close"), Left + 15 * U, Footer, .88f, Mist);
			Label(Mode->GearResult.IsEmpty() ? TEXT("* Equipped") : Mode->GearResult, Left + 15 * U, Footer + 23 * U, .88f, Gold);
			if (Pages > 1)
				Label(FString::Printf(TEXT("PgUp/Dn  %d/%d"), Mode->BagPage + 1, Pages), Left + 218 * U, Footer + 23 * U, .75f, Mist);
		}
	}
	if (bReady && !Mode->IsFallen() && !Mode->Vendor.Actor.IsEmpty())
	{
		const double Range = FVector::Dist2D(Mode->Confirmed, Mode->Vendor.Feet) / 100.;
		if (Range <= 4. || Mode->QuestPhase == TEXT("completed"))
		{
			const float L = Canvas->SizeX - 338 * U;
			const float T = 152 * U;
			DrawRect(Ink, L, T, 313 * U, (Mode->bShopOpen ? 194 : 43) * U);
			DrawRect(Gold, L, T, 313 * U, 2 * U);
			Label(FString::Printf(TEXT("%s%s    %.1f m"), Range <= 4. ? TEXT("[B]  ") : TEXT(""),
				*Mode->Vendor.Name, Range), L + 15 * U, T + 11 * U, 1.05f, Gold);
			if (Mode->bShopOpen)
			{
				for (int32 I = 0; I < Mode->ShopRows.Num(); ++I)
					Label(Mode->ShopRows[I], L + 15 * U, T + (45 + I * 26) * U, .98f, White);
				Label(TEXT("2 / 3 / 4   Buy one     [X] Sell selected"), L + 15 * U, T + 132 * U, .88f, Mist);
				Label(Mode->ShopResult, L + 15 * U, T + 159 * U, .88f, Gold);
			}
		}
	}
	if (bReady && Mode->bPartyOpen)
	{
		const float W = 313 * U;
		const int32 Rows = Mode->PartyRows.Num();
		const float H = (62 + 26 * FMath::Max(Rows, 1) + 24) * U;
		const float L = Canvas->SizeX - W;
		const float T = Canvas->SizeY - H - 12 * U;
		DrawRect(Ink, L, T, W, H);
		DrawRect(Gold, L, T, W, 2 * U);
		Label(TEXT("PARTY"), L + 15 * U, T + 11 * U, 1.05f, Gold);
		if (!Mode->PartyResult.IsEmpty())
			Label(Mode->PartyResult, L + 15 * U, T + 34 * U, .9f, FLinearColor(1.f, .28f, .18f));
		else if (!Rows)
			Label(TEXT("No party yet"), L + 15 * U, T + 34 * U, .98f, Mist);
		for (int32 I = 0; I < Rows; ++I)
			Label(Mode->PartyRows[I], L + 15 * U, T + (34 + I * 26) * U, .95f, White);
		if (Rows)
			Label(TEXT("[P] Close     [Y] Accept     [L] Leave     [U] Invite nearest"),
				L + 15 * U, T + (34 + Rows * 26) * U, .85f, Mist);
	}
	if (bReady && Mode->bFactionOpen)
	{
		const float W = 313 * U;
		const float H = 62 * U;
		const float L = Canvas->SizeX - W;
		const float T = Canvas->SizeY - H - 12 * U;
		DrawRect(Ink, L, T, W, H);
		DrawRect(Gold, L, T, W, 2 * U);
		Label(TEXT("FACTION"), L + 15 * U, T + 11 * U, 1.05f, Gold);
		if (!Mode->FactionResult.IsEmpty())
			Label(Mode->FactionResult, L + 15 * U, T + 34 * U, .9f, FLinearColor(1.f, .28f, .18f));
		else if (Mode->FactionId.IsEmpty())
			Label(TEXT("No faction data"), L + 15 * U, T + 34 * U, .98f, Mist);
		else
		{
			const FString Line = FString::Printf(TEXT("%s (%s)  standing %d"),
				*Mode->FactionId, *Mode->FactionName, Mode->FactionStanding);
			Label(Line, L + 15 * U, T + 34 * U, .98f, White);
		}
	}
	const auto* Mob = Mode->Zone.GetCreatures().Find(Mode->HewTarget);
	if (bReady && Mob)
	{
		const FVector Point = Project(Mode->Zone.CreatureViewPoint(Mode->HewTarget, Mob->Feet) + FVector(0., 0., 155.));
		if (Point.Z > 0. && Point.X > 12 * U && Point.X < Canvas->SizeX - 12 * U &&
			Point.Y > 12 * U && Point.Y < Canvas->SizeY - 112 * U)
		{
			for (int32 Side : {-1, 1})
			{
				const float EndX = Point.X + Side * 10 * U;
				DrawLine(Point.X, Point.Y, EndX, Point.Y - 9 * U, Ink, 7 * U);
				DrawLine(Point.X, Point.Y, EndX, Point.Y - 9 * U, Gold, 3 * U);
			}
		}
	}
	if (bReady && !Mode->IsFallen() && !Mode->LootTarget.IsEmpty() && !Mode->bPickup && !Mode->bLootPending)
	{
		const float X = Canvas->SizeX * .5f - 115 * U;
		const float Y = Canvas->SizeY - 151 * U;
		DrawRect(Ink, X, Y, 230 * U, 32 * U);
		const auto* Feet = Mode->LootPoints.Find(Mode->LootTarget);
		const FString Hint = Feet ? FString::Printf(TEXT("[F]  Loot Driftstone    %.1f m"),
			FVector::Dist(Mode->Confirmed, *Feet) / 100.) : TEXT("[F]  Loot Driftstone");
		Label(Hint, X + 12 * U, Y + 6 * U, .95f, Gold);
	}
	const bool bFeedback = Mode->bAwaitingBolt || FPlatformTime::Seconds() < Mode->FeedbackUntil;
	if (bReady && (Mob || bFeedback))
	{
		const float W = 328 * U;
		const float L = (Canvas->SizeX - W) * .5f;
		const float T = Canvas->SizeY - 112 * U;
		DrawRect(Ink, L, T, W, 90 * U);
		DrawRect(Gold, L, T, W, 2 * U);
		if (Mob)
		{
			const double Range = FVector::Dist(Mode->Confirmed, Mob->Feet) / 100.;
			Label(FString::Printf(TEXT("Driftstone   Lv %u     %.1f m     %u / %u HP"),
				uint32(Mob->Level), Range, Mob->Health, Mob->Maximum), L + 14 * U, T + 10 * U, 1.f, White);
			DrawRect(Ink, L + 14 * U, T + 35 * U, 300 * U, 6 * U);
			DrawRect(FLinearColor(.91f, .26f, .15f), L + 14 * U, T + 35 * U, 300 * U * float(Mob->Health) / Mob->Maximum, 6 * U);
			const FString Hint = Mode->PrimarySkill.IsEmpty() ? TEXT("[Tab] Target") :
				FString::Printf(TEXT("[Tab] Target     [1] %s"), Mode->PrimaryName());
			Label(Hint, L + 14 * U, T + 44 * U, .94f, Mist);
		}
		if (Mode->bAwaitingBolt)
		{
			const float Fraction = FMath::Clamp(float((FPlatformTime::Seconds() - Mode->BoltStart) / 1.5), 0.f, 1.f);
			const float Row = T + (Mob ? 65 : 35) * U;
			Label(Fraction < 1.f ? TEXT("Casting Rune Bolt") : TEXT("Awaiting impact"), L + 14 * U, Row, .98f, Gold);
			DrawRect(Ink, L + 175 * U, Row + 6 * U, 139 * U, 6 * U);
			DrawRect(Gold, L + 175 * U, Row + 6 * U, 139 * U * Fraction, 6 * U);
		}
		else if (bFeedback) Label(Mode->HewResult, L + 14 * U, T + (Mob ? 65 : 35) * U, .98f, Gold);
	}
	if (!bReady || !Mode->bWelcome || Mode->QuestPhase.IsEmpty()) return;
	const bool bComplete = Mode->QuestPhase == TEXT("completed");
	const bool bOffered = Mode->QuestPhase == TEXT("offered");
	const float X = Canvas->SizeX - 338 * U;
	const float Y = Left;
	DrawRect(Ink, X, Y, U * 313, U * 109);
	DrawRect(Gold, X, Y, U * 313, U * 2);
	Label(bComplete ? TEXT("QUEST COMPLETE") : TEXT("VALLEY QUEST"), X + 16 * U, Y + 12 * U, .85f, Gold);
	Label(TEXT("The Reeve's Welcome"), X + 16 * U, Y + 34 * U, 1.35f, White);
	const FVector Delta = Mode->QuestPoint - Mode->Confirmed;
	const float Distance = Delta.Size() / 100.;
	if (bComplete)
	{
		Label(Mode->ShopSequence > 1 ? FString(TEXT("Rewards collected")) : Mode->RewardSummary,
			X + 16 * U, Y + 73 * U, .98f, Mist);
	}
	else
	{
		const FString& Target = Mode->Contacts[bOffered ? 0 : 1].Name;
		if (Target.IsEmpty())
		{
			Label(TEXT("Contact unavailable"), X + 16 * U, Y + 73 * U, 1.f, Mist);
			return;
		}
		const FString Hint = Distance <= 3.f ? FString::Printf(TEXT("[E]  Talk to %s"), *Target) :
			FString::Printf(TEXT("%s    %.1f m"), *Target, Distance);
		Label(Hint, X + 16 * U, Y + 73 * U, 1.f, Mist);
		if (Distance > 3.f)
		{
			// Fixed north-facing camera. Project east to the right, south down.
			const FVector2D Axis = FVector2D(Delta.Y, Delta.X).GetSafeNormal();
			const FVector2D Across(-Axis.Y, Axis.X);
			const FVector2D Center(X + 278 * U, Y + 82 * U);
			const FVector2D Tip = Center + Axis * (12 * U);
			for (int32 Sign : {-1, 1})
			{
				const FVector2D Tail = Center - Axis * (9 * U) + Across * (9 * U * Sign);
				DrawLine(Tail.X, Tail.Y, Tip.X, Tip.Y, Gold, 2.5f * U);
			}
		}
	}
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	if (Mode->bResumeProbe && Captured == 0 && Mode->ReadyAt > 0. &&
		FPlatformTime::Seconds() - Mode->ReadyAt >= 10. && !FScreenshotRequest::IsScreenshotRequested())
	{
		const FString File = FPaths::Combine(FPaths::ScreenShotDir(), TEXT("Dawnglade-resumed.png"));
		FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(File), false, false);
		++Captured;
		UE_LOG(LogTemp, Display, TEXT("SkyClient resume frame requested"));
	}
	if (Mode->TestDirection == -1 && !Mode->Peers.IsEmpty() &&
		((Captured == 0 && Mode->Sequence >= 60) || (Captured == 1 && Mode->Sequence >= 1300)) &&
		FParse::Param(FCommandLine::Get(), TEXT("BSOdycerFrames")) && !FScreenshotRequest::IsScreenshotRequested())
	{
		const FString File = FPaths::Combine(FPaths::ScreenShotDir(), Captured == 0 ? TEXT("Dawnglade-peer.png") : TEXT("Dawnglade-peer-late.png"));
		FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(File), false, false);
		++Captured;
		UE_LOG(LogTemp, Display, TEXT("SkyClient peer frame requested at sequence %d"), Mode->Sequence);
	}
	if (Mode->TestDirection == 1 && FParse::Param(FCommandLine::Get(), TEXT("BSOdycerFrames")) &&
		!FScreenshotRequest::IsScreenshotRequested() && Captured < 4)
	{
		const bool bRanged = Mode->IsRangedPrimary();
		const bool bMidpoint = Mode->bHewProbe ? Mob && Mob->Health < Mob->Maximum &&
			(!Mode->IsRuneBolt() || !Mode->bAwaitingBolt) &&
			(!Mode->IsTwinCut() || (Mode->NextHew > 0. && Mode->NextHew - FPlatformTime::Seconds() <= .7)) &&
			(!bRanged || Mode->FrameShotUntil - FPlatformTime::Seconds() <= .95) :
			FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField"))
			? Mode->Confirmed.X > 14400 && FMath::Abs(Mode->Confirmed.Y + 8125.) < 150.
			: Mode->Confirmed.Y > 6000;
		const bool bFrame = Captured == 0 ? Mode->Zone.PreviewStart > 0. && FPlatformTime::Seconds() - Mode->Zone.PreviewStart >= 12. && !Mode->Peers.IsEmpty() :
			Captured == 1 ? bMidpoint : Captured == 2 ? !bOffered && Distance < 2.85 :
			bComplete && Mode->bBagOpen && Mode->BagProofUntil > 0.;
		if (bFrame)
		{
			if (Captured == 1 && Mode->bHewProbe && Mob && bRanged)
			{
				const FVector Target = Project(Mode->Zone.CreatureViewPoint(Mode->HewTarget, Mob->Feet) + FVector(0., 0., 155.));
				if (Target.Z > 0. && Target.X > Canvas->SizeX * .25 && Target.X < Canvas->SizeX * .75 &&
					Target.Y > 85 * U && Target.Y < Canvas->SizeY - 112 * U)
					UE_LOG(LogTemp, Display, TEXT("SkyClient target framed %.1f %.1f"), Target.X, Target.Y);
			}
			const FString File = FPaths::Combine(FPaths::ScreenShotDir(), FString::Printf(TEXT("Dawnglade-%d.png"), ++Captured));
			FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(File), false, false);
			UE_LOG(LogTemp, Display, TEXT("SkyClient frame %d requested at sequence %d"), Captured, Mode->Sequence);
		}
	}
#endif
}
