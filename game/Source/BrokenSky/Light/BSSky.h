// The zone's sky (light-look-001, 10 Dec 2026): the sun, the sky light, the air, the clouds and the fog in one actor.
//
// Its defaults are the lighting study on 10 Dec with five reference paintings, tuned round by round with the judge
// (round 71, 11 Dec): a low warm-white sun from the side close to sunset, long soft shadows (a wide sun disk), a blue
// sky with white painted clouds, haze that grows lighter and bluer with distance, and cool, soft shade. The grade and
// exposure are the look's post-process values in Content/BrokenSky/Data/light.json; knowledge/light.md has the why.
//
// Build 3.5: flat, overexposed and yellow, with almost no shadows. The zone uses one weather and no
// time-of-day cycle (between noon and golden hour, sunny, small fluffy clouds, many small cloud shadows, a light haze
// with the map's edges in fog), built from the engine's own pieces: one actor owns every part of the sky and derives
// them all from a time of day, so the sun, the sky's colour, the clouds and the fog always agree.
//
// The time is fixed: the actor sets its parts when it is built (in the editor and when play begins) and never ticks.
// It does not replicate: every machine builds the same sky from the level's values, so every window shows the same
// look. Nothing in the game turns the sun (BSSun finds it; knowledge/light.md has the values and why).
//
// The clouds are our own volume material (M_BSClouds) over a formation map of our own (T_BSCloudFormation, made by
// Tools/Light/make_cloud_formation.py: the height of the cloud over each point, round puffs on a flat floor). The clouds'
// shadows on the land are a light function on the sun (M_BSCloudShadows) with a map of its own (T_BSCloudShadows): many
// small patches that drift slowly with the wind (14 Dec 2026; Tools/Light/ue_make_cloud_shadows.py).
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BSSky.generated.h"

class UDirectionalLightComponent;
class UExponentialHeightFogComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USkyAtmosphereComponent;
class USkyLightComponent;
class UStaticMeshComponent;
class UVolumetricCloudComponent;

UCLASS(hidecategories = (Input, Collision, Physics, LOD, Cooking, HLOD, Replication, Networking, Actor))
class BROKENSKY_API ABSSky : public AActor
{
	GENERATED_BODY()

public:
	ABSSky();

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	/** Sets every part of the sky from the values below (the editor and play call it; it never runs again by itself). */
	UFUNCTION(CallInEditor, Category = "Sky")
	void Apply();

	/** Applies a server-synchronized day/night hour and weather preset, or restores the fixed authored sky when false (Mission M9). */
	void SetCycleState(bool bActive, float InTimeOfDay, uint8 InWeather);

	/** The sun's height above the horizon and the way its light travels (yaw), in degrees, from the time of day. */
	void SunAt(float& OutElevation, float& OutTravelYaw) const;

	// ------------------------------------------------------------------------------------------------ the time
	/** The time of day in hours: 16.7 puts the sun about 17 degrees up, low and from the side, close to sunset, with
	 *  long soft shadows (the references of 10 Dec, light-look-001 round 71). Fixed: nothing changes it while the game
	 *  runs. The clouds' formation map was picked for the sun of build 3.1 (Tools/Light/make_cloud_formation.py). */
	UPROPERTY(EditAnywhere, Category = "Sky|Time", meta = (ClampMin = "0", ClampMax = "24"))
	float TimeOfDay = 14.5f;

	UPROPERTY(EditAnywhere, Category = "Sky|Time", meta = (ClampMin = "0", ClampMax = "12"))
	float SunriseHour = 6.f;

	UPROPERTY(EditAnywhere, Category = "Sky|Time", meta = (ClampMin = "12", ClampMax = "24"))
	float SunsetHour = 18.f;

	/** How high the sun stands at noon, in degrees: its height at any hour follows a half sine from sunrise to sunset. */
	UPROPERTY(EditAnywhere, Category = "Sky|Time", meta = (ClampMin = "5", ClampMax = "90"))
	float NoonElevation = 52.f;

	/** The yaw the sun's light travels along at noon; it turns 180 degrees from sunrise to sunset. */
	UPROPERTY(EditAnywhere, Category = "Sky|Time")
	float NoonTravelYaw = -42.5f;

	// ------------------------------------------------------------------------------------------------ the sun
	UPROPERTY(EditAnywhere, Category = "Sky|Sun", meta = (ClampMin = "0"))
	float SunLux = 5.0f;  // 11 Dec 2026 (round 81); was 7.2f

