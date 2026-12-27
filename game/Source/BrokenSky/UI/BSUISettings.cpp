#include "BSUISettings.h"
#include "BSText.h"

#include "BrokenSky.h"

namespace
{
	/** "g" or "a" for G or A (either case, spaces round it allowed); empty for "Old"; anything else is read as G. */
	FString LogoLetter(const FString& Choice)
	{
		const FString Letter = Choice.TrimStartAndEnd().ToLower();
		if (Letter == TEXT("g") || Letter == TEXT("a"))
		{
			return Letter;
		}
		if (Letter == TEXT("old"))
		{
			return FString();
		}
		static bool bSaid = false;
		if (!bSaid)
		{
			bSaid = true;
			UE_LOG(LogBrokenSky, Warning, TEXT("Interface: LogoChoice '%s' is none of G, A and Old: G is drawn"), *Choice);
		}
		return TEXT("g");
	}
}

TArray<FName> UBSUISettings::GetLogoOrder(bool bMark) const
{
	const FString Letter = LogoLetter(LogoChoice);
	const TCHAR* Kind = bMark ? TEXT("mark_woo_") : TEXT("logo_woo_");
	TArray<FName> Order;
	if (!Letter.IsEmpty())
	{
		Order.Add(FName(*(Kind + Letter)));
		Order.Add(FName(*(Kind + FString(Letter == TEXT("g") ? TEXT("a") : TEXT("g")))));
	}
	if (!bMark)
	{
		Order.Add(TEXT("logo_title"));
	}
	return Order;
}

FName UBSUISettings::GetLogoPiece() const
{
	const FString Letter = LogoLetter(LogoChoice);
	return Letter.IsEmpty() ? FName(NAME_None) : FName(*(TEXT("logo_woo_") + Letter));
}

FName UBSUISettings::GetLogoMarkPiece() const
{
	const FString Letter = LogoLetter(LogoChoice);
	return Letter.IsEmpty() ? FName(NAME_None) : FName(*(TEXT("mark_woo_") + Letter));
}

