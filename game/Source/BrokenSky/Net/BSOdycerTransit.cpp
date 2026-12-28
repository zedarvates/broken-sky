#include "BSOdycerTransit.h"
#include "BSText.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"

#include "Engine/GameViewportClient.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

struct FBSTransitDialog
{
	int32 Choice = 0;
	bool bCancel = false;
	bool bConfirm = false;
	bool CanPay[4] = {};
	FString Caption[4];
};

static FString TransitStop(int32 Id)
{
	return Id == 1 ? TEXT("Hegga") : Id == 2 ? TEXT("Maera") : TEXT("Alder");
}

bool FBSOdycerTransit::Read(const FJsonObject& Body)
{
	bArrived = false;
	const TSharedPtr<FJsonObject>* Row = nullptr;
	if (!Body.HasField(TEXT("transit"))) return !bWaiting && !Riding();
	if (!Body.TryGetObjectField(TEXT("transit"), Row) || !Row->IsValid()) return false;
	auto Number = [&](const TCHAR* Key, int32& Out, int32 Max)
	{
		double N;
		if (!(*Row)->TryGetNumberField(Key, N) || !FMath::IsFinite(N) || N < 0 || N > Max || int32(N) != N) return false;
		Out = int32(N);
		return true;
	};
	int32 Result;
	const int32 Before = Post, PrevAir = Air, PrevRoad = Road, PrevKnown = Known;
	const FString PreviousBalance = Silver;
	if (!(*Row)->TryGetStringField(TEXT("silver"), Silver) || Silver.IsEmpty() || Silver.Len() > 20 ||
		!Silver.IsNumeric()) return false;
	if (!Number(TEXT("post"), Post, 3) || !Number(TEXT("known"), Known, 7) ||
		!Number(TEXT("result"), Result, 7) || !Number(TEXT("origin"), Origin, 3) ||
		!Number(TEXT("target"), Target, 3) || !Number(TEXT("kind"), Kind, 2) ||
		!Number(TEXT("left"), Left, 65535) || !Number(TEXT("air"), Air, 255) ||
		!Number(TEXT("road"), Road, 255) || !Number(TEXT("flight_ms"), FlightMs, 65535) ||
		!Number(TEXT("ride_ms"), RideMs, 65535) || !FlightMs || !RideMs ||
		Riding() != (Result == 1) || (Riding() && (!Origin || !Target || Origin == Target ||
		Post || Left <= 0 || Left > Duration(Origin, Target)))) return false;
	Mounts.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (!Body.TryGetArrayField(TEXT("peers"), Rows)) return false;
	for (const auto& Value : *Rows)
	{
		const TSharedPtr<FJsonObject>* Peer = nullptr;
		FString Actor;
		int32 Mount;
		if (!Value->TryGetObject(Peer) || !Peer->IsValid() || !(*Peer)->TryGetStringField(TEXT("actor"), Actor)
			|| !(*Peer)->TryGetNumberField(TEXT("mount"), Mount) || Mount < 0 || Mount > 2) return false;
		if (Mount) Mounts.Add(Actor, Mount);
	}
	const bool bRequested = bWaiting || Queued;
	bWaiting = false;
	bArrived = Result == 2;
	if (bArrived) ArrivalPost = Post;
	if (Before != Post || Riding() || PrevAir != Air || PrevRoad != Road || PrevKnown != Known || Silver != PreviousBalance)
	{
		Close();
		Queued = 0;
	}
	if (Result >= 2 && (Result != 6 || bRequested || Post))
	{
		Notice = Result;
		Until = FPlatformTime::Seconds() + 3.;
	}
	return true;
}

bool FBSOdycerTransit::Available(int32 Stop) const
{
	if (!Post || Stop == Post) return false;
	for (int32 I = FMath::Min(Stop, Post); I <= FMath::Max(Stop, Post); ++I)
		if (!(Known & (1 << (I-1)))) return false;
	return true;
}

int32 FBSOdycerTransit::Duration(int32 From, int32 To) const
{
	return (From == 1 || To == 1 ? FlightMs : 0) + (From == 3 || To == 3 ? RideMs : 0);
}

int32 FBSOdycerTransit::Price(int32 From, int32 To) const
{
	return (From == 1 || To == 1 ? Air : 0) + (From == 3 || To == 3 ? Road : 0);
}

