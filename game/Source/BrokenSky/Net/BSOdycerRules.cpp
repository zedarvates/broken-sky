#include "BSOdycerMode.h"
#include "BSWindowDrag.h"

#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
#include "BSNetCall.h"
#include "BSWorldRules.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "BSOdycerEvening.h"

namespace BSOdycerRules
{
	static bool Visible(const FBSRuleSpec& Spec)
	{
		return Spec.bOdycer;
	}

	// Keep all server values, including hidden rows, for the compare-and-set.
	static TSharedPtr<FJsonObject> Decode(const FString& Document)
	{
		const FBSWorldRules& Rules = FBSWorldRules::Get();
		TSharedPtr<FJsonObject> Root;
		const TSharedPtr<FJsonObject>* Values = nullptr;
		double Version = 0;
		if (!Rules.Schema || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Document), Root) || !Root ||
			!Root->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
			!Root->TryGetObjectField(TEXT("values"), Values) || (*Values)->Values.Num() != Rules.Specs.Num()) return nullptr;
		for (const FBSRuleSpec& Spec : Rules.Specs)
		{
			double N = 0;
			if (!(*Values)->TryGetNumberField(Spec.Key, N) || !FMath::IsFinite(N) ||
				N < Spec.Min || N > Spec.Max || int32(N) != N) return nullptr;
		}
		return *Values;
	}
}

class SBSOdycerRules final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SBSOdycerRules) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&, ABSOdycerMode* Owner, TSharedPtr<FJsonObject> Values)
	{
		Mode = Owner;
		Confirmed = MoveTemp(Values);
		TSharedRef<SWrapBox> Tabs = SNew(SWrapBox).UseAllottedSize(true);
		const FBSWorldRules& Rules = FBSWorldRules::Get();
		int32 First = INDEX_NONE;
		for (int32 Group = 0; Group < Rules.Groups.Num(); ++Group)
		{
			if (!Rules.Specs.ContainsByPredicate([Group](const FBSRuleSpec& Spec)
				{ return Spec.Group == Group && BSOdycerRules::Visible(Spec); })) continue;
			if (First == INDEX_NONE) First = Group;
			Tabs->AddSlot().Padding(3.f)
			[
				SNew(SButton).Text(FText::FromString(Rules.Groups[Group])).IsFocusable(false)
				.IsEnabled_Lambda([this, Group]() { return Group != Selected; })
				.OnClicked(this, &SBSOdycerRules::SelectGroup, Group)
			];
		}
		// This panel is created only after the server authorizes the F1 rules request.
		Tabs->AddSlot().Padding(3.f)
		[
			SNew(SButton).Text(FText::FromString(TEXT("Multijoueur"))).IsFocusable(false)
			.IsEnabled_Lambda([this]{return !bWaiting && !bStale;})
			.OnClicked(this, &SBSOdycerRules::OpenEvening)
		];
		Tabs->AddSlot().Padding(3.f)
		[
			SNew(SButton).Text(FText::FromString(TEXT("H\u00f4tel des ventes"))).IsFocusable(false)
			.IsEnabled_Lambda([this]() { return !bWaiting; })
			.OnClicked_Lambda([this]()
			{
				if (auto* Game = Mode.Get())
				{
					Game->CloseRules();
					Game->ToggleMarket(Game->GetWorld()->GetFirstPlayerController(),true);
				}
				return FReply::Handled();
			})
		];
		ChildSlot.HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SBSMovableWindow, Owner->GetWorld()->GetGameViewport()->GetGameViewportWidget())
			[
				SNew(SBox).WidthOverride(680.f).MaxDesiredHeight(520.f)
				[
					SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
					.BorderBackgroundColor(FLinearColor(.025f, .037f, .055f, .98f)).Padding(20.f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().Padding(3.f, 4.f)
						[SNew(STextBlock).Text(FText::FromString(TEXT("Odycer   /   General rules                    F1 or Esc to close")))
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 16)).ColorAndOpacity(FLinearColor(1.f,.78f,.42f))]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f)[Tabs]
						+ SVerticalBox::Slot().FillHeight(1.f)
						[SAssignNew(Rows, SScrollBox).IsEnabled_Lambda([this]() { return !bWaiting && !bStale; })]
						+ SVerticalBox::Slot().AutoHeight().Padding(3.f, 10.f)
						[SAssignNew(Status, STextBlock).Text(FText::FromString(TEXT("Enter a value and press Enter, or use + / - to apply one step.")))]
					]
				]
			]
		];
		if (FApp::IsUnattended() && FParse::Param(FCommandLine::Get(), TEXT("BSEveningAdminProbe"))) OpenEvening();
		else SelectGroup(First);
	}

