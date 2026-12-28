#include "BSRealmAddons.h"
#include "BSGameState.h"
#include "BSNetP2PTrade.h"
#include "BrokenSky.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

bool FBSRealmAddons::FSettings::Valid(int32 Slot) const
{
	if (Slot == Tracker) return First >= 1 && First <= 5 && Second >= 0 && Second <= 12;
	return Slot == Trade && First >= 2 && First <= 20 && Second >= 10 && Second <= 300;
}

bool FBSRealmAddons::Locked(int32 Slot)
{
	return !FPlatformMisc::GetEnvironmentVariable(Slot == Tracker ? TEXT("BS_TRACKER_LAYOUT") : TEXT("BS_P2P_TRADE_ADDON")).IsEmpty();
}

FString FBSRealmAddons::File() const
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config"), FString::Printf(TEXT("realm-%d-addons.json"), Realm));
}

namespace BSRealmProfile
{
	const TCHAR* const Keys[] = { TEXT("compact-tracker"), TEXT("p2p-trade") };
	bool ReadInt(const FJsonObject& Obj, const TCHAR* Key, int32& Value)
	{
		double N = 0;
		if (!Obj.HasTypedField<EJson::Number>(Key) || !Obj.TryGetNumberField(Key, N)
			|| !(N >= 0 && N <= MAX_int32) || N != static_cast<int32>(N)) return false;
		Value = static_cast<int32>(N);
		return true;
	}
	bool ReadSettings(const FJsonObject& Obj, int32 Slot, FBSRealmAddons::FSettings& S)
	{
		return Obj.HasTypedField<EJson::Boolean>(TEXT("enabled")) && Obj.TryGetBoolField(TEXT("enabled"), S.bActive)
			&& ReadInt(Obj, Slot ? TEXT("max_distance_m") : TEXT("max_quests"), S.First)
			&& ReadInt(Obj, Slot ? TEXT("timeout_seconds") : TEXT("gap"), S.Second) && S.Valid(Slot);
	}
	TSharedRef<FJsonObject> WriteSettings(int32 Slot, const FBSRealmAddons::FSettings& S)
	{
		auto Obj = MakeShared<FJsonObject>();
		Obj->SetBoolField(TEXT("enabled"), S.bActive);
		Obj->SetNumberField(Slot ? TEXT("max_distance_m") : TEXT("max_quests"), S.First);
		Obj->SetNumberField(Slot ? TEXT("timeout_seconds") : TEXT("gap"), S.Second);
		return Obj;
	}
}

bool FBSRealmAddons::Load()
{
	using namespace BSRealmProfile;
	// A stranded backup means the previous replacement was interrupted. Never silently reset grants.
	if (!IFileManager::Get().FileExists(*File())) return !IFileManager::Get().FileExists(*(File() + TEXT(".bak")));
	FString Json;
	TSharedPtr<FJsonObject> Obj;
	int32 Schema, SavedRealm;
	if (IFileManager::Get().FileSize(*File()) > 8192 || !FFileHelper::LoadFileToString(Json, *File())
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Obj) || !Obj
		|| !ReadInt(*Obj, TEXT("schema"), Schema) || Schema != 1
		|| !ReadInt(*Obj, TEXT("realm"), SavedRealm) || SavedRealm != Realm
		|| !ReadInt(*Obj, TEXT("revision"), Revision) || Revision < 1
		|| !ReadInt(*Obj, TEXT("admin_mask"), Delegated) || Delegated >= (1 << Slots)) return false;

	for (int32 I = 0; I < Slots; ++I)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		if (!Obj->TryGetObjectField(Keys[I], Row) || !ReadSettings(**Row, I, Current[I])) return false;
		if ((*Row)->HasField(TEXT("previous")))
		{
			const TSharedPtr<FJsonObject>* Last = nullptr;
			FSettings S;
			if (!(*Row)->TryGetObjectField(TEXT("previous"), Last) || !ReadSettings(**Last, I, S)) return false;
			Previous[I] = S;
		}
	}
	return true;
}