bool FBSOdycerTransit::Talk(APlayerController& PC, bool Hegga, bool Maera, bool Alder)
{
	auto* View = PC.GetWorld()->GetGameViewport();
	if (!View || !Post || Dialog || Riding() || bWaiting || Queued ||
		!(Post == 1 ? Hegga : Post == 2 ? Maera : Alder)) return false;
	const auto State = MakeShared<FBSTransitDialog>();
	Dialog = State;
	Controller = &PC;
	bCursor = PC.bShowMouseCursor;
	const auto Gold = FLinearColor(1.f,.74f,.35f);
	const auto Mist = FLinearColor(.74f,.88f,.95f);
	const FString Coin = BSLOCX("silver", "transit");
	const FString Header = TransitStop(Post) + TEXT("    /    ") + BSLOCX("Travel routes", "transit");
	const FString Balance = BSLOCX("Balance", "transit") + TEXT("    ") + Silver + TEXT(" ") + Coin;
	const auto Routes = SNew(SVerticalBox);
	for (int32 I = 1; I <= 3; ++I)
	{
		if (I == Post) continue;
		const bool KnownRoute = Available(I);
		const bool Affordable = FCString::Strtoui64(*Silver,nullptr,10) >= uint64(Price(Post,I));
		State->CanPay[I] = KnownRoute && Affordable;
		const FString AirName = BSLOCX("Griffon", "transit");
		const FString HorseName = BSLOCX("Horse", "transit");
		const bool Both = FMath::Abs(I-Post) == 2;
		const FString Vehicle = Both ? (Post == 1 ? AirName + TEXT(" + ") + HorseName : HorseName + TEXT(" + ") + AirName)
			: I == 1 || Post == 1 ? AirName : HorseName;
		const FString Route = (Both ? TEXT("Maera  >  ") + TransitStop(I) : TransitStop(I)) + TEXT("     ") + Vehicle;
		const FString Cost = FString::Printf(TEXT("%d %s"), Price(Post,I), *Coin);
		const FString Detail = KnownRoute ? FString::Printf(TEXT("%d s     %s"), Duration(Post,I)/1000, *Cost)
			: BSLOCX("Visit each stop first", "transit");
		State->Caption[I] = Affordable ? BSLOCX("Pay and depart", "transit") + TEXT("    ") + Cost
			: BSLOCX("Not enough silver", "transit");
		Routes->AddSlot().AutoHeight().Padding(0,4)
		[
			SNew(SButton).IsFocusable(false).IsEnabled(KnownRoute).ContentPadding(FMargin(14,11))
			.ButtonColorAndOpacity_Lambda([State,I]()
			{
				return State->Choice == I ? FLinearColor(.11f,.40f,.42f) : FLinearColor(.06f,.13f,.19f);
			})
			.OnClicked_Lambda([State,I]() { if (!State->bConfirm) State->Choice = I; return FReply::Handled(); })
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot().AutoHeight()
				[ SNew(STextBlock).Text(FText::FromString(Route)).Font(FCoreStyle::GetDefaultFontStyle("Bold",14))
					.AutoWrapText(true).ColorAndOpacity(FLinearColor::White) ]
				+SVerticalBox::Slot().AutoHeight().Padding(0,4,0,0)
				[ SNew(STextBlock).Text(FText::FromString(Detail)).ColorAndOpacity(KnownRoute ? Gold : Mist).AutoWrapText(true) ]
			]
		];
	}
	State->Caption[0] = BSLOCX("Choose a destination", "transit");
	Window = SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
	[
		SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
		[
			SNew(SBox).WidthOverride(520.f)
			[
				SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(FLinearColor(.014f,.033f,.052f,.99f)).Padding(22.f)
				[
					SNew(SVerticalBox)
					+SVerticalBox::Slot().AutoHeight()
					[ SNew(STextBlock).Text(FText::FromString(Header)).Font(FCoreStyle::GetDefaultFontStyle("Bold",18)).ColorAndOpacity(Gold) ]
					+SVerticalBox::Slot().AutoHeight().Padding(0,6,0,12)
					[ SNew(STextBlock).Text(FText::FromString(Balance)).ColorAndOpacity(Mist) ]
					+SVerticalBox::Slot().AutoHeight()[ Routes ]
					+SVerticalBox::Slot().AutoHeight().Padding(0,10)
					[ SNew(STextBlock).Text(FText::FromString(BSLOCX("Payment is collected on arrival.", "transit")))
						.AutoWrapText(true).ColorAndOpacity(Mist) ]
					+SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot().AutoWidth()
						[ SNew(SButton).IsFocusable(false).ContentPadding(FMargin(10,9))
							.Text(FText::FromString(BSLOCX("Cancel", "transit")))
							.OnClicked_Lambda([State]() { State->bCancel = true; return FReply::Handled(); }) ]
						+SHorizontalBox::Slot().FillWidth(1).Padding(10,0,0,0)
						[ SNew(SButton).IsFocusable(false).ContentPadding(FMargin(8,9)).HAlign(HAlign_Center)
							.IsEnabled_Lambda([State]() { return State->CanPay[State->Choice] && !State->bConfirm; })
							.OnClicked_Lambda([State]() { State->bConfirm = true; return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([State]() { return FText::FromString(State->Caption[State->Choice]); })
								.AutoWrapText(true) ] ]
					]
				]
			]
		]
	];
	View->AddViewportWidgetContent(Window.ToSharedRef(),148);
	PC.SetShowMouseCursor(true);
	PC.SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
	return true;
}