private:
	TWeakObjectPtr<ABSOdycerMode> Mode;
	TSharedPtr<FJsonObject> Confirmed;
	TSharedPtr<SScrollBox> Rows;
	TSharedPtr<STextBlock> Status;
	int32 Selected = INDEX_NONE;
	bool bWaiting = false, bStale = false;

	FReply OpenEvening()
	{
		Selected = INDEX_NONE;
		Rows->ClearChildren();
		if (Mode.IsValid())
			Rows->AddSlot()[SNew(SBox).HeightOverride(280.f)[SNew(SBSOdycerEvening, Mode.Get())]];
		Status->SetText(FText::GetEmpty());
		return FReply::Handled();
	}

	int32 Current(int32 Index) const
	{
		return int32(Confirmed->GetNumberField(FBSWorldRules::Get().Specs[Index].Key));
	}

	FReply SelectGroup(int32 Group)
	{
		Selected = Group;
		Rows->ClearChildren();
		Rows->ScrollToStart();
		const FBSWorldRules& Rules = FBSWorldRules::Get();
		for (int32 Index = 0; Index < Rules.Specs.Num(); ++Index)
		{
			const FBSRuleSpec& Spec = Rules.Specs[Index];
			if (Spec.Group != Group || !BSOdycerRules::Visible(Spec)) continue;
			Rows->AddSlot().Padding(3.f, 6.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().VAlign(VAlign_Center)
				[SNew(STextBlock).Text(FText::FromString(Spec.Label))
					.ToolTipText(FText::FromString(FString::Printf(TEXT("%s   [%d, %d]   step %d"), *Spec.Key, Spec.Min, Spec.Max, Spec.Step)))]
				+ SHorizontalBox::Slot().AutoWidth()
				[SNew(SButton).Text(FText::FromString(TEXT(" - "))).IsFocusable(false)
					.OnClicked(this, &SBSOdycerRules::Step, Index, -Spec.Step)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(5.f, 0.f)
				[SNew(SNumericEntryBox<int32>).MinDesiredValueWidth(112.f).AllowSpin(false)
					.MinValue(Spec.Min).MaxValue(Spec.Max)
					.Value_Lambda([this, Index]() -> TOptional<int32> { return Current(Index); })
					.OnValueCommitted_Lambda([this, Index](int32 Value, ETextCommit::Type How)
						{ if (How == ETextCommit::OnEnter) Submit(Index, Value); })]
				+ SHorizontalBox::Slot().AutoWidth()
				[SNew(SButton).Text(FText::FromString(TEXT(" + "))).IsFocusable(false)
					.OnClicked(this, &SBSOdycerRules::Step, Index, Spec.Step)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(8.f, 0.f).VAlign(VAlign_Center)
				[SNew(STextBlock).MinDesiredWidth(44.f).Text(FText::FromString(Spec.Unit))]
			];
		}
		return FReply::Handled();
	}

	FReply Step(int32 Index, int32 Delta)
	{
		Submit(Index, Current(Index) + Delta);
		return FReply::Handled();
	}

	void Submit(int32 Index, int32 Value)
	{
		if (!Mode.IsValid() || bWaiting || bStale) return;
		const FBSRuleSpec& Spec = FBSWorldRules::Get().Specs[Index];
		Value = FMath::Clamp(Value, Spec.Min, Spec.Max);
		if (Value == Current(Index) || !BSOdycerRules::Visible(Spec)) return;
		auto Next = MakeShared<FJsonObject>();
		Next->Values = Confirmed->Values;
		Next->SetNumberField(Spec.Key, Value);
		auto Root = MakeShared<FJsonObject>();
		Root->SetNumberField(TEXT("version"), 1);
		Root->SetObjectField(TEXT("values"), Next);
		Root->SetObjectField(TEXT("base_values"), Confirmed);
		FString Document;
		if (!FJsonSerializer::Serialize(Root, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Document))) return;
		bWaiting = true;
		Status->SetText(FText::FromString(TEXT("Waiting for the server...")));
		TWeakPtr<SBSOdycerRules> Weak = SharedThis(this);
		Mode->RequestRules(Document, [Weak](bool bOk, const FString& Response)
		{
			auto Panel = Weak.Pin();
			if (!Panel) return;
			auto Snapshot = bOk ? BSOdycerRules::Decode(Response) : nullptr;
			Panel->bWaiting = false;
			Panel->bStale = !Snapshot;
			if (Snapshot) Panel->Confirmed = Snapshot;
			Panel->Status->SetText(FText::FromString(Snapshot ? TEXT("Confirmed by the server.")
				: TEXT("Change not confirmed. Close and reopen with F1 to reload.")));
		});
	}
};

