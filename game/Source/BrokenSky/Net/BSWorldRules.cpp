#include "BSWorldRules.h"
#include "BSDuelRules.h"
#include "BSHeroPawn.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"
#include "BSNetTools.h"
#include "BSPlayerState.h"
#include "BSCombatSubsystem.h"
#include "BSCombatComponent.h"
#include "BSNetRealm.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Misc/App.h"
#include "BSGameState.h"
#include "BrokenSky.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace BSRuleFiles
{
	static bool Probe()
	{
#if !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD
		return FApp::IsUnattended() && FBSNetTools::TestsAllowed() && FParse::Param(FCommandLine::Get(), TEXT("BSRulesProbe"));
#else
		return false;
#endif
	}

	static TSharedPtr<FJsonObject> Open(const FString& Path)
	{
		FString Raw;
		TSharedPtr<FJsonObject> Root;
		double Version = 0;
		const int64 Bytes = IFileManager::Get().FileSize(*Path);
		if (Bytes < 1 || Bytes > 262144 || !FFileHelper::LoadFileToString(Raw, *Path)
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Root) || !Root
			|| !Root->TryGetNumberField(TEXT("version"), Version) || Version != 1) return nullptr;
		return Root;
	}

	static bool Integer(const FJsonObject& Obj, const FString& Key, int32& Out)
	{
		double N = 0;
		if (!Obj.TryGetNumberField(Key, N) || !FMath::IsFinite(N) || N < 0 || N > 1000000 || N != int32(N)) return false;
		Out = int32(N);
		return true;
	}
}

const FBSWorldRules& FBSWorldRules::Get()
{
	static const FBSWorldRules Rules = []()
	{
		FBSWorldRules Result;
		if (Result.Load()) return Result;
		UE_LOG(LogBrokenSky, Error, TEXT("Failed to load realm_rules.json"));
		return FBSWorldRules();
	}();
	return Rules;
}