UBSUISettings::UBSUISettings()
{
	// 1 design pixel to 60 cm is the spec's default zoom and the nearest step here. The minimap starts at the step
	// MinimapStartStep names. Up to build 3.3 that was 2 (240 cm), raised while the kit's zone map was a stand-in
	// painting, which at 60 showed its 110 m as a blur; a person 30 m away then stood 12 pixels from the hero's arrow.
	// Since light-004 the map is a picture of the built zone (Tools/Map) and Config/DefaultGame.ini starts at step 0.
	MinimapZoomSteps = { 60.f, 120.f, 240.f, 480.f };

	// The services the game really does when the hero talks to someone (task items-001, 3 Dec 2026): their markers
	// (assets/ui/source/scripts/service_markers.py), and a trader's wares in words by their kind.
	ServiceMarkerPieces.Add(TEXT("trader"), TEXT("marker_service_trader"));
	ServiceMarkerPieces.Add(TEXT("trainer"), TEXT("marker_service_trainer"));
	ServiceMarkerPieces.Add(TEXT("guild"), TEXT("marker_service_guild"));
	// Not a person's service: the rune stones found (runes-001, UBSUISubsystem::GatherRuneMarks), named in the legend too.
	ServiceMarkerPieces.Add(TEXT("runestone"), TEXT("marker_service_runestone"));
	// Nor this: the fast travel signs (travel-001, UBSUISubsystem::GatherTravelMarks).
	ServiceMarkerPieces.Add(TEXT("travel"), TEXT("marker_service_travel"));
	// The rich quest markers (hero-screen-001, part 2; assets/ui/source/scripts/elite_markers.py): the gold "!" and "?"
	// over a head carry wings, so their picture is larger; they glint on their plate's upper left edge; on the minimap and
	// the map they are drawn without wings, and a goal is a gold gem.
	MarkerPieceScale.Add(TEXT("marker_quest_available"), 1.28f);
	MarkerPieceScale.Add(TEXT("marker_quest_turnin"), 1.28f);
	MarkerGlintAt.Add(TEXT("marker_quest_available"), FVector2D(0.38, 0.285));
	MarkerGlintAt.Add(TEXT("marker_quest_turnin"), FVector2D(0.285, 0.285));
	MapMarkPieces.Add(TEXT("marker_quest_available"), TEXT("marker_quest_available_map"));
	MapMarkPieces.Add(TEXT("marker_quest_turnin"), TEXT("marker_quest_turnin_map"));
	MapMarkPieces.Add(TEXT("pip_quest"), TEXT("pip_quest_gem"));
	TraderWordsByKind.Add(TEXT("food"), BSLOC("food and drink"));
	TraderWordsByKind.Add(TEXT("potion"), BSLOC("healing draughts"));
	TraderWordsByKind.Add(TEXT("elixir"), BSLOC("elixirs"));
	TraderWordsByKind.Add(TEXT("supply"), BSLOC("supplies"));
	TraderWordsByKind.Add(TEXT("bag"), BSLOC("bags"));
	TraderWordsByKind.Add(TEXT("toy"), BSLOC("keepsakes"));
	TraderWordsByKind.Add(TEXT("trinket"), BSLOC("charms"));
	TraderWordsByKind.Add(TEXT("cosmetic"), BSLOC("charms"));
	TraderWordsByKind.Add(TEXT("accessory"), BSLOC("accessories"));
	TraderWordsByKind.Add(TEXT("weapon"), BSLOC("weapons"));
	TraderWordsByKind.Add(TEXT("armour"), BSLOC("armour"));
	// A piece of armour carried in the other hand (shields-001, the nine shields): its own word, so that a smith's line
	// says what he sells (UIServiceTrader in BSUIServices.cpp).
	TraderWordsByKind.Add(TEXT("shield"), BSLOC("shields"));

	// Which bar a class has is the design's to say; this is a first reading of the five classes.
	ResourceTokenByClass.Add(TEXT("cl_knight"), TEXT("fury"));
	ResourceTokenByClass.Add(TEXT("cl_skirmisher"), TEXT("focus"));
	ResourceTokenByClass.Add(TEXT("cl_archer"), TEXT("focus"));
	ResourceTokenByClass.Add(TEXT("cl_mage"), TEXT("mana"));
	ResourceTokenByClass.Add(TEXT("cl_mender"), TEXT("mana"));

	// Items have no icons of their own yet: one of the kit's by kind, and a few by id.
	ItemIconByKind.Add(TEXT("loot"), TEXT("icon_ui_coins"));
	ItemIconByKind.Add(TEXT("trophy"), TEXT("icon_ui_coins"));
	ItemIconByKind.Add(TEXT("quest"), TEXT("icon_ui_quests"));
	ItemIconByKind.Add(TEXT("food"), TEXT("icon_item_bread"));
	ItemIconByKind.Add(TEXT("potion"), TEXT("icon_item_potion_red"));
	ItemIconByKind.Add(TEXT("elixir"), TEXT("icon_item_potion_blue"));
	ItemIconByKind.Add(TEXT("weapon"), TEXT("icon_item_sword"));
	ItemIconByKind.Add(TEXT("armour"), TEXT("icon_item_breastplate"));
	ItemIconByKind.Add(TEXT("supply"), TEXT("icon_skill_bandage"));
	ItemIconByKind.Add(TEXT("trinket"), TEXT("icon_skill_rune_burst"));
	ItemIconByKind.Add(TEXT("cosmetic"), TEXT("icon_skill_rune_burst"));
	ItemIconByKind.Add(TEXT("accessory"), TEXT("icon_item_charm"));
	ItemIconByKind.Add(TEXT("toy"), TEXT("icon_ui_guild"));
	ItemIconByKind.Add(TEXT("bag"), TEXT("icon_ui_bag"));
	ItemIconByKind.Add(TEXT("mount_call"), TEXT("icon_ui_mount"));
	ItemIconByKind.Add(TEXT("glider"), TEXT("icon_ui_glider"));
	ItemIcons.Add(TEXT("it_glade_cider"), TEXT("icon_item_potion_blue"));
	ItemIcons.Add(TEXT("it_rimside_tea"), TEXT("icon_item_potion_blue"));
	ItemIcons.Add(TEXT("it_blue_roof_tea"), TEXT("icon_item_potion_blue"));
	ItemIcons.Add(TEXT("it_terrace_pear"), TEXT("icon_item_cheese"));
	ItemIcons.Add(TEXT("it_reeves_letter"), TEXT("icon_ui_mail"));
	ItemIcons.Add(TEXT("it_board_note"), TEXT("icon_ui_mail"));
	ItemIcons.Add(TEXT("it_board_parcel"), TEXT("icon_item_crate"));
	ItemIcons.Add(TEXT("it_highcrowns_answer"), TEXT("icon_ui_mail"));
	ItemIcons.Add(TEXT("it_treasure_map"), TEXT("icon_ui_map"));   // quests-002
	// 22 Nov 2026 (D037, the icons lane's step 4): items that shared the pouch, the scroll, the breastplate or a potion have icons of their own (a TMap keeps the last Add).
	ItemIcons.Add(TEXT("it_sky_shard"), TEXT("icon_item_sky_shard"));
	ItemIcons.Add(TEXT("it_supper_basket"), TEXT("icon_item_basket"));
	ItemIcons.Add(TEXT("it_sweetgrass_bundle"), TEXT("icon_item_bundle"));
	ItemIcons.Add(TEXT("it_lens_crate"), TEXT("icon_item_crate"));
	ItemIcons.Add(TEXT("it_beacon_lens"), TEXT("icon_item_lens"));
	ItemIcons.Add(TEXT("it_lamplighters_taper"), TEXT("icon_item_taper"));
	ItemIcons.Add(TEXT("it_glider_frame"), TEXT("icon_ui_glider"));
	ItemIcons.Add(TEXT("it_shard_charm"), TEXT("icon_item_charm"));
	ItemIcons.Add(TEXT("it_ilyras_spare_lens"), TEXT("icon_item_lens"));
	ItemIcons.Add(TEXT("it_glowstone_pendant"), TEXT("icon_item_pendant"));
	ItemIcons.Add(TEXT("it_lamplighters_lantern"), TEXT("icon_item_lantern"));
	ItemIcons.Add(TEXT("it_fieldhands_gloves"), TEXT("icon_item_gloves"));
	// guild_emblem.py: the guild emblem (begin)
	ItemIcons.Add(TEXT("it_guild_emblem"), TEXT("icon_item_guild_emblem"));
	// guild_emblem.py: the guild emblem (end)
	ItemIcons.Add(TEXT("it_roadwardens_cloak"), TEXT("icon_item_cloak"));
	ItemIcons.Add(TEXT("it_boar_tusk"), TEXT("icon_item_tusk"));
	ItemIcons.Add(TEXT("it_grandmothers_tusk"), TEXT("icon_item_tusk"));
	ItemIcons.Add(TEXT("it_bristle_hide"), TEXT("icon_item_hide"));
	ItemIcons.Add(TEXT("it_striped_hide"), TEXT("icon_item_hide"));
	ItemIcons.Add(TEXT("it_wyrmling_scale"), TEXT("icon_item_scale"));
	ItemIcons.Add(TEXT("it_bright_scale"), TEXT("icon_item_scale"));
	ItemIcons.Add(TEXT("it_brass_crest_scale"), TEXT("icon_item_scale"));
	ItemIcons.Add(TEXT("it_lizard_tail"), TEXT("icon_item_scale"));
	ItemIcons.Add(TEXT("it_shed_antler"), TEXT("icon_item_antler"));
	ItemIcons.Add(TEXT("it_strider_moss"), TEXT("icon_item_bundle"));
	// weapons.py: every weapon's own icon (begin)
	ItemIcons.Add(TEXT("it_watchmans_sword"), TEXT("icon_item_watchmans_sword"));
	ItemIcons.Add(TEXT("it_drovers_sword"), TEXT("icon_item_drovers_sword"));
	ItemIcons.Add(TEXT("it_woodsmans_cleaver"), TEXT("icon_item_woodsmans_cleaver"));
	ItemIcons.Add(TEXT("it_roadwardens_sword"), TEXT("icon_item_roadwardens_sword"));
	ItemIcons.Add(TEXT("it_rimside_sabre"), TEXT("icon_item_rimside_sabre"));
	ItemIcons.Add(TEXT("it_leafblade_sword"), TEXT("icon_item_leafblade_sword"));
	ItemIcons.Add(TEXT("it_smiths_sword"), TEXT("icon_item_smiths_sword"));
	ItemIcons.Add(TEXT("it_pale_crescent_sword"), TEXT("icon_item_pale_crescent_sword"));
	ItemIcons.Add(TEXT("it_sunburst_blade"), TEXT("icon_item_sunburst_blade"));
	ItemIcons.Add(TEXT("it_cloudguard_blade"), TEXT("icon_item_cloudguard_blade"));
	ItemIcons.Add(TEXT("it_vinewrought_sabre"), TEXT("icon_item_vinewrought_sabre"));
	ItemIcons.Add(TEXT("it_runering_sword"), TEXT("icon_item_runering_sword"));
	ItemIcons.Add(TEXT("it_wyrmblood_blade"), TEXT("icon_item_wyrmblood_blade"));
	ItemIcons.Add(TEXT("it_gilded_lion_blade"), TEXT("icon_item_gilded_lion_blade"));
	ItemIcons.Add(TEXT("it_duskpinion_sword"), TEXT("icon_item_duskpinion_sword"));
	ItemIcons.Add(TEXT("it_bonecoral_blade"), TEXT("icon_item_bonecoral_blade"));
	ItemIcons.Add(TEXT("it_emberwing_blade"), TEXT("icon_item_emberwing_blade"));
	ItemIcons.Add(TEXT("it_ashhorn_sword"), TEXT("icon_item_ashhorn_sword"));
	ItemIcons.Add(TEXT("it_ashwood_bow"), TEXT("icon_item_ashwood_bow"));
	ItemIcons.Add(TEXT("it_painted_bow"), TEXT("icon_item_painted_bow"));
	ItemIcons.Add(TEXT("it_hunters_bow"), TEXT("icon_item_hunters_bow"));
	ItemIcons.Add(TEXT("it_hornback_bow"), TEXT("icon_item_hornback_bow"));
	ItemIcons.Add(TEXT("it_willow_bow"), TEXT("icon_item_willow_bow"));
	ItemIcons.Add(TEXT("it_coilsnake_bow"), TEXT("icon_item_coilsnake_bow"));
	ItemIcons.Add(TEXT("it_shardglass_bow"), TEXT("icon_item_shardglass_bow"));
	ItemIcons.Add(TEXT("it_livebough_bow"), TEXT("icon_item_livebough_bow"));
	ItemIcons.Add(TEXT("it_blackgold_bow"), TEXT("icon_item_blackgold_bow"));
	ItemIcons.Add(TEXT("it_whitestag_bow"), TEXT("icon_item_whitestag_bow"));
	ItemIcons.Add(TEXT("it_ashhorn_bow"), TEXT("icon_item_ashhorn_bow"));
	ItemIcons.Add(TEXT("it_needle_daggers"), TEXT("icon_item_needle_daggers"));
	ItemIcons.Add(TEXT("it_ringhook_knives"), TEXT("icon_item_ringhook_knives"));
	ItemIcons.Add(TEXT("it_shellguard_daggers"), TEXT("icon_item_shellguard_daggers"));
	ItemIcons.Add(TEXT("it_rippled_daggers"), TEXT("icon_item_rippled_daggers"));
	ItemIcons.Add(TEXT("it_duskleaf_daggers"), TEXT("icon_item_duskleaf_daggers"));
	ItemIcons.Add(TEXT("it_starsickle_knives"), TEXT("icon_item_starsickle_knives"));
	ItemIcons.Add(TEXT("it_scorpion_tail_daggers"), TEXT("icon_item_scorpion_tail_daggers"));
	ItemIcons.Add(TEXT("it_hummingbird_daggers"), TEXT("icon_item_hummingbird_daggers"));
	ItemIcons.Add(TEXT("it_nightrose_daggers"), TEXT("icon_item_nightrose_daggers"));
	ItemIcons.Add(TEXT("it_tigerstripe_daggers"), TEXT("icon_item_tigerstripe_daggers"));
	ItemIcons.Add(TEXT("it_emberwing_knives"), TEXT("icon_item_emberwing_knives"));
	ItemIcons.Add(TEXT("it_ashhorn_knives"), TEXT("icon_item_ashhorn_knives"));
	ItemIcons.Add(TEXT("it_shardtip_staff"), TEXT("icon_item_shardtip_staff"));
	ItemIcons.Add(TEXT("it_curlwood_crook"), TEXT("icon_item_curlwood_crook"));
	ItemIcons.Add(TEXT("it_amethyst_root_staff"), TEXT("icon_item_amethyst_root_staff"));
	ItemIcons.Add(TEXT("it_ringed_ember_staff"), TEXT("icon_item_ringed_ember_staff"));
	ItemIcons.Add(TEXT("it_birch_crescent_staff"), TEXT("icon_item_birch_crescent_staff"));
	ItemIcons.Add(TEXT("it_cradled_orb_staff"), TEXT("icon_item_cradled_orb_staff"));
	ItemIcons.Add(TEXT("it_tideorb_staff"), TEXT("icon_item_tideorb_staff"));
	ItemIcons.Add(TEXT("it_dawnsun_staff"), TEXT("icon_item_dawnsun_staff"));
	ItemIcons.Add(TEXT("it_lilybud_staff"), TEXT("icon_item_lilybud_staff"));
	ItemIcons.Add(TEXT("it_green_serpent_staff"), TEXT("icon_item_green_serpent_staff"));
	ItemIcons.Add(TEXT("it_frostbloom_staff"), TEXT("icon_item_frostbloom_staff"));
	ItemIcons.Add(TEXT("it_thorned_eclipse_staff"), TEXT("icon_item_thorned_eclipse_staff"));
	ItemIcons.Add(TEXT("it_spiralwind_staff"), TEXT("icon_item_spiralwind_staff"));
	ItemIcons.Add(TEXT("it_hourglass_lyre_staff"), TEXT("icon_item_hourglass_lyre_staff"));
	ItemIcons.Add(TEXT("it_ashhorn_staff"), TEXT("icon_item_ashhorn_staff"));
	ItemIcons.Add(TEXT("it_ashhorn_rod"), TEXT("icon_item_ashhorn_staff"));
	// weapons.py: every weapon's own icon (end)
	// shields.py: every shield's own icon (begin)
	ItemIcons.Add(TEXT("it_watchmans_shield"), TEXT("icon_item_watchmans_shield"));
	ItemIcons.Add(TEXT("it_greenband_shield"), TEXT("icon_item_greenband_shield"));
	ItemIcons.Add(TEXT("it_crossbound_kite"), TEXT("icon_item_crossbound_kite"));
	ItemIcons.Add(TEXT("it_paleleaf_ward"), TEXT("icon_item_paleleaf_ward"));
	ItemIcons.Add(TEXT("it_tuskring_shield"), TEXT("icon_item_tuskring_shield"));
	ItemIcons.Add(TEXT("it_nightvane_shield"), TEXT("icon_item_nightvane_shield"));
	ItemIcons.Add(TEXT("it_eaglewall_shield"), TEXT("icon_item_eaglewall_shield"));
	ItemIcons.Add(TEXT("it_shattered_sky_shield"), TEXT("icon_item_shattered_sky_shield"));
	ItemIcons.Add(TEXT("it_tidegrasp_shield"), TEXT("icon_item_tidegrasp_shield"));
	// shields.py: every shield's own icon (end)
	// accessories.py: every accessory's own icon (begin)
	// The accessories (acc-001): written by Tools/Gear/accessories.py from its table.
	ItemIcons.Add(TEXT("it_shardset_ring"), TEXT("icon_item_shardset_ring"));
	ItemIcons.Add(TEXT("it_wire_bound_shard"), TEXT("icon_item_wire_bound_shard"));
	ItemIcons.Add(TEXT("it_liftstone_pendant"), TEXT("icon_item_liftstone_pendant"));
	ItemIcons.Add(TEXT("it_setters_loupe"), TEXT("icon_item_setters_loupe"));
	ItemIcons.Add(TEXT("it_riftglass_ring"), TEXT("icon_item_riftglass_ring"));
	ItemIcons.Add(TEXT("it_good_leather_belt"), TEXT("icon_item_good_leather_belt"));
	ItemIcons.Add(TEXT("it_copper_band"), TEXT("icon_item_copper_band"));
	ItemIcons.Add(TEXT("it_bannerhouse_sash"), TEXT("icon_item_bannerhouse_sash"));
	ItemIcons.Add(TEXT("it_silkweave_girdle"), TEXT("icon_item_silkweave_girdle"));
	ItemIcons.Add(TEXT("it_rimside_locket"), TEXT("icon_item_rimside_locket"));
	ItemIcons.Add(TEXT("it_milestone_ring"), TEXT("icon_item_milestone_ring"));
	ItemIcons.Add(TEXT("it_peddlers_lucky_knot"), TEXT("icon_item_peddlers_lucky_knot"));
	ItemIcons.Add(TEXT("it_lamplighters_torc"), TEXT("icon_item_lamplighters_torc"));
	ItemIcons.Add(TEXT("it_lampbearers_girdle"), TEXT("icon_item_lampbearers_girdle"));
	ItemIcons.Add(TEXT("it_whitehorn_pendant"), TEXT("icon_item_whitehorn_pendant"));
	ItemIcons.Add(TEXT("it_crownwater_ring"), TEXT("icon_item_crownwater_ring"));
	ItemIcons.Add(TEXT("it_spireglass_pendant"), TEXT("icon_item_spireglass_pendant"));
	ItemIcons.Add(TEXT("it_blue_roof_bell"), TEXT("icon_item_blue_roof_bell"));
	ItemIcons.Add(TEXT("it_highcrown_signet"), TEXT("icon_item_highcrown_signet"));
	ItemIcons.Add(TEXT("it_reeves_badge"), TEXT("icon_item_reeves_badge"));
	ItemIcons.Add(TEXT("it_neighbours_ring"), TEXT("icon_item_neighbours_ring"));
	ItemIcons.Add(TEXT("it_tusk_toggle"), TEXT("icon_item_tusk_toggle"));
	ItemIcons.Add(TEXT("it_kitchen_cord"), TEXT("icon_item_kitchen_cord"));
	ItemIcons.Add(TEXT("it_sixth_chair_ring"), TEXT("icon_item_sixth_chair_ring"));
	ItemIcons.Add(TEXT("it_stirrup_charm"), TEXT("icon_item_stirrup_charm"));
	ItemIcons.Add(TEXT("it_drift_pebble"), TEXT("icon_item_drift_pebble"));
	ItemIcons.Add(TEXT("it_tine_pendant"), TEXT("icon_item_tine_pendant"));
	ItemIcons.Add(TEXT("it_wyrmling_scale_ring"), TEXT("icon_item_wyrmling_scale_ring"));
	ItemIcons.Add(TEXT("it_shadefang_charm"), TEXT("icon_item_shadefang_charm"));
	ItemIcons.Add(TEXT("it_humming_lodestone"), TEXT("icon_item_humming_lodestone"));
	ItemIcons.Add(TEXT("it_rimcutters_ring"), TEXT("icon_item_rimcutters_ring"));
	ItemIcons.Add(TEXT("it_lookouts_whistle"), TEXT("icon_item_lookouts_whistle"));
	ItemIcons.Add(TEXT("it_strider_hide_belt"), TEXT("icon_item_strider_hide_belt"));
	ItemIcons.Add(TEXT("it_tuskmother_girdle"), TEXT("icon_item_tuskmother_girdle"));
	ItemIcons.Add(TEXT("it_brasscrest_ring"), TEXT("icon_item_brasscrest_ring"));
	ItemIcons.Add(TEXT("it_foremans_chain"), TEXT("icon_item_foremans_chain"));
	ItemIcons.Add(TEXT("it_bruggas_ironbound_belt"), TEXT("icon_item_bruggas_ironbound_belt"));
	ItemIcons.Add(TEXT("it_cragheart_shard"), TEXT("icon_item_cragheart_shard"));
	ItemIcons.Add(TEXT("it_cragbacks_ring"), TEXT("icon_item_cragbacks_ring"));
	ItemIcons.Add(TEXT("it_crag_collar"), TEXT("icon_item_crag_collar"));
	// accessories.py: every accessory's own icon (end)
	// armour_icons.py: every armour piece's and cloak's own icon (begin)
	// the armour and cloaks (armour-light-002): rendered in the engine from each piece. The two kept items (armour_items.json kept_until_swap) have theirs since the swap.
	ItemIcons.Add(TEXT("it_bonesetters_coat"), TEXT("icon_item_bonesetters_coat"));
	ItemIcons.Add(TEXT("it_bonesetters_gloves"), TEXT("icon_item_bonesetters_gloves"));
	ItemIcons.Add(TEXT("it_bonesetters_trousers"), TEXT("icon_item_bonesetters_trousers"));
	ItemIcons.Add(TEXT("it_bonesetters_boots"), TEXT("icon_item_bonesetters_boots"));
	ItemIcons.Add(TEXT("it_fieldhands_shirt"), TEXT("icon_item_fieldhands_shirt"));
	ItemIcons.Add(TEXT("it_fieldhands_gloves"), TEXT("icon_item_fieldhands_gloves"));
	ItemIcons.Add(TEXT("it_fieldhands_trousers"), TEXT("icon_item_fieldhands_trousers"));
	ItemIcons.Add(TEXT("it_fieldhands_boots"), TEXT("icon_item_fieldhands_boots"));
	ItemIcons.Add(TEXT("it_scribes_vest"), TEXT("icon_item_scribes_vest"));
	ItemIcons.Add(TEXT("it_scribes_gloves"), TEXT("icon_item_scribes_gloves"));
	ItemIcons.Add(TEXT("it_scribes_trousers"), TEXT("icon_item_scribes_trousers"));
	ItemIcons.Add(TEXT("it_scribes_boots"), TEXT("icon_item_scribes_boots"));
	ItemIcons.Add(TEXT("it_foresters_tunic"), TEXT("icon_item_foresters_tunic"));
	ItemIcons.Add(TEXT("it_foresters_gloves"), TEXT("icon_item_foresters_gloves"));
	ItemIcons.Add(TEXT("it_foresters_trousers"), TEXT("icon_item_foresters_trousers"));
	ItemIcons.Add(TEXT("it_foresters_boots"), TEXT("icon_item_foresters_boots"));
	ItemIcons.Add(TEXT("it_couriers_vest"), TEXT("icon_item_couriers_vest"));
	ItemIcons.Add(TEXT("it_couriers_gloves"), TEXT("icon_item_couriers_gloves"));
	ItemIcons.Add(TEXT("it_couriers_trousers"), TEXT("icon_item_couriers_trousers"));
	ItemIcons.Add(TEXT("it_couriers_boots"), TEXT("icon_item_couriers_boots"));
	ItemIcons.Add(TEXT("it_watchmans_jerkin"), TEXT("icon_item_watchmans_jerkin"));
	ItemIcons.Add(TEXT("it_watchmans_gloves"), TEXT("icon_item_watchmans_gloves"));
	ItemIcons.Add(TEXT("it_watchmans_breeches"), TEXT("icon_item_watchmans_breeches"));
	ItemIcons.Add(TEXT("it_watchmans_boots"), TEXT("icon_item_watchmans_boots"));
	ItemIcons.Add(TEXT("it_wallwalk_breastplate"), TEXT("icon_item_wallwalk_breastplate"));
	ItemIcons.Add(TEXT("it_wallwalk_gauntlets"), TEXT("icon_item_wallwalk_gauntlets"));
	ItemIcons.Add(TEXT("it_wallwalk_legguards"), TEXT("icon_item_wallwalk_legguards"));
	ItemIcons.Add(TEXT("it_wallwalk_boots"), TEXT("icon_item_wallwalk_boots"));
	ItemIcons.Add(TEXT("it_kestrel_plate"), TEXT("icon_item_kestrel_plate"));
	ItemIcons.Add(TEXT("it_kestrel_gauntlets"), TEXT("icon_item_kestrel_gauntlets"));
	ItemIcons.Add(TEXT("it_kestrel_greaves"), TEXT("icon_item_kestrel_greaves"));
	ItemIcons.Add(TEXT("it_kestrel_sabatons"), TEXT("icon_item_kestrel_sabatons"));
	ItemIcons.Add(TEXT("it_roadwardens_brigandine"), TEXT("icon_item_roadwardens_brigandine"));
	ItemIcons.Add(TEXT("it_roadwardens_gauntlets"), TEXT("icon_item_roadwardens_gauntlets"));
	ItemIcons.Add(TEXT("it_roadwardens_leggings"), TEXT("icon_item_roadwardens_leggings"));
	ItemIcons.Add(TEXT("it_roadwardens_boots"), TEXT("icon_item_roadwardens_boots"));
	ItemIcons.Add(TEXT("it_rimcutters_mail"), TEXT("icon_item_rimcutters_mail"));
	ItemIcons.Add(TEXT("it_rimcutters_gauntlets"), TEXT("icon_item_rimcutters_gauntlets"));
	ItemIcons.Add(TEXT("it_rimcutters_leggings"), TEXT("icon_item_rimcutters_leggings"));
	ItemIcons.Add(TEXT("it_rimcutters_boots"), TEXT("icon_item_rimcutters_boots"));
	ItemIcons.Add(TEXT("it_wyrmscale_vest"), TEXT("icon_item_wyrmscale_vest"));
	ItemIcons.Add(TEXT("it_wyrmscale_gloves"), TEXT("icon_item_wyrmscale_gloves"));
	ItemIcons.Add(TEXT("it_wyrmscale_leggings"), TEXT("icon_item_wyrmscale_leggings"));
	ItemIcons.Add(TEXT("it_wyrmscale_boots"), TEXT("icon_item_wyrmscale_boots"));
	ItemIcons.Add(TEXT("it_nightvane_cuirass"), TEXT("icon_item_nightvane_cuirass"));
	ItemIcons.Add(TEXT("it_nightvane_gauntlets"), TEXT("icon_item_nightvane_gauntlets"));
	ItemIcons.Add(TEXT("it_nightvane_legguards"), TEXT("icon_item_nightvane_legguards"));
	ItemIcons.Add(TEXT("it_nightvane_boots"), TEXT("icon_item_nightvane_boots"));
	ItemIcons.Add(TEXT("it_brasscrest_hauberk"), TEXT("icon_item_brasscrest_hauberk"));
	ItemIcons.Add(TEXT("it_brasscrest_gauntlets"), TEXT("icon_item_brasscrest_gauntlets"));
	ItemIcons.Add(TEXT("it_brasscrest_legguards"), TEXT("icon_item_brasscrest_legguards"));
	ItemIcons.Add(TEXT("it_brasscrest_boots"), TEXT("icon_item_brasscrest_boots"));
	ItemIcons.Add(TEXT("it_frostbloom_breastplate"), TEXT("icon_item_frostbloom_breastplate"));
	ItemIcons.Add(TEXT("it_frostbloom_gauntlets"), TEXT("icon_item_frostbloom_gauntlets"));
	ItemIcons.Add(TEXT("it_frostbloom_greaves"), TEXT("icon_item_frostbloom_greaves"));
	ItemIcons.Add(TEXT("it_frostbloom_sabatons"), TEXT("icon_item_frostbloom_sabatons"));
	ItemIcons.Add(TEXT("it_dawnsun_breastplate"), TEXT("icon_item_dawnsun_breastplate"));
	ItemIcons.Add(TEXT("it_dawnsun_gauntlets"), TEXT("icon_item_dawnsun_gauntlets"));
	ItemIcons.Add(TEXT("it_dawnsun_greaves"), TEXT("icon_item_dawnsun_greaves"));
	ItemIcons.Add(TEXT("it_dawnsun_sabatons"), TEXT("icon_item_dawnsun_sabatons"));
	ItemIcons.Add(TEXT("it_cragback_plate"), TEXT("icon_item_cragback_plate"));
	ItemIcons.Add(TEXT("it_cragback_gauntlets"), TEXT("icon_item_cragback_gauntlets"));
	ItemIcons.Add(TEXT("it_cragback_greaves"), TEXT("icon_item_cragback_greaves"));
	ItemIcons.Add(TEXT("it_cragback_sabatons"), TEXT("icon_item_cragback_sabatons"));
	ItemIcons.Add(TEXT("it_roadwardens_cloak"), TEXT("icon_item_roadwardens_cloak"));
	ItemIcons.Add(TEXT("it_dawnglade_cloak"), TEXT("icon_item_dawnglade_cloak"));
	ItemIcons.Add(TEXT("it_madder_cloak"), TEXT("icon_item_madder_cloak"));
	ItemIcons.Add(TEXT("it_ochre_cloak"), TEXT("icon_item_ochre_cloak"));
	ItemIcons.Add(TEXT("it_ashgrey_cloak"), TEXT("icon_item_ashgrey_cloak"));
	ItemIcons.Add(TEXT("it_walnut_cloak"), TEXT("icon_item_walnut_cloak"));
	ItemIcons.Add(TEXT("it_heather_cloak"), TEXT("icon_item_heather_cloak"));
	ItemIcons.Add(TEXT("it_charcoal_cloak"), TEXT("icon_item_charcoal_cloak"));
	ItemIcons.Add(TEXT("it_crownwater_cloak"), TEXT("icon_item_crownwater_cloak"));
	ItemIcons.Add(TEXT("it_rimside_cloak"), TEXT("icon_item_rimside_cloak"));
	// armour_icons.py: every armour piece's and cloak's own icon (end)
	// demon_items.py: the demon's necklace (begin)
	ItemIcons.Add(TEXT("it_ashhorn_heart"), TEXT("icon_item_ashhorn_heart"));
	// demon_items.py: the demon's necklace (end)
	ItemIcons.Add(TEXT("it_cragbacks_runestone"), TEXT("icon_item_sky_shard"));
	ItemIcons.Add(TEXT("it_driftstone_core"), TEXT("icon_item_sky_shard"));
	ItemIcons.Add(TEXT("it_stolen_runestone"), TEXT("icon_item_sky_shard"));
	ItemIcons.Add(TEXT("it_sixth_chair_stew"), TEXT("icon_item_stew"));
	ItemIcons.Add(TEXT("it_glade_cider"), TEXT("icon_item_cider"));
	ItemIcons.Add(TEXT("it_rimside_tea"), TEXT("icon_item_tea"));
	ItemIcons.Add(TEXT("it_blue_roof_tea"), TEXT("icon_item_tea"));
	ItemIcons.Add(TEXT("it_road_biscuit"), TEXT("icon_item_biscuit"));
	ItemIcons.Add(TEXT("it_skystep_honeycake"), TEXT("icon_item_honeycake"));
	ItemIcons.Add(TEXT("it_terrace_pear"), TEXT("icon_item_pear"));
	ItemIcons.Add(TEXT("it_lamp_oil"), TEXT("icon_item_lamp_oil"));
	ItemIcons.Add(TEXT("it_whetstone"), TEXT("icon_item_whetstone"));
	ItemIcons.Add(TEXT("it_spare_bowstring"), TEXT("icon_item_bowstring"));
	ItemIcons.Add(TEXT("it_wishing_coin"), TEXT("icon_item_coin"));
	// dreamer-001: the Dreamer's Draught and the dreambloom (batch dreamer-icons-a)
	ItemIcons.Add(TEXT("it_dreamers_draught"), TEXT("icon_item_dreamers_draught"));
	ItemIcons.Add(TEXT("it_dreambloom"), TEXT("icon_item_dreambloom"));
	// polish-001 (quests-002 parts 4 and 5): the hunter's and the hamlets' things, from the pictures there are; the rest
	// show the quest kind's picture
	ItemIcons.Add(TEXT("it_hunters_pie"), TEXT("icon_item_honeycake"));
	ItemIcons.Add(TEXT("it_thick_pelt"), TEXT("icon_item_hide"));
	ItemIcons.Add(TEXT("it_deer_hide"), TEXT("icon_item_hide"));
	ItemIcons.Add(TEXT("it_wild_hide"), TEXT("icon_item_hide"));
	ItemIcons.Add(TEXT("it_charcoal_sack"), TEXT("icon_item_crate"));
	ItemIcons.Add(TEXT("it_sheafton_flour"), TEXT("icon_item_crate"));
	ItemIcons.Add(TEXT("it_bluecap"), TEXT("icon_item_bundle"));
	ItemIcons.Add(TEXT("it_cheese_wheel"), TEXT("icon_item_cheese"));
	ItemIcons.Add(TEXT("it_fleecefold_cheese"), TEXT("icon_item_cheese"));
	// The lamb's toast when she follows again (3 Dec 2026, design point 13): her own picture, made in the icon pipeline
	// and imported (UI/Icons/T_UI_IconCreatureLamb). Were it gone, the toast would show no icon and no empty frame, and
	// BSUIIconCheck would name it.
	CreatureIcons.Add(TEXT("cr_lost_lamb"), TEXT("icon_creature_lamb"));
	// The hamlets' three led animals (polish-001): Bramble the ewe shares the lamb's picture, Clover the paddock's horse.
	CreatureIcons.Add(TEXT("cr_bramble_ewe"), TEXT("icon_creature_lamb"));
	CreatureIcons.Add(TEXT("cr_clover"), TEXT("icon_mount_riding_horse"));
	CreatureIcons.Add(TEXT("cr_tame_hind"), TEXT("icon_mount_white_stag"));

	// Six peoples since the War Pigs became heroes (armour-swap-001; their line is lane gear's, out/armour-names.md).
	RaceLines.Add(TEXT("light_elf"), BSLOC("Tall and fair, with long ears. One of the six peoples who draw water from Dawnglade's fountain."));
	RaceLines.Add(TEXT("dark_elf"), BSLOC("Lean and sharp-featured, with long ears. One of the six peoples who draw water from Dawnglade's fountain."));
	RaceLines.Add(TEXT("human"), BSLOC("Broad in the shoulder and round of ear. One of the six peoples who draw water from Dawnglade's fountain."));
	RaceLines.Add(TEXT("orc"), BSLOC("Big, green and tusked. One of the six peoples who draw water from Dawnglade's fountain."));
	RaceLines.Add(TEXT("draconid"), BSLOC("Scaled and horned, with a tail that trails behind. One of the six peoples who draw water from Dawnglade's fountain."));
	RaceLines.Add(TEXT("warpig"), BSLOC("Big and calm, with a snout and a heavy step. One of the six peoples who draw water from Dawnglade's fountain."));
	QuietSounds = { TEXT("click"), TEXT("hover"), TEXT("chat_tick"), TEXT("window_open"), TEXT("window_close") };

	// The map: each region's name over one of its places, and a few landmarks in small letters.
	MapRegionLabelPlace.Add(TEXT("dawnglade"), TEXT("pl_dawnglade_square"));
	MapRegionLabelPlace.Add(TEXT("riftway"), TEXT("pl_rimside_camp"));
	MapRegionLabelPlace.Add(TEXT("skysteps"), TEXT("pl_skysteps"));
	MapRegionLabelPlace.Add(TEXT("highcrown"), TEXT("pl_the_spire"));
	MapNamedPlaces = { TEXT("pl_kestrel_watch"), TEXT("pl_great_fall"), TEXT("pl_long_look"), TEXT("pl_falls_bridge"), TEXT("pl_barley_field"), TEXT("pl_lamplighters_camp") };
	MapNamedGoalPlaces = { TEXT("pl_fledgling_green") };

	// The kit's skill icons carry working names from before the classes were written: a first pairing.
	SkillIcons.Add(TEXT("sk_hew"), TEXT("icon_skill_strike"));
	SkillIcons.Add(TEXT("sk_shield_rush"), TEXT("icon_skill_shield_bash"));
	SkillIcons.Add(TEXT("sk_ringing_blow"), TEXT("icon_item_sword"));
	SkillIcons.Add(TEXT("sk_stand_fast"), TEXT("icon_skill_guard"));
	SkillIcons.Add(TEXT("sk_quick_shot"), TEXT("icon_skill_aimed_shot"));
	SkillIcons.Add(TEXT("sk_drawn_shot"), TEXT("icon_item_bow"));
	SkillIcons.Add(TEXT("sk_splitting_volley"), TEXT("icon_skill_volley"));
	SkillIcons.Add(TEXT("sk_leap_back"), TEXT("icon_skill_swift_step"));
	SkillIcons.Add(TEXT("sk_rune_bolt"), TEXT("icon_skill_rune_burst"));
	SkillIcons.Add(TEXT("sk_falling_shard"), TEXT("icon_skill_frost_shard"));
	SkillIcons.Add(TEXT("sk_rune_ring"), TEXT("icon_skill_blink"));
	SkillIcons.Add(TEXT("sk_stonehold"), TEXT("icon_skill_entangle"));
	SkillIcons.Add(TEXT("sk_dawn_spark"), TEXT("icon_skill_light_touch"));
	SkillIcons.Add(TEXT("sk_mending_light"), TEXT("icon_skill_mend"));
	SkillIcons.Add(TEXT("sk_quiet_ground"), TEXT("icon_skill_renewal"));
	SkillIcons.Add(TEXT("sk_warding_glow"), TEXT("icon_skill_ward"));
	SkillIcons.Add(TEXT("sk_twin_cut"), TEXT("icon_skill_attack"));
	SkillIcons.Add(TEXT("sk_slip_step"), TEXT("icon_skill_charge"));
	SkillIcons.Add(TEXT("sk_low_cut"), TEXT("icon_skill_cleave"));
	SkillIcons.Add(TEXT("sk_six_cuts"), TEXT("icon_skill_strike"));
	// 22 Nov 2026 (D037, the icons lane's step 4): three skills that borrowed an icon have their own.
	SkillIcons.Add(TEXT("sk_ringing_blow"), TEXT("icon_skill_ringing_blow"));
	SkillIcons.Add(TEXT("sk_drawn_shot"), TEXT("icon_skill_drawn_shot"));
	SkillIcons.Add(TEXT("sk_six_cuts"), TEXT("icon_skill_six_cuts"));
	// 3 Dec 2026 (task skills-001): the trees' ten skills and the six racial abilities borrow icons of the kit until
	// they have their own (asked of the icons' lane in the task's report). A rank or a talent shows its skill's icon.
	SkillIcons.Add(TEXT("sk_wide_sweep"), TEXT("icon_skill_cleave"));
	SkillIcons.Add(TEXT("sk_shield_toll"), TEXT("icon_skill_war_cry"));
	SkillIcons.Add(TEXT("sk_anchor_shot"), TEXT("icon_skill_entangle"));
	SkillIcons.Add(TEXT("sk_high_volley"), TEXT("icon_skill_volley"));
	SkillIcons.Add(TEXT("sk_shard_lance"), TEXT("icon_skill_lightning"));
	SkillIcons.Add(TEXT("sk_rune_step"), TEXT("icon_skill_blink"));
	SkillIcons.Add(TEXT("sk_glimmer"), TEXT("icon_skill_bandage"));
	SkillIcons.Add(TEXT("sk_first_light"), TEXT("icon_skill_renewal"));
	SkillIcons.Add(TEXT("sk_thrown_pair"), TEXT("icon_skill_aimed_shot"));
	SkillIcons.Add(TEXT("sk_turning_blades"), TEXT("icon_skill_strike"));
	SkillIcons.Add(TEXT("rc_long_stride"), TEXT("icon_skill_swift_step"));
	SkillIcons.Add(TEXT("rc_sharp_hour"), TEXT("icon_skill_keen_eye"));
	SkillIcons.Add(TEXT("rc_firm_stance"), TEXT("icon_skill_guard"));
	SkillIcons.Add(TEXT("rc_shrug_it_off"), TEXT("icon_skill_rest"));
	SkillIcons.Add(TEXT("rc_coiled_lash"), TEXT("icon_skill_cleave"));
	SkillIcons.Add(TEXT("rc_mud_coat"), TEXT("icon_skill_ward"));

	// Passive effects from races.json, separate from the racial actions above.
	SkillIcons.Add(TEXT("tr_keen_eyes"), TEXT("icon_blessing_insight"));
	SkillIcons.Add(TEXT("tr_slip_the_hold"), TEXT("icon_item_rimcutters_boots"));
	SkillIcons.Add(TEXT("tr_good_cheer"), TEXT("icon_skill_mend"));
	SkillIcons.Add(TEXT("tr_broad_back"), TEXT("icon_item_ashhorn_heart"));
	SkillIcons.Add(TEXT("tr_hard_scales"), TEXT("icon_item_wyrmscale_vest"));
	SkillIcons.Add(TEXT("tr_unhurried"), TEXT("icon_skill_renewal"));

	// Book branches use class.branch because each tree reuses the same branch IDs.
	SkillIcons.Add(TEXT("cl_knight.a"), TEXT("icon_item_eaglewall_shield"));
	SkillIcons.Add(TEXT("cl_knight.b"), TEXT("icon_skill_charge"));
	SkillIcons.Add(TEXT("tl_follow_through"), TEXT("icon_skill_attack"));
	SkillIcons.Add(TEXT("tl_unbroken"), TEXT("icon_blessing_warding"));
	SkillIcons.Add(TEXT("tl_iron_patience"), TEXT("icon_item_cragback_plate"));
	SkillIcons.Add(TEXT("tl_long_charge"), TEXT("icon_skill_swift_step"));
	SkillIcons.Add(TEXT("cl_archer.a"), TEXT("icon_item_blackgold_bow"));
	SkillIcons.Add(TEXT("cl_archer.b"), TEXT("icon_item_foresters_boots"));
	SkillIcons.Add(TEXT("tl_light_feet"), TEXT("icon_item_couriers_boots"));
	SkillIcons.Add(TEXT("tl_steady_draw"), TEXT("icon_item_foresters_gloves"));
	SkillIcons.Add(TEXT("tl_clean_line"), TEXT("icon_skill_keen_eye"));
	SkillIcons.Add(TEXT("tl_low_volley"), TEXT("icon_item_coilsnake_bow"));
	SkillIcons.Add(TEXT("cl_mage.a"), TEXT("icon_item_amethyst_root_staff"));
	SkillIcons.Add(TEXT("cl_mage.b"), TEXT("icon_skill_lightning"));
	SkillIcons.Add(TEXT("tl_scattered_chips"), TEXT("icon_item_cragheart_shard"));
	SkillIcons.Add(TEXT("tl_wide_hold"), TEXT("icon_item_green_serpent_staff"));
	SkillIcons.Add(TEXT("tl_cracking_hold"), TEXT("icon_blessing_dreamer_power"));
	SkillIcons.Add(TEXT("tl_shard_and_bolt"), TEXT("icon_item_frostbloom_staff"));
	SkillIcons.Add(TEXT("cl_mender.a"), TEXT("icon_item_lilybud_staff"));
	SkillIcons.Add(TEXT("cl_mender.b"), TEXT("icon_skill_fire_bolt"));
	SkillIcons.Add(TEXT("tl_bright_ground"), TEXT("icon_item_dawnsun_staff"));
	SkillIcons.Add(TEXT("tl_sure_hands"), TEXT("icon_item_bonesetters_gloves"));
	SkillIcons.Add(TEXT("tl_last_glow"), TEXT("icon_blessing_vigour"));
	SkillIcons.Add(TEXT("tl_slow_ground"), TEXT("icon_blessing_dreamer_haze"));
	SkillIcons.Add(TEXT("cl_skirmisher.a"), TEXT("icon_item_nightvane_boots"));
	SkillIcons.Add(TEXT("cl_skirmisher.b"), TEXT("icon_item_rippled_daggers"));
	SkillIcons.Add(TEXT("tl_from_behind"), TEXT("icon_item_nightrose_daggers"));
	SkillIcons.Add(TEXT("tl_tight_flurry"), TEXT("icon_item_hummingbird_daggers"));
	SkillIcons.Add(TEXT("tl_gone_already"), TEXT("icon_skill_blink"));
	SkillIcons.Add(TEXT("tl_keen_edges"), TEXT("icon_item_needle_daggers"));
}
