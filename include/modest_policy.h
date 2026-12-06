/*
 * Pure, freestanding modesty policy, wardrobe classification, snapshot diff/merge,
 * cache, mission-ped filter, and DualSense edge-detection helpers.
 *
 * Compiled identically into both the freestanding PS5 x86-64 hook and host
 * unit/property tests (under ASan/UBSan).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gtavi_offsets.h"
#include "modest_abi.h"

#define MODEST_CACHE_SIZE   256u
#define MODEST_SNAP_MAX     256u
#define MODEST_SNAP_MAX_REM 20u
#define MODEST_SNAP_MAX_ADD 12u
#define MODEST_MAX_REM_LIST 16u

typedef struct {
    uint32_t key_hash;
    uint32_t pad;
    uint32_t count;
    uint32_t cap;
    const uint32_t *vals;
} WdTagGroup;

typedef struct {
    uint64_t key;
    uint32_t expire_tick;
    uint32_t pad;
} ModestCacheEntry;

typedef struct {
    ModestCacheEntry entries[MODEST_CACHE_SIZE];
    uint32_t pos;
} ModestCache;

typedef struct {
    uint32_t active;
    uint32_t pool_idx;
    uint32_t pool_sv;
    uint32_t rem_n; /* original items removed/evicted (re-add on restore) */
    uint32_t add_n; /* replacement items we added (remove on restore) */
    uint32_t is_lucia;
    CustomItem rem[MODEST_SNAP_MAX_REM];
    CustomItem add[MODEST_SNAP_MAX_ADD];
} OutfitSnap;

typedef struct {
    uint32_t item_hash;
    uint32_t var_hash;
    uint32_t cat_hash;
    uint32_t tag_bits; /* bit0=revealing_top, bit1=revealing_bot, bit2=full_revealing */
} EvaluatedItem;

typedef struct {
    const EvaluatedItem *items;
    uint32_t item_count;
    uint32_t model_m204;
    uint32_t model_m208;
    bool is_lucia;
    uint32_t lucia_mode;
    uint32_t strict;
} OutfitEvalInput;

typedef struct {
    bool is_male;
    bool is_female;
    bool need_top;
    bool need_bot;
    uint32_t orig_head;
    uint32_t orig_eyes;
    uint32_t orig_hair;
    uint32_t flags;
    uint32_t rem_n;
    uint32_t rem_list[MODEST_MAX_REM_LIST];
} OutfitEvalResult;

typedef struct {
    bool modest_toggle;
    bool content_action;
    bool romance_cycle;
} PadEdges;

typedef struct {
    uint32_t name_hash;
    int16_t self_idx;
    int16_t parent_idx;
} AudioCatNode;

typedef bool (*ModestPoolAliveFn)(uint32_t pool_idx, uint32_t pool_sv, void *ctx);

/* Sorted JOAAT-32 binary search */
bool modest_hash_in_sorted(const uint32_t *arr, uint32_t n, uint32_t h);

/* Wardrobe category predicates */
bool modest_is_modest_base_top(uint32_t cat);
bool modest_is_modest_top(uint32_t cat);
bool modest_is_modest_bot(uint32_t cat);
bool modest_is_revealing_top(uint32_t cat, uint32_t strict);
bool modest_is_revealing_bot(uint32_t cat, uint32_t strict);
bool modest_is_swimsuit(uint32_t cat);

/* Tag metadata classifier (returns bit0=top, bit1=bot, bit2=full-body) */
uint32_t modest_classify_tag_groups(const WdTagGroup *groups, uint16_t group_count,
                                    uint32_t cat, uint32_t strict);

/* Core outfit decision engine */
void modest_evaluate_outfit(const OutfitEvalInput *in, OutfitEvalResult *out);

/* Safety guards */
bool modest_is_mission_or_script_ped_fields(uintptr_t script_ext_ptr,
                                            uint32_t pop_word,
                                            uint8_t delete_flags);
bool modest_items_preserve_identity(const uint32_t *item_pairs, uint32_t count,
                                    uint32_t orig_head, uint32_t orig_eyes,
                                    uint32_t orig_hair);
void modest_check_category_coverage(const uint32_t *cats, uint32_t count,
                                    bool *has_upper, bool *has_lower);

/* Ring cache with wrap-around-safe tick expiry */
void modest_cache_reset(ModestCache *cache);
bool modest_cache_is_fresh(const ModestCache *cache, uint64_t key, uint32_t now_tick);
void modest_cache_set(ModestCache *cache, uint64_t key, uint32_t now_tick, uint32_t ttl_ticks);

/* Outfit snapshot diff & compositional merge */
bool modest_snap_build_diff(const CustomItem *pre, uint32_t pre_n,
                            const CustomItem *post, uint32_t post_n,
                            uint32_t pool_idx, uint32_t pool_sv, bool is_lucia,
                            OutfitSnap *out_snap);
uint32_t modest_snap_recount(const OutfitSnap *snaps, uint32_t snap_max);
void modest_snap_commit(OutfitSnap *snaps, uint32_t snap_max, uint32_t *evict_rr,
                        OutfitSnap *pending, ModestPoolAliveFn alive_fn, void *alive_ctx);

/* DualSense hotkey edge detector across 4 controller slots */
void modest_pad_poll_edges(const uint32_t cur_buttons[GAME_PAD_COUNT],
                           uint32_t prev_buttons[GAME_PAD_COUNT],
                           PadEdges *out_edges);

/* Selective dialogue-only audio category filter */
bool modest_audio_cat_should_mute(const AudioCatNode *nodes, uint32_t count,
                                  uint32_t node_pos, uint32_t mute_mode);

/* Fast-forward blackout loop-wrap & timeout guard */
typedef enum {
    FASTFWD_CONTINUE        = 0u,
    FASTFWD_RESTORE_RATE_1X = 1u, /* Loop wrap or soft cap: drop to 1.0x so script exit triggers fire */
    FASTFWD_ABORT_BLACKOUT  = 2u, /* Hard timeout: unconditionally exit blackout & restore view/audio */
} ModestFastFwdAction;

ModestFastFwdAction modest_fastfwd_evaluate(uint32_t elapsed_ticks,
                                            float cur_time,
                                            float max_time_seen,
                                            bool rate_restored,
                                            uint32_t rate_restored_elapsed);

/* Nearest-first NPC scan priority queue (fixed-size ascending sort by dist_sq) */
typedef struct {
    uint32_t pool_idx;
    uint32_t pool_sv;
    uint64_t cache_key;
    uintptr_t ped;
    float dist_sq;
} ModestScanCand;

void modest_nearest_insert(ModestScanCand *best, uint32_t *count, uint32_t max_n,
                           const ModestScanCand *cand);
