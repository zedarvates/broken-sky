#pragma once
#include "CoreMinimal.h"

namespace BSProfessions
{
    // Empty session selects a world-local practice ledger. Never imports into UO.
    bool Open(UWorld* World, const FString& Session = {}, int32 FocusRecipe = INDEX_NONE);
    FName RecipeIcon(int32 Id);
    bool IsOpen(UWorld* World);
    void Close(UWorld* World);
}
