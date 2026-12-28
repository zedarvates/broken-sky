#include "SBSHud.h"
#include "BSWindowDrag.h"
#include "BSUIMapSigns.h"
#include "BSUICost.h"
#include "SBSHudEmotes.h"
#include "SBSHudGroup.h"
#include "SBSHudP2PTrade.h"
#include "SBSMarket.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SBox.h"
#include "BSUIGroupPanel.h"
#include "BSHeroCharacter.h"
#include "BSMountComponent.h"
#include "BSNet.h"
#include "BSUINews.h"
#include "BSUISettings.h"
#include "BrokenSky.h"
#include "BSText.h"
#include "BSSun.h"
#include "BSSky.h"
#include "BSGameState.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SDPIScaler.h"

namespace
{
	FBox2f MakeRect(float X, float Y, float Width, float Height)
	{
		return FBox2f(FVector2f(X, Y), FVector2f(X + Width, Y + Height));
	}

	float Saturate(float Value)
	{
		return FMath::Clamp(Value, 0.f, 1.f);
	}

	/** The kit's "out" easing, near enough: fast at first, settling. */
	float EaseOut(float T)
	{
		const float Inverse = 1.f - Saturate(T);
		return 1.f - Inverse * Inverse * Inverse;
	}

	/** 1480 as "1,480". */
	FString Grouped(int32 Number)
	{
		FString Digits = FString::FromInt(FMath::Abs(Number));
		for (int32 Index = Digits.Len() - 3; Index > 0; Index -= 3)
		{
			Digits.InsertAt(Index, TEXT(","));
		}
		return Number < 0 ? FString(TEXT("-")) + Digits : Digits;
	}

	FName RelationToken(EBSUnitRelation Relation)
	{
		switch (Relation)
		{
		case EBSUnitRelation::Player: return TEXT("who.player");
		case EBSUnitRelation::Party: return TEXT("who.party");
		case EBSUnitRelation::Npc: return TEXT("who.npc");
		case EBSUnitRelation::Neutral: return TEXT("who.neutral");
		case EBSUnitRelation::Hostile: return TEXT("who.hostile");
		case EBSUnitRelation::Dead: return TEXT("who.dead");
		default: return TEXT("who.player");
		}
	}

	bool Inside(const FBox2f& Rect, const FVector2f& Point)
	{
		return Point.X >= Rect.Min.X && Point.X < Rect.Max.X && Point.Y >= Rect.Min.Y && Point.Y < Rect.Max.Y;
	}
}

// ---------------------------------------------------------------------------------------------- bar motion

float FBSBarMotion::Update(float Fraction, double Now, float& OutTrailEnd, float& OutTrailAlpha)
{
	Fraction = Saturate(Fraction);
	if (!bStarted)
	{
		bStarted = true;
		Shown = Fraction;
		TrailStart = -1000.0;
		GrowStart = -1000.0;
	}
	if (Fraction < Shown - 0.0005f)
	{
		// A loss: the bar drops at once; what was lost stays white for a moment, then shrinks and fades.
		if (Now - TrailStart > 0.35)
		{
			TrailFrom = Shown;
		}
		TrailStart = Now;
		Shown = Fraction;
		GrowStart = -1000.0;
	}
	else if (Fraction > Shown + 0.0005f)
	{
		GrowFrom = Shown;
		GrowStart = Now;
		Shown = Fraction;
	}

	float Drawn = Shown;
	const float Growing = static_cast<float>(Now - GrowStart);
	if (Growing < 0.2f)
	{
		Drawn = FMath::Lerp(GrowFrom, Shown, EaseOut(Growing / 0.2f));
	}

	const float Trailing = static_cast<float>(Now - TrailStart);
	if (Trailing < 0.1f)
	{
		OutTrailEnd = TrailFrom;
		OutTrailAlpha = 1.f;
	}
	else if (Trailing < 0.35f)
	{
		const float Share = (Trailing - 0.1f) / 0.25f;
		OutTrailEnd = FMath::Lerp(TrailFrom, Shown, EaseOut(Share));
		OutTrailAlpha = 1.f - Share;
	}
	else
	{
		OutTrailEnd = Shown;
		OutTrailAlpha = 0.f;
	}
	return Drawn;
}

// ---------------------------------------------------------------------------------------------- a part

void SBSHudPart::Init(UBSUISubsystem* InOwner, FName InPart, FName InGroup)
{
	Owner = InOwner;
	Part = InPart;
	GroupName = InGroup;
}

FVector2D SBSHudPart::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return FVector2D::ZeroVector;
	}
	const FBSUIGroup& Group = Subsystem->GetStyle().Group(GroupName);
	return FVector2D(Group.Size.X, Group.Size.Y);
}

int32 SBSHudPart::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !Subsystem->GetStyle().IsLoaded())
	{
		return LayerId;
	}
	const FBSUIModel& Model = Subsystem->GetModel();
	if (!WantsPaint(Model))
	{
		return LayerId;
	}
	const FBSUICostScope Cost(Part);
	FBSUIStyle& Style = Subsystem->GetStyle();
	FBSUIPaint Paint(Style, AllottedGeometry, OutDrawElements, LayerId + 1, InWidgetStyle.GetColorAndOpacityTint().A);
	// The pointer is known in desktop space, which is this widget's tick geometry; the paint geometry is the window's.
	PaintPart(Paint, Model, Style.Group(GroupName), FVector2f(GetTickSpaceGeometry().AbsoluteToLocal(Subsystem->GetPointerAbsolute())));
	if (const auto Drag = GetMetaData<FBSWindowDrag>())
	{
		Drag->Header(Paint.HeaderFrame);
	}
	return Paint.GetLayer();
}

void SBSHudPart::Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const
{
	if (WantsPaint(Model))
	{
		Out.Add(FBox2f(FVector2f::ZeroVector, Group.Size));
	}
}

bool SBSHudPart::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	static const FName Plate(TEXT("plate"));
	return Inside(Group.Part(Plate), Local);
}

FReply SBSHudPart::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !WantsPaint(Subsystem->GetModel()))
	{
		return FReply::Unhandled();
	}
	const FBSUIGroup& Group = Subsystem->GetStyle().Group(GroupName);
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		// On a player's frame or portrait: what can be asked of him (a group of real players; nothing in single player).
		UBSUIGroupPanel* Panel = UBSUIGroupPanel::Get(Subsystem);
		if (Panel && Panel->ClickPart(Part, Group, Local, FVector2f(MouseEvent.GetScreenSpacePosition())))
		{
			return FReply::Handled();
		}
	}
	if (!IsSolidAt(Group, Local))
	{
		// (Beside the icons of the player's effects are the group's frames, under the same part of the picture.)
		static const FName Blessings(TEXT("blessings"));
		return Part == Blessings ? BSUIPressUnder(*this, MouseEvent) : FReply::Unhandled();
	}
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		OnClicked(Group, Local, MouseEvent);
	}
	// A click on the HUD never reaches the world.
	return FReply::Handled();
}

FReply SBSHudPart::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !WantsPaint(Subsystem->GetModel()))
	{
		return FReply::Unhandled();
	}
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	return IsSolidAt(Subsystem->GetStyle().Group(GroupName), Local) ? FReply::Handled() : FReply::Unhandled();
}

FReply SBSHudPart::OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return OnMouseButtonDown(MyGeometry, MouseEvent);
}

// ---------------------------------------------------------------------------------------------- unit frames

namespace
{
	/**
	 * The gallop's charge (BSMountComponent), a thin bar under the player's frame while he rides: gold whenever a gallop
	 * can begin (the charge at or over the floor, BSMountSettings.GallopChargeFloor, 2 Dec 2026), draining while he
	 * gallops, dimmer only under the floor, where Shift does nothing yet. A small gold tick marks the floor. It comes and
	 * goes with the seat.
	 */
	void PaintGallopCharge(FBSUIPaint& Paint, const FBSUIGroup& Group, const UBSMountComponent* Mount, double Now)
	{
		const float Seated = Mount && Mount->HasMount() ? FMath::Clamp(Mount->GetSeatAlpha(), 0.f, 1.f) : 0.f;
		if (Seated <= 0.f)
		{
			return;
		}
		FBSUIStyle& Style = Paint.Style;
		const float WasAlpha = Paint.Alpha;
		Paint.Alpha *= Seated;
		// Under the plate, as long as the health bar above it, clear of the level's badge.
		const FBox2f Health = Group.Part(TEXT("health"));
		const FBox2f Bar(FVector2f(Health.Min.X + 2.f, Group.Size.Y - 2.f), FVector2f(Health.Max.X - 2.f, Group.Size.Y + 3.f));
		Paint.Fill(Bar.ExpandBy(1.f), Style.Color(TEXT("ink.gold"), 0.9f));
		Paint.Fill(Bar, Style.Color(TEXT("cloak.900"), 0.92f));
		const EBSGallopState State = Mount->GetGallopState();
		const float Charge = FMath::Clamp(Mount->GetGallopCharge(), 0.f, 1.f);
		if (Charge > 0.f)
		{
			const FBox2f Fill(Bar.Min, FVector2f(FMath::Lerp(Bar.Min.X, Bar.Max.X, Charge), Bar.Max.Y));
			if (State == EBSGallopState::Recovering)
			{
				const FLinearColor Top = Style.Color(TEXT("focus"), 0.45f);
				const FLinearColor Bottom = Style.Color(TEXT("ink.gold"), 0.55f);
				Paint.Gradient(Fill, Top, Top, Bottom, Bottom, true);
			}
			else
			{
				const FLinearColor Top = Style.Color(TEXT("focus.ring"));
				const FLinearColor Bottom = Style.Color(TEXT("focus"));
				Paint.Gradient(Fill, Top, Top, Bottom, Bottom, true);
				if (State == EBSGallopState::Galloping)
				{
					// The draining end burns brighter, with a quick flicker.
					const float Flicker = 0.65f + 0.35f * FMath::Sin(static_cast<float>(Now) * 2.f * UE_PI * 3.f);
					const FBox2f Head(FVector2f(FMath::Max(Fill.Max.X - 3.f, Fill.Min.X), Fill.Min.Y - 1.f), FVector2f(Fill.Max.X, Fill.Max.Y + 1.f));
					Paint.Fill(Head, FLinearColor(1.f, 0.97f, 0.86f, Flicker));
				}
			}
		}
		// The floor: a gallop begins from here on.
		const float Floor = UBSMountComponent::GetGallopChargeFloor();
		if (Floor > 0.f && Floor < 1.f)
		{
			const float At = FMath::Lerp(Bar.Min.X, Bar.Max.X, Floor);
			Paint.Fill(FBox2f(FVector2f(At - 0.75f, Bar.Min.Y - 2.f), FVector2f(At + 0.75f, Bar.Max.Y + 1.f)), Style.Color(TEXT("ink.gold"), 0.95f));
		}
		Paint.Alpha = WasAlpha;
	}
}

bool SBSUnitFrame::IsTargetFrame() const
{
	static const FName Target(TEXT("target"));
	return Part == Target;
}

bool SBSUnitFrame::WantsPaint(const FBSUIModel& Model) const
{
	return IsTargetFrame() ? Model.Target.bValid : Model.Player.bValid;
}

void SBSUnitFrame::OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent)
{
	// A click on the player's own frame targets the player, as in every classic MMO.
	UBSUISubsystem* Subsystem = Owner.Get();
	if (Subsystem && !IsTargetFrame())
	{
		Subsystem->SetTarget(Subsystem->GetHero());
	}
}

