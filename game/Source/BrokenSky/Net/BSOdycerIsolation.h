#pragma once

#include "CoreMinimal.h"
#include "Misc/CommandLine.h"

// Evaluated before a game instance or world has begun play. UO development
// clients run in their own process and never travel into a local realm.
inline bool BSIsOdycerClient()
{
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	return !IsRunningDedicatedServer() && !IsRunningCommandlet() &&
		FCString::Stristr(FCommandLine::Get(), TEXT("?game=/Script/BrokenSky.BSOdycerMode")) != nullptr;
#else
	return false;
#endif
}
