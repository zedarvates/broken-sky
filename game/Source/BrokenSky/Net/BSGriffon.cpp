#include "BSGriffon.h"

#include "Animation/SkeletalMeshActor.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Base64.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonSerializer.h"

namespace BSGriffon
{
constexpr int32 Rate = 24;
constexpr int32 Last = 14 * Rate;
constexpr int32 WindJoints = 34;
constexpr int32 Socket = 1;

struct FPoint
{
	FVector3f P, N;
	int32 A, B;
	float W;
};

struct FBatch
{
	FLinearColor Tint;
	TArray<FPoint> Points;
	TArray<int32> Indices;
};

// The offline generator supplies BGRA8 levels down to 64px. At smaller
// sizes the padding between adjacent feather charts would disappear.
static UTexture2D* AtlasTexture(const TArray<uint8>& Packed, int32 Width, bool bColour)
{
	int32 Total = 0;
	for (int32 Size=Width; Size>=64; Size/=2) Total += Size*Size*4;
	TArray<uint8> Pixels;
	Pixels.SetNumUninitialized(Total);
	if (Packed.IsEmpty() || !FCompression::UncompressMemory(NAME_Zlib,Pixels.GetData(),Total,
		Packed.GetData(),Packed.Num())) return nullptr;
	auto* Texture = UTexture2D::CreateTransient(Width,Width,PF_B8G8R8A8);
	if (!Texture) return nullptr;
	Texture->SRGB = bColour;
	Texture->NeverStream = true;
	Texture->Filter = TF_Trilinear;
	Texture->AddressX = Texture->AddressY = TA_Clamp;
	auto& Mips = Texture->GetPlatformData()->Mips;
	int32 Offset = 0;
	for (int32 Size=Width; Size>=64; Size/=2)
	{
		if (Offset) Mips.Add(new FTexture2DMipMap(Size,Size,1));
		auto& Bulk = Mips.Last().BulkData;
		const int32 Count = Size*Size*4;
		Bulk.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Bulk.Realloc(Count),Pixels.GetData()+Offset,Count);
		Bulk.Unlock();
		Offset += Count;
	}
	Texture->UpdateResource();
	return Texture;
}

struct FClip
{
	int32 Joints = 0;
	TArray<FBatch> Parts;
	TArray<FTransform3f> Frames;
	FVector3f Saddle;
	TArray<uint8> Colour, ORM;
	TArray<FVector2D> UV;
	TArray<int32> Joined;
	mutable TWeakObjectPtr<UMaterialInstanceDynamic> Shared;

	// Each procedural mesh holds the material alive while the mount is visible.
	UMaterialInstanceDynamic* Paint() const
	{
		if (Shared.IsValid()) return Shared.Get();
		if (UV.IsEmpty() || Colour.IsEmpty() || ORM.IsEmpty()) return nullptr;
		auto* Base = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/BrokenSky/Characters/Hero/M_Hero.M_Hero"));
		if (!Base) return nullptr;
		for (FName Slot : { FName(TEXT("Colour")), FName(TEXT("OcclusionRoughnessMetallic")), FName(TEXT("Normal")) })
		{
			UTexture* Default = nullptr;
			if (!Base->GetTextureParameterValue(FHashedMaterialParameterInfo(Slot),Default)) return nullptr;
		}
		auto* Albedo = AtlasTexture(Colour,1024,true);
		auto* Masks = AtlasTexture(ORM,512,false);
		auto* Flat = UTexture2D::CreateTransient(1,1,PF_B8G8R8A8);
		auto* Skin = UMaterialInstanceDynamic::Create(Base,GetTransientPackage());
		if (!Albedo || !Masks || !Flat || !Skin) return nullptr;
		// Avoid inheriting the hero's face normals. Relief comes from the actual vanes.
		Flat->SRGB = false;
		Flat->NeverStream = true;
		auto& Bulk = Flat->GetPlatformData()->Mips[0].BulkData;
		const FColor Neutral(128,128,255,128);
		FMemory::Memcpy(Bulk.Lock(LOCK_READ_WRITE),&Neutral,sizeof(Neutral));
		Bulk.Unlock();
		Flat->UpdateResource();
		Skin->SetTextureParameterValue(TEXT("Colour"),Albedo);
		Skin->SetTextureParameterValue(TEXT("OcclusionRoughnessMetallic"),Masks);
		Skin->SetTextureParameterValue(TEXT("Normal"),Flat);
		Skin->SetVectorParameterValue(TEXT("Tint"),FLinearColor::White);
		Skin->SetScalarParameterValue(TEXT("RoughnessScale"),1.f);
		Skin->SetScalarParameterValue(TEXT("MetallicScale"),1.f);
		Shared = Skin;
		return Skin;
	}