void SBSUnitFrame::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const bool bTarget = IsTargetFrame();
	const FBSUIUnitState& Unit = bTarget ? Model.Target : Model.Player;
	FBSUIStyle& Style = Paint.Style;

	if (bTarget)
	{
		// The frame comes up in a tenth of a second.
		Paint.Alpha *= EaseOut(static_cast<float>(Model.Now - Model.TargetSince) / 0.1f);
	}
	if (LastUnitName != Unit.Name)
	{
		LastUnitName = Unit.Name;
		HealthMotion = FBSBarMotion();
	}

	Paint.Piece(TEXT("plate_hud"), Group.Part(TEXT("plate")));

	// The portrait: a picture through a disc, with its ring.
	const FBox2f Portrait = Group.Part(TEXT("portrait"));
	const FVector2f PortraitCentre = Portrait.GetCenter();
	const float PortraitRadius = Portrait.GetSize().X * 0.5f;
	Paint.DiscFill(PortraitCentre, PortraitRadius, Style.Color(TEXT("cloak.900")));
	// Never an empty ring: a unit with no portrait the kit has (a townsperson, a quest's object) shows the fallback.
	Paint.DiscPiece(BSUIShownPortrait(Style, Unit.Portrait), PortraitCentre, PortraitRadius, Unit.bDead ? FLinearColor(0.45f, 0.45f, 0.5f, 1.f) : FLinearColor::White);
	const float Share = Unit.MaxHealth > 0.f ? Saturate(Unit.Health / Unit.MaxHealth) : 0.f;
	FLinearColor RingTint = FLinearColor::White;
	if (!bTarget && Share < 0.25f && !Unit.bDead)
	{
		// Under a quarter of health the player's ring pulses red once a second.
		const float Pulse = 0.5f + 0.5f * FMath::Sin(static_cast<float>(Model.Now) * 2.f * UE_PI);
		RingTint = FMath::Lerp(FLinearColor::White, Style.Color(TEXT("danger")), Pulse);
	}
	Paint.Piece(bTarget ? TEXT("ring_portrait_60") : TEXT("ring_portrait_76"), Group.Part(TEXT("ring")), RingTint);

	const FLinearColor Ivory = Style.Color(TEXT("ivory"));
	const FLinearColor Dim = Style.Color(TEXT("ivory.dim"));

	if (!bTarget)
	{
		Paint.Piece(TEXT("orn_finial"), Group.Part(TEXT("finial")));
		const FBox2f Badge = Group.Part(TEXT("level"));
		Paint.Piece(TEXT("badge_level"), Badge);
		if (Unit.Level > 0)
		{
			Paint.Text(FString::FromInt(Unit.Level), Style.Type(TEXT("tiny")), Badge, Ivory, EBSUIAlign::Centre, false);
		}
		// The name, and the class at the row's right end.
		FBox2f NameRect = Group.Part(TEXT("name"));
		if (!Unit.ClassName.IsEmpty())
		{
			const FBSUITypeStyle& Small = Style.Type(TEXT("small"));
			const float ClassWidth = Paint.Measure(Unit.ClassName, Small.Font);
			Paint.Text(Unit.ClassName, Small, NameRect, Dim, EBSUIAlign::Right, false);
			NameRect.Max.X -= ClassWidth + 8.f;
		}
		Paint.Text(Unit.Name, Style.Type(TEXT("unit.name")), NameRect, Ivory);
		if (Model.bPlayerLeads)
		{
			// The leader's laurel on the plate's upper right corner while he has a party.
			const FBox2f Plate = Group.Part(TEXT("plate"));
			Paint.Piece(TEXT("orn_laurel"), FBox2f(FVector2f(Plate.Max.X - 36.f, Plate.Min.Y - 23.f), FVector2f(Plate.Max.X, Plate.Min.Y + 13.f)));
		}
	}
	else
	{
		// The name in the colour of who it is; at the row's right end its kind or class, small, and its level. A name
		// too long for its room takes a smaller size; if it is too long even then, the kind gives it its room, and only
		// then is it cut (polish-002: "Greater Driftsto..."; BSUITargetNames measures every name this way).
		const FBox2f LevelRect = Group.Part(TEXT("level"));
		float LevelWidth = 0.f;
		if (Unit.Level > 0)
		{
			const FBSUITypeStyle& LevelType = Style.Type(TEXT("small.bold"));
			LevelWidth = Paint.Measure(FString::FromInt(Unit.Level), LevelType.Font);
			Paint.Text(FString::FromInt(Unit.Level), LevelType, LevelRect, Dim, EBSUIAlign::Right, false);
		}
		const FBSUITargetNameFit Fit = BSUIFitTargetName(Style, Group, Unit.Name, Unit.ClassName, LevelWidth, Paint.GetScale(), UBSUISettings::Get()->TargetNameMinPx);
		if (Fit.bKind)
		{
			Paint.Text(Unit.ClassName, Style.Type(TEXT("small")), Fit.KindRect, Dim, EBSUIAlign::Right, false);
		}
		Paint.Text(Unit.Name, Fit.NameType, Fit.NameRect, Style.Color(RelationToken(Unit.bDead ? EBSUnitRelation::Dead : Unit.Relation)));
	}

	// Health: the track, the white trail of a loss, the fill, the number.
	const FBox2f Health = Group.Part(TEXT("health"));
	float TrailEnd = 0.f;
	float TrailAlpha = 0.f;
	const float Drawn = HealthMotion.Update(Share, Model.Now, TrailEnd, TrailAlpha);
	Paint.Piece(TEXT("bar_track_16"), Health);
	if (TrailAlpha > 0.f && TrailEnd > Drawn)
	{
		Paint.BarFill(TEXT("bar_fill_12_tint"), Health, TrailEnd, Style.Color(TEXT("loss"), TrailAlpha));
	}
	const FLinearColor HealthColor = (bTarget && Unit.Relation == EBSUnitRelation::Hostile) ? Style.Color(TEXT("who.hostile")) : Style.Color(TEXT("health"));
	Paint.BarFill(TEXT("bar_fill_12_tint"), Health, Drawn, HealthColor);
	const FString Value = Unit.bDead ? FString(BSLOC("Dead"))
		: Unit.bIsPlayer ? FString::Printf(TEXT("%s / %s"), *Grouped(FMath::RoundToInt32(Unit.Health)), *Grouped(FMath::RoundToInt32(Unit.MaxHealth)))
		: FString::Printf(TEXT("%d %%"), FMath::RoundToInt32(Share * 100.f));
	Paint.Text(Value, Style.Type(TEXT("bar.value")), Health, Ivory, EBSUIAlign::Centre, false);

	if (Unit.bHasResource)
	{
		const float ResourceShare = Unit.MaxResource > 0.f ? Saturate(Unit.Resource / Unit.MaxResource) : 0.f;
		Paint.Bar(TEXT("bar_track_10"), TEXT("bar_fill_6_tint"), Group.Part(TEXT("resource")), ResourceShare,
			Style.Color(Unit.ResourceToken.IsNone() ? FName(TEXT("focus")) : Unit.ResourceToken));
	}
	if (!bTarget)
	{
		const UBSUISubsystem* Subsystem = Owner.Get();
		PaintGallopCharge(Paint, Group, Subsystem ? Subsystem->GetHeroMount(Subsystem->GetHero()) : nullptr, Model.Now);
	}
	if (bTarget && Unit.bCasting && !Unit.CastName.IsEmpty())
	{
		// The target is about to do something: its bar fills in the warning's colour where a resource bar would
		// be, and the thing's name stands under the frame.
		const bool bFoe = Unit.Relation == EBSUnitRelation::Hostile;
		const FBox2f Bar = Group.Part(TEXT("resource"));
		Paint.Bar(TEXT("bar_track_10"), TEXT("bar_fill_6_tint"), Bar, Saturate(Unit.CastShare), Style.Color(bFoe ? TEXT("danger") : TEXT("cast")));
		const FBSUITypeStyle Warning = Style.Outlined(Style.Type(TEXT("small.bold")));
		Paint.Text(Unit.CastName, Warning, FBox2f(FVector2f(Bar.Min.X, Group.Size.Y + 2.f), FVector2f(Bar.Max.X, Group.Size.Y + 2.f + Warning.LinePx)),
			Style.Color(bFoe ? TEXT("rune.amber") : TEXT("ivory")), EBSUIAlign::Left, false);
	}
}

// ---------------------------------------------------------------------------------------------- action bar

FBox2f SBSActionBar::SlotRect(const FBSUIGroup& Group, int32 Index)
{
	const FBox2f First = Group.Part(TEXT("slot"));
	const FVector2f Shift = Group.RepeatPitch * static_cast<float>(Index);
	return FBox2f(First.Min + Shift, First.Max + Shift);
}

void SBSActionBar::PaintSlot(FBSUIPaint& Paint, const FBox2f& Rect, const FBSUIActionSlot& Slot, bool bHover, double Now)
{
	FBSUIStyle& Style = Paint.Style;
	const float Size = Rect.GetSize().X;
	const float K = Size / 52.f;
	const bool bEmpty = Slot.Icon.IsNone();
	const float SincePress = static_cast<float>(Now - Slot.PressedAt);

	if (bEmpty)
	{
		Paint.Piece(TEXT("slot_empty"), Rect);
		if (SincePress < 0.12f)
		{
			Paint.Piece(TEXT("slot_line_pressed"), Rect, FLinearColor(1.f, 1.f, 1.f, 1.f - SincePress / 0.12f));
		}
	}
	else
	{
		if (Slot.bActive)
		{
			// Switched on: the amber glow behind, breathing every 0.9 s.
			const float Pulse = 0.85f + 0.15f * FMath::Sin(static_cast<float>(Now) * 2.f * UE_PI / 0.9f);
			Paint.Piece(TEXT("slot_active"), Rect.ExpandBy(10.f * K), FLinearColor(1.f, 1.f, 1.f, Pulse));
		}
		Paint.Piece(TEXT("slot_normal"), Rect);

		FBox2f Icon = Rect.ExpandBy(-3.f * K);
		if (SincePress < 0.06f)
		{
			Icon = Icon.ExpandBy(-1.4f * K);
		}
		FLinearColor Tint = FLinearColor::White;
		if (!Slot.bUsable || Slot.bLocked)
		{
			Tint = FLinearColor(0.3f, 0.3f, 0.32f, 1.f);
		}
		else if (Slot.bNoResource)
		{
			Tint = FLinearColor(0.35f, 0.5f, 0.85f, 1.f);
		}
		else if (Slot.bOutOfRange)
		{
			Tint = FLinearColor(0.5f, 0.5f, 0.55f, 1.f);
		}
		Paint.Item(Slot.Icon, Icon, Slot.Quality, false, Tint);

		if (Slot.CooldownLeft > 0.f && Slot.CooldownTotal > 0.f)
		{
			Paint.Wedge(Icon, Slot.CooldownLeft / Slot.CooldownTotal, Style.Color(TEXT("cloak.950"), Slot.bGlobalCooldown ? 0.45f : Style.Opacity(TEXT("cooldown"), 0.72f)));
			if (!Slot.bGlobalCooldown && Slot.CooldownLeft > 1.5f)
			{
				Paint.Text(FString::FromInt(FMath::CeilToInt32(Slot.CooldownLeft)), Style.Type(TEXT("cooldown")), Icon, Style.Color(TEXT("ivory")), EBSUIAlign::Centre, false);
			}
		}
		if (Slot.bLocked)
		{
			const FVector2f Centre = Rect.GetCenter();
			const FVector2f Half(12.f * K, 12.f * K);
			Paint.Piece(TEXT("icon_lock"), FBox2f(Centre - Half, Centre + Half));
		}
		// An item's quality on its edge, as in the bag (bag-001); faint with its greyed icon when none is left.
		const float Before = Paint.Alpha;
		Paint.Alpha *= Slot.bUsable ? 1.f : 0.5f;
		BSUIPaintItemQuality(Paint, Rect, Slot.Quality);
		Paint.Alpha = Before;
		Paint.Piece(SincePress < 0.12f ? TEXT("slot_line_pressed") : (bHover ? TEXT("slot_line_hover") : TEXT("slot_line")), Rect);
	}

	// The key at the top right, three pixels in; a count at the bottom right.
	const FBSUITypeStyle Tiny = bEmpty ? Style.Type(TEXT("tiny")) : Style.Outlined(Style.Type(TEXT("tiny")));
	if (!Slot.KeyLabel.IsEmpty())
	{
		const FLinearColor KeyColor = Slot.bOutOfRange ? Style.Color(TEXT("danger")) : Style.Color(bEmpty ? FName(TEXT("ivory.faint")) : FName(TEXT("ivory")));
		// The short binding can still be wider than the slot after translation (QA-HUD-002).
		// Keep the full label and the original hit target. Allow a second line for CJK key names.
		const FBox2f KeyBox(FVector2f(Rect.Min.X + 3.f * K, Rect.Min.Y + 2.f),
			FVector2f(Rect.Max.X - 4.f * K, Rect.Min.Y + 2.f + Tiny.LinePx));
		const float Room = KeyBox.GetSize().X;
		if (Paint.Measure(Slot.KeyLabel, Tiny.Font) <= Room)
		{
			Paint.Text(Slot.KeyLabel, Tiny, KeyBox, KeyColor, EBSUIAlign::Right, false);
		}
		else
		{
			TArray<FString> Rows;
			FBSUIPaint::WrapText(Slot.KeyLabel, Tiny.Font, Room, Paint.GetScale(), 2, Rows);
			for (int32 Row = 0; Row < Rows.Num(); ++Row)
			{
				const FString Label = FBSText::Raw(Rows[Row]);
				bool bFits = false;
				const FBSUITypeStyle Fit = FBSUIPaint::FitType(Style, Label, Tiny, Room, Paint.GetScale(), 9.f, bFits);
				const FVector2f Offset(0.f, Row * Tiny.LinePx);
				Paint.Text(Label, Fit, FBox2f(KeyBox.Min + Offset, KeyBox.Max + Offset), KeyColor, EBSUIAlign::Right, !bFits);
			}
		}
	}
	// An item's count shows even at 0 (greyed with its icon until more come); a skill's count shows only above 0.
	if (Slot.Count > 0 || (!Slot.ItemId.IsNone() && !bEmpty))
	{
		Paint.Text(FString::FromInt(Slot.Count), Tiny, FBox2f(FVector2f(Rect.Min.X + 4.f, Rect.Max.Y - 3.f - Tiny.LinePx), FVector2f(Rect.Max.X - 5.f * K, Rect.Max.Y - 3.f)), Style.Color(Slot.Count > 0 ? TEXT("ivory") : TEXT("ivory.faint")), EBSUIAlign::Right, false);
	}
}

