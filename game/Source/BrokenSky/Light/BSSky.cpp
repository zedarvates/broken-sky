#include "BSSky.h"
#include "BSGameState.h"
#include "BrokenSky.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Components/VolumetricCloudComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/Package.h"

namespace
{
	bool UseZoneAir(const UWorld* World)
	{
		if (!World || !World->IsGameWorld() || World->GetNetMode() == NM_DedicatedServer)
		{
			return false;
		}
#if !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD
		if (FParse::Param(FCommandLine::Get(), TEXT("BSOriginalDistance")))
		{
			return false;
		}
#endif
		const FString Package = World->GetOutermost()->GetName();
		return (World->WorldType == EWorldType::PIE ? UWorld::RemovePIEPrefix(Package) : Package)
			== TEXT("/Game/BrokenSky/Maps/L_Zone");
	}
}

ABSSky::ABSSky()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	bReplicates = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	RootComponent = Root;

	// The sun: the atmosphere's first sun, so the sky's colour, the air's haze and the clouds' light follow it.
	Sun = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("Sun"));
	Sun->SetupAttachment(Root);
	Sun->SetMobility(EComponentMobility::Movable);
	Sun->bAtmosphereSunLight = true;
	Sun->AtmosphereSunLightIndex = 0;
	Sun->bUseTemperature = true;

	// The sky light: a capture of the sky as it is, cloud and haze included, for the light of the open shade.
	SkyLight = CreateDefaultSubobject<USkyLightComponent>(TEXT("SkyLight"));
	SkyLight->SetupAttachment(Root);
	SkyLight->SetMobility(EComponentMobility::Movable);
	SkyLight->SourceType = ESkyLightSourceType::SLS_CapturedScene;
	SkyLight->bRealTimeCapture = true;
	SkyLight->bLowerHemisphereIsBlack = true;
	SkyLight->bCloudAmbientOcclusion = false;

	// The air: the planet's top under the zone (GroundZ), the sky's blue and the haze of the distance.
	Air = CreateDefaultSubobject<USkyAtmosphereComponent>(TEXT("Air"));
	Air->SetupAttachment(Root);
	Air->TransformMode = ESkyAtmosphereTransformMode::PlanetTopAtComponentTransform;

	Clouds = CreateDefaultSubobject<UVolumetricCloudComponent>(TEXT("Clouds"));
	Clouds->SetupAttachment(Root);

	Fog = CreateDefaultSubobject<UExponentialHeightFogComponent>(TEXT("Fog"));
	Fog->SetupAttachment(Root);

	// The painted clouds' band: drawn behind every other translucent thing (it is the farthest), with no shadow and no
	// collision, and out of the sky light's capture, the reflections, ray tracing and the distance fields.
	Band = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Band"));
	Band->SetupAttachment(Root);
	Band->SetMobility(EComponentMobility::Movable);
	Band->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	Band->SetGenerateOverlapEvents(false);
	Band->CanCharacterStepUpOn = ECB_No;
	Band->CastShadow = false;
	Band->bReceivesDecals = false;
	Band->bVisibleInRayTracing = false;
	Band->bVisibleInRealTimeSkyCaptures = false;
	Band->bVisibleInReflectionCaptures = false;
	Band->bAffectDistanceFieldLighting = false;
	Band->bAffectDynamicIndirectLighting = false;
	Band->TranslucencySortPriority = -1000;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> BandMesh(TEXT("/Game/BrokenSky/Environment/Sky/Paint/SM_SkyPaintBand.SM_SkyPaintBand"));
	if (BandMesh.Succeeded())
	{
		Band->SetStaticMesh(BandMesh.Object);
	}
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> BandPaint(TEXT("/Game/BrokenSky/Environment/Sky/Paint/MI_SkyPaint2.MI_SkyPaint2"));
	if (BandPaint.Succeeded())
	{
		BandMaterial = BandPaint.Object;
	}
}

void ABSSky::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	Apply();
}

