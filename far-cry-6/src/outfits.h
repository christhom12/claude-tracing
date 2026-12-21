// What the player can wear in Far Cry 6 (made by out/outfits.py): hashes of FC6's own mesh files and how many triangles their parts have.
// No data of the game: avatar.hpp reads the meshes from the player's own installation.
#pragma once
#include <cstdint>
// slot: 3 top 4 on the top 5 trousers 6 on the trousers 7 shoes 8 wrists 9 gloves 10 backpack 11 on it 20 bare skin (tells the sex); sex: 1 male 2 female 3 both
struct outfit_piece { uint64_t shown, worn; uint8_t slot, sex; uint16_t tris[6]; };   // shown: first person; worn: third person, what co-op partners see
static const outfit_piece OUTFITS[] = {
	{ 0x9a5e753f15a2cfc6ull, 0x9a5e753f15a2cfc6ull, 3, 1, { 2438 } },   // top_civ_baseball_01_m
	{ 0x14f254745db4e9b2ull, 0x14f254745db4e9b2ull, 3, 1, { 3470 } },   // top_civ_hoodie_01_m
	{ 0x14f2547452e4eb62ull, 0x14f2547452e4eb62ull, 3, 2, { 3510 } },   // top_civ_hoodie_02_f
	{ 0x14f254745db4ead2ull, 0x14f254745db4ead2ull, 3, 1, { 2466 } },   // top_civ_hoodie_03_m
	{ 0x2b0d972d2995c737ull, 0x2b0d972d2995c737ull, 3, 2, { 2286 } },   // top_civ_hoodieopen_03_f
	{ 0xea8e81eee8288ef9ull, 0xea8e81eee8288ef9ull, 3, 2, { 2682 } },   // top_civ_kdressshortfitted_01_f
	{ 0xd056d1ac8f5e11cdull, 0xd056d1ac8f5e11cdull, 3, 2, { 1777 } },   // top_civ_kdressshortfittedtank_01_f
	{ 0xe03733436d2e4b31ull, 0xe03733436d2e4b31ull, 3, 2, { 1503 } },   // top_civ_kdressshortfittedtank_01a_f
	{ 0xd056d1ac8f5e131dull, 0xd056d1ac8f5e131dull, 3, 2, { 1503 } },   // top_civ_kdressshortfittedtank_02_f
	{ 0xd05b6881cb5e11cdull, 0xd05b6881cb5e11cdull, 3, 2, { 1045 } },   // top_civ_kdressshortfittedtube_01_f
	{ 0x87eaa7c8516f51a8ull, 0x87eaa7c8516f51a8ull, 3, 2, { 3384 } },   // top_civ_kshirtclosedfittedmid_01_f
	{ 0xaff47893ee3b1ab5ull, 0xaff47893ee3b1ab5ull, 3, 2, { 2136 } },   // top_civ_kshirtlooseshort_01_f
	{ 0x11453d61f1a39454ull, 0x11453d61f1a39454ull, 3, 2, { 1764 } },   // top_civ_kshirtloosetank_01_f
	{ 0x3ae96ffc3440857full, 0x3ae96ffc3440857full, 3, 2, { 2128 } },   // top_civ_kshirtloosevneckshort_01_f
	{ 0xf15b31e1fefa6faeull, 0xf15b31e1fefa6faeull, 3, 1, { 1196 } },   // top_civ_kshirtteeintank_01_m
	{ 0x50af0f53ff93e313ull, 0x50af0f53ff93e313ull, 3, 1, { 1196 } },   // top_civ_kshirtteeintankfat_01_m
	{ 0xb6ac96b2b4df7d33ull, 0xb6ac96b2b4df7d33ull, 3, 1, { 1442 } },   // top_civ_kshirtteeshort_01_m
	{ 0x99ab1c344a941247ull, 0x99ab1c344a941247ull, 3, 1, { 1228 } },   // top_civ_kshirtteetank_01_m
	{ 0x0d29ec62f6a9dd91ull, 0x0d29ec62f6a9dd91ull, 3, 1, { 1430 } },   // top_civ_kshirtteevneckshort_01_m
	{ 0xf46553a291e1ba86ull, 0xf46553a291e1ba86ull, 3, 2, { 2514 } },   // top_civ_offshouldershirt_02_f
	{ 0x21bb1df033cdfba7ull, 0x21bb1df033cdfba7ull, 3, 2, { 3484 } },   // top_civ_shirtbuttonedcuffed_01_f
	{ 0x93ef46ef930d106dull, 0x93ef46ef930d106dull, 3, 1, { 631 } },   // top_civ_shirtshort_01_m
	{ 0x93ef46ef930d12bdull, 0x93ef46ef930d12bdull, 3, 1, { 2912 } },   // top_civ_shirtshort_02_m
	{ 0x93ef46ef930d130dull, 0x93ef46ef930d130dull, 3, 1, { 2842 } },   // top_civ_shirtshort_03_m
	{ 0x97d432bb31d8d6ccull, 0x97d432bb31d8d6ccull, 3, 1, { 3006 } },   // top_civ_shirtshortopen_01_m
	{ 0x0d3caba888c0ee6aull, 0x0d3caba888c0ee6aull, 3, 2, { 3064 } },   // top_civ_shirtsleeveless_01a_f
	{ 0x7914cc7e9f51ce65ull, 0x7914cc7e9f51ce65ull, 3, 1, { 1430 } },   // top_civ_tanktop_01_m
	{ 0x7914cc7e9001ccb5ull, 0x7914cc7e9001ccb5ull, 3, 2, { 1312 } },   // top_civ_tanktop_02_f
	{ 0x7914cc7e9001cd05ull, 0x7914cc7e9001cd05ull, 3, 2, { 1778 } },   // top_civ_tanktop_03_f
	{ 0x7914cc7e9001c8a5ull, 0x7914cc7e9001c8a5ull, 3, 2, { 1546 } },   // top_civ_tanktop_05_f
	{ 0x832a4f5a997ae5ccull, 0x832a4f5a997ae5ccull, 3, 1, { 2904 } },   // top_civ_vestconstruction_01_m
	{ 0x557a6d484c0c625full, 0x557a6d484c0c625full, 3, 1, { 4112 } },   // top_dlc_ghost_02_m
	{ 0x8b446baa4e9a8fdcull, 0x8b446baa4e9a8fdcull, 3, 2, { 3349 } },   // top_dlc_ghost_coat_01_f
	{ 0x387fcb7015ecebf1ull, 0x387fcb7015ecebf1ull, 3, 1, { 3420 } },   // top_dlc_ghost_kshirt_01_m
	{ 0x9b6fd34f6a48a139ull, 0x9b6fd34f6a48a139ull, 3, 3, { 2742 } },   // top_ene_specialforcesflamer_01_m
	{ 0x22ab09d0aca53d3dull, 0x22ab09d0aca53d3dull, 3, 1, { 2280 } },   // top_gue_average_25_m
	{ 0x8ceff19add4d2658ull, 0x8ceff19add4d2658ull, 3, 2, { 2136 } },   // top_gue_shirt_02_f
	{ 0x8ceff19add4d23f8ull, 0x8ceff19add4d23f8ull, 3, 2, { 1784 } },   // top_gue_shirt_04_f
	{ 0x8ceff19add4d2248ull, 0x8ceff19add4d2248ull, 3, 2, { 2136 } },   // top_gue_shirt_05_f
	{ 0x8ceff19add4d2098ull, 0x8ceff19add4d2098ull, 3, 2, { 2559 } },   // top_gue_shirt_06_f
	{ 0x8ceff19ad21d2098ull, 0x8ceff19ad21d2098ull, 3, 1, { 2408, 364 } },   // top_gue_shirt_06_m
	{ 0x8ceff19ad21d2128ull, 0x8ceff19ad21d2128ull, 3, 1, { 2280 } },   // top_gue_shirt_07_m
	{ 0x8ceff19add4d28b8ull, 0x8ceff19add4d28b8ull, 3, 2, { 1503 } },   // top_gue_shirt_08_f
	{ 0x8ceff19ad21d28b8ull, 0x8ceff19ad21d28b8ull, 3, 1, { 1952 } },   // top_gue_shirt_08_m
	{ 0x79eff19add4d2539ull, 0x79eff19add4d2539ull, 3, 2, { 3861, 879 } },   // top_gue_shirt_10_f
	{ 0x79eff19ad21d2539ull, 0x79eff19ad21d2539ull, 3, 1, { 2280 } },   // top_gue_shirt_10_m
	{ 0x79eff19add4d2659ull, 0x79eff19add4d2659ull, 3, 2, { 1680 } },   // top_gue_shirt_12_f
	{ 0x79eff19add4d27e9ull, 0x79eff19add4d27e9ull, 3, 2, { 1505 } },   // top_gue_shirt_13_f
	{ 0x79eff19ad21d27e9ull, 0x79eff19ad21d27e9ull, 3, 1, { 3410 } },   // top_gue_shirt_13_m
	{ 0x79eff19ad21d23f9ull, 0x79eff19ad21d23f9ull, 3, 1, { 1952 } },   // top_gue_shirt_14_m
	{ 0x79eff19ad21d2249ull, 0x79eff19ad21d2249ull, 3, 1, { 2438 } },   // top_gue_shirt_15_m
	{ 0x79eff19add4d2099ull, 0x79eff19add4d2099ull, 3, 2, { 2136 } },   // top_gue_shirt_16_f
	{ 0x79eff19ad21d2099ull, 0x79eff19ad21d2099ull, 3, 1, { 2952 } },   // top_gue_shirt_16_m
	{ 0x4eca0005605d241eull, 0x4eca0005605d241eull, 3, 2, { 5103 } },   // top_plr_acaltair_01_f
	{ 0x4eca00056f0d241eull, 0x4eca00056f0d241eull, 3, 1, { 5103 } },   // top_plr_acaltair_01_m
	{ 0x710511d50a2b3ebcull, 0x710511d50a2b3ebcull, 3, 2, { 2394, 44 } },   // top_plr_baseballarmorammobelt_01_f
	{ 0x710511d5057b3ebcull, 0x710511d5057b3ebcull, 3, 1, { 2732 } },   // top_plr_baseballarmorammobelt_01_m
	{ 0xbbcdd20f55dc7dccull, 0xbbcdd20f55dc7dccull, 3, 1, { 7029 } },   // top_plr_baseballopen_01_echo_m
	{ 0x1cf727ca6869e277ull, 0x1cf727ca6869e277ull, 3, 3, { 7029 } },   // top_plr_baseballopen_01_m
	{ 0x65af57d04eec2918ull, 0x65af57d04eec2918ull, 3, 2, { 4610, 150 } },   // top_plr_blazeropen_01_f
	{ 0x65af57d041bc2918ull, 0x65af57d041bc2918ull, 3, 1, { 6258 } },   // top_plr_blazeropen_01_m
	{ 0xae56a824de39b677ull, 0xae56a824de39b677ull, 3, 2, { 2666 } },   // top_plr_caveira_01_f
	{ 0xae56a824d169b677ull, 0xae56a824d169b677ull, 3, 1, { 2670 } },   // top_plr_caveira_01_m
	{ 0xae11663eb1a0361aull, 0xae11663eb1a0361aull, 3, 2, { 6814 } },   // top_plr_char063_01_f
	{ 0xae11663ebef0361aull, 0xae11663ebef0361aull, 3, 1, { 6808 } },   // top_plr_char063_01_m
	{ 0xae13ebaa99a0361aull, 0xae13ebaa99a0361aull, 3, 2, { 8173 } },   // top_plr_char801_01_f
	{ 0xae13ebaa96f0361aull, 0xae13ebaa96f0361aull, 3, 1, { 8175 } },   // top_plr_char801_01_m
	{ 0xae1024aa99a0361aull, 0xae1024aa99a0361aull, 3, 2, { 3362, 252 } },   // top_plr_char802_01_f
	{ 0xae1024aa96f0361aull, 0xae1024aa96f0361aull, 3, 1, { 3374, 252 } },   // top_plr_char802_01_m
	{ 0xeac5199a8d0d860eull, 0xeac5199a8d0d860eull, 3, 2, { 3362, 820, 252 } },   // top_plr_char802missionreward_01_f
	{ 0xeac5199a825d860eull, 0xeac5199a825d860eull, 3, 1, { 3374, 252 } },   // top_plr_char802missionreward_01_m
	{ 0xdc39c7e2ff5f2573ull, 0xdc39c7e2ff5f2573ull, 3, 2, { 2136 } },   // top_plr_chestgear_02_f
	{ 0xdc39c7e2f00f2573ull, 0xdc39c7e2f00f2573ull, 3, 1, { 1784 } },   // top_plr_chestgear_02_m
	{ 0x0b7cd8dfedde01ddull, 0x0b7cd8dfedde01ddull, 3, 2, { 5727, 370 } },   // top_plr_chromatic_01_f
	{ 0x0b7cd8dfe28e01ddull, 0x0b7cd8dfe28e01ddull, 3, 1, { 6048, 350 } },   // top_plr_chromatic_01_m
	{ 0x490c409c464d749aull, 0x490c409c464d749aull, 3, 2, { 5557 } },   // top_plr_clown_01_f
	{ 0x490c409c491d749aull, 0x490c409c491d749aull, 3, 1, { 5557 } },   // top_plr_clown_01_m
	{ 0x5f299a4676d46020ull, 0x5f299a4676d46020ull, 3, 2, { 3688 } },   // top_plr_conqueror_01_f
	{ 0x5f299a4679846020ull, 0x5f299a4679846020ull, 3, 1, { 3563 } },   // top_plr_conqueror_01_m
	{ 0x62322af73bd09622ull, 0x62322af73bd09622ull, 3, 2, { 2340 } },   // top_plr_crocodileset_01_f
	{ 0x62322af734809622ull, 0x62322af734809622ull, 3, 1, { 2327 } },   // top_plr_crocodileset_01_m
	{ 0x490c959e1c85cecaull, 0x490c959e1c85cecaull, 3, 2, { 6102 } },   // top_plr_deputysherif_01_f
	{ 0x490c959e13d5cecaull, 0x490c959e13d5cecaull, 3, 1, { 6102 } },   // top_plr_deputysherif_01_m
	{ 0xdf7725d218acebfaull, 0xdf7725d218acebfaull, 3, 2, { 5234 } },   // top_plr_deputyshirt_01_f
	{ 0xdf7725d217fcebfaull, 0xdf7725d217fcebfaull, 3, 1, { 5062 } },   // top_plr_deputyshirt_01_m
	{ 0xd262d512ff51d206ull, 0xd262d512ff51d206ull, 3, 2, { 4492 } },   // top_plr_electric_01_f
	{ 0xd262d512f001d206ull, 0xd262d512f001d206ull, 3, 1, { 4516 } },   // top_plr_electric_01_m
	{ 0x9d7b044574508d34ull, 0x9d7b044574508d34ull, 3, 2, { 4372 } },   // top_plr_faisety2_01_f
	{ 0x9d7b04457b008d34ull, 0x9d7b04457b008d34ull, 3, 1, { 4370 } },   // top_plr_faisety2_01_m
	{ 0x63241616c75dbbbcull, 0x63241616c75dbbbcull, 3, 2, { 3240 } },   // top_plr_firefighter_01_f
	{ 0x63241616c80dbbbcull, 0x63241616c80dbbbcull, 3, 1, { 3240 } },   // top_plr_firefighter_01_m
	{ 0x3ada0ccabff9527dull, 0x3ada0ccabff9527dull, 3, 2, { 4962 } },   // top_plr_guerrillamil_01_f
	{ 0x3ada0ccab0a9527dull, 0x3ada0ccab0a9527dull, 3, 1, { 4916 } },   // top_plr_guerrillamil_01_m
	{ 0xf410ac755d0a494eull, 0xf410ac755d0a494eull, 3, 2, { 2128 } },   // top_plr_hoodiesleevelessstrapknives_01_f
	{ 0xf410ac75525a494eull, 0xf410ac75525a494eull, 3, 1, { 2096 } },   // top_plr_hoodiesleevelessstrapknives_01_m
	{ 0xcf4cca553c176fb9ull, 0xcf4cca553c176fb9ull, 3, 2, { 3510 } },   // top_plr_hoodiestrapspouches_01_f
	{ 0xcf4cca5533476fb9ull, 0xcf4cca5533476fb9ull, 3, 1, { 3494 } },   // top_plr_hoodiestrapspouches_01_m
	{ 0x738dda75a18fe233ull, 0x738dda75a18fe233ull, 3, 2, { 6703 } },   // top_plr_jackethoodiepouch_01_f
	{ 0x738dda75aedfe233ull, 0x738dda75aedfe233ull, 3, 1, { 6708 } },   // top_plr_jackethoodiepouch_01_m
	{ 0x7393a0f9673b2d33ull, 0x7393a0f9673b2d33ull, 3, 2, { 4627 } },   // top_plr_jackethoodiestrap_01_f
	{ 0x7393a0f9686b2d33ull, 0x7393a0f9686b2d33ull, 3, 1, { 4625 } },   // top_plr_jackethoodiestrap_01_m
	{ 0x55dcdd999f0af779ull, 0x55dcdd999f0af779ull, 3, 2, { 4130 } },   // top_plr_jacketpaddedtools_01_f
	{ 0x55dcdd99905af779ull, 0x55dcdd99905af779ull, 3, 1, { 4062 } },   // top_plr_jacketpaddedtools_01_m
	{ 0x2f7d54f32d675ad0ull, 0x2f7d54f32d675ad0ull, 3, 2, { 2298 } },   // top_plr_jackettatteredvest_01_f
	{ 0x2f7d54f322375ad0ull, 0x2f7d54f322375ad0ull, 3, 1, { 2283 } },   // top_plr_jackettatteredvest_01_m
	{ 0x2f7d54f32d675800ull, 0x2f7d54f32d675800ull, 3, 2, { 2298 } },   // top_plr_jackettatteredvest_02_f
	{ 0x2f7d54f322375800ull, 0x2f7d54f322375800ull, 3, 1, { 2327 } },   // top_plr_jackettatteredvest_02_m
	{ 0x7a7d35e5d0d6b70dull, 0x7a7d35e5d0d6b70dull, 3, 2, { 4994 } },   // top_plr_jacketvest_01_f
	{ 0x7a7d35e5df86b70dull, 0x7a7d35e5df86b70dull, 3, 1, { 4994 } },   // top_plr_jacketvest_01_m
	{ 0x44eb154af034bff5ull, 0x44eb154af034bff5ull, 3, 2, { 5492 } },   // top_plr_journalist_01_f
	{ 0x44eb154aff64bff5ull, 0x44eb154aff64bff5ull, 3, 1, { 5492 } },   // top_plr_journalist_01_m
	{ 0x366deb518b94fbcfull, 0x366deb518b94fbcfull, 3, 2, { 3384 } },   // top_plr_journalistoutfit_01_f
	{ 0x366deb5184c4fbcfull, 0x366deb5184c4fbcfull, 3, 1, { 3384 } },   // top_plr_journalistoutfit_01_m
	{ 0xc3b05d7096e32cbaull, 0xc3b05d7096e32cbaull, 3, 2, { 5761 } },   // top_plr_kingncountry_01_f
	{ 0xc3b05d7099b32cbaull, 0xc3b05d7099b32cbaull, 3, 1, { 5767 } },   // top_plr_kingncountry_01_m
	{ 0x94aa6616387c14b0ull, 0x94aa6616387c14b0ull, 3, 1, { 1402 } },   // top_plr_kshirtteeloosetank_01_m
	{ 0x606ab5a8fd92ab6eull, 0x606ab5a8fd92ab6eull, 3, 2, { 286, 40 } },   // top_plr_lifeguard_01_f
	{ 0x606ab5a8f2c2ab6eull, 0x606ab5a8f2c2ab6eull, 3, 1, { 238, 34 } },   // top_plr_lifeguard_01_m
	{ 0x4910a45d312d879aull, 0x4910a45d312d879aull, 3, 2, { 3497, 3036 } },   // top_plr_lpset_01_f
	{ 0x4910a45d3e7d879aull, 0x4910a45d3e7d879aull, 3, 1, { 3405, 2676 } },   // top_plr_lpset_01_m
	{ 0x13993bcba1c05be3ull, 0x13993bcba1c05be3ull, 3, 2, { 2646 } },   // top_plr_marine_01_f
	{ 0x13993bcbae905be3ull, 0x13993bcbae905be3ull, 3, 1, { 2630 } },   // top_plr_marine_01_m
	{ 0xdf442a698823290eull, 0xdf442a698823290eull, 3, 2, { 5594 } },   // top_plr_motherland_01_f
	{ 0xdf442a698773290eull, 0xdf442a698773290eull, 3, 1, { 5594 } },   // top_plr_motherland_01_m
	{ 0x93e83c2872963797ull, 0x93e83c2872963797ull, 3, 2, { 5418 } },   // top_plr_navyseal_01_f
	{ 0x93e83c287dc63797ull, 0x93e83c287dc63797ull, 3, 1, { 5418 } },   // top_plr_navyseal_01_m
	{ 0x32696a43e2f795c1ull, 0x32696a43e2f795c1ull, 3, 2, { 5084 } },   // top_plr_offworld_01_f
	{ 0x32696a43eda795c1ull, 0x32696a43eda795c1ull, 3, 1, { 5088 } },   // top_plr_offworld_01_m
	{ 0x8806a86ef4f56201ull, 0x8806a86ef4f56201ull, 3, 2, { 6421 } },   // top_plr_oldwest_01_f
	{ 0x8806a86efba56201ull, 0x8806a86efba56201ull, 3, 1, { 6301 } },   // top_plr_oldwest_01_m
	{ 0x44caedf35adab58aull, 0x44caedf35adab58aull, 3, 2, { 2136 } },   // top_plr_partnership_01_f
	{ 0x44caedf3558ab58aull, 0x44caedf3558ab58aull, 3, 1, { 2280 } },   // top_plr_partnership_01_m
	{ 0x44caedf35adab75aull, 0x44caedf35adab75aull, 3, 2, { 2136 } },   // top_plr_partnership_02_f
	{ 0x44caedf3558ab75aull, 0x44caedf3558ab75aull, 3, 1, { 1442 } },   // top_plr_partnership_02_m
	{ 0x02ab2d72ff43c37bull, 0x02ab2d72ff43c37bull, 3, 2, { 5022 } },   // top_plr_pegangear_01_f
	{ 0x02ab2d72f013c37bull, 0x02ab2d72f013c37bull, 3, 1, { 5022 } },   // top_plr_pegangear_01_m
	{ 0x1399273389ca69caull, 0x1399273389ca69caull, 3, 2, { 5666 } },   // top_plr_pirate_01_f
	{ 0x13992733869a69caull, 0x13992733869a69caull, 3, 1, { 5684 } },   // top_plr_pirate_01_m
	{ 0xc9cff05acaa02bb3ull, 0xc9cff05acaa02bb3ull, 3, 2, { 4862, 3203 } },   // top_plr_punkirajacket_01_f
	{ 0xc9cff05ac5f02bb3ull, 0xc9cff05ac5f02bb3ull, 3, 1, { 4838 } },   // top_plr_punkirajacket_01_m
	{ 0x9a309f2bf6f3c648ull, 0x9a309f2bf6f3c648ull, 3, 2, { 3166 } },   // top_plr_redrover_01_f
	{ 0x9a309f2bf9a3c648ull, 0x9a309f2bf9a3c648ull, 3, 1, { 3166 } },   // top_plr_redrover_01_m
	{ 0xb236b0c547aa0576ull, 0xb236b0c547aa0576ull, 3, 2, { 8047 } },   // top_plr_rexcolt_01_f
	{ 0xb236b0c548fa0576ull, 0xb236b0c548fa0576ull, 3, 1, { 8065 } },   // top_plr_rexcolt_01_m
	{ 0x099046ed41182a81ull, 0x099046ed41182a81ull, 3, 2, { 4696, 3213 } },   // top_plr_seedgearset_01_f
	{ 0x099046ed4e482a81ull, 0x099046ed4e482a81ull, 3, 1, { 4696, 3213 } },   // top_plr_seedgearset_01_m
	{ 0x9dad44d7f6d1926eull, 0x9dad44d7f6d1926eull, 3, 2, { 72 } },   // top_plr_shirtarmoredvest_01_f
	{ 0x9dad44d7f981926eull, 0x9dad44d7f981926eull, 3, 1, { 1909 } },   // top_plr_shirtarmoredvest_01_m
	{ 0x74386361fa548e30ull, 0x74386361fa548e30ull, 3, 1, { 1402 } },   // top_plr_shirtteeloosetank_01_m
	{ 0xf3ee989c5d6e16f7ull, 0xf3ee989c5d6e16f7ull, 3, 2, { 3542 } },   // top_plr_shirtteeunderlong_01_f
	{ 0xf3ee989c523e16f7ull, 0xf3ee989c523e16f7ull, 3, 1, { 3788 } },   // top_plr_shirtteeunderlong_01_m
	{ 0xe66c7efe34751643ull, 0xe66c7efe34751643ull, 3, 2, { 3246, 2915 } },   // top_plr_shirtvestfishing_01_f
	{ 0xe66c7efe3b251643ull, 0xe66c7efe3b251643ull, 3, 1, { 3170, 2990 } },   // top_plr_shirtvestfishing_01_m
	{ 0x16cc7efe2f032422ull, 0x16cc7efe2f032422ull, 3, 2, { 4266, 1593 } },   // top_plr_shirtvesthunting_01_f
	{ 0x16cc7efe20532422ull, 0x16cc7efe20532422ull, 3, 1, { 4266, 1593 } },   // top_plr_shirtvesthunting_01_m
	{ 0xb68bfbdd1594d624ull, 0xb68bfbdd1594d624ull, 3, 2, { 3719, 1085 } },   // top_plr_shirtvestoutcast_01_f
	{ 0xb68bfbdd1ac4d624ull, 0xb68bfbdd1ac4d624ull, 3, 1, { 3727, 1221 } },   // top_plr_shirtvestoutcast_01_m
	{ 0xcabd396a142ad149ull, 0xcabd396a142ad149ull, 3, 2, { 3421, 2726 } },   // top_plr_shirtvestteeth_01_f
	{ 0xcabd396a1b7ad149ull, 0xcabd396a1b7ad149ull, 3, 1, { 72 } },   // top_plr_shirtvestteeth_01_m
	{ 0x57aa5e13b1b4d78eull, 0x57aa5e13b1b4d78eull, 3, 2, { 5336 } },   // top_plr_shirtwaistcoat_01_f
	{ 0x57aa5e13bee4d78eull, 0x57aa5e13bee4d78eull, 3, 1, { 5358 } },   // top_plr_shirtwaistcoat_01_m
	{ 0x8936e5baae56529dull, 0x8936e5baae56529dull, 3, 2, { 182 } },   // top_plr_stealthsuit_01_f
	{ 0x8936e5baa106529dull, 0x8936e5baa106529dull, 3, 1, { 182 } },   // top_plr_stealthsuit_01_m
	{ 0xd946b247e37f6962ull, 0xd946b247e37f6962ull, 3, 2, { 3516 } },   // top_plr_student_01_f
	{ 0xd946b247ec2f6962ull, 0xd946b247ec2f6962ull, 3, 1, { 3516 } },   // top_plr_student_01_m
	{ 0xf2af1f33442f24acull, 0xf2af1f33442f24acull, 3, 2, { 1350 } },   // top_plr_tankarmorpouchpad_01_f
	{ 0xf2af1f334b7f24acull, 0xf2af1f334b7f24acull, 3, 1, { 1128 } },   // top_plr_tankarmorpouchpad_01_m
	{ 0x139c27639460dbdeull, 0x139c27639460dbdeull, 3, 2, { 2124 } },   // top_plr_triada_01_f
	{ 0x139c27639b30dbdeull, 0x139c27639b30dbdeull, 3, 1, { 2092 } },   // top_plr_triada_01_m
	{ 0xd0c978bd9901fbf5ull, 0xd0c978bd9901fbf5ull, 3, 2, { 2253, 129 } },   // top_plr_uplayteeshirt_01_f
	{ 0xd0c978bd9651fbf5ull, 0xd0c978bd9651fbf5ull, 3, 1, { 2246, 136 } },   // top_plr_uplayteeshirt_01_m
	{ 0x11207c4637a82a81ull, 0x11207c4637a82a81ull, 3, 2, { 5446, 1572 } },   // top_plr_vaasgearset_01_f
	{ 0x11207c4638f82a81ull, 0x11207c4638f82a81ull, 3, 1, { 5422, 1566 } },   // top_plr_vaasgearset_01_m
	{ 0x9d477c1e4c424ac3ull, 0x9d477c1e4c424ac3ull, 3, 2, { 4714 } },   // top_plr_vestammo_01_f
	{ 0x9d477c1e43124ac3ull, 0x9d477c1e43124ac3ull, 3, 1, { 4722 } },   // top_plr_vestammo_01_m
	{ 0x55664f814399e892ull, 0x55664f814399e892ull, 3, 2, { 705 } },   // top_plr_vestbandolierwalkie_01_f
	{ 0x55664f814cc9e892ull, 0x55664f814cc9e892ull, 3, 1, { 4998 } },   // top_plr_vestbandolierwalkie_01_m
	{ 0xdc0fa453c3ca2716ull, 0xdc0fa453c3ca2716ull, 3, 2, { 4436 } },   // top_plr_vestpouchscissors_02_f
	{ 0xdc0fa453cc9a2716ull, 0xdc0fa453cc9a2716ull, 3, 1, { 4436 } },   // top_plr_vestpouchscissors_02_m
	{ 0x191b456ccf9c6f5aull, 0x191b456ccf9c6f5aull, 3, 2, { 2942, 658, 222 } },   // top_plr_watchdoggranny_01_f
	{ 0x191b456cc0cc6f5aull, 0x191b456cc0cc6f5aull, 3, 1, { 132 } },   // top_plr_watchdoggranny_01_m
	{ 0xd585184b3252bbfaull, 0xd585184b3252bbfaull, 3, 2, { 2808 } },   // top_plr_wolf_01_f
	{ 0xd585184b3d02bbfaull, 0xd585184b3d02bbfaull, 3, 1, { 2808 } },   // top_plr_wolf_01_m
	{ 0xae07f951e840361aull, 0xae07f951e840361aull, 3, 1, { 2208 } },   // top_uni_char055_01_m
	{ 0xae07fd05fc40361aull, 0xae07fd05fc40361aull, 3, 1, { 5696 } },   // top_uni_char405_01_m
	{ 0x3462fda4dd7c7481ull, 0x3462fda4dd7c7481ull, 4, 1, { 1008 } },   // topa_civ_cockfighter_01_m
	{ 0xc4642d9281f999abull, 0xc4642d9281f999abull, 4, 2, { 996 } },   // topa_civ_triadaaccessories_01_f
	{ 0xc4642d928ea999abull, 0xc4642d928ea999abull, 4, 1, { 5737 } },   // topa_civ_triadaaccessories_01_m
	{ 0xc4642d9281f99b7bull, 0xc4642d9281f99b7bull, 4, 2, { 820 } },   // topa_civ_triadaaccessories_02_f
	{ 0xc4642d928ea99b7bull, 0xc4642d928ea99b7bull, 4, 1, { 5452 } },   // topa_civ_triadaaccessories_02_m
	{ 0xc4642d9281f99acbull, 0xc4642d9281f99acbull, 4, 2, { 6150 } },   // topa_civ_triadaaccessories_03_f
	{ 0xc4642d928ea99acbull, 0xc4642d928ea99acbull, 4, 1, { 2052 } },   // topa_civ_triadaaccessories_03_m
	{ 0x4a2cd7737587d0e7ull, 0x4a2cd7737587d0e7ull, 4, 3, { 3058, 1701, 810, 104 } },   // topa_ene_specialforcesassaulter_01_m
	{ 0xee5d5cba2f146cc7ull, 0xee5d5cba2f146cc7ull, 4, 2, { 2080 } },   // topa_gue_142_01_f
	{ 0x0397110b112b8835ull, 0x0397110b112b8835ull, 4, 2, { 5765, 836, 172 } },   // topa_gue_accessories_05_f
	{ 0x0397110b1e7b8b55ull, 0x0397110b1e7b8b55ull, 4, 1, { 1608 } },   // topa_gue_accessories_07_m
	{ 0x0397110b1e7b82c5ull, 0x0397110b1e7b82c5ull, 4, 1, { 1356 } },   // topa_gue_accessories_08_m
	{ 0xf697110b112b8f44ull, 0xf697110b112b8f44ull, 4, 2, { 2886, 358 } },   // topa_gue_accessories_10_f
	{ 0xf697110b1e7b8c24ull, 0xf697110b1e7b8c24ull, 4, 1, { 836 } },   // topa_gue_accessories_12_m
	{ 0xf697110b112b8d94ull, 0xf697110b112b8d94ull, 4, 2, { 6726, 836, 280, 172 } },   // topa_gue_accessories_13_f
	{ 0xf697110b1e7b8d94ull, 0xf697110b1e7b8d94ull, 4, 1, { 6387 } },   // topa_gue_accessories_13_m
	{ 0xf697110b1e7b8984ull, 0xf697110b1e7b8984ull, 4, 1, { 9467 } },   // topa_gue_accessories_14_m
	{ 0xf697110b1e7b8834ull, 0xf697110b1e7b8834ull, 4, 1, { 6786 } },   // topa_gue_accessories_15_m
	{ 0xf697110b112b8ae4ull, 0xf697110b112b8ae4ull, 4, 2, { 9896, 3272 } },   // topa_gue_accessories_16_f
	{ 0xf697110b1e7b8ae4ull, 0xf697110b1e7b8ae4ull, 4, 1, { 5396, 290 } },   // topa_gue_accessories_16_m
	{ 0xf697110b112b82c4ull, 0xf697110b112b82c4ull, 4, 2, { 3544, 2476 } },   // topa_gue_accessories_18_f
	{ 0x915d29e7a3e1f651ull, 0x915d29e7a3e1f651ull, 4, 2, { 7913, 114 } },   // topa_gue_accessoriesnoarmband_02_f
	{ 0x915d29e7a3e1f3f1ull, 0x915d29e7a3e1f3f1ull, 4, 2, { 7940 } },   // topa_gue_accessoriesnoarmband_04_f
	{ 0xf60078f127deba46ull, 0xf60078f127deba46ull, 4, 2, { 6397 } },   // topa_gue_acessories_22_f
	{ 0xf60078f127debfe6ull, 0xf60078f127debfe6ull, 4, 2, { 4717, 520 } },   // topa_gue_acessories_24_f
	{ 0xf60078f127debe56ull, 0xf60078f127debe56ull, 4, 2, { 2454, 2278 } },   // topa_gue_acessories_25_f
	{ 0xf60078f1288ebe56ull, 0xf60078f1288ebe56ull, 4, 1, { 5726, 1312, 1074 } },   // topa_gue_acessories_25_m
	{ 0xb8bbfe3fbdf52487ull, 0xb8bbfe3fbdf52487ull, 4, 1, { 5726 } },   // topa_gue_shirt_02_m
	{ 0xb8bbfe3fb2a52537ull, 0xb8bbfe3fb2a52537ull, 4, 2, { 888 } },   // topa_gue_shirt_03_f
	{ 0xb8bbfe3fb2a52247ull, 0xb8bbfe3fb2a52247ull, 4, 2, { 8195, 654, 172 } },   // topa_gue_shirt_06_f
	{ 0xb8bbfe3fbdf52247ull, 0xb8bbfe3fbdf52247ull, 4, 1, { 1254 } },   // topa_gue_shirt_06_m
	{ 0xb8bbfe3fbdf52bd7ull, 0xb8bbfe3fbdf52bd7ull, 4, 1, { 6067 } },   // topa_gue_shirt_09_m
	{ 0x4dbbfe3fbdf527e6ull, 0x4dbbfe3fbdf527e6ull, 4, 1, { 6208, 654 } },   // topa_gue_shirt_10_m
	{ 0x4dbbfe3fbdf52536ull, 0x4dbbfe3fbdf52536ull, 4, 1, { 1740, 914 } },   // topa_gue_shirt_13_m
	{ 0xe2bbfe3fbdf52534ull, 0xe2bbfe3fbdf52534ull, 4, 1, { 4552 } },   // topa_gue_shirt_23_m
	{ 0xc10d442c179df442ull, 0xc10d442c179df442ull, 4, 1, { 2752, 922 } },   // topa_gue_shirtnoarmband_01_m
	{ 0xc10d442c179df692ull, 0xc10d442c179df692ull, 4, 1, { 5726 } },   // topa_gue_shirtnoarmband_02_m
	{ 0xc10d442c179df052ull, 0xc10d442c179df052ull, 4, 1, { 4744 } },   // topa_gue_shirtnoarmband_06_m
	{ 0xc10d442c18cdf872ull, 0xc10d442c18cdf872ull, 4, 2, { 9132, 786 } },   // topa_gue_shirtnoarmband_08_f
	{ 0xc10d442c179df9c2ull, 0xc10d442c179df9c2ull, 4, 1, { 6067 } },   // topa_gue_shirtnoarmband_09_m
	{ 0x340d442c179df5f3ull, 0x340d442c179df5f3ull, 4, 1, { 6208 } },   // topa_gue_shirtnoarmband_10_m
	{ 0xc149c6a134528171ull, 0xc149c6a134528171ull, 4, 2, { 5781 } },   // topa_plr_acaltair_01_f
	{ 0xc149c6a13b028171ull, 0xc149c6a13b028171ull, 4, 1, { 5781 } },   // topa_plr_acaltair_01_m
	{ 0x107119a80ee974ddull, 0x107119a80ee974ddull, 4, 2, { 3892, 736 } },   // topa_plr_baseballarmorammobelt_01_f
	{ 0x107119a801b974ddull, 0x107119a801b974ddull, 4, 1, { 3908, 736 } },   // topa_plr_baseballarmorammobelt_01_m
	{ 0x8f0f986e1d6db4b5ull, 0x8f0f986e1d6db4b5ull, 4, 1, { 1152 } },   // topa_plr_baseballopen_01_echo_m
	{ 0x6d3e5ee977ea24d3ull, 0x6d3e5ee977ea24d3ull, 4, 3, { 654 } },   // topa_plr_baseballopen_01_m
	{ 0x8c8c485388487d17ull, 0x8c8c485388487d17ull, 4, 2, { 400 } },   // topa_plr_blazeropen_01_f
	{ 0x8c8c485387187d17ull, 0x8c8c485387187d17ull, 4, 1, { 368 } },   // topa_plr_blazeropen_01_m
	{ 0xad900c70d19cd99full, 0xad900c70d19cd99full, 4, 2, { 9402 } },   // topa_plr_caveira_01_f
	{ 0xad900c70deccd99full, 0xad900c70deccd99full, 4, 1, { 9402 } },   // topa_plr_caveira_01_m
	{ 0xadd54ffe960559f2ull, 0xadd54ffe960559f2ull, 4, 2, { 820 } },   // topa_plr_char801_01_f
	{ 0xadd54ffe995559f2ull, 0xadd54ffe995559f2ull, 4, 1, { 856 } },   // topa_plr_char801_01_m
	{ 0x58635b19498a0e78ull, 0x58635b19498a0e78ull, 4, 2, { 511 } },   // topa_plr_chromatic_01_f
	{ 0x58635b1946da0e78ull, 0x58635b1946da0e78ull, 4, 1, { 508 } },   // topa_plr_chromatic_01_m
	{ 0x7d584f3929a57645ull, 0x7d584f3929a57645ull, 4, 2, { 5430 } },   // topa_plr_clown_01_f
	{ 0x7d584f3926f57645ull, 0x7d584f3926f57645ull, 4, 1, { 5430 } },   // topa_plr_clown_01_m
	{ 0x13fb53d424535086ull, 0x13fb53d424535086ull, 4, 2, { 7685, 459 } },   // topa_plr_crocodileset_01_f
	{ 0x13fb53d42b035086ull, 0x13fb53d42b035086ull, 4, 1, { 8194 } },   // topa_plr_crocodileset_01_m
	{ 0x6693ca4c359fcfd0ull, 0x6693ca4c359fcfd0ull, 4, 2, { 2322 } },   // topa_plr_dinosaurset_01_f
	{ 0x6693ca4c3acfcfd0ull, 0x6693ca4c3acfcfd0ull, 4, 1, { 2322, 654 } },   // topa_plr_dinosaurset_01_m
	{ 0x5de113b6ab5e7769ull, 0x5de113b6ab5e7769ull, 4, 2, { 7010 } },   // topa_plr_electric_01_f
	{ 0x5de113b6a40e7769ull, 0x5de113b6a40e7769ull, 4, 1, { 7015 } },   // topa_plr_electric_01_m
	{ 0x4b1375e9a07a94d9ull, 0x4b1375e9a07a94d9ull, 4, 2, { 5535 } },   // topa_plr_guerrillamil_01_f
	{ 0x4b1375e9af2a94d9ull, 0x4b1375e9af2a94d9ull, 4, 1, { 5551 } },   // topa_plr_guerrillamil_01_m
	{ 0xf9db5a025fb1983aull, 0xf9db5a025fb1983aull, 4, 2, { 4988 } },   // topa_plr_hoodiesleevelessstrapknives_01_f
	{ 0xf9db5a0250e1983aull, 0xf9db5a0250e1983aull, 4, 1, { 4984 } },   // topa_plr_hoodiesleevelessstrapknives_01_m
	{ 0x7731ce9776762708ull, 0x7731ce9776762708ull, 4, 2, { 5533, 601 } },   // topa_plr_hoodiestrapspouches_01_f
	{ 0x7731ce9779262708ull, 0x7731ce9779262708ull, 4, 1, { 5533, 601 } },   // topa_plr_hoodiestrapspouches_01_m
	{ 0x474f9014e93e2b4aull, 0x474f9014e93e2b4aull, 4, 2, { 4388, 601 } },   // topa_plr_jackethoodiepouch_01_f
	{ 0x474f9014e66e2b4aull, 0x474f9014e66e2b4aull, 4, 1, { 4388, 601 } },   // topa_plr_jackethoodiepouch_01_m
	{ 0x4751ea982f8ae44aull, 0x4751ea982f8ae44aull, 4, 2, { 3733 } },   // topa_plr_jackethoodiestrap_01_f
	{ 0x4751ea9820dae44aull, 0x4751ea9820dae44aull, 4, 1, { 3733 } },   // topa_plr_jackethoodiestrap_01_m
	{ 0x611e97f8d7bb3e00ull, 0x611e97f8d7bb3e00ull, 4, 2, { 5834 } },   // topa_plr_jacketpaddedtools_01_f
	{ 0x611e97f8d8eb3e00ull, 0x611e97f8d8eb3e00ull, 4, 1, { 5834 } },   // topa_plr_jacketpaddedtools_01_m
	{ 0x627996b94c2feb19ull, 0x627996b94c2feb19ull, 4, 2, { 7685, 459 } },   // topa_plr_jackettatteredvest_01_f
	{ 0x627996b9437feb19ull, 0x627996b9437feb19ull, 4, 1, { 7735, 459 } },   // topa_plr_jackettatteredvest_01_m
	{ 0x627996b94c2fe9c9ull, 0x627996b94c2fe9c9ull, 4, 2, { 7545 } },   // topa_plr_jackettatteredvest_02_f
	{ 0x627996b9437fe9c9ull, 0x627996b9437fe9c9ull, 4, 1, { 7595 } },   // topa_plr_jackettatteredvest_02_m
	{ 0x935e2a661672e302ull, 0x935e2a661672e302ull, 4, 2, { 5485 } },   // topa_plr_jacketvest_01_f
	{ 0x935e2a661922e302ull, 0x935e2a661922e302ull, 4, 1, { 5485 } },   // topa_plr_jacketvest_01_m
	{ 0x24278a193a5d82ecull, 0x24278a193a5d82ecull, 4, 2, { 406 } },   // topa_plr_journalistoutfit_01_f
	{ 0x24278a19350d82ecull, 0x24278a19350d82ecull, 4, 1, { 406 } },   // topa_plr_journalistoutfit_01_m
	{ 0x3375366e59c6a4cbull, 0x3375366e59c6a4cbull, 4, 2, { 1452 } },   // topa_plr_lifeguard_01_f
	{ 0x3375366e5696a4cbull, 0x3375366e5696a4cbull, 4, 1, { 1452 } },   // topa_plr_lifeguard_01_m
	{ 0xb53d6fc404afb3e1ull, 0xb53d6fc404afb3e1ull, 4, 2, { 459 } },   // topa_plr_marine_01_f
	{ 0xb53d6fc40bffb3e1ull, 0xb53d6fc40bffb3e1ull, 4, 1, { 459 } },   // topa_plr_marine_01_m
	{ 0x01a095032a2c58fcull, 0x01a095032a2c58fcull, 4, 2, { 1152 } },   // topa_plr_necklace_01_f
	{ 0x01a09503257c58fcull, 0x01a09503257c58fcull, 4, 1, { 1152 } },   // topa_plr_necklace_01_m
	{ 0xbdeaace7b6f830aeull, 0xbdeaace7b6f830aeull, 4, 2, { 4066 } },   // topa_plr_offworld_01_f
	{ 0xbdeaace7b9a830aeull, 0xbdeaace7b9a830aeull, 4, 1, { 4066 } },   // topa_plr_offworld_01_m
	{ 0x8bc00c3afb500de9ull, 0x8bc00c3afb500de9ull, 4, 2, { 3792 } },   // topa_plr_oldwest_01_f
	{ 0x8bc00c3af4000de9ull, 0x8bc00c3af4000de9ull, 4, 1, { 3792 } },   // topa_plr_oldwest_01_m
	{ 0xb53d733c2ca581c8ull, 0xb53d733c2ca581c8ull, 4, 2, { 4628 } },   // topa_plr_pirate_01_f
	{ 0xb53d733c23f581c8ull, 0xb53d733c23f581c8ull, 4, 1, { 4776 } },   // topa_plr_pirate_01_m
	{ 0x8fe7259f4718eb4dull, 0x8fe7259f4718eb4dull, 4, 2, { 6104 } },   // topa_plr_shirtarmoredvest_01_f
	{ 0x8fe7259f4848eb4dull, 0x8fe7259f4848eb4dull, 4, 1, { 6104 } },   // topa_plr_shirtarmoredvest_01_m
	{ 0x40fa2900b2e54749ull, 0x40fa2900b2e54749ull, 4, 1, { 654 } },   // topa_plr_shirtteeloosetank_01_m
	{ 0xf4261fb685bc6f60ull, 0xf4261fb685bc6f60ull, 4, 2, { 2538, 654 } },   // topa_plr_shirtvestfishing_01_f
	{ 0xf4261fb68aec6f60ull, 0xf4261fb68aec6f60ull, 4, 1, { 2554, 654 } },   // topa_plr_shirtvestfishing_01_m
	{ 0x04861fb69eca5d01ull, 0x04861fb69eca5d01ull, 4, 2, { 4771, 736 } },   // topa_plr_shirtvesthunting_01_f
	{ 0x04861fb6919a5d01ull, 0x04861fb6919a5d01ull, 4, 1, { 4771, 736 } },   // topa_plr_shirtvesthunting_01_m
	{ 0x04861fb69eca5fd1ull, 0x04861fb69eca5fd1ull, 4, 2, { 3681, 736 } },   // topa_plr_shirtvesthunting_02_f
	{ 0x04861fb6919a5fd1ull, 0x04861fb6919a5fd1ull, 4, 1, { 3681, 736 } },   // topa_plr_shirtvesthunting_02_m
	{ 0x7bf588a36d09cecaull, 0x7bf588a36d09cecaull, 4, 2, { 1684 } },   // topa_plr_shirtvestteeth_01_f
	{ 0x7bf588a36259cecaull, 0x7bf588a36259cecaull, 4, 1, { 1735 } },   // topa_plr_shirtvestteeth_01_m
	{ 0xe6e2efdac897c80dull, 0xe6e2efdac897c80dull, 4, 2, { 1729 } },   // topa_plr_shirtwaistcoat_01_f
	{ 0xe6e2efdac7c7c80dull, 0xe6e2efdac7c7c80dull, 4, 1, { 1726 } },   // topa_plr_shirtwaistcoat_01_m
	{ 0x804fc6a52d90f6c9ull, 0x804fc6a52d90f6c9ull, 4, 2, { 1416, 112 } },   // topa_plr_stealthsuit_01_f
	{ 0x804fc6a522c0f6c9ull, 0x804fc6a522c0f6c9ull, 4, 1, { 1416, 112 } },   // topa_plr_stealthsuit_01_m
	{ 0xc66d55520c9eedd5ull, 0xc66d55520c9eedd5ull, 4, 2, { 654 } },   // topa_plr_tankarmorpouchpad_01_f
	{ 0xc66d555203ceedd5ull, 0xc66d555203ceedd5ull, 4, 1, { 7254 } },   // topa_plr_tankarmorpouchpad_01_m
	{ 0xb538736c310f33dcull, 0xb538736c310f33dcull, 4, 2, { 9888 } },   // topa_plr_triada_01_f
	{ 0xb538736c3e5f33dcull, 0xb538736c3e5f33dcull, 4, 1, { 4104 } },   // topa_plr_triada_01_m
	{ 0x12c4baba184defacull, 0x12c4baba184defacull, 4, 2, { 3403 } },   // topa_plr_vestammo_01_f
	{ 0x12c4baba171defacull, 0x12c4baba171defacull, 4, 1, { 736 } },   // topa_plr_vestammo_01_m
	{ 0xed1b4b4309f8a023ull, 0xed1b4b4309f8a023ull, 4, 2, { 5502 } },   // topa_plr_vestbandolierwalkie_01_f
	{ 0xed1b4b4306a8a023ull, 0xed1b4b4306a8a023ull, 4, 1, { 5476 } },   // topa_plr_vestbandolierwalkie_01_m
	{ 0xe8cdee328b7bee6full, 0xe8cdee328b7bee6full, 4, 2, { 2788, 654 } },   // topa_plr_vestpouchscissors_02_f
	{ 0xe8cdee32842bee6full, 0xe8cdee32842bee6full, 4, 1, { 2788, 654 } },   // topa_plr_vestpouchscissors_02_m
	{ 0x518abd24da5064d9ull, 0x518abd24da5064d9ull, 4, 2, { 7144 } },   // topa_plr_wolf_01_f
	{ 0x518abd24d50064d9ull, 0x518abd24d50064d9ull, 4, 1, { 7160 } },   // topa_plr_wolf_01_m
	{ 0xadc44841adb559f2ull, 0xadc44841adb559f2ull, 4, 2, { 1998 } },   // topa_uni_char141_01_f
	{ 0xadc6c241a2e559f2ull, 0xadc6c241a2e559f2ull, 4, 1, { 3702 } },   // topa_uni_char143_01_m
	{ 0xadc44e9962b559f2ull, 0xadc44e9962b559f2ull, 4, 2, { 2886, 358 } },   // topa_uni_char231_01_f
	{ 0xd252f80364b73f14ull, 0xd252f80364b73f14ull, 5, 1, { 3026 } },   // bot_civ_jeansregular_01_m
	{ 0xd252f80364b73dc4ull, 0xd252f80364b73dc4ull, 5, 1, { 2962 } },   // bot_civ_jeansregular_02_m
	{ 0x0a2317dced1c6820ull, 0x0a2317dced1c6820ull, 5, 1, { 2145 } },   // bot_civ_jeansregularboot_01_m
	{ 0x3628f490f65a0189ull, 0x3628f490f65a0189ull, 5, 1, { 3026 } },   // bot_civ_jeansregularfat_01_m
	{ 0x536d76d4ccabc8a1ull, 0x536d76d4ccabc8a1ull, 5, 2, { 3494 } },   // bot_civ_jeanstightripped_01_f
	{ 0xe759d6cd4df9cc22ull, 0xe759d6cd4df9cc22ull, 5, 2, { 1796 } },   // bot_civ_klegging_01_f
	{ 0x6b903c440cecececull, 0x6b903c440cecececull, 5, 2, { 1796 } },   // bot_civ_klegging_01a_f
	{ 0x3985b187392a46eeull, 0x3985b187392a46eeull, 5, 2, { 1418 } },   // bot_civ_kleggingknee_01_f
	{ 0x8895539b2e4385dbull, 0x8895539b2e4385dbull, 5, 2, { 1330 } },   // bot_civ_kleggingkneefat_01_f
	{ 0x543cb5a0e3183067ull, 0x543cb5a0e3183067ull, 5, 2, { 908 } },   // bot_civ_kleggingshort_01_f
	{ 0xe01c24487669214aull, 0xe01c24487669214aull, 5, 1, { 2780 } },   // bot_civ_kpantstrack_01_m
	{ 0x8b67c1284bcf7595ull, 0x8b67c1284bcf7595ull, 5, 1, { 1676 } },   // bot_civ_kpantstrackshort_01_m
	{ 0x900d4c5798563de9ull, 0x900d4c5798563de9ull, 5, 2, { 3057 } },   // bot_civ_pantscargo_01_f
	{ 0xc28f5d0341be557aull, 0xc28f5d0341be557aull, 5, 2, { 3040 } },   // bot_civ_pantscargomid_01_f
	{ 0x0bbc888757e89d27ull, 0x0bbc888757e89d27ull, 5, 2, { 3674 } },   // bot_civ_pantshighbootcut_01_f
	{ 0x2e5272642b45ab91ull, 0x2e5272642b45ab91ull, 5, 1, { 3038 } },   // bot_civ_pantsrolledup_01_m
	{ 0x01ab4a55735914e4ull, 0x01ab4a55735914e4ull, 5, 1, { 1720 } },   // bot_civ_shortsreg_01_m
	{ 0xdad6ced89b8d1c34ull, 0xdad6ced89b8d1c34ull, 5, 1, { 1720 } },   // bot_civ_shortsreg_01a_m
	{ 0xf40fc18f2e65fa4aull, 0xf40fc18f2e65fa4aull, 5, 1, { 2082 } },   // bot_civ_shortssport_01_m
	{ 0xe70135d26823b35bull, 0xe70135d26823b35bull, 5, 1, { 1944 } },   // bot_dlc_ghost_02_m
	{ 0x4ff0db234574008bull, 0x4ff0db234574008bull, 5, 2, { 2472 } },   // bot_ene_pantskneepadsstraps_01_f
	{ 0x4ff0db234a24008bull, 0x4ff0db234a24008bull, 5, 1, { 2332 } },   // bot_ene_pantskneepadsstraps_01_m
	{ 0x3e927598265c385cull, 0x3e927598265c385cull, 5, 1, { 2285 } },   // bot_gue_pants_02_m
	{ 0x3e927598290c39ecull, 0x3e927598290c39ecull, 5, 2, { 3057 } },   // bot_gue_pants_03_f
	{ 0x3e927598290c3dfcull, 0x3e927598290c3dfcull, 5, 2, { 1916 } },   // bot_gue_pants_04_f
	{ 0x3e927598265c3f2cull, 0x3e927598265c3f2cull, 5, 1, { 2480 } },   // bot_gue_pants_07_m
	{ 0x3e927598290c36bcull, 0x3e927598290c36bcull, 5, 2, { 2327 } },   // bot_gue_pants_08_f
	{ 0x3e927598265c36bcull, 0x3e927598265c36bcull, 5, 1, { 1676 } },   // bot_gue_pants_08_m
	{ 0x3e927598265c370cull, 0x3e927598265c370cull, 5, 1, { 1676, 1186 } },   // bot_gue_pants_09_m
	{ 0xcb927598265c3b3dull, 0xcb927598265c3b3dull, 5, 1, { 3682 } },   // bot_gue_pants_10_m
	{ 0xcb927598265c385dull, 0xcb927598265c385dull, 5, 1, { 2480 } },   // bot_gue_pants_12_m
	{ 0xcb927598265c39edull, 0xcb927598265c39edull, 5, 1, { 2285 } },   // bot_gue_pants_13_m
	{ 0xcb927598265c3dfdull, 0xcb927598265c3dfdull, 5, 1, { 1795 } },   // bot_gue_pants_14_m
	{ 0xcb927598265c3c4dull, 0xcb927598265c3c4dull, 5, 1, { 2798 } },   // bot_gue_pants_15_m
	{ 0xcb927598265c3e9dull, 0xcb927598265c3e9dull, 5, 1, { 2285 } },   // bot_gue_pants_16_m
	{ 0xd60117d52fbf1fd1ull, 0xd60117d52fbf1fd1ull, 5, 3, { 3061 } },   // bot_out_average_01_m
	{ 0x71f4b6771b05be3aull, 0x71f4b6771b05be3aull, 5, 2, { 4900 } },   // bot_plr_acaltair_01_f
	{ 0x71f4b6771455be3aull, 0x71f4b6771455be3aull, 5, 1, { 4900 } },   // bot_plr_acaltair_01_m
	{ 0xb27f93f5f692bf41ull, 0xb27f93f5f692bf41ull, 5, 2, { 3044 } },   // bot_plr_cargoammobelt_01_f
	{ 0xb27f93f5f9c2bf41ull, 0xb27f93f5f9c2bf41ull, 5, 1, { 3044 } },   // bot_plr_cargoammobelt_01_m
	{ 0x70e220393b24f50eull, 0x70e220393b24f50eull, 5, 2, { 2609 } },   // bot_plr_cargoarmorshinknee_01_f
	{ 0x70e220393474f50eull, 0x70e220393474f50eull, 5, 1, { 2611 } },   // bot_plr_cargoarmorshinknee_01_m
	{ 0x713d90a186cd88caull, 0x713d90a186cd88caull, 5, 2, { 1566 } },   // bot_plr_cargoarrowspouch_01_f
	{ 0x713d90a1899d88caull, 0x713d90a1899d88caull, 5, 1, { 1566 } },   // bot_plr_cargoarrowspouch_01_m
	{ 0xd695ce0501e33728ull, 0xd695ce0501e33728ull, 5, 2, { 2322 } },   // bot_plr_cargobeltpouch_01_f
	{ 0xd695ce050eb33728ull, 0xd695ce050eb33728ull, 5, 1, { 2322 } },   // bot_plr_cargobeltpouch_01_m
	{ 0x3e45272d7d236451ull, 0x3e45272d7d236451ull, 5, 2, { 5664 } },   // bot_plr_cargopouchkneepad_01_f
	{ 0x3e45272d72736451ull, 0x3e45272d72736451ull, 5, 1, { 5664 } },   // bot_plr_cargopouchkneepad_01_m
	{ 0xbb553e64664a3964ull, 0xbb553e64664a3964ull, 5, 2, { 2354 } },   // bot_plr_cargoskullpouch_01_f
	{ 0xbb553e64691a3964ull, 0xbb553e64691a3964ull, 5, 1, { 2348 } },   // bot_plr_cargoskullpouch_01_m
	{ 0x61b89acfbf6b171eull, 0x61b89acfbf6b171eull, 5, 2, { 3204 } },   // bot_plr_cargostrapsknives_01_f
	{ 0x61b89acfb03b171eull, 0x61b89acfb03b171eull, 5, 1, { 3204 } },   // bot_plr_cargostrapsknives_01_m
	{ 0xb5cc1bcd251ea447ull, 0xb5cc1bcd251ea447ull, 5, 2, { 2893, 364 } },   // bot_plr_cargostrapspouchknee_01_f
	{ 0xb5cc1bcd2a4ea447ull, 0xb5cc1bcd2a4ea447ull, 5, 1, { 2894, 364 } },   // bot_plr_cargostrapspouchknee_01_m
	{ 0xb6863eecafd9df85ull, 0xb6863eecafd9df85ull, 5, 2, { 2894, 364 } },   // bot_plr_cargostrapspouchtools_01_f
	{ 0xb6863eeca089df85ull, 0xb6863eeca089df85ull, 5, 1, { 2894, 364 } },   // bot_plr_cargostrapspouchtools_01_m
	{ 0x00e0da5f86a39258ull, 0x00e0da5f86a39258ull, 5, 2, { 1880 } },   // bot_plr_caveira_01_f
	{ 0x00e0da5f89f39258ull, 0x00e0da5f89f39258ull, 5, 1, { 1880 } },   // bot_plr_caveira_01_m
	{ 0x00a71445e93a1235ull, 0x00a71445e93a1235ull, 5, 2, { 4296 } },   // bot_plr_char063_01_f
	{ 0x00a71445e66a1235ull, 0x00a71445e66a1235ull, 5, 1, { 4296 } },   // bot_plr_char063_01_m
	{ 0x00a599d1c13a1235ull, 0x00a599d1c13a1235ull, 5, 2, { 6364 } },   // bot_plr_char801_01_f
	{ 0x00a599d1ce6a1235ull, 0x00a599d1ce6a1235ull, 5, 1, { 6364 } },   // bot_plr_char801_01_m
	{ 0x00a656d1c13a1235ull, 0x00a656d1c13a1235ull, 5, 2, { 6105 } },   // bot_plr_char802_01_f
	{ 0x00a656d1ce6a1235ull, 0x00a656d1ce6a1235ull, 5, 1, { 6105 } },   // bot_plr_char802_01_m
	{ 0x3b83e6699fa55947ull, 0x3b83e6699fa55947ull, 5, 2, { 2022, 96 } },   // bot_plr_chromatic_01_f
	{ 0x3b83e66990f55947ull, 0x3b83e66990f55947ull, 5, 1, { 3314, 163 } },   // bot_plr_chromatic_01_m
	{ 0xfb7718066262a59eull, 0xfb7718066262a59eull, 5, 2, { 4968 } },   // bot_plr_clown_01_f
	{ 0xfb7718066d32a59eull, 0xfb7718066d32a59eull, 5, 1, { 4968 } },   // bot_plr_clown_01_m
	{ 0x6fd6a4f004af38baull, 0x6fd6a4f004af38baull, 5, 2, { 2383, 2325 } },   // bot_plr_conqueror_01_f
	{ 0x6fd6a4f00bff38baull, 0x6fd6a4f00bff38baull, 5, 1, { 2408, 2383 } },   // bot_plr_conqueror_01_m
	{ 0x0726d84ee3bb78b8ull, 0x0726d84ee3bb78b8ull, 5, 2, { 2284 } },   // bot_plr_deputysherif_01_f
	{ 0x0726d84eeceb78b8ull, 0x0726d84eeceb78b8ull, 5, 1, { 2286 } },   // bot_plr_deputysherif_01_m
	{ 0xed5c636084094822ull, 0xed5c636084094822ull, 5, 2, { 3945 } },   // bot_plr_electric_01_f
	{ 0xed5c63608b594822ull, 0xed5c63608b594822ull, 5, 1, { 3905 } },   // bot_plr_electric_01_m
	{ 0xa245b2370f081710ull, 0xa245b2370f081710ull, 5, 2, { 6217 } },   // bot_plr_faisety2_01_f
	{ 0xa245b23700581710ull, 0xa245b23700581710ull, 5, 1, { 6217 } },   // bot_plr_faisety2_01_m
	{ 0x1969c6e9f9ebc9c7ull, 0x1969c6e9f9ebc9c7ull, 5, 2, { 5878 } },   // bot_plr_firefighter_01_f
	{ 0x1969c6e9f6bbc9c7ull, 0x1969c6e9f6bbc9c7ull, 5, 1, { 5878 } },   // bot_plr_firefighter_01_m
	{ 0x74f0411a40c7e40full, 0x74f0411a40c7e40full, 5, 2, { 5164 } },   // bot_plr_guerrillamil_01_f
	{ 0x74f0411a4f97e40full, 0x74f0411a4f97e40full, 5, 1, { 5180 } },   // bot_plr_guerrillamil_01_m
	{ 0x5d0d7daadb6f4123ull, 0x5d0d7daadb6f4123ull, 5, 2, { 2928, 268 } },   // bot_plr_jeanscrocbelt_01_f
	{ 0x5d0d7daad43f4123ull, 0x5d0d7daad43f4123ull, 5, 1, { 2928, 268 } },   // bot_plr_jeanscrocbelt_01_m
	{ 0x5e0592080d3122dbull, 0x5e0592080d3122dbull, 5, 2, { 1884, 710 } },   // bot_plr_jeanshortsfishing_01_f
	{ 0x5e059208026122dbull, 0x5e059208026122dbull, 5, 1, { 2330 } },   // bot_plr_jeanshortsfishing_01_m
	{ 0x58c7552fe001c63eull, 0x58c7552fe001c63eull, 5, 2, { 2916, 563 } },   // bot_plr_jeanspatcheskneepad_01_f
	{ 0x58c7552fef51c63eull, 0x58c7552fef51c63eull, 5, 1, { 2931, 751 } },   // bot_plr_jeanspatcheskneepad_01_m
	{ 0x7fd91b45e5d23dd4ull, 0x7fd91b45e5d23dd4ull, 5, 2, { 240 } },   // bot_plr_jeanspouch_01_echo_f
	{ 0xc2b73f5f299ccb9full, 0xc2b73f5f299ccb9full, 5, 3, { 240 } },   // bot_plr_jeanspouch_01_f
	{ 0x8bfcdd3625b19b06ull, 0x8bfcdd3625b19b06ull, 5, 1, { 2207 } },   // bot_plr_jeansregularbootlow_01_m
	{ 0x893bea744646c4adull, 0x893bea744646c4adull, 5, 2, { 5039, 54 } },   // bot_plr_journalist_01_f
	{ 0x893bea744916c4adull, 0x893bea744916c4adull, 5, 1, { 5040, 56 } },   // bot_plr_journalist_01_m
	{ 0xa6d83bb3a5beb61full, 0xa6d83bb3a5beb61full, 5, 2, { 2284 } },   // bot_plr_journalistoutfit_01_f
	{ 0xa6d83bb3aaeeb61full, 0xa6d83bb3aaeeb61full, 5, 1, { 2284 } },   // bot_plr_journalistoutfit_01_m
	{ 0x8d9a10a069dd9ac8ull, 0x8d9a10a069dd9ac8ull, 5, 2, { 5022 } },   // bot_plr_kingncountry_01_f
	{ 0x8d9a10a0668d9ac8ull, 0x8d9a10a0668d9ac8ull, 5, 1, { 5022 } },   // bot_plr_kingncountry_01_m
	{ 0x50958b1e8fe9f3f4ull, 0x50958b1e8fe9f3f4ull, 5, 2, { 3268 } },   // bot_plr_lifeguard_01_f
	{ 0x50958b1e80b9f3f4ull, 0x50958b1e80b9f3f4ull, 5, 1, { 3268 } },   // bot_plr_lifeguard_01_m
	{ 0xfb6bfcc71502569eull, 0xfb6bfcc71502569eull, 5, 2, { 2578 } },   // bot_plr_lpset_01_f
	{ 0xfb6bfcc71a52569eull, 0xfb6bfcc71a52569eull, 5, 1, { 2578 } },   // bot_plr_lpset_01_m
	{ 0x1294d5573e515256ull, 0x1294d5573e515256ull, 5, 2, { 2284 } },   // bot_plr_motherland_01_f
	{ 0x1294d55731015256ull, 0x1294d55731015256ull, 5, 1, { 2286 } },   // bot_plr_motherland_01_m
	{ 0xacd68a5a09ceadb3ull, 0xacd68a5a09ceadb3ull, 5, 2, { 5440 } },   // bot_plr_navyseal_01_f
	{ 0xacd68a5a069eadb3ull, 0xacd68a5a069eadb3ull, 5, 1, { 5440 } },   // bot_plr_navyseal_01_m
	{ 0x0d57dc3199af0fe5ull, 0x0d57dc3199af0fe5ull, 5, 2, { 5208 } },   // bot_plr_offworld_01_f
	{ 0x0d57dc3196ff0fe5ull, 0x0d57dc3196ff0fe5ull, 5, 1, { 5192 } },   // bot_plr_offworld_01_m
	{ 0x26b0da15ac6f462eull, 0x26b0da15ac6f462eull, 5, 2, { 4755 } },   // bot_plr_oldwest_01_f
	{ 0x26b0da15a33f462eull, 0x26b0da15a33f462eull, 5, 1, { 4755 } },   // bot_plr_oldwest_01_m
	{ 0x325413c48d389be1ull, 0x325413c48d389be1ull, 5, 2, { 2852 } },   // bot_plr_pegangear_01_f
	{ 0x325413c482689be1ull, 0x325413c482689be1ull, 5, 1, { 2852 } },   // bot_plr_pegangear_01_m
	{ 0x15eb5c6b13ee461bull, 0x15eb5c6b13ee461bull, 5, 2, { 3130 } },   // bot_plr_pirate_01_f
	{ 0x15eb5c6b1cbe461bull, 0x15eb5c6b1cbe461bull, 5, 1, { 3130 } },   // bot_plr_pirate_01_m
	{ 0x94eb5376876bd66bull, 0x94eb5376876bd66bull, 5, 2, { 2234 } },   // bot_plr_punkirapants_01_f
	{ 0x94eb5376883bd66bull, 0x94eb5376883bd66bull, 5, 1, { 2638 } },   // bot_plr_punkirapants_01_m
	{ 0xa50e29598dab5c6cull, 0xa50e29598dab5c6cull, 5, 2, { 2332 } },   // bot_plr_redrover_01_f
	{ 0xa50e295982fb5c6cull, 0xa50e295982fb5c6cull, 5, 1, { 2334 } },   // bot_plr_redrover_01_m
	{ 0x1c80c2be1f302159ull, 0x1c80c2be1f302159ull, 5, 2, { 2646 } },   // bot_plr_rexcolt_01_f
	{ 0x1c80c2be10602159ull, 0x1c80c2be10602159ull, 5, 1, { 2650 } },   // bot_plr_rexcolt_01_m
	{ 0x73dd96127fae58faull, 0x73dd96127fae58faull, 5, 2, { 3294, 3083 } },   // bot_plr_seedgearset_01_f
	{ 0x73dd961270fe58faull, 0x73dd961270fe58faull, 5, 1, { 3294, 3083 } },   // bot_plr_seedgearset_01_m
	{ 0x3be6459b2a0a59feull, 0x3be6459b2a0a59feull, 5, 2, { 1808 } },   // bot_plr_shortspouchshinknee_01_f
	{ 0x3be6459b255a59feull, 0x3be6459b255a59feull, 5, 1, { 1808 } },   // bot_plr_shortspouchshinknee_01_m
	{ 0xf37b354590e020e6ull, 0xf37b354590e020e6ull, 5, 2, { 4452 } },   // bot_plr_stealthsuit_01_f
	{ 0xf37b35459fb020e6ull, 0xf37b35459fb020e6ull, 5, 1, { 4450 } },   // bot_plr_stealthsuit_01_m
	{ 0x77f0c03cbbe54d4dull, 0x77f0c03cbbe54d4dull, 5, 2, { 2824 } },   // bot_plr_student_01_f
	{ 0x77f0c03cb4b54d4dull, 0x77f0c03cb4b54d4dull, 5, 1, { 2824 } },   // bot_plr_student_01_m
	{ 0x9db05dbd9fde2c79ull, 0x9db05dbd9fde2c79ull, 5, 2, { 1978 } },   // bot_plr_sweatpantsarmorshin_01_f
	{ 0x9db05dbd908e2c79ull, 0x9db05dbd908e2c79ull, 5, 1, { 1970 } },   // bot_plr_sweatpantsarmorshin_01_m
	{ 0x8cbf8d3d496eee24ull, 0x8cbf8d3d496eee24ull, 5, 2, { 2172 } },   // bot_plr_sweatpantsbeltknee_01_f
	{ 0x8cbf8d3d463eee24ull, 0x8cbf8d3d463eee24ull, 5, 1, { 2192 } },   // bot_plr_sweatpantsbeltknee_01_m
	{ 0xb541991d09d8ed57ull, 0xb541991d09d8ed57ull, 5, 2, { 2444 } },   // bot_plr_sweatpantskneepadpouch_01_f
	{ 0xb541991d0688ed57ull, 0xb541991d0688ed57ull, 5, 1, { 2444 } },   // bot_plr_sweatpantskneepadpouch_01_m
	{ 0xb8465ab5adb0aec1ull, 0xb8465ab5adb0aec1ull, 5, 2, { 1792 } },   // bot_plr_sweatpantstapepouch_01_f
	{ 0xb8465ab5a2e0aec1ull, 0xb8465ab5a2e0aec1ull, 5, 1, { 1792 } },   // bot_plr_sweatpantstapepouch_01_m
	{ 0x15ee5c3b0e44f40full, 0x15ee5c3b0e44f40full, 5, 2, { 3392, 1335 } },   // bot_plr_triada_01_f
	{ 0x15ee5c3b0114f40full, 0x15ee5c3b0114f40full, 5, 1, { 3814, 913 } },   // bot_plr_triada_01_m
	{ 0x76845ec509c18e99ull, 0x76845ec509c18e99ull, 5, 2, { 2284 } },   // bot_plr_trousers_01_f
	{ 0x76845ec506918e99ull, 0x76845ec506918e99ull, 5, 1, { 2286 } },   // bot_plr_trousers_01_m
	{ 0xb3d14c74e78a023full, 0xb3d14c74e78a023full, 5, 2, { 2474 } },   // bot_plr_trouserskneepadpouch_01_f
	{ 0xb3d14c74e8da023full, 0xb3d14c74e8da023full, 5, 1, { 2474 } },   // bot_plr_trouserskneepadpouch_01_m
	{ 0x3070c8ad122717a8ull, 0x3070c8ad122717a8ull, 5, 2, { 258 } },   // bot_plr_trousersoutcast_01_f
	{ 0x3070c8ad1d7717a8ull, 0x3070c8ad1d7717a8ull, 5, 1, { 258 } },   // bot_plr_trousersoutcast_01_m
	{ 0x6b6dacb9091e58faull, 0x6b6dacb9091e58faull, 5, 2, { 3738, 3620, 128, 64 } },   // bot_plr_vaasgearset_01_f
	{ 0x6b6dacb9064e58faull, 0x6b6dacb9064e58faull, 5, 1, { 3738, 3620, 128, 64 } },   // bot_plr_vaasgearset_01_m
	{ 0xe9f96b46824c9064ull, 0xe9f96b46824c9064ull, 5, 2, { 1080 } },   // bot_plr_watchdoggranny_01_f
	{ 0xe9f96b468d1c9064ull, 0xe9f96b468d1c9064ull, 5, 1, { 1112 } },   // bot_plr_watchdoggranny_01_m
	{ 0x6edd826f1d83bf3eull, 0x6edd826f1d83bf3eull, 5, 2, { 2160 } },   // bot_plr_wolf_01_f
	{ 0x6edd826f12d3bf3eull, 0x6edd826f12d3bf3eull, 5, 1, { 2160 } },   // bot_plr_wolf_01_m
	{ 0x00b18b2ab0da1235ull, 0x00b18b2ab0da1235ull, 5, 1, { 2996 } },   // bot_uni_char055_01_m
	{ 0x00b613f27fda1235ull, 0x00b613f27fda1235ull, 5, 1, { 3026, 413 } },   // bot_uni_char323_01_m
	{ 0xede392948c372409ull, 0xede392948c372409ull, 6, 3, { 3316 } },   // bota_ene_specialforcesassaulter_01_u
	{ 0xf1e942e91010af5cull, 0xf1e942e91010af5cull, 6, 2, { 4760 } },   // bota_plr_acaltair_01_f
	{ 0xf1e942e91f40af5cull, 0xf1e942e91f40af5cull, 6, 1, { 4784 } },   // bota_plr_acaltair_01_m
	{ 0x7950df9f19b2a2b5ull, 0x7950df9f19b2a2b5ull, 6, 2, { 4771 } },   // bota_plr_cargoammobelt_01_f
	{ 0x7950df9f16e2a2b5ull, 0x7950df9f16e2a2b5ull, 6, 1, { 4771 } },   // bota_plr_cargoammobelt_01_m
	{ 0x24898628542fda42ull, 0x24898628542fda42ull, 6, 2, { 5041 } },   // bota_plr_cargoarmorshinknee_01_f
	{ 0x248986285b7fda42ull, 0x248986285b7fda42ull, 6, 1, { 5059 } },   // bota_plr_cargoarmorshinknee_01_m
	{ 0x472cffaaa981e225ull, 0x472cffaaa981e225ull, 6, 2, { 4775 } },   // bota_plr_cargoarrowspouch_01_f
	{ 0x472cffaaa6d1e225ull, 0x472cffaaa6d1e225ull, 6, 1, { 4775 } },   // bota_plr_cargoarrowspouch_01_m
	{ 0x499ee1496b0c1735ull, 0x499ee1496b0c1735ull, 6, 2, { 4834, 80 } },   // bota_plr_cargobeltpouch_01_f
	{ 0x499ee149645c1735ull, 0x499ee149645c1735ull, 6, 1, { 4834, 80 } },   // bota_plr_cargobeltpouch_01_m
	{ 0xb5e33642760c283bull, 0xb5e33642760c283bull, 6, 2, { 2878 } },   // bota_plr_cargopouchkneepad_01_f
	{ 0xb5e33642795c283bull, 0xb5e33642795c283bull, 6, 1, { 2878 } },   // bota_plr_cargopouchkneepad_01_m
	{ 0xaa3a354b2a20d644ull, 0xaa3a354b2a20d644ull, 6, 2, { 4938, 248 } },   // bota_plr_cargoskullpouch_01_f
	{ 0xaa3a354b2570d644ull, 0xaa3a354b2570d644ull, 6, 1, { 4938, 248 } },   // bota_plr_cargoskullpouch_01_m
	{ 0xea1e8ba0b4445b74ull, 0xea1e8ba0b4445b74ull, 6, 2, { 4965 } },   // bota_plr_cargostrapsknives_01_f
	{ 0xea1e8ba0bb145b74ull, 0xea1e8ba0bb145b74ull, 6, 1, { 4965 } },   // bota_plr_cargostrapsknives_01_m
	{ 0x8a3b0fa6830fcb4cull, 0x8a3b0fa6830fcb4cull, 6, 2, { 4877 } },   // bota_plr_cargostrapspouchknee_01_f
	{ 0x8a3b0fa68c5fcb4cull, 0x8a3b0fa68c5fcb4cull, 6, 1, { 4870 } },   // bota_plr_cargostrapspouchknee_01_m
	{ 0xb9e9c9f8c47fceeaull, 0xb9e9c9f8c47fceeaull, 6, 2, { 3775 } },   // bota_plr_cargostrapspouchtools_01_f
	{ 0xb9e9c9f8cb2fceeaull, 0xb9e9c9f8cb2fceeaull, 6, 1, { 3775 } },   // bota_plr_cargostrapspouchtools_01_m
	{ 0x30f6b9049aa42dabull, 0x30f6b9049aa42dabull, 6, 2, { 4058, 764 } },   // bota_plr_conqueror_01_f
	{ 0x30f6b90495f42dabull, 0x30f6b90495f42dabull, 6, 1, { 4076, 764 } },   // bota_plr_conqueror_01_m
	{ 0x23540dc8e4f3d4ceull, 0x23540dc8e4f3d4ceull, 6, 2, { 5041 } },   // bota_plr_crocodileset_01_f
	{ 0x23540dc8eba3d4ceull, 0x23540dc8eba3d4ceull, 6, 1, { 5059 } },   // bota_plr_crocodileset_01_m
	{ 0x086ab2a1c3a68c26ull, 0x086ab2a1c3a68c26ull, 6, 2, { 2903 } },   // bota_plr_deputysherif_01_f
	{ 0x086ab2a1ccf68c26ull, 0x086ab2a1ccf68c26ull, 6, 1, { 2903 } },   // bota_plr_deputysherif_01_m
	{ 0x09cdd68c951b87f4ull, 0x09cdd68c951b87f4ull, 6, 2, { 460 } },   // bota_plr_dinosaurset_01_f
	{ 0x09cdd68c9a4b87f4ull, 0x09cdd68c9a4b87f4ull, 6, 1, { 460 } },   // bota_plr_dinosaurset_01_m
	{ 0x6d4197fe8f1c5944ull, 0x6d4197fe8f1c5944ull, 6, 2, { 4457 } },   // bota_plr_electric_01_f
	{ 0x6d4197fe804c5944ull, 0x6d4197fe804c5944ull, 6, 1, { 4457 } },   // bota_plr_electric_01_m
	{ 0x225846a9041d0676ull, 0x225846a9041d0676ull, 6, 2, { 3942 } },   // bota_plr_faisety2_01_f
	{ 0x225846a90b4d0676ull, 0x225846a90b4d0676ull, 6, 1, { 3942 } },   // bota_plr_faisety2_01_m
	{ 0x7bbc2bf560da1091ull, 0x7bbc2bf560da1091ull, 6, 2, { 5428 } },   // bota_plr_guerrillamil_01_f
	{ 0x7bbc2bf56f8a1091ull, 0x7bbc2bf56f8a1091ull, 6, 1, { 5452 } },   // bota_plr_guerrillamil_01_m
	{ 0xd5a38367061e6eb1ull, 0xd5a38367061e6eb1ull, 6, 2, { 1492, 1356 } },   // bota_plr_jeanshortsfishing_01_f
	{ 0xd5a38367094e6eb1ull, 0xd5a38367094e6eb1ull, 6, 1, { 1492, 1364 } },   // bota_plr_jeanshortsfishing_01_m
	{ 0x3fd33e89f16ecd11ull, 0x3fd33e89f16ecd11ull, 6, 2, { 3703, 1119 } },   // bota_plr_jeanspatcheskneepad_01_f
	{ 0x3fd33e89fe3ecd11ull, 0x3fd33e89fe3ecd11ull, 6, 1, { 3723, 1119 } },   // bota_plr_jeanspatcheskneepad_01_m
	{ 0xdc38c0b4db013455ull, 0xdc38c0b4db013455ull, 6, 2, { 5649 } },   // bota_plr_jeanspouch_01_echo_f
	{ 0xd8581f42dd02c08aull, 0xd8581f42dd02c08aull, 6, 3, { 3737 } },   // bota_plr_jeanspouch_01_f
	{ 0x8d4a28af92ba1e83ull, 0x8d4a28af92ba1e83ull, 6, 2, { 5548 } },   // bota_plr_offworld_01_f
	{ 0x8d4a28af9dea1e83ull, 0x8d4a28af9dea1e83ull, 6, 1, { 5490 } },   // bota_plr_offworld_01_m
	{ 0xeb44441eb97e20cdull, 0xeb44441eb97e20cdull, 6, 2, { 5120, 18 } },   // bota_plr_oldwest_01_f
	{ 0xeb44441eb62e20cdull, 0xeb44441eb62e20cdull, 6, 1, { 5118, 18 } },   // bota_plr_oldwest_01_m
	{ 0xd1745cb50a2147baull, 0xd1745cb50a2147baull, 6, 2, { 5246 } },   // bota_plr_rexcolt_01_f
	{ 0xd1745cb5057147baull, 0xd1745cb5057147baull, 6, 1, { 5262 } },   // bota_plr_rexcolt_01_m
	{ 0x5cf22e3d3b6552d1ull, 0x5cf22e3d3b6552d1ull, 6, 2, { 2466 } },   // bota_plr_shortspouchshinknee_01_f
	{ 0x5cf22e3d343552d1ull, 0x5cf22e3d343552d1ull, 6, 1, { 2464 } },   // bota_plr_shortspouchshinknee_01_m
	{ 0xef11da658d14beedull, 0xef11da658d14beedull, 6, 2, { 7840, 24 } },   // bota_plr_stealthsuit_01_f
	{ 0xef11da658244beedull, 0xef11da658244beedull, 6, 1, { 7792, 24 } },   // bota_plr_stealthsuit_01_m
	{ 0xfaa4361b8eb12756ull, 0xfaa4361b8eb12756ull, 6, 2, { 5068 } },   // bota_plr_sweatpantsarmorshin_01_f
	{ 0xfaa4361b81e12756ull, 0xfaa4361b81e12756ull, 6, 1, { 5402 } },   // bota_plr_sweatpantsarmorshin_01_m
	{ 0xd8d42b2c2665c168ull, 0xd8d42b2c2665c168ull, 6, 2, { 1488 } },   // bota_plr_sweatpantsbeltknee_01_f
	{ 0xd8d42b2c2935c168ull, 0xd8d42b2c2935c168ull, 6, 1, { 1488 } },   // bota_plr_sweatpantsbeltknee_01_m
	{ 0xe6def6ea1db34b46ull, 0xe6def6ea1db34b46ull, 6, 2, { 2244 } },   // bota_plr_sweatpantskneepadpouch_01_f
	{ 0xe6def6ea12e34b46ull, 0xe6def6ea12e34b46ull, 6, 1, { 2244 } },   // bota_plr_sweatpantskneepadpouch_01_m
	{ 0xdf523113bcdfa5eeull, 0xdf523113bcdfa5eeull, 6, 2, { 1030 } },   // bota_plr_sweatpantstapepouch_01_f
	{ 0xdf523113b38fa5eeull, 0xdf523113b38fa5eeull, 6, 1, { 1030 } },   // bota_plr_sweatpantstapepouch_01_m
	{ 0x0170572e1f221795ull, 0x0170572e1f221795ull, 6, 2, { 4722, 1312 } },   // bota_plr_triada_01_f
	{ 0x0170572e10721795ull, 0x0170572e10721795ull, 6, 1, { 4254, 1532 } },   // bota_plr_triada_01_m
	{ 0x8c26581f419b6d34ull, 0x8c26581f419b6d34ull, 6, 2, { 5170 } },   // bota_plr_trouserskneepadpouch_01_f
	{ 0x8c26581f4ecb6d34ull, 0x8c26581f4ecb6d34ull, 6, 1, { 5170 } },   // bota_plr_trouserskneepadpouch_01_m
	{ 0x1f24814956f9833dull, 0x1f24814956f9833dull, 7, 3, { 2020 } },   // sho_civ_bootscowboy_01_u
	{ 0x8f6d8b9f07995838ull, 0x8f6d8b9f07995838ull, 7, 3, { 1388 } },   // sho_civ_bootsfishing_01_u
	{ 0xd1180819476f5c7aull, 0xd1180819476f5c7aull, 7, 3, { 1376 } },   // sho_civ_bootsfishing_02a_u
	{ 0x8f6d8b9f07995b58ull, 0x8f6d8b9f07995b58ull, 7, 3, { 1184 } },   // sho_civ_bootsfishing_03_u
	{ 0x5246aa1ece49b201ull, 0x5246aa1ece49b201ull, 7, 3, { 2124 } },   // sho_civ_bootshigh_01_u
	{ 0x1f3d6605aa9214daull, 0x1f3d6605aa9214daull, 7, 3, { 1812 } },   // sho_civ_bootshiking_01_u
	{ 0xf2923614ae4776daull, 0xf2923614ae4776daull, 7, 3, { 1992 } },   // sho_civ_bootsmilitary_01_u
	{ 0x524139a2ec3bb201ull, 0x524139a2ec3bb201ull, 7, 3, { 1988 } },   // sho_civ_bootsrain_01_m
	{ 0x568d6a18b0457d78ull, 0x568d6a18b0457d78ull, 7, 3, { 1764 } },   // sho_civ_loafers_01_u
	{ 0xba5d73fbbf1383d6ull, 0xba5d73fbbf1383d6ull, 7, 2, { 1988 } },   // sho_civ_sandals_01_f
	{ 0xba5d73fbbf138106ull, 0xba5d73fbbf138106ull, 7, 2, { 2040 } },   // sho_civ_sandals_02_f
	{ 0xba5d73fbbf1380b6ull, 0xba5d73fbbf1380b6ull, 7, 2, { 1996 } },   // sho_civ_sandals_03_f
	{ 0x6983a72000a3aa95ull, 0x6983a72000a3aa95ull, 7, 3, { 1020 } },   // sho_civ_sandalsflipflop_01_u
	{ 0xc3b4beb1379ec786ull, 0xc3b4beb1379ec786ull, 7, 3, { 1892 } },   // sho_civ_shoesdress_01_m
	{ 0xc3b4beb1379ec556ull, 0xc3b4beb1379ec556ull, 7, 1, { 1982 } },   // sho_civ_shoesdress_02_m
	{ 0xc3b4beb1379ec4e6ull, 0xc3b4beb1379ec4e6ull, 7, 1, { 1996 } },   // sho_civ_shoesdress_03_m
	{ 0xc3b4b86f352a4d86ull, 0xc3b4b86f352a4d86ull, 7, 2, { 1620 } },   // sho_civ_shoesflats_01_f
	{ 0x7fc36db532b46c35ull, 0x7fc36db532b46c35ull, 7, 3, { 2044 } },   // sho_civ_shoeshightop_01_u
	{ 0x8ed1ef0f9adbe0f3ull, 0x8ed1ef0f9adbe0f3ull, 7, 3, { 1128 } },   // sho_civ_shoessneaker_01_u
	{ 0x8ed1ef0f9adbe223ull, 0x8ed1ef0f9adbe223ull, 7, 3, { 2010 } },   // sho_civ_shoessneaker_02_u
	{ 0x8ed1ef0f9adbe393ull, 0x8ed1ef0f9adbe393ull, 7, 3, { 2050 } },   // sho_civ_shoessneaker_03_u
	{ 0x03404bf6326936bdull, 0x03404bf6326936bdull, 7, 3, { 1996 } },   // sho_civ_shoessports_02_m
	{ 0xcd15f49417d17bafull, 0xcd15f49417d17bafull, 7, 1, { 1972 } },   // sho_dlc_char501_01_m
	{ 0xbfb31af70ef86ff4ull, 0xbfb31af70ef86ff4ull, 7, 2, { 2124 } },   // sho_gue_shoes_01_f
	{ 0xbfb31af701a86ff4ull, 0xbfb31af701a86ff4ull, 7, 1, { 1994 } },   // sho_gue_shoes_01_m
	{ 0xbfb31af70ef86d24ull, 0xbfb31af70ef86d24ull, 7, 2, { 2050 } },   // sho_gue_shoes_02_f
	{ 0xbfb31af701a86d24ull, 0xbfb31af701a86d24ull, 7, 1, { 2076 } },   // sho_gue_shoes_02_m
	{ 0xbfb31af70ef86c94ull, 0xbfb31af70ef86c94ull, 7, 2, { 2124 } },   // sho_gue_shoes_03_f
	{ 0xbfb31af70ef86934ull, 0xbfb31af70ef86934ull, 7, 2, { 2124 } },   // sho_gue_shoes_05_f
	{ 0xbfb31af70ef86be4ull, 0xbfb31af70ef86be4ull, 7, 2, { 2124 } },   // sho_gue_shoes_06_f
	{ 0xbfb31af701a86a54ull, 0xbfb31af701a86a54ull, 7, 1, { 1996 } },   // sho_gue_shoes_07_m
	{ 0xbfb31af70ef863c4ull, 0xbfb31af70ef863c4ull, 7, 2, { 1812 } },   // sho_gue_shoes_08_f
	{ 0xbfb31af701a863c4ull, 0xbfb31af701a863c4ull, 7, 1, { 1996 } },   // sho_gue_shoes_08_m
	{ 0xbfb31af701a86274ull, 0xbfb31af701a86274ull, 7, 1, { 2050 } },   // sho_gue_shoes_09_m
	{ 0x4ab31af70ef86e45ull, 0x4ab31af70ef86e45ull, 7, 2, { 2000 } },   // sho_gue_shoes_10_f
	{ 0x4ab31af701a86e45ull, 0x4ab31af701a86e45ull, 7, 1, { 1812 } },   // sho_gue_shoes_10_m
	{ 0x4ab31af70ef86d25ull, 0x4ab31af70ef86d25ull, 7, 2, { 1812 } },   // sho_gue_shoes_12_f
	{ 0x4ab31af70ef86c95ull, 0x4ab31af70ef86c95ull, 7, 2, { 2124 } },   // sho_gue_shoes_13_f
	{ 0x4ab31af701a86c95ull, 0x4ab31af701a86c95ull, 7, 1, { 2124 } },   // sho_gue_shoes_13_m
	{ 0x4ab31af701a86885ull, 0x4ab31af701a86885ull, 7, 1, { 2124 } },   // sho_gue_shoes_14_m
	{ 0x4ab31af701a86935ull, 0x4ab31af701a86935ull, 7, 1, { 1812 } },   // sho_gue_shoes_15_m
	{ 0x4ab31af701a86be5ull, 0x4ab31af701a86be5ull, 7, 1, { 1988 } },   // sho_gue_shoes_16_m
	{ 0xbcd91a7623afc553ull, 0xbcd91a7623afc553ull, 7, 3, { 2308 } },   // sho_plr_acaltair_01_u
	{ 0x4b0e7ab53316c3deull, 0x4b0e7ab53316c3deull, 7, 3, { 2622 } },   // sho_plr_bootsarmour_01_u
	{ 0x4b1e6605a4dde911ull, 0x4b1e6605a4dde911ull, 7, 2, { 1400 } },   // sho_plr_bootsboxing_01_f
	{ 0x4b1e6605ab8de911ull, 0x4b1e6605ab8de911ull, 7, 1, { 1400 } },   // sho_plr_bootsboxing_01_m
	{ 0x4b07814956fee854ull, 0x4b07814956fee854ull, 7, 3, { 2020 } },   // sho_plr_bootscowboy_01_u
	{ 0x4b1e6605aa957fb3ull, 0x4b1e6605aa957fb3ull, 7, 3, { 2000 } },   // sho_plr_bootshiking_01_u
	{ 0x4b1e6605aa957d63ull, 0x4b1e6605aa957d63ull, 7, 3, { 1812 } },   // sho_plr_bootshiking_02_u
	{ 0x75df84f891e34e13ull, 0x75df84f891e34e13ull, 7, 3, { 2128 } },   // sho_plr_bootshikingrubber_01_u
	{ 0xed36008144abacd7ull, 0xed36008144abacd7ull, 7, 3, { 2102 } },   // sho_plr_bootshikingteeth_01_u
	{ 0x3479a07940338a67ull, 0x3479a07940338a67ull, 7, 2, { 2012 } },   // sho_plr_bootsleather_01_f
	{ 0x3479a0794f638a67ull, 0x3479a0794f638a67ull, 7, 1, { 2012 } },   // sho_plr_bootsleather_01_m
	{ 0xc34c83501cfc27e3ull, 0xc34c83501cfc27e3ull, 7, 3, { 2332 } },   // sho_plr_bootsmilitaryarmor_01_u
	{ 0xcd0b156493417bafull, 0xcd0b156493417bafull, 7, 2, { 2812 } },   // sho_plr_char063_01_f
	{ 0xcd0b15649c117bafull, 0xcd0b15649c117bafull, 7, 1, { 2812 } },   // sho_plr_char063_01_m
	{ 0x7a56627d0bf83fe6ull, 0x7a56627d0bf83fe6ull, 7, 2, { 2961 } },   // sho_plr_clown_01_f
	{ 0x7a56627d04a83fe6ull, 0x7a56627d04a83fe6ull, 7, 1, { 2961 } },   // sho_plr_clown_01_m
	{ 0x6f681e3637a26c79ull, 0x6f681e3637a26c79ull, 7, 3, { 2507 } },   // sho_plr_faisety2_01_u
	{ 0x9b11f2553e24dc82ull, 0x9b11f2553e24dc82ull, 7, 3, { 1020 } },   // sho_plr_flipflops_01_u
	{ 0x430fef1cb2ba480eull, 0x430fef1cb2ba480eull, 7, 3, { 3160 } },   // sho_plr_guerrillamil_01_m
	{ 0x4b49d44dc264e4e3ull, 0x4b49d44dc264e4e3ull, 7, 3, { 2233 } },   // sho_plr_hightop_01_u
	{ 0x4b49d44dc264e633ull, 0x4b49d44dc264e633ull, 7, 3, { 2081 } },   // sho_plr_hightop_02_u
	{ 0x4b49d44dc264e783ull, 0x4b49d44dc264e783ull, 7, 3, { 2044 } },   // sho_plr_hightop_03_u
	{ 0x8cfdf7405930fa65ull, 0x8cfdf7405930fa65ull, 7, 3, { 2396, 1812 } },   // sho_plr_hightoparmor_01_u
	{ 0x8cfdf7405930f8b5ull, 0x8cfdf7405930f8b5ull, 7, 3, { 2248 } },   // sho_plr_hightoparmor_02_u
	{ 0x556d530a57534e83ull, 0x556d530a57534e83ull, 7, 3, { 2410 } },   // sho_plr_hightopvelcro_01_echo_m
	{ 0x83c4686ab3e61b50ull, 0x83c4686ab3e61b50ull, 7, 3, { 2410 } },   // sho_plr_hightopvelcro_01_m
	{ 0xc73d1759e517e5d7ull, 0xc73d1759e517e5d7ull, 7, 3, { 3600 } },   // sho_plr_journalist_01_m
	{ 0xba65bea694f036c9ull, 0xba65bea694f036c9ull, 7, 2, { 4360, 438 } },   // sho_plr_kingncountry_01_f
	{ 0xba65bea69ba036c9ull, 0xba65bea69ba036c9ull, 7, 1, { 4360, 448 } },   // sho_plr_kingncountry_01_m
	{ 0x0668a6b29718898full, 0x0668a6b29718898full, 7, 3, { 2064 } },   // sho_plr_lifeguard_01_u
	{ 0x568a0171c3057d78ull, 0x568a0171c3057d78ull, 7, 2, { 1764 } },   // sho_plr_loafers_01_f
	{ 0x568a0171cc557d78ull, 0x568a0171cc557d78ull, 7, 1, { 1764 } },   // sho_plr_loafers_01_m
	{ 0x7a4a86bc7c98cce6ull, 0x7a4a86bc7c98cce6ull, 7, 2, { 2132 } },   // sho_plr_lpset_01_f
	{ 0x7a4a86bc73c8cce6ull, 0x7a4a86bc73c8cce6ull, 7, 1, { 2132 } },   // sho_plr_lpset_01_m
	{ 0xa73cd30779969924ull, 0xa73cd30779969924ull, 7, 1, { 1004 } },   // sho_plr_m_flipflops_01_placeholder
	{ 0x5806a0c123ab9a22ull, 0x5806a0c123ab9a22ull, 7, 3, { 1992 } },   // sho_plr_military_01_u
	{ 0x61fb265b27e4d6daull, 0x61fb265b27e4d6daull, 7, 3, { 2276 } },   // sho_plr_navyseal_01_m
	{ 0xc07a7030a105748cull, 0xc07a7030a105748cull, 7, 3, { 2696 } },   // sho_plr_offworld_01_u
	{ 0xeb1cdb34d9442fb4ull, 0xeb1cdb34d9442fb4ull, 7, 1, { 2320 } },   // sho_plr_oldwest_01_m
	{ 0x332db18af5f8d5acull, 0x332db18af5f8d5acull, 7, 3, { 2128 } },   // sho_plr_rainbootsarmor_01_u
	{ 0xd12cc39f7c9b48c3ull, 0xd12cc39f7c9b48c3ull, 7, 3, { 2874, 15 } },   // sho_plr_rexcolt_01_u
	{ 0x7a4c5da717286fe6ull, 0x7a4c5da717286fe6ull, 7, 3, { 1968 } },   // sho_plr_shoes_01_u
	{ 0x7a4c5da717286896ull, 0x7a4c5da717286896ull, 7, 3, { 2466 } },   // sho_plr_shoes_04_u
	{ 0x00b4beb13fa5aeecull, 0x00b4beb13fa5aeecull, 7, 2, { 1982 } },   // sho_plr_shoesdress_01_f
	{ 0x00b4beb130f5aeecull, 0x00b4beb130f5aeecull, 7, 1, { 1982 } },   // sho_plr_shoesdress_01_m
	{ 0xefe9a2c436d2b949ull, 0xefe9a2c436d2b949ull, 7, 2, { 1996 } },   // sho_plr_sneakers_01_f
	{ 0xefe9a2c43982b949ull, 0xefe9a2c43982b949ull, 7, 1, { 1996 } },   // sho_plr_sneakers_01_m
	{ 0x59ef7d416cfd6e95ull, 0x59ef7d416cfd6e95ull, 7, 3, { 2760 } },   // sho_plr_triada_01_u
	{ 0x0cb8ecb92c4a6d49ull, 0x0cb8ecb92c4a6d49ull, 7, 2, { 1238, 360 } },   // sho_plr_watchdoggranny_01_f
	{ 0x0cb8ecb9231a6d49ull, 0x0cb8ecb9231a6d49ull, 7, 1, { 1238, 366 } },   // sho_plr_watchdoggranny_01_m
	{ 0x2fa7f9068719c7dcull, 0x2fa7f9068719c7dcull, 7, 2, { 1992 } },   // sho_plr_wolf_01_f
	{ 0x2fa7f9068849c7dcull, 0x2fa7f9068849c7dcull, 7, 1, { 1992 } },   // sho_plr_wolf_01_m
	{ 0xcd1d8a0bcaa17bafull, 0xcd1d8a0bcaa17bafull, 7, 1, { 2050 } },   // sho_uni_char055_01_m
	{ 0xcd1b5550e2a17bafull, 0xcd1b5550e2a17bafull, 7, 1, { 2292 } },   // sho_uni_char802_01_m
	{ 0x9cfaae2ba6dc41c2ull, 0x9cfaae2ba6dc41c2ull, 8, 1, { 1090 } },   // wst_gue_watch_10_m
	{ 0x98fb0cacefae4642ull, 0x98fb0cacefae4642ull, 8, 2, { 996 } },   // wst_gue_wristgear_01_f
	{ 0x98fb0cace0fe4642ull, 0x98fb0cace0fe4642ull, 8, 1, { 922 } },   // wst_gue_wristgear_01_m
	{ 0x6dfb0cacefae4493ull, 0x6dfb0cacefae4493ull, 8, 2, { 668 } },   // wst_gue_wristgear_12_f
	{ 0x6dfb0cace0fe4493ull, 0x6dfb0cace0fe4493ull, 8, 1, { 922 } },   // wst_gue_wristgear_12_m
	{ 0x6dfb0cacefae4523ull, 0x6dfb0cacefae4523ull, 8, 2, { 888 } },   // wst_gue_wristgear_13_f
	{ 0x6dfb0cacefae4253ull, 0x6dfb0cacefae4253ull, 8, 2, { 560 } },   // wst_gue_wristgear_16_f
	{ 0xaa3ca2719f7347d7ull, 0xaa3ca2719f7347d7ull, 8, 3, { 2996 } },   // wst_out_rope_01_f
	{ 0xaa3ca271902347d7ull, 0xaa3ca271902347d7ull, 8, 1, { 2996 } },   // wst_out_rope_01_m
	{ 0xacbb96b06e7b9a48ull, 0xacbb96b06e7b9a48ull, 8, 2, { 5680 } },   // wst_plr_acaltair_01_f
	{ 0xacbb96b0612b9a48ull, 0xacbb96b0612b9a48ull, 8, 1, { 5680 } },   // wst_plr_acaltair_01_m
	{ 0x1da19782026268efull, 0x1da19782026268efull, 8, 2, { 1204 } },   // wst_plr_bracelet_30_f
	{ 0x1da197820d3268efull, 0x1da197820d3268efull, 8, 1, { 1204 } },   // wst_plr_bracelet_30_m
	{ 0xedba8265e512c975ull, 0xedba8265e512c975ull, 8, 1, { 2296 } },   // wst_plr_bracelet_mckay_01_m
	{ 0xc4ade9bc46af68c9ull, 0xc4ade9bc46af68c9ull, 8, 2, { 3784 } },   // wst_plr_braceletammocasing_01_f
	{ 0xc4ade9bc49ff68c9ull, 0xc4ade9bc49ff68c9ull, 8, 1, { 3784 } },   // wst_plr_braceletammocasing_01_m
	{ 0xa1510aef6226991full, 0xa1510aef6226991full, 8, 2, { 3256 } },   // wst_plr_braceletbeadedcharm_01_f
	{ 0xa1510aef6d76991full, 0xa1510aef6d76991full, 8, 1, { 3256 } },   // wst_plr_braceletbeadedcharm_01_m
	{ 0xd9f326c21ccb84f0ull, 0xd9f326c21ccb84f0ull, 8, 2, { 3562 } },   // wst_plr_braceletbeadschain_01_echo_f
	{ 0xd9f326c2139b84f0ull, 0xd9f326c2139b84f0ull, 8, 1, { 3562 } },   // wst_plr_braceletbeadschain_01_echo_m
	{ 0x4b0e1b80e31af690ull, 0x4b0e1b80e31af690ull, 8, 2, { 3562 } },   // wst_plr_braceletbeadschain_01_f
	{ 0x4b0e1b80ec4af690ull, 0x4b0e1b80ec4af690ull, 8, 1, { 3562 } },   // wst_plr_braceletbeadschain_01_m
	{ 0xedb3607a861997acull, 0xedb3607a861997acull, 8, 2, { 3138 } },   // wst_plr_braceletrubber_01_f
	{ 0xedb3607a894997acull, 0xedb3607a894997acull, 8, 1, { 3138 } },   // wst_plr_braceletrubber_01_m
	{ 0x227a75c8870ea55bull, 0x227a75c8870ea55bull, 8, 2, { 2324 } },   // wst_plr_braceletstrapshell_01_f
	{ 0x227a75c8885ea55bull, 0x227a75c8885ea55bull, 8, 1, { 2324 } },   // wst_plr_braceletstrapshell_01_m
	{ 0xefc01d2af887e0deull, 0xefc01d2af887e0deull, 8, 2, { 2752 } },   // wst_plr_caveira_01_f
	{ 0xefc01d2af7d7e0deull, 0xefc01d2af7d7e0deull, 8, 1, { 2752 } },   // wst_plr_caveira_01_m
	{ 0xef87d330971e60b3ull, 0xef87d330971e60b3ull, 8, 2, { 1746, 81 } },   // wst_plr_char063_01_f
	{ 0xef87d330984e60b3ull, 0xef87d330984e60b3ull, 8, 1, { 1746, 81 } },   // wst_plr_char063_01_m
	{ 0xef855ea4bf1e60b3ull, 0xef855ea4bf1e60b3ull, 8, 2, { 3220, 130 } },   // wst_plr_char801_01_f
	{ 0xef855ea4b04e60b3ull, 0xef855ea4b04e60b3ull, 8, 1, { 3232, 130 } },   // wst_plr_char801_01_m
	{ 0xef8691a4bf1e60b3ull, 0xef8691a4bf1e60b3ull, 8, 2, { 2936, 1968 } },   // wst_plr_char802_01_f
	{ 0xef8691a4b04e60b3ull, 0xef8691a4b04e60b3ull, 8, 1, { 2936, 1968 } },   // wst_plr_char802_01_m
	{ 0x793ea94958d02763ull, 0x793ea94958d02763ull, 8, 2, { 6748, 76 } },   // wst_plr_chromatic_01_f
	{ 0x793ea94957802763ull, 0x793ea94957802763ull, 8, 1, { 6748, 76 } },   // wst_plr_chromatic_01_m
	{ 0xac02662210e40461ull, 0xac02662210e40461ull, 8, 2, { 216 } },   // wst_plr_clown_01_f
	{ 0xac0266221fb40461ull, 0xac0266221fb40461ull, 8, 1, { 5884 } },   // wst_plr_clown_01_m
	{ 0x2d6bebd0c3da469eull, 0x2d6bebd0c3da469eull, 8, 2, { 1274 } },   // wst_plr_conqueror_01_f
	{ 0x2d6bebd0cc8a469eull, 0x2d6bebd0cc8a469eull, 8, 1, { 1286 } },   // wst_plr_conqueror_01_m
	{ 0x96e2ebb4b5af9679ull, 0x96e2ebb4b5af9679ull, 8, 1, { 2361, 81 } },   // wst_plr_deputysherrif_01_m
	{ 0x0d866f9723b8e3c2ull, 0x0d866f9723b8e3c2ull, 8, 2, { 2940 } },   // wst_plr_digitalwatch_01_f
	{ 0x0d866f972ce8e3c2ull, 0x0d866f972ce8e3c2ull, 8, 1, { 2940 } },   // wst_plr_digitalwatch_01_m
	{ 0x5cb7bb11c7cfde8aull, 0x5cb7bb11c7cfde8aull, 8, 2, { 2938 } },   // wst_plr_dinosaurset_01_f
	{ 0x5cb7bb11c89fde8aull, 0x5cb7bb11c89fde8aull, 8, 1, { 2946 } },   // wst_plr_dinosaurset_01_m
	{ 0x301343a7f1776c50ull, 0x301343a7f1776c50ull, 8, 2, { 6264 } },   // wst_plr_electric_01_f
	{ 0x301343a7fe276c50ull, 0x301343a7fe276c50ull, 8, 1, { 6264 } },   // wst_plr_electric_01_m
	{ 0x7f0a92f07a763362ull, 0x7f0a92f07a763362ull, 8, 2, { 4842 } },   // wst_plr_faisety2_01_f
	{ 0x7f0a92f075263362ull, 0x7f0a92f075263362ull, 8, 1, { 4842 } },   // wst_plr_faisety2_01_m
	{ 0x50794454b6cb0eb2ull, 0x50794454b6cb0eb2ull, 8, 2, { 4552 } },   // wst_plr_firefighter_01_f
	{ 0x50794454b99b0eb2ull, 0x50794454b99b0eb2ull, 8, 1, { 4552 } },   // wst_plr_firefighter_01_m
	{ 0x81e2ba814fa81830ull, 0x81e2ba814fa81830ull, 8, 2, { 5544 } },   // wst_plr_glovesfingerless_01_f
	{ 0x81e2ba8140f81830ull, 0x81e2ba8140f81830ull, 8, 1, { 5544 } },   // wst_plr_glovesfingerless_01_m
	{ 0x81e2ba814fa81ae0ull, 0x81e2ba814fa81ae0ull, 8, 2, { 5936 } },   // wst_plr_glovesfingerless_02_f
	{ 0x81e2ba8140f81ae0ull, 0x81e2ba8140f81ae0ull, 8, 1, { 5936 } },   // wst_plr_glovesfingerless_02_m
	{ 0x47d7520a1e599d1bull, 0x47d7520a1e599d1bull, 8, 2, { 6872 } },   // wst_plr_gloveslatexarmor_01_f
	{ 0x47d7520a11099d1bull, 0x47d7520a11099d1bull, 8, 1, { 6872 } },   // wst_plr_gloveslatexarmor_01_m
	{ 0x4e73357244d54877ull, 0x4e73357244d54877ull, 8, 2, { 5542 } },   // wst_plr_glovesmixedwatch_01_f
	{ 0x4e7335724b854877ull, 0x4e7335724b854877ull, 8, 1, { 5542 } },   // wst_plr_glovesmixedwatch_01_m
	{ 0x2613eb9fae2d1587ull, 0x2613eb9fae2d1587ull, 8, 2, { 5922 } },   // wst_plr_glovespatches_01_f
	{ 0x2613eb9fa17d1587ull, 0x2613eb9fa17d1587ull, 8, 1, { 5922 } },   // wst_plr_glovespatches_01_m
	{ 0x0ef5125d4c7f0c80ull, 0x0ef5125d4c7f0c80ull, 8, 2, { 6836 } },   // wst_plr_gloveswoolarmor_01_f
	{ 0x0ef5125d432f0c80ull, 0x0ef5125d432f0c80ull, 8, 1, { 6836 } },   // wst_plr_gloveswoolarmor_01_m
	{ 0xa71ee7b989ede117ull, 0xa71ee7b989ede117ull, 8, 2, { 6032 } },   // wst_plr_glovesworkingarmor_01_f
	{ 0xa71ee7b986bde117ull, 0xa71ee7b986bde117ull, 8, 1, { 6032 } },   // wst_plr_glovesworkingarmor_01_m
	{ 0x32c95198fd88c4c8ull, 0x32c95198fd88c4c8ull, 8, 2, { 3400 } },   // wst_plr_guerrillamil_01_f
	{ 0x32c95198f2d8c4c8ull, 0x32c95198f2d8c4c8ull, 8, 1, { 3400 } },   // wst_plr_guerrillamil_01_m
	{ 0xcfd11d85ae223dbcull, 0xcfd11d85ae223dbcull, 8, 2, { 3184, 240 } },   // wst_plr_hamiltonwatch_01_f
	{ 0xcfd11d85a1723dbcull, 0xcfd11d85a1723dbcull, 8, 1, { 3184, 240 } },   // wst_plr_hamiltonwatch_01_m
	{ 0xb9b9573b6681b1d3ull, 0xb9b9573b6681b1d3ull, 8, 2, { 1682 } },   // wst_plr_journalist_01_f
	{ 0xb9b9573b69d1b1d3ull, 0xb9b9573b69d1b1d3ull, 8, 1, { 1682 } },   // wst_plr_journalist_01_m
	{ 0xcba30022d492ba0full, 0xcba30022d492ba0full, 8, 2, { 6170 } },   // wst_plr_kingncountry_01_f
	{ 0xcba30022dbc2ba0full, 0xcba30022dbc2ba0full, 8, 1, { 6166 } },   // wst_plr_kingncountry_01_m
	{ 0xe997b5193994454full, 0xe997b5193994454full, 8, 2, { 2928 } },   // wst_plr_leatherstraps_01_f
	{ 0xe997b51936c4454full, 0xe997b51936c4454full, 8, 1, { 2928 } },   // wst_plr_leatherstraps_01_m
	{ 0xe997b5193994479full, 0xe997b5193994479full, 8, 2, { 2804 } },   // wst_plr_leatherstraps_02_f
	{ 0xe997b51936c4479full, 0xe997b51936c4479full, 8, 1, { 2804 } },   // wst_plr_leatherstraps_02_m
	{ 0x7e1bf9fb2d54fd5aull, 0x7e1bf9fb2d54fd5aull, 8, 2, { 2688 } },   // wst_plr_leatherstrapteeth_03_f
	{ 0x7e1bf9fb2204fd5aull, 0x7e1bf9fb2204fd5aull, 8, 1, { 2688 } },   // wst_plr_leatherstrapteeth_03_m
	{ 0x1228c43e489c8dd0ull, 0x1228c43e489c8dd0ull, 8, 2, { 4040 } },   // wst_plr_lifeguard_01_f
	{ 0x1228c43e47cc8dd0ull, 0x1228c43e47cc8dd0ull, 8, 1, { 4040 } },   // wst_plr_lifeguard_01_m
	{ 0xac1e82e36784f761ull, 0xac1e82e36784f761ull, 8, 2, { 3052 } },   // wst_plr_lpset_01_f
	{ 0xac1e82e368d4f761ull, 0xac1e82e368d4f761ull, 8, 1, { 3052 } },   // wst_plr_lpset_01_m
	{ 0xb50646d7df67685cull, 0xb50646d7df67685cull, 8, 2, { 6664 } },   // wst_plr_mmagloves_01_f
	{ 0xb50646d7d037685cull, 0xb50646d7d037685cull, 8, 1, { 6664 } },   // wst_plr_mmagloves_01_m
	{ 0x221668181e962728ull, 0x221668181e962728ull, 8, 2, { 2674, 26 } },   // wst_plr_motherland_01_f
	{ 0x2216681811c62728ull, 0x2216681811c62728ull, 8, 1, { 2674, 26 } },   // wst_plr_motherland_01_m
	{ 0x7199aa9d7cb089c1ull, 0x7199aa9d7cb089c1ull, 8, 2, { 2562, 20 } },   // wst_plr_navyseal_01_f
	{ 0x7199aa9d73e089c1ull, 0x7199aa9d73e089c1ull, 8, 1, { 6252 } },   // wst_plr_navyseal_01_m
	{ 0xd018fcf6ecd12b97ull, 0xd018fcf6ecd12b97ull, 8, 2, { 5316 } },   // wst_plr_offworld_01_f
	{ 0xd018fcf6e3812b97ull, 0xd018fcf6e3812b97ull, 8, 1, { 5316 } },   // wst_plr_offworld_01_m
	{ 0xc9901d60d24b34a8ull, 0xc9901d60d24b34a8ull, 8, 2, { 3413 } },   // wst_plr_oldwest_01_f
	{ 0xc9901d60dd1b34a8ull, 0xc9901d60dd1b34a8ull, 8, 1, { 3413 } },   // wst_plr_oldwest_01_m
	{ 0x70e95ce44a4de5c5ull, 0x70e95ce44a4de5c5ull, 8, 2, { 4168 } },   // wst_plr_pegangear_01_f
	{ 0x70e95ce4451de5c5ull, 0x70e95ce4451de5c5ull, 8, 1, { 4144 } },   // wst_plr_pegangear_01_m
	{ 0x852c2915379cc0baull, 0x852c2915379cc0baull, 8, 2, { 3322 } },   // wst_plr_pirate_01_f
	{ 0x852c291538ccc0baull, 0x852c291538ccc0baull, 8, 1, { 3322 } },   // wst_plr_pirate_01_m
	{ 0x3bb1381dbed02d5cull, 0x3bb1381dbed02d5cull, 8, 2, { 4624 } },   // wst_plr_punkiragloves_01_f
	{ 0x3bb1381db1802d5cull, 0x3bb1381db1802d5cull, 8, 1, { 4624 } },   // wst_plr_punkiragloves_01_m
	{ 0x7841099ef8d5781eull, 0x7841099ef8d5781eull, 8, 2, { 2280 } },   // wst_plr_redrover_01_f
	{ 0x7841099ef785781eull, 0x7841099ef785781eull, 8, 1, { 2280 } },   // wst_plr_redrover_01_m
	{ 0xf3a005cb611453dfull, 0xf3a005cb611453dfull, 8, 2, { 128 } },   // wst_plr_rexcolt_01_f
	{ 0xf3a005cb6e4453dfull, 0xf3a005cb6e4453dfull, 8, 1, { 7736 } },   // wst_plr_rexcolt_01_m
	{ 0x008d7bab44fb8ad5ull, 0x008d7bab44fb8ad5ull, 8, 2, { 2414 } },   // wst_plr_ropeoutcast_01_f
	{ 0x008d7bab4bab8ad5ull, 0x008d7bab4bab8ad5ull, 8, 1, { 2414 } },   // wst_plr_ropeoutcast_01_m
	{ 0x3acd14af308e9f8full, 0x3acd14af308e9f8full, 8, 2, { 3124 } },   // wst_plr_seedgearset_01_f
	{ 0x3acd14af3fde9f8full, 0x3acd14af3fde9f8full, 8, 1, { 3124 } },   // wst_plr_seedgearset_01_m
	{ 0xba6bb7f8dfc0e793ull, 0xba6bb7f8dfc0e793ull, 8, 2, { 112 } },   // wst_plr_stealthsuit_01_f
	{ 0xba6bb7f8d090e793ull, 0xba6bb7f8d090e793ull, 8, 1, { 112 } },   // wst_plr_stealthsuit_01_m
	{ 0x98d00749c5c13fcbull, 0x98d00749c5c13fcbull, 8, 2, { 1701 } },   // wst_plr_student_01_f
	{ 0x98d00749ca913fcbull, 0x98d00749ca913fcbull, 8, 1, { 1701 } },   // wst_plr_student_01_m
	{ 0xb81913825a0017c7ull, 0xb81913825a0017c7ull, 8, 2, { 576 } },   // wst_plr_sweatband_01_f
	{ 0xb8191382555017c7ull, 0xb8191382555017c7ull, 8, 1, { 576 } },   // wst_plr_sweatband_01_m
	{ 0x227d2e04463e9f8full, 0x227d2e04463e9f8full, 8, 2, { 4037 } },   // wst_plr_vaasgearset_01_f
	{ 0x227d2e04496e9f8full, 0x227d2e04496e9f8full, 8, 1, { 4037 } },   // wst_plr_vaasgearset_01_m
	{ 0xdf493d7f92ce2d2bull, 0xdf493d7f92ce2d2bull, 8, 2, { 2726, 52 } },   // wst_plr_watchdoggranny_01_f
	{ 0xdf493d7f9d9e2d2bull, 0xdf493d7f9d9e2d2bull, 8, 1, { 2726, 52 } },   // wst_plr_watchdoggranny_01_m
	{ 0x9ba3a61d9b224056ull, 0x9ba3a61d9b224056ull, 8, 2, { 5940 } },   // wst_plr_wolf_01_f
	{ 0x9ba3a61d94724056ull, 0x9ba3a61d94724056ull, 8, 1, { 5940 } },   // wst_plr_wolf_01_m
	{ 0xc6c6a09b71eb6040ull, 0xc6c6a09b71eb6040ull, 8, 2, { 1994, 26 } },   // wst_plr_wristwatch_03_f
	{ 0xc6c6a09b7ebb6040ull, 0xc6c6a09b7ebb6040ull, 8, 1, { 1994, 26 } },   // wst_plr_wristwatch_03_m
	{ 0xef914c5fcefe60b3ull, 0xef914c5fcefe60b3ull, 8, 1, { 647 } },   // wst_uni_char055_01_m
	{ 0xef979304e6fe60b3ull, 0xef979304e6fe60b3ull, 8, 1, { 6808 } },   // wst_uni_char802_01_m
	{ 0xa4f22669d3def53cull, 0xa4f22669d3def53cull, 9, 3, { 1964 } },   // glv_ene_tacticalfingerless_01_u
	{ 0xa042114cb9d51c67ull, 0xa042114cb9d51c67ull, 10, 2, { 18691, 607 } },   // bkp_plr_high_06_f
	{ 0xa042114cb6851c67ull, 0xa042114cb6851c67ull, 10, 1, { 18691, 607 } },   // bkp_plr_high_06_m
	{ 0xec4b89e3607a524full, 0xec4b89e3607a524full, 10, 2, { 14958, 946 } },   // bkp_plr_low_06_f
	{ 0xec4b89e36f2a524full, 0xec4b89e36f2a524full, 10, 1, { 14958, 946 } },   // bkp_plr_low_06_m
	{ 0xa04582f095841877ull, 0xa04582f095841877ull, 10, 2, { 11914 } },   // bkp_plr_main_01_f
	{ 0xa04582f09ad41877ull, 0xa04582f09ad41877ull, 10, 1, { 11894, 32 } },   // bkp_plr_main_01_m
	{ 0xa04582f095841aa7ull, 0xa04582f095841aa7ull, 10, 2, { 12374 } },   // bkp_plr_main_02_f
	{ 0xa04582f09ad41aa7ull, 0xa04582f09ad41aa7ull, 10, 1, { 12378 } },   // bkp_plr_main_02_m
	{ 0xa04582f095841b17ull, 0xa04582f095841b17ull, 10, 2, { 13961 } },   // bkp_plr_main_03_f
	{ 0xa04582f09ad41b17ull, 0xa04582f09ad41b17ull, 10, 1, { 228 } },   // bkp_plr_main_03_m
	{ 0xa04582f095841f07ull, 0xa04582f095841f07ull, 10, 2, { 8615, 322, 144 } },   // bkp_plr_main_04_f
	{ 0xa04582f09ad41f07ull, 0xa04582f09ad41f07ull, 10, 1, { 8589, 322, 144 } },   // bkp_plr_main_04_m
	{ 0xa04582f095841dd7ull, 0xa04582f095841dd7ull, 10, 2, { 10708, 508 } },   // bkp_plr_main_07_f
	{ 0xa04582f09ad41dd7ull, 0xa04582f09ad41dd7ull, 10, 1, { 10708, 842 } },   // bkp_plr_main_07_m
	{ 0xa04582f095841447ull, 0xa04582f095841447ull, 10, 2, { 12460 } },   // bkp_plr_main_08_f
	{ 0xa04582f09ad41447ull, 0xa04582f09ad41447ull, 10, 1, { 12460 } },   // bkp_plr_main_08_m
	{ 0xec5c117c257a524full, 0xec5c117c257a524full, 10, 2, { 17892, 316 } },   // bkp_plr_mid_06_f
	{ 0xec5c117c2a2a524full, 0xec5c117c2a2a524full, 10, 1, { 17892, 316 } },   // bkp_plr_mid_06_m
	{ 0xc6b332c004efce3eull, 0x0000000000000000ull, 20, 2, { 6481, 1352 } },   // bod_plr_leftarm_01_f
	{ 0xc6b332c00bbfce3eull, 0x0000000000000000ull, 20, 1, { 6481, 1284 } },   // bod_plr_leftarm_01_m
	{ 0x5b72c789dc510048ull, 0x0000000000000000ull, 20, 2, { 5688 } },   // bod_plr_legs_01_f
	{ 0x5b72c789d3010048ull, 0x0000000000000000ull, 20, 1, { 5756 } },   // bod_plr_legs_01_m
	{ 0xca2b14148ebfe0a5ull, 0x0000000000000000ull, 20, 2, { 6481 } },   // bod_plr_rightarm_01_f
	{ 0xca2b141481efe0a5ull, 0x0000000000000000ull, 20, 1, { 6481 } },   // bod_plr_rightarm_01_m
};
// Where the main bones are among those of a part (by its triangles): hips, then left / right upper arm, forearm, hand, thigh, shin, foot; 255 = not there.
struct outfit_bones { uint16_t tris; uint8_t at[13]; };
static const outfit_bones BONES[] = {
	{ 102, { 0, 255, 255, 255, 255, 255, 255, 255, 2, 255, 255, 255, 255 } },
	{ 108, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 114, { 255, 255, 255, 255, 255, 255, 255, 255, 0, 255, 1, 255, 255 } },
	{ 115, { 0, 255, 255, 255, 255, 255, 255, 9, 3, 10, 4, 255, 255 } },
	{ 117, { 255, 255, 255, 255, 255, 255, 255, 8, 0, 9, 1, 255, 255 } },
	{ 118, { 0, 255, 255, 255, 255, 255, 255, 6, 2, 255, 255, 255, 255 } },
	{ 119, { 0, 255, 255, 255, 255, 255, 255, 14, 3, 15, 4, 16, 5 } },
	{ 123, { 255, 255, 255, 255, 255, 255, 255, 0, 255, 255, 255, 255, 255 } },
	{ 124, { 255, 255, 255, 255, 255, 255, 255, 0, 255, 255, 255, 255, 255 } },
	{ 130, { 255, 255, 255, 255, 255, 2, 255, 255, 255, 255, 255, 255, 255 } },
	{ 133, { 0, 255, 255, 255, 255, 255, 255, 255, 255, 5, 3, 6, 4 } },
	{ 134, { 0, 255, 255, 255, 255, 255, 255, 255, 255, 5, 3, 6, 4 } },
	{ 139, { 0, 255, 255, 255, 255, 255, 255, 9, 1, 10, 2, 11, 3 } },
	{ 140, { 255, 10, 0, 11, 1, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 141, { 0, 16, 5, 17, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 143, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 150, { 0, 17, 6, 18, 7, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 152, { 0, 255, 255, 255, 255, 255, 255, 11, 2, 12, 3, 13, 4 } },
	{ 153, { 0, 255, 255, 255, 255, 255, 255, 10, 2, 11, 3, 12, 4 } },
	{ 163, { 0, 255, 255, 255, 255, 255, 255, 10, 1, 11, 2, 255, 255 } },
	{ 168, { 0, 255, 255, 255, 255, 255, 255, 6, 4, 255, 255, 255, 255 } },
	{ 175, { 255, 255, 255, 255, 255, 255, 255, 255, 0, 255, 1, 255, 255 } },
	{ 176, { 0, 17, 7, 18, 8, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 177, { 0, 255, 255, 255, 255, 255, 255, 10, 1, 11, 2, 255, 255 } },
	{ 178, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 182, { 255, 255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 186, { 0, 16, 6, 17, 7, 255, 255, 37, 35, 255, 255, 255, 255 } },
	{ 193, { 0, 19, 7, 20, 8, 255, 255, 99, 92, 255, 255, 255, 255 } },
	{ 194, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 196, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 205, { 0, 13, 5, 14, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 208, { 255, 255, 255, 255, 255, 43, 3, 255, 255, 255, 255, 255, 255 } },
	{ 209, { 0, 15, 5, 16, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 214, { 0, 21, 6, 22, 7, 255, 255, 100, 93, 255, 255, 255, 255 } },
	{ 215, { 0, 21, 6, 22, 7, 255, 255, 81, 74, 255, 255, 255, 255 } },
	{ 216, { 255, 255, 255, 255, 255, 255, 1, 255, 255, 255, 255, 255, 255 } },
	{ 218, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 222, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 229, { 255, 255, 1, 255, 2, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 230, { 255, 255, 255, 255, 255, 255, 255, 255, 0, 255, 1, 255, 255 } },
	{ 240, { 255, 255, 255, 255, 255, 255, 255, 8, 0, 9, 1, 255, 255 } },
	{ 248, { 255, 255, 255, 255, 255, 255, 255, 0, 255, 255, 255, 255, 255 } },
	{ 256, { 0, 255, 255, 255, 255, 255, 255, 5, 2, 255, 255, 255, 255 } },
	{ 258, { 0, 255, 255, 255, 255, 255, 255, 255, 255, 5, 3, 6, 4 } },
	{ 268, { 0, 255, 255, 255, 255, 255, 255, 5, 3, 255, 255, 255, 255 } },
	{ 270, { 0, 255, 255, 255, 255, 255, 255, 6, 4, 255, 255, 255, 255 } },
	{ 279, { 0, 255, 255, 255, 255, 255, 255, 10, 1, 11, 2, 12, 255 } },
	{ 288, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 299, { 255, 255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 300, { 255, 255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 302, { 0, 255, 255, 255, 255, 255, 255, 9, 1, 10, 2, 11, 3 } },
	{ 303, { 0, 17, 6, 18, 7, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 310, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 311, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 318, { 255, 255, 255, 255, 255, 18, 3, 255, 255, 255, 255, 255, 255 } },
	{ 327, { 255, 255, 1, 255, 2, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 336, { 0, 9, 6, 10, 255, 255, 255, 26, 24, 255, 255, 255, 255 } },
	{ 338, { 0, 255, 255, 255, 255, 255, 255, 255, 4, 255, 255, 255, 255 } },
	{ 339, { 0, 9, 6, 255, 255, 255, 255, 25, 23, 255, 255, 255, 255 } },
	{ 348, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 364, { 0, 255, 255, 255, 255, 255, 255, 6, 4, 255, 255, 255, 255 } },
	{ 366, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 373, { 0, 255, 255, 255, 255, 255, 255, 255, 1, 255, 255, 255, 255 } },
	{ 416, { 0, 255, 255, 255, 255, 255, 255, 4, 255, 255, 255, 255, 255 } },
	{ 419, { 255, 255, 255, 255, 255, 4, 255, 255, 255, 255, 255, 255, 255 } },
	{ 421, { 255, 3, 255, 4, 255, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 433, { 255, 3, 255, 4, 255, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 438, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 440, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 446, { 0, 12, 5, 13, 6, 255, 255, 23, 21, 255, 255, 255, 255 } },
	{ 450, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 457, { 255, 255, 255, 255, 255, 255, 255, 255, 0, 255, 1, 255, 255 } },
	{ 460, { 255, 255, 255, 255, 255, 255, 255, 255, 0, 255, 1, 255, 255 } },
	{ 469, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 488, { 255, 255, 255, 255, 255, 25, 4, 255, 255, 255, 255, 255, 255 } },
	{ 491, { 255, 255, 255, 255, 255, 25, 4, 255, 255, 255, 255, 255, 255 } },
	{ 496, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 497, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 498, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0, 255, 1 } },
	{ 500, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 502, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 504, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 508, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 2, 0 } },
	{ 510, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 515, { 0, 255, 255, 255, 255, 255, 255, 5, 2, 255, 255, 255, 255 } },
	{ 516, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 519, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 6, 0, 7, 1 } },
	{ 532, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 538, { 0, 255, 255, 255, 255, 255, 255, 11, 1, 12, 2, 13, 3 } },
	{ 540, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 542, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 548, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 551, { 0, 255, 255, 255, 255, 255, 255, 13, 4, 14, 5, 255, 255 } },
	{ 554, { 0, 255, 255, 255, 255, 255, 255, 11, 1, 12, 2, 13, 3 } },
	{ 563, { 0, 255, 255, 255, 255, 255, 255, 9, 1, 10, 2, 11, 3 } },
	{ 565, { 0, 20, 8, 21, 9, 255, 12, 39, 37, 255, 255, 255, 255 } },
	{ 566, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 579, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 580, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 586, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 595, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 601, { 255, 255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 602, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 603, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 612, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 614, { 0, 255, 255, 255, 255, 255, 255, 8, 1, 9, 2, 255, 255 } },
	{ 626, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 630, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 636, { 255, 255, 255, 255, 255, 18, 3, 255, 255, 255, 255, 255, 255 } },
	{ 638, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 640, { 255, 255, 255, 255, 255, 18, 3, 255, 255, 255, 255, 255, 255 } },
	{ 642, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 650, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 651, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 658, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 660, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 662, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 667, { 0, 14, 5, 15, 6, 255, 255, 26, 255, 255, 255, 255, 255 } },
	{ 670, { 255, 255, 255, 255, 255, 20, 3, 255, 255, 255, 255, 255, 255 } },
	{ 674, { 0, 9, 6, 255, 255, 255, 255, 16, 14, 255, 255, 255, 255 } },
	{ 678, { 0, 255, 255, 255, 255, 255, 255, 11, 4, 255, 255, 255, 255 } },
	{ 686, { 255, 255, 255, 255, 255, 255, 4, 255, 255, 255, 255, 255, 255 } },
	{ 696, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 698, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 701, { 0, 16, 9, 17, 10, 20, 255, 255, 255, 255, 255, 255, 255 } },
	{ 704, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 705, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 710, { 0, 255, 255, 255, 255, 255, 255, 10, 1, 11, 2, 255, 255 } },
	{ 711, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 712, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 718, { 0, 255, 255, 255, 255, 255, 255, 8, 1, 9, 2, 255, 255 } },
	{ 729, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 730, { 255, 255, 255, 255, 255, 4, 255, 255, 255, 255, 255, 255, 255 } },
	{ 739, { 0, 15, 5, 16, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 743, { 0, 255, 255, 255, 255, 255, 255, 11, 2, 255, 3, 255, 255 } },
	{ 744, { 0, 255, 255, 255, 255, 255, 255, 11, 2, 255, 3, 255, 255 } },
	{ 745, { 0, 255, 255, 255, 255, 255, 255, 255, 1, 255, 255, 255, 255 } },
	{ 746, { 0, 255, 255, 255, 255, 255, 255, 255, 1, 255, 255, 255, 255 } },
	{ 751, { 0, 255, 255, 255, 255, 255, 255, 8, 1, 9, 2, 255, 255 } },
	{ 759, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 760, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 762, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 780, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 782, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 784, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 789, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 802, { 0, 11, 7, 255, 255, 255, 255, 22, 20, 255, 255, 255, 255 } },
	{ 812, { 255, 255, 255, 255, 255, 9, 255, 255, 255, 255, 255, 255, 255 } },
	{ 814, { 255, 255, 255, 255, 255, 9, 255, 255, 255, 255, 255, 255, 255 } },
	{ 815, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 817, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 818, { 0, 16, 12, 255, 255, 255, 255, 30, 28, 255, 255, 255, 255 } },
	{ 829, { 255, 1, 255, 2, 255, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 830, { 255, 255, 255, 255, 255, 14, 255, 255, 255, 255, 255, 255, 255 } },
	{ 841, { 255, 255, 255, 255, 255, 4, 255, 255, 255, 255, 255, 255, 255 } },
	{ 842, { 255, 3, 255, 4, 255, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 844, { 0, 17, 6, 18, 7, 255, 255, 34, 32, 255, 255, 255, 255 } },
	{ 846, { 0, 16, 5, 17, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 851, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 852, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 854, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 866, { 255, 3, 255, 4, 255, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 872, { 0, 18, 7, 19, 8, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 873, { 0, 15, 9, 255, 255, 255, 255, 29, 27, 255, 255, 255, 255 } },
	{ 876, { 0, 22, 11, 23, 12, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 879, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 885, { 0, 17, 6, 18, 7, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 892, { 0, 12, 5, 13, 6, 255, 255, 23, 21, 255, 255, 255, 255 } },
	{ 899, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 904, { 0, 255, 255, 255, 255, 255, 255, 10, 3, 11, 4, 255, 255 } },
	{ 906, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 913, { 255, 255, 255, 255, 255, 255, 255, 255, 0, 255, 1, 255, 255 } },
	{ 916, { 255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 919, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 14, 255 } },
	{ 925, { 0, 255, 255, 255, 255, 255, 255, 10, 3, 11, 4, 255, 255 } },
	{ 931, { 0, 12, 4, 13, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 932, { 0, 12, 4, 13, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 942, { 0, 255, 255, 255, 255, 255, 255, 12, 255, 255, 255, 255, 255 } },
	{ 943, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 255, 3, 255, 255 } },
	{ 945, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 953, { 0, 13, 5, 14, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 982, { 255, 255, 255, 255, 255, 25, 4, 255, 255, 255, 255, 255, 255 } },
	{ 983, { 255, 255, 255, 255, 255, 25, 4, 255, 255, 255, 255, 255, 255 } },
	{ 985, { 0, 255, 255, 255, 255, 255, 255, 255, 2, 255, 255, 255, 255 } },
	{ 990, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 994, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 996, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0, 255, 1 } },
	{ 997, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1000, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1004, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1006, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1010, { 255, 255, 255, 255, 255, 5, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1015, { 0, 16, 5, 17, 6, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 1016, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1020, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 2, 0 } },
	{ 1022, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1030, { 0, 255, 255, 255, 255, 255, 255, 5, 2, 255, 255, 255, 255 } },
	{ 1038, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1040, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 6, 0, 7, 1 } },
	{ 1046, { 0, 7, 4, 255, 255, 255, 255, 255, 12, 255, 255, 255, 255 } },
	{ 1050, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1061, { 0, 8, 5, 255, 255, 255, 255, 15, 13, 255, 255, 255, 255 } },
	{ 1063, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1064, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1066, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1086, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1091, { 0, 20, 6, 21, 7, 26, 12, 255, 255, 255, 255, 255, 255 } },
	{ 1096, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1102, { 0, 255, 255, 255, 255, 255, 255, 13, 4, 14, 5, 255, 255 } },
	{ 1108, { 0, 15, 9, 255, 255, 255, 255, 31, 27, 255, 255, 255, 255 } },
	{ 1109, { 0, 17, 9, 18, 10, 255, 255, 35, 31, 255, 255, 255, 255 } },
	{ 1113, { 0, 255, 255, 255, 255, 255, 255, 15, 4, 16, 5, 17, 6 } },
	{ 1121, { 255, 255, 255, 255, 255, 255, 255, 9, 0, 10, 1, 255, 255 } },
	{ 1124, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1125, { 0, 17, 6, 18, 7, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 1148, { 255, 255, 255, 0, 255, 5, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1152, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 1156, { 255, 255, 255, 255, 255, 38, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1160, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 1161, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1166, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1176, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1180, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1187, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 1192, { 255, 255, 255, 255, 255, 255, 255, 3, 255, 255, 0, 255, 255 } },
	{ 1196, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1204, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1207, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1209, { 255, 255, 255, 255, 0, 46, 5, 255, 255, 255, 255, 255, 255 } },
	{ 1217, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 1218, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 1221, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 1222, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 1224, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1228, { 0, 14, 6, 15, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1230, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 1231, { 0, 255, 255, 255, 255, 255, 255, 8, 1, 9, 2, 255, 255 } },
	{ 1232, { 0, 255, 255, 255, 255, 255, 255, 8, 1, 9, 2, 255, 255 } },
	{ 1238, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1240, { 0, 13, 5, 14, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1245, { 0, 255, 4, 255, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1246, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 1250, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 1252, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1255, { 0, 22, 8, 23, 9, 27, 14, 255, 255, 255, 255, 255, 255 } },
	{ 1258, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 1263, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 1264, { 0, 18, 9, 19, 10, 255, 255, 35, 33, 255, 255, 255, 255 } },
	{ 1266, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 255, 255 } },
	{ 1268, { 0, 14, 6, 15, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1270, { 0, 17, 9, 18, 10, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1284, { 0, 7, 4, 255, 255, 255, 255, 14, 12, 255, 255, 255, 255 } },
	{ 1286, { 255, 255, 255, 255, 255, 18, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1290, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1292, { 255, 255, 255, 255, 255, 255, 255, 8, 0, 9, 1, 10, 2 } },
	{ 1294, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 1298, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 1302, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1304, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1308, { 0, 15, 6, 16, 7, 255, 255, 29, 27, 255, 255, 255, 255 } },
	{ 1310, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 1311, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1313, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 1315, { 0, 20, 9, 21, 10, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1318, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1324, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 1328, { 255, 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1333, { 0, 14, 5, 15, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1334, { 0, 22, 8, 23, 9, 28, 14, 255, 255, 255, 255, 255, 255 } },
	{ 1336, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1339, { 0, 21, 6, 22, 7, 27, 12, 255, 255, 255, 255, 255, 255 } },
	{ 1342, { 255, 255, 255, 255, 255, 20, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1344, { 255, 255, 255, 255, 255, 20, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1348, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1349, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 255, 255 } },
	{ 1350, { 0, 9, 6, 255, 255, 255, 255, 16, 14, 255, 255, 255, 255 } },
	{ 1351, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 1352, { 0, 7, 4, 255, 255, 255, 255, 14, 12, 255, 255, 255, 255 } },
	{ 1357, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1364, { 0, 255, 255, 255, 255, 255, 255, 11, 4, 255, 255, 255, 255 } },
	{ 1366, { 0, 13, 5, 14, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1369, { 0, 255, 6, 255, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1372, { 0, 15, 4, 16, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1375, { 255, 255, 255, 255, 255, 255, 4, 255, 255, 255, 255, 255, 255 } },
	{ 1385, { 255, 255, 255, 255, 255, 38, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1387, { 0, 16, 5, 17, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1389, { 0, 16, 5, 17, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1400, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 1401, { 0, 16, 10, 17, 255, 20, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1410, { 0, 255, 255, 255, 255, 255, 255, 8, 2, 255, 3, 255, 255 } },
	{ 1411, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 1412, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1418, { 255, 255, 255, 255, 255, 37, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1420, { 0, 17, 7, 18, 8, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 1425, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 1426, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 1436, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1439, { 0, 255, 255, 255, 255, 255, 255, 8, 1, 9, 2, 255, 255 } },
	{ 1442, { 0, 14, 6, 15, 7, 255, 255, 26, 24, 255, 255, 255, 255 } },
	{ 1444, { 0, 255, 255, 15, 4, 21, 9, 255, 255, 255, 255, 255, 255 } },
	{ 1457, { 0, 15, 6, 16, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1463, { 255, 255, 255, 255, 255, 4, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1464, { 255, 255, 255, 255, 255, 4, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1465, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 1472, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1476, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1479, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 1488, { 0, 255, 255, 255, 255, 255, 255, 11, 2, 255, 3, 255, 255 } },
	{ 1492, { 0, 255, 255, 255, 255, 255, 255, 255, 1, 255, 255, 255, 255 } },
	{ 1495, { 0, 17, 6, 18, 7, 255, 255, 33, 31, 255, 255, 255, 255 } },
	{ 1506, { 255, 255, 255, 43, 0, 48, 5, 255, 255, 255, 255, 255, 255 } },
	{ 1508, { 255, 255, 255, 43, 0, 48, 5, 255, 255, 255, 255, 255, 255 } },
	{ 1517, { 0, 255, 255, 255, 255, 255, 255, 14, 3, 15, 4, 16, 5 } },
	{ 1525, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 1531, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 1532, { 0, 255, 255, 255, 255, 255, 255, 4, 255, 255, 255, 255, 255 } },
	{ 1540, { 0, 255, 255, 255, 255, 255, 255, 255, 4, 255, 5, 255, 6 } },
	{ 1561, { 255, 255, 255, 255, 255, 10, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1564, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 1568, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1579, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1601, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 1602, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1621, { 0, 18, 7, 19, 8, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1626, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1628, { 255, 255, 255, 255, 255, 9, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1646, { 0, 255, 255, 255, 255, 255, 255, 255, 2, 255, 255, 255, 255 } },
	{ 1660, { 255, 255, 255, 255, 255, 14, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1664, { 255, 255, 255, 255, 255, 36, 4, 255, 255, 255, 255, 255, 255 } },
	{ 1666, { 255, 255, 255, 255, 255, 36, 4, 255, 255, 255, 255, 255, 255 } },
	{ 1672, { 0, 17, 12, 255, 255, 255, 255, 31, 29, 255, 255, 255, 255 } },
	{ 1680, { 0, 8, 5, 255, 255, 255, 255, 15, 13, 255, 255, 255, 255 } },
	{ 1684, { 255, 3, 255, 4, 255, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1686, { 0, 8, 5, 255, 255, 255, 255, 16, 14, 255, 255, 255, 255 } },
	{ 1691, { 0, 17, 6, 18, 7, 255, 255, 34, 32, 255, 255, 255, 255 } },
	{ 1692, { 0, 16, 5, 17, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1696, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 1705, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1706, { 255, 255, 255, 255, 255, 46, 4, 255, 255, 255, 255, 255, 255 } },
	{ 1707, { 255, 255, 255, 255, 255, 46, 4, 255, 255, 255, 255, 255, 255 } },
	{ 1714, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1718, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1726, { 255, 255, 255, 5, 0, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1735, { 255, 3, 255, 4, 255, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1746, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1747, { 0, 19, 8, 20, 9, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1752, { 0, 12, 6, 13, 255, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1755, { 0, 22, 11, 23, 12, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1757, { 0, 21, 7, 22, 8, 27, 13, 255, 255, 255, 255, 255, 255 } },
	{ 1758, { 0, 21, 7, 22, 8, 27, 13, 255, 255, 255, 255, 255, 255 } },
	{ 1764, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1771, { 0, 17, 6, 18, 7, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 1774, { 255, 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255 } },
	{ 1780, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1781, { 0, 23, 9, 24, 10, 27, 15, 255, 255, 255, 255, 255, 255 } },
	{ 1783, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1784, { 0, 12, 5, 13, 6, 255, 255, 23, 21, 255, 255, 255, 255 } },
	{ 1790, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1799, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1808, { 0, 255, 255, 255, 255, 255, 255, 10, 3, 11, 4, 255, 255 } },
	{ 1812, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1825, { 0, 11, 5, 255, 255, 255, 255, 21, 19, 255, 255, 255, 255 } },
	{ 1840, { 0, 255, 255, 255, 255, 255, 255, 6, 2, 255, 255, 255, 255 } },
	{ 1844, { 0, 26, 11, 27, 12, 32, 17, 255, 255, 255, 255, 255, 255 } },
	{ 1850, { 0, 255, 255, 255, 255, 255, 255, 10, 3, 11, 4, 255, 255 } },
	{ 1861, { 0, 255, 255, 255, 255, 255, 255, 9, 3, 10, 4, 255, 255 } },
	{ 1863, { 0, 255, 255, 255, 255, 255, 255, 16, 14, 255, 255, 255, 255 } },
	{ 1865, { 0, 12, 4, 13, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1866, { 0, 12, 4, 13, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1868, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 1870, { 0, 255, 255, 255, 255, 255, 255, 15, 4, 16, 5, 17, 6 } },
	{ 1884, { 0, 255, 255, 255, 255, 255, 255, 12, 4, 13, 5, 255, 255 } },
	{ 1885, { 0, 19, 9, 20, 10, 255, 255, 36, 34, 255, 255, 255, 255 } },
	{ 1887, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 255, 3, 255, 255 } },
	{ 1892, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1894, { 0, 21, 10, 22, 11, 255, 255, 40, 38, 255, 255, 255, 255 } },
	{ 1898, { 0, 17, 9, 18, 10, 255, 255, 35, 33, 255, 255, 255, 255 } },
	{ 1905, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 14, 255 } },
	{ 1909, { 0, 13, 5, 14, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1937, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 255, 255 } },
	{ 1941, { 0, 19, 9, 20, 10, 255, 255, 39, 37, 255, 255, 255, 255 } },
	{ 1951, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 255, 255 } },
	{ 1952, { 0, 255, 255, 255, 255, 255, 255, 14, 3, 15, 4, 16, 5 } },
	{ 1955, { 0, 17, 9, 18, 10, 255, 255, 38, 36, 255, 255, 255, 255 } },
	{ 1956, { 0, 19, 9, 20, 10, 255, 255, 39, 37, 255, 255, 255, 255 } },
	{ 1970, { 0, 255, 255, 255, 255, 255, 255, 255, 2, 255, 255, 255, 255 } },
	{ 1971, { 0, 255, 255, 255, 255, 255, 255, 255, 2, 255, 255, 255, 255 } },
	{ 1972, { 0, 255, 255, 255, 255, 255, 255, 15, 4, 16, 5, 17, 6 } },
	{ 1978, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 1982, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 1992, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 1994, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 1996, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2000, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2011, { 0, 29, 13, 30, 14, 35, 19, 52, 50, 255, 255, 255, 255 } },
	{ 2012, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2014, { 0, 28, 12, 29, 13, 34, 18, 52, 50, 255, 255, 255, 255 } },
	{ 2017, { 255, 255, 255, 255, 0, 36, 4, 255, 255, 255, 255, 255, 255 } },
	{ 2022, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2031, { 0, 16, 5, 17, 6, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 2044, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2047, { 0, 17, 9, 18, 10, 255, 255, 38, 36, 255, 255, 255, 255 } },
	{ 2064, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 2, 0 } },
	{ 2065, { 0, 16, 5, 17, 6, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 2070, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 2081, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 6, 0, 7, 1 } },
	{ 2082, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 2092, { 0, 7, 4, 255, 255, 255, 255, 255, 12, 255, 255, 255, 255 } },
	{ 2102, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2124, { 0, 8, 5, 255, 255, 255, 255, 15, 13, 255, 255, 255, 255 } },
	{ 2128, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2132, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2160, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 2172, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2174, { 0, 17, 9, 18, 10, 255, 255, 33, 31, 255, 255, 255, 255 } },
	{ 2178, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2180, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2185, { 0, 20, 6, 21, 7, 26, 12, 255, 255, 255, 255, 255, 255 } },
	{ 2192, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2207, { 0, 255, 255, 255, 255, 255, 255, 13, 4, 14, 5, 255, 255 } },
	{ 2224, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 14, 5 } },
	{ 2226, { 0, 255, 255, 255, 255, 255, 255, 15, 4, 16, 5, 17, 6 } },
	{ 2227, { 0, 255, 255, 255, 255, 255, 255, 11, 2, 255, 3, 255, 255 } },
	{ 2233, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 6, 0, 7, 1 } },
	{ 2234, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2244, { 255, 255, 255, 255, 255, 255, 255, 9, 0, 10, 1, 255, 255 } },
	{ 2246, { 0, 21, 9, 22, 10, 255, 13, 40, 38, 255, 255, 255, 255 } },
	{ 2248, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2253, { 0, 17, 6, 18, 7, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 2271, { 0, 22, 11, 23, 12, 255, 255, 41, 39, 255, 255, 255, 255 } },
	{ 2281, { 0, 22, 11, 23, 12, 255, 255, 42, 40, 255, 255, 255, 255 } },
	{ 2286, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 2296, { 255, 255, 255, 0, 255, 5, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2304, { 0, 21, 10, 22, 11, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2308, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 2311, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2312, { 255, 255, 255, 255, 255, 38, 3, 255, 255, 255, 255, 255, 255 } },
	{ 2313, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2320, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 2324, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2330, { 0, 255, 255, 255, 255, 255, 255, 12, 4, 13, 5, 255, 255 } },
	{ 2334, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2348, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2354, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2361, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2376, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 2377, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2383, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 2386, { 255, 255, 255, 255, 255, 255, 255, 3, 255, 255, 0, 255, 255 } },
	{ 2387, { 255, 255, 255, 255, 255, 255, 255, 3, 255, 255, 0, 255, 255 } },
	{ 2389, { 0, 255, 255, 255, 255, 255, 255, 255, 4, 255, 255, 255, 255 } },
	{ 2396, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2410, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2414, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2420, { 255, 255, 255, 255, 0, 46, 5, 255, 255, 255, 255, 255, 255 } },
	{ 2421, { 255, 255, 255, 255, 0, 46, 5, 255, 255, 255, 255, 255, 255 } },
	{ 2434, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 2437, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 2444, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 2450, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2458, { 0, 14, 6, 15, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2464, { 0, 255, 255, 255, 255, 255, 255, 8, 1, 9, 2, 255, 255 } },
	{ 2468, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 2469, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 2480, { 0, 13, 5, 14, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2482, { 0, 255, 255, 255, 255, 255, 255, 255, 1, 255, 2, 255, 255 } },
	{ 2492, { 0, 255, 4, 255, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2496, { 0, 17, 5, 18, 6, 255, 9, 255, 255, 255, 255, 255, 255 } },
	{ 2504, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 2519, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 2529, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 2530, { 0, 18, 9, 19, 10, 255, 255, 35, 33, 255, 255, 255, 255 } },
	{ 2534, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 255, 255 } },
	{ 2540, { 0, 14, 6, 15, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2544, { 0, 17, 9, 18, 10, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2551, { 0, 16, 5, 17, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2562, { 255, 255, 255, 255, 255, 2, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2582, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2584, { 255, 255, 255, 255, 255, 255, 255, 8, 0, 9, 1, 10, 2 } },
	{ 2590, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 2596, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 2604, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2609, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2611, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2616, { 0, 15, 6, 16, 7, 255, 255, 29, 27, 255, 255, 255, 255 } },
	{ 2628, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 2630, { 0, 20, 9, 21, 10, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2638, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2650, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 2656, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 2666, { 0, 14, 5, 15, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2668, { 0, 22, 8, 23, 9, 28, 14, 255, 255, 255, 255, 255, 255 } },
	{ 2670, { 0, 14, 5, 15, 6, 255, 255, 26, 255, 255, 255, 255, 255 } },
	{ 2679, { 0, 21, 6, 22, 7, 27, 12, 255, 255, 255, 255, 255, 255 } },
	{ 2688, { 255, 255, 255, 255, 255, 20, 3, 255, 255, 255, 255, 255, 255 } },
	{ 2696, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2700, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 255, 255 } },
	{ 2713, { 0, 255, 255, 255, 255, 255, 255, 7, 1, 8, 2, 255, 255 } },
	{ 2725, { 0, 255, 255, 255, 255, 255, 255, 7, 1, 8, 2, 255, 255 } },
	{ 2732, { 0, 13, 5, 14, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2738, { 0, 255, 6, 255, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2742, { 0, 255, 255, 255, 255, 255, 255, 11, 2, 12, 3, 255, 255 } },
	{ 2746, { 0, 15, 4, 16, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2752, { 255, 255, 255, 255, 255, 255, 4, 255, 255, 255, 255, 255, 255 } },
	{ 2760, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2765, { 0, 255, 4, 255, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2771, { 255, 255, 255, 255, 255, 38, 3, 255, 255, 255, 255, 255, 255 } },
	{ 2777, { 0, 16, 5, 17, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2778, { 0, 16, 5, 17, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2804, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2808, { 0, 16, 255, 17, 255, 20, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2812, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2823, { 0, 255, 255, 255, 255, 255, 255, 8, 2, 255, 3, 255, 255 } },
	{ 2832, { 0, 255, 255, 255, 255, 255, 255, 255, 4, 255, 5, 255, 6 } },
	{ 2833, { 0, 17, 7, 18, 8, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 2838, { 255, 255, 255, 255, 255, 37, 3, 255, 255, 255, 255, 255, 255 } },
	{ 2840, { 255, 255, 255, 255, 255, 37, 3, 255, 255, 255, 255, 255, 255 } },
	{ 2841, { 0, 17, 7, 18, 8, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 2852, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 2874, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 2878, { 0, 255, 255, 255, 255, 255, 255, 8, 1, 9, 2, 255, 255 } },
	{ 2879, { 0, 16, 6, 17, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2883, { 0, 16, 6, 17, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2889, { 0, 255, 255, 15, 4, 21, 9, 255, 255, 255, 255, 255, 255 } },
	{ 2890, { 0, 255, 255, 15, 4, 21, 9, 255, 255, 255, 255, 255, 255 } },
	{ 2893, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2915, { 0, 15, 6, 16, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2916, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2931, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 2936, { 255, 255, 255, 255, 255, 25, 4, 255, 255, 255, 255, 255, 255 } },
	{ 2938, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2942, { 0, 15, 5, 16, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2946, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2958, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 2959, { 0, 15, 5, 16, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 2961, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 4, 0, 5, 1 } },
	{ 2970, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 2990, { 0, 17, 6, 18, 7, 255, 255, 33, 31, 255, 255, 255, 255 } },
	{ 3015, { 255, 255, 255, 43, 0, 48, 5, 255, 255, 255, 255, 255, 255 } },
	{ 3016, { 255, 255, 255, 43, 0, 48, 5, 255, 255, 255, 255, 255, 255 } },
	{ 3050, { 0, 21, 9, 22, 10, 25, 13, 40, 255, 255, 255, 255, 255 } },
	{ 3080, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 3083, { 0, 255, 255, 255, 255, 255, 255, 255, 4, 255, 5, 255, 6 } },
	{ 3084, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 3124, { 255, 255, 255, 255, 255, 10, 3, 255, 255, 255, 255, 255, 255 } },
	{ 3129, { 0, 19, 7, 20, 8, 255, 255, 106, 99, 255, 255, 255, 255 } },
	{ 3131, { 255, 255, 255, 255, 255, 46, 4, 255, 255, 255, 255, 255, 255 } },
	{ 3138, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3160, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 3167, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3203, { 0, 255, 5, 255, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3220, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3232, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3244, { 0, 18, 7, 19, 8, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3256, { 255, 255, 255, 255, 255, 9, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3294, { 0, 255, 255, 255, 255, 255, 255, 255, 2, 255, 255, 255, 255 } },
	{ 3314, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 3322, { 255, 255, 255, 255, 255, 14, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3331, { 255, 255, 255, 255, 255, 37, 4, 255, 255, 255, 255, 255, 255 } },
	{ 3332, { 255, 255, 255, 255, 255, 37, 4, 255, 255, 255, 255, 255, 255 } },
	{ 3351, { 0, 15, 5, 16, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3353, { 0, 13, 5, 14, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3362, { 0, 8, 5, 255, 255, 255, 255, 15, 13, 255, 255, 255, 255 } },
	{ 3372, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 3374, { 0, 8, 5, 255, 255, 255, 255, 16, 14, 255, 255, 255, 255 } },
	{ 3392, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 14, 255 } },
	{ 3405, { 0, 16, 9, 17, 10, 255, 255, 29, 255, 255, 255, 255, 255 } },
	{ 3413, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3416, { 255, 255, 255, 255, 255, 46, 4, 255, 255, 255, 255, 255, 255 } },
	{ 3417, { 255, 255, 255, 255, 255, 46, 4, 255, 255, 255, 255, 255, 255 } },
	{ 3434, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 3436, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 3494, { 0, 19, 8, 20, 9, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3497, { 0, 16, 10, 255, 255, 255, 255, 30, 28, 255, 255, 255, 255 } },
	{ 3505, { 0, 12, 6, 13, 255, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3507, { 0, 14, 6, 15, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3510, { 0, 22, 11, 23, 12, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3516, { 0, 21, 7, 22, 8, 27, 13, 255, 255, 255, 255, 255, 255 } },
	{ 3542, { 0, 17, 6, 18, 7, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 3562, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3563, { 0, 23, 9, 24, 10, 27, 15, 255, 255, 255, 255, 255, 255 } },
	{ 3571, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3580, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3600, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 3620, { 0, 255, 255, 255, 255, 255, 255, 255, 4, 255, 5, 255, 6 } },
	{ 3625, { 0, 255, 5, 16, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3638, { 0, 16, 9, 17, 10, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3688, { 0, 26, 11, 27, 12, 32, 17, 255, 255, 255, 255, 255, 255 } },
	{ 3703, { 0, 255, 255, 255, 255, 255, 255, 11, 3, 12, 4, 255, 255 } },
	{ 3719, { 0, 255, 255, 255, 255, 255, 255, 13, 11, 255, 255, 255, 255 } },
	{ 3723, { 0, 255, 255, 255, 255, 255, 255, 9, 3, 10, 4, 255, 255 } },
	{ 3727, { 0, 255, 255, 255, 255, 255, 255, 16, 14, 255, 255, 255, 255 } },
	{ 3733, { 0, 12, 4, 13, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3738, { 0, 255, 255, 255, 255, 255, 255, 6, 2, 255, 255, 255, 255 } },
	{ 3771, { 0, 19, 9, 20, 10, 255, 255, 37, 35, 255, 255, 255, 255 } },
	{ 3775, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 255, 3, 255, 255 } },
	{ 3784, { 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255 } },
	{ 3788, { 0, 21, 10, 22, 11, 255, 255, 40, 38, 255, 255, 255, 255 } },
	{ 3797, { 0, 17, 9, 18, 10, 255, 255, 35, 33, 255, 255, 255, 255 } },
	{ 3814, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 14, 255 } },
	{ 3867, { 255, 255, 255, 255, 255, 38, 3, 255, 255, 255, 255, 255, 255 } },
	{ 3873, { 0, 19, 9, 20, 10, 255, 255, 39, 37, 255, 255, 255, 255 } },
	{ 3883, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 255, 255 } },
	{ 3891, { 0, 17, 9, 18, 10, 255, 255, 38, 36, 255, 255, 255, 255 } },
	{ 3905, { 0, 255, 255, 255, 255, 255, 255, 14, 3, 15, 4, 16, 5 } },
	{ 3908, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 255, 255 } },
	{ 3924, { 0, 19, 9, 20, 10, 255, 255, 39, 37, 255, 255, 255, 255 } },
	{ 3942, { 0, 255, 255, 255, 255, 255, 255, 255, 2, 255, 255, 255, 255 } },
	{ 3945, { 0, 255, 255, 255, 255, 255, 255, 15, 4, 16, 5, 17, 6 } },
	{ 4023, { 0, 29, 13, 30, 14, 35, 19, 52, 50, 255, 255, 255, 255 } },
	{ 4031, { 0, 29, 13, 30, 14, 35, 19, 53, 51, 255, 255, 255, 255 } },
	{ 4037, { 255, 255, 255, 255, 0, 36, 4, 255, 255, 255, 255, 255, 255 } },
	{ 4040, { 255, 255, 255, 255, 255, 5, 255, 255, 255, 255, 255, 255, 255 } },
	{ 4062, { 0, 16, 5, 17, 6, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 4084, { 0, 17, 11, 18, 255, 255, 255, 100, 93, 255, 255, 255, 255 } },
	{ 4096, { 0, 17, 9, 18, 10, 255, 255, 38, 36, 255, 255, 255, 255 } },
	{ 4130, { 0, 16, 5, 17, 6, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 4144, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 4168, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 4324, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 4360, { 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 0, 4, 1 } },
	{ 4370, { 0, 20, 6, 21, 7, 26, 12, 255, 255, 255, 255, 255, 255 } },
	{ 4372, { 0, 20, 6, 21, 7, 26, 12, 255, 255, 255, 255, 255, 255 } },
	{ 4450, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 14, 5 } },
	{ 4452, { 0, 255, 255, 255, 255, 255, 255, 15, 4, 16, 5, 17, 6 } },
	{ 4457, { 0, 255, 255, 255, 255, 255, 255, 11, 2, 255, 3, 255, 255 } },
	{ 4492, { 0, 11, 6, 255, 255, 255, 255, 23, 21, 255, 255, 255, 255 } },
	{ 4516, { 0, 13, 8, 255, 255, 255, 255, 24, 22, 255, 255, 255, 255 } },
	{ 4532, { 255, 10, 0, 11, 1, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 4552, { 255, 255, 255, 43, 0, 48, 5, 255, 255, 255, 255, 255, 255 } },
	{ 4610, { 0, 21, 10, 22, 11, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 4624, { 255, 255, 255, 255, 255, 38, 3, 255, 255, 255, 255, 255, 255 } },
	{ 4625, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 4627, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 4696, { 0, 255, 255, 255, 255, 255, 255, 42, 40, 255, 255, 255, 255 } },
	{ 4775, { 255, 255, 255, 255, 255, 255, 255, 3, 255, 255, 0, 255, 255 } },
	{ 4784, { 0, 255, 255, 255, 255, 255, 255, 255, 4, 255, 255, 255, 255 } },
	{ 4838, { 0, 22, 11, 23, 12, 255, 255, 43, 41, 255, 255, 255, 255 } },
	{ 4842, { 255, 255, 255, 255, 0, 46, 5, 255, 255, 255, 255, 255, 255 } },
	{ 4862, { 0, 17, 6, 18, 7, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 4870, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 4877, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 4900, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 4916, { 0, 14, 6, 15, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 4938, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 4962, { 0, 13, 5, 14, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 4965, { 0, 255, 255, 255, 255, 255, 255, 11, 1, 255, 2, 255, 3 } },
	{ 4984, { 0, 255, 4, 255, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 4994, { 0, 17, 5, 18, 6, 255, 9, 255, 255, 255, 255, 255, 255 } },
	{ 5039, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 5040, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 15, 5 } },
	{ 5041, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 5059, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 5062, { 0, 18, 9, 19, 10, 255, 255, 35, 33, 255, 255, 255, 255 } },
	{ 5068, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 255, 255 } },
	{ 5084, { 0, 14, 6, 15, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 5088, { 0, 17, 9, 18, 10, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 5103, { 0, 16, 5, 17, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 5164, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 5170, { 255, 255, 255, 255, 255, 255, 255, 8, 0, 9, 1, 10, 2 } },
	{ 5180, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 5192, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 14, 4 } },
	{ 5208, { 0, 255, 255, 255, 255, 255, 255, 14, 4, 15, 5, 16, 6 } },
	{ 5234, { 0, 15, 6, 16, 7, 255, 255, 29, 27, 255, 255, 255, 255 } },
	{ 5246, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 5262, { 0, 255, 255, 255, 255, 255, 255, 12, 3, 13, 4, 255, 255 } },
	{ 5316, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 5336, { 0, 22, 8, 23, 9, 28, 14, 255, 255, 255, 255, 255, 255 } },
	{ 5358, { 0, 21, 6, 22, 7, 27, 12, 255, 255, 255, 255, 255, 255 } },
	{ 5402, { 0, 255, 255, 255, 255, 255, 255, 12, 2, 13, 3, 255, 255 } },
	{ 5422, { 0, 9, 6, 10, 255, 255, 255, 26, 24, 255, 255, 255, 255 } },
	{ 5428, { 0, 255, 255, 255, 255, 255, 255, 7, 1, 8, 2, 255, 255 } },
	{ 5446, { 0, 9, 6, 255, 255, 255, 255, 25, 23, 255, 255, 255, 255 } },
	{ 5452, { 0, 255, 255, 255, 255, 255, 255, 7, 1, 8, 2, 255, 255 } },
	{ 5476, { 0, 255, 6, 255, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 5490, { 0, 255, 255, 255, 255, 255, 255, 11, 2, 12, 3, 255, 255 } },
	{ 5492, { 0, 15, 4, 16, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 5533, { 0, 255, 4, 255, 5, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 5542, { 255, 255, 255, 255, 255, 38, 3, 255, 255, 255, 255, 255, 255 } },
	{ 5544, { 255, 255, 255, 255, 255, 255, 4, 255, 255, 255, 255, 255, 255 } },
	{ 5548, { 0, 255, 255, 255, 255, 255, 255, 11, 2, 12, 3, 255, 255 } },
	{ 5557, { 0, 16, 5, 17, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 5649, { 0, 255, 255, 255, 255, 255, 255, 8, 2, 255, 3, 255, 255 } },
	{ 5664, { 0, 255, 255, 255, 255, 255, 255, 255, 4, 255, 5, 255, 6 } },
	{ 5666, { 0, 17, 7, 18, 8, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 5680, { 255, 255, 255, 255, 255, 37, 3, 255, 255, 255, 255, 255, 255 } },
	{ 5684, { 0, 17, 7, 18, 8, 255, 255, 32, 30, 255, 255, 255, 255 } },
	{ 5688, { 0, 255, 255, 255, 255, 255, 255, 15, 4, 16, 5, 17, 6 } },
	{ 5727, { 0, 20, 10, 21, 11, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 5756, { 0, 255, 255, 255, 255, 255, 255, 15, 4, 16, 5, 17, 6 } },
	{ 5761, { 0, 16, 6, 17, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 5767, { 0, 16, 6, 17, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 5781, { 0, 255, 255, 15, 4, 21, 9, 255, 255, 255, 255, 255, 255 } },
	{ 5884, { 255, 255, 255, 44, 0, 50, 6, 255, 255, 255, 255, 255, 255 } },
	{ 5922, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 5936, { 255, 255, 255, 255, 255, 40, 4, 255, 255, 255, 255, 255, 255 } },
	{ 5940, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 6032, { 255, 255, 255, 43, 0, 48, 5, 255, 255, 255, 255, 255, 255 } },
	{ 6048, { 0, 16, 6, 17, 7, 255, 255, 37, 35, 255, 255, 255, 255 } },
	{ 6166, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 6170, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 6252, { 255, 255, 255, 255, 255, 46, 4, 255, 255, 255, 255, 255, 255 } },
	{ 6258, { 0, 19, 7, 20, 8, 255, 255, 106, 99, 255, 255, 255, 255 } },
	{ 6264, { 255, 255, 255, 255, 255, 46, 4, 255, 255, 255, 255, 255, 255 } },
	{ 6301, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 6421, { 0, 18, 7, 19, 8, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 6481, { 254, 2, 255, 3, 255, 8, 255, 255, 255, 255, 255, 255, 255 } },   // a bare arm, left or right
	{ 6664, { 255, 255, 255, 255, 255, 37, 4, 255, 255, 255, 255, 255, 255 } },
	{ 6703, { 0, 15, 5, 16, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 6708, { 0, 13, 5, 14, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 6748, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 6808, { 0, 23, 9, 24, 10, 29, 15, 255, 93, 255, 255, 255, 255 } },
	{ 6814, { 0, 25, 11, 26, 12, 31, 17, 97, 95, 255, 255, 255, 255 } },
	{ 6836, { 255, 255, 255, 255, 255, 46, 4, 255, 255, 255, 255, 255, 255 } },
	{ 6872, { 255, 255, 255, 255, 255, 44, 3, 255, 255, 255, 255, 255, 255 } },
	{ 7010, { 0, 12, 6, 13, 255, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 7015, { 0, 14, 6, 15, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 7029, { 0, 22, 7, 23, 8, 255, 255, 108, 101, 255, 255, 255, 255 } },
	{ 7144, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 7160, { 0, 17, 6, 18, 7, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 7254, { 0, 255, 5, 16, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 7308, { 0, 255, 5, 16, 6, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 7545, { 0, 19, 9, 20, 10, 255, 255, 37, 35, 255, 255, 255, 255 } },
	{ 7595, { 0, 17, 9, 18, 10, 255, 255, 35, 33, 255, 255, 255, 255 } },
	{ 7685, { 0, 19, 9, 20, 10, 255, 255, 39, 37, 255, 255, 255, 255 } },
	{ 7735, { 0, 17, 9, 18, 10, 255, 255, 38, 36, 255, 255, 255, 255 } },
	{ 7736, { 255, 255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255 } },
	{ 7792, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 255, 255 } },
	{ 7840, { 0, 255, 255, 255, 255, 255, 255, 13, 3, 14, 4, 255, 255 } },
	{ 8047, { 0, 29, 13, 30, 14, 35, 19, 52, 50, 255, 255, 255, 255 } },
	{ 8065, { 0, 29, 13, 30, 14, 35, 19, 53, 51, 255, 255, 255, 255 } },
	{ 8173, { 0, 17, 11, 18, 255, 255, 255, 100, 93, 255, 255, 255, 255 } },
	{ 8175, { 0, 16, 9, 17, 10, 255, 255, 255, 255, 255, 255, 255, 255 } },
	{ 8194, { 0, 17, 9, 18, 10, 255, 255, 38, 36, 255, 255, 255, 255 } },
};
