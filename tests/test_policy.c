/*
 * Host unit and property test suite for ModestDresser core policy, ABI layout,
 * hash tables, snapshot diff/merge, wrap-around cache, and DualSense controls.
 *
 * Compiled against the exact freestanding src/hook/modest_policy.c module under
 * AddressSanitizer and UndefinedBehaviorSanitizer.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "gtavi_offsets.h"
#include "mature_hashes.h"
#include "modest_abi.h"
#include "modest_policy.h"

static int g_tests_run = 0;

#define RUN_TEST(fn)                     \
    do {                                 \
        fn();                            \
        g_tests_run++;                   \
        printf("  [PASS] %s\n", #fn);    \
    } while (0)

static void verify_sorted_unique_table(const uint32_t *arr, size_t n, const char *name) {
    assert(n > 0);
    for (size_t i = 0; i < n; ++i) {
        if (arr[i] == 0u) {
            fprintf(stderr, "Zero hash found in %s[%zu]\n", name, i);
            assert(arr[i] != 0u);
        }
        if (i > 0 && arr[i - 1] >= arr[i]) {
            fprintf(stderr, "Unsorted/duplicate hash in %s at %zu: 0x%08x >= 0x%08x\n",
                    name, i, arr[i - 1], arr[i]);
            assert(arr[i - 1] < arr[i]);
        }
        assert(modest_hash_in_sorted(arr, (uint32_t)n, arr[i]));
    }
    assert(!modest_hash_in_sorted(arr, (uint32_t)n, 0u));
    assert(!modest_hash_in_sorted(arr, (uint32_t)n, 0x00000001u));
    assert(!modest_hash_in_sorted(arr, (uint32_t)n, 0xFFFFFFFFu));
}

static void test_abi_layout(void) {
    assert(sizeof(ModestCtrl) == 0x428u);
    assert(offsetof(ModestCtrl, magic) == 0x000u);
    assert(offsetof(ModestCtrl, mode) == 0x004u);
    assert(offsetof(ModestCtrl, strict) == 0x008u);
    assert(offsetof(ModestCtrl, radius_sq) == 0x00cu);
    assert(offsetof(ModestCtrl, ticks) == 0x038u);
    assert(offsetof(ModestCtrl, clear_cache) == 0x07cu);
    assert(offsetof(ModestCtrl, lucia_mode) == 0x38cu);
    assert(offsetof(ModestCtrl, lucia_preset) == 0x3d0u);
    assert(offsetof(ModestCtrl, toggle_seq) == 0x3d8u);
    assert(offsetof(ModestCtrl, pad_toggle_en) == 0x3dcu);
    assert(offsetof(ModestCtrl, restored_ok) == 0x3e0u);
    assert(offsetof(ModestCtrl, snap_count) == 0x3e4u);
    assert(offsetof(ModestCtrl, abi_version) == 0x3e8u);
    assert(offsetof(ModestCtrl, last_toast_id) == 0x3f4u);
    assert(offsetof(ModestCtrl, content_filter_en) == 0x3f8u);
    assert(offsetof(ModestCtrl, romance_mode) == 0x418u);
}

static void test_hash_tables_sorted_and_unique(void) {
    verify_sorted_unique_table(kMatureSceneHashes, MATURE_SCENE_HASH_COUNT, "kMatureSceneHashes");
    verify_sorted_unique_table(kMatureScenarioHashes, MATURE_SCENARIO_HASH_COUNT, "kMatureScenarioHashes");
    verify_sorted_unique_table(kMatureClipDictHashes, MATURE_CLIP_DICT_COUNT, "kMatureClipDictHashes");
    verify_sorted_unique_table(kRomanceSceneHashes, ROMANCE_SCENE_HASH_COUNT, "kRomanceSceneHashes");
    verify_sorted_unique_table(kRomanceClipDictHashes, ROMANCE_CLIP_DICT_COUNT, "kRomanceClipDictHashes");

    uint32_t single[1] = { 0x12345678u };
    assert(!modest_hash_in_sorted(NULL, 1u, 0x12345678u));
    assert(!modest_hash_in_sorted(single, 0u, 0x12345678u));
    assert(modest_hash_in_sorted(single, 1u, 0x12345678u));
    assert(!modest_hash_in_sorted(single, 1u, 0x12345677u));
    assert(!modest_hash_in_sorted(single, 1u, 0x12345679u));
}

static void test_category_predicates(void) {
    assert(modest_is_modest_base_top(CAT_TSHIRTS));
    assert(modest_is_modest_base_top(CAT_HOODIES));
    assert(!modest_is_modest_base_top(CAT_JACKETS));
    assert(modest_is_modest_top(CAT_JACKETS));
    assert(modest_is_modest_top(CAT_COATS));
    assert(modest_is_modest_bot(CAT_PANTS));
    assert(!modest_is_modest_bot(CAT_SHORTS));

    assert(modest_is_revealing_top(CAT_BRAS, 0u));
    assert(modest_is_revealing_top(CAT_LINGERIE, 0u));
    assert(!modest_is_revealing_top(CAT_TANK_TOPS, 0u));
    assert(modest_is_revealing_top(CAT_TANK_TOPS, MODEST_STRICT_CROPS_TANKS));

    assert(modest_is_revealing_bot(CAT_UNDERWEAR, 0u));
    assert(!modest_is_revealing_bot(CAT_SHORTS, MODEST_STRICT_CROPS_TANKS));
    assert(modest_is_revealing_bot(CAT_SHORTS, MODEST_STRICT_SHORTS_SKIRT));
    assert(modest_is_revealing_bot(CAT_SKIRTS, MODEST_STRICT_SHORTS_SKIRT));
    assert(modest_is_swimsuit(CAT_SWIMSUITS));
    assert(modest_is_swimsuit(CAT_BODYSUIT));
}

static void test_tag_group_classification(void) {
    assert(modest_classify_tag_groups(NULL, 1u, CAT_TSHIRTS, 1u) == 0u);

    uint32_t v_bikini[1] = { TAG_BIKINI };
    WdTagGroup g_bikini = { 0, 0, 1u, 1u, v_bikini };
    assert(modest_classify_tag_groups(&g_bikini, 1u, CAT_TSHIRTS, 0u) == 4u);

    uint32_t v_tube[1] = { TAG_TUBE };
    WdTagGroup g_tube = { 0, 0, 1u, 1u, v_tube };
    assert(modest_classify_tag_groups(&g_tube, 1u, CAT_SKIRTS, 0u) == 2u);
    assert(modest_classify_tag_groups(&g_tube, 1u, CAT_TANK_TOPS, 0u) == 1u);

    uint32_t v_crop[1] = { TAG_CROPPED };
    WdTagGroup g_crop = { 0, 0, 1u, 1u, v_crop };
    assert(modest_classify_tag_groups(&g_crop, 1u, CAT_TSHIRTS, 0u) == 0u);
    assert(modest_classify_tag_groups(&g_crop, 1u, CAT_TSHIRTS, MODEST_STRICT_CROPS_TANKS) == 1u);
    /* Cropped pants are NOT revealing tops */
    assert(modest_classify_tag_groups(&g_crop, 1u, CAT_PANTS, MODEST_STRICT_CROPS_TANKS) == 0u);

    uint32_t v_mini[1] = { TAG_MINI };
    WdTagGroup g_mini = { 0, 0, 1u, 1u, v_mini };
    assert(modest_classify_tag_groups(&g_mini, 1u, CAT_DRESSES, MODEST_STRICT_CROPS_TANKS) == 3u);
    assert(modest_classify_tag_groups(&g_mini, 1u, CAT_SKIRTS, MODEST_STRICT_CROPS_TANKS) == 2u);
    assert(modest_classify_tag_groups(&g_mini, 1u, CAT_DRESSES, 0u) == 0u);

    /* Guard against absurd counts */
    WdTagGroup g_bad = { 0, 0, 99u, 99u, v_bikini };
    assert(modest_classify_tag_groups(&g_bad, 1u, CAT_TSHIRTS, 3u) == 0u);
    assert(modest_classify_tag_groups(&g_bikini, 64u, CAT_TSHIRTS, 3u) == 0u);
}

