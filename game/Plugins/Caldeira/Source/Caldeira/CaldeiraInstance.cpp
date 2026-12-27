#include "StoneSubsystem.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Materials/MaterialInterface.h"
#include "Serialization/JsonSerializer.h"

// A transient chamber per confirmed Zig run. No locally simulated hits or loot.
struct FCaldeiraView : TSharedFromThis<FCaldeiraView>
{
    TWeakObjectPtr<APlayerController> Player;
    TWeakObjectPtr<AActor> Previous;
    TWeakObjectPtr<ACameraActor> Camera;
    TArray<TWeakObjectPtr<AActor>> Actors;
    TMap<FString,TWeakObjectPtr<ASkeletalMeshActor>> Models;
    TMap<FString,int32> Cells;
    TMap<FString,FIntPoint> Positions;
    FIntPoint ProbeInput=FIntPoint::ZeroValue;
    int Waypoint=-1;
    double Pitch=0;
    TMap<FString,int> Heights;
    static FIntPoint Center(int C) { return FIntPoint(C%48*100,C/48*100); }
    TSet<FString> Moving;
    TWeakObjectPtr<ASkeletalMeshActor> Guardian;
    TWeakObjectPtr<UPointLightComponent> Fill;
    TWeakObjectPtr<UPointLightComponent> Beacons[4];
    FString Url, Key, Phase, Me, Edges, Pending, Error, Run=TEXT("0");
    double Next=0, Yaw=0, Elapsed=0;
    int32 Count=0, Goal=-1, Remaining=0, Shards=0, HP[4]={}, Turn=0;
    bool Busy=false, Leader=false, Earned=false;
    static constexpr int32 Targets[5]={484,1463,379,359,167};
    static constexpr int32 Steps[4]={1,-1,48,-48};
    static FVector Point(int C) { return FVector(100000-(C/48)*225,100000+(C%48)*225,40000); }
    int Mask(int C) const { return Edges.IsValidIndex(C) ? FParse::HexDigit(Edges[C]) : 0; }