void SBSActionBar::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	FBSUIStyle& Style = Paint.Style;
	Paint.Piece(TEXT("plate_hud"), Group.Part(TEXT("plate")));
	Paint.Piece(TEXT("orn_star"), Group.Part(TEXT("star_left")));
	Paint.Piece(TEXT("orn_star"), Group.Part(TEXT("star_right")));
	const int32 Count = FMath::Min(Group.RepeatCount, Model.Slots.Num());
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FBox2f Rect = SlotRect(Group, Index);
		const bool bHover = Inside(Rect, Pointer);
		// The place being dragged stays where it is, faint, until it is let go (BSUIActionBar.cpp).
		const float Before = Paint.Alpha;
		if (Index == Model.BarDragFrom)
		{
			Paint.Alpha *= 0.35f;
		}
		PaintSlot(Paint, Rect, Model.Slots[Index], bHover, Model.Now);
		Paint.Alpha = Before;
		FBSUITooltip Tip;
		// A skill's tooltip, or an item's for a place that holds one (its count as the bag holds it).
		const FName PlaceItem = Model.Slots[Index].ItemId;
		if (bHover && Model.BarDragFrom == INDEX_NONE && Owner.IsValid() && (Owner->BuildSlotTooltip(Index, Tip)
			|| (!PlaceItem.IsNone() && Owner->BuildItemTooltipById(PlaceItem, Model.Slots[Index].Count, Tip))))
		{
			Tip.Side = 1;
			Tip.Anchor = Paint.ToAbsolute(Rect);
			Owner->OfferTooltip(Tip);
		}
	}
	const FBox2f XpBar = Group.Part(TEXT("xp"));
	Paint.Bar(TEXT("bar_track_6"), TEXT("bar_fill_2_tint"), XpBar, Model.Experience, Style.Color(TEXT("xp")));
	// The bar's tooltip (board-001): the pointer need not hit its few pixels exactly.
	const FBox2f XpHover(XpBar.Min - FVector2f(0.f, 5.f), XpBar.Max + FVector2f(0.f, 5.f));
	FBSUITooltip XpTip;
	if (Inside(XpHover, Pointer) && Model.BarDragFrom == INDEX_NONE && Owner.IsValid() && Owner->BuildExperienceTooltip(XpTip))
	{
		// Above the whole bar, its places too: over the bar's own pixels it covered places 1 to 5 (the judge's look at
		// board-1; bag-001).
		const float BarTop = FMath::Min3(Group.Part(TEXT("plate")).Min.Y, SlotRect(Group, 0).Min.Y, XpBar.Min.Y);
		XpTip.Side = 1;
		XpTip.Anchor = Paint.ToAbsolute(FBox2f(FVector2f(XpBar.Min.X, BarTop), XpBar.Max));
		Owner->OfferTooltip(XpTip);
	}

	// What is being dragged off a place follows the pointer, as in the bag.
	if (Model.Slots.IsValidIndex(Model.BarDragFrom) && !Model.Slots[Model.BarDragFrom].Icon.IsNone())
	{
		const FVector2f Half(20.f, 20.f);
		Paint.Item(Model.Slots[Model.BarDragFrom].Icon, FBox2f(Pointer - Half, Pointer + Half), Model.Slots[Model.BarDragFrom].Quality);
		BSUIPaintItemQuality(Paint, FBox2f(Pointer - Half, Pointer + Half).ExpandBy(3.f), Model.Slots[Model.BarDragFrom].Quality);
	}

	// What a key would do now, in a small plate over the bar: the key, then the words. F for the thing or the
	// person in reach; Space for a falling hero who could open his glider, which comes first.
	const bool bAir = !Model.AirPromptText.IsEmpty();
	const FString& PromptWords = bAir ? Model.AirPromptText : Model.PromptText;
	Model.PromptAbsolute = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	// None under the menu and the settings: it stood half under their window (the judge's look, controls-001). None
	// under a thing's pictures either (the treasure map: "F Talk to Colm Briarley" stood under its Close, quests-002).
	if (!PromptWords.IsEmpty() && !Model.bMenuOpen && !Model.bSettingsOpen && Model.PicturesItem.IsNone())
	{
		// Bigger and easier to see: a plate 44 high where it
		// was 30, a key cap of 32 with a letter of 18 px where it was 22 with 14, the words at 20 px bold where they were
		// 16, a dark shade under the plate so that it stands off pale ground, and a short fade with a gold glow when its
		// words change. It stands 8 px over the action bar, clear of it, and ends under win.left at every size.
		// The key is the player's own (the Talk key, or Jump in the air: UBSKeyMap, controls-001).
		const FString KeyWords = bAir ? Model.AirPromptKey : Model.PromptKey;
		const FBSUITypeStyle Words = Style.Scaled(Style.Type(TEXT("body.bold")), 1.25f);
		const FBSUITypeStyle KeyType = Style.Scaled(Style.Type(TEXT("small.bold")), 18.f / 14.f);
		const float KeyWidth = FMath::Max(32.f, Paint.Measure(KeyWords, KeyType.Font) + 20.f);
		const float TextWidth = FMath::Min(Paint.Measure(PromptWords, Words.Font), 520.f);
		const float Width = 12.f + KeyWidth + 12.f + TextWidth + 20.f;
		const float Since = bAir ? 1.f : static_cast<float>(Model.Now - Model.PromptSince);
		const float In = FMath::Clamp(Since / 0.16f, 0.f, 1.f);
		const FVector2f Min(Group.Size.X * 0.5f - Width * 0.5f, -52.f + 6.f * (1.f - In) * (1.f - In));
		const FBox2f Plate(Min, Min + FVector2f(Width, 44.f));
		const bool bHover = !bAir && Inside(Plate, Pointer);
		const float Before = Paint.Alpha;
		Paint.Alpha *= In;
		Paint.Glow(Plate.GetCenter() + FVector2f(0.f, 2.f), FVector2f(Width * 0.5f + 34.f, 44.f), Style.Color(TEXT("cloak.950"), 0.62f), Style.Color(TEXT("cloak.950"), 0.f));
		// The glow of a prompt that has just come or changed: gold, gone after half a second.
		const float Flash = FMath::Clamp(1.f - Since / 0.55f, 0.f, 1.f);
		if (Flash > 0.f)
		{
			Paint.Glow(Plate.GetCenter(), FVector2f(Width * 0.5f + 26.f, 40.f), Style.Color(TEXT("rune.amber"), 0.5f * Flash), Style.Color(TEXT("rune.amber"), 0.f));
		}
		Paint.Piece(TEXT("plate_hud"), Plate);
		if (bHover || Model.bPromptChosen)
		{
			// Under the pointer (a click does what the key does), or naming what the player chose with a click: a gold line along its foot.
			// (The judge's look of 2 Dec 2026: at two pixels and three fifths of its strength the line was lost in the plate's
			// own border. It is four pixels and full gold, and the key's letter is gold with it.)
			Paint.Fill(FBox2f(FVector2f(Plate.Min.X + 10.f, Plate.Max.Y - 6.f), FVector2f(Plate.Max.X - 10.f, Plate.Max.Y - 2.f)), Style.Color(TEXT("thread.400"), bHover ? 1.f : 0.9f));
		}
		const FBox2f Key(FVector2f(Plate.Min.X + 10.f, Plate.Min.Y + 6.f), FVector2f(Plate.Min.X + 10.f + KeyWidth, Plate.Max.Y - 6.f));
		Paint.Piece(TEXT("plate_inset"), Key);
		Paint.Text(KeyWords, KeyType, Key, Style.Color((bHover || Model.bPromptChosen) ? TEXT("rune.core") : TEXT("thread.300")), EBSUIAlign::Centre, false);
		Paint.Text(PromptWords, Words, FBox2f(FVector2f(Key.Max.X + 12.f, Plate.Min.Y), FVector2f(Plate.Max.X - 12.f, Plate.Max.Y)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
		Paint.Alpha = Before;
		if (!bAir)
		{
			Model.PromptAbsolute = Paint.ToAbsolute(Plate);
		}
	}
}

// The action bar's mouse (a click on release, a drag of a place) is in SBSHudSkills.cpp, with the skills window.

// ---------------------------------------------------------------------------------------------- the small bar

FBox2f SBSMountBar::SlotRect(const FBSUIGroup& Group, int32 Index)
{
	const FBox2f First = Group.Part(TEXT("slot"));
	const FVector2f Shift = Group.RepeatPitch * static_cast<float>(Index);
	return FBox2f(First.Min + Shift, First.Max + Shift);
}

void SBSMountBar::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	Paint.Piece(TEXT("plate_hud"), Group.Part(TEXT("plate")));
	const FBox2f Mount = SlotRect(Group, 0);
	const FBox2f Glider = SlotRect(Group, 1);
	SBSActionBar::PaintSlot(Paint, Mount, Model.MountSlot, Inside(Mount, Pointer), Model.Now);
	FBSUITooltip Tip;
	if (Inside(Mount, Pointer) && Owner.IsValid() && Owner->BuildMountTooltip(Tip))
	{
		Tip.Side = 1;
		Tip.Anchor = Paint.ToAbsolute(Mount);
		Owner->OfferTooltip(Tip);
	}
	SBSActionBar::PaintSlot(Paint, Glider, Model.GliderSlot, Inside(Glider, Pointer), Model.Now);
	FBSUITooltip GliderTip;
	if (Inside(Glider, Pointer) && Owner.IsValid() && Owner->BuildGliderTooltip(GliderTip))
	{
		GliderTip.Side = 1;
		GliderTip.Anchor = Paint.ToAbsolute(Glider);
		Owner->OfferTooltip(GliderTip);
	}
}

void SBSMountBar::OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (Subsystem && Inside(SlotRect(Group, 0), Local))
	{
		Subsystem->ToggleMount();
	}
}

// ---------------------------------------------------------------------------------------------- cast bar

bool SBSCastBar::WantsPaint(const FBSUIModel& Model) const
{
	if (Model.Cast.EndKind == 0)
	{
		return true;
	}
	const float Since = static_cast<float>(Model.Now - Model.Cast.End);
	return Since >= 0.f && Since < (Model.Cast.EndKind == 1 ? 0.38f : 0.4f);
}

void SBSCastBar::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	FBSUIStyle& Style = Paint.Style;
	const FBSUICast& Cast = Model.Cast;
	const FBox2f Track = Group.Part(TEXT("track"));
	float Share = 1.f;
	float Flash = 0.f;
	FLinearColor Fill = Style.Color(TEXT("cast"));
	FString Time;

	if (Cast.EndKind == 0)
	{
		const float Elapsed = static_cast<float>(Model.Now - Cast.Start);
		Share = Cast.Seconds > 0.f ? Saturate(Elapsed / Cast.Seconds) : 1.f;
		Time = BSFMT("{Seconds} s", { TEXT("Seconds"), FMath::Max(Cast.Seconds - Elapsed, 0.f), 1 });
	}
	else
	{
		const float Since = static_cast<float>(Model.Now - Cast.End);
		Share = Cast.EndFraction;
		if (Cast.EndKind == 1)
		{
			// Done: a short flash, then gone.
			Flash = 1.f - Saturate(Since / 0.18f);
			Paint.Alpha *= 1.f - Saturate((Since - 0.18f) / 0.2f);
		}
		else
		{
			Fill = Style.Color(TEXT("danger"));
			Paint.Alpha *= 1.f - Saturate(Since / 0.4f);
			Time = BSLOC("Interrupted");
		}
	}

	Paint.Text(Cast.Name, Style.Outlined(Style.Type(TEXT("small.bold"))), Group.Part(TEXT("label")), Style.Color(TEXT("ivory")), EBSUIAlign::Centre);
	Paint.Piece(TEXT("bar_track_16"), Track);
	Paint.BarFill(TEXT("bar_fill_12_tint"), Track, Share, Fill);
	if (Flash > 0.f)
	{
		Paint.BarFill(TEXT("bar_fill_12_tint"), Track, Share, Style.Color(TEXT("rune.core"), Flash * 0.7f));
	}
	if (Cast.EndKind == 0)
	{
		// The bright head at the fill's end.
		const float HeadX = Track.Min.X + 2.f + (Track.GetSize().X - 4.f) * Share;
		Paint.PieceAt(TEXT("bar_head"), FVector2f(HeadX, Track.GetCenter().Y));
	}
	Paint.Text(Time, Style.Type(TEXT("bar.value")), Track, Style.Color(TEXT("ivory")), EBSUIAlign::Centre, false);
}

// ---------------------------------------------------------------------------------------------- minimap

namespace
{
	enum class EMinimapRound : uint8 { ZoomIn, ZoomOut, Day, Mail };

	struct FMinimapRound
	{
		EMinimapRound Kind;
		FVector2f Centre;
		float Radius = 11.f;
	};

	/** Round controls on the rim: closer, farther, the day's mark, and the mail under it. */
	void MinimapRounds(const FBox2f& Ring, TArray<FMinimapRound, TInlineAllocator<4>>& Out)
	{
		const FVector2f Centre = Ring.GetCenter();
		const float Radius = 13.f;
		const float Side = Ring.GetSize().X * 0.5f - 8.f;
		const FVector2f Zoom(Centre.X + Side, Centre.Y + 36.f);
		const FVector2f Day(Centre.X + Side - 10.f, Centre.Y - Ring.GetSize().Y * 0.5f + 24.f);
		Out.Add({ EMinimapRound::ZoomIn, Zoom, Radius });
		Out.Add({ EMinimapRound::ZoomOut, Zoom + FVector2f(0.f, 28.f), Radius });
		Out.Add({ EMinimapRound::Day, Day, Radius });
		// Under the sun, and just clear of the ring and of the lower zoom button.
		const float Clear = Radius + Ring.GetSize().X * 0.5f + 2.f;
		const float Across = Day.X - Centre.X;
		const float Drop = FMath::Sqrt(FMath::Max(Clear * Clear - Across * Across, 0.f));
		const FVector2f ZoomOut = Zoom + FVector2f(0.f, 28.f);
		const float Apart = Radius * 2.f + 4.f;
		const float Beside = FMath::Sqrt(FMath::Max(Apart * Apart - FMath::Square(Day.X - ZoomOut.X), 0.f));
		Out.Add({ EMinimapRound::Mail, FVector2f(Day.X, FMath::Max(Centre.Y + Drop, ZoomOut.Y + Beside)), Radius });
	}

	bool InRound(const FMinimapRound& Round, const FVector2f& Local)
	{
		return FVector2f::DistSquared(Local, Round.Centre) <= Round.Radius * Round.Radius;
	}

	struct FDayRead
	{
		float Hour = 14.5f;
		float Sun = 90.f;
		EBSWeatherKind Weather = EBSWeatherKind::Clear;
	};

	FDayRead ReadDay(const UWorld* World)
	{
		FDayRead Day;
		Day.Sun = BSSun::Degrees(World);
		if (const ABSSky* Sky = BSSun::Sky(World))
		{
			Day.Hour = Sky->TimeOfDay;
		}
		if (World)
		{
			if (const ABSGameState* State = World->GetGameState<ABSGameState>())
			{
				if (State->IsWorldCycleEnabled())
				{
					Day.Hour = State->GetWorldTimeOfDay();
					Day.Weather = State->GetWorldWeather();
				}
			}
		}
		return Day;
	}

	const TCHAR* DayPhase(float Hour)
	{
		const float Wrapped = FMath::Fmod(Hour + 24.f, 24.f);
		if (Wrapped < 5.f || Wrapped >= 20.f) return BSLOC("Night");
		if (Wrapped < 8.f) return BSLOC("Dawn");
		if (Wrapped < 17.f) return BSLOC("Day");
		return BSLOC("Dusk");
	}

	const TCHAR* WeatherWord(EBSWeatherKind Weather)
	{
		switch (Weather)
		{
		case EBSWeatherKind::Overcast: return BSLOC("Overcast");
		case EBSWeatherKind::Mist: return BSLOC("Mist");
		case EBSWeatherKind::Storm: return BSLOC("Storm");
		default: return BSLOC("Clear");
		}
	}