static void test_outfit_evaluation_rules(void) {
    /* 1. Modestly dressed female NPC */
    EvaluatedItem modest_npc[] = {
        { 0x1001u, 0, CAT_HEADS, 0 },
        { 0x1002u, 0, CAT_EYES, 0 },
        { 0x1003u, 0, CAT_HAIR_STYLES, 0 },
        { 0x2001u, 0, CAT_TSHIRTS, 0 },
        { 0x2002u, 0, CAT_PANTS, 0 },
    };
    OutfitEvalInput in1 = {
        .items = modest_npc, .item_count = 5u,
        .model_m204 = MODEL_FEMALE_204, .model_m208 = MODEL_FEMALE_208,
        .is_lucia = false, .lucia_mode = LUCIA_MODE_MODEST_GUARD, .strict = MODEST_STRICT_CROPS_TANKS,
    };
    OutfitEvalResult out1;
    modest_evaluate_outfit(&in1, &out1);
    assert(out1.is_female && !out1.is_male);
    assert(!out1.need_top && !out1.need_bot);
    assert(out1.orig_head == 0x1001u && out1.orig_eyes == 0x1002u && out1.orig_hair == 0x1003u);

    /* 2. Open jacket over bra WITHOUT a closed base shirt MUST still trigger need_top */
    EvaluatedItem open_jacket_over_bra[] = {
        { 0x1001u, 0, CAT_HEADS, 0 },
        { 0x1002u, 0, CAT_EYES, 0 },
        { 0x3001u, 0, CAT_JACKETS, 0 },
        { 0x3002u, 0, CAT_BRAS, 0 },
        { 0x2002u, 0, CAT_PANTS, 0 },
    };
    OutfitEvalInput in2 = in1;
    in2.items = open_jacket_over_bra;
    in2.item_count = 5u;
    OutfitEvalResult out2;
    modest_evaluate_outfit(&in2, &out2);
    assert(out2.need_top && !out2.need_bot);
    assert(out2.rem_n == 1u && out2.rem_list[0] == 0x3002u);

    /* 3. Male ped detected via model hash or base gender item */
    OutfitEvalInput in_male = in2;
    in_male.model_m204 = MODEL_MALE_204;
    OutfitEvalResult out_male;
    modest_evaluate_outfit(&in_male, &out_male);
    assert(out_male.is_male && !out_male.is_female);

    /* 4. Shorts allowed under strict=1, replaced under strict=3 */
    EvaluatedItem shorts_npc[] = {
        { 0x1001u, 0, CAT_HEADS, 0 },
        { 0x1002u, 0, CAT_EYES, 0 },
        { 0x2001u, 0, CAT_TSHIRTS, 0 },
        { 0x4001u, 0, CAT_SHORTS, 0 },
    };
    OutfitEvalInput in_sh = in1;
    in_sh.items = shorts_npc;
    in_sh.item_count = 4u;
    OutfitEvalResult out_sh;
    modest_evaluate_outfit(&in_sh, &out_sh);
    assert(!out_sh.need_top && !out_sh.need_bot);
    in_sh.strict = MODEST_STRICT_CROPS_TANKS | MODEST_STRICT_SHORTS_SKIRT;
    modest_evaluate_outfit(&in_sh, &out_sh);
    assert(!out_sh.need_top && out_sh.need_bot);

    /* 5. Lucia mode 0 (OFF) vs mode 1 (GUARD) vs mode 2 (ALWAYS_PRESET) */
    OutfitEvalInput in_lucia = in1;
    in_lucia.is_lucia = true;
    in_lucia.items = modest_npc;
    in_lucia.item_count = 5u;
    in_lucia.lucia_mode = LUCIA_MODE_MODEST_GUARD;
    OutfitEvalResult out_l;
    modest_evaluate_outfit(&in_lucia, &out_l);
    assert(!out_l.need_top && !out_l.need_bot);

    in_lucia.lucia_mode = LUCIA_MODE_ALWAYS_PRESET;
    modest_evaluate_outfit(&in_lucia, &out_l);
    assert(out_l.need_top && out_l.need_bot);

    EvaluatedItem lucia_preset[] = {
        { 0x1001u, 0, CAT_HEADS, 0 },
        { 0x1002u, 0, CAT_EYES, 0 },
        { ITEM_LUCIA_HEADWRAP_1, 0, CAT_BANDANAS, 0 },
        { 0x2001u, 0, CAT_TSHIRTS, 0 },
        { 0x2002u, 0, CAT_PANTS, 0 },
    };
    in_lucia.items = lucia_preset;
    in_lucia.item_count = 5u;
    modest_evaluate_outfit(&in_lucia, &out_l);
    assert(!out_l.need_top && !out_l.need_bot);

    in_lucia.items = open_jacket_over_bra;
    in_lucia.lucia_mode = LUCIA_MODE_OFF;
    modest_evaluate_outfit(&in_lucia, &out_l);
    assert(!out_l.need_top && !out_l.need_bot);
}