void ABSSky::BeginPlay()
{
	Super::BeginPlay();
	if (!bAuthoredSaved)
	{
		AuthoredTimeOfDay = TimeOfDay;
		AuthoredSunLux = SunLux;
		AuthoredSunTemperature = SunTemperature;
		AuthoredSkyLightIntensity = SkyLightIntensity;
		AuthoredFogDensity = FogDensity;
		AuthoredFogStartCm = FogStartCm;
		AuthoredCloudShadowStrength = CloudShadowStrength;
		AuthoredCloudShadowSpeed = CloudShadowSpeed;
		bAuthoredSaved = true;
	}
	Apply();
	float Elevation = 0.f;
	float TravelYaw = 0.f;
	SunAt(Elevation, TravelYaw);
	const bool bZoneAir = UseZoneAir(GetWorld());
	UE_LOG(LogBrokenSky, Display, TEXT("BSSky: the time is fixed at %.2f h: the sun %.1f degrees up, its light towards yaw %.1f, %.1f lux at %.0f K; clouds %s at %.1f km, height fog %.4f from %.0f m, volumetric fog from %.0f m, zone air %d"),
		TimeOfDay, Elevation, TravelYaw, SunLux, SunTemperature, CloudMaterial ? *CloudMaterial->GetName() : TEXT("none"),
		CloudBottomKm, FogDensity, (Fog ? Fog->StartDistance : FogStartCm) / 100.f,
		Fog ? Fog->VolumetricFogStartDistance / 100.f : 0.f, bZoneAir ? 1 : 0);

	if (const ABSGameState* GS = GetWorld() ? GetWorld()->GetGameState<ABSGameState>() : nullptr; GS && GS->IsWorldCycleEnabled())
	{
		SetCycleState(true, GS->GetWorldTimeOfDay(), static_cast<uint8>(GS->GetWorldWeather()));
	}
}

void ABSSky::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bCycleActive)
	{
		SetActorTickEnabled(false);
		return;
	}
	CycleTickAccum += DeltaSeconds;
	if (CycleTickAccum < 0.25f)
	{
		return;
	}
	CycleTickAccum = 0.f;
	const ABSGameState* GS = GetWorld() ? GetWorld()->GetGameState<ABSGameState>() : nullptr;
	if (!GS || !GS->IsWorldCycleEnabled())
	{
		SetCycleState(false, AuthoredTimeOfDay, 0);
		return;
	}
	SetCycleState(true, GS->GetWorldTimeOfDay(), static_cast<uint8>(GS->GetWorldWeather()));
}

void ABSSky::SetCycleState(bool bActive, float InTimeOfDay, uint8 InWeather)
{
	if (!bAuthoredSaved)
	{
		AuthoredTimeOfDay = TimeOfDay;
		AuthoredSunLux = SunLux;
		AuthoredSunTemperature = SunTemperature;
		AuthoredSkyLightIntensity = SkyLightIntensity;
		AuthoredFogDensity = FogDensity;
		AuthoredFogStartCm = FogStartCm;
		AuthoredCloudShadowStrength = CloudShadowStrength;
		AuthoredCloudShadowSpeed = CloudShadowSpeed;
		bAuthoredSaved = true;
	}
	if (!bActive)
	{
		const bool bWasActive = bCycleActive;
		bCycleActive = false;
		SetActorTickEnabled(false);
		if (bWasActive)
		{
			TimeOfDay = AuthoredTimeOfDay;
			SunLux = AuthoredSunLux;
			SunTemperature = AuthoredSunTemperature;
			SkyLightIntensity = AuthoredSkyLightIntensity;
			FogDensity = AuthoredFogDensity;
			FogStartCm = AuthoredFogStartCm;
			CloudShadowStrength = AuthoredCloudShadowStrength;
			CloudShadowSpeed = AuthoredCloudShadowSpeed;
			Apply();
		}
		return;
	}

	bCycleActive = true;
	if (!IsActorTickEnabled())
	{
		CycleTickAccum = 0.f;
		SetActorTickEnabled(true);
	}

	float WrappedHour = FMath::Fmod(InTimeOfDay, 24.f);
	if (WrappedHour < 0.f)
	{
		WrappedHour += 24.f;
	}
	TimeOfDay = WrappedHour;

	float Elevation = 0.f;
	float TravelYaw = 0.f;
	SunAt(Elevation, TravelYaw);

	const float DayAlpha = FMath::SmoothStep(0.f, 14.f, Elevation);
	const float HorizonWarmth = FMath::SmoothStep(-4.f, 18.f, Elevation);

	float WeatherSun = 1.f;
	float WeatherSky = 1.f;
	float WeatherFog = 1.f;
	float WeatherFogStart = 1.f;
	float WeatherCloudStr = 1.f;
	float WeatherCloudSpd = 1.f;
	switch (static_cast<EBSWeatherKind>(FMath::Min<uint8>(InWeather, static_cast<uint8>(EBSWeatherKind::Storm))))
	{
	case EBSWeatherKind::Overcast:
		WeatherSun = 0.65f;
		WeatherSky = 0.90f;
		WeatherFog = 1.35f;
		WeatherFogStart = 0.85f;
		WeatherCloudStr = 1.25f;
		WeatherCloudSpd = 1.40f;
		break;
	case EBSWeatherKind::Mist:
		WeatherSun = 0.72f;
		WeatherSky = 0.92f;
		WeatherFog = 2.40f;
		WeatherFogStart = 0.35f;
		WeatherCloudStr = 1.05f;
		WeatherCloudSpd = 0.80f;
		break;
	case EBSWeatherKind::Storm:
		WeatherSun = 0.38f;
		WeatherSky = 0.65f;
		WeatherFog = 2.00f;
		WeatherFogStart = 0.55f;
		WeatherCloudStr = 1.40f;
		WeatherCloudSpd = 2.50f;
		break;
	default:
		break;
	}

	SunLux = FMath::Lerp(0.05f, AuthoredSunLux, DayAlpha) * WeatherSun;
	SunTemperature = FMath::Lerp(3800.f, AuthoredSunTemperature, HorizonWarmth);
	SkyLightIntensity = FMath::Lerp(AuthoredSkyLightIntensity * 0.30f, AuthoredSkyLightIntensity, DayAlpha) * WeatherSky;
	FogDensity = AuthoredFogDensity * WeatherFog;
	FogStartCm = AuthoredFogStartCm * WeatherFogStart;
	CloudShadowStrength = FMath::Clamp(AuthoredCloudShadowStrength * WeatherCloudStr, 0.f, 1.f);
	CloudShadowSpeed = AuthoredCloudShadowSpeed * WeatherCloudSpd;

	Apply();
}

