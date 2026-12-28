#pragma once

#include "CoreMinimal.h"

class FBSUIPaint;

/** Configuration packages. The realm admin RPCs never enter this controller. */
class FBSDevAddons : public TSharedFromThis<FBSDevAddons>
{
public:
	static void ApplyStartupProfile();
	FBSDevAddons();
	bool HasDialog() const { return Editing != INDEX_NONE || !Plan.IsEmpty(); }
	enum class EAction { Page, Check, All, Update, Settings, Toggle, Restore, Step, Review, Save, Cancel, Command };
	struct FControl
	{
		FBox2f Rect;
		FString Row, Label;
		bool bEnabled;
		EAction Action;
		int32 Entry, Delta;
		FString Command;
	};
	const TArray<FControl>& Layout(const FBox2f& Area);
	void Draw(FBSUIPaint& Paint, FVector2f Pointer) const;
	void Activate(int32 Index);
	FString Message;

private:
	int32 Page = 0;
	int32 FirstEntry() const { return Page == 0 ? 0 : 5 + 4 * (Page - 1); }
	int32 Rows() const { return Page == 0 ? 5 : 4; }
	struct FEntry
	{
		FString Version, Latest, Previous;
		TArray<int32> Values;
		bool bLocked = false;
		bool bEnabled = false;
		bool bValid = false;
		bool bBlocked = false;
		bool bCanRestore = false;
	};
	TArray<FEntry> Entries;
	TArray<FControl> Controls;
	TArray<int32> Plan, Draft;
	int32 ReviewIndex = 0;
	FString Snapshot, Catalogue;
	FBox2f Box, Dialog;
	int32 Editing = INDEX_NONE;
	bool bRestore = false;
	bool bReadable = false;
	bool bChecking = false;
	TSharedPtr<class FJsonObject> Remote;
	void CheckGitHub();
	int32 Updates() const;
	void Refresh();
	void Cancel();
	void Commit(int32 Toggle = INDEX_NONE);
};