static void test_mission_ped_and_identity_guards(void) {
    /* Ambient ped: ped+0x38 == 0, (ped+0xb4 & 0x3e) == 0x14, (ped+0xb0 & 1) == 0 */
    assert(!modest_is_mission_or_script_ped_fields(0u, 0x14u, 0x10u));
    /* Ambient venue/pool/scenario ped: ped+0x38 != 0 with POPTYPE_RANDOM_AMBIENT (0x14) must NOT be skipped */
    assert(!modest_is_mission_or_script_ped_fields(0x114f4c1290ULL, 0x14u, 0x10u));
    /* POPTYPE_MISSION via (ped+0xb4 & 0x3e) == 0x0a */
    assert(modest_is_mission_or_script_ped_fields(0u, 0x0au, 0x10u));
    assert(modest_is_mission_or_script_ped_fields(0x114f4c1290ULL, 0x0au, 0x10u));
    /* Pending delete via ped+0xb0 & 1 */
    assert(modest_is_mission_or_script_ped_fields(0u, 0x14u, 0x11u));

    uint32_t pairs[] = { 0xAAAAu, 1u, 0xBBBBu, 1u, 0xCCCCu, 1u };
    assert(modest_items_preserve_identity(pairs, 3u, 0xAAAAu, 0xBBBBu, 0xCCCCu));
    assert(!modest_items_preserve_identity(pairs, 3u, 0xAAAAu, 0xBBBBu, 0xDDDDu));
    assert(modest_items_preserve_identity(pairs, 3u, 0xAAAAu, 0xBBBBu, 0u));
    assert(!modest_items_preserve_identity(NULL, 3u, 0xAAAAu, 0xBBBBu, 0u));

    bool up = false, lo = false;
    uint32_t cats_dress[] = { CAT_DRESSES };
    modest_check_category_coverage(cats_dress, 1u, &up, &lo);
    assert(up && lo);

    uint32_t cats_top[] = { CAT_TSHIRTS };
    modest_check_category_coverage(cats_top, 1u, &up, &lo);
    assert(up && !lo);

    uint32_t cats_bot[] = { CAT_PANTS };
    modest_check_category_coverage(cats_bot, 1u, &up, &lo);
    assert(!up && lo);
}