	void PaintMark(FBSUIPaint& Paint, const FVector2f& Centre, float Radius, const FLinearColor& Ink, const FLinearColor& Ground, const FDayRead& Day)
	{
		const float Hour = FMath::Fmod(Day.Hour + 24.f, 24.f);
		const bool bNight = Hour < 5.f || Hour >= 20.f;
		if (Day.Weather == EBSWeatherKind::Storm)
		{
			Paint.DiscFill(Centre, Radius * 0.42f, Ink.CopyWithNewOpacity(0.85f));
			Paint.Fill(FBox2f(Centre + FVector2f(-1.2f, -3.2f), Centre + FVector2f(0.4f, 3.4f)), FLinearColor(0.95f, 0.86f, 0.45f, 1.f));
			return;
		}
		if (Day.Weather == EBSWeatherKind::Overcast || Day.Weather == EBSWeatherKind::Mist)
		{
			const FLinearColor Cloud = Day.Weather == EBSWeatherKind::Mist ? FLinearColor(0.78f, 0.82f, 0.86f, 0.95f) : FLinearColor(0.55f, 0.58f, 0.62f, 1.f);
			Paint.DiscFill(Centre + FVector2f(-2.2f, 0.4f), Radius * 0.34f, Cloud);
			Paint.DiscFill(Centre + FVector2f(2.4f, -0.2f), Radius * 0.28f, Cloud);
			return;
		}
		if (bNight || Day.Sun < 0.f)
		{
			Paint.DiscFill(Centre, Radius * 0.40f, Ink);
			Paint.DiscFill(Centre + FVector2f(2.1f, -1.1f), Radius * 0.34f, Ground);
			return;
		}
		const bool bLow = Hour < 8.f || Hour >= 17.f || Day.Sun < 12.f;
		const FLinearColor Sun = bLow ? FLinearColor(0.95f, 0.62f, 0.28f, 1.f) : FLinearColor(0.98f, 0.84f, 0.42f, 1.f);
		Paint.DiscFill(Centre, bLow ? Radius * 0.30f : Radius * 0.36f, Sun);
		if (!bLow)
		{
			const float Arm = Radius * 0.62f;
			Paint.Fill(FBox2f(Centre + FVector2f(-Arm, -0.7f), Centre + FVector2f(Arm, 0.7f)), Sun);
			Paint.Fill(FBox2f(Centre + FVector2f(-0.7f, -Arm), Centre + FVector2f(0.7f, Arm)), Sun);
			Paint.DiscFill(Centre, Radius * 0.36f, Sun);
		}
	}
}

bool SBSMinimap::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	const FBox2f Ring = Group.Part(TEXT("ring"));
	const float Radius = Ring.GetSize().X * 0.5f;
	if (FVector2f::DistSquared(Local, Ring.GetCenter()) <= Radius * Radius)
	{
		return true;
	}
	TArray<FMinimapRound, TInlineAllocator<4>> Rounds;
	MinimapRounds(Ring, Rounds);
	for (const FMinimapRound& Round : Rounds)
	{
		if (InRound(Round, Local))
		{
			return true;
		}
	}
	// The zone's plate as it is drawn now: it only grows down, by a second row for a long name, so only a point under
	// its one-row place needs the name laid out.
	FBox2f Plate = Group.Part(TEXT("zone"));
	if (Local.X < Plate.Min.X || Local.X > Plate.Max.X || Local.Y < Plate.Min.Y)
	{
		return false;
	}
	if (Inside(Plate, Local))
	{
		return true;
	}
	if (const UBSUISubsystem* Subsystem = Owner.Get())
	{
		FBSUIZoneLayout Zone;
		BSUILayZone(Subsystem->GetStyle(), FMath::Max(Subsystem->GetModel().Scale, 0.01f), Subsystem->GetModel().RegionName, Zone);
		Plate = Zone.Plate;
	}
	return Inside(Plate, Local);
}

void SBSMinimap::OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* UI = Owner.Get();
	if (!UI) return;
	const FBox2f Ring = Group.Part(TEXT("ring"));
	TArray<FMinimapRound, TInlineAllocator<4>> Rounds;
	MinimapRounds(Ring, Rounds);
	for (const FMinimapRound& Round : Rounds)
	{
		if (!InRound(Round, Local))
		{
			continue;
		}
		if (Round.Kind == EMinimapRound::Day)
		{
			const FDayRead Day = ReadDay(UI->GetWorld());
			const float Wrapped = FMath::Fmod(Day.Hour + 24.f, 24.f);
			const int32 Hour = FMath::FloorToInt(Wrapped);
			const int32 Minute = FMath::Clamp(FMath::RoundToInt(FMath::Frac(Wrapped) * 60.f), 0, 59);
			UI->ShowToast(DayPhase(Day.Hour), FString::Printf(TEXT("%02d:%02d  %s"), Hour, Minute, WeatherWord(Day.Weather)), NAME_None, 3.5f);
			UI->PlaySound(TEXT("click"));
			return;
		}
		if (Round.Kind == EMinimapRound::Mail)
		{
			UI->SetMailOpen(!UI->GetModel().bMailOpen);
			return;
		}
		const UBSUISettings* Settings = UI->GetSettings();
		const int32 Steps = Settings ? Settings->MinimapZoomSteps.Num() : 0;
		const bool bCan = Round.Kind == EMinimapRound::ZoomIn ? UI->GetModel().MinimapStep > 0 : UI->GetModel().MinimapStep < Steps - 1;
		if (!bCan)
		{
			UI->PlaySound(TEXT("error"));
			return;
		}
		UI->ZoomMinimap(Round.Kind == EMinimapRound::ZoomIn ? -1 : 1);
		UI->PlaySound(TEXT("click"));
		return;
	}
	const FBSUIModel& Model = UI->GetModel();
	const FBox2f Map = Group.Part(TEXT("map"));
	const FVector2f Relative = Local - Map.GetCenter();
	// The signs as they are drawn: a click comes before the frame's game step, so the model is still the one the picture was
	// painted from. The uppermost one the pointer is on (the chosen quest's own is over all the others), else the nearest
	// within reach.
	const FBSUIMapMark* Picked = nullptr;
	TArray<FBSUIMinimapSign> Signs;
	FBSUIMapSigns::LayMinimap(*UI, Signs);
	float Nearest = 14.f;
	for (int32 Index = Signs.Num() - 1; Index >= 0; --Index)
	{
		const FBSUIMinimapSign& Sign = Signs[Index];
		const FBSUIMapMark* Mark = Model.Marks.IsValidIndex(Sign.Mark) ? &Model.Marks[Sign.Mark] : nullptr;
		const FVector2f From = Relative - Sign.At;
		if (Sign.bGuide ? From.Size() <= 17.f : Mark && FBSUIMapSigns::Covers(*Mark, From, Sign.Size))
		{
			Picked = Mark && !Mark->QuestId.IsNone() ? Mark : nullptr;
			break;
		}
		if (Mark && !Mark->QuestId.IsNone() && From.Size() <= Nearest)
		{
			Nearest = From.Size();
			Picked = Mark;
		}
	}
	if (Picked)
	{
		UI->TrackMarker(*Picked);
		UI->PlaySound(TEXT("click"));
	}
}

FReply SBSMinimap::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return FReply::Unhandled();
	}
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	if (!IsSolidAt(Subsystem->GetStyle().Group(GroupName), Local))
	{
		return FReply::Unhandled();
	}
	// Wheel up looks closer.
	Subsystem->ZoomMinimap(MouseEvent.GetWheelDelta() > 0.f ? -1 : 1);
	return FReply::Handled();
}

void SBSMinimap::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	FBSUIStyle& Style = Paint.Style;
	const UBSUISettings* Settings = Subsystem->GetSettings();
	const FBox2f Map = Group.Part(TEXT("map"));
	const FVector2f Centre = Map.GetCenter();
	const float Radius = Map.GetSize().X * 0.5f;
	const float CmPerPixel = FMath::Max(Model.MinimapCmPerPixel, 1.f);

	// The zone map through a disc, the player in the middle, north up. A plain parchment while there is no picture.
	Paint.DiscFill(Centre, Radius, Style.Color(TEXT("cloak.900")));
	// The disc's middle: the hero, or where a test says he stands (BSUIMapAt); the picture, the dots and the marks all go by it.
	const FVector2f Hero = Subsystem->GetMapHero();
	if (Style.Piece(Settings->MapPiece).Source == EBSUIPieceSource::Missing)
	{
		Paint.DiscFill(Centre, Radius, Style.Color(TEXT("stone.300")));
	}
	else
	{
		const float PlanPixels = Radius * CmPerPixel / FMath::Max(Settings->MapCmPerPlanPixel, 1.f);
		const FVector2f UVRadius(PlanPixels / static_cast<float>(Settings->MapPlanSize.X), PlanPixels / static_cast<float>(Settings->MapPlanSize.Y));
		Paint.Disc(Settings->MapPiece, Centre, Radius, Subsystem->WorldToMapUV(Hero, false), UVRadius);
	}

	// Other players: a dot each, inside the rim.
	const float Reach = Radius - 6.f;
	const FLinearColor Rim = Style.Color(TEXT("cloak.950"), 0.9f);
	for (const FBSUIMinimapDot& Dot : Model.Dots)
	{
		const FVector2f Offset = (Dot.World - Hero) / CmPerPixel;
		if (Dot.Relation != EBSUnitRelation::Party && Offset.SizeSquared() <= Reach * Reach)
		{
			Paint.Round(Centre + Offset, 4.2f, Rim);
			Paint.Round(Centre + Offset, 2.8f, Style.Color(Dot.bGuildMate ? FName(TEXT("chat.guild")) : FName(TEXT("who.player"))));
		}
	}

	// A ground to hunt or gather in: a soft circle, cut by the disc's rim.
	for (const FBSUIMapMark& Mark : Model.Marks)
	{
		if (Mark.Radius > 0.f)
		{
			BSUIPaintMapGround(Paint, Mark.Colours.IsEmpty() ? Style.Color(TEXT("item.quest")) : Mark.Colours[0], Centre + (Mark.Area - Hero) / CmPerPixel, Mark.Radius / CmPerPixel, Centre, Reach, nullptr, 1.f);
		}
	}

	// The route, then the ring, and over both the marks (icons-001): a mark on the rim stands whole on the ring. Until then
	// the ring lay over the marks and cut them.
	BSUIDrawRoute(Paint, Model.Guide, Hero, [&](const FVector2f& World) { return Centre + (World - Hero) / CmPerPixel; }, Reach);
	Paint.Piece(TEXT("ring_minimap_196"), Group.Part(TEXT("ring")));
	Paint.Piece(TEXT("orn_finial"), Group.Part(TEXT("finial")));
	const double BreathPeriod = FMath::Max(Settings->MarkerPulseSeconds, 0.2f);
	const float Breath = 0.5f + 0.5f * FMath::Sin(static_cast<float>(FMath::Fmod(Model.Now, BreathPeriod) / BreathPeriod) * 2.f * UE_PI);
	TArray<FBSUIMinimapSign> Signs;
	FBSUIMapSigns::LayMinimap(*Subsystem, Signs);
	for (const FBSUIMinimapSign& Sign : Signs)
	{
		if (Sign.bGuide)
		{
			continue;      // the chosen quest's own: over the group too, below
		}
		const FBSUIMapMark& Mark = Model.Marks[Sign.Mark];
		const FVector2f At = Centre + Sign.At;
		const bool bGold = Mark.Sign == EBSUIMapSign::Offer;
		const bool bWanted = Mark.Sign == EBSUIMapSign::HandIn || Mark.Sign == EBSUIMapSign::Goal;
		const FLinearColor Light = Mark.Colours.IsEmpty() ? Style.Color(TEXT("rune.amber")) : Mark.Colours[0];
		const float Half = FBSUIMapSigns::HalfOf(Mark) * Sign.Size;
		if (Settings->MinimapMarkerGlow > 0.f && (bGold || bWanted))
		{
			// A soft light behind what waits for the player, breathing with the markers over heads (hero-screen-001).
			const float GlowReach = Half * 1.25f * (1.f + 0.10f * Breath);
			Paint.Glow(At, FVector2f(GlowReach, GlowReach), Light.CopyWithNewOpacity(Settings->MinimapMarkerGlow * (0.6f + 0.4f * Breath)), Light.CopyWithNewOpacity(0.f));
		}
		if (Sign.bRim)
		{
			FBSUIMapSigns::PaintRimPoint(Paint, At, FBSUIMapSigns::RimPointWay(Sign, Radius), Half, Light);
		}
		FBSUIMapSigns::Paint(Paint, Mark, At, Sign.Size);
	}

	// The hero's own group over the signs: a member farther than the minimap shows stands on the rim, like a quest's place.
	for (const FBSUIMinimapDot& Dot : Model.Dots)
	{
		if (Dot.Relation == EBSUnitRelation::Party)
		{
			const FLinearColor Colour = Style.Color(TEXT("who.party"));
			FVector2f Offset = (Dot.World - Hero) / CmPerPixel;
			const bool bRim = FBSUIMapSigns::HoldOnRim(Offset, Radius);
			const float Half = bRim ? 7.f : 8.f;
			if (bRim)
			{
				FBSUIMapSigns::PaintRimPoint(Paint, Centre + Offset, Offset.GetSafeNormal(), Half, Colour);
			}
			FBSUIMapSigns::PaintMember(Paint, Centre + Offset, Half, Colour);
		}
	}

	// The chosen quest's own mark: where it is, or an arrow with the way's length on the rim.
	if (!Signs.IsEmpty() && Signs.Last().bGuide)
	{
		const FBSUIMinimapSign& Sign = Signs.Last();
		const FBSUIMapMark* Mark = Model.Marks.IsValidIndex(Sign.Mark) ? &Model.Marks[Sign.Mark] : nullptr;
		if (Sign.bRim)
		{
			TArray<FLinearColor, TInlineAllocator<4>> Colours;
			Colours.Add(Model.Guide.Colour);
			if (Mark)
			{
				for (const FLinearColor& Other : Mark->Colours)
				{
					Colours.AddUnique(Other);
				}
			}
			BSUIDrawGoalArrow(Paint, Centre, Sign.At.Size(), Sign.Way, Colours, (Model.Guide.Goal - Hero).Size());
		}
		else
		{
			BSUIDrawDestination(Paint, Centre + Sign.At, 18.f, Model.Guide.Colour);
			if (Mark)
			{
				FBSUIMapSigns::Paint(Paint, *Mark, Centre + Sign.At, 1.f);
			}
		}
	}
	// The player's arrow last of all.
	FBSUIMapSigns::PaintHero(Paint, Centre, Model.HeroYaw, 16.f);

	// The zone's name: one row as before, or two for a name too wide for one (BSUILayZone: a long name in Spanish or
	// Portuguese, 9 Dec 2026), the plate grown down by the second and the clock with it.
	FBSUIZoneLayout Zone;
	BSUILayZone(Style, Paint.GetScale(), Model.RegionName, Zone);
	Paint.Piece(TEXT("plate_hud"), Zone.Plate);
	if (Zone.Rows.Num() <= 1 && Zone.Share >= 1.f)
	{
		Paint.Text(Model.RegionName, Style.Type(TEXT("label")), Zone.RowRects[0], Style.Color(TEXT("thread.300")), EBSUIAlign::Centre);
	}
	else
	{
		// Two rows, or one word with no place to break drawn smaller (BSUILayZone).
		for (int32 Row = 0; Row < Zone.Rows.Num(); ++Row)
		{
			// Rows of the name already in the player's language and in capitals: not looked up again.
			Paint.Text(FBSText::Raw(Zone.Rows[Row]), Zone.Type, Zone.RowRects[Row], Style.Color(TEXT("thread.300")), EBSUIAlign::Centre);
		}
	}

	// Round controls on the ring: closer, farther, and a picture of the day.
	const FBox2f Ring = Group.Part(TEXT("ring"));
	TArray<FMinimapRound, TInlineAllocator<4>> Rounds;
	MinimapRounds(Ring, Rounds);
	const FDayRead Day = ReadDay(Subsystem->GetWorld());
	const float WrappedHour = FMath::Fmod(Day.Hour + 24.f, 24.f);
	const int32 ClockHour = FMath::FloorToInt(WrappedHour);
	const int32 ClockMinute = FMath::Clamp(FMath::RoundToInt(FMath::Frac(WrappedHour) * 60.f), 0, 59);
	const FVector2f ClockCentre = Zone.Clock.GetCenter();
	const FBox2f ClockPlate(ClockCentre - FVector2f(36.f, 11.f), ClockCentre + FVector2f(36.f, 11.f));
	Paint.Piece(TEXT("plate_hud"), ClockPlate);
	Paint.Text(FString::Printf(TEXT("%02d:%02d"), ClockHour, ClockMinute), Style.Outlined(Style.Type(TEXT("small.bold"))), Zone.Clock,
		Style.Color(TEXT("ivory")), EBSUIAlign::Centre, false);
	const int32 ZoomSteps = Settings->MinimapZoomSteps.Num();
	for (const FMinimapRound& Round : Rounds)
	{
		const bool bHover = InRound(Round, Pointer);
		const bool bZoom = Round.Kind == EMinimapRound::ZoomIn || Round.Kind == EMinimapRound::ZoomOut;
		const bool bEnabled = !bZoom || (Round.Kind == EMinimapRound::ZoomIn ? Model.MinimapStep > 0 : Model.MinimapStep < ZoomSteps - 1);
		const FLinearColor Gold = Style.Color(bHover && bEnabled ? TEXT("thread.200") : TEXT("thread.400"));
		const FLinearColor Ground = Style.Color(bEnabled ? TEXT("cloak.900") : TEXT("cloak.950"), bEnabled ? 0.94f : 0.72f);
		const FLinearColor Ink = Style.Color(TEXT("ivory"));
		Paint.DiscFill(Round.Centre, Round.Radius, Gold);
		Paint.DiscFill(Round.Centre, Round.Radius - 1.5f, Ground);
		if (Round.Kind == EMinimapRound::Day)
		{
			PaintMark(Paint, Round.Centre, Round.Radius - 1.5f, Ink, Ground, Day);
			continue;
		}
		if (Round.Kind == EMinimapRound::Mail)
		{
			const float W = 6.2f;
			const float H = 4.2f;
			Paint.Fill(FBox2f(Round.Centre + FVector2f(-W, -H), Round.Centre + FVector2f(W, H)), Ink);
			Paint.Fill(FBox2f(Round.Centre + FVector2f(-W + 1.2f, -H + 1.2f), Round.Centre + FVector2f(W - 1.2f, H - 1.1f)), Ground);
			Paint.Fill(FBox2f(Round.Centre + FVector2f(-4.2f, -1.6f), Round.Centre + FVector2f(0.f, -0.4f)), Ink);
			Paint.Fill(FBox2f(Round.Centre + FVector2f(0.f, -1.6f), Round.Centre + FVector2f(4.2f, -0.4f)), Ink);
			continue;
		}
		const float Arm = 5.2f;
		const float Thick = 1.6f;
		Paint.Fill(FBox2f(Round.Centre + FVector2f(-Arm, -Thick), Round.Centre + FVector2f(Arm, Thick)), Ink);
		if (Round.Kind == EMinimapRound::ZoomIn)
		{
			Paint.Fill(FBox2f(Round.Centre + FVector2f(-Thick, -Arm), Round.Centre + FVector2f(Thick, Arm)), Ink);
		}
	}
}