	/** The sun's colour as a temperature (6500 K is white); the air warms it a little at this height, never to yellow. */
	UPROPERTY(EditAnywhere, Category = "Sky|Sun", meta = (ClampMin = "1700", ClampMax = "12000"))
	float SunTemperature = 6500.0f;

	/** The sun's size in the sky, in degrees: it softens the edges of the shadows with distance from what casts them. */
	UPROPERTY(EditAnywhere, Category = "Sky|Sun", meta = (ClampMin = "0", ClampMax = "30"))
	float SunSourceAngle = 5.28f;  // 11 Dec 2026 (round 81); was 1.0f

	/** How much of the sun the shadows keep out (1: all of it). */
	UPROPERTY(EditAnywhere, Category = "Sky|Sun", meta = (ClampMin = "0", ClampMax = "1"))
	float ShadowAmount = 1.f;

	/** Contact shadows: a screen-space shadow where things touch, too small for the shadow map (0 is none). */
	UPROPERTY(EditAnywhere, Category = "Sky|Sun", meta = (ClampMin = "0", ClampMax = "1"))
	float ContactShadowLength = 0.08f;

	/** The sun's bounce into the shade through Lumen (1 is the engine's own). Twice the engine's, with the sky light
	 *  below: under the woods and in the long shadows of the low sun the shade was near black (light-look-001). */
	UPROPERTY(EditAnywhere, Category = "Sky|Sun", meta = (ClampMin = "0"))
	float SunBounce = 5.0f;  // 11 Dec 2026 (round 81); was 1.75f

	/** How strongly the sun lights the air it passes through (the volumetric fog's shafts past trees and roofs; 1 is the engine's). */
	UPROPERTY(EditAnywhere, Category = "Sky|Sun", meta = (ClampMin = "0"))
	float SunInAir = 0.6f;

	/** Soft rays round the sun on the screen when it stands in view (the engine's light shaft bloom). */
	UPROPERTY(EditAnywhere, Category = "Sky|Sun")
	bool bSunRays = true;  // 11 Dec 2026 (round 81); was false

	UPROPERTY(EditAnywhere, Category = "Sky|Sun", meta = (ClampMin = "0"))
	float SunRaysScale = 0.01f;  // 11 Dec 2026 (round 81); was 0.2f

	UPROPERTY(EditAnywhere, Category = "Sky|Sun", meta = (ClampMin = "0"))
	float SunRaysThreshold = 0.5f;

	// ------------------------------------------------------------------------------------------------ the sky light
	/** The open shade's light: 2.2 keeps the shade darker than before the light was fixed, and never black. */
	UPROPERTY(EditAnywhere, Category = "Sky|Sky light", meta = (ClampMin = "0"))
	float SkyLightIntensity = 1.1f;

	/** How bright the sky itself is drawn (1 is the air's own light); the sky light captures it, so the open shade follows. */
	UPROPERTY(EditAnywhere, Category = "Sky|Sky light", meta = (ClampMin = "0"))
	float SkyBrightness = 0.9f;

	/** The sky's own tint, times SkyBrightness: white is the air's own colour; a little blue takes a low sun's green out. */
	UPROPERTY(EditAnywhere, Category = "Sky|Sky light")
	FLinearColor SkyTint = FLinearColor(0.54f, 0.84f, 1.5f);

	// ------------------------------------------------------------------------------------------------ the air
	/** Where the planet's top lies in the world (cm): below the zone and its sea of clouds, so the land stands in the air. */
	UPROPERTY(EditAnywhere, Category = "Sky|Air")
	float GroundZ = -30000.f;

	UPROPERTY(EditAnywhere, Category = "Sky|Air", meta = (ClampMin = "0"))
	float RayleighScale = 0.045f;

	/** The haze of the air (dust and water); more is milkier, with a brighter ring round the sun. Light: the far
	 *  cliffs and Highcrown stay clear, only the distance softens. */
	UPROPERTY(EditAnywhere, Category = "Sky|Air", meta = (ClampMin = "0"))
	float MieScale = 0.002f;

	UPROPERTY(EditAnywhere, Category = "Sky|Air", meta = (ClampMin = "0"))
	float MieExponentialDistribution = 1.2f;

	/** How much light the air's ozone takes out (the engine's own 0.001881): more keeps a low sun's sky blue, not green. */
	UPROPERTY(EditAnywhere, Category = "Sky|Air", meta = (ClampMin = "0", ClampMax = "0.02"))
	float OzoneScale = 0.0025f;