static void test_cache_ttl_and_wraparound(void) {
    ModestCache cache;
    modest_cache_reset(&cache);

    assert(!modest_cache_is_fresh(&cache, 0u, 100u));
    modest_cache_set(&cache, 0u, 100u, 50u);
    assert(!modest_cache_is_fresh(&cache, 0u, 100u));

    modest_cache_set(&cache, 0xCAFEu, 100u, 50u);
    assert(modest_cache_is_fresh(&cache, 0xCAFEu, 149u));
    assert(!modest_cache_is_fresh(&cache, 0xCAFEu, 150u));

    /* Refresh existing entry in-place */
    modest_cache_set(&cache, 0xCAFEu, 200u, 10u);
    assert(modest_cache_is_fresh(&cache, 0xCAFEu, 209u));
    assert(!modest_cache_is_fresh(&cache, 0xCAFEu, 210u));

    /* Unsigned 32-bit wrap-around */
    modest_cache_set(&cache, 0xBEEFu, 0xFFFFFFF0u, 0x40u);
    assert(modest_cache_is_fresh(&cache, 0xBEEFu, 0xFFFFFFFFu));
    assert(modest_cache_is_fresh(&cache, 0xBEEFu, 0x00000010u));
    assert(!modest_cache_is_fresh(&cache, 0xBEEFu, 0x00000030u));
}

static bool fake_all_alive(uint32_t idx, uint32_t sv, void *ctx) {
    (void)idx;
    (void)sv;
    (void)ctx;
    return true;
}

static bool fake_slot2_dead(uint32_t idx, uint32_t sv, void *ctx) {
    (void)sv;
    (void)ctx;
    return idx != 2u;
}