bool SBSMailWindow::IsSolidAt(const FBSUIGroup& Group, const FVector2f& Local) const
{
	return Local.X >= 0.f && Local.Y >= 0.f && Local.X < Group.Size.X && Local.Y < Group.Size.Y;
}

void SBSMailWindow::OnClicked(const FBSUIGroup& Group, const FVector2f& Local, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* UI = Owner.Get();
	if (!UI || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return;
	}
	const FBox2f Close = BSUIWindowCloseButton(FBox2f(FVector2f::ZeroVector, Group.Size));
	if (Local.X >= Close.Min.X && Local.X < Close.Max.X && Local.Y >= Close.Min.Y && Local.Y < Close.Max.Y)
	{
		UI->SetMailOpen(false);
	}
}

void SBSMailWindow::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	FBSUIStyle& Style = Paint.Style;
	const float Opening = FMath::Clamp(static_cast<float>(Model.Now - Model.MailChanged) / 0.16f, 0.f, 1.f);
	const float Inverse = 1.f - Opening;
	Paint.Alpha *= Opening;
	Paint.Origin = FVector2f(0.f, 12.f * Inverse * Inverse * Inverse);
	const FBox2f Frame(FVector2f::ZeroVector, Group.Size);
	BSUIPaintWindowFrame(Paint, Frame, BSLOC("Mail"), Pointer);
	Paint.Text(BSLOC("No letters."), Style.Type(TEXT("body")), FBox2f(FVector2f(22.f, 60.f), FVector2f(Group.Size.X - 22.f, 84.f)),
		Style.Color(TEXT("ivory.soft")), EBSUIAlign::Left);
}

bool BSUIPieceDrawable(FBSUIStyle& Style, FName Id)
{
	return Style.HasPiece(Id) && Style.Piece(Id).Source != EBSUIPieceSource::Missing;
}

FName BSUIMapPieceIn(FBSUIStyle& Style, FName Piece, const TMap<FName, FName>& Pieces)
{
	const FName* Shown = Pieces.Find(Piece);
	return Shown && BSUIPieceDrawable(Style, *Shown) ? *Shown : Piece;
}

FName BSUIMapPiece(FBSUIStyle& Style, FName Piece)
{
	// The piece a mark is drawn with on the minimap and the map (UBSUISettings::MapMarkPieces): the gold "!" and "?"
	// without their wings, a goal's gem; the model's own piece where the kit has no other that draws.
	const UBSUISettings* Settings = UBSUISettings::Get();
	return Settings ? BSUIMapPieceIn(Style, Piece, Settings->MapMarkPieces) : Piece;
}

void BSUIPaintMapMark(FBSUIPaint& Paint, const FBSUIMapMark& Mark, const FVector2f& At, float Size, float Fade)
{
	FBSUIMapSigns::Paint(Paint, Mark, At, Size, Fade);
}

void BSUIPaintMapArea(FBSUIPaint& Paint, const FVector2f& At, float Radius, const FVector2f& ClipCentre, float ClipRadius, const FBox2f* ClipRect, float Tall)
{
	BSUIPaintMapGround(Paint, Paint.Style.Color(TEXT("item.quest")), At, Radius, ClipCentre, ClipRadius, ClipRect, Tall);
}

void BSUIPaintMapGround(FBSUIPaint& Paint, const FLinearColor& Colour, const FVector2f& At, float Radius, const FVector2f& ClipCentre, float ClipRadius, const FBox2f* ClipRect, float Tall)
{
	// How far the ground's middle is from the disc's (the minimap's), once.
	const float Apart = ClipRadius > 0.f ? FVector2f::Distance(At, ClipCentre) : 0.f;
	if (Radius < 2.f || (ClipRadius > 0.f && Apart >= Radius + ClipRadius))
	{
		return;
	}
	Tall = ClipRadius > 0.f ? 1.f : FMath::Max(Tall, 0.01f);
	if (ClipRect)
	{
		// Culled by circle against rectangle: the rectangle's point nearest the centre is farther than the radius (with the
		// way down measured in the way across's pixels, where the two scales differ).
		const FVector2f Nearest(FMath::Clamp(At.X, ClipRect->Min.X, ClipRect->Max.X), FMath::Clamp(At.Y, ClipRect->Min.Y, ClipRect->Max.Y));
		const FVector2f Off((Nearest.X - At.X), (Nearest.Y - At.Y) / Tall);
		if (Off.SizeSquared() >= Radius * Radius)
		{
			return;
		}
	}
	// The unit circle's 48 points, made once.
	static constexpr int32 Sides = 48;
	static const TArray<FVector2f> Unit = []()
	{
		TArray<FVector2f> Ways;
		for (int32 Index = 0; Index < Sides; ++Index)
		{
			const float Angle = 2.f * PI * static_cast<float>(Index) / static_cast<float>(Sides);
			Ways.Add(FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)));
		}
		return Ways;
	}();
	// Two layers of the quest's colour, the inner a little stronger: a circle with a soft edge. Where a disc to clip to is
	// given (the minimap's) each layer is the part of the circle inside it. One wholly inside the other (the hero deep in a
	// wide ground, or a small ground near him) is the smaller circle as it is: no angle is worked out and nothing sorted.
	// Only where the two rims cross: two discs meet in a convex shape, so the points of either rim that lie inside the
	// other, in order round their middle, are its outline. A sliver so thin that fewer than three of the 48 points of
	// either rim fall into it is not drawn. Where a rectangle is given (the map's picture) the outline is cut by its four
	// sides. Nothing here takes memory from the heap.
	const FLinearColor Gold = Colour.CopyWithNewOpacity(0.16f);
	TArray<FVector2f, TInlineAllocator<2 * Sides + 8>> Points;
	TArray<FVector2f, TInlineAllocator<2 * Sides + 8>> Cut;
	TArray<TPair<float, FVector2f>, TInlineAllocator<2 * Sides>> Round;
	for (const float Share : { 1.f, 0.72f })
	{
		const float Layer = Radius * Share;
		Points.Reset();
		if (ClipRadius <= 0.f)
		{
			for (const FVector2f& Way : Unit)
			{
				Points.Add(At + FVector2f(Way.X, Way.Y * Tall) * Layer);
			}
		}
		else if (Apart >= Layer + ClipRadius)
		{
			// This layer does not reach the disc.
			continue;
		}
		else if (Apart + Layer <= ClipRadius)
		{
			// The whole layer lies inside the disc.
			for (const FVector2f& Way : Unit)
			{
				Points.Add(At + Way * Layer);
			}
		}
		else if (Apart + ClipRadius <= Layer)
		{
			// The whole disc lies inside the layer.
			for (const FVector2f& Way : Unit)
			{
				Points.Add(ClipCentre + Way * ClipRadius);
			}
		}
		else
		{
			Round.Reset();
			for (const FVector2f& Way : Unit)
			{
				const FVector2f OnRim = At + Way * Layer;
				if (FVector2f::DistSquared(OnRim, ClipCentre) <= ClipRadius * ClipRadius)
				{
					Round.Emplace(0.f, OnRim);
				}
				const FVector2f OnClip = ClipCentre + Way * ClipRadius;
				if (FVector2f::DistSquared(OnClip, At) < Layer * Layer)
				{
					Round.Emplace(0.f, OnClip);
				}
			}
			if (Round.Num() < 3)
			{
				continue;
			}
			// Each point's angle round their middle, once; then in that order.
			FVector2f Middle = FVector2f::ZeroVector;
			for (const TPair<float, FVector2f>& Each : Round)
			{
				Middle += Each.Value;
			}
			Middle /= static_cast<float>(Round.Num());
			for (TPair<float, FVector2f>& Each : Round)
			{
				Each.Key = FMath::Atan2(Each.Value.Y - Middle.Y, Each.Value.X - Middle.X);
			}
			Round.Sort([](const TPair<float, FVector2f>& A, const TPair<float, FVector2f>& B) { return A.Key < B.Key; });
			for (const TPair<float, FVector2f>& Each : Round)
			{
				Points.Add(Each.Value);
			}
		}
		if (ClipRect)
		{
			// The convex outline cut by each side of the rectangle in turn (it stays convex and in order).
			for (int32 Side = 0; Side < 4 && Points.Num() >= 3; ++Side)
			{
				auto Inside = [ClipRect, Side](const FVector2f& P)
				{
					return Side == 0 ? P.X >= ClipRect->Min.X : Side == 1 ? P.X <= ClipRect->Max.X : Side == 2 ? P.Y >= ClipRect->Min.Y : P.Y <= ClipRect->Max.Y;
				};
				auto Cross = [ClipRect, Side](const FVector2f& A, const FVector2f& B)
				{
					const float Edge = Side == 0 ? ClipRect->Min.X : Side == 1 ? ClipRect->Max.X : Side == 2 ? ClipRect->Min.Y : ClipRect->Max.Y;
					const float From = Side < 2 ? A.X : A.Y;
					const float To = Side < 2 ? B.X : B.Y;
					const float T = FMath::Abs(To - From) > UE_KINDA_SMALL_NUMBER ? (Edge - From) / (To - From) : 0.f;
					return A + (B - A) * T;
				};
				Cut.Reset();
				for (int32 Index = 0; Index < Points.Num(); ++Index)
				{
					const FVector2f& A = Points[Index];
					const FVector2f& B = Points[(Index + 1) % Points.Num()];
					const bool bA = Inside(A);
					const bool bB = Inside(B);
					if (bA)
					{
						Cut.Add(A);
					}
					if (bA != bB)
					{
						Cut.Add(Cross(A, B));
					}
				}
				Points = Cut;
			}
		}
		if (Points.Num() >= 3)
		{
			Paint.Polygon(MakeArrayView(Points.GetData(), Points.Num()), Gold);
		}
	}
}