bool FBSWorldRules::Load()
{
	const auto Root = BSRuleFiles::Open(FPaths::ProjectContentDir() / TEXT("BrokenSky/Data/realm_rules.json"));
	const TArray<TSharedPtr<FJsonValue>>* Sections = nullptr;
	const TSharedPtr<FJsonObject>* Values = nullptr;
	if (!Root || !Root->TryGetArrayField(TEXT("groups"), Sections) || !Root->TryGetObjectField(TEXT("values"), Values)) return false;
	const TSharedPtr<FJsonObject>* Modifiers = nullptr;
	if (!Root->TryGetObjectField(TEXT("modifiers"), Modifiers)) return false;
	FString Signature;
	auto ReadBound = [&](const TCHAR* Key, int32& Out, int32 Min, int32 Max)
	{
		double N = 0;
		if (!(*Modifiers)->TryGetNumberField(Key, N) || !FMath::IsFinite(N) || N < Min || N > Max || int32(N) != N) return false;
		Out = int32(N);
		Signature += FString::Printf(TEXT("%s=%d;"), Key, Out);
		return true;
	};
	if (!ReadBound(TEXT("utc_start"), StartUTC, 0, 23) || !ReadBound(TEXT("utc_end"), EndUTC, 0, 24) || StartUTC == EndUTC
		|| !ReadBound(TEXT("scheduled_cap"), ScheduledCap, 1, 25) || !ReadBound(TEXT("event_xp_percent"), EventXP, 0, 1000)
		|| !ReadBound(TEXT("event_loot_percent"), EventLoot, 0, 1000) || !ReadBound(TEXT("zone_x_cm"), ZoneX, -10000000, 10000000)
		|| !ReadBound(TEXT("zone_y_cm"), ZoneY, -10000000, 10000000) || !ReadBound(TEXT("radius_m"), Radius, 1, 10000)
		|| !ReadBound(TEXT("zone_cap"), ZoneCap, 1, 25) || !ReadBound(TEXT("zone_xp_percent"), ZoneXP, 0, 1000)) return false;
	const TArray<TSharedPtr<FJsonValue>>* Vendors = nullptr;
	if (Root->TryGetArrayField(TEXT("vendor_rates"), Vendors))
	{
		for (const auto& Value : *Vendors)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			FString Name;
			FVendorRates Rates;
			if (!Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("id"), Name) || Name.IsEmpty()
				|| !BSRuleFiles::Integer(**Row, TEXT("regional"), Rates.Regional) || Rates.Regional > 100
				|| !BSRuleFiles::Integer(**Row, TEXT("faction"), Rates.Faction) || Rates.Faction > 100
				|| !BSRuleFiles::Integer(**Row, TEXT("shop"), Rates.Shop) || Rates.Shop > 100 || VendorRates.Contains(FName(*Name))) return false;
			VendorRates.Add(FName(*Name), Rates);
			Signature += FString::Printf(TEXT("%s/%d/%d/%d;"), *Name, Rates.Regional, Rates.Faction, Rates.Shop);
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* Relations = nullptr;
	if (Root->TryGetArrayField(TEXT("guild_relations"), Relations))
	{
		for (const auto& Value : *Relations)
		{
			const TSharedPtr<FJsonObject>* Pair = nullptr;
			FPact Pact;
			if (!Value->TryGetObject(Pair) || !(*Pair)->TryGetStringField(TEXT("first"), Pact.First)
				|| !(*Pair)->TryGetStringField(TEXT("second"), Pact.Second) || !(*Pair)->TryGetBoolField(TEXT("war"), Pact.bWar)
				|| Pact.First.IsEmpty() || Pact.Second.IsEmpty() || Pact.First.Equals(Pact.Second, ESearchCase::IgnoreCase)) return false;
			Signature += FString::Printf(TEXT("%s/%s/%d;"), *Pact.First, *Pact.Second, Pact.bWar);
			Pacts.Add(Pact);
		}
	}
	for (const auto& Entry : *Sections)
	{
		const TSharedPtr<FJsonObject>* Section = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (!Entry->TryGetObject(Section) || !(*Section)->TryGetArrayField(TEXT("rules"), Rows)) return false;
		const int32 Group = Groups.Add((*Section)->GetStringField(TEXT("label")));
		for (const auto& Item : *Rows)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			if (!Item->TryGetObject(Row)) return false;
			FBSRuleSpec S;
			S.Group = Group;
			int32 V = 0;
			if (!(*Row)->TryGetStringField(TEXT("id"), S.Key) || S.Key.IsEmpty() || Indices.Contains(S.Key)
				|| !(*Row)->TryGetStringField(TEXT("label"), S.Label) || !(*Row)->TryGetStringField(TEXT("unit"), S.Unit)
				|| !(*Row)->TryGetBoolField(TEXT("active"), S.bActive)
				|| !(*Row)->TryGetBoolField(TEXT("uo_active"), S.bOdycer)
				|| !BSRuleFiles::Integer(**Row, TEXT("min"), S.Min) || !BSRuleFiles::Integer(**Row, TEXT("max"), S.Max)
				|| !BSRuleFiles::Integer(**Row, TEXT("step"), S.Step) || !S.Step
				|| !BSRuleFiles::Integer(**Values, S.Key, V) || V < S.Min || V > S.Max) return false;
			if ((*Row)->HasField(TEXT("legacy_default")) && !BSRuleFiles::Integer(**Row, TEXT("legacy_default"), S.LegacyDefault)) return false;
			if ((*Row)->HasField(TEXT("since")) && (!BSRuleFiles::Integer(**Row, TEXT("since"), S.Since) || S.Since != 3)) return false;
			Signature += FString::Printf(TEXT("%s/%d/%d/%d/%d;"), *S.Key, S.Min, S.Max, S.bActive, V);
			Indices.Add(S.Key, Specs.Add(S));
			Defaults.Add(V);
		}
	}
	Schema = FCrc::StrCrc32(*Signature) & 0x7fffffff;
	if (Specs.IsEmpty() || Specs.Num() > 240 || !Schema || !Indices.Contains(TEXT("cycle"))
		|| !Indices.Contains(TEXT("day_seconds")) || !Indices.Contains(TEXT("weather"))) return false;
	const TArray<TSharedPtr<FJsonValue>>* Presets = nullptr;
	if (!Root->TryGetArrayField(TEXT("profiles"), Presets)) return false;
	for (const auto& Entry : *Presets)
	{
		const TSharedPtr<FJsonObject>* Profile = nullptr;
		if (!Entry->TryGetObject(Profile) || !(*Profile)->TryGetObjectField(TEXT("values"), Values)) return false;
		auto& P = Profiles.AddDefaulted_GetRef();
		P.Label = (*Profile)->GetStringField(TEXT("label"));
		for (const auto& Pair : Indices)
		{
			if (!(*Values)->HasField(Pair.Key)) continue;
			const int32* Index = &Pair.Value;
			int32 V = 0;
			if (!Index || !BSRuleFiles::Integer(**Values, Pair.Key, V) || V < Specs[*Index].Min || V > Specs[*Index].Max) return false;
			if (Specs[*Index].bActive) P.Changes.Add(*Index, V);
		}
	}
	return true;
}

bool FBSWorldRules::Valid(const TArray<int32>& Values) const
{
	if (!Schema || Values.Num() != Specs.Num()) return false;
	for (int32 I = 0; I < Values.Num(); ++I)
	{
		const auto& S = Specs[I];
		if (Values[I] < S.Min || Values[I] > S.Max || (!S.bActive && Values[I] != Defaults[I])) return false;
	}
	return true;
}

