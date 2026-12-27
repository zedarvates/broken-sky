#pragma once

#include "CoreMinimal.h"
#include "Layout/ArrangedChildren.h"
#include "Types/ISlateMetaData.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SViewport.h"

// One state per widget, even when several windows use the same layout group.
struct FBSWindowDrag : ISlateMetaData
{
	SLATE_METADATA_TYPE(FBSWindowDrag, ISlateMetaData)

	FBox2f Frame = FBox2f(ForceInit);
	FBox2f Grip = FBox2f(ForceInit);
	FVector2f Offset = FVector2f::ZeroVector;
	FVector2f PressOffset = FVector2f::ZeroVector;
	FVector2D Press = FVector2D::ZeroVector;
	float ReservedLeft = 0.f;
	bool bMoved = false;

	void Header(const FBox2f& Box, float ClearOf = 0.f)
	{
		Frame = Box;
		if (!Box.bIsValid)
		{
			Grip = FBox2f(ForceInit);
			return;
		}
		// Leave room for the close cross and for tabs in the settings header.
		Grip = FBox2f(FVector2f(FMath::Max3(Box.Min.X, ClearOf, Box.Min.X + ReservedLeft), Box.Min.Y),
			FVector2f(Box.Max.X - 46.f, Box.Min.Y + 52.f));
	}

	FVector2f Limit(FVector2f Desired, FVector2f Home, FVector2f Size, FVector2f Screen) const
	{
		const FVector2f Room = Screen - Size;
		return FVector2f(
			FMath::Clamp(Home.X + Desired.X, FMath::Min(0.f, Room.X), FMath::Max(0.f, Room.X)),
			FMath::Clamp(Home.Y + Desired.Y, 0.f, FMath::Max(0.f, Room.Y))) - Home;
	}

	bool Begin(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (Event.GetEffectingButton() != EKeys::LeftMouseButton || !Grip.bIsValid ||
			!Grip.IsInside(FVector2f(Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()))))
		{
			return false;
		}
		Press = Event.GetScreenSpacePosition();
		PressOffset = Offset;
		return true;
	}

	void Move(const FGeometry& Geo, const FPointerEvent& Event)
	{
		const FVector2f Delta(Event.GetScreenSpacePosition() - Press);
		Offset = PressOffset + Delta / FMath::Max(Geo.Scale, 0.01f);
		bMoved = true;
	}

	// Modal widgets cover the whole screen. Move only their frame, keeping the scrim fixed.
	FBox2f Place(FVector2f Home, FVector2f Size, FVector2f Screen)
	{
		if (bMoved)
		{
			Offset = Limit(Offset, Home, Size, Screen);
		}
		const FVector2f Min = Home + Offset;
		Header(FBox2f(Min, Min + Size), Min.X);
		return Frame;
	}

	static FBox2f Modal(const SWidget& Widget, FVector2f Home, FVector2f Size, FVector2f Screen)
	{
		const auto State = Widget.GetMetaData<FBSWindowDrag>();
		return State ? State->Place(Home, Size, Screen) : FBox2f(Home, Home + Size);
	}

	static FVector2f Shift(const SWidget& Widget)
	{
		const auto State = Widget.GetMetaData<FBSWindowDrag>();
		return State ? State->Offset : FVector2f::ZeroVector;
	}
};

// Preview the press before inventory, skill and map handlers can capture it.
// A null viewport means that the child positions its own modal frame.
class SBSMovableWindow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SBSMovableWindow) : _HeaderScale(1.f) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_ATTRIBUTE(float, HeaderScale)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args, TSharedPtr<SViewport> Viewport)
	{
		HeaderScale = Args._HeaderScale;
		Construct(Args, Args._Content.Widget, Viewport, true);
	}

	void Construct(const FArguments&, TSharedRef<SWidget> Content, TSharedPtr<SWidget> Viewport = nullptr, bool bUseWholePanel = false)
	{
		bWholePanel = bUseWholePanel;
		Bounds = Viewport;
		Content->AddMetadata(State);
		SetVisibility(EVisibility::SelfHitTestInvisible);
		ChildSlot[Content];
	}

	virtual void OnArrangeChildren(const FGeometry& Geo, FArrangedChildren& Children) const override
	{
		const auto& Child = ChildSlot.GetWidget();
		const EVisibility Visibility = Child->GetVisibility();
		if (!Children.Accepts(Visibility)) return;
		FVector2f Shift = FVector2f::ZeroVector;
		if (const auto View = Bounds.Pin())
		{
			if (State->bMoved)
			{
				if (bWholePanel)
				{
					State->Frame = FBox2f(FVector2f::ZeroVector, FVector2f(Geo.GetLocalSize()));
				}
				const FGeometry& Screen = View->GetTickSpaceGeometry();
				const FGeometry& Slot = GetTickSpaceGeometry();
				const float Scale = FMath::Max(Slot.Scale, 0.01f);
				const FVector2f Home = FVector2f(Slot.GetAbsolutePosition() - Screen.GetAbsolutePosition()) / Scale;
				Shift = State->Offset = State->Limit(State->Offset, Home + State->Frame.Min,
					State->Frame.GetSize(), FVector2f(Screen.GetAbsoluteSize()) / Scale);
			}
		}
		Children.AddWidget(Visibility, Geo.MakeChild(Child, Geo.GetLocalSize(), FSlateLayoutTransform(Shift)));
	}

	virtual FReply OnPreviewMouseButtonDown(const FGeometry&, const FPointerEvent& Event) override
	{
		const auto& Child = ChildSlot.GetWidget();
		if (bWholePanel)
		{
			State->Header(FBox2f(FVector2f::ZeroVector, FVector2f(Child->GetTickSpaceGeometry().GetLocalSize())));
			const float Inner = HeaderScale.Get(1.f);
			State->Grip.Max = FVector2f(State->Frame.Max.X - 46.f * Inner, 52.f * Inner);
		}
		return State->Begin(Child->GetTickSpaceGeometry(), Event)
			? FReply::Handled().CaptureMouse(SharedThis(this)) : FReply::Unhandled();
	}

	virtual FReply OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event) override
	{
		if (!HasMouseCapture()) return FReply::Unhandled();
		if (!ChildSlot.GetWidget()->GetVisibility().IsVisible() || !Event.IsMouseButtonDown(EKeys::LeftMouseButton))
		{
			return FReply::Handled().ReleaseMouseCapture();
		}
		State->Move(Geo, Event);
		Invalidate(EInvalidateWidgetReason::Layout);
		return FReply::Handled();
	}

	virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event) override
	{
		return HasMouseCapture() && Event.GetEffectingButton() == EKeys::LeftMouseButton
			? FReply::Handled().ReleaseMouseCapture() : FReply::Unhandled();
	}

private:
	TSharedRef<FBSWindowDrag> State = MakeShared<FBSWindowDrag>();
	TWeakPtr<SWidget> Bounds;
	TAttribute<float> HeaderScale;
	bool bWholePanel = false;
};