namespace
{
	/**
	 * News and a window beside a person's: the sheet's win.left2 reaches up under the red line and the toast, so
	 * while a window stands there the red line goes just over it and the toast over the red line. How far up each
	 * moves, in design pixels (0 or less).
	 */
	float NewsLift(const UBSUISubsystem* Subsystem, FBSUIStyle& Style, bool bToast)
	{
		if (!Subsystem || !Subsystem->IsPartVisible(TEXT("character2")))
		{
			return 0.f;
		}
		const FBSUIGroup& Beside = Style.Group(TEXT("win.left2"));
		const FBSUIGroup& Error = Style.Group(TEXT("hud.error"));
		const FBSUIGroup& Toast = Style.Group(TEXT("hud.toast"));
		const float ErrorTop = Beside.Offset.Y - 6.f - Error.Size.Y;
		const float Lift = bToast ? (ErrorTop - 4.f - Toast.Size.Y) - Toast.Offset.Y : ErrorTop - Error.Offset.Y;
		return FMath::Min(Lift, 0.f);
	}
}

// ---------------------------------------------------------------------------------------------- banner and error line

void BSUIBannerBoxes(const FBSUIPaint& Paint, const FBSUIModel& Model, const FVector2f& Screen, TArray<FBox2f>& OutBoxes)
{
	// The title's words where they stand at the top (BSUILayBanner, the one layout of the title), at the widest each
	// line is drawn: the name plates keep clear of them.
	OutBoxes.Reset();
	FBSUIBannerLayout Lay;
	BSUILayBanner(Paint.Style, Paint.GetScale(), Model, BSUIBannerMin(Paint.Style, Screen), Lay);
	if (!Lay.bShown)
	{
		return;
	}
	if (Lay.bSub)
	{
		OutBoxes.Add(Lay.SubWords);
	}
	OutBoxes.Add(Lay.NameWords);
}

bool SBSBanner::WantsPaint(const FBSUIModel& Model) const
{
	const float Elapsed = static_cast<float>(Model.Now - Model.BannerStart);
	return Elapsed >= 0.f && Elapsed < UBSUISettings::Get()->BannerSeconds && !Model.BannerName.IsEmpty();
}

void SBSBanner::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	// A place's title and a level's, small at the very top between the player's frame and the minimap (design point 8,
	// 3 Dec 2026: it was 60 px high in the middle of the screen, over the hero). Laid out in the group's own pixels.
	FBSUIStyle& Style = Paint.Style;
	const UBSUISettings* Config = UBSUISettings::Get();
	FBSUIBannerLayout Lay;
	BSUILayBanner(Style, Paint.GetScale(), Model, FVector2f::ZeroVector, Lay);
	if (!Lay.bShown)
	{
		return;
	}
	const float Elapsed = Lay.Elapsed;
	// The small line comes in over 0.2 s, the name over 0.5 s with its letters closing up; both hold, then fade over
	// the last 0.9 s of BannerSeconds.
	const float FadeOut = 0.9f;
	const float Out = 1.f - Saturate((Elapsed - (Config->BannerSeconds - FadeOut)) / FadeOut);
	const float SubAlpha = Saturate(Elapsed / 0.2f) * Out;
	const float NameIn = EaseOut(Elapsed / 0.5f);
	const float NameAlpha = Saturate(Elapsed / 0.5f) * Out;

	// A soft dark plate behind each line, as wide as its words, so that they read on a white sky.
	const FVector2f Feather(static_cast<float>(Config->BannerPlateFeather.X), static_cast<float>(Config->BannerPlateFeather.Y));
	if (Lay.bSub)
	{
		Paint.SoftPlate(Lay.SubWords, Feather, Style.Color(TEXT("cloak.950"), Config->BannerShade * SubAlpha));
		Paint.Text(Model.BannerSub, Lay.SubType, Lay.SubRect, Style.Color(TEXT("thread.400"), SubAlpha), EBSUIAlign::Centre, true);
	}
	Paint.SoftPlate(Lay.NameWords, Feather, Style.Color(TEXT("cloak.950"), Config->BannerShade * NameAlpha));

	// The name's letters close up as it comes in, from no wider than its place allows (BSUILayBanner).
	FBSUITypeStyle Name = Lay.NameType;
	const int32 Tracking = FMath::RoundToInt32(FMath::Lerp(static_cast<float>(Lay.OpenTracking), static_cast<float>(Lay.SettledTracking), NameIn));
	Name.Font.LetterSpacing = Tracking;
	Name.ShadowFont.LetterSpacing = Tracking;
	if (Lay.NameRows.Num() <= 1)
	{
		Paint.Text(Model.BannerName, Name, Lay.NameRect, Style.Color(TEXT("thread.200"), NameAlpha), EBSUIAlign::Centre, true);
	}
	else
	{
		// Two rows (BSUILayBanner: too wide for one even at the smallest size), already in the player's language and in
		// capitals: not looked up again.
		for (int32 Row = 0; Row < Lay.NameRows.Num(); ++Row)
		{
			Paint.Text(FBSText::Raw(Lay.NameRows[Row]), Name, Lay.NameRowRects[Row], Style.Color(TEXT("thread.200"), NameAlpha), EBSUIAlign::Centre, true);
		}
	}

	Paint.Piece(TEXT("orn_rule"), Lay.RuleRect, FLinearColor(1.f, 1.f, 1.f, NameAlpha));
}

bool SBSErrorLine::WantsPaint(const FBSUIModel& Model) const
{
	// Two seconds from the last refusal, and never longer than ErrorLineMostSeconds from the first of a run of the same
	// one (UBSUISubsystem::ShowError).
	const float Elapsed = static_cast<float>(Model.Now - Model.ErrorStart);
	return Elapsed >= 0.f && Model.Now < Model.ErrorLineEnd(UBSUISettings::Get()->ErrorLineMostSeconds) && !Model.ErrorText.IsEmpty();
}

void SBSErrorLine::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	FBSUIStyle& Style = Paint.Style;
	// It fades over its last 0.4 s.
	const float Left = static_cast<float>(Model.ErrorLineEnd(UBSUISettings::Get()->ErrorLineMostSeconds) - Model.Now);
	const float Alpha = Saturate(Left / 0.4f);
	Paint.Origin = FVector2f(0.f, NewsLift(Owner.Get(), Style, false));
	Paint.Text(Model.ErrorText, Style.Outlined(Style.Type(TEXT("body.bold"))), FBox2f(FVector2f::ZeroVector, Group.Size), Style.Color(TEXT("chat.error"), Alpha), EBSUIAlign::Centre);
}

void SBSErrorLine::Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const
{
	if (WantsPaint(Model))
	{
		// The line's own words, centred in its group, where the painter puts them.
		const float Half = FMath::Min(Paint.Measure(Model.ErrorText, Paint.Style.Type(TEXT("body.bold")).Font) * 0.5f + 8.f, Group.Size.X * 0.5f);
		const float Lift = NewsLift(Owner.Get(), Paint.Style, false);
		Out.Add(FBox2f(FVector2f(Group.Size.X * 0.5f - Half, Lift), FVector2f(Group.Size.X * 0.5f + Half, Group.Size.Y + Lift)));
	}
}

void SBSToast::Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const
{
	if (WantsPaint(Model))
	{
		// Where it stands (UBSUISubsystem::UpdateToastPlace), and the sixteen pixels over it that it slides down through;
		// a loot toast's further rows under it.
		Out.Add(FBox2f(FVector2f(Model.ToastShift.X, Model.ToastShift.Y - 16.f), Group.Size + Model.ToastShift + FVector2f(0.f, Model.ToastHeightMore())));
	}
}

void SBSHelpLine::Footprint(const FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, TArray<FBox2f>& Out) const
{
	if (WantsPaint(Model))
	{
		// Its plate is as wide as its words (PaintPart).
		const float Width = FMath::Min(Paint.Measure(Model.HelpText, Paint.Style.Type(TEXT("body.bold")).Font), Group.Size.X - 48.f) + 48.f;
		Out.Add(FBox2f(FVector2f((Group.Size.X - Width) * 0.5f, 0.f), FVector2f((Group.Size.X + Width) * 0.5f, Group.Size.Y + 8.f)));
	}
}

bool SBSToast::WantsPaint(const FBSUIModel& Model) const
{
	const float Elapsed = static_cast<float>(Model.Now - Model.ToastStart);
	return Elapsed >= 0.f && Elapsed < Model.ToastSeconds + 0.4f && !Model.ToastTitle.IsEmpty();
}

void SBSToast::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	FBSUIStyle& Style = Paint.Style;
	const float Elapsed = static_cast<float>(Model.Now - Model.ToastStart);
	// It slides down sixteen pixels as it comes in and fades at the end.
	const float In = EaseOut(Elapsed / 0.2f);
	Paint.Alpha *= Saturate(Elapsed / 0.15f) * (1.f - Saturate((Elapsed - Model.ToastSeconds) / 0.4f));
	// Where it stands off the sheet's place (beside the target's frame, over or under a window's title row) is worked
	// out once a frame by UBSUISubsystem::UpdateToastPlace, so a test can ask for the same box.
	Paint.Origin = FVector2f(Model.ToastShift.X, -16.f * (1.f - In) + Model.ToastShift.Y);

	// A loot toast grows a row for each further thing received with the first (polish-002).
	FBox2f Plate = Group.Part(TEXT("plate"));
	Plate.Max.Y += Model.ToastHeightMore();
	Paint.Piece(TEXT("plate_hud"), Plate);
	const FBox2f Icon = Group.Part(TEXT("icon"));
	FBox2f TitleRect = Group.Part(TEXT("title"));
	FBox2f LineRect = Group.Part(TEXT("line"));
	for (int32 Index = 0; Index < Model.ToastMore.Num(); ++Index)
	{
		// Each further row: its own icon, smaller and under the first's middle, and its words under the first line.
		const FBSUIModel::FToastRow& Row = Model.ToastMore[Index];
		const float Top = Icon.Max.Y + 4.f + FBSUIModel::ToastRowHeight * static_cast<float>(Index);
		const float Side = 26.f;
		const FBox2f RowIcon(FVector2f(Icon.GetCenter().X - Side * 0.5f, Top), FVector2f(Icon.GetCenter().X + Side * 0.5f, Top + Side));
		if (BSUIToastIconShown(Style, Row.Icon, Model.ToastTitle))
		{
			Paint.Item(Row.Icon, RowIcon.ExpandBy(-1.f), Row.Quality);
			BSUIPaintItemQuality(Paint, RowIcon, Row.Quality);
			Paint.Piece(TEXT("slot_line"), RowIcon);
		}
		const FBox2f RowLine(FVector2f(LineRect.Min.X, Top + (Side - LineRect.GetSize().Y) * 0.5f), FVector2f(LineRect.Max.X, Top + (Side + LineRect.GetSize().Y) * 0.5f));
		Paint.Text(Row.Line, Style.Type(TEXT("body")), RowLine, Style.Color(TEXT("ivory")));
	}
	if (BSUIToastIconShown(Style, Model.ToastIcon, Model.ToastTitle))
	{
		Paint.Item(Model.ToastIcon, Icon.ExpandBy(-2.f), Model.ToastQuality);
		BSUIPaintItemQuality(Paint, Icon, Model.ToastQuality);
		Paint.Piece(TEXT("slot_line"), Icon);
	}
	else
	{
		// No picture: no empty frame; the words
		// take the icon's room. BSUIToastIconShown has said so in the log.
		const float Room = TitleRect.Min.X - Icon.Min.X;
		TitleRect.Min.X -= Room;
		LineRect.Min.X -= Room;
	}
	Paint.Text(Model.ToastTitle, Style.Type(TEXT("label")), TitleRect, Style.Color(TEXT("thread.300")));
	Paint.Text(Model.ToastLine, Style.Type(TEXT("body")), LineRect, Style.Color(TEXT("ivory")));
}

// ---------------------------------------------------------------------------------------------- first-time help

bool SBSHelpLine::WantsPaint(const FBSUIModel& Model) const
{
	const float Elapsed = static_cast<float>(Model.Now - Model.HelpStart);
	// Hidden under the menu and the settings, whose window is see-through (the judge's look, controls-001).
	return Elapsed >= 0.f && Elapsed < Model.HelpSeconds + 0.5f && !Model.HelpText.IsEmpty() && !Model.bMenuOpen && !Model.bSettingsOpen;
}