FString FBSWorldRules::ExchangePath()
{
	return FPaths::ProjectSavedDir() / TEXT("Config/realm_rules.exchange.json");
}

bool FBSWorldRules::Read(const FString& Path, TArray<int32>& Out) const
{
	const auto Root = BSRuleFiles::Open(Path);
	const TSharedPtr<FJsonObject>* Values = nullptr;
	if (!Root || !Root->TryGetObjectField(TEXT("values"), Values) || (*Values)->Values.Num() != Specs.Num()) return false;
	TArray<int32> Candidate;
	int32 Edition = 1;
	if (Root->HasField(TEXT("edition")) && (!BSRuleFiles::Integer(*Root, TEXT("edition"), Edition) || (Edition != 2 && Edition != 3))) return false;
	for (const auto& S : Specs)
	{
		int32 V = 0;
		if (!BSRuleFiles::Integer(**Values, S.Key, V)) return false;
		if (Edition < S.Since && S.LegacyDefault != INDEX_NONE && V == S.LegacyDefault) V = Defaults[Candidate.Num()];
		Candidate.Add(V);
	}
	if (!Valid(Candidate)) return false;
	Out = MoveTemp(Candidate);
	return true;
}

bool FBSWorldRules::Write(const FString& Path, const TArray<int32>& Values) const
{
	if (!Valid(Values)) return false;
	const auto Root = MakeShared<FJsonObject>();
	const auto Map = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("version"), 1);
	Root->SetNumberField(TEXT("edition"), 3);
	for (int32 I = 0; I < Specs.Num(); ++I) Map->SetNumberField(Specs[I].Key, Values[I]);
	Root->SetObjectField(TEXT("values"), Map);
	FString Raw;
	const FString Temp = Path + TEXT(".tmp");
	auto& Files = IFileManager::Get();
	Files.MakeDirectory(*FPaths::GetPath(Path), true);
	return FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Raw))
		&& FFileHelper::SaveStringToFile(Raw, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		&& Files.Move(*Path, *Temp, true, false);
}

FString FBSWorldRules::Pack(const TArray<int32>& Values) const
{
	FString Out = FString::FromInt(Schema);
	for (int32 V : Values) Out += FString::Printf(TEXT(",%d"), V);
	return Out;
}

bool FBSWorldRules::Unpack(const FString& Text, TArray<int32>& Out) const
{
	TArray<FString> Parts;
	Text.ParseIntoArray(Parts, TEXT(","), false);
	if (Parts.Num() != Specs.Num() + 1 || Parts[0] != FString::FromInt(Schema)) return false;
	TArray<int32> Candidate;
	for (int32 I = 1; I < Parts.Num(); ++I)
	{
		if (Parts[I].Len() > 7 || Parts[I].IsEmpty()) return false;
		for (TCHAR C : Parts[I]) if (C < '0' || C > '9') return false;
		Candidate.Add(FCString::Atoi(*Parts[I]));
	}
	if (!Valid(Candidate)) return false;
	Out = MoveTemp(Candidate);
	return true;
}


bool ABSGameState::PurseAllows(const UObject* Context, int32 Before, int64 After)
{
	const int32 Limit = Rule(Context, TEXT("wallet_cap"), 0);
	return After >= 0 && After <= MAX_int32 && (!Limit || After <= Limit || After <= Before);
}

int32 ABSGameState::Rule(const UObject* Context, const TCHAR* Key, int32 Fallback)
{
	const UWorld* World = Context ? Context->GetWorld() : nullptr;
	const auto* GS = World ? World->GetGameState<ABSGameState>() : nullptr;
	if (!GS || GS->WorldRules.IsEmpty()) return Fallback;
	if (FCString::Strcmp(Key, TEXT("xp_lock")) == 0 && UBSDuelRules::LocksXP(Cast<UBSCombatComponent>(Context))) return 1;
	const int32* Index = FBSWorldRules::Get().Indices.Find(Key);
	return Index && GS->WorldRules.IsValidIndex(*Index) ? GS->WorldRules[*Index] : Fallback;
}

FString ABSGameState::RulesFile() const
{
	const FString Id = RealmName.IsEmpty() ? TEXT("Solo") : RealmName;
	return FPaths::ProjectSavedDir() / TEXT("Config") / FString::Printf(TEXT("rules-%08x.json"), FCrc::StrCrc32(*Id));
}

int32 ABSGameState::RuleRevision() const
{
	return FCrc::StrCrc32(*FBSWorldRules::Get().Pack(WorldRules)) & 0x7fffffff;
}