static void test_snapshot_diff_merge_and_eviction(void) {
    CustomItem pre[] = { { 0x10u, 1u }, { 0x20u, 2u }, { 0x30u, 1u } };
    CustomItem post1[] = { { 0x10u, 1u }, { 0x40u, 1u }, { 0x30u, 1u } };
    OutfitSnap s1;
    assert(modest_snap_build_diff(pre, 3u, post1, 3u, 5u, 0xABCDu, false, &s1));
    assert(s1.rem_n == 1u && s1.rem[0].item_hash == 0x20u);
    assert(s1.add_n == 1u && s1.add[0].item_hash == 0x40u);

    /* No-op diff returns false */
    OutfitSnap noop;
    assert(!modest_snap_build_diff(pre, 3u, pre, 3u, 5u, 0xABCDu, false, &noop));

    /* Compositional merge: second edit on same ped (0x40 -> 0x50) keeps original 0x20 in rem and 0x50 in add */
    OutfitSnap table[4];
    memset(table, 0, sizeof(table));
    uint32_t rr = 0u;
    modest_snap_commit(table, 4u, &rr, &s1, fake_all_alive, NULL);
    assert(modest_snap_recount(table, 4u) == 1u);

    CustomItem post2[] = { { 0x10u, 1u }, { 0x50u, 1u }, { 0x30u, 1u } };
    OutfitSnap s2;
    assert(modest_snap_build_diff(post1, 3u, post2, 3u, 5u, 0xABCDu, false, &s2));
    modest_snap_commit(table, 4u, &rr, &s2, fake_all_alive, NULL);
    assert(modest_snap_recount(table, 4u) == 1u);
    assert(table[0].rem_n == 1u && table[0].rem[0].item_hash == 0x20u);
    assert(table[0].add_n == 1u && table[0].add[0].item_hash == 0x50u);

    /* Fill table with Lucia at slot 0, reclaim dead slot 2 first, then never evict Lucia */
    memset(table, 0, sizeof(table));
    rr = 0u;
    for (uint32_t i = 0; i < 4u; ++i) {
        OutfitSnap tmp;
        assert(modest_snap_build_diff(pre, 3u, post1, 3u, i, 0x100u + i, i == 0u, &tmp));
        modest_snap_commit(table, 4u, &rr, &tmp, fake_all_alive, NULL);
    }
    assert(modest_snap_recount(table, 4u) == 4u);

    OutfitSnap extra;
    assert(modest_snap_build_diff(pre, 3u, post1, 3u, 99u, 0x999u, false, &extra));
    modest_snap_commit(table, 4u, &rr, &extra, fake_slot2_dead, NULL);
    assert(table[0].is_lucia == 1u);
    assert(table[2].pool_idx == 99u);

    OutfitSnap extra2;
    assert(modest_snap_build_diff(pre, 3u, post1, 3u, 100u, 0xAAAu, false, &extra2));
    modest_snap_commit(table, 4u, &rr, &extra2, fake_all_alive, NULL);
    assert(table[0].is_lucia == 1u && table[0].pool_idx == 0u);
}

static void test_dualsense_edge_detection(void) {
    uint32_t prev[GAME_PAD_COUNT] = { 0, 0, 0, 0 };
    uint32_t cur[GAME_PAD_COUNT] = { 0, 0, 0, 0 };
    PadEdges e;

    /* Rising edge on L3 + Down */
    cur[0] = PAD_L3 | PAD_DPAD_DOWN;
    modest_pad_poll_edges(cur, prev, &e);
    assert(e.modest_toggle && !e.content_action && !e.romance_cycle);

    /* Held on next tick -> no repeat edge */
    modest_pad_poll_edges(cur, prev, &e);
    assert(!e.modest_toggle && !e.content_action && !e.romance_cycle);

    /* R3 + Left fires content_action only (does not touch D-pad Up / phone) */
    cur[0] = PAD_R3 | PAD_DPAD_LEFT;
    modest_pad_poll_edges(cur, prev, &e);
    assert(!e.modest_toggle && e.content_action && !e.romance_cycle);

    /* L3 + Up, L3 + Left, and L3 + Right must produce ZERO events */
    cur[0] = PAD_L3 | PAD_DPAD_UP | PAD_DPAD_LEFT | PAD_DPAD_RIGHT;
    modest_pad_poll_edges(cur, prev, &e);
    assert(!e.modest_toggle && !e.content_action && !e.romance_cycle);

    /* R3 + Down on controller slot 2 */
    cur[0] = 0u;
    cur[2] = PAD_R3 | PAD_DPAD_DOWN;
    modest_pad_poll_edges(cur, prev, &e);
    assert(!e.modest_toggle && !e.content_action && e.romance_cycle);
}