void SBSHelpLine::PaintPart(FBSUIPaint& Paint, const FBSUIModel& Model, const FBSUIGroup& Group, const FVector2f& Pointer) const
{
	FBSUIStyle& Style = Paint.Style;
	const float Elapsed = static_cast<float>(Model.Now - Model.HelpStart);
	// It rises eight pixels as it comes, stands, and fades over half a second.
	Paint.Alpha *= Saturate(Elapsed / 0.25f) * (1.f - Saturate((Elapsed - Model.HelpSeconds) / 0.5f));
	Paint.Origin = FVector2f(0.f, 8.f * (1.f - EaseOut(Elapsed / 0.25f)));
	const FBSUITypeStyle& Words = Style.Type(TEXT("body.bold"));
	const float TextWidth = FMath::Min(Paint.Measure(Model.HelpText, Words.Font), Group.Size.X - 48.f);
	const float Width = TextWidth + 48.f;
	const FBox2f Plate(FVector2f((Group.Size.X - Width) * 0.5f, 0.f), FVector2f((Group.Size.X + Width) * 0.5f, Group.Size.Y));
	Paint.Piece(TEXT("plate_hud"), Plate);
	Paint.Piece(TEXT("orn_bullet"), FBox2f(FVector2f(Plate.Min.X + 10.f, Plate.Min.Y + 11.f), FVector2f(Plate.Min.X + 22.f, Plate.Min.Y + 23.f)));
	Paint.Text(Model.HelpText, Words, FBox2f(FVector2f(Plate.Min.X + 30.f, Plate.Min.Y), FVector2f(Plate.Max.X - 14.f, Plate.Max.Y)), Style.Color(TEXT("ivory")), EBSUIAlign::Left);
}

// ---------------------------------------------------------------------------------------------- the root

void SBSHudRoot::Construct(const FArguments& InArgs, UBSUISubsystem* InOwner)
{
	Owner = InOwner;
	SetVisibility(EVisibility::SelfHitTestInvisible);

	ChildSlot
	[
		SNew(SDPIScaler)
		.Visibility(EVisibility::SelfHitTestInvisible)
		.DPIScale(this, &SBSHudRoot::GetInnerScale)
		[
			SAssignNew(Canvas, SConstraintCanvas)
			.Visibility(EVisibility::SelfHitTestInvisible)
		]
	];

	// The world's layer lies under every group and fills the picture.
	SAssignNew(WorldLayer, SBSWorldLayer, InOwner);
	Canvas->AddSlot()
		.Anchors(FAnchors(0.f, 0.f, 1.f, 1.f))
		.Offset(FMargin(0.f))
		.ZOrder(0)
		[
			WorldLayer.ToSharedRef()
		];
	Parts.Add(MakeTuple(FName(TEXT("world")), FName(NAME_None), TSharedPtr<SWidget>(WorldLayer)));

	AddPart(SNew(SBSUnitFrame, InOwner, FName(TEXT("player")), FName(TEXT("hud.player"))), TEXT("player"), TEXT("hud.player"), 10);
	AddPart(SNew(SBSUnitFrame, InOwner, FName(TEXT("target")), FName(TEXT("hud.target"))), TEXT("target"), TEXT("hud.target"), 10);
	// The party's frames under the player's own (the group of all four, and online's of five, are made in BSUIStyle from the
	// sheet's hud.party).
	const FName PartyGroup = FBSNet::IsJoinedClient(InOwner->GetWorld()) ? FName(TEXT("hud.party5")) : FName(TEXT("hud.party4"));
	AddPart(SNew(SBSPartyFrames, InOwner, FName(TEXT("party")), PartyGroup), TEXT("party"), PartyGroup, 10);
	AddPart(SNew(SBSBlessings, InOwner, FName(TEXT("blessings")), FName(TEXT("hud.buffs"))), TEXT("blessings"), TEXT("hud.buffs"), 10);
	AddPart(SNew(SBSBlessings, InOwner, FName(TEXT("target.effects")), FName(TEXT("hud.target.effects"))), TEXT("target.effects"), TEXT("hud.target.effects"), 10);
	AddPart(SNew(SBSMinimap, InOwner, FName(TEXT("minimap")), FName(TEXT("hud.minimap"))), TEXT("minimap"), TEXT("hud.minimap"), 10);
	AddPart(SNew(SBSMailWindow, InOwner, FName(TEXT("mail")), FName(TEXT("win.mail"))), TEXT("mail"), TEXT("win.mail"), 20);
	AddPart(SNew(SBSActionBar, InOwner, FName(TEXT("actionbar")), FName(TEXT("hud.actionbar"))), TEXT("actionbar"), TEXT("hud.actionbar"), 10);
	AddPart(SNew(SBSMountBar, InOwner, FName(TEXT("mountbar")), FName(TEXT("hud.mountbar"))), TEXT("mountbar"), TEXT("hud.mountbar"), 10);
	AddPart(SNew(SBSCastBar, InOwner, FName(TEXT("cast")), FName(TEXT("hud.cast"))), TEXT("cast"), TEXT("hud.cast"), 11);
	AddPart(SAssignNew(ChatWindow, SBSChatWindow, InOwner), TEXT("chat"), TEXT("hud.chat"), 10);
	// News (the banner of a place, the red line, a toast) lies over every window: a window beside a person's reaches under it.
	AddPart(SNew(SBSBanner, InOwner, FName(TEXT("banner")), FName(TEXT("hud.banner"))), TEXT("banner"), TEXT("hud.banner"), 36);
	AddPart(SNew(SBSErrorLine, InOwner, FName(TEXT("error")), FName(TEXT("hud.error"))), TEXT("error"), TEXT("hud.error"), 36);
	AddPart(SNew(SBSToast, InOwner, FName(TEXT("toast")), FName(TEXT("hud.toast"))), TEXT("toast"), TEXT("hud.toast"), 37);
	// One line of first-time help (the group is made in BSUIStyle unless the sheet brings one).
	AddPart(SNew(SBSHelpLine, InOwner, FName(TEXT("help")), FName(TEXT("hud.help"))), TEXT("help"), TEXT("hud.help"), 12);
	AddPart(SAssignNew(MenuBar, SBSMenuBar, InOwner, FName(TEXT("menu")), FName(TEXT("hud.menu"))), TEXT("menu"), TEXT("hud.menu"), 10);
	AddPart(SNew(SBSBagWindow, InOwner, FName(TEXT("bag")), FName(TEXT("win.bag"))), TEXT("bag"), TEXT("win.bag"), 30);
	// The same bag three columns wider, for the 32 slots after the Traveller's Pack (the group is made in BSUIStyle from win.bag).
	AddPart(SNew(SBSBagWindow, InOwner, FName(TEXT("bag32")), FName(TEXT("win.bag32"))), TEXT("bag32"), TEXT("win.bag32"), 30);

	AddPart(SNew(SBSQuestTracker, InOwner, FName(TEXT("tracker")), FName(TEXT("hud.tracker"))), TEXT("tracker"), TEXT("hud.tracker"), 10);
	AddPart(SNew(SBSCharacterWindow, InOwner, FName(TEXT("character")), FName(TEXT("win.character"))), TEXT("character"), TEXT("win.character"), 30);
	AddPart(SNew(SBSQuestLog, InOwner, FName(TEXT("log")), FName(TEXT("win.log"))), TEXT("log"), TEXT("win.log"), 31);
	AddPart(SNew(SBSSkillsWindow, InOwner, FName(TEXT("skills")), FName(TEXT("win.skills"))), TEXT("skills"), TEXT("win.skills"), 31);
	// The atlas uses the quest log's place. Only one of the log, the skills window, the character window and the atlas is open.
	AddPart(SNew(SBSAtlasWindow, InOwner, FName(TEXT("atlas")), FName(TEXT("win.log"))), TEXT("atlas"), TEXT("win.log"), 31);
	// The quest window has a group of its own: win.left's place and width, and room to grow downwards with its words.
	AddPart(SNew(SBSQuestWindow, InOwner, FName(TEXT("quest")), FName(TEXT("win.quest"))), TEXT("quest"), TEXT("win.quest"), 32);
	AddPart(SNew(SBSMountWindow, InOwner, FName(TEXT("mount")), FName(TEXT("win.left"))), TEXT("mount"), TEXT("win.left"), 33);
	AddPart(SNew(SBSGuildWindow, InOwner, FName(TEXT("guild")), FName(TEXT("win.left"))), TEXT("guild"), TEXT("win.left"), 33);
	// A village's notice board: a person's place, as tall as its three notices need (the quest window's group).
	AddPart(SNew(SBSBoardWindow, InOwner, FName(TEXT("board")), FName(TEXT("win.quest"))), TEXT("board"), TEXT("win.quest"), 33);
	// A thing's pictures (quests-002: the treasure map) in the middle, where the log lies.
	AddPart(SNew(SBSPictureWindow, InOwner, FName(TEXT("pictures")), FName(TEXT("win.log"))), TEXT("pictures"), TEXT("win.log"), 35);
	// A vendor's and a trainer's window have a person's place; the character window stands beside any of them.
	AddPart(SNew(SBSVendorWindow, InOwner, FName(TEXT("vendor")), FName(TEXT("win.left"))), TEXT("vendor"), TEXT("win.left"), 34);
	AddPart(SNew(SBSTrainerWindow, InOwner, FName(TEXT("trainer")), FName(TEXT("win.left"))), TEXT("trainer"), TEXT("win.left"), 34);
	AddPart(SNew(SBSCharacterWindow, InOwner, FName(TEXT("character2")), FName(TEXT("win.left2"))), TEXT("character2"), TEXT("win.left2"), 30);
	// The secret demon (demon-001): the pentagram's question marks in a person's place, the reward's choice in the quest
	// window's (room for two cards), and the red notice under the news's line.
	AddPart(SNew(SBSDemonRiddleWindow, InOwner, FName(TEXT("demon_riddle")), FName(TEXT("win.left"))), TEXT("demon_riddle"), TEXT("win.left"), 35);
	AddPart(SNew(SBSDemonChoiceWindow, InOwner, FName(TEXT("demon_choice")), FName(TEXT("win.quest"))), TEXT("demon_choice"), TEXT("win.quest"), 35);
	AddPart(SNew(SBSDemonOmen, InOwner, FName(TEXT("demon_omen")), FName(TEXT("hud.error"))), TEXT("demon_omen"), TEXT("hud.error"), 37);

	// A group's question (who invites him, who asks to be let in) lies over every window and the map: it waits for him.
	AddPart(SNew(SBSGroupAsk, InOwner, FName(TEXT("group_ask")), FName(TEXT("win.group.ask"))), TEXT("group_ask"), TEXT("win.group.ask"), 41);

	// The map and the tooltips lie over everything and fill the picture.
	const TWeakObjectPtr<UBSUISubsystem> WeakOwner = Owner;
	TSharedRef<SBSMapWindow> Map = SNew(SBSMapWindow, InOwner);
	Map->SetVisibility(TAttribute<EVisibility>::CreateLambda([WeakOwner]()
	{
		const UBSUISubsystem* Now = WeakOwner.Get();
		return (Now && Now->IsPartVisible(TEXT("map"))) ? EVisibility::Visible : EVisibility::Collapsed;
	}));
	Canvas->AddSlot().Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)).Offset(FMargin(0.f)).ZOrder(40)[ SNew(SBSMovableWindow, Map) ];
	Parts.Add(MakeTuple(FName(TEXT("map")), FName(NAME_None), TSharedPtr<SWidget>(Map)));

	// A spyglass's lens: over the HUD and its windows, under the map's place (they are never open together).
	TSharedRef<SBSSpyglassLayer> Lens = SNew(SBSSpyglassLayer, InOwner);
	Lens->SetVisibility(TAttribute<EVisibility>::CreateLambda([WeakOwner]()
	{
		const UBSUISubsystem* Now = WeakOwner.Get();
		return (Now && Now->IsPartVisible(TEXT("spyglass"))) ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
	}));
	Canvas->AddSlot().Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)).Offset(FMargin(0.f)).ZOrder(39)[ Lens ];
	Parts.Add(MakeTuple(FName(TEXT("spyglass")), FName(NAME_None), TSharedPtr<SWidget>(Lens)));

	// The title and the new hero's page: over the HUD and the map, under the settings.
	TSharedRef<SBSTitleLayer> Title = SNew(SBSTitleLayer, InOwner);
	Title->SetVisibility(TAttribute<EVisibility>::CreateLambda([WeakOwner]()
	{
		const UBSUISubsystem* Now = WeakOwner.Get();
		return (Now && Now->IsPartVisible(TEXT("title"))) ? EVisibility::Visible : EVisibility::Collapsed;
	}));
	Canvas->AddSlot().Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)).Offset(FMargin(0.f)).ZOrder(44)[ SNew(SBSMovableWindow, Title) ];
	Parts.Add(MakeTuple(FName(TEXT("title")), FName(NAME_None), TSharedPtr<SWidget>(Title)));
	TitleLayer = Title;

	// The emote wheel while X is held (SBSHudEmotes.cpp): over the HUD, its windows and the news, under the spyglass,
	// the map and the menu (each of those shuts it). It takes every click while it is open.
	TSharedRef<SBSEmoteWheel> Wheel = SNew(SBSEmoteWheel, InOwner);
	Wheel->SetVisibility(TAttribute<EVisibility>::CreateLambda([WeakOwner]()
	{
		const UBSUISubsystem* Now = WeakOwner.Get();
		return (Now && Now->IsEmoteWheelOpen()) ? EVisibility::Visible : EVisibility::Collapsed;
	}));
	Canvas->AddSlot().Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)).Offset(FMargin(0.f)).ZOrder(38)[ Wheel ];
	Parts.Add(MakeTuple(FName(TEXT("emotes")), FName(NAME_None), TSharedPtr<SWidget>(Wheel)));

	// The menu of a right click on a player (SBSHudGroup.cpp): over the HUD and its windows, under the map.
	TSharedRef<SBSGroupMenu> GroupMenu = SNew(SBSGroupMenu, InOwner);
	GroupMenu->SetVisibility(TAttribute<EVisibility>::CreateLambda([WeakOwner]()
	{
		const UBSUISubsystem* Now = WeakOwner.Get();
		return (Now && Now->IsPartVisible(TEXT("group_menu"))) ? EVisibility::Visible : EVisibility::Collapsed;
	}));
	Canvas->AddSlot().Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)).Offset(FMargin(0.f)).ZOrder(38)[ GroupMenu ];
	Parts.Add(MakeTuple(FName(TEXT("group_menu")), FName(NAME_None), TSharedPtr<SWidget>(GroupMenu)));

	TSharedRef<SScaleBox> MarketPanel = SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::Both)
		[ SNew(SBox).Padding(FMargin(52.f,32.f)) [ SNew(SBSMovableWindow, SNew(SBSMarket, InOwner), Canvas, true) ] ];
	MarketPanel->SetVisibility(TAttribute<EVisibility>::CreateLambda([WeakOwner]()
	{
		const UBSUISubsystem* Now = WeakOwner.Get();
		return (Now && Now->IsPartVisible(TEXT("market"))) ? EVisibility::Visible : EVisibility::Collapsed;
	}));
	Canvas->AddSlot().Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)).Offset(FMargin(0.f)).ZOrder(41)[ MarketPanel ];
	Parts.Add(MakeTuple(FName(TEXT("market")), FName(NAME_None), TSharedPtr<SWidget>(MarketPanel)));

	// Player-to-player trade invite prompt and two-column trade window (SBSHudP2PTrade.cpp).
	TSharedRef<SBSP2PTradeLayer> P2PTrade = SNew(SBSP2PTradeLayer, InOwner);
	P2PTrade->SetVisibility(TAttribute<EVisibility>::CreateLambda([WeakOwner]()
	{
		const UBSUISubsystem* Now = WeakOwner.Get();
		return (Now && Now->IsPartVisible(TEXT("p2p_trade"))) ? EVisibility::Visible : EVisibility::Collapsed;
	}));
	Canvas->AddSlot().Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)).Offset(FMargin(0.f)).ZOrder(42)[ SNew(SBSMovableWindow, P2PTrade) ];
	Parts.Add(MakeTuple(FName(TEXT("p2p_trade")), FName(NAME_None), TSharedPtr<SWidget>(P2PTrade)));

	// The menu and the settings lie over the map too.
	TSharedRef<SBSPauseLayer> Pause = SNew(SBSPauseLayer, InOwner);
	Pause->SetVisibility(TAttribute<EVisibility>::CreateLambda([WeakOwner]()
	{
		const UBSUISubsystem* Now = WeakOwner.Get();
		return (Now && Now->IsPartVisible(TEXT("pause"))) ? EVisibility::Visible : EVisibility::Collapsed;
	}));
	Canvas->AddSlot().Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)).Offset(FMargin(0.f)).ZOrder(45)[ SNew(SBSMovableWindow, Pause) ];
	Parts.Add(MakeTuple(FName(TEXT("pause")), FName(NAME_None), TSharedPtr<SWidget>(Pause)));

	TSharedRef<SBSTooltipLayer> Tips = SNew(SBSTooltipLayer, InOwner);
	Tips->SetVisibility(EVisibility::HitTestInvisible);
	Canvas->AddSlot().Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)).Offset(FMargin(0.f)).ZOrder(50)[ Tips ];
	Parts.Add(MakeTuple(FName(TEXT("tooltip")), FName(NAME_None), TSharedPtr<SWidget>(Tips)));
}