void ABSGameState::LoadWorldRules()
{
	const auto& Catalog = FBSWorldRules::Get();
	if (!Catalog.Schema) return;
	UpdateSchedule();
	WorldRules = Catalog.Defaults;
	if (!BSRuleFiles::Probe() && (!FApp::IsUnattended() || GetNetMode() == NM_DedicatedServer))
	{
		if (IFileManager::Get().FileExists(*RulesFile()) && !Catalog.Read(RulesFile(), WorldRules))
			UE_LOG(LogBrokenSky, Warning, TEXT("Realm rules invalid. Using template defaults."));
	}
	OnRep_WorldRules();
}

bool ABSGameState::CommitRules(int32 Revision, const FString& Payload)
{
	if (!HasAuthority() || WorldRules.IsEmpty() || Revision != RuleRevision()) return false;
	const auto& Catalog = FBSWorldRules::Get();
	TArray<int32> Next;
	if (!Catalog.Unpack(Payload, Next)) return false;
	if (!BSRuleFiles::Probe() && (!FApp::IsUnattended() || GetNetMode() == NM_DedicatedServer) && !Catalog.Write(RulesFile(), Next)) return false;
	for (int32 I = 0; I < Next.Num(); ++I)
	{
		if (WorldRules[I] != Next[I])
			UE_LOG(LogBrokenSky, Display, TEXT("RuleChange revision=%d key=%s old=%d new=%d"), Revision, *Catalog.Specs[I].Key, WorldRules[I], Next[I]);
	}
	const bool bUpdateSky = Rule(this, TEXT("cycle"), 0) != Next[Catalog.Indices.FindChecked(TEXT("cycle"))]
		|| Rule(this, TEXT("day_seconds"), 2400) != Next[Catalog.Indices.FindChecked(TEXT("day_seconds"))]
		|| Rule(this, TEXT("weather"), 0) != Next[Catalog.Indices.FindChecked(TEXT("weather"))];
	WorldRules = MoveTemp(Next);
	if (bUpdateSky && !Rule(this, TEXT("cycle"), 0)) SetWorldCycle(false, GetWorldTimeOfDay(), 0.f);
	OnRep_WorldRules();
	ForceNetUpdate();
	return true;
}

void ABSGameState::OnRep_WorldRules()
{
	const auto& Catalog = FBSWorldRules::Get();
	if (!Catalog.Valid(WorldRules)) return;
	if (BSRuleFiles::Probe())
		UE_LOG(LogBrokenSky, Display, TEXT("BSRulesProbe authority=%d revision=%d travel=%d"), HasAuthority(), RuleRevision(), Rule(this, TEXT("travel"), -1));
	bAllowDoubleJump = Rule(this, TEXT("double_jump"), 1) != 0;
	bAllowDash = Rule(this, TEXT("dash"), 1) != 0;
	bAllowSprint = Rule(this, TEXT("sprint"), 1) != 0;
	if (auto* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->GetData().KillAbovePerLevel = Rule(this, TEXT("higher_bonus"), 10) / 100.f;
		auto& Curve = Combat->GetData().XpToNext;
		for (int32 I = 0; I < Curve.Num(); ++I)
			Curve[I] = Rule(this, *FString::Printf(TEXT("xp_%d"), I + 1), Curve[I]);
	}
	if (HasAuthority() && Rule(this, TEXT("cycle"), 0))
	{
		SetWorldCycle(true, IsWorldCycleEnabled() ? GetWorldTimeOfDay() : 14.f, Rule(this, TEXT("day_seconds"), 2400));
		SetWorldWeather(static_cast<EBSWeatherKind>(Rule(this, TEXT("weather"), 0)));
	}
}

ABSGameState::FLootHistory* ABSGameState::LootHistoryFor(const UBSCombatComponent* Hero, int64& Id)
{
	if (!HasAuthority() || !Hero) return nullptr;
	const auto* Body = Cast<APawn>(Hero->GetOwner());
	const auto* PC = Body ? Cast<APlayerController>(Body->GetController()) : nullptr;
	auto* Realm = UBSNetRealm::Get(this);
	Id = PC && Realm ? Realm->LoadedHeroId(PC) : 0;
	if (Id <= 0) Id = -int64(Hero->GetUniqueID()) - 1;
	auto& Entry = LootHistory.FindOrAdd(Id);
	if (!Entry.Day && Id > 0)
	{
		const FString File = RulesFile() + FString::Printf(TEXT(".loot-%lld"), Id);
		if (IFileManager::Get().FileExists(*File))
		{
			FString Record;
			TArray<FString> Fields;
			if (!FFileHelper::LoadFileToString(Record, *File) || Record.ParseIntoArrayWS(Fields) != 3) return nullptr;
			FLootHistory Saved;
			if (!LexTryParseString(Saved.Day, *Fields[0]) || !LexTryParseString(Saved.Rolls, *Fields[1])
				|| !LexTryParseString(Saved.LastBoss, *Fields[2]) || Saved.Day <= 0 || Saved.Rolls < 0 || Saved.LastBoss < 0) return nullptr;
			Entry = Saved;
		}
	}
	const int64 Day = FDateTime::UtcNow().ToUnixTimestamp() / 86400;
	if (Day > Entry.Day) { Entry.Day = Day; Entry.Rolls = 0; }
	return &Entry;
}