void FBSOdycerTransit::Close()
{
	if (auto* PC = Controller.Get())
	{
		auto* View = PC->GetWorld() ? PC->GetWorld()->GetGameViewport() : nullptr;
		if (View && Window) View->RemoveViewportWidgetContent(Window.ToSharedRef());
		PC->SetShowMouseCursor(bCursor);
		PC->SetInputMode(FInputModeGameOnly());
	}
	Controller.Reset();
	Window.Reset();
	Dialog.Reset();
}

bool FBSOdycerTransit::Input(APlayerController& PC, bool bFree)
{
	if (Riding() || Queued || bWaiting) return true;
	if (!Dialog) return false;
	if (!bFree || !Post || Controller.Get() != &PC || Dialog->bCancel || PC.WasInputKeyJustPressed(EKeys::Escape))
	{
		Close();
		return true;
	}
	const int32 Step = PC.WasInputKeyJustPressed(EKeys::Down) ? 1 : PC.WasInputKeyJustPressed(EKeys::Up) ? -1 : 0;
	if (Step && !Dialog->bConfirm)
	{
		int32 Next = Dialog->Choice;
		for (int32 N = 0; N < 3; ++N)
		{
			Next = Next == 0 ? (Step > 0 ? 1 : 3) : (Next + Step + 2) % 3 + 1;
			if (Available(Next)) { Dialog->Choice = Next; break; }
		}
	}
	if ((Dialog->bConfirm || PC.WasInputKeyJustPressed(EKeys::Enter)) &&
		Dialog->CanPay[Dialog->Choice] && Available(Dialog->Choice))
	{
		Queued = Dialog->Choice;
		Close();
	}
	return true;
}

void FBSOdycerTransit::Write(FJsonObject& Request)
{
	if (!Queued) return;
	Request.SetNumberField(TEXT("boarding"), Post);
	Request.SetNumberField(TEXT("destination"), Queued);
	Queued = 0;
	bWaiting = true;
}

void FBSOdycerTransit::Draw(AHUD& HUD, float Width, float Height, float Scale) const
{
	const bool bNotice = Until > FPlatformTime::Seconds();
	if (Dialog || (!Post && !Riding() && !bNotice)) return;

	const FLinearColor Gold(1.f,.72f,.28f), Light(.77f,.94f,1.f);
	const float W = FMath::Min(Width - 24.f, 442 * Scale), X = (Width-W)/2.f;
	const float Y = FMath::Min(Height*.2f,88*Scale);
	HUD.DrawRect(FLinearColor(.008f,.025f,.045f,.96f), X,Y,W,53*Scale);
	HUD.DrawRect(Gold,X,Y,W,2*Scale);
	auto Line = [&](FString S, float Top, FLinearColor Color)
	{
		float TW = 0, TH = 0;
		HUD.GetTextSize(S,TW,TH,GEngine->GetMediumFont(),1.f);
		HUD.DrawText(S,Color,X+14*Scale,Y+Top*Scale,GEngine->GetMediumFont(),
			FMath::Min(1.05f*Scale,(W-28*Scale)/FMath::Max(1.f,TW)));
	};
	if (Riding())
	{
		const FString Transport = Kind == 1 ? BSLOCX("Griffon", "transit") : BSLOCX("Horse", "transit");
		Line(FString::Printf(TEXT("%s    %s  >  %s     %d s"),*Transport,*TransitStop(Origin),*TransitStop(Target),(Left+999)/1000),13,Light);
		HUD.DrawRect(Gold,X,Y+49*Scale,W*(1.f-float(Left)/Duration(Origin,Target)),4*Scale);
		return;
	}
	FString Message = TEXT("[F]    ") + TransitStop(Post) + TEXT("    /    ") + BSLOCX("Travel routes", "transit");
	if (bNotice)
	{
		if (Notice == 2) Message = BSLOCX("Arrived", "transit") + TEXT("    ") + TransitStop(ArrivalPost);
		else if (Notice == 5) Message = BSLOCX("Not enough silver", "transit");
		else Message = BSLOCX("Travel unavailable", "transit");
	}
	Line(Message,15,Gold);
}