static void test_audio_dialogue_mute_filter(void) {
    /* Mirrors GTA VI's real audCategory tree structure */
    const AudioCatNode tree[] = {
        { AUDCAT_BASE,             0,  -1 }, /* 0 */
        { AUDCAT_SFX_SLIDER,       1,   0 }, /* 1 */
        { AUDCAT_GAME_WORLD,       2,   1 }, /* 2 */
        { 0x8e7dd3e0u,             3,   2 }, /* 3: AMBIENCE */
        { 0x8da12117u,            44,   2 }, /* 4: PEDS */
        { AUDCAT_SPEECH,          62,   2 }, /* 5: SPEECH */
        { AUDCAT_SPEECH_AMBIENT,  63,  62 }, /* 6: SPEECH_AMBIENT */
        { AUDCAT_SPEECH_SCRIPTED, 64,  62 }, /* 7: SPEECH_SCRIPTED */
        { AUDCAT_SPEECH_PAIN,     65,  62 }, /* 8: SPEECH_PAIN */
        { AUDCAT_SPEECH_BREATHING,67,  62 }, /* 9: SPEECH_BREATHING */
        { AUDCAT_SPEECH_VOCAL,    68,  62 }, /* 10: SPEECH_VOCALIZATIONS */
        { 0xcadd9676u,           108,   2 }, /* 11: WATER */
        { AUDCAT_CUTSCENES,      130,   1 }, /* 12: CUTSCENES */
        { AUDCAT_FRONTEND_MENU,  133,   1 }, /* 13: FRONTEND_MENU */
        { AUDCAT_MUSIC_SLIDER,   135,   0 }, /* 14: MUSIC_SLIDER */
        { 0xc6a400e9u,           167,   0 }, /* 15: system / narration */
    };
    const uint32_t n = (uint32_t)(sizeof(tree) / sizeof(tree[0]));

    /* Default mode: AUDIO_MUTE_DIALOGUE keeps SPEECH_SCRIPTED + SPEECH_AMBIENT + UI/system */
    assert(!modest_audio_cat_should_mute(tree, n, 0u,  AUDIO_MUTE_DIALOGUE)); /* BASE */
    assert(!modest_audio_cat_should_mute(tree, n, 1u,  AUDIO_MUTE_DIALOGUE)); /* SFX_SLIDER */
    assert(!modest_audio_cat_should_mute(tree, n, 2u,  AUDIO_MUTE_DIALOGUE)); /* GAME_WORLD */
    assert( modest_audio_cat_should_mute(tree, n, 3u,  AUDIO_MUTE_DIALOGUE)); /* AMBIENCE */
    assert( modest_audio_cat_should_mute(tree, n, 4u,  AUDIO_MUTE_DIALOGUE)); /* PEDS */
    assert(!modest_audio_cat_should_mute(tree, n, 5u,  AUDIO_MUTE_DIALOGUE)); /* SPEECH parent */
    assert(!modest_audio_cat_should_mute(tree, n, 6u,  AUDIO_MUTE_DIALOGUE)); /* SPEECH_AMBIENT */
    assert(!modest_audio_cat_should_mute(tree, n, 7u,  AUDIO_MUTE_DIALOGUE)); /* SPEECH_SCRIPTED */
    assert( modest_audio_cat_should_mute(tree, n, 8u,  AUDIO_MUTE_DIALOGUE)); /* SPEECH_PAIN */
    assert( modest_audio_cat_should_mute(tree, n, 9u,  AUDIO_MUTE_DIALOGUE)); /* SPEECH_BREATHING */
    assert( modest_audio_cat_should_mute(tree, n, 10u, AUDIO_MUTE_DIALOGUE)); /* SPEECH_VOCAL */
    assert( modest_audio_cat_should_mute(tree, n, 11u, AUDIO_MUTE_DIALOGUE)); /* WATER */
    assert( modest_audio_cat_should_mute(tree, n, 12u, AUDIO_MUTE_DIALOGUE)); /* CUTSCENES */
    assert(!modest_audio_cat_should_mute(tree, n, 13u, AUDIO_MUTE_DIALOGUE)); /* FRONTEND_MENU */
    assert( modest_audio_cat_should_mute(tree, n, 14u, AUDIO_MUTE_DIALOGUE)); /* MUSIC_SLIDER */
    assert(!modest_audio_cat_should_mute(tree, n, 15u, AUDIO_MUTE_DIALOGUE)); /* system */

    /* Scripted-only mode also mutes SPEECH_AMBIENT while keeping SPEECH_SCRIPTED */
    assert( modest_audio_cat_should_mute(tree, n, 6u,  AUDIO_MUTE_SCRIPTED_ONLY));
    assert(!modest_audio_cat_should_mute(tree, n, 7u,  AUDIO_MUTE_SCRIPTED_ONLY));

    /* Full mute delegates to AUDIO_MIXER_MUTE_FRAMES so per-category returns false */
    assert(!modest_audio_cat_should_mute(tree, n, 3u,  AUDIO_MUTE_FULL));
    assert(!modest_audio_cat_should_mute(tree, n, 14u, AUDIO_MUTE_FULL));
}