bool ABSGameState::SaveLootHistory(int64 Id, const FLootHistory& Entry) const
{
	if (Id <= 0) return true;
	const FString File = RulesFile() + FString::Printf(TEXT(".loot-%lld"), Id);
	const FString Temp = File + TEXT(".tmp");
	auto& Files = IFileManager::Get();
	Files.MakeDirectory(*FPaths::GetPath(File), true);
	const FString Record = FString::Printf(TEXT("%lld %d %lld"), Entry.Day, Entry.Rolls, Entry.LastBoss);
	return FFileHelper::SaveStringToFile(Record, *Temp) && Files.Move(*File, *Temp, true, false);
}

void ABSGameState::ApplyGearWear(UBSCombatComponent* Unit)
{
	const int32 Loss = Rule(Unit, TEXT("durability"), 0);
	if (!Unit || !Loss) return;
	auto* GS = Unit->GetWorld()->GetGameState<ABSGameState>();
	auto* Body = Cast<APawn>(Unit->GetOwner());
	if (!GS || !GS->HasAuthority() || !Body || !Body->IsPlayerControlled()) return;
	auto* Bag = UBSItemSubsystem::GetInventoryOf(Body);
	if (!Bag) return;
	TArray<FBSWornPiece> Gear;
	Bag->GetWornPieces(Gear);
	int32 Count = 0;
	for (const auto& Piece : Gear) Count += !Piece.ItemId.IsNone();
	if (!Count) return;
	auto* Realm = UBSNetRealm::Get(Unit);
	const auto* PC = Cast<APlayerController>(Body->GetController());
	const int64 Hero = PC && Realm ? Realm->LoadedHeroId(PC) : 0;
	int32& Damage = GS->Wear.FindOrAdd(Hero > 0 ? Hero : -int64(Body->GetUniqueID()) - 1);
	Damage = FMath::Min(1000, Damage + Loss);
	if (Damage < 1000) return;
	const int32 Bill = (Count * Rule(Unit, TEXT("repair"), 100) + 99) / 100;
	if (Bag->AddMoney(-Bill))
	{
		Damage = 0;
		UE_LOG(LogBrokenSky, Display, TEXT("Gear maintenance: %d pieces repaired for %d silver"), Count, Bill);
	}
}

namespace BSRuleFiles
{
	static FString Guild(const APawn* Body)
	{
		const auto* Hero = Cast<IBSHeroPawn>(Body);
		return Hero ? Hero->GetIdentity().Guild : FString();
	}
	static bool Related(const FString& A, const FString& B, bool bWar)
	{
		for (const auto& Pact : FBSWorldRules::Get().Pacts)
		{
			if (Pact.bWar != bWar) continue;
			if ((Pact.First.Equals(A, ESearchCase::IgnoreCase) && Pact.Second.Equals(B, ESearchCase::IgnoreCase))
				|| (Pact.First.Equals(B, ESearchCase::IgnoreCase) && Pact.Second.Equals(A, ESearchCase::IgnoreCase))) return true;
		}
		return false;
	}
}

bool ABSGameState::GuildCombatAllowed(const APawn* A, const APawn* B)
{
	const FString Left = BSRuleFiles::Guild(A), Right = BSRuleFiles::Guild(B);
	if (Left.IsEmpty() || Right.IsEmpty() || Left == Right) return true;
	if (Rule(A, TEXT("alliances"), 0) && BSRuleFiles::Related(Left, Right, false)) return false;
	return !Rule(A, TEXT("war"), 0) || BSRuleFiles::Related(Left, Right, true);
}

