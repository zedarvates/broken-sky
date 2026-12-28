#pragma once

#include "CoreMinimal.h"
#include "BSWestInput.h"
#include "BSWindowDrag.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

// Local presentation only. Never store session, counts, stats or equipment.
struct FBSWestWindow
{
    BSWestInput::FPose Pose;
    FString Path;
    bool bDragging = false, bSizing = false;
    FVector2f Press, Start;
    float StartZoom = 1.f;

    void Load(const FString& Hero, const FString& Panel, FVector2f Home, TMap<FString,int32>* Cells = nullptr)
    {
        Pose = {Home.X, Home.Y, 1.f};
        if (Hero.IsEmpty() || Hero.Len() > 20 || !Hero.IsNumeric()) return;
        for (TCHAR C : Hero) if (C < '0' || C > '9') return;
        Path = FPaths::ProjectSavedDir() / TEXT("WestFieldUI") / Hero / (Panel + TEXT(".txt"));
        TArray<FString> Lines;
        if (IFileManager::Get().FileSize(*Path) > 65536 ||
            !FFileHelper::LoadFileToStringArray(Lines, *Path) || Lines.IsEmpty()) return;
        FVector Parsed;
        if (Parsed.InitFromString(Lines[0]))
        {
            BSWestInput::FPose Value{float(Parsed.X), float(Parsed.Y), float(Parsed.Z)};
            if (Value.Valid()) Pose = Value;
        }
        if (!Cells) return;
        for (int32 I = 1; I < Lines.Num(); ++I)
        {
            FString Id, Value;
            int32 Cell;
            if (Lines[I].Split(TEXT("="), &Id, &Value) && Id.IsNumeric() &&
                LexTryParseString(Cell, *Value) && Cell >= 0) Cells->Add(Id, Cell);
        }
    }

    void Save(const TMap<FString,int32>* Cells = nullptr) const
    {
        if (Path.IsEmpty()) return;
        TArray<FString> Lines{FVector(Pose.X, Pose.Y, Pose.Zoom).ToString()};
        if (Cells)
            for (const auto& Pair : *Cells)
                if (Pair.Key.IsNumeric()) Lines.Add(Pair.Key + TEXT("=") + FString::FromInt(Pair.Value));
        if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true) ||
            !FFileHelper::SaveStringArrayToFile(Lines, *Path))
            UE_LOG(LogTemp, Warning, TEXT("West Field UI layout could not be saved"));
    }

    FSlateLayoutTransform Layout(FVector2f Screen, FVector2f Size, float Base) const
    {
        const float Fit = FMath::Min(Screen.X / Size.X, Screen.Y / Size.Y);
        const float Scale = FMath::Max(.001f, FMath::Min(Base * Pose.Zoom, Fit));
        return FSlateLayoutTransform(Scale, (Screen - Size * Scale) * FVector2f(Pose.X, Pose.Y));
    }

    bool Begin(FVector2f Mouse, FVector2f Point, FVector2f Size, FVector2f Origin)
    {
        bSizing = Point.X >= Size.X - 20 && Point.Y >= Size.Y - 20;
        if (!bSizing && (Point.Y > 44 || Point.X >= Size.X - 52)) return false;
        bDragging = true;
        Press = Mouse;
        Start = Origin;
        StartZoom = Pose.Zoom;
        return true;
    }

    void Move(FVector2f Mouse, FVector2f Screen, FVector2f Size, float Base)
    {
        const FVector2f Delta = Mouse - Press;
        if (bSizing)
            Pose.Zoom = FMath::Clamp(StartZoom + Delta.X / FMath::Max(1.f, Base * Size.X), .65f, 1.5f);
        const FVector2f Target = bSizing ? Start : Start + Delta;
        const FVector2f Room = Screen - Size * Layout(Screen, Size, Base).GetScale();
        Pose.Move(Target.X, Target.Y, Room.X, Room.Y);
    }
};

// A full viewport slot, hit-testable only over its actual child.
class SBSWestFrame final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SBSWestFrame) {}
        SLATE_DEFAULT_SLOT(FArguments, Content)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args, const FString& Hero, const FString& Panel, FVector2f Home)
    {
        Position.Load(Hero, Panel, Home);
        SetVisibility(EVisibility::SelfHitTestInvisible);
        Args._Content.Widget->AddMetadata(MakeShared<FBSWindowDrag>());
        ChildSlot[Args._Content.Widget];
    }

    void OnArrangeChildren(const FGeometry& G, FArrangedChildren& Children) const override
    {
        const auto& Child = ChildSlot.GetWidget();
        const FVector2f Size(Child->GetDesiredSize());
        if (Size.X <= 0 || Size.Y <= 0 || !Children.Accepts(Child->GetVisibility())) return;
        Children.AddWidget(G.MakeChild(Child, Size, Position.Layout(FVector2f(G.GetLocalSize()), Size, 1.f)));
    }

    FReply OnPreviewMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override
    {
        if (E.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
        const auto& Child = ChildSlot.GetWidget()->GetTickSpaceGeometry();
        if (!Position.Begin(FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition())),
            FVector2f(Child.AbsoluteToLocal(E.GetScreenSpacePosition())), FVector2f(Child.GetLocalSize()),
            FVector2f(G.AbsoluteToLocal(Child.GetAbsolutePosition())))) return FReply::Unhandled();
        return FReply::Handled().CaptureMouse(SharedThis(this));
    }

    FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override
    {
        if (!HasMouseCapture() || !Position.bDragging) return FReply::Unhandled();
        Position.Move(FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition())), FVector2f(G.GetLocalSize()),
                      FVector2f(ChildSlot.GetWidget()->GetDesiredSize()), 1.f);
        Invalidate(EInvalidateWidgetReason::Layout);
        return FReply::Handled();
    }

    FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& E) override
    {
        if (!Position.bDragging || E.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
        Position.bDragging = false;
        Position.Save();
        return FReply::Handled().ReleaseMouseCapture();
    }

    void OnMouseCaptureLost(const FCaptureLostEvent& E) override
    {
        Position.bDragging = false;
        SCompoundWidget::OnMouseCaptureLost(E);
    }

private:
    FBSWestWindow Position;
};