void ABSOdycerMode::ToggleRules()
{
	if (RulesPanel || bReadingRules) return CloseRules();
	CloseInspector();
	bReadingRules = true;
	RequestRules(FString(), [this, Ticket = ++RulesRequest](bool bOk, const FString& Document)
	{
		if (Ticket != RulesRequest) return;
		bReadingRules = false;
		auto Values = bOk ? BSOdycerRules::Decode(Document) : nullptr;
		auto* PC = GetWorld()->GetFirstPlayerController();
		auto* View = GetWorld()->GetGameViewport();
		if (!Values || !PC || !View || IsFallen() || bDone) return;
		bRulesCursor = PC->bShowMouseCursor;
		PC->SetShowMouseCursor(true);
		PC->SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
		bBagOpen = bShopOpen = bPartyOpen = bFactionOpen = false;
		RulesPanel = SNew(SBSOdycerRules, this, Values);
		View->AddViewportWidgetContent(RulesPanel.ToSharedRef(), 125);
	});
}

void ABSOdycerMode::CloseRules()
{
	++RulesRequest;
	bReadingRules = false;
	if (!RulesPanel) return;
	if (auto* View = GetWorld()->GetGameViewport()) View->RemoveViewportWidgetContent(RulesPanel.ToSharedRef());
	RulesPanel.Reset();
	if (auto* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->SetShowMouseCursor(bRulesCursor);
		PC->SetInputMode(FInputModeGameOnly());
	}
}

void ABSOdycerMode::RequestRules(const FString& Json, TFunction<void(bool, const FString&)> Done)
{
	if (!Done) return;
	if (Session.IsEmpty() || ActorId.IsEmpty() || Json.Len() > 32768)
	{
		Done(false, FString());
		return;
	}
	const TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("session"), Session);
	if (!Json.IsEmpty()) Request->SetStringField(TEXT("template"), Json);
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/rules"), Request,
		[Mode = TWeakObjectPtr<ABSOdycerMode>(this), Done = MoveTemp(Done)](const FBSNetAnswer& Reply)
		{
			if (!Mode.IsValid() || Mode->Session.IsEmpty()) return;
			const FString Document = Reply.bOk ? Reply.Text(TEXT("template")) : FString();
			Done(!Document.IsEmpty(), Document);
		});
}
#endif