    void Clear()
    {
        if (Player.IsValid() && Camera.IsValid() && Player->GetViewTarget()==Camera.Get())
            Player->SetViewTarget(Previous.Get());
        for (auto& A:Actors) if (A.IsValid()) A->Destroy();
        Actors.Reset(); Camera.Reset(); Models.Reset(); Moving.Reset(); Cells.Reset(); Positions.Reset(); Waypoint=-1;
        Goal=-1; Turn=0; Yaw=0;
    }
    ~FCaldeiraView()
    {
        AHUD::OnHUDPostRender.RemoveAll(this);
        if (Player.IsValid())
            if (auto* Mode=Player->GetWorld()->GetAuthGameMode()) Mode->Tags.Remove(TEXT("CaldeiraView"));
        Clear();
    }
    template<class T> T* Spawn(FVector P)
    {
        FActorSpawnParameters S;
        S.ObjectFlags|=RF_Transient;
        S.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* A=Player->GetWorld()->SpawnActor<T>(P,FRotator::ZeroRotator,S);
        Actors.Add(A);
        A->SetActorEnableCollision(false);
        return A;
    }
    UPointLightComponent* Light(FVector P,FLinearColor Color,float Power,float Radius)
    {
        auto* L=NewObject<UPointLightComponent>(Camera.Get());
        L->SetMobility(EComponentMobility::Movable);
        L->SetCastShadows(false);
        L->SetWorldLocation(P);
        L->SetLightColor(Color);
        L->SetIntensity(Power);
        L->SetAttenuationRadius(Radius);
        L->RegisterComponent();
        return L;
    }
    ASkeletalMeshActor* Character(FVector P,bool Boss,bool Alternate)
    {
        auto* A=Spawn<ASkeletalMeshActor>(P);
        auto* M=A->GetSkeletalMeshComponent();
        M->SetSkeletalMesh(LoadObject<USkeletalMesh>(nullptr,Boss?
            TEXT("/Game/BrokenSky/Mounts/Demon/SK_Demon.SK_Demon"):
            Alternate?TEXT("/Game/BrokenSky/Characters/HumanF/SK_HumanF.SK_HumanF"):
            TEXT("/Game/BrokenSky/Characters/HumanM/SK_HumanM.SK_HumanM")));
        M->PlayAnimation(LoadObject<UAnimSequence>(nullptr,Boss?
            TEXT("/Game/BrokenSky/Mounts/Demon/Animations/A_Demon_Idle.A_Demon_Idle"):
            TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Idle.A_Hero_Idle")),true);
        A->SetActorRotation(FRotator(0,Boss?90:-90,0));
        if (Boss) A->SetActorScale3D(FVector(1.5f));
        return A;
    }
    void Build()
    {
        Previous=Player->GetViewTarget();
        Camera=Spawn<ACameraActor>(Point(2135));
        auto* Lens=Camera->GetCameraComponent();
        Lens->SetFieldOfView(84);
        Lens->bConstrainAspectRatio=false;
        auto& PP=Lens->PostProcessSettings;
        PP.bOverride_VignetteIntensity=true; PP.VignetteIntensity=.43f;
        PP.bOverride_MotionBlurAmount=true; PP.MotionBlurAmount=0;
        auto Batch=[&](const TCHAR* Path,const TCHAR* Surface=nullptr)
        {
            auto* C=NewObject<UInstancedStaticMeshComponent>(Camera.Get());
            C->SetMobility(EComponentMobility::Movable);
            C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            C->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,Path));
            if (Surface) C->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,Surface));
            C->RegisterComponent();
            return C;
        };
        const TCHAR* Cube=TEXT("/Engine/BasicShapes/Cube.Cube");
        auto* Floor=Batch(Cube,TEXT("/Game/BrokenSky/Environment/Highcrown/Materials/MI_Highcrown_PavingWorn.MI_Highcrown_PavingWorn"));
        auto* Trim=Batch(Cube,TEXT("/Game/BrokenSky/Environment/Highcrown/Materials/MI_Highcrown_Gold.MI_Highcrown_Gold"));
        auto* Fire=Batch(Cube,TEXT("/Game/BrokenSky/Environment/Highcrown/Materials/MI_Highcrown_Glow.MI_Highcrown_Glow"));
        auto* Rock=Batch(TEXT("/Game/BrokenSky/Environment/Flora/Rocks/SM_Rock_Boulder_03.SM_Rock_Boulder_03"));
        auto* Rune=Batch(TEXT("/Game/BrokenSky/Environment/Flora/Runestones/SM_Rune_Stone_05.SM_Rune_Stone_05"));
        auto Put=[](UInstancedStaticMeshComponent* C,FVector P,FVector Size,double Angle=0)
        {
            if (!C->GetStaticMesh()) return;
            const auto B=C->GetStaticMesh()->GetBoundingBox();
            const auto Scale=Size/B.GetSize();
            const FRotator R(0,Angle,0);
            C->AddInstance(FTransform(R,P-R.RotateVector(B.GetCenter()*Scale),Scale),true);
        };
        FRandomStream Rand(808);
        const FLinearColor Amber(1,.21f,.035f), Ice(.07f,.48f,1);
        for (int I=0;I<2304;++I)
        {
            if (!Mask(I)) continue;
            const FVector P=Point(I);
            Put(Floor,P-FVector(0,0,17),FVector(224,224,34),90*Rand.RandRange(0,3));
            for(int D=0;D<4;++D)
            {
                if (Mask(I)&(1<<D)) continue;
                FVector N=(Point(I+Steps[D])-P)/225.;
                const double A=N.Rotation().Yaw;
                Put(Floor,P+N*163+FVector(0,0,380),FVector(100,230,800),A);
                Put(Rock,P+N*200+FVector(0,0,285),FVector(228,340,Rand.RandRange(700,970)),A);
                Put(Trim,P+N*98+FVector(0,0,9),FVector(13,225,18),A);
                if ((I+D)%5==0)
                {
                    const auto Q=P+N*79;
                    Put(Rune,Q+FVector(0,0,137),FVector(78,100,280),A);
                    Put(Fire,Q-N*43+FVector(0,0,151),FVector(12,13,91),A);
                    Light(Q-N*68+FVector(0,0,177),I%3?Amber:Ice,5200,660);
                }
            }
        }
        Put(Floor,Point(1176)+FVector(0,0,810),FVector(13500,13500,70));
        for (int I=0;I<5;++I)
        {
            auto P=Point(Targets[I]);
            for(int J=0;J<24;++J)
            {
                const FRotator R(0,J*15,0);
                Put(Fire,P+R.Vector()*134+FVector(0,0,3),FVector(7,29,5),J*15);
                Put(Trim,P+R.Vector()*152+FVector(0,0,2),FVector(12,40,4),J*15);
            }
            if (I<4) Beacons[I]=Light(P+FVector(0,0,245),Amber,9500,840);
            if (I==3) continue;
            for (int Sign:{-1,1})
            {
                auto Q=P+FVector(54,Sign*148,0);
                Put(Rune,Q+FVector(0,0,199),FVector(126,114,421),90);
                Put(Fire,Q+FVector(-50,0,223),FVector(14,15,170));
            }
            Put(Trim,P+FVector(54,0,403),FVector(110,440,44));
        }
        Guardian=Character(Point(359)+FVector(35,0,0),true,false);
        Fill=Light(Point(2135),Ice,6400,950);
        Player->SetViewTarget(Camera.Get());
        UE_LOG(LogTemp,Display,TEXT("Caldeira 3D run=%s viewer=%s"),*Run,*Me);
    }
    int NextStep(int From,int To) const
    {
        if (From==To || !Mask(To)) return -1;
        int Parent[2304]={}, Q[2304]={From}, N=1;
        Parent[From]=-1;
        for(int J=0;J<N;++J)
            for(int D=0;D<4;++D)
            {
                if (!(Mask(Q[J])&(1<<D))) continue;
                int K=Q[J]+Steps[D];
                if (!Mask(K) || Parent[K]) continue;
                Parent[K]=Q[J];
                if (K==To) { while(Parent[K]!=From) K=Parent[K]; return K; }
                Q[N++]=K;
            }
        return -1;
    }
    void Apply(const TSharedPtr<FJsonObject>& R)
    {
        if (!Player.IsValid()) return;
        if (R->TryGetStringField(TEXT("error"),Error))
        {
            Goal=Waypoint=-1;
            if(Error==TEXT("Group up first") || Error==TEXT("Gather at Dawnglade")) { Clear(); Phase.Reset(); Run=TEXT("0"); }
            if(Error==TEXT("Invalid move")) Error.Reset();
            return;
        }
        Error.Reset();
        const auto Id=R->GetStringField(TEXT("board"));
        if (Id!=Run) Clear();
        Run=Id; Me=R->GetStringField(TEXT("name"));
        Count=R->GetArrayField(TEXT("team")).Num();
        Leader=R->GetBoolField(TEXT("leader"));
        Phase=R->GetStringField(TEXT("state"));
        R->TryGetNumberField(TEXT("shards"),Shards);
        R->TryGetBoolField(TEXT("earned"),Earned);
        if (Phase==TEXT("waiting")) return;
        if (!Camera.IsValid())
        {
            if (!R->TryGetStringField(TEXT("edges"),Edges) || Edges.Len()!=2304) return;
            Build();
        }
        Remaining=R->GetIntegerField(TEXT("remaining"));
        Elapsed=R->GetNumberField(TEXT("elapsed"));
        const auto& Health=R->GetArrayField(TEXT("hp"));
        if (Health.Num()!=4) return;
        for(int I=0;I<4;++I)
        {
            HP[I]=int(Health[I]->AsNumber());
            if (Beacons[I].IsValid()) Beacons[I]->SetLightColor(HP[I]?FLinearColor(1,.16f,.03f):FLinearColor(.04f,1,.65f));
        }
        if (Guardian.IsValid()) Guardian->SetActorHiddenInGame(!HP[3]);
        for (const auto& Member:R->GetArrayField(TEXT("team")))
        {
            const FString Name=Member->AsString();
            const auto& XY=R->GetObjectField(TEXT("pos"))->GetArrayField(Name);
            if (XY.Num()!=2) continue;
            const int C=int(XY[0]->AsNumber())+48*int(XY[1]->AsNumber());
            if (!Mask(C)) continue;
            const auto& UV=R->GetObjectField(TEXT("coords"))->GetArrayField(Name);
            if(UV.Num()!=2) continue;
            Positions.Add(Name,FIntPoint(int(UV[0]->AsNumber()),int(UV[1]->AsNumber())));
            Heights.Add(Name,R->GetObjectField(TEXT("heights"))->GetIntegerField(Name));
            Cells.Add(Name,C);
            if (!Models.Contains(Name)) Models.Add(Name,Character(Point(C),false,Name!=TEXT("P1")));
        }
    }
    void Send(FString Op,FIntPoint Input)
    {
        auto Request=FHttpModule::Get().CreateRequest();
        Request->SetURL(Url+TEXT("api"));
        Request->SetVerb(TEXT("POST"));
        Request->SetHeader(TEXT("Origin"),Url.LeftChop(1));
        Request->SetHeader(TEXT("X-Caldeira-View"),TEXT("3d"));
        Request->SetHeader(TEXT("Content-Type"),TEXT("application/json"));
        const bool Motion=Input!=FIntPoint::ZeroValue;
        const FString Extra=!Motion?FString():FString::Printf(TEXT(",\"to\":[%d,%d]"),Input.X,Input.Y);
        Request->SetContentAsString(FString::Printf(TEXT("{\"op\":\"%s\",\"board\":\"%s\",\"key\":\"%s\"%s}"),*Op,*Run,*Key,*Extra));
        Request->SetTimeout(8);
        Busy=true;
        Request->OnProcessRequestComplete().BindLambda([Weak=TWeakPtr<FCaldeiraView>(AsShared()),Motion](FHttpRequestPtr,FHttpResponsePtr Response,bool Ok)
        {
            auto V=Weak.Pin();
            if (!V) return;
            V->Busy=false;
            TSharedPtr<FJsonObject> R;
            if (Ok && Response && Response->GetResponseCode()==200 &&
                FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()),R) && R)
                V->Apply(R);
            else { V->Error=TEXT("Connection lost"); V->Goal=-1; }
            V->Next=FPlatformTime::Seconds()+(Motion?.096:V->Phase==TEXT("run")?.09:.45f);
        });
        if(!Request->ProcessRequest()) { Busy=false; Next=FPlatformTime::Seconds()+1; }
    }
    void Tick(const FString& Command)
    {
        auto* PC=Player.Get();
        if (!PC) return;
        if(Command==TEXT("start") || Command==TEXT("leave")) Pending=Command;
        if(Command.StartsWith(TEXT("walk "))) Goal=FCString::Atoi(*Command.Mid(5));
        if(Leader && PC->WasInputKeyJustPressed(EKeys::Enter)) Pending=Phase==TEXT("waiting")?TEXT("start"):TEXT("leave");
        FIntPoint Input=FIntPoint::ZeroValue;
#if !UE_BUILD_SHIPPING
        if(Command==TEXT("jump")) Pending=Command;
        if(Command==TEXT("diagonal")) ProbeInput=FIntPoint(29,-38);
        if(Command==TEXT("reverse")) ProbeInput=FIntPoint(-29,38);
#endif
        if(Camera.IsValid() && Cells.Contains(Me))
        {
            const float Dt=PC->GetWorld()->GetDeltaSeconds();
            for(auto& Pair:Models)
            {
                auto* A=Pair.Value.Get();
                if (!A) continue;
                const int Cell=Cells[Pair.Key];
                FVector P=Point(Cell);
                P.Z+=Heights[Pair.Key];
                const auto Offset=Positions[Pair.Key]-Center(Cell);
                P+=FVector(-Offset.Y*2.25,Offset.X*2.25,0);
                if (Cells.Num()>1) P.Y+=Pair.Key==TEXT("P1")?-31:31;
                const auto Delta=P-A->GetActorLocation();
                bool Walk=Delta.SizeSquared2D()>4;
                if (!Walk) A->SetActorLocation(FMath::VInterpTo(A->GetActorLocation(),P,Dt,13));
                if (Walk)
                {
                    A->SetActorLocation(FMath::VInterpTo(A->GetActorLocation(),P,Dt,13));
                    A->SetActorRotation(FRotator(0,Delta.Rotation().Yaw-90,0));
                }
                if (Moving.Contains(Pair.Key)!=Walk)
                {
                    if(Walk) Moving.Add(Pair.Key); else Moving.Remove(Pair.Key);
                    A->GetSkeletalMeshComponent()->PlayAnimation(LoadObject<UAnimSequence>(nullptr,Walk?
                        TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Run.A_Hero_Run"):
                        TEXT("/Game/BrokenSky/Characters/Hero/Animations/A_Hero_Idle.A_Hero_Idle")),true);
                }
            }
            float MX=0,MY=0;
            PC->GetInputMouseDelta(MX,MY);
            Pitch=FMath::Clamp(Pitch+MY*.18,-24.,22.);
            Yaw=FRotator::NormalizeAxis(Yaw+MX*.21+Dt*115*(int(PC->IsInputKeyDown(EKeys::E))-int(PC->IsInputKeyDown(EKeys::Q))));
            const int C=Cells[Me];
            const FVector P=Models[Me]->GetActorLocation();
            const auto F=FRotator(0,Yaw,0).Vector();
            double Dist=445;
            for(double T=40;T<=445;T+=20)
            {
                auto D=P-Point(C)-F*T;
                if(!Mask(C+FMath::RoundToInt(D.Y/225)-48*FMath::RoundToInt(D.X/225))) { Dist=FMath::Max(45.,T-75); break; }
            }
            const auto Eye=P-F*Dist+FVector(0,0,193+Dist*.3f);
            Camera->SetActorLocationAndRotation(Eye,(P+F*185+FVector(0,0,107)-Eye).Rotation()+FRotator(Pitch,0,0));
            Fill->SetWorldLocation(P-F*116+FVector(0,0,260));
            if (Phase==TEXT("run"))
            {
                const auto Here=Positions[Me];
                const int Forward=int(PC->IsInputKeyDown(EKeys::W))-int(PC->IsInputKeyDown(EKeys::S));
                const int Right=int(PC->IsInputKeyDown(EKeys::D))-int(PC->IsInputKeyDown(EKeys::A));
                const FVector Direction=FRotator(0,Yaw,0).RotateVector(FVector(Forward,Right,0)).GetSafeNormal();
                const FKey Routes[]={EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five};
                for(int I=0;I<5;++I) if(PC->WasInputKeyJustPressed(Routes[I])) Goal=Targets[I];
                if(PC->WasInputKeyJustPressed(EKeys::SpaceBar)) Pending=TEXT("jump");
                if(PC->WasInputKeyJustPressed(EKeys::X) || Forward || Right) Goal=Waypoint=-1;
                if(Goal>=0)
                {
                    if(Waypoint>=0 && Here==Center(Waypoint)) Waypoint=-1;
                    if(Waypoint<0) Waypoint=Here==Center(C)?NextStep(C,Goal):C;
                    if(Waypoint<0) Goal=-1;
                    else
                    {
                        const auto Delta=Center(Waypoint)-Here;
                        const double Factor=FMath::Min(1.,50./FMath::Max(1.,FVector2D(Delta.X,Delta.Y).Size()));
                        Input=FIntPoint(int(Delta.X*Factor),int(Delta.Y*Factor));
                    }
                }
                else Input=FIntPoint(int(Direction.Y*50),int(-Direction.X*50));
                if(ProbeInput!=FIntPoint::ZeroValue) Input=ProbeInput;
            }
        }
        if(Busy || FPlatformTime::Seconds()<Next) return;
        if(!Pending.IsEmpty()) { FString Op=Pending; Pending.Reset(); Send(Op,FIntPoint::ZeroValue); }
        else { ProbeInput=FIntPoint::ZeroValue; Send(Input!=FIntPoint::ZeroValue?TEXT("motion"):TEXT("poll"),Input); }
    }
    void Draw(AHUD* H,UCanvas* C)
    {
        if (!C || !Player.IsValid() || H!=Player->GetHUD()) return;
        const float W=C->SizeX, B=C->SizeY;
        const FLinearColor Ink(.008f,.015f,.029f,.89f), Gold(1,.64f,.19f), Mint(.29f,1,.85f);
        auto Label=[&](FString T,float X,float Y,float S,FLinearColor Color)
        { H->DrawText(T,Color,X,Y,GEngine->GetMediumFont(),S,false); };
        H->DrawRect(Ink,24,24,316,78); H->DrawRect(Gold,24,24,4,78);
        Label(TEXT("C A L D E I R A     /     ")+Me,43,35,1.3f,Gold);
        Label(FString::Printf(TEXT("Party   %d       Shards   %d       %s"),Count,Shards,Run==TEXT("0")?TEXT("F8   Back"):Leader?TEXT("Enter   Leave"):TEXT("Private")),43,69,1,FLinearColor::White);
        const bool Active=Phase==TEXT("run");
        if (Active)
        {
            H->DrawRect(Ink,W-352,24,328,78);
            Label(FString::Printf(TEXT("Seals   %d / 3       Guardian   %d HP"),int(!HP[0])+int(!HP[1])+int(!HP[2]),HP[3]),W-334,36,1.12f,Mint);
            Label(FString::Printf(TEXT("%02d:%02d     %s"),Remaining/60,Remaining%60,HP[3]?TEXT("Retreat 9 m to strike again"):TEXT("Find the exit")),W-334,68,1,Gold);
            H->DrawRect(Ink,W/2-385,B-66,770,42);
            Label(TEXT("WASD   Move     Mouse   Turn     1 – 3   Seals     4   Guardian     5   Exit     Space   Jump   X   Stop"),W/2-364,B-54,1.06f,FLinearColor::White);
        }
        if(!Active || !Error.IsEmpty())
        {
            const bool Done=Phase==TEXT("done");
            H->DrawRect(Ink,W/2-246,B*.805f,492,112);
            H->DrawRect(Mint,W/2-246,B*.805f,492,3);
            Label(!Error.IsEmpty()?Error:Done?FString::Printf(TEXT("VICTORY    %.3f s     %s"),Elapsed,Earned?TEXT("+1 shard"):TEXT("")):
                Phase==TEXT("timeout")?TEXT("Time expired"):TEXT("The three seals"),W/2-218,B*.805+19,1.55f,Mint);
            Label(Leader?(Run==TEXT("0")?TEXT("Enter    Begin the expedition"):TEXT("Enter    Return the party to Dawnglade")):
                TEXT("Waiting for the party leader"),W/2-218,B*.805+68,1.14f,FLinearColor::White);
        }
    }
};

void UCaldeiraStoneSubsystem::EnterInstance(APlayerController* PC,const FString& Url)
{
    OwnerPC=PC;
    Instance=MakeShared<FCaldeiraView>();
    Instance->Player=PC;
    Instance->Url=Url;
    Instance->Key=PanelKey;
    GetWorld()->GetAuthGameMode()->Tags.AddUnique(TEXT("CaldeiraView"));
    AHUD::OnHUDPostRender.AddSP(Instance.ToSharedRef(),&FCaldeiraView::Draw);
}
void UCaldeiraStoneSubsystem::UpdateInstance(const FString& Command)
{
    if(Instance) Instance->Tick(Command);
}




bool UCaldeiraStoneSubsystem::InDungeon() const
{
    return Instance && Instance->Run!=TEXT("0");
}