	/** The air colours the sun as if it stood at least this high (degrees; the engine's -90: as it stands). 25 keeps a
	 *  low sun warm-white rather than orange, while its shadows stay long. */
	UPROPERTY(EditAnywhere, Category = "Sky|Air", meta = (ClampMin = "-90", ClampMax = "90"))
	float SunColourFromDeg = 50.0f;

	/** How strongly the air hazes what is far off (0: only the fog does). */
	UPROPERTY(EditAnywhere, Category = "Sky|Air", meta = (ClampMin = "0"))
	float AerialPerspectiveScale = 11.0f;

	/** How much of the air's colour the fog takes (with FogColour black the fog has no colour of its own, so haze and sky agree). */
	UPROPERTY(EditAnywhere, Category = "Sky|Air", meta = (ClampMin = "0"))
	float HeightFogContribution = 5.608847f;  // 11 Dec 2026 (round 81); was 0.5f

	// ------------------------------------------------------------------------------------------------ the clouds
	/** The clouds' own material (a volume material: the shape and the density of the clouds). None: no clouds. */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds")
	TObjectPtr<UMaterialInterface> CloudMaterial;

	/** The clouds' floor above the planet's top, in km. */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds", meta = (ClampMin = "0"))
	float CloudBottomKm = 2.4f;

	/** The layer's thickness: the formation map's heights are shares of it (Tools/Light/make_cloud_formation.py,
	 *  LAYER_M), so change both together. */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds", meta = (ClampMin = "0.1"))
	float CloudLayerKm = 0.4f;

	/** How bright the clouds scatter the sun (a little bluer than white keeps them from turning yellow). */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds")
	FLinearColor CloudBrightness = FLinearColor(2.2f, 2.4f, 2.8f);

	/** The clouds' shadows on the land: a light function on the sun that reads the shadows' map where each point of the
	 *  land looks up along the sun (M_BSCloudShadows). None: no cloud shadows. */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds")
	TObjectPtr<UMaterialInterface> CloudShadowMaterial;

	/** How much of the sun a cloud's shadow keeps out (0: none, 1: all). */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds", meta = (ClampMin = "0", ClampMax = "1"))
	float CloudShadowStrength = 0.8f;

	/** How far the shadows' map reaches before it repeats, in km. A smaller tile makes every shadow smaller and puts more
	 *  of them on the land. Since 14 Dec 2026 five times smaller and five times as many (Tools/Light/make_cloud_shadows.py). */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds", meta = (ClampMin = "0.5"))
	float CloudShadowTileKm = 5.8f;

	/** The way the shadows go, a yaw in the world: with the wind that bends the grass (WindDirectionDegrees). */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds")
	float CloudShadowWindYaw = 25.f;

	/** How fast they go, in metres a second (a hero runs 6). They never stop. */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds", meta = (ClampMin = "0"))
	float CloudShadowSpeed = 3.f;

	/** How much of the sky's light a cloud's underside loses (0: none, so the clouds are evenly white; 1: all). */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds", meta = (ClampMin = "0", ClampMax = "1"))
	float CloudBottomShade = 0.f;

	/** The clouds' samples per ray, as a scale (lower is cheaper and noisier). */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds", meta = (ClampMin = "0.05", ClampMax = "8"))
	float CloudViewSamples = 2.f;

	UPROPERTY(EditAnywhere, Category = "Sky|Clouds", meta = (ClampMin = "0.05", ClampMax = "8"))
	float CloudShadowSamples = 0.5f;

	/** The volumetric clouds drawn in the sky. Off since 10 Dec 2026: the sky's clouds are the painted band below. Their material
	 *  still gives the cloud shadows on the land their tile and coverage. */
	UPROPERTY(EditAnywhere, Category = "Sky|Clouds")
	bool bVolumetricClouds = false;

	// ------------------------------------------------------------------------------------------------ the painted clouds
	/** The painted clouds: big soft cumulus painted on one band round the zone, low on the horizon, with the deep blue
	 *  overhead (Tools/Sky/ue_build_skypaint.py made the band's mesh, its material and the strips; the material turns the
	 *  clouds' lit sides to the sun). None: no band. */
	UPROPERTY(EditAnywhere, Category = "Sky|Painted clouds")
	TObjectPtr<UMaterialInterface> BandMaterial;

	/** The band's radius (km): beyond the haze floor's corners, so it stands behind everything. */
	UPROPERTY(EditAnywhere, Category = "Sky|Painted clouds", meta = (ClampMin = "10"))
	float BandRadiusKm = 300.f;