void ABSGameState::UpdateTerritory()
{
	if (!Rule(this, TEXT("capture"), 0) || (Rule(this, TEXT("siege"), 0) && !bRuleWindow))
	{
		Claimant.Reset();
		ClaimSeconds = 0;
		return;
	}
	FString Present;
	for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		auto* PC = It->Get();
		const APawn* Body = PC ? PC->GetPawn() : nullptr;
		const auto* Unit = Body ? UBSCombatSubsystem::GetCombatOf(Body) : nullptr;
		if (!Unit || Unit->IsDead()) continue;
		const FVector Point = Body->GetActorLocation();
		if (FMath::Square(Point.X + 33750.) + FMath::Square(Point.Y - 15000.) > 3500. * 3500.) continue;
		const FString Guild = BSRuleFiles::Guild(Body);
		if (Guild.IsEmpty()) continue;
		if (Present.IsEmpty()) Present = Guild;
		else if (Present != Guild) { Present.Reset(); break; }
	}
	if (Present.IsEmpty() || Present == TerritoryOwner || (Rule(this, TEXT("alliances"), 0) && BSRuleFiles::Related(Present, TerritoryOwner, false))
		|| (!TerritoryOwner.IsEmpty() && Rule(this, TEXT("war"), 0) && !BSRuleFiles::Related(Present, TerritoryOwner, true)))
	{
		Claimant.Reset();
		ClaimSeconds = 0;
		return;
	}
	if (Claimant != Present) { Claimant = Present; ClaimSeconds = 0; return; }
	ClaimSeconds += 5;
	if (ClaimSeconds < 60) return;
	TerritoryOwner = Present;
	ForceNetUpdate();
	if (auto* Realm = UBSNetRealm::Get(this)) Realm->Announce(TEXT("Grounded Rock: ") + Present);
}

int32 ABSGameState::CollectGuildTax(const APawn* Body, int32 Silver)
{
	if (!Body || !HasAuthority() || Silver <= 0) return Silver;
	const FString Guild = BSRuleFiles::Guild(Body);
	if (Guild.IsEmpty()) return Silver;
	const int32 Tax = int32(int64(Silver) * Rule(this, TEXT("guild_tax"), 0) / 100);
	const bool bOwner = Guild == TerritoryOwner && Rule(this, TEXT("capture"), 0);
	const int32 Property = bOwner ? int32(int64(Silver - Tax) * Rule(this, TEXT("property_tax"), 0) / 100) : 0;
	if (bOwner && Rule(this, TEXT("territory_fund"), 0)) TerritorySilver += Tax + Property;
	return Silver - Tax - Property;
}

bool ABSGameState::BoundEquipment(const APawn* Body, FName Item, bool bMark)
{
	if (!HasAuthority() || !Body || Item.IsNone()) return false;
	const auto* PC = Cast<APlayerController>(Body->GetController());
	auto* Realm = UBSNetRealm::Get(this);
	const int64 Hero = PC && Realm ? Realm->LoadedHeroId(PC) : 0;
	if (Realm && Hero <= 0) return true;
	const int64 Id = Hero > 0 ? Hero : -int64(Body->GetUniqueID()) - 1;
	auto& Known = BoundGear.FindOrAdd(Id);
	if (Known.Contains(Item)) return true;
	if (Hero <= 0)
	{
		if (bMark) Known.Add(Item);
		return bMark;
	}
	// The inventory exposes a template ID, with no unique serial per copy.
	// Keep the bind per hero and equipment template, shared by trade and market.
	const FString File = RulesFile() + FString::Printf(TEXT(".bound-%lld"), Id);
	auto& Files = IFileManager::Get();
	if (Known.IsEmpty() && Files.FileExists(*File))
	{
		TArray<FString> Lines;
		if (!FFileHelper::LoadFileToStringArray(Lines, *File)) return true;
		for (const FString& Line : Lines) Known.Add(FName(*Line));
		if (Known.Contains(Item)) return true;
	}
	if (!bMark) return false;
	Known.Add(Item);
	Files.MakeDirectory(*FPaths::GetPath(File), true);
	TArray<FString> Lines;
	for (FName Name : Known) Lines.Add(Name.ToString());
	const FString Temp = File + TEXT(".tmp");
	if (!FFileHelper::SaveStringArrayToFile(Lines, *Temp) || !Files.Move(*File, *Temp, true, false))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Equipment binding was not saved for hero %lld"), Hero);
	}
	return true;
}