static void test_fastfwd_loop_and_timeout_guard(void) {
    /* Normal forward progression stays in fast-forward */
    assert(modest_fastfwd_evaluate(0u, 0.0f, -1.0f, false, 0u) == FASTFWD_CONTINUE);
    assert(modest_fastfwd_evaluate(30u, 4.5f, 4.0f, false, 0u) == FASTFWD_CONTINUE);

    /* Looping timeline wrap (e.g. 8.6s -> 1.2s) immediately drops rate back to 1.0x */
    assert(modest_fastfwd_evaluate(40u, 1.2f, 8.6f, false, 0u) == FASTFWD_RESTORE_RATE_1X);

    /* Soft cap at 90 ticks (~3s) drops rate back to 1.0x even without a wrap */
    assert(modest_fastfwd_evaluate(90u, 15.0f, 15.0f, false, 0u) == FASTFWD_RESTORE_RATE_1X);

    /* Grace period after restoring 1.0x lets exit triggers fire before aborting blackout */
    assert(modest_fastfwd_evaluate(120u, 2.0f, 8.6f, true, 90u) == FASTFWD_CONTINUE);
    assert(modest_fastfwd_evaluate(150u, 3.0f, 8.6f, true, 90u) == FASTFWD_ABORT_BLACKOUT);

    /* Hard ceiling at 180 ticks (~6s) unconditionally aborts blackout */
    assert(modest_fastfwd_evaluate(180u, 1.0f, 1.0f, false, 0u) == FASTFWD_ABORT_BLACKOUT);
}

static void test_nearest_first_candidate_selection(void) {
    ModestScanCand best[3];
    uint32_t count = 0u;

    const float dists[] = { 6400.0f, 400.0f, 2500.0f, 25.0f, 100.0f, 8100.0f, 9.0f };
    for (uint32_t i = 0u; i < (uint32_t)(sizeof(dists) / sizeof(dists[0])); ++i) {
        ModestScanCand c = {
            .pool_idx = i,
            .pool_sv = 0x100u + i,
            .cache_key = i + 1u,
            .ped = (uintptr_t)(0x1000u + i * 0x100u),
            .dist_sq = dists[i],
        };
        modest_nearest_insert(best, &count, 3u, &c);
    }

    assert(count == 3u);
    assert(best[0].pool_idx == 6u && best[0].dist_sq == 9.0f);
    assert(best[1].pool_idx == 3u && best[1].dist_sq == 25.0f);
    assert(best[2].pool_idx == 4u && best[2].dist_sq == 100.0f);
}

int main(void) {
    printf("Running ModestDresser C policy & ABI tests...\n");
    RUN_TEST(test_abi_layout);
    RUN_TEST(test_hash_tables_sorted_and_unique);
    RUN_TEST(test_category_predicates);
    RUN_TEST(test_tag_group_classification);
    RUN_TEST(test_outfit_evaluation_rules);
    RUN_TEST(test_mission_ped_and_identity_guards);
    RUN_TEST(test_cache_ttl_and_wraparound);
    RUN_TEST(test_snapshot_diff_merge_and_eviction);
    RUN_TEST(test_dualsense_edge_detection);
    RUN_TEST(test_audio_dialogue_mute_filter);
    RUN_TEST(test_fastfwd_loop_and_timeout_guard);
    RUN_TEST(test_nearest_first_candidate_selection);
    printf("All %d C tests passed.\n", g_tests_run);
    return 0;
}