bool FBSRealmAddons::Save() const
{
	using namespace BSRealmProfile;
	auto Obj = MakeShared<FJsonObject>();
	Obj->SetNumberField(TEXT("schema"), 1);
	Obj->SetNumberField(TEXT("realm"), Realm);
	Obj->SetNumberField(TEXT("revision"), Revision);
	Obj->SetNumberField(TEXT("admin_mask"), Delegated);
	for (int32 I = 0; I < Slots; ++I)
	{
		auto Row = WriteSettings(I, Current[I]);
		if (Previous[I]) Row->SetObjectField(TEXT("previous"), WriteSettings(I, Previous[I].GetValue()));
		Obj->SetObjectField(Keys[I], Row);
	}
	FString Json;
	const FString Path = File(), Tmp = Path + TEXT(".tmp");
	auto& Files = IFileManager::Get();
	if (!FJsonSerializer::Serialize(Obj, TJsonWriterFactory<>::Create(&Json))
		|| !Files.MakeDirectory(*FPaths::GetPath(Path), true)
		|| !FFileHelper::SaveStringToFile(Json, *Tmp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) return false;
	// IFileManager::Move with Replace deletes the destination first. Preserve the accepted profile
	// until the candidate is in place, including when a file lock or a disk error interrupts the move.
	const FString Backup = Path + TEXT(".bak");
	const bool bHadFile = Files.FileExists(*Path);
	if (bHadFile && !Files.Move(*Backup, *Path, true, false, false, true)) return false;
	if (!Files.Move(*Path, *Tmp, false, false, false, true))
	{
		if (bHadFile && !Files.Move(*Path, *Backup, false, false, false, true))
			UE_LOG(LogBrokenSky, Error, TEXT("RealmAddon restore failed for realm %d, preserve the .bak file"), Realm);
		return false;
	}
	if (bHadFile) Files.Delete(*Backup, false, false, true);
	return true;
}

void FBSRealmAddons::Apply(UWorld* World, int32 Slot) const
{
	const FSettings& S = Current[Slot];
	if (Slot == Tracker)
		World->GetGameState<ABSGameState>()->SetRealmTracker(S.bActive, S.First, S.Second);
	else
		UBSP2PTradeSubsystem::Get(World)->SetRealmTrade(S.bActive, S.First, S.Second);
	UE_LOG(LogBrokenSky, Display, TEXT("RealmAddon realm=%d revision=%d slot=%s active=%d first=%d second=%d"),
		Realm, Revision, BSRealmProfile::Keys[Slot], S.bActive, S.First, S.Second);
}

void FBSRealmAddons::Start(UWorld* World, int32 RealmId)
{
	if (Realm || RealmId <= 0 || !World || World->GetNetMode() != NM_DedicatedServer) return;
	Realm = RealmId;
	FBSRealmAddons Loaded;
	Loaded.Realm = RealmId;
	Loaded.Revision = 1;
	if (!Loaded.Load() || !World->GetGameState<ABSGameState>() || !UBSP2PTradeSubsystem::Get(World))
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("RealmAddon unavailable for realm %d, preserving profile"), Realm);
		return;
	}
	*this = Loaded;
	for (int32 I = 0; I < Slots; ++I)
		if (!Locked(I)) Apply(World, I);
}

bool FBSRealmAddons::Commit(UWorld* World, int32 Grade, int32 Slot, int32 Expected, int32 Change, int32 First, int32 Second)
{
	if (!World || World->GetNetMode() != NM_DedicatedServer || !ValidSlot(Slot) || !Revision || Expected != Revision
		|| Revision == MAX_int32 || (Locked(Slot) && Change != Revoke) || !World->GetGameState<ABSGameState>() || !UBSP2PTradeSubsystem::Get(World)) return false;
	const int32 Bit = 1 << Slot;
	const bool bPolicy = Change == Delegate || Change == Revoke;
	if (Grade != 6 && (Grade != 5 || bPolicy || !(Delegated & Bit))) return false;
	if (Change != TurnOn && (First || Second)) return false;
	FBSRealmAddons Next = *this;
	if (bPolicy)
	{
		Next.Delegated = Change == Delegate ? Delegated | Bit : Delegated & ~Bit;
		if (Next.Delegated == Delegated) return false;
	}
	else
	{
		if (Slot == Trade && !UBSP2PTradeSubsystem::Get(World)->CanChangeRealmTrade()) return false;
		FSettings& S = Next.Current[Slot];
		if (Change == TurnOn) S = {true, First, Second};
		else if (Change == TurnOff) S.bActive = false;
		else if (Change == Restore && Previous[Slot]) S = Previous[Slot].GetValue();
		else return false;
		if (!S.Valid(Slot) || S == Current[Slot]) return false;
		Next.Previous[Slot] = Current[Slot];
	}
	++Next.Revision;
	if (!Next.Save()) return false;
	*this = Next;
	if (!bPolicy) Apply(World, Slot);
	return true;
}

// The dashboard has three remaining integer fields. Both scalar values fit in 10 bits each.
int32 FBSRealmAddons::Describe(int32 Slot) const
{
	const auto& S = Current[Slot];
	return S.First | (S.Second << 10) | (int32(S.bActive) << 20) | (int32(Locked(Slot)) << 21)
		| (int32(Previous[Slot].IsSet()) << 22) | (((Delegated >> Slot) & 1) << 23);
}