void ABSGameState::RestVisit(int64 HeroId, bool bEnter)
{
	if (!HasAuthority() || HeroId <= 0 || GetNetMode() != NM_DedicatedServer) return;
	const FString File = RulesFile() + FString::Printf(TEXT(".rest-%lld"), HeroId);
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	const bool bEnabled = Rule(this, TEXT("rest_enabled"), 0) != 0;
	auto& Files = IFileManager::Get();
	if (!bEnter)
	{
		BoundGear.Remove(HeroId);
		LootHistory.Remove(HeroId);
		FRestBalance Balance;
		if (!RestBalances.RemoveAndCopyValue(HeroId, Balance) || !bEnabled) return;
		Files.MakeDirectory(*FPaths::GetPath(File), true);
		const FString Record = FString::Printf(TEXT("%lld %d %lld"), Now, Balance.Bonus, Balance.Offline);
		if (!FFileHelper::SaveStringToFile(Record, *File))
			UE_LOG(LogBrokenSky, Warning, TEXT("Unable to record rest time"));
		return;
	}
	if (RestBalances.Contains(HeroId)) return;
	auto& Balance = RestBalances.Add(HeroId);
	FString Record;
	if (!FFileHelper::LoadFileToString(Record, *File)) return;
	// Consume once on admission. An interrupted visit must never grant the same reserve twice.
	if (!Files.Delete(*File, true) || !bEnabled) return;
	TArray<FString> Fields;
	Record.ParseIntoArrayWS(Fields);
	if (Fields.Num() != 3) return;
	const int64 LeftAt = FCString::Atoi64(*Fields[0]);
	const int64 Lifetime = int64(Rule(this, TEXT("rest_days"), 7)) * 86400;
	if (LeftAt <= 0 || LeftAt > Now || Now - LeftAt > Lifetime) return;
	Balance.Offline = FMath::Min(Lifetime, (Rule(this, TEXT("rest_offline"), 0) ? Now - LeftAt : 0) + FMath::Clamp<int64>(FCString::Atoi64(*Fields[2]), 0, Lifetime));
	Balance.Bonus = FMath::Clamp(FCString::Atoi(*Fields[1]), 0, 10000000);
}

int32 ABSGameState::ApplyRestedXP(const UBSCombatComponent* Unit, int32 Amount)
{
	if (!Unit || Amount <= 0 || !Rule(Unit, TEXT("rest_enabled"), 0)) return Amount;
	auto* GS = Unit->GetWorld()->GetGameState<ABSGameState>();
	const auto* Pawn = Cast<APawn>(Unit->GetOwner());
	const auto* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	auto* Realm = UBSNetRealm::Get(Unit);
	if (!PC || !GS || !GS->HasAuthority() || !Realm) return Amount;
	auto* Budget = GS->RestBalances.Find(Realm->LoadedHeroId(PC));
	if (!Budget) return Amount;
	const int64 Need = Unit->GetExperienceForNextLevel();
	const int64 Limit = Need * Rule(Unit, TEXT("rest_cap"), 150) / 100;
	const int64 Earned = Need * Budget->Offline * Rule(Unit, TEXT("rest_hour"), 5) / 360000;
	Budget->Bonus = int32(FMath::Min(Limit, Budget->Bonus + Earned));
	Budget->Offline = 0;
	const int64 Extra = int64(Amount) * FMath::Max(0, Rule(Unit, TEXT("rest_multiplier"), 200) - 100) / 100;
	const int32 Used = FMath::Min<int32>(MAX_int32 - Amount, int32(FMath::Min<int64>(Budget->Bonus, Extra)));
	Budget->Bonus -= Used;
	if (auto* Member = PC->GetPlayerState<ABSPlayerState>())
		Member->RestedBonus = Rule(Unit, TEXT("rest_hud"), 1) ? Budget->Bonus : 0;
	return Amount + Used;
}

void ABSGameState::UpdateSchedule()
{
	const auto& Settings = FBSWorldRules::Get();
	const int32 Hour = FDateTime::UtcNow().GetHour();
	bRuleWindow = Settings.StartUTC < Settings.EndUTC ? Hour >= Settings.StartUTC && Hour < Settings.EndUTC
		: Hour >= Settings.StartUTC || Hour < Settings.EndUTC;
}

int32 ABSGameState::EffectiveRule(const UBSCombatComponent* Hero, const TCHAR* Key, int32 Fallback)
{
	int32 Value = Rule(Hero, Key, Fallback);
	const auto* GS = Hero && Hero->GetWorld() ? Hero->GetWorld()->GetGameState<ABSGameState>() : nullptr;
	if (!GS || GS->WorldRules.IsEmpty()) return Value;
	const auto& S = FBSWorldRules::Get();
	const bool bCap = FCString::Strcmp(Key, TEXT("level_cap")) == 0;
	const bool bXP = FCString::Strcmp(Key, TEXT("xp_percent")) == 0;
	if (bCap) Value = UBSDuelRules::LevelCap(Hero, Value);
	if (bCap && GS->bRuleWindow && Rule(Hero, TEXT("scheduled_cap"), 0)) Value = FMath::Min(Value, S.ScheduledCap);
	if ((bCap || bXP) && Rule(Hero, bCap ? TEXT("zone_cap") : TEXT("zone_override"), 0))
	{
		const FVector Point = Hero->GetUnitLocation();
		if (FMath::Square(Point.X - S.ZoneX) + FMath::Square(Point.Y - S.ZoneY) <= FMath::Square(S.Radius * 100.0))
			Value = bCap ? FMath::Min(Value, S.ZoneCap) : (Value * S.ZoneXP + 50) / 100;
	}
	if (!bCap && Rule(Hero, TEXT("event_bonus"), 0) && (GS->bRuleWindow || !Rule(Hero, TEXT("event_expiry"), 0)))
		Value = (Value * (bXP ? S.EventXP : S.EventLoot) + 50) / 100;
	return Value;
}

