#pragma once
#include "CoreMinimal.h"

struct FBSRuleSpec
{
	FString Key, Label, Unit;
	int32 Group = 0, Min = 0, Max = 0, Step = 1;
	bool bActive = false;
	bool bOdycer = false;
	int32 LegacyDefault = INDEX_NONE, Since = 2;
};

struct FBSRuleProfile
{
	FString Label;
	TMap<int32, int32> Changes;
};

struct FBSWorldRules
{
	TArray<FString> Groups;
	TArray<FBSRuleSpec> Specs;
	TArray<int32> Defaults;
	TMap<FString, int32> Indices;
	TArray<FBSRuleProfile> Profiles;
	int32 Schema = 0;
	struct FVendorRates { int32 Regional = 0, Faction = 0, Shop = 0; };
	TMap<FName, FVendorRates> VendorRates;
	struct FPact { FString First, Second; bool bWar = false; };
	TArray<FPact> Pacts;
	int32 StartUTC = 0, EndUTC = 0, ScheduledCap = 25, EventXP = 100, EventLoot = 100;
	int32 ZoneX = 0, ZoneY = 0, Radius = 0, ZoneCap = 25, ZoneXP = 100;

	static const FBSWorldRules& Get();
	bool Valid(const TArray<int32>& Values) const;
	bool Read(const FString& Path, TArray<int32>& Out) const;
	bool Write(const FString& Path, const TArray<int32>& Values) const;
	FString Pack(const TArray<int32>& Values) const;
	bool Unpack(const FString& Text, TArray<int32>& Out) const;
	static FString ExchangePath();
private:
	bool Load();
};
