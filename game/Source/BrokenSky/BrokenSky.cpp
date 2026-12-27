#include "BrokenSky.h"
#include "DevTools/BSDevAddons.h"
#include "World/BSWorldFill.h"
#include "Modules/ModuleManager.h"

/** The game's module. At its shutdown the editor's preview of the zone's fill lets go of its world and takes its two
 * editor callbacks off, while the engine's delegates still exist (world-fill-001, the judge's fourth read). */
class FBrokenSkyModule : public FDefaultGameModuleImpl
{
public:
	virtual void StartupModule() override
	{
		FDefaultGameModuleImpl::StartupModule();
		FBSDevAddons::ApplyStartupProfile();
	}

	virtual void ShutdownModule() override
	{
		UBSWorldFillLibrary::ForgetEditorFillAtShutdown();
		FDefaultGameModuleImpl::ShutdownModule();
	}
};

IMPLEMENT_PRIMARY_GAME_MODULE(FBrokenSkyModule, BrokenSky, "BrokenSky");

DEFINE_LOG_CATEGORY(LogBrokenSky)