void ABSGameState::UpdateRealmEffects()
{
	if (!HasAuthority()) return;
	UpdateSchedule();
#if !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD
	if (BSRuleFiles::Probe() && GetNetMode() == NM_DedicatedServer && GetWorld()->GetNumPlayerControllers() >= 2
		&& Rule(this, TEXT("double_jump"), 0))
	{
		const auto& Catalog = FBSWorldRules::Get();
		auto Next = WorldRules;
		Next[Catalog.Indices.FindChecked(TEXT("double_jump"))] = 0;
		Next[Catalog.Indices.FindChecked(TEXT("dash"))] = 0;
		Next[Catalog.Indices.FindChecked(TEXT("xp_1"))] = 137;
		Next[Catalog.Indices.FindChecked(TEXT("travel"))] = 50;
		const int32 Revision = RuleRevision();
		const FString Packet = Catalog.Pack(Next);
		if (!CommitRules(Revision, Packet) || CommitRules(Revision, Packet))
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSRulesProbe commit or stale revision check failed"));
		}
		else
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSRulesProbe two clients, stale rejected"));
		}
	}
#endif
	UpdateTerritory();
	for (const auto& Player : PlayerArray)
	{
		if (auto* Member = Cast<ABSPlayerState>(Player)) Member->RefreshMana();
	}
	// At 100% a transition occurs every ten minutes. Do not restart the day clock.
	if (IsWorldCycleEnabled() && Rule(this, TEXT("dynamic_weather"), 0))
	{
		WeatherTicks += Rule(this, TEXT("events"), 100);
		if (WeatherTicks >= 12000)
		{
			WeatherTicks -= 12000;
			SetWorldWeather(static_cast<EBSWeatherKind>((int32(GetWorldWeather()) + FMath::RandRange(1, 3)) % 4));
		}
	}
	else WeatherTicks = 0;

	if (GetNetMode() != NM_DedicatedServer || RestBalances.IsEmpty()) return;
	auto* Realm = UBSNetRealm::Get(this);
	auto* Combat = UBSCombatSubsystem::Get(this);
	if (!Realm || !Combat) return;
	const bool bRest = Rule(this, TEXT("rest_enabled"), 0) != 0;
	const bool bTown = bRest && Rule(this, TEXT("rest_town"), 0);
	const bool bShow = bRest && Rule(this, TEXT("rest_hud"), 1);
	for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		auto* PC = It->Get();
		auto* Member = PC ? PC->GetPlayerState<ABSPlayerState>() : nullptr;
		auto* Budget = Member ? RestBalances.Find(Realm->LoadedHeroId(PC)) : nullptr;
		const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
		const auto* Unit = Pawn ? UBSCombatSubsystem::GetCombatOf(Pawn) : nullptr;
		if (!Budget || !Unit) continue;
		const int64 Need = Unit->GetExperienceForNextLevel();
		// The holding guild uses the Sixth Chair as its lodge (places.json, pl_sixth_chair).
		if (bRest && Need > 0 && !Unit->IsDead() && Rule(this, TEXT("rest_house"), 0)
			&& Rule(this, TEXT("capture"), 0) && !TerritoryOwner.IsEmpty() && BSRuleFiles::Guild(Pawn) == TerritoryOwner)
		{
			const FVector Here = Pawn->GetActorLocation();
			if (FMath::Square(Here.X + 138500.) + FMath::Square(Here.Y - 47000.) <= 1200. * 1200.)
				Budget->Offline = FMath::Min<int64>(Budget->Offline + 5, 86400LL * Rule(this, TEXT("rest_days"), 7));
		}
		if (bTown && Need > 0 && !Unit->IsDead())
		{
			const FVector Here = Pawn->GetActorLocation();
			for (const auto& Place : Combat->GetData().SafePlaces)
			{
				if (FVector::DistSquared(Here, Place.bHasStand ? Place.Stand : Place.Pos) > 1440000.0) continue;
				Budget->Offline = FMath::Min<int64>(Budget->Offline + 5, 86400LL * Rule(this, TEXT("rest_days"), 7));
				break;
			}
		}
		const int64 Cap = Need * Rule(this, TEXT("rest_cap"), 150) / 100;
		const int64 Pending = Need * Budget->Offline * Rule(this, TEXT("rest_hour"), 5) / 360000;
		Member->RestedBonus = bShow ? int32(FMath::Min(Cap, Budget->Bonus + Pending)) : 0;
	}
}