	// ------------------------------------------------------------------------------------------------ the fog
	/** The fog's density at its floor; with its falloff it is the haze that lies over the distance and the map's edges. */
	UPROPERTY(EditAnywhere, Category = "Sky|Fog", meta = (ClampMin = "0"))
	float FogDensity = 0.04f;  // 11 Dec 2026 (round 81); was 0.03f

	UPROPERTY(EditAnywhere, Category = "Sky|Fog", meta = (ClampMin = "0.001"))
	float FogHeightFalloff = 0.34f;  // 11 Dec 2026 (round 81); was 0.3f

	/** The fog's floor in the world (cm). */
	UPROPERTY(EditAnywhere, Category = "Sky|Fog")
	float FogZ = -150.f;

	/** No fog nearer than this (cm): the zone stays clear, and the fog gathers over the sea and the map's edges. */
	UPROPERTY(EditAnywhere, Category = "Sky|Fog", meta = (ClampMin = "0"))
	float FogStartCm = 20000.0f;

	/** Volumetric fog: the light's shafts and the lanterns' glow in the air (the settings' quality switches it off at Low). */
	UPROPERTY(EditAnywhere, Category = "Sky|Fog")
	bool bVolumetricFog = true;

	UPROPERTY(EditAnywhere, Category = "Sky|Fog", meta = (ClampMin = "0"))
	float VolumetricFogExtinction = 1.0f;  // 11 Dec 2026 (round 81); was 0.5f

	/** How much the volumetric fog scatters the light forwards (0: evenly; towards 1 the air glows towards the sun). */
	UPROPERTY(EditAnywhere, Category = "Sky|Fog", meta = (ClampMin = "-0.9", ClampMax = "0.9"))
	float VolumetricFogForward = 0.25f;

	/** How far from the eye the volumetric fog reaches (cm): the light's shafts show only within it, and the plain fog
	 *  takes over beyond. Farther costs nothing more but draws the shafts coarser. */
	UPROPERTY(EditAnywhere, Category = "Sky|Fog", meta = (ClampMin = "1000", ClampMax = "30000"))
	float VolumetricFogDistanceCm = 7000.0f;  // 11 Dec 2026 (round 81); was 15000.0f

	/** The haze's glow towards the sun (the fog lit from behind); neutral to a little warm, never yellow. */
	UPROPERTY(EditAnywhere, Category = "Sky|Fog")
	FLinearColor FogSunGlow = FLinearColor(0.0f, 0.259701f, 0.380208f);  // 11 Dec 2026 (round 81); was FLinearColor(0.004f, 0.0038f, 0.0035f)

	/** The fog's own colour, added to what it takes from the air: a light blue makes the far land lighter and bluer. */
	UPROPERTY(EditAnywhere, Category = "Sky|Fog")
	FLinearColor FogColour = FLinearColor(0.539583f, 0.595381f, 0.7f);  // 11 Dec 2026 (round 81); was FLinearColor(0.24f, 0.4f, 0.7f)

	// ------------------------------------------------------------------------------------------------ the parts
	UPROPERTY(VisibleAnywhere, Category = "Sky|Parts")
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere, Category = "Sky|Parts")
	TObjectPtr<UDirectionalLightComponent> Sun;

	UPROPERTY(VisibleAnywhere, Category = "Sky|Parts")
	TObjectPtr<USkyLightComponent> SkyLight;

	UPROPERTY(VisibleAnywhere, Category = "Sky|Parts")
	TObjectPtr<USkyAtmosphereComponent> Air;

	UPROPERTY(VisibleAnywhere, Category = "Sky|Parts")
	TObjectPtr<UVolumetricCloudComponent> Clouds;

	UPROPERTY(VisibleAnywhere, Category = "Sky|Parts")
	TObjectPtr<UExponentialHeightFogComponent> Fog;

	UPROPERTY(VisibleAnywhere, Category = "Sky|Parts")
	TObjectPtr<UStaticMeshComponent> Band;

private:
	/** The cloud shadows' light function, with the sun's way and the clouds' floor set from this actor. */
	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> CloudShadows;

	/** Authored defaults captured at BeginPlay so disabling the day/night cycle restores the exact fixed sky. */
	bool bAuthoredSaved = false;
	bool bCycleActive = false;
	float CycleTickAccum = 0.f;
	float AuthoredTimeOfDay = 14.5f;
	float AuthoredSunLux = 5.0f;
	float AuthoredSunTemperature = 6500.f;
	float AuthoredSkyLightIntensity = 1.1f;
	float AuthoredFogDensity = 0.04f;
	float AuthoredFogStartCm = 20000.f;
	float AuthoredCloudShadowStrength = 0.8f;
	float AuthoredCloudShadowSpeed = 3.f;
};