	bool Load()
	{
		FString Text;
		const FString Path = FPaths::ProjectContentDir() / TEXT("BrokenSky/Data/Griffon/flight.json");
		if (!FFileHelper::LoadFileToString(Text,*Path)) return false;
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Root) || !Root ||
			Root->GetIntegerField(TEXT("schema")) != 1 || Root->GetIntegerField(TEXT("fps")) != Rate ||
			Root->GetIntegerField(TEXT("seconds")) != 14) return false;
		const auto& Bones = Root->GetArrayField(TEXT("bones"));
		const auto& Seat = Root->GetArrayField(TEXT("seat"));
		Joints = Bones.Num();
		// Earlier private bakes have no flexible feather joints.
		if ((Joints!=19 && Joints!=WindJoints) || Bones[Socket]->AsString()!=TEXT("RiderSocket") || Seat.Num()!=3) return false;
		// glTF metres (+Y up, -Z forward) to hero centimetres (+Z up, +Y forward).
		Saddle = FVector3f(Seat[0]->AsNumber(),-Seat[2]->AsNumber(),Seat[1]->AsNumber()) * 100.f;
		TArray<uint8> Bytes;
		if (!FBase64::Decode(Root->GetStringField(TEXT("frames")),Bytes) ||
			Bytes.Num() != (Last+1)*Joints*7*4) return false;
		Frames.Reserve((Last+1)*Joints);
		for (int32 I=0; I<Bytes.Num(); I+=28)
		{
			float Row[7];
			FMemory::Memcpy(Row,Bytes.GetData()+I,sizeof(Row));
			const FQuat4f Q(Row[0],-Row[2],Row[1],Row[3]);
			const FVector3f T(Row[4],-Row[6],Row[5]);
			if (Q.ContainsNaN() || !Q.IsNormalized() || T.ContainsNaN() || T.SizeSquared()>100.f) return false;
			Frames.Emplace(Q,T*100.f);
		}
		FString Encoded;
		bool bAtlas = Root->TryGetStringField(TEXT("colour"),Encoded) && FBase64::Decode(Encoded,Colour)
			&& Root->TryGetStringField(TEXT("orm"),Encoded) && FBase64::Decode(Encoded,ORM);
		for (const auto& Item : Root->GetArrayField(TEXT("sections")))
		{
			const auto& Section = Item->AsObject();
			if (!Section || Parts.Num() >= 24) return false;
			auto& Part = Parts.AddDefaulted_GetRef();
			Part.Tint = FLinearColor::FromSRGBColor(FColor::FromHex(Section->GetStringField(TEXT("rgb"))));
			if (!FBase64::Decode(Section->GetStringField(TEXT("vertices")),Bytes) || !Bytes.Num() || Bytes.Num()%18) return false;
			Part.Points.Reserve(Bytes.Num()/18);
			for (int32 I=0; I<Bytes.Num(); I+=18)
			{
				int16 V[9];
				FMemory::Memcpy(V,Bytes.GetData()+I,sizeof(V));
				if (uint32(V[6])>=uint32(Joints) || uint32(V[7])>=uint32(Joints) || V[8]<0) return false;
				Part.Points.Add(FPoint{FVector3f(V[0],-V[2],V[1])*.1f,FVector3f(V[3],-V[5],V[4])/32767.f,
					V[6], V[7], V[8]/32767.f});
			}
			const int32 Start = UV.Num();
			bAtlas = bAtlas && Section->TryGetStringField(TEXT("uv"),Encoded)
				&& FBase64::Decode(Encoded,Bytes) && Bytes.Num()==Part.Points.Num()*4;
			if (bAtlas)
			{
				for (int32 I=0; I<Bytes.Num(); I+=4)
				{
					uint16 Pair[2];
					FMemory::Memcpy(Pair,Bytes.GetData()+I,sizeof(Pair));
					UV.Emplace(Pair[0]/65535.,Pair[1]/65535.);
				}
			}
			if (!FBase64::Decode(Section->GetStringField(TEXT("triangles")),Bytes) || !Bytes.Num() || Bytes.Num()%6) return false;
			Part.Indices.Reserve(Bytes.Num()/2);
			for (int32 I=0; I<Bytes.Num(); I+=6)
			{
				uint16 Tri[3];
				FMemory::Memcpy(Tri,Bytes.GetData()+I,sizeof(Tri));
				for (int32 J : {0,2,1})
				{
					if (!Part.Points.IsValidIndex(Tri[J])) return false;
					Part.Indices.Add(Tri[J]);
					if (bAtlas) Joined.Add(Start+Tri[J]);
				}
			}
		}
		if (!bAtlas)
		{
			UV.Reset();
			Joined.Reset();
		}
		return Parts.Num() > 0;
	}

	bool Draw(UProceduralMeshComponent& Mesh, int32 Frame, bool bCreate) const
	{
		UMaterialInterface* Material = nullptr;
		// Merge the original tint groups into one section when using the atlas.
		const bool bPainted = bCreate ? (Material=Paint()) != nullptr :
			!UV.IsEmpty() && Mesh.GetNumSections()==1;
		if (bCreate && !bPainted)
		{
			UE_LOG(LogTemp, Warning, TEXT("Griffon: atlas unavailable, using solid colours"));
			Material = LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
			if (!Material) return false;
		}
		TArray<FVector> P,N;
		if (bPainted)
		{
			P.Reserve(UV.Num());
			N.Reserve(UV.Num());
		}
		const FTransform3f* Pose = Frames.GetData()+Frame*Joints;
		for (int32 I=0; I<Parts.Num(); ++I)
		{
			const auto& Part = Parts[I];
			if (!bPainted)
			{
				P.Reset(Part.Points.Num());
				N.Reset(Part.Points.Num());
			}
			for (const auto& V : Part.Points)
			{
				const auto& A = Pose[V.A];
				const auto& B = Pose[V.B];
				P.Emplace(FMath::Lerp(A.TransformPosition(V.P),B.TransformPosition(V.P),V.W));
				N.Emplace(FMath::Lerp(A.TransformVector(V.N),B.TransformVector(V.N),V.W).GetSafeNormal());
			}
			if (bPainted) continue;
			if (bCreate)
			{
				auto* Dye = UMaterialInstanceDynamic::Create(Material,&Mesh);
				if (!Dye) return false;
				Dye->SetVectorParameterValue(TEXT("Color"),Part.Tint);
				Mesh.SetMaterial(I,Dye);
				Mesh.CreateMeshSection(I,P,Part.Indices,N,{},{},{},false);
			}
			else Mesh.UpdateMeshSection(I,P,N,{},{},{});
		}
		if (bPainted)
		{
			if (bCreate)
			{
				Mesh.SetMaterial(0,Material);
				Mesh.CreateMeshSection(0,P,Joined,N,UV,{},{},false);
			}
			else Mesh.UpdateMeshSection(0,P,N,{},{},{});
		}
		return true;
	}
};