void SBSHudRoot::AddPart(const TSharedRef<SWidget>& Widget, FName Part, FName Group, int32 ZOrder)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	const FBSUIGroup& Sheet = Subsystem->GetStyle().Group(Group);
	const bool bWindow = Group.ToString().StartsWith(TEXT("win."));
	TSharedRef<SWidget> SlotWidget = Widget;
	if (bWindow || Part == TEXT("chat"))
	{
		SlotWidget = SNew(SBSMovableWindow, Widget, Canvas);
	}
	TAttribute<FMargin> Offset(FMargin(Sheet.Offset.X, Sheet.Offset.Y, Sheet.Size.X, Sheet.Size.Y));
	if (Part == TEXT("menu"))
	{
		Offset = TAttribute<FMargin>::CreateLambda([this]()
		{
			const FBox2f& Box = MenuBar->Bounds;
			const FVector2f Corner = Box.Max - ViewportSize / FMath::Max(Scale, 0.01f);
			return FMargin(Corner.X, Corner.Y, Box.GetSize().X, Box.GetSize().Y);
		});
	}
	Canvas->AddSlot()
		.Anchors(FAnchors(Sheet.Anchor.X, Sheet.Anchor.Y))
		.Alignment(FVector2D(Sheet.Anchor.X, Sheet.Anchor.Y))
		.Offset(Offset)
		.AutoSize(false)
		.ZOrder(ZOrder)
		[
			SlotWidget
		];

	// Banner, error line, cast bar and the like never take the mouse; the rest take it where they are solid.
	static const TSet<FName> NoMouse = { TEXT("banner"), TEXT("error"), TEXT("cast"), TEXT("toast"), TEXT("tracker"), TEXT("help"), TEXT("demon_omen") };
	const bool bMouse = !NoMouse.Contains(Part);
	const TWeakObjectPtr<UBSUISubsystem> WeakOwner = Owner;
	Widget->SetVisibility(TAttribute<EVisibility>::CreateLambda([WeakOwner, Part, bMouse]()
	{
		const UBSUISubsystem* Now = WeakOwner.Get();
		if (!Now || !Now->IsPartVisible(Part))
		{
			return EVisibility::Collapsed;
		}
		return bMouse ? EVisibility::Visible : EVisibility::HitTestInvisible;
	}));
	Parts.Add(MakeTuple(Part, Group, TSharedPtr<SWidget>(Widget)));
	// A window's part (its group is "win. ..."): GetWindowBoxes asks for these every frame.
	if (bWindow)
	{
		WindowParts.Add(Parts.Num() - 1);
	}
	// Every part but the chat is a group's painter (SBSHudPart): kept as that for GetKeepOut.
	static const FName Chat(TEXT("chat"));
	if (Part != Chat)
	{
		HudParts.Add(Part, static_cast<SBSHudPart*>(&Widget.Get()));
	}
}

void SBSHudRoot::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	const UBSUISettings* Settings = Subsystem->GetSettings();

	// The picture's size in real pixels, whatever scale the engine laid this widget out at.
	const float Outer = FMath::Max(AllottedGeometry.Scale, 0.01f);
	ViewportSize = FVector2f(AllottedGeometry.GetLocalSize()) * Outer;
	RootOrigin = FVector2f(AllottedGeometry.GetAbsolutePosition());
	if (ViewportSize.X < 1.f || ViewportSize.Y < 1.f)
	{
		return;
	}
	const float Fit = FMath::Min(ViewportSize.X / static_cast<float>(Settings->ReferenceSize.X), ViewportSize.Y / static_cast<float>(Settings->ReferenceSize.Y));
	Scale = FMath::Clamp(Fit, Settings->MinScale, Settings->MaxScale) * Settings->DefaultScaleBoost * Subsystem->GetInterfaceScale();
	// Never so large that the sheet has less room than the layout needs.
	const float Room = FMath::Min(ViewportSize.X / static_cast<float>(FMath::Max(Settings->MinSheetSize.X, 1.0)), ViewportSize.Y / static_cast<float>(FMath::Max(Settings->MinSheetSize.Y, 1.0)));
	Scale = FMath::Min(Scale, Room);
	InnerScale = Scale / Outer;
	Subsystem->ReportScale(Scale, ViewportSize, ViewportSize / Scale);

	if (MenuBar->GetVisibility().IsVisible())
	{
		const FVector2f Design = ViewportSize / Scale;
		const FBSUIStyle& Style = Subsystem->GetStyle();
		TArray<FBox2f, TInlineAllocator<24>> Obstacles;
		for (const auto& Entry : Parts)
		{
			const FName Group = Entry.Get<1>();
			const TSharedPtr<SWidget>& Widget = Entry.Get<2>();
			if (Group.IsNone() || Widget.Get() == MenuBar.Get() || !Widget->GetVisibility().IsVisible())
			{
				continue;
			}
			const FBSUIGroup& Sheet = Style.Group(Group);
			const FVector2f Min = Sheet.Anchor * (Design - Sheet.Size) + Sheet.Offset + FBSWindowDrag::Shift(*Widget);
			Obstacles.Emplace(Min, Min + Sheet.Size);
		}
		MenuBar->ArrangeButtons(Style.Group(TEXT("hud.menu")), Design, Obstacles);
	}

	// The world's layer hears the mouse only where a name plate is, and only if plates may be clicked.
	if (WorldLayer.IsValid())
	{
		const bool bShown = Subsystem->IsPartVisible(TEXT("world"));
		WorldLayer->SetVisibility(!bShown ? EVisibility::Collapsed : (Settings->bClickNameplateToTarget ? EVisibility::Visible : EVisibility::HitTestInvisible));
	}
}

void SBSHudRoot::GetPartRects(TArray<FPartRect>& Out) const
{
	Out.Reset();
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	const FVector2f Design = ViewportSize / FMath::Max(Scale, 0.01f);
	for (const TTuple<FName, FName, TSharedPtr<SWidget>>& Entry : Parts)
	{
		const FName Group = Entry.Get<1>();
		if (Group.IsNone())
		{
			continue;
		}
		FPartRect Rect;
		Rect.Part = Entry.Get<0>();
		Rect.Group = Group;
		const FBSUIGroup& Sheet = Subsystem->GetStyle().Group(Group);
		const FVector2f Min = Sheet.Anchor * Design + Sheet.Offset - Sheet.Anchor * Sheet.Size;
		const TSharedPtr<SWidget>& Widget = Entry.Get<2>();
		const FVector2f Placed = Min + FBSWindowDrag::Shift(*Widget);
		Rect.Sheet = FBox2f(Placed * Scale, (Placed + Sheet.Size) * Scale);
		if (Widget.Get() == MenuBar.Get() && MenuBar->Bounds.bIsValid)
		{
			Rect.Sheet = FBox2f(MenuBar->Bounds.Min * Scale, MenuBar->Bounds.Max * Scale);
			Rect.MenuPitch = MenuBar->Pitch * Scale;
		}
		Rect.bVisible = Widget.IsValid() && Widget->GetVisibility().IsVisible();
		if (Rect.bVisible)
		{
			const FGeometry& Geometry = Widget->GetTickSpaceGeometry();
			const FVector2f TopLeft = FVector2f(Geometry.GetAbsolutePosition()) - RootOrigin;
			Rect.Widget = FBox2f(TopLeft, TopLeft + FVector2f(Geometry.GetAbsoluteSize()));
		}
		Out.Add(Rect);
	}
}

void SBSHudRoot::GetWindowBoxes(const FBSUIPaint& Paint, const FBSUIModel& Model, TArray<FBox2f>& Out) const
{
	// A window's plate lets the world through a little (opacity plate.window): a townsperson's name behind the open
	// character window showed through it, on the hero's own name (the judge's look, bag-001).
	Out.Reset();
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	const FVector2f Design = Model.DesignSize;
	TArray<FBox2f>& Drawn = FootprintBoxes;
	for (const int32 Index : WindowParts)
	{
		const TTuple<FName, FName, TSharedPtr<SWidget>>& Entry = Parts[Index];
		const FName Group = Entry.Get<1>();
		const TSharedPtr<SWidget>& Widget = Entry.Get<2>();
		if (!Widget.IsValid() || !Widget->GetVisibility().IsVisible())
		{
			continue;
		}
		const FBSUIGroup& Sheet = Subsystem->GetStyle().Group(Group);
		const FVector2f Min = Sheet.Anchor * Design + Sheet.Offset - Sheet.Anchor * Sheet.Size + FBSWindowDrag::Shift(*Widget);
		Drawn.Reset();
		if (SBSHudPart* const* Painter = HudParts.Find(Entry.Get<0>()))
		{
			(*Painter)->Footprint(Paint, Model, Sheet, Drawn);
		}
		else
		{
			Drawn.Add(FBox2f(FVector2f::ZeroVector, Sheet.Size));
		}
		for (const FBox2f& Box : Drawn)
		{
			Out.Add(FBox2f(Min + Box.Min, Min + Box.Max));
		}
	}
}

void SBSHudRoot::GetKeepOut(const FBSUIPaint& Paint, const FBSUIModel& Model, TArray<TPair<FName, FBox2f>>& Out) const
{
	Out.Reset();
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return;
	}
	const FVector2f Design = Model.DesignSize;
	TArray<FBox2f, TInlineAllocator<4>> Boxes;
	static const FName Banner(TEXT("banner"));
	for (const TTuple<FName, FName, TSharedPtr<SWidget>>& Entry : Parts)
	{
		const FName Part = Entry.Get<0>();
		const FName Group = Entry.Get<1>();
		const TSharedPtr<SWidget>& Widget = Entry.Get<2>();
		// The title in the middle is asked for word by word (BSUIBannerBoxes), not as its whole group.
		if (Group.IsNone() || Part == Banner || !Widget.IsValid() || !Widget->GetVisibility().IsVisible())
		{
			continue;
		}
		const FBSUIGroup& Sheet = Subsystem->GetStyle().Group(Group);
		const FVector2f Min = Widget.Get() == MenuBar.Get() ? MenuBar->Bounds.Min
			: Sheet.Anchor * Design + Sheet.Offset - Sheet.Anchor * Sheet.Size + FBSWindowDrag::Shift(*Widget);
		Boxes.Reset();
		if (SBSHudPart* const* Painter = HudParts.Find(Part))
		{
			TArray<FBox2f> Drawn;
			(*Painter)->Footprint(Paint, Model, Sheet, Drawn);
			Boxes.Append(Drawn);
		}
		else
		{
			Boxes.Add(FBox2f(FVector2f::ZeroVector, Sheet.Size));
		}
		for (const FBox2f& Box : Boxes)
		{
			Out.Add(TPair<FName, FBox2f>(Part, FBox2f(Min + Box.Min, Min + Box.Max)));
		}
	}
}

void SBSHudRoot::FocusTitle()
{
	if (TitleLayer.IsValid() && FSlateApplication::IsInitialized() && !TitleLayer->HasKeyboardFocus())
	{
		FSlateApplication::Get().SetKeyboardFocus(TitleLayer, EFocusCause::SetDirectly);
	}
}