void FBSOdycerTransit::FSeat::Clear()
{
	Griffon.Clear();
	if (Horse.IsValid()) Horse->Destroy();
	Horse.Reset();
	Current = 0;
}

bool FBSOdycerTransit::Place(FSeat& Seat, const FString& Id, ASkeletalMeshActor& Model, const FVector& Goal, double RouteX, float Dt) const
{
	const int32 Mode = Id.IsEmpty() ? Kind : Mounts.FindRef(Id);
	const bool bChange = Seat.Current != Mode;
	if (bChange)
	{
		Seat.Clear();
		auto* Rider = Model.GetSkeletalMeshComponent();
		auto* Clip = LoadObject<UAnimSequence>(nullptr, Mode == 1
			? TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_RideIdle.A_Hero_RideIdle")
			: TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_RideTrot.A_Hero_RideTrot"));
		if (!Clip) return false;
		if (Mode == 2)
		{
			auto* Mesh = LoadObject<USkeletalMesh>(nullptr,TEXT("/Game/BrokenSky/Mounts/RidingHorse/SK_RidingHorse.SK_RidingHorse"));
			auto* Trot = LoadObject<UAnimSequence>(nullptr,TEXT("/Game/BrokenSky/Mounts/RidingHorse/Animations/A_RidingHorse_Trot.A_RidingHorse_Trot"));
			if (!Mesh || !Trot) return false;
			auto* Horse = Model.GetWorld()->SpawnActor<ASkeletalMeshActor>(Goal, Model.GetActorRotation());
			if (!Horse) return false;
			Seat.Horse = Horse;
			Horse->SetActorEnableCollision(false);
			auto* Body = Horse->GetSkeletalMeshComponent();
			Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Body->SetSkeletalMesh(Mesh);
			Body->PlayAnimation(Trot,true);
		}
		Rider->PlayAnimation(Clip,true);
		Seat.Current = Mode;
	}
	if (Mode == 1)
	{
		// On the outbound connection the road leg is still included in Left.
		const double FlightLeft = Left - (Target == 3 ? RideMs : 0);
		const double Time = Id.IsEmpty() ? 14.*FMath::Clamp(1.-FlightLeft/FlightMs,0.,1.) : -1.;
		return Seat.Griffon.Fly(Model,Goal,RouteX,Time,Dt);
	}
	ASkeletalMeshActor* Carrier = Seat.Horse.Get();
	if (!Carrier) return false;
	const FVector Old = Carrier->GetActorLocation();
	const FVector Delta = Goal - Old;
	const FVector Next = Delta.SizeSquared() > 250000. ? Goal : FMath::VInterpTo(Old, Goal, Dt, 14.f);
	FRotator Yaw = Carrier->GetActorRotation();
	if (Delta.SizeSquared2D() > 1.) Yaw = FMath::RInterpTo(Yaw, FRotator(0,Delta.Rotation().Yaw-90,0),Dt,12.f);
	Carrier->SetActorLocationAndRotation(Next,Yaw);
	if (Mode == 2)
	{
		const auto SeatPose = Carrier->GetSkeletalMeshComponent()->GetSocketTransform(TEXT("RiderSocket"));
		Model.SetActorLocationAndRotation(SeatPose.GetLocation(),SeatPose.GetRotation());
	}
	return true;
}