// Other players only share public positions. Invert the West Field smoothstep
// to recover the phase without transmitting their destination or wallet.
double PeerSeconds(double RouteX, bool bReverse)
{
	const double S = FMath::Clamp(RouteX/15100.,0.,1.);
	const double T = .5 - FMath::Sin(FMath::Asin(1.-2.*S)/3.);
	return (bReverse ? 1.-T : T)*14.;
}
}

void FBSGriffon::Clear()
{
	if (Body.IsValid()) Body->DestroyComponent();
	if (ASkeletalMeshActor* Rider = Passenger.Get())
		Rider->SetActorRotation(FRotator(0.,Rider->GetActorRotation().Yaw,0.));
	*this = FBSGriffon{};
}

bool FBSGriffon::Fly(ASkeletalMeshActor& Rider, const FVector& Goal, double RouteX, double LocalTime, float Dt)
{
	using namespace BSGriffon;
	static const FClip Clip = [] { FClip Data; return Data.Load() ? MoveTemp(Data) : FClip{}; }();
	if (Clip.Parts.IsEmpty()) return false;
	auto* Mesh = Body.Get();
	const bool bStart = !Mesh;
	if (bStart)
	{
		Mesh = NewObject<UProceduralMeshComponent>(&Rider);
		Body = Mesh;
		Passenger = &Rider;
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetAbsolute(true,true,true);
		Mesh->SetWorldLocationAndRotation(Goal,FRotator(0.,Rider.GetActorRotation().Yaw,0.));
		Mesh->RegisterComponent();
		bReverse = RouteX > 7550.;
		PreviousX = RouteX;
	}
	bool bFlip = false;
	if (FMath::Abs(RouteX-PreviousX) > 1.)
	{
		bFlip = bReverse != (RouteX<PreviousX);
		bReverse = RouteX<PreviousX;
		PreviousX = RouteX;
	}
	const double Target = LocalTime>=0. ? LocalTime : PeerSeconds(RouteX,bReverse);
	// Advance between acknowledgements, with a bounded lead if packets stop.
	Seconds = bStart || bFlip || FMath::Abs(Seconds-Target)>.45 ? Target :
		FMath::Clamp(Seconds+Dt,Target,Target+.12);
	const int32 Key = FMath::Clamp(FMath::RoundToInt(Seconds*Rate),0,Last);
	if (Key != Frame || bStart)
	{
		if (!Clip.Draw(*Mesh,Key,bStart)) { Clear(); return false; }
		Frame = Key;
	}
	const FVector Old = Mesh->GetComponentLocation();
	const FVector Delta = Goal-Old;
	FRotator Yaw = Mesh->GetComponentRotation();
	if (Delta.SizeSquared2D()>1.) Yaw = FMath::RInterpTo(Yaw,FRotator(0.,Delta.Rotation().Yaw-90.,0.),Dt,12.f);
	const FVector Next = Delta.SizeSquared()>250000. ? Goal : FMath::VInterpTo(Old,Goal,Dt,14.f);
	Mesh->SetWorldLocationAndRotation(Next,Yaw);
	const auto& Joint = Clip.Frames[Key*Clip.Joints+Socket];
	const FVector Seat(Joint.TransformPosition(Clip.Saddle));
	Rider.SetActorLocationAndRotation(Mesh->GetComponentTransform().TransformPosition(Seat),
		Yaw.Quaternion()*FQuat(Joint.GetRotation()));
	return true;
}