void ABSSky::SunAt(float& OutElevation, float& OutTravelYaw) const
{
	// The day from sunrise (0) to sunset (1): the sun's height follows a half sine and it turns 180 degrees, east to west.
	const float Day = (TimeOfDay - SunriseHour) / FMath::Max(SunsetHour - SunriseHour, 0.1f);
	OutElevation = NoonElevation * FMath::Sin(PI * Day);
	OutTravelYaw = FRotator::NormalizeAxis(NoonTravelYaw + (Day - 0.5f) * 180.f);
}

void ABSSky::Apply()
{
	float Elevation = 0.f;
	float TravelYaw = 0.f;
	SunAt(Elevation, TravelYaw);
	const FVector At = GetActorLocation();
	// Leave the authored light, painted sky, editor and preview maps alone. The air on
	// L_Zone takes its colour from the existing sky at each recording time.
	const bool bZoneAir = UseZoneAir(GetWorld());

	if (Sun)
	{
		Sun->SetWorldRotation(FRotator(-Elevation, TravelYaw, 0.f));
		Sun->SetIntensity(SunLux);
		Sun->SetUseTemperature(true);
		Sun->SetTemperature(SunTemperature);
		Sun->SetLightColor(FLinearColor::White);
		Sun->SetLightSourceAngle(SunSourceAngle);
		Sun->SetShadowAmount(ShadowAmount);
		Sun->SetIndirectLightingIntensity(SunBounce);
		Sun->SetVolumetricScatteringIntensity(SunInAir);
		Sun->bEnableLightShaftBloom = bSunRays;
		Sun->SetBloomScale(SunRaysScale);
		Sun->SetBloomThreshold(SunRaysThreshold);
		Sun->SetCastShadows(true);
		Sun->SetAtmosphereSunLight(true);
		Sun->SetAtmosphereSunLightIndex(0);
		Sun->ContactShadowLength = ContactShadowLength;
		Sun->CloudScatteredLuminanceScale = CloudBrightness;
		// The clouds' shadows: the engine's own cloud shadow map darkens far too much of the land under a low sun (the
		// sun's ray crosses the layer at a slant), so the shadows come from a light function: each point of the land looks
		// up along the sun to the clouds' floor and reads the shadows' map there. The map drifts with the wind.
		Sun->bCastCloudShadows = false;
		// (No clouds, no shadows. A machine that never draws, the dedicated server, needs no light function: the sun's way above is all it uses.)
		if (CloudShadowMaterial && CloudMaterial && FApp::CanEverRender())
		{
			if (!CloudShadows || CloudShadows->Parent != CloudShadowMaterial)
			{
				CloudShadows = UMaterialInstanceDynamic::Create(CloudShadowMaterial, this, TEXT("CloudShadows"));
			}
			CloudShadows->SetScalarParameterValue(TEXT("TileCm"), CloudShadowTileKm * 100000.f);
			const FVector Wind = FRotator(0.f, CloudShadowWindYaw, 0.f).Vector() * CloudShadowSpeed * 100.f;
			CloudShadows->SetVectorParameterValue(TEXT("Wind"), FLinearColor(Wind.X, Wind.Y, 0.f, 0.f));
			const FVector ToSun = -Sun->GetForwardVector();
			CloudShadows->SetVectorParameterValue(TEXT("ToSun"), FLinearColor(ToSun.X, ToSun.Y, ToSun.Z, 0.f));
			// The shadows' own height: 60 m over the clouds' floor, whatever the layer.
			CloudShadows->SetScalarParameterValue(TEXT("CloudZ"), GroundZ + (CloudBottomKm + 0.06f) * 100000.f);
			CloudShadows->SetScalarParameterValue(TEXT("Strength"), CloudShadowStrength);
			Sun->SetLightFunctionMaterial(CloudShadows);
			// The patches reach as far as the eye: the light function never fades out over the zone.
			Sun->SetLightFunctionFadeDistance(3000000.f);
			Sun->SetLightFunctionDisabledBrightness(1.f);
		}
		else
		{
			Sun->SetLightFunctionMaterial(nullptr);
		}
		Sun->MarkRenderStateDirty();
	}
	if (SkyLight)
	{
		SkyLight->SetIntensity(SkyLightIntensity);
		SkyLight->bCloudAmbientOcclusion = false;
	}
	if (Air)
	{
		Air->SetWorldLocation(FVector(At.X, At.Y, GroundZ));
		Air->SetRayleighScatteringScale(RayleighScale);
		Air->SetMieScatteringScale(MieScale);
		Air->SetMieExponentialDistribution(MieExponentialDistribution);
		Air->SetAerialPespectiveViewDistanceScale(AerialPerspectiveScale * (bZoneAir ? 1.27f : 1.f));
		Air->SetHeightFogContribution(HeightFogContribution);
		Air->SetOtherAbsorptionScale(OzoneScale);
		Air->SetTransmittanceMinLightElevationAngle(SunColourFromDeg);
		Air->SetSkyLuminanceFactor(SkyTint * SkyBrightness);
	}
	if (Clouds)
	{
		Clouds->SetMaterial(CloudMaterial);
		Clouds->SetVisibility(CloudMaterial != nullptr && bVolumetricClouds);
		Clouds->SetLayerBottomAltitude(CloudBottomKm);
		Clouds->SetLayerHeight(CloudLayerKm);
		Clouds->SetViewSampleCountScale(CloudViewSamples);
		Clouds->SetShadowViewSampleCountScale(CloudShadowSamples);
		// The cloud bottoms take the sky's light (no extra darkening), and the clouds are traced out to the horizon.
		Clouds->SetSkyLightCloudBottomOcclusion(CloudBottomShade);
		Clouds->SetTracingMaxDistance(50.f);
	}
	if (Band)
	{
		// The band stands round the sky's middle and is scaled from its own mesh to BandRadiusKm.
		const UStaticMesh* Mesh = Band->GetStaticMesh();
		const bool bShow = BandMaterial != nullptr && Mesh != nullptr;
		Band->SetVisibility(bShow);
		if (bShow)
		{
			Band->SetMaterial(0, BandMaterial);
			const FBox Box = Mesh->GetBoundingBox();
			const double Radius = FMath::Max(FMath::Max(FMath::Abs(Box.Max.X), FMath::Abs(Box.Min.X)),
				FMath::Max(FMath::Abs(Box.Max.Y), FMath::Abs(Box.Min.Y)));
			if (Radius > 1.0)
			{
				Band->SetWorldScale3D(FVector(BandRadiusKm * 100000.0 / Radius));
			}
			Band->SetWorldLocationAndRotation(FVector(At.X, At.Y, 0.0), FRotator::ZeroRotator);
		}
	}
	if (Fog)
	{
		Fog->SetWorldLocation(FVector(At.X, At.Y, FogZ));
		Fog->SetFogDensity(FogDensity);
		Fog->SetFogHeightFalloff(FogHeightFalloff);
		// Scale the zone's authored 400 m height fog start and 70 m volume independently.
		const float VolumeScale = VolumetricFogDistanceCm / 7000.f;
		Fog->SetStartDistance(bZoneAir ? FogStartCm * (330.f / 400.f) : FogStartCm);
		Fog->SetVolumetricFogDistance(bZoneAir ? 70000.f * VolumeScale : VolumetricFogDistanceCm);
		if (bZoneAir)
		{
			// Keep the start and fade inside the volume even if its range is shortened.
			Fog->SetVolumetricFogStartDistance(25000.f * VolumeScale);
			Fog->SetVolumetricFogNearFadeInDistance(5000.f * VolumeScale);
			// The sky light captures this layer too. Keep it low so it doesn't wash out nearby shade.
			Fog->SetSecondFogHeightOffset(1200.f);
			Fog->SetSecondFogHeightFalloff(0.18f);
			Fog->SetSecondFogDensity(FogDensity * 0.05f);
		}
		Fog->SetVolumetricFog(bVolumetricFog);
		Fog->SetVolumetricFogExtinctionScale(VolumetricFogExtinction);
		Fog->SetVolumetricFogScatteringDistribution(VolumetricFogForward);
		// The fog takes its colour from the air, adds its own, and glows a little towards the sun.
		Fog->SetFogInscatteringColor(FogColour);
		Fog->SetDirectionalInscatteringColor(FogSunGlow);
		Fog->SetDirectionalInscatteringExponent(5.f);
		Fog->SetDirectionalInscatteringStartDistance(10000.f);
	}
}
