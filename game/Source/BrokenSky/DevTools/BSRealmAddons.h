#pragma once

#include "CoreMinimal.h"

class UWorld;

// Only the two built-in, live Unreal consumers. No client-controlled IDs, paths or executable payloads.
struct FBSRealmAddons
{
	enum ESlot : int32 { Tracker, Trade, Slots };
	enum EChange : int32 { TurnOn, TurnOff, Restore, Delegate, Revoke };
	struct FSettings
	{
		bool bActive = false;
		int32 First = 0;
		int32 Second = 0;
		bool Valid(int32 Slot) const;
		bool operator==(const FSettings&) const = default;
	};

	int32 Realm = 0;
	int32 Revision = 0; // zero means unavailable
	int32 Delegated = 0;
	FSettings Current[Slots] = {{false, 3, 2}, {false, 6, 60}};
	TOptional<FSettings> Previous[Slots];

	void Start(UWorld* World, int32 RealmId);
	bool Commit(UWorld* World, int32 Grade, int32 Slot, int32 Expected, int32 Change, int32 First, int32 Second);
	int32 Describe(int32 Slot) const;
	static bool Locked(int32 Slot);
	static bool ValidSlot(int32 Slot) { return Slot == Tracker || Slot == Trade; }

private:
	FString File() const;
	bool Load();
	bool Save() const;
	void Apply(UWorld* World, int32 Slot) const;
};
