/*
 * ModestDresser — Freestanding x86-64 PIC in-process hook for GTA VI (PS5).
 *
 * Features:
 *   1. Automatic modest dressing for ambient female NPCs (skips mission &
 *      script-owned NPCs, skips males, preserves head/eyes/hair, and snapshots
 *      original outfits for instant revert when toggled OFF).
 *   2. Optional modest presets for Lucia (guard mode or full-coverage mode).
 *   3. On-demand mature content guard (thread-safe CAnimSceneManager + scripted
 *      animation scan with HUD/PS5 alerts and R3 + Left skip/blackout+mute/clear).
 *   4. Configurable Jason & Lucia romance animation skip (R3 + Down cycles
 *      Prompt -> Auto-Skip -> OFF).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gtavi_offsets.h"
#include "mature_hashes.h"
#include "modest_abi.h"
#include "modest_policy.h"

/* ---- Engine ABI structs ---- */
typedef struct {
    const uint64_t *args;
    void *result;
    int32_t arg_count;
    uint32_t data_count;
    uint8_t data[0x30];
} NativeCtx;

typedef struct {
    uint64_t slot[4];
} NativeResult;

typedef struct {
    uint64_t lo;
    uint64_t hi;
} EntityHandle;

typedef struct {
    uint8_t bytes[64];
} WdStreamArgs;

/* Exported global control block (pinned in .data, inspected by daemon/CLI) */
__attribute__((used, aligned(16)))
ModestCtrl g_ctrl = {
    .magic = MODEST_MAGIC,
    .mode = MODEST_MODE_OFF,
    .strict = MODEST_STRICT_CROPS_TANKS,
    .radius_sq = 90u * 90u,
    .target_ped = 0u,
    /* Modest high-neck tops (primary shared female rig 0x23889f9d):
       Crewneck T-Shirts, Crewneck Sweatshirt, Full-Length Pullover Hoodie */
    .rep_top = { 0xff2bb444u, 0xa6daf966u, 0x324745adu, 0x9ddd595fu },
    /* Modest casual bottoms (primary shared female rig 0x23889f9d): Cargo Pants */
    .rep_bot = { 0x9d37f3efu, 0xe75209b5u, 0x244ef817u, 0x58d9612fu },
    .lucia_mode = LUCIA_MODE_MODEST_GUARD,
    .lucia_preset = 0u,
    .toggle_seq = 0u,
    .pad_toggle_en = 1u,
    .restored_ok = 0u,
    .snap_count = 0u,
    .abi_version = MODEST_ABI_VERSION,
    .audio_mute_mode = AUDIO_MUTE_DIALOGUE,
    .reserved1 = 0u,
    .last_toast_id = TOAST_NONE,
    .content_filter_en = 1u,
    .active_scene_hash = 0u,
    .active_scene_handle = 0u,
    .active_scene_flags = 0u,
    .scenes_alerted = 0u,
    .scenes_skipped = 0u,
    .blackouts_used = 0u,
    .anims_cleared = 0u,
    .romance_mode = ROMANCE_MODE_PROMPT,
    .romance_alerted = 0u,
    .romance_skipped = 0u,
};

/* Secondary female rig (0x8ac8c7e2) fallback modest outfits: Hoodies + Pants */
static const uint32_t kRepTopRig2[4] = { 0x12085186u, 0xd8e0defcu, 0x05a0b847u, 0x12085186u };
static const uint32_t kRepBotRig2[4] = { 0xc7939f5bu, 0x21869260u, 0x3d528d85u, 0xc7939f5bu };

/* Lucia Modest Preset 1B: Full-Length Black Hoodie-Up + Undershirt + Under-Cap + Neck Wrap + Cargo Pants */
static const CustomItem kLuciaOutfit1B[5] = {
    { ITEM_LUCIA_HEADWRAP_1, GAME_BASE_VARIANT },
    { 0x196f5a4fu,           GAME_BASE_VARIANT },
    { 0xff2bb444u,           GAME_BASE_VARIANT },
    { 0x9ddd595fu,           VAR_HOOD_UP       },
    { 0xe75209b5u,           GAME_BASE_VARIANT },
};

/* Lucia Modest Preset 2B: Headwrap + Neck Wrap + Black Tee + Long Cardigan + Cargo Pants */
static const CustomItem kLuciaOutfit2B[5] = {
    { ITEM_LUCIA_HEADWRAP_2, GAME_BASE_VARIANT },
    { 0x196f5a4fu,           GAME_BASE_VARIANT },
    { 0xff2bb444u,           GAME_BASE_VARIANT },
    { 0x2ffdd329u,           GAME_BASE_VARIANT },
    { 0xe75209b5u,           GAME_BASE_VARIANT },
};

/* ---- Hook internal state ---- */
static volatile int g_in_hook = 0;
static uint64_t g_last_tsc = 0;
static uint32_t g_pick_rr = 0;
static uint32_t g_lucia_rr = 0;
static uint32_t g_lucia_next_tick = 0;
static uint32_t g_prev_pad[GAME_PAD_COUNT] = { 0, 0, 0, 0 };
static uint32_t g_toggle_cooldown = 0;
static uint32_t g_restore_retries = 0;
static uint32_t g_transition_cooldown = 0;

/* Active async appearance job */
typedef struct {
    uint32_t active;
    uint32_t handle;
    uint32_t ticks;
    uint32_t single_shot;
    uint32_t ttl_on_done;
    uint32_t pool_idx;
    uint32_t pool_sv;
    uint32_t has_pool_check;
    uint8_t *slot;
    uint64_t token_lo;
    uint32_t token_hi;
    uint32_t resume_mode;
    EntityHandle ent;
    uint64_t cache_key;
    uint32_t is_lucia_job;
    uint32_t is_restore_job;
    int32_t restore_snap_idx;
    uint32_t has_pending_snap;
} DressJob;

static DressJob g_job = { 0 };
static uint8_t g_zero16[16] = { 0 };
static ModestCache g_cache = { 0 };
static OutfitSnap g_snaps[MODEST_SNAP_MAX] = { 0 };
static OutfitSnap g_pending_snap = { 0 };
static uint32_t g_snap_evict_rr = 0;
static uint32_t g_restore_cursor = 0;

static void zero_mem(void *p, size_t n) {
    volatile uint8_t *b = (volatile uint8_t *)p;
    for (size_t i = 0; i < n; ++i) b[i] = 0;
}

static inline uint64_t read_tsc(void) {
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static inline bool is_valid_heap_ptr(uintptr_t p) {
    return p >= 0x400000ULL && p < 0x1000000000000ULL && (p & 7ULL) == 0;
}

static inline bool is_mission_or_script_ped(const uint8_t *ped) {
    return modest_is_mission_or_script_ped_fields(
        *(const uintptr_t *)(ped + 0x38),
        *(const uint32_t *)(ped + 0xb4),
        *(const uint8_t *)(ped + 0xb0));
}

/* Push an instant on-screen GTA VI HUD feed notification */
static void hud_feed(const char *msg, ModestToastId toast_id) {
    g_ctrl.last_toast_id = (uint32_t)toast_id;
    uintptr_t mgr = *(const uintptr_t *)(uintptr_t)GAME_HUD_FEED_MGR_PTR;
    uint8_t ready = *(const uint8_t *)(uintptr_t)GAME_HUD_READY_BYTE;
    if (ready && mgr >= 0x100000ULL && mgr < 0x800000000000ULL && (mgr & 7ULL) == 0) {
        ((void (*)(uintptr_t, const char *))GAME_HUD_FEED_TICKER)(mgr, msg);
    }
}

/* ---- Thread-safe engine wrappers ---- */
static bool entity_handle_safe(uintptr_t ped, EntityHandle *out, bool allow_alloc) {
    out->lo = 0;
    out->hi = 0;
    if (!is_valid_heap_ptr(ped)) return false;
    if ((*(const uint8_t *)(ped + 0xb0) & 1u) != 0u) return false;
    ((void (*)(uintptr_t))GAME_SCRIPT_LOCK)(GAME_SCRIPT_LOCK_OBJ);
    ((void (*)(uintptr_t, EntityHandle *, int))GAME_HANDLE_FROM_ENTITY)(ped, out, allow_alloc ? 1 : 0);
    ((void (*)(uintptr_t))GAME_SCRIPT_UNLOCK)(GAME_SCRIPT_LOCK_OBJ);
    return (out->lo | out->hi) != 0;
}

static bool slot_validate_locked(uint8_t *slot) {
    ((void (*)(uintptr_t))GAME_SCRIPT_LOCK)(GAME_SCRIPT_LOCK_OBJ);
    ((void (*)(uintptr_t))GAME_SCRIPT_LOCK)(GAME_WARDROBE_LOCK);
    int ok = ((int (*)(void *))GAME_REQUEST_VALID)(slot);
    ((void (*)(uintptr_t))GAME_SCRIPT_UNLOCK)(GAME_WARDROBE_LOCK);
    ((void (*)(uintptr_t))GAME_SCRIPT_UNLOCK)(GAME_SCRIPT_LOCK_OBJ);
    return ok != 0;
}

static bool slot_start_stream_locked(uint8_t *slot, uint64_t *out_tok_lo, uint32_t *out_tok_hi) {
    WdStreamArgs z64;
    zero_mem(&z64, sizeof(z64));
    ((void (*)(uintptr_t))GAME_SCRIPT_LOCK)(GAME_SCRIPT_LOCK_OBJ);
    ((void (*)(uintptr_t))GAME_SCRIPT_LOCK)(GAME_WARDROBE_LOCK);
    void *res = ((void *(*)(void *, int, void *, WdStreamArgs))GAME_APPEARANCE_START)(slot, 6, g_zero16, z64);
    if (res != NULL) {
        *out_tok_lo = *(uint64_t *)(slot + 0x00);
        *out_tok_hi = *(uint32_t *)(slot + 0x08);
    }
    ((void (*)(uintptr_t))GAME_SCRIPT_UNLOCK)(GAME_WARDROBE_LOCK);
    ((void (*)(uintptr_t))GAME_SCRIPT_UNLOCK)(GAME_SCRIPT_LOCK_OBJ);
    return res != NULL;
}

static inline NativeResult nat_call_r(uint64_t fn, const uint64_t *args, int n) {
    uint64_t empty[4] = { 0, 0, 0, 0 };
    NativeResult res;
    zero_mem(&res, sizeof(res));
    NativeCtx ctx;
    zero_mem(&ctx, sizeof(ctx));
    ctx.args = args ? args : empty;
    ctx.result = &res;
    ctx.arg_count = n;
    ((void (*)(NativeCtx *))fn)(&ctx);
    return res;
}

static inline uint64_t nat0(uint64_t fn) { return nat_call_r(fn, NULL, 0).slot[0]; }
static inline uint64_t nat1(uint64_t fn, uint64_t a) { uint64_t v[1] = { a }; return nat_call_r(fn, v, 1).slot[0]; }
static inline uint64_t nat2(uint64_t fn, uint64_t a, uint64_t b) { uint64_t v[2] = { a, b }; return nat_call_r(fn, v, 2).slot[0]; }
static inline uint64_t nat3(uint64_t fn, uint64_t a, uint64_t b, uint64_t c) { uint64_t v[3] = { a, b, c }; return nat_call_r(fn, v, 3).slot[0]; }
static inline uint64_t nat5(uint64_t fn, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e) {
    uint64_t v[5] = { a, b, c, d, e };
    return nat_call_r(fn, v, 5).slot[0];
}

static void release_job_slot(DressJob *j) {
    (void)nat2(NATIVE_RELEASE_APPEARANCE, j->token_lo, (uint64_t)j->token_hi);
    (void)nat1(NATIVE_FREE_APPEARANCE, j->handle);
}

static inline void ped_world_pos(const uint8_t *ped, float out[3]) {
    const float *m = (const float *)(ped + 0x40);
    int16_t cx = *(const int16_t *)(ped + 0x7c);
    int16_t cy = *(const int16_t *)(ped + 0x7e);
    out[0] = (float)cx * 32.0f + m[12];
    out[1] = (float)cy * 32.0f + m[13];
    out[2] = m[14];
}

static uint32_t item_skimpy_tags(uintptr_t def, uint32_t cat, uint32_t strict) {
    if (!def) return 0u;
    uintptr_t ptr = *(const uintptr_t *)(def + 0x30);
    uint16_t cnt = *(const uint16_t *)(def + 0x38);
    if (ptr < 0x100000ULL || ptr >= 0x800000000000ULL || (ptr & 7ULL) != 0) return 0u;
    if (cnt == 0 || cnt > 32u) return 0u;

    /* Copy validated group headers locally so unreadable inner pointers are skipped safely */
    WdTagGroup safe_groups[32];
    const WdTagGroup *raw = (const WdTagGroup *)ptr;
    for (uint16_t k = 0; k < cnt; ++k) {
        safe_groups[k] = raw[k];
        uintptr_t vp = (uintptr_t)raw[k].vals;
        if (vp < 0x100000ULL || vp >= 0x800000000000ULL || (vp & 3ULL) != 0) {
            safe_groups[k].vals = NULL;
            safe_groups[k].count = 0u;
        }
    }
    return modest_classify_tag_groups(safe_groups, cnt, cat, strict);
}

static bool slot_preserves_head(const uint8_t *slot, uint32_t orig_head, uint32_t orig_eyes, uint32_t orig_hair) {
    uint32_t cnt = *(const uint32_t *)(slot + 0x4c);
    const uint32_t *it = *(const uint32_t *const *)(slot + 0x50);
    return modest_items_preserve_identity(it, cnt, orig_head, orig_eyes, orig_hair);
}

static bool pool_slot_still_alive(uint32_t idx, uint32_t expected_sv, void *ctx) {
    (void)ctx;
    uint8_t *pool = *(uint8_t **)(uintptr_t)GAME_PED_POOL;
    if (!pool) return false;
    uint32_t cap = *(uint32_t *)(pool + 0x0c);
    if (idx >= cap || cap > 4096u) return false;
    uint32_t *slots = *(uint32_t **)(pool + 0x20);
    if (!slots || slots[idx] != expected_sv) return false;
    uint8_t *base = *(uint8_t **)pool;
    uint32_t stride = *(uint32_t *)(pool + 0x08);
    if (!base) return false;
    uint8_t *ped = base + (uintptr_t)stride * idx;
    uint8_t *states = *(uint8_t **)(uintptr_t)GAME_ENTITY_STATES;
    if (states) {
        uint8_t st = states[*(uint32_t *)(ped + 0x9c) & 0x1ffffu];
        if ((uint8_t)(st - 5u) < 2u) return false;
    }
    return true;
}

static uint32_t capture_slot_items(const uint8_t *slot, CustomItem *out, uint32_t max_n) {
    uint32_t cnt = *(const uint32_t *)(slot + 0x4c);
    const uint32_t *it = *(const uint32_t *const *)(slot + 0x50);
    if (!it || cnt == 0 || cnt > 255u) return 0u;
    uint32_t n = (cnt < max_n) ? cnt : max_n;
    for (uint32_t i = 0; i < n; ++i) {
        out[i].item_hash = it[i * 2u];
        out[i].var_hash = it[i * 2u + 1u];
    }
    return n;
}

static bool snap_stage_diff(const CustomItem *pre, uint32_t pre_n, const uint8_t *slot,
                            uint32_t pool_idx, uint32_t pool_sv, bool is_lucia) {
    CustomItem post[128];
    uint32_t post_n = capture_slot_items(slot, post, 128u);
    return modest_snap_build_diff(pre, pre_n, post, post_n, pool_idx, pool_sv, is_lucia, &g_pending_snap);
}

static void snap_commit_pending(void) {
    modest_snap_commit(g_snaps, MODEST_SNAP_MAX, &g_snap_evict_rr,
                       &g_pending_snap, pool_slot_still_alive, NULL);
    g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
}

static void slot_check_coverage(const uint8_t *slot, bool *has_upper, bool *has_lower) {
    *has_upper = false;
    *has_lower = false;
    uint32_t cnt = *(const uint32_t *)(slot + 0x4c);
    const uint32_t *it = *(const uint32_t *const *)(slot + 0x50);
    if (!it || cnt == 0 || cnt > 255u) return;

    uint32_t cats[255];
    uintptr_t (*lookup)(uintptr_t, uint32_t) = (uintptr_t (*)(uintptr_t, uint32_t))GAME_WARDROBE_ITEM_LOOKUP;
    for (uint32_t i = 0; i < cnt; ++i) {
        uintptr_t def = lookup(GAME_WARDROBE_REGISTRY, it[i * 2u]);
        cats[i] = def ? *(uint32_t *)(def + 0x18) : 0u;
    }
    modest_check_category_coverage(cats, cnt, has_upper, has_lower);
}

/* ---- Restore snapshotted outfit (Mode 6) ---- */
static bool start_restore_snap(uint32_t snap_idx) {
    OutfitSnap *s = &g_snaps[snap_idx];
    if (!s->active) return false;
    if (!pool_slot_still_alive(s->pool_idx, s->pool_sv, NULL)) {
        s->active = 0u;
        g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
        return false;
    }

    uint8_t *pool = *(uint8_t **)(uintptr_t)GAME_PED_POOL;
    uint8_t *base = *(uint8_t **)pool;
    uint32_t stride = *(uint32_t *)(pool + 0x08);
    uintptr_t ped = (uintptr_t)(base + (uintptr_t)stride * s->pool_idx);

    EntityHandle ent = { 0, 0 };
    if (!entity_handle_safe(ped, &ent, true)) {
        s->active = 0u;
        g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
        return false;
    }

    uint32_t handle = (uint32_t)nat0(NATIVE_ALLOC_APPEARANCE);
    if ((uint16_t)handle == 0xFFFFu) return false;

    uint8_t *slot = (uint8_t *)(GAME_APPEARANCE_SLOTS + (((uint64_t)(handle & 0xFFFFu)) << 7));
    uint64_t got = nat3(NATIVE_GET_PED_APPEARANCE, ent.lo, ent.hi, (uint64_t)handle);
    if (!(got & 1u)) {
        nat1(NATIVE_FREE_APPEARANCE, handle);
        s->active = 0u;
        g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
        return false;
    }

    uint32_t count = *(uint32_t *)(slot + 0x4c);
    uint32_t *items = *(uint32_t **)(slot + 0x50);
    uintptr_t (*lookup)(uintptr_t, uint32_t) = (uintptr_t (*)(uintptr_t, uint32_t))GAME_WARDROBE_ITEM_LOOKUP;
    uint32_t orig_head = 0, orig_eyes = 0, orig_hair = 0;
    if (items && count >= 1u && count <= 255u) {
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t ih = items[i * 2u];
            uintptr_t def = lookup(GAME_WARDROBE_REGISTRY, ih);
            uint32_t ch = def ? *(uint32_t *)(def + 0x18) : 0u;
            if (ch == CAT_HEADS && !orig_head) orig_head = ih;
            if (ch == CAT_EYES && !orig_eyes) orig_eyes = ih;
            if ((ch == CAT_HAIR_STYLES || ch == CAT_WIGS) && !orig_hair) orig_hair = ih;
        }
    }
    if (!orig_head || !orig_eyes) {
        nat1(NATIVE_FREE_APPEARANCE, handle);
        s->active = 0u;
        g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
        return false;
    }

    /* 1. Verify at least one original item is still loaded in the wardrobe registry.
     * GTA VI dynamically streams out unused NPC wardrobe definitions after a ped
     * has been dressed for a while; if all rem[] defs were unloaded, abort cleanly
     * instead of stripping the current outfit and falling back to rep_top[0]/rep_bot[0]. */
    uint32_t loaded_rems = 0u;
    for (uint32_t i = 0; i < s->rem_n; ++i) {
        if (s->rem[i].item_hash && lookup(GAME_WARDROBE_REGISTRY, s->rem[i].item_hash) != 0u) {
            loaded_rems++;
        }
    }
    if (s->rem_n > 0u && loaded_rems == 0u) {
        nat1(NATIVE_FREE_APPEARANCE, handle);
        s->active = 0u;
        g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
        return false;
    }

    /* 2. Remove replacement items added by ModestDresser */
    for (uint32_t i = 0; i < s->add_n; ++i) {
        if (s->add[i].item_hash) {
            (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)s->add[i].item_hash);
        }
    }

    /* 3. Batch re-add original items */
    uint32_t added_rems = 0u;
    for (uint32_t i = 0; i < s->rem_n; ++i) {
        uint32_t ih = s->rem[i].item_hash;
        uint32_t vh = s->rem[i].var_hash ? s->rem[i].var_hash : GAME_BASE_VARIANT;
        if (!ih) continue;
        uint64_t ok = nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)ih | ((uint64_t)vh << 32));
        if (!(ok & 1u) && vh != GAME_BASE_VARIANT) {
            ok = nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)ih | GAME_BASE_VARIANT_HI);
        }
        if (ok & 1u) added_rems++;
    }

    /* If none of the original items could be re-added, leave the ped's current outfit intact */
    if (s->rem_n > 0u && added_rems == 0u) {
        nat1(NATIVE_FREE_APPEARANCE, handle);
        s->active = 0u;
        g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
        return false;
    }

    /* 4. Per-item fallback if batch did not validate */
    if (!slot_validate_locked(slot) || !slot_preserves_head(slot, orig_head, orig_eyes, orig_hair)) {
        for (uint32_t i = 0; i < s->rem_n; ++i) {
            if (s->rem[i].item_hash) (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)s->rem[i].item_hash);
        }
        uint32_t kept_rems = 0u;
        for (uint32_t i = 0; i < s->rem_n; ++i) {
            uint32_t ih = s->rem[i].item_hash;
            uint32_t vh = s->rem[i].var_hash ? s->rem[i].var_hash : GAME_BASE_VARIANT;
            if (!ih) continue;
            uint64_t ok = nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)ih | ((uint64_t)vh << 32));
            bool valid = slot_validate_locked(slot);
            bool head_ok = slot_preserves_head(slot, orig_head, orig_eyes, orig_hair);
            if ((ok & 1u) && valid && head_ok) { kept_rems++; continue; }
            (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)ih);
            if (vh != GAME_BASE_VARIANT) {
                ok = nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)ih | GAME_BASE_VARIANT_HI);
                valid = slot_validate_locked(slot);
                head_ok = slot_preserves_head(slot, orig_head, orig_eyes, orig_hair);
                if ((ok & 1u) && valid && head_ok) { kept_rems++; continue; }
                (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)ih);
            }
        }
        if (s->rem_n > 0u && kept_rems == 0u) {
            nat1(NATIVE_FREE_APPEARANCE, handle);
            s->active = 0u;
            g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
            return false;
        }
    }

    /* 5. Zero-unclothed safety guard */
    bool has_upper = false, has_lower = false;
    slot_check_coverage(slot, &has_upper, &has_lower);
    if (!has_upper) {
        uint32_t t1 = g_ctrl.rep_top[0];
        uint64_t ok = nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)t1 | GAME_BASE_VARIANT_HI);
        if (!((ok & 1u) && slot_validate_locked(slot) && slot_preserves_head(slot, orig_head, orig_eyes, orig_hair))) {
            (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)t1);
            (void)nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)kRepTopRig2[0] | GAME_BASE_VARIANT_HI);
        }
    }
    if (!has_lower) {
        uint32_t b1 = g_ctrl.rep_bot[0];
        uint64_t ok = nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)b1 | GAME_BASE_VARIANT_HI);
        if (!((ok & 1u) && slot_validate_locked(slot) && slot_preserves_head(slot, orig_head, orig_eyes, orig_hair))) {
            (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)b1);
            (void)nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)kRepBotRig2[0] | GAME_BASE_VARIANT_HI);
        }
    }

    bool final_valid = slot_validate_locked(slot);
    bool final_head = slot_preserves_head(slot, orig_head, orig_eyes, orig_hair);
    slot_check_coverage(slot, &has_upper, &has_lower);
    uint64_t tok_lo = 0;
    uint32_t tok_hi = 0;
    if (final_valid && final_head && has_upper && has_lower &&
        slot_start_stream_locked(slot, &tok_lo, &tok_hi)) {
        g_job.active = 1u;
        g_job.handle = handle;
        g_job.ticks = 0u;
        g_job.single_shot = 0u;
        g_job.ttl_on_done = 0u;
        g_job.pool_idx = s->pool_idx;
        g_job.pool_sv = s->pool_sv;
        g_job.has_pool_check = 1u;
        g_job.slot = slot;
        g_job.token_lo = tok_lo;
        g_job.token_hi = tok_hi;
        g_job.resume_mode = MODEST_MODE_OFF;
        g_job.ent = ent;
        g_job.cache_key = 0u;
        g_job.is_lucia_job = s->is_lucia;
        g_job.is_restore_job = 1u;
        g_job.restore_snap_idx = (int32_t)snap_idx;
        g_job.has_pending_snap = 0u;
        g_ctrl.active_req = 1u;
        g_ctrl.last_err = MODEST_ERR_NONE;
        return true;
    }

    nat1(NATIVE_FREE_APPEARANCE, handle);
    s->active = 0u;
    g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
    g_ctrl.last_err = !final_head ? MODEST_ERR_HEAD_GUARD
                                  : (final_valid ? MODEST_ERR_STREAM_START : MODEST_ERR_INVALID_SLOT);
    return false;
}

/* Step active async appearance streaming request */
static void step_job(uint32_t now_tick) {
    DressJob *j = &g_job;
    if (!j->active) return;

    if (!j->is_restore_job && !j->single_shot &&
        (g_ctrl.mode == MODEST_MODE_OFF || g_ctrl.mode == MODEST_MODE_RESTORE)) {
        release_job_slot(j);
        g_pending_snap.active = 0u;
        j->active = 0u;
        g_ctrl.active_req = 0u;
        return;
    }

    if (j->has_pool_check && !pool_slot_still_alive(j->pool_idx, j->pool_sv, NULL)) {
        release_job_slot(j);
        g_pending_snap.active = 0u;
        if (j->is_restore_job && j->restore_snap_idx >= 0 &&
            j->restore_snap_idx < (int32_t)MODEST_SNAP_MAX) {
            g_snaps[j->restore_snap_idx].active = 0u;
            g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
        }
        j->active = 0u;
        g_ctrl.active_req = 0u;
        g_ctrl.last_err = MODEST_ERR_PED_DESPAWNED;
        if (j->single_shot) g_ctrl.mode = j->resume_mode;
        return;
    }

    uint64_t ready = nat2(NATIVE_IS_APPEARANCE_READY, j->token_lo, (uint64_t)j->token_hi);
    if (!(ready & 1u)) {
        if (++j->ticks < 150u) return;
        g_ctrl.last_err = MODEST_ERR_STREAM_TIMEOUT;
        g_ctrl.dressed_fail++;
        g_pending_snap.active = 0u;
        if (j->is_restore_job && j->restore_snap_idx >= 0 &&
            j->restore_snap_idx < (int32_t)MODEST_SNAP_MAX) {
            g_snaps[j->restore_snap_idx].active = 0u;
            g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
        }
    } else {
        uint64_t ok = nat5(NATIVE_SET_PED_APPEARANCE, j->ent.lo, j->ent.hi,
                           j->token_lo, (uint64_t)j->token_hi, 0u);
        if (ok & 1u) {
            if (j->is_restore_job) {
                g_ctrl.restored_ok++;
                if (j->restore_snap_idx >= 0 && j->restore_snap_idx < (int32_t)MODEST_SNAP_MAX) {
                    g_snaps[j->restore_snap_idx].active = 0u;
                    g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
                }
            } else {
                g_ctrl.dressed_ok++;
                if (j->is_lucia_job) g_ctrl.lucia_dressed++;
                if (j->has_pending_snap) snap_commit_pending();
            }
            g_ctrl.last_err = MODEST_ERR_NONE;
        } else {
            g_ctrl.dressed_fail++;
            g_ctrl.last_err = MODEST_ERR_SET_APP_FAILED;
            g_pending_snap.active = 0u;
            if (j->is_restore_job && j->restore_snap_idx >= 0 &&
                j->restore_snap_idx < (int32_t)MODEST_SNAP_MAX) {
                g_snaps[j->restore_snap_idx].active = 0u;
                g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
            }
        }
    }

    release_job_slot(j);
    if (j->cache_key) {
        modest_cache_set(&g_cache, j->cache_key, now_tick, j->ttl_on_done ? j->ttl_on_done : 60u);
    }
    j->active = 0u;
    g_ctrl.active_req = 0u;
    if (j->single_shot) g_ctrl.mode = j->resume_mode;
}

/* Apply a preset item array to a ped handle with per-item validation and identity lock */
static bool apply_preset_on_handle(uint32_t handle, uint8_t *slot, EntityHandle ent,
                                   uint32_t pool_idx, uint32_t pool_sv, bool has_pool,
                                   uint32_t orig_head, uint32_t orig_eyes, uint32_t orig_hair,
                                   const CustomItem *list, uint32_t n, uint32_t cflags,
                                   uint32_t resume_mode, bool single_shot, bool is_lucia,
                                   uint64_t cache_key, uint32_t ttl_on_done) {
    CustomItem pre[128];
    uint32_t pre_n = has_pool ? capture_slot_items(slot, pre, 128u) : 0u;

    uint32_t count = *(uint32_t *)(slot + 0x4c);
    uint32_t *items = *(uint32_t **)(slot + 0x50);
    uintptr_t (*lookup)(uintptr_t, uint32_t) = (uintptr_t (*)(uintptr_t, uint32_t))GAME_WARDROBE_ITEM_LOOKUP;

    uint32_t rem_list[32];
    uint32_t rem_n = 0u;
    if (items && count >= 1u && count <= 255u) {
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t ih = items[i * 2u];
            uintptr_t def = lookup(GAME_WARDROBE_REGISTRY, ih);
            uint32_t ch = def ? *(uint32_t *)(def + 0x18) : 0u;
            bool rm = false;
            if ((cflags & 1u) && (ch == CAT_SWEATSHIRTS || ch == CAT_SHIRTS || ch == CAT_TSHIRTS ||
                                  ch == CAT_TSHIRT_SINGULAR || ch == CAT_TANK_TOPS || ch == CAT_HOODIES ||
                                  ch == CAT_JACKETS || ch == CAT_COATS || ch == CAT_BODICES ||
                                  ch == CAT_BRAS || ch == CAT_DRESSES || ch == CAT_VESTS ||
                                  ch == CAT_GILETS || ch == CAT_APRONS || ch == CAT_COSTUME ||
                                  ch == CAT_LINGERIE || ch == CAT_SWIMSUITS || ch == CAT_BODYSUIT ||
                                  ch == CAT_FULL_BODY || ch == CAT_BASE_TOPS)) rm = true;
            if ((cflags & 2u) && (ch == CAT_HATS || ch == CAT_BANDANAS || ch == CAT_WRAPS ||
                                  ch == CAT_HAIR_ACCESSORIES || ch == CAT_MASKS)) rm = true;
            if ((cflags & 4u) && (ch == CAT_PANTS || ch == CAT_SHORTS || ch == CAT_SKIRTS ||
                                  ch == CAT_UNDERWEAR || ch == CAT_BASE_BOTTOMS)) rm = true;
            if (rm && rem_n < 32u) rem_list[rem_n++] = ih;
        }
    }
    for (uint32_t i = 0; i < rem_n; ++i) {
        (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)rem_list[i]);
    }

    uint32_t res_mask = 0u;
    for (uint32_t k = 0; k < n; ++k) {
        uint32_t ih = list[k].item_hash;
        uint32_t vh = list[k].var_hash ? list[k].var_hash : GAME_BASE_VARIANT;
        if (!ih) continue;

        uint64_t ok = nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)ih | ((uint64_t)vh << 32));
        bool valid = slot_validate_locked(slot);
        bool head_ok = slot_preserves_head(slot, orig_head, orig_eyes, orig_hair);
        if ((ok & 1u) && valid && head_ok) {
            res_mask |= (1u << k);
            continue;
        }
        (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)ih);
        if (vh != GAME_BASE_VARIANT) {
            ok = nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)ih | GAME_BASE_VARIANT_HI);
            valid = slot_validate_locked(slot);
            head_ok = slot_preserves_head(slot, orig_head, orig_eyes, orig_hair);
            if ((ok & 1u) && valid && head_ok) {
                res_mask |= (1u << k) | (1u << (k + 16u));
                continue;
            }
            (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)ih);
        }
    }
    g_ctrl.custom_res_mask = res_mask;

    if (single_shot) {
        uint32_t fcnt = *(uint32_t *)(slot + 0x4c);
        uint32_t *fitems = *(uint32_t **)(slot + 0x50);
        g_ctrl.diag_count = fcnt;
        if (fitems && fcnt <= 255u) {
            for (uint32_t i = 0; i < fcnt && i < 48u; ++i) {
                uint32_t ih = fitems[i * 2u];
                uintptr_t def = lookup(GAME_WARDROBE_REGISTRY, ih);
                g_ctrl.diag_items[i].item_hash = ih;
                g_ctrl.diag_items[i].variant_hash = fitems[i * 2u + 1u];
                g_ctrl.diag_items[i].cat_hash = def ? *(uint32_t *)(def + 0x18) : 0u;
                g_ctrl.diag_items[i].flags = 0u;
            }
        }
    }

    bool final_valid = slot_validate_locked(slot);
    bool final_head = slot_preserves_head(slot, orig_head, orig_eyes, orig_hair);
    uint64_t tok_lo = 0;
    uint32_t tok_hi = 0;
    if (final_valid && final_head && (res_mask != 0u) &&
        slot_start_stream_locked(slot, &tok_lo, &tok_hi)) {
        bool staged = has_pool && snap_stage_diff(pre, pre_n, slot, pool_idx, pool_sv, is_lucia);
        g_job.active = 1u;
        g_job.handle = handle;
        g_job.ticks = 0u;
        g_job.single_shot = single_shot ? 1u : 0u;
        g_job.ttl_on_done = ttl_on_done;
        g_job.pool_idx = pool_idx;
        g_job.pool_sv = pool_sv;
        g_job.has_pool_check = has_pool ? 1u : 0u;
        g_job.slot = slot;
        g_job.token_lo = tok_lo;
        g_job.token_hi = tok_hi;
        g_job.resume_mode = resume_mode;
        g_job.ent = ent;
        g_job.cache_key = cache_key;
        g_job.is_lucia_job = is_lucia ? 1u : 0u;
        g_job.is_restore_job = 0u;
        g_job.restore_snap_idx = -1;
        g_job.has_pending_snap = staged ? 1u : 0u;
        g_ctrl.active_req = 1u;
        g_ctrl.last_err = MODEST_ERR_NONE;
        return true;
    }

    nat1(NATIVE_FREE_APPEARANCE, handle);
    g_ctrl.dressed_fail++;
    g_ctrl.last_err = !final_head ? MODEST_ERR_HEAD_GUARD
                                  : (final_valid ? MODEST_ERR_STREAM_START : MODEST_ERR_INVALID_SLOT);
    return false;
}

/* Inspect (and optionally modestly dress) a single CPed* */
static bool inspect_or_dress_ped(uintptr_t ped, uint32_t pool_idx, uint32_t pool_sv, bool has_pool,
                                 uint64_t cache_key, bool do_dress, bool single_shot, uint32_t now_tick) {
    uint8_t *model = *(uint8_t **)(ped + 0x20);
    if (!model) { g_ctrl.last_err = MODEST_ERR_NO_MODEL; return false; }
    uint64_t mhash = *(uint64_t *)(model + 0x60);
    uint32_t m204 = *(uint32_t *)(model + 0x204);
    uint32_t m208 = *(uint32_t *)(model + 0x208);
    bool is_lucia = (mhash == HASH_LUCIA);

    EntityHandle ent = { 0, 0 };
    if (!entity_handle_safe(ped, &ent, true)) { g_ctrl.last_err = MODEST_ERR_NO_HANDLE; return false; }

    uint32_t handle = (uint32_t)nat0(NATIVE_ALLOC_APPEARANCE);
    if ((uint16_t)handle == 0xFFFFu) { g_ctrl.last_err = MODEST_ERR_ALLOC_FAILED; return false; }

    uint8_t *slot = (uint8_t *)(GAME_APPEARANCE_SLOTS + (((uint64_t)(handle & 0xFFFFu)) << 7));
    uint64_t got = nat3(NATIVE_GET_PED_APPEARANCE, ent.lo, ent.hi, (uint64_t)handle);
    if (!(got & 1u)) {
        nat1(NATIVE_FREE_APPEARANCE, handle);
        g_ctrl.last_err = MODEST_ERR_GET_APP_FAILED;
        return false;
    }

    uint32_t count = *(uint32_t *)(slot + 0x4c);
    uint32_t *items = *(uint32_t **)(slot + 0x50);
    uintptr_t (*lookup)(uintptr_t, uint32_t) = (uintptr_t (*)(uintptr_t, uint32_t))GAME_WARDROBE_ITEM_LOOKUP;

    if (single_shot) {
        g_ctrl.diag_ped = ped;
        g_ctrl.diag_model = mhash;
        g_ctrl.diag_ent_lo = ent.lo;
        g_ctrl.diag_ent_hi = ent.hi;
        g_ctrl.diag_count = count;
    }

    if (!single_shot && (!items || count == 0u || count > 255u)) {
        nat1(NATIVE_FREE_APPEARANCE, handle);
        if (cache_key) modest_cache_set(&g_cache, cache_key, now_tick, 15u);
        return false;
    }

    uint32_t strict = g_ctrl.strict;
    EvaluatedItem eval_items[255];
    uint32_t eval_n = (items && count <= 255u) ? count : 0u;
    for (uint32_t i = 0; i < eval_n; ++i) {
        uint32_t ih = items[i * 2u];
        uint32_t vh = items[i * 2u + 1u];
        uintptr_t def = lookup(GAME_WARDROBE_REGISTRY, ih);
        uint32_t ch = def ? *(uint32_t *)(def + 0x18) : 0u;
        uint32_t tags = item_skimpy_tags(def, ch, strict);
        eval_items[i].item_hash = ih;
        eval_items[i].var_hash = vh;
        eval_items[i].cat_hash = ch;
        eval_items[i].tag_bits = tags;

        if (single_shot && i < 48u) {
            bool item_s_top = modest_is_revealing_top(ch, strict) || ((tags & 1u) != 0u);
            bool item_s_bot = modest_is_revealing_bot(ch, strict) || ((tags & 2u) != 0u);
            bool item_sw = modest_is_swimsuit(ch) || ((tags & 4u) != 0u);
            uint32_t fl = (item_s_top ? 4u : 0u) | (item_s_bot ? 8u : 0u) | (item_sw ? 16u : 0u);
            if (!item_s_top && !item_sw && modest_is_modest_top(ch)) fl |= 1u;
            if (!item_s_bot && !item_sw && modest_is_modest_bot(ch)) fl |= 2u;
            g_ctrl.diag_items[i].item_hash = ih;
            g_ctrl.diag_items[i].variant_hash = vh;
            g_ctrl.diag_items[i].cat_hash = ch;
            g_ctrl.diag_items[i].flags = fl;
        }
    }

    OutfitEvalInput ein = {
        .items = eval_items,
        .item_count = eval_n,
        .model_m204 = m204,
        .model_m208 = m208,
        .is_lucia = is_lucia,
        .lucia_mode = g_ctrl.lucia_mode,
        .strict = strict,
    };
    OutfitEvalResult er;
    modest_evaluate_outfit(&ein, &er);

    g_ctrl.scanned++;
    g_ctrl.last_flags = er.flags;

    if (!do_dress) {
        nat1(NATIVE_FREE_APPEARANCE, handle);
        g_ctrl.last_err = MODEST_ERR_NONE;
        return false;
    }

    if (!single_shot && er.is_male) {
        nat1(NATIVE_FREE_APPEARANCE, handle);
        if (cache_key) modest_cache_set(&g_cache, cache_key, now_tick, 600u);
        return false;
    }

    if (!single_shot && (!er.orig_head || !er.orig_eyes)) {
        nat1(NATIVE_FREE_APPEARANCE, handle);
        if (cache_key) modest_cache_set(&g_cache, cache_key, now_tick, 180u);
        return false;
    }

    bool need_top = er.need_top;
    bool need_bot = er.need_bot;
    if (!single_shot && !need_top && !need_bot) {
        nat1(NATIVE_FREE_APPEARANCE, handle);
        if (cache_key) modest_cache_set(&g_cache, cache_key, now_tick, 75u);
        return false;
    }

    if (need_top || need_bot) g_ctrl.skimpy_found++;

    if (is_lucia && !single_shot) {
        uint32_t preset = g_ctrl.lucia_preset;
        bool use_2b = (preset == 2u) || (preset == 0u && ((g_lucia_rr++ & 1u) != 0u));
        const CustomItem *outfit = use_2b ? kLuciaOutfit2B : kLuciaOutfit1B;
        return apply_preset_on_handle(handle, slot, ent, pool_idx, pool_sv, has_pool,
                                      er.orig_head, er.orig_eyes, er.orig_hair, outfit, 5u, 1u | 2u | 4u,
                                      MODEST_MODE_AUTO, false, true, cache_key, 90u);
    }

    if (single_shot && !need_top && !need_bot) {
        need_top = true;
        need_bot = true;
    }

    CustomItem pre[128];
    uint32_t pre_n = has_pool ? capture_slot_items(slot, pre, 128u) : 0u;

    for (uint32_t i = 0; i < er.rem_n; ++i) {
        (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)er.rem_list[i]);
    }

    uint32_t pick = g_pick_rr++;
    uint32_t top_h = need_top ? g_ctrl.rep_top[pick & 3u] : 0u;
    uint32_t bot_h = need_bot ? g_ctrl.rep_bot[pick & 3u] : 0u;

    uint64_t ok = 1u;
    if (top_h) ok &= nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)top_h | GAME_BASE_VARIANT_HI);
    if (bot_h) ok &= nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)bot_h | GAME_BASE_VARIANT_HI);

    bool valid = slot_validate_locked(slot);
    bool head_ok = slot_preserves_head(slot, er.orig_head, er.orig_eyes, er.orig_hair);

    if (!((ok & 1u) && valid && head_ok)) {
        if (top_h) (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)top_h);
        if (bot_h) (void)nat2(NATIVE_REM_WARDROBE_ITEM, handle, (uint64_t)bot_h);
        uint32_t top2 = need_top ? kRepTopRig2[pick & 3u] : 0u;
        uint32_t bot2 = need_bot ? kRepBotRig2[pick & 3u] : 0u;
        ok = 1u;
        if (top2) ok &= nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)top2 | GAME_BASE_VARIANT_HI);
        if (bot2) ok &= nat2(NATIVE_ADD_WARDROBE_ITEM, handle, (uint64_t)bot2 | GAME_BASE_VARIANT_HI);
        valid = slot_validate_locked(slot);
        head_ok = slot_preserves_head(slot, er.orig_head, er.orig_eyes, er.orig_hair);
    }

    uint64_t tok_lo = 0;
    uint32_t tok_hi = 0;
    if ((ok & 1u) && valid && head_ok && slot_start_stream_locked(slot, &tok_lo, &tok_hi)) {
        bool staged = has_pool && snap_stage_diff(pre, pre_n, slot, pool_idx, pool_sv, is_lucia);
        g_job.active = 1u;
        g_job.handle = handle;
        g_job.ticks = 0u;
        g_job.single_shot = single_shot ? 1u : 0u;
        g_job.ttl_on_done = 60u;
        g_job.pool_idx = pool_idx;
        g_job.pool_sv = pool_sv;
        g_job.has_pool_check = has_pool ? 1u : 0u;
        g_job.slot = slot;
        g_job.token_lo = tok_lo;
        g_job.token_hi = tok_hi;
        g_job.resume_mode = MODEST_MODE_OFF;
        g_job.ent = ent;
        g_job.cache_key = cache_key;
        g_job.is_lucia_job = 0u;
        g_job.is_restore_job = 0u;
        g_job.restore_snap_idx = -1;
        g_job.has_pending_snap = staged ? 1u : 0u;
        g_ctrl.active_req = 1u;
        g_ctrl.last_err = MODEST_ERR_NONE;
        return true;
    }

    nat1(NATIVE_FREE_APPEARANCE, handle);
    g_ctrl.dressed_fail++;
    g_ctrl.last_err = !head_ok ? MODEST_ERR_HEAD_GUARD
                               : (valid ? MODEST_ERR_ADD_ITEM_FAILED : MODEST_ERR_INVALID_SLOT);
    if (cache_key) modest_cache_set(&g_cache, cache_key, now_tick, 300u);
    return false;
}

/* Mode 5: Apply custom outfit item list from host controller */
static bool apply_custom_outfit_ped(uintptr_t ped, uint32_t pool_idx, uint32_t pool_sv, bool has_pool) {
    uint8_t *model = *(uint8_t **)(ped + 0x20);
    if (!model) { g_ctrl.last_err = MODEST_ERR_NO_MODEL; return false; }

    EntityHandle ent = { 0, 0 };
    if (!entity_handle_safe(ped, &ent, true)) { g_ctrl.last_err = MODEST_ERR_NO_HANDLE; return false; }

    uint32_t handle = (uint32_t)nat0(NATIVE_ALLOC_APPEARANCE);
    if ((uint16_t)handle == 0xFFFFu) { g_ctrl.last_err = MODEST_ERR_ALLOC_FAILED; return false; }

    uint8_t *slot = (uint8_t *)(GAME_APPEARANCE_SLOTS + (((uint64_t)(handle & 0xFFFFu)) << 7));
    uint64_t got = nat3(NATIVE_GET_PED_APPEARANCE, ent.lo, ent.hi, (uint64_t)handle);
    if (!(got & 1u)) {
        nat1(NATIVE_FREE_APPEARANCE, handle);
        g_ctrl.last_err = MODEST_ERR_GET_APP_FAILED;
        return false;
    }

    uint32_t count = *(uint32_t *)(slot + 0x4c);
    uint32_t *items = *(uint32_t **)(slot + 0x50);
    uintptr_t (*lookup)(uintptr_t, uint32_t) = (uintptr_t (*)(uintptr_t, uint32_t))GAME_WARDROBE_ITEM_LOOKUP;
    uint32_t orig_head = 0, orig_eyes = 0, orig_hair = 0;
    if (items && count >= 1u && count <= 255u) {
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t ih = items[i * 2u];
            uintptr_t def = lookup(GAME_WARDROBE_REGISTRY, ih);
            uint32_t ch = def ? *(uint32_t *)(def + 0x18) : 0u;
            if (ch == CAT_HEADS && !orig_head) orig_head = ih;
            if (ch == CAT_EYES && !orig_eyes) orig_eyes = ih;
            if ((ch == CAT_HAIR_STYLES || ch == CAT_WIGS) && !orig_hair) orig_hair = ih;
        }
    }

    g_ctrl.diag_ped = ped;
    g_ctrl.diag_model = *(uint64_t *)(model + 0x60);
    uint32_t n = g_ctrl.custom_n;
    if (n > 8u) n = 8u;
    uint32_t cflags = g_ctrl.custom_flags;
    return apply_preset_on_handle(handle, slot, ent, pool_idx, pool_sv, has_pool,
                                  orig_head, orig_eyes, orig_hair, g_ctrl.custom_add, n, cflags,
                                  (cflags & 8u) ? MODEST_MODE_AUTO : MODEST_MODE_OFF, true,
                                  *(uint64_t *)(model + 0x60) == HASH_LUCIA, 0u, 0u);
}

static uintptr_t find_valid_pool_ped(uint8_t *pool, uintptr_t want_ped, uint32_t *out_idx, uint32_t *out_sv) {
    uint32_t cap = *(uint32_t *)(pool + 0x0c);
    if (cap == 0u || cap > 4096u) return 0u;
    uint8_t *base = *(uint8_t **)pool;
    uint32_t stride = *(uint32_t *)(pool + 0x08);
    uint32_t *slots = *(uint32_t **)(pool + 0x20);
    if (!base || !slots || stride == 0u || want_ped < (uintptr_t)base) return 0u;
    uintptr_t diff = want_ped - (uintptr_t)base;
    if (diff % stride != 0u) return 0u;
    uint32_t idx = (uint32_t)(diff / stride);
    if (idx >= cap) return 0u;
    uint32_t sv = slots[idx];
    if ((~sv & 0x1ffffu) != 0u) return 0u;
    if (out_idx) *out_idx = idx;
    if (out_sv) *out_sv = sv;
    return want_ped;
}

static uintptr_t find_closest_npc(const uint8_t *local, uint8_t *pool, uint32_t *out_idx, uint32_t *out_sv) {
    uint32_t cap = *(uint32_t *)(pool + 0x0c);
    if (cap == 0u || cap > 4096u) return 0u;
    uint8_t *base = *(uint8_t **)pool;
    uint32_t stride = *(uint32_t *)(pool + 0x08);
    uint32_t *slots = *(uint32_t **)(pool + 0x20);
    if (!base || !slots) return 0u;

    float lp[3];
    ped_world_pos(local, lp);

    uintptr_t best = 0u;
    uint32_t best_idx = 0u, best_sv = 0u;
    float best_d2 = 1e12f;
    for (uint32_t i = 0; i < cap; ++i) {
        uint32_t sv = slots[i];
        if ((~sv & 0x1ffffu) != 0u) continue;
        uint8_t *ped = base + (uintptr_t)stride * i;
        if (ped == local) continue;
        uint8_t *model = *(uint8_t **)(ped + 0x20);
        if (!model || *(uint32_t *)(model + 0x264) != GAME_HUMAN_MODEL_TYPE) continue;

        float pp[3];
        ped_world_pos(ped, pp);
        float dx = pp[0] - lp[0], dy = pp[1] - lp[1], dz = pp[2] - lp[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = (uintptr_t)ped;
            best_idx = i;
            best_sv = sv;
        }
    }
    if (out_idx) *out_idx = best_idx;
    if (out_sv) *out_sv = best_sv;
    return best;
}

/* ---- On-Demand Mature Content & Romance Monitor ---- */
static uint32_t g_blackout_fade_handle = 0;
static uint32_t g_blackout_active = 0;
static uint32_t g_blackout_scene_handle = 0;
static uint32_t g_blackout_miss_ticks = 0;
static uint32_t g_fastfwd_scene_handle = 0;
static uint32_t g_fastfwd_start_tick = 0;
static uint32_t g_fastfwd_rate_restored = 0;
static uint32_t g_fastfwd_rate_restored_tick = 0;
static float g_fastfwd_max_time = -1.0f;
static float g_scan_bo_scene_time = -1.0f;
static uint32_t g_alerted_scene_handle = 0;
static uint32_t g_alerted_rom_handle = 0;
static uint32_t g_last_skip_handle = 0;
static uint32_t g_last_cin_handle = 0;
static uint32_t g_content_scan_next = 0;
static uint32_t g_action_cooldown = 0;
static uint32_t g_anim_alert_cooldown = 0;
static uint32_t g_anim_suppress_until = 0;
static uint32_t g_anim_was_nearby = 0;
static uint32_t g_rom_clip_alert_cd = 0;
static uint32_t g_rom_clip_was_active = 0;
static uint32_t g_rom_clip_suppress_until = 0;
static uint32_t g_rom_auto_skip_handle = 0;
static uint32_t g_anim_ped_cursor = 0;

static uint32_t g_scan_flagged_handle = 0;
static uint32_t g_scan_flagged_hash = 0;
static uint32_t g_scan_flagged_skippable = 0;
static uint32_t g_scan_rom_handle = 0;
static uint32_t g_scan_rom_hash = 0;
static uint32_t g_scan_rom_skippable = 0;
static uint32_t g_scan_rom_clip = 0;
static uint32_t g_scan_any_skip_handle = 0;
static uint32_t g_scan_skipping_cutscene = 0;
static uintptr_t g_scan_anim_peds[16];
static uint32_t g_scan_anim_ped_n = 0;

#define AUDIO_MUTE_CAT_MAX 48u
#define AUDIO_MUTE_TABLE_MAX 256u
typedef struct {
    uintptr_t cat_ptr;
    float saved_db;
} MutedAudioCat;

static MutedAudioCat g_muted_cats[AUDIO_MUTE_CAT_MAX];
static uint32_t g_muted_cat_n = 0;
static uint32_t g_muted_cat_mode = AUDIO_MUTE_DIALOGUE;

static void audio_set_mute_frames(int32_t frames) {
    uintptr_t mixer = *(const uintptr_t *)(uintptr_t)GAME_AUDIO_MIXER_PTR;
    if (is_valid_heap_ptr(mixer)) {
        *(volatile int32_t *)(mixer + AUDIO_MIXER_MUTE_FRAMES) = frames;
    }
}

static void audio_dialogue_mute_restore(void) {
    for (uint32_t i = 0; i < g_muted_cat_n; ++i) {
        uintptr_t p = g_muted_cats[i].cat_ptr;
        if (is_valid_heap_ptr(p)) {
            *(volatile float *)(p + AUDIO_CAT_DYN_VOL_OFF) = g_muted_cats[i].saved_db;
        }
    }
    g_muted_cat_n = 0u;
    audio_set_mute_frames(0);
}

static void audio_apply_blackout_mute(void) {
    uint32_t mode = g_ctrl.audio_mute_mode;
    if (mode >= AUDIO_MUTE_FULL) {
        if (g_muted_cat_n > 0u) audio_dialogue_mute_restore();
        audio_set_mute_frames(60);
        return;
    }

    if (g_muted_cat_n > 0u && g_muted_cat_mode != mode) {
        audio_dialogue_mute_restore();
    }

    if (g_muted_cat_n == 0u) {
        uint32_t count = *(const volatile uint32_t *)(uintptr_t)GAME_AUDIO_CAT_MGR_COUNT;
        uintptr_t table = *(const volatile uintptr_t *)(uintptr_t)GAME_AUDIO_CAT_MGR_TABLE;
        if (count > 0u && count <= AUDIO_MUTE_TABLE_MAX && is_valid_heap_ptr(table)) {
            AudioCatNode nodes[AUDIO_MUTE_TABLE_MAX];
            uintptr_t ptrs[AUDIO_MUTE_TABLE_MAX];
            uint32_t valid_n = 0u;
            for (uint32_t i = 0; i < count; ++i) {
                uintptr_t entry = table + (uintptr_t)i * 16u;
                uintptr_t cat_ptr = *(const uintptr_t *)entry;
                uint32_t name_hash = *(const uint32_t *)(entry + 8u);
                if (!is_valid_heap_ptr(cat_ptr)) continue;
                nodes[valid_n].name_hash = name_hash;
                nodes[valid_n].parent_idx = *(const int16_t *)(cat_ptr + AUDIO_CAT_PARENT_IDX_OFF);
                nodes[valid_n].self_idx = *(const int16_t *)(cat_ptr + AUDIO_CAT_SELF_IDX_OFF);
                ptrs[valid_n] = cat_ptr;
                valid_n++;
            }
            for (uint32_t i = 0; i < valid_n && g_muted_cat_n < AUDIO_MUTE_CAT_MAX; ++i) {
                if (modest_audio_cat_should_mute(nodes, valid_n, i, mode)) {
                    uintptr_t p = ptrs[i];
                    g_muted_cats[g_muted_cat_n].cat_ptr = p;
                    g_muted_cats[g_muted_cat_n].saved_db = *(const volatile float *)(p + AUDIO_CAT_DYN_VOL_OFF);
                    g_muted_cat_n++;
                }
            }
            g_muted_cat_mode = mode;
        }
    }

    if (g_muted_cat_n == 0u) {
        /* Fallback to full PCM mute if audCategoryManager table could not be read */
        audio_set_mute_frames(60);
        return;
    }

    audio_set_mute_frames(0);
    for (uint32_t i = 0; i < g_muted_cat_n; ++i) {
        uintptr_t p = g_muted_cats[i].cat_ptr;
        if (is_valid_heap_ptr(p)) {
            *(volatile float *)(p + AUDIO_CAT_DYN_VOL_OFF) = -100.0f;
        }
    }
}

static void animscene_set_rate(uint32_t handle, float rate) {
    if (!handle) return;
    struct {
        uint64_t pad0;
        uint64_t handle64;
        uint32_t pad1;
    } box = { 0, (uint64_t)handle, 0 };
    ((void (*)(const void *, float))GAME_ANIMSCENE_SET_RATE)(&box, rate);
}

static void blackout_start(uint32_t scene_handle) {
    if (!g_blackout_active) {
        uintptr_t fmgr = *(const uintptr_t *)(uintptr_t)GAME_FADE_MGR_PTR;
        if (is_valid_heap_ptr(fmgr)) {
            g_blackout_fade_handle = ((uint32_t (*)(uintptr_t, uint32_t, uint32_t))GAME_FADE_START_OUT)(
                fmgr, 150u, 0xff000000u);
        }
        g_blackout_active = 1u;
        g_ctrl.blackouts_used++;
    }
    g_blackout_scene_handle = scene_handle;
    g_blackout_miss_ticks = 0u;
    audio_apply_blackout_mute();
}

static void blackout_stop(void) {
    if (g_fastfwd_scene_handle != 0u) {
        animscene_set_rate(g_fastfwd_scene_handle, 1.0f);
        g_fastfwd_scene_handle = 0u;
        g_fastfwd_rate_restored = 0u;
        g_fastfwd_rate_restored_tick = 0u;
        g_fastfwd_max_time = -1.0f;
    }
    if (g_blackout_fade_handle != 0u) {
        uintptr_t fmgr = *(const uintptr_t *)(uintptr_t)GAME_FADE_MGR_PTR;
        if (is_valid_heap_ptr(fmgr)) {
            ((void (*)(uintptr_t, uint32_t, uint32_t, uint32_t))GAME_FADE_STOP)(
                fmgr, g_blackout_fade_handle, 250u, 0xff000000u);
        }
        g_blackout_fade_handle = 0u;
    }
    if (g_blackout_active || g_muted_cat_n > 0u) {
        audio_dialogue_mute_restore();
        g_blackout_active = 0u;
        g_blackout_scene_handle = 0u;
        g_blackout_miss_ticks = 0u;
    }
}

static void animscene_trigger_skip(uint32_t handle) {
    if (!handle) return;
    uint64_t args_buf[4] = { 0, 0, (uint64_t)handle, 0 };
    uint64_t *args_ptr = args_buf;
    uint64_t ret_val = 0;
    struct {
        uint64_t **args_pp;
        uint64_t *ret_p;
    } ctx = { &args_ptr, &ret_val };
    ((void (*)(void *))NATIVE_ANIMSCENE_SKIP)(&ctx);
}

static bool clear_ped_tasks_safe(uintptr_t ped) {
    EntityHandle ent = { 0, 0 };
    if (!entity_handle_safe(ped, &ent, true)) return false;
    uint64_t args[2] = { ent.lo, ent.hi };
    nat_call_r(NATIVE_CLEAR_PED_TASKS, args, 2);
    return true;
}

static uint32_t clear_jason_lucia_tasks(void) {
    uint8_t *pool = *(uint8_t **)(uintptr_t)GAME_PED_POOL;
    if (!is_valid_heap_ptr((uintptr_t)pool)) return 0u;
    uint8_t *pbase = *(uint8_t **)pool;
    uint32_t pstride = *(uint32_t *)(pool + 0x08);
    uint32_t pcap = *(uint32_t *)(pool + 0x0c);
    uint32_t *pslots = *(uint32_t **)(pool + 0x20);
    if (!is_valid_heap_ptr((uintptr_t)pbase) || !is_valid_heap_ptr((uintptr_t)pslots) ||
        pstride == 0u || pcap == 0u || pcap > 4096u) return 0u;

    uint32_t cleared = 0u;
    for (uint32_t i = 0; i < pcap; ++i) {
        uint32_t sv = pslots[i];
        if ((~sv & 0x1ffffu) != 0u) continue;
        uint8_t *ped = pbase + (uintptr_t)pstride * i;
        uint8_t *model = *(uint8_t **)(ped + 0x20);
        if (!is_valid_heap_ptr((uintptr_t)model) ||
            *(const uint32_t *)(model + 0x264) != GAME_HUMAN_MODEL_TYPE) continue;
        uint64_t mh = *(const uint64_t *)(model + 0x60);
        if (mh == HASH_JASON || mh == HASH_LUCIA) {
            if (clear_ped_tasks_safe((uintptr_t)ped)) cleared++;
        }
    }
    return cleared;
}

static bool ped_playing_dict_in(uintptr_t ped, const uint32_t *table, uint32_t table_n) {
    if (!is_valid_heap_ptr(ped) || (*(const uint8_t *)(ped + 0xb0) & 1u) != 0u) return false;

    uint8_t *(*get_anim)(uint64_t, uint64_t, int, int) =
        (uint8_t *(*)(uint64_t, uint64_t, int, int))GAME_GET_SCRIPTED_ANIM;

    ((void (*)(uintptr_t))GAME_SCRIPT_LOCK)(GAME_SCRIPT_LOCK_OBJ);
    EntityHandle ent = { 0, 0 };
    ((void (*)(uintptr_t, EntityHandle *, int))GAME_HANDLE_FROM_ENTITY)(ped, &ent, 0);
    bool hit = false;
    if (ent.lo | ent.hi) {
        for (int pri = 1; pri >= 0 && !hit; --pri) {
            uint8_t *task = get_anim(ent.lo, ent.hi, 0, pri);
            if (is_valid_heap_ptr((uintptr_t)task) &&
                ((*(const uint32_t *)(task + 0xd0) & 0x7ffu) == 1u)) {
                uint32_t dh = *(const uint32_t *)(task + 0xab8);
                if (modest_hash_in_sorted(table, table_n, dh)) {
                    hit = true;
                }
            }
        }
    }
    ((void (*)(uintptr_t))GAME_SCRIPT_UNLOCK)(GAME_SCRIPT_LOCK_OBJ);
    return hit;
}

static void add_flagged_anim_ped(uintptr_t ped) {
    if (!ped || g_scan_anim_ped_n >= 16u) return;
    for (uint32_t i = 0; i < g_scan_anim_ped_n; ++i) {
        if (g_scan_anim_peds[i] == ped) return;
    }
    g_scan_anim_peds[g_scan_anim_ped_n++] = ped;
}

static uint32_t clear_flagged_ambient_anims(void) {
    uint32_t cleared = 0u;
    for (uint32_t i = 0; i < g_scan_anim_ped_n; ++i) {
        if (clear_ped_tasks_safe(g_scan_anim_peds[i])) cleared++;
    }
    return cleared;
}

static void skip_romance_now(uint32_t now_tick, uint32_t rom_handle, bool rom_skippable, bool rom_clip_active) {
    if (rom_handle != 0u) {
        if (rom_skippable) {
            animscene_trigger_skip(rom_handle);
        } else {
            blackout_start(rom_handle);
            animscene_set_rate(rom_handle, 6.0f);
            g_fastfwd_scene_handle = rom_handle;
            g_fastfwd_start_tick = now_tick;
            g_fastfwd_rate_restored = 0u;
            g_fastfwd_rate_restored_tick = 0u;
            g_fastfwd_max_time = -1.0f;
        }
    }
    if (rom_clip_active) {
        clear_jason_lucia_tasks();
        g_rom_clip_suppress_until = now_tick + 90u;
    }
    g_ctrl.romance_skipped++;
    hud_feed("Modest Mode: Skipped romance animation", TOAST_ROMANCE_SKIPPED);
    g_ctrl.toggle_seq++;
}

static void scan_active_content(bool *out_blackout_scene_alive) {
    g_scan_flagged_handle = 0u;
    g_scan_flagged_hash = 0u;
    g_scan_flagged_skippable = 0u;
    g_scan_rom_handle = 0u;
    g_scan_rom_hash = 0u;
    g_scan_rom_skippable = 0u;
    g_scan_rom_clip = 0u;
    g_scan_any_skip_handle = 0u;
    g_scan_skipping_cutscene = 0u;
    g_scan_anim_ped_n = 0u;
    g_scan_bo_scene_time = -1.0f;
    bool bo_alive = false;

    uint8_t *local = *(uint8_t **)(uintptr_t)GAME_LOCAL_PED_POINTER;
    uint8_t *pool = *(uint8_t **)(uintptr_t)GAME_PED_POOL;
    float lp[3] = { 0.0f, 0.0f, 0.0f };
    bool has_local = is_valid_heap_ptr((uintptr_t)local);
    if (has_local) ped_world_pos(local, lp);

    uint8_t *pbase = NULL;
    uint32_t pstride = 0u, pcap = 0u;
    uint32_t *pslots = NULL;
    if (is_valid_heap_ptr((uintptr_t)pool)) {
        pbase = *(uint8_t **)pool;
        pstride = *(uint32_t *)(pool + 0x08);
        pcap = *(uint32_t *)(pool + 0x0c);
        pslots = *(uint32_t **)(pool + 0x20);
        if (!is_valid_heap_ptr((uintptr_t)pbase) || !is_valid_heap_ptr((uintptr_t)pslots) ||
            pstride == 0u || pcap == 0u || pcap > 4096u) {
            pbase = NULL;
        }
    }
    uintptr_t pbase_u = (uintptr_t)pbase;
    uintptr_t pend_u = pbase ? (pbase_u + (uintptr_t)pstride * (uintptr_t)pcap) : 0u;

    /* 1. Thread-safe CAnimSceneManager scan matching engine lock hierarchy */
    uint32_t handles[512];
    uint32_t handle_n = 0u;
    void (*rw_lock)(uintptr_t) = (void (*)(uintptr_t))GAME_RWLOCK_READ_LOCK;
    void (*rw_unlock)(uintptr_t) = (void (*)(uintptr_t))GAME_RWLOCK_READ_UNLOCK;
    uint8_t *(*lookup_scene)(uint32_t, int) = (uint8_t *(*)(uint32_t, int))GAME_ANIMSCENE_LOOKUP;

    rw_lock(GAME_ANIMSCENE_MGR_LOCK);
    uint8_t *asmgr = *(uint8_t **)(uintptr_t)GAME_ANIMSCENE_MGR_PTR;
    if (is_valid_heap_ptr((uintptr_t)asmgr)) {
        uint32_t cap = *(const uint32_t *)(asmgr + 0x18);
        uint32_t cnt = *(const uint32_t *)(asmgr + 0x1c);
        uint8_t **arr = *(uint8_t ***)(asmgr + 0x20);
        if (cnt > 0u && cnt <= cap && cap <= 4096u && is_valid_heap_ptr((uintptr_t)arr)) {
            for (uint32_t i = 0; i < cnt && handle_n < 512u; ++i) {
                uint8_t *sc = arr[i];
                if (!is_valid_heap_ptr((uintptr_t)sc)) continue;
                if (*(const uint64_t *)sc != VTABLE_ANIMSCENE) continue;
                uint32_t h = *(const uint32_t *)(sc + 0x60);
                if (h != 0u) handles[handle_n++] = h;
            }
        }
    }
    rw_unlock(GAME_ANIMSCENE_MGR_LOCK);

    for (uint32_t i = 0; i < handle_n; ++i) {
        uint32_t shandle = handles[i];
        uint8_t *sc = lookup_scene(shandle, 1);
        if (!is_valid_heap_ptr((uintptr_t)sc) || *(const uint64_t *)sc != VTABLE_ANIMSCENE) continue;

        int8_t lidx = *(const int8_t *)(sc + 0xe24);
        if (lidx < 0 || lidx >= 64) continue;
        uintptr_t slock = GAME_ANIMSCENE_LOCKS + (uintptr_t)(uint32_t)lidx * 0x28u;
        rw_lock(slock);

        uint8_t b49 = *(const uint8_t *)(sc + 0x49);
        int32_t st = *(const int32_t *)(sc + 0x43c);
        uint32_t fl494 = *(const uint32_t *)(sc + 0x494);
        bool active_playing = ((b49 & 0x18u) == 0u) && (st >= 6 && st <= 8) && ((fl494 & 0x10u) != 0u);

        uint32_t shash = 0u;
        bool skippable = false;
        uintptr_t sped = 0u;
        float sc_time = -1.0f;
        if (active_playing) {
            shash = *(const uint32_t *)(sc + 0x5c);
            uint8_t *meta = *(uint8_t **)(sc + 0x08);
            skippable = ((*(const uint8_t *)(sc + 0x496) & 0x20u) != 0u) &&
                        is_valid_heap_ptr((uintptr_t)meta) &&
                        (*(const uint64_t *)meta == VTABLE_ANIMSCENE_META) &&
                        ((*(const uint8_t *)(meta + 0x158) & 4u) != 0u);
            sped = *(const uintptr_t *)(sc + 0x7d8);
            if (g_blackout_scene_handle != 0u && shandle == g_blackout_scene_handle) {
                sc_time = *(const float *)(sc + ANIMSCENE_CUR_TIME_OFF);
            }
        }
        rw_unlock(slock);

        if (!active_playing) continue;
        if (st == 8) g_scan_skipping_cutscene = 1u;

        if (g_blackout_scene_handle != 0u && shandle == g_blackout_scene_handle) {
            bo_alive = true;
            g_scan_bo_scene_time = sc_time;
        }
        if (skippable && g_scan_any_skip_handle == 0u) g_scan_any_skip_handle = shandle;

        if (g_scan_flagged_handle == 0u &&
            modest_hash_in_sorted(kMatureSceneHashes, (uint32_t)MATURE_SCENE_HASH_COUNT, shash)) {
            g_scan_flagged_handle = shandle;
            g_scan_flagged_hash = shash;
            g_scan_flagged_skippable = skippable ? 1u : 0u;
        } else if (g_ctrl.romance_mode != ROMANCE_MODE_OFF && g_scan_rom_handle == 0u &&
                   modest_hash_in_sorted(kRomanceSceneHashes, (uint32_t)ROMANCE_SCENE_HASH_COUNT, shash)) {
            g_scan_rom_handle = shandle;
            g_scan_rom_hash = shash;
            g_scan_rom_skippable = skippable ? 1u : 0u;
        } else if (has_local && pbase &&
                   modest_hash_in_sorted(kMatureScenarioHashes, (uint32_t)MATURE_SCENARIO_HASH_COUNT, shash)) {
            if (sped >= pbase_u && sped < pend_u && ((sped - pbase_u) % pstride) == 0u &&
                sped != (uintptr_t)local) {
                float pp[3];
                ped_world_pos((const uint8_t *)sped, pp);
                float dx = pp[0] - lp[0], dy = pp[1] - lp[1], dz = pp[2] - lp[2];
                if (dx * dx + dy * dy + dz * dz <= 900.0f) {
                    add_flagged_anim_ped(sped);
                }
            }
        }
    }

    /* 2. Locked CTaskScriptedAnimation scan */
    uint8_t *states = *(uint8_t **)(uintptr_t)GAME_ENTITY_STATES;
    if (has_local && pbase && g_ctrl.mode == MODEST_MODE_AUTO && g_ctrl.content_filter_en) {
        if (g_ctrl.romance_mode != ROMANCE_MODE_OFF) {
            for (uint32_t i = 0; i < pcap && !g_scan_rom_clip; ++i) {
                uint32_t sv = pslots[i];
                if ((~sv & 0x1ffffu) != 0u) continue;
                uint8_t *ped = pbase + (uintptr_t)pstride * i;
                uint8_t *model = *(uint8_t **)(ped + 0x20);
                if (!is_valid_heap_ptr((uintptr_t)model) ||
                    *(const uint32_t *)(model + 0x264) != GAME_HUMAN_MODEL_TYPE) continue;
                uint64_t mh = *(const uint64_t *)(model + 0x60);
                if (mh != HASH_JASON && mh != HASH_LUCIA) continue;
                if (states) {
                    uint8_t st = states[*(const uint32_t *)(ped + 0x9c) & 0x1ffffu];
                    if ((uint8_t)(st - 5u) < 2u) continue;
                }
                if (ped_playing_dict_in((uintptr_t)ped, kRomanceClipDictHashes, (uint32_t)ROMANCE_CLIP_DICT_COUNT)) {
                    g_scan_rom_clip = 1u;
                }
            }
        }

        uint32_t checked = 0u;
        uint32_t steps = 0u;
        while (steps < pcap && checked < 12u) {
            uint32_t i = g_anim_ped_cursor % pcap;
            g_anim_ped_cursor = (i + 1u) % pcap;
            steps++;

            uint32_t sv = pslots[i];
            if ((~sv & 0x1ffffu) != 0u) continue;
            uint8_t *ped = pbase + (uintptr_t)pstride * i;
            if (ped == local) continue;
            uint8_t *model = *(uint8_t **)(ped + 0x20);
            if (!is_valid_heap_ptr((uintptr_t)model) ||
                *(const uint32_t *)(model + 0x264) != GAME_HUMAN_MODEL_TYPE) continue;
            uint64_t mh = *(const uint64_t *)(model + 0x60);
            if (mh == HASH_JASON || mh == HASH_LUCIA) continue;
            uint32_t m204 = *(const uint32_t *)(model + 0x204);
            uint32_t m208 = *(const uint32_t *)(model + 0x208);
            if (m204 == MODEL_MALE_204 || m208 == MODEL_MALE_208) continue;
            if (states) {
                uint8_t st = states[*(const uint32_t *)(ped + 0x9c) & 0x1ffffu];
                if ((uint8_t)(st - 5u) < 2u) continue;
            }

            float pp[3];
            ped_world_pos(ped, pp);
            float dx = pp[0] - lp[0], dy = pp[1] - lp[1], dz = pp[2] - lp[2];
            if (dx * dx + dy * dy + dz * dz > 625.0f) continue;

            checked++;
            if (ped_playing_dict_in((uintptr_t)ped, kMatureClipDictHashes, (uint32_t)MATURE_CLIP_DICT_COUNT)) {
                add_flagged_anim_ped((uintptr_t)ped);
            }
        }
    }

    if (out_blackout_scene_alive) *out_blackout_scene_alive = bo_alive;

    g_ctrl.active_scene_hash = g_scan_flagged_hash ? g_scan_flagged_hash : g_scan_rom_hash;
    g_ctrl.active_scene_handle = g_scan_flagged_handle ? g_scan_flagged_handle : g_scan_rom_handle;
    g_ctrl.active_scene_flags =
        (g_scan_flagged_handle ? SCENE_FLAG_MATURE_ACTIVE : 0u) |
        (g_scan_flagged_skippable ? SCENE_FLAG_MATURE_SKIP : 0u) |
        (g_scan_anim_ped_n > 0u ? SCENE_FLAG_ANIM_NEARBY : 0u) |
        (g_blackout_active ? SCENE_FLAG_BLACKOUT_ACTIVE : 0u) |
        (g_scan_any_skip_handle ? SCENE_FLAG_ANY_SKIPPABLE : 0u) |
        ((g_scan_rom_handle != 0u || g_scan_rom_clip != 0u) ? SCENE_FLAG_ROMANCE_ACTIVE : 0u);
}

static void step_content_monitor(uint32_t now_tick, bool action_up_edge, bool is_loading, bool is_switching) {
    if (is_loading && g_blackout_active) {
        blackout_stop();
    }
    if (g_blackout_active) {
        audio_apply_blackout_mute();
    }

    bool need_scan = action_up_edge ||
                     g_blackout_active ||
                     (g_ctrl.mode == MODEST_MODE_AUTO && g_ctrl.content_filter_en &&
                      (int32_t)(now_tick - g_content_scan_next) >= 0);

    bool bo_scene_alive = false;
    if (need_scan && !is_loading && !is_switching) {
        g_content_scan_next = now_tick + 8u;
        scan_active_content(&bo_scene_alive);

        if (g_blackout_active && g_blackout_scene_handle != 0u) {
            if (bo_scene_alive) {
                g_blackout_miss_ticks = 0u;
                if (g_fastfwd_scene_handle != 0u) {
                    uint32_t elapsed = now_tick - g_fastfwd_start_tick;
                    uint32_t rr_elapsed = g_fastfwd_rate_restored
                                              ? (g_fastfwd_rate_restored_tick - g_fastfwd_start_tick)
                                              : 0u;
                    ModestFastFwdAction act = modest_fastfwd_evaluate(
                        elapsed, g_scan_bo_scene_time, g_fastfwd_max_time,
                        g_fastfwd_rate_restored != 0u, rr_elapsed);
                    if (g_scan_bo_scene_time > g_fastfwd_max_time) {
                        g_fastfwd_max_time = g_scan_bo_scene_time;
                    }
                    if (act == FASTFWD_RESTORE_RATE_1X) {
                        animscene_set_rate(g_fastfwd_scene_handle, 1.0f);
                        clear_jason_lucia_tasks();
                        g_fastfwd_rate_restored = 1u;
                        g_fastfwd_rate_restored_tick = now_tick;
                    } else if (act == FASTFWD_ABORT_BLACKOUT) {
                        g_rom_auto_skip_handle = g_fastfwd_scene_handle;
                        g_alerted_rom_handle = g_fastfwd_scene_handle;
                        blackout_stop();
                        hud_feed("Modest Mode: View & audio restored", TOAST_VIEW_RESTORED);
                        g_ctrl.toggle_seq++;
                    }
                }
            } else if (++g_blackout_miss_ticks >= 5u) {
                bool was_fastfwd = (g_fastfwd_scene_handle != 0u);
                blackout_stop();
                if (!was_fastfwd) {
                    hud_feed("Modest Mode: Scene ended - view restored", TOAST_SCENE_ENDED_RESTORED);
                    g_ctrl.toggle_seq++;
                }
            }
        }

        if (g_ctrl.mode == MODEST_MODE_AUTO) {
            uint32_t cur_cin = g_scan_flagged_handle ? g_scan_flagged_handle : g_scan_any_skip_handle;
            if (cur_cin != 0u && cur_cin != g_last_cin_handle) {
                g_last_cin_handle = cur_cin;
                g_lucia_next_tick = 0u;
            } else if (cur_cin == 0u) {
                g_last_cin_handle = 0u;
            }
        }

        if (g_ctrl.mode == MODEST_MODE_AUTO && g_ctrl.content_filter_en && !g_blackout_active) {
            /* A. Explicit mature scene prompt (never auto-skips) */
            if (g_scan_flagged_handle != 0u && g_scan_flagged_handle != g_alerted_scene_handle) {
                g_alerted_scene_handle = g_scan_flagged_handle;
                g_ctrl.scenes_alerted++;
                if (g_scan_flagged_skippable) {
                    hud_feed("Mature scene: Press R3 + Left to skip", TOAST_SCENE_SKIP_PROMPT);
                } else {
                    hud_feed("Mature scene: Press R3 + Left to hide & mute", TOAST_SCENE_HIDE_PROMPT);
                }
                g_ctrl.toggle_seq++;
            } else if (g_scan_flagged_handle == 0u) {
                g_alerted_scene_handle = 0u;
            }

            /* B. Jason & Lucia romance animations */
            if (g_ctrl.romance_mode != ROMANCE_MODE_OFF && g_scan_flagged_handle == 0u) {
                bool rom_scene = (g_scan_rom_handle != 0u);
                bool rom_clip = (g_scan_rom_clip != 0u);

                if (rom_clip && (int32_t)(now_tick - g_rom_clip_suppress_until) < 0) {
                    clear_jason_lucia_tasks();
                } else if (g_ctrl.romance_mode == ROMANCE_MODE_AUTO) {
                    if (rom_scene && g_scan_rom_handle != g_rom_auto_skip_handle) {
                        g_rom_auto_skip_handle = g_scan_rom_handle;
                        skip_romance_now(now_tick, g_scan_rom_handle, g_scan_rom_skippable != 0u, rom_clip);
                    } else if (!rom_scene && rom_clip) {
                        skip_romance_now(now_tick, 0u, false, true);
                    }
                    if (!rom_scene) g_rom_auto_skip_handle = 0u;
                } else if (g_ctrl.romance_mode == ROMANCE_MODE_PROMPT) {
                    if (rom_scene && g_scan_rom_handle != g_alerted_rom_handle) {
                        g_alerted_rom_handle = g_scan_rom_handle;
                        g_ctrl.romance_alerted++;
                        hud_feed("Romance animation: Press R3 + Left to skip", TOAST_ROMANCE_PROMPT);
                        g_ctrl.toggle_seq++;
                    } else if (!rom_scene) {
                        g_alerted_rom_handle = 0u;
                    }

                    if (!rom_scene && rom_clip) {
                        if (!g_rom_clip_was_active || (int32_t)(now_tick - g_rom_clip_alert_cd) >= 0) {
                            g_rom_clip_was_active = 1u;
                            g_rom_clip_alert_cd = now_tick + 300u;
                            g_ctrl.romance_alerted++;
                            hud_feed("Romance animation: Press R3 + Left to skip", TOAST_ROMANCE_PROMPT);
                            g_ctrl.toggle_seq++;
                        }
                    } else if (!rom_clip) {
                        g_rom_clip_was_active = 0u;
                    }
                }
            }

            /* C. Nearby NPC mature choreography alert */
            if (g_scan_anim_ped_n > 0u) {
                if ((int32_t)(now_tick - g_anim_suppress_until) < 0) {
                    g_ctrl.anims_cleared += clear_flagged_ambient_anims();
                } else if (g_scan_flagged_handle == 0u && g_scan_rom_handle == 0u && !g_scan_rom_clip &&
                           (!g_anim_was_nearby || (int32_t)(now_tick - g_anim_alert_cooldown) >= 0)) {
                    g_anim_was_nearby = 1u;
                    g_anim_alert_cooldown = now_tick + 600u;
                    hud_feed("Mature animation nearby: Press R3 + Left to clear", TOAST_ANIM_NEARBY_PROMPT);
                    g_ctrl.toggle_seq++;
                }
            } else {
                g_anim_was_nearby = 0u;
            }
        }
    }

    /* On-demand R3 + D-Pad Left action */
    if (action_up_edge && !is_loading && (int32_t)(now_tick - g_action_cooldown) >= 0) {
        g_action_cooldown = now_tick + 16u;
        if (g_blackout_active) {
            blackout_stop();
            hud_feed("Modest Mode: View & audio restored", TOAST_VIEW_RESTORED);
            g_ctrl.toggle_seq++;
        } else if (g_scan_flagged_handle != 0u) {
            uint32_t th = g_scan_flagged_handle;
            if (g_scan_flagged_skippable && th != g_last_skip_handle) {
                g_last_skip_handle = th;
                animscene_trigger_skip(th);
                g_ctrl.scenes_skipped++;
                hud_feed("Modest Mode: Skipping scene...", TOAST_SCENE_SKIPPING);
                g_ctrl.toggle_seq++;
            } else {
                blackout_start(th);
                hud_feed("Modest Mode: Scene hidden (R3 + Left to reveal)", TOAST_SCENE_HIDDEN);
                g_ctrl.toggle_seq++;
            }
        } else if (g_scan_rom_handle != 0u || g_scan_rom_clip != 0u) {
            skip_romance_now(now_tick, g_scan_rom_handle, g_scan_rom_skippable != 0u, g_scan_rom_clip != 0u);
        } else if (g_scan_any_skip_handle != 0u) {
            uint32_t th = g_scan_any_skip_handle;
            if (th != g_last_skip_handle) {
                g_last_skip_handle = th;
                animscene_trigger_skip(th);
                g_ctrl.scenes_skipped++;
                hud_feed("Modest Mode: Skipping scene...", TOAST_SCENE_SKIPPING);
                g_ctrl.toggle_seq++;
            } else {
                blackout_start(th);
                hud_feed("Modest Mode: Scene hidden (R3 + Left to reveal)", TOAST_SCENE_HIDDEN);
                g_ctrl.toggle_seq++;
            }
        } else if (g_scan_anim_ped_n > 0u &&
                   (int32_t)(now_tick - g_anim_suppress_until) >= 0) {
            g_ctrl.anims_cleared += clear_flagged_ambient_anims();
            g_anim_suppress_until = now_tick + 750u;
            g_anim_alert_cooldown = now_tick + 750u;
            hud_feed("Modest Mode: Cleared mature animations", TOAST_ANIMS_CLEARED);
            g_ctrl.toggle_seq++;
        } else {
            blackout_start(0u);
            hud_feed(g_ctrl.audio_mute_mode >= AUDIO_MUTE_FULL
                         ? "Modest Mode: Hidden & muted (R3 + Left to reveal)"
                         : "Modest Mode: Hidden - dialogue only (R3 + Left to reveal)",
                     TOAST_MANUAL_HIDDEN);
            g_ctrl.toggle_seq++;
        }
    }
}

__attribute__((used))
void modest_tick(void) {
    if (__atomic_exchange_n(&g_in_hook, 1, __ATOMIC_ACQ_REL)) return;

    uint64_t now = read_tsc();
    /* Throttle to ~30 Hz (80M cycles @ ~3.2 GHz ~= 25 ms) */
    if (now - g_last_tsc < 80000000ULL) {
        __atomic_store_n(&g_in_hook, 0, __ATOMIC_RELEASE);
        return;
    }
    g_last_tsc = now;
    uint32_t now_tick = ++g_ctrl.ticks;

    if (g_ctrl.clear_cache) {
        modest_cache_reset(&g_cache);
        g_lucia_next_tick = 0u;
        g_ctrl.clear_cache = 0u;
    }

    /* ---- DualSense Hotkeys ----
       1. L3 + D-pad Down -> Toggle Modest Mode ON / OFF (restoring original outfits on OFF)
       2. R3 + D-pad Left -> On-demand Skip / Hide+Mute / Clear Mature or Romance Animation
       3. R3 + D-pad Down -> Cycle Romance Skip mode: Prompt -> Auto-Skip -> OFF
    */
    PadEdges edges = { false, false, false };
    if (g_ctrl.pad_toggle_en) {
        uint32_t cur_pad[GAME_PAD_COUNT];
        for (uint32_t p = 0; p < GAME_PAD_COUNT; ++p) {
            cur_pad[p] = *(const volatile uint32_t *)(uintptr_t)(GAME_PAD_BASE + p * GAME_PAD_STRIDE + 0x30u);
        }
        modest_pad_poll_edges(cur_pad, g_prev_pad, &edges);

        if (edges.romance_cycle && (int32_t)(now_tick - g_toggle_cooldown) >= 0) {
            g_toggle_cooldown = now_tick + 16u;
            uint32_t cur_rm = g_ctrl.romance_mode;
            uint32_t next_rm = (cur_rm == ROMANCE_MODE_PROMPT)
                                   ? ROMANCE_MODE_AUTO
                                   : ((cur_rm == ROMANCE_MODE_AUTO) ? ROMANCE_MODE_OFF : ROMANCE_MODE_PROMPT);
            g_ctrl.romance_mode = next_rm;
            g_alerted_rom_handle = 0u;
            g_rom_auto_skip_handle = 0u;
            g_rom_clip_was_active = 0u;
            if (next_rm == ROMANCE_MODE_PROMPT) {
                hud_feed("Romance Skip: Prompt (R3 + Left)", TOAST_ROMANCE_MODE_PROMPT);
            } else if (next_rm == ROMANCE_MODE_AUTO) {
                hud_feed("Romance Skip: Auto-Skip", TOAST_ROMANCE_MODE_AUTO);
            } else {
                hud_feed("Romance Skip: OFF", TOAST_ROMANCE_MODE_OFF);
            }
            g_ctrl.toggle_seq++;
        } else if (edges.modest_toggle && (int32_t)(now_tick - g_toggle_cooldown) >= 0) {
            if (g_blackout_active) blackout_stop();
            g_toggle_cooldown = now_tick + 22u;
            if (g_ctrl.mode == MODEST_MODE_AUTO) {
                g_restore_cursor = 0u;
                g_restore_retries = 0u;
                g_ctrl.mode = (g_ctrl.snap_count > 0u) ? MODEST_MODE_RESTORE : MODEST_MODE_OFF;
                hud_feed("Modest Mode: OFF", TOAST_MODEST_OFF);
            } else {
                g_alerted_scene_handle = 0u;
                g_last_skip_handle = 0u;
                g_anim_was_nearby = 0u;
                g_anim_alert_cooldown = 0u;
                modest_cache_reset(&g_cache);
                g_lucia_next_tick = 0u;
                g_ctrl.mode = MODEST_MODE_AUTO;
                hud_feed("Modest Mode: ON", TOAST_MODEST_ON);
            }
            g_ctrl.toggle_seq++;
        }
    }

    /* Run content monitor before transition guard so active blackout can always un-fade */
    bool is_loading = ((nat0(NATIVE_IS_LOADING) & 1u) != 0u);
    bool is_switching = ((nat0(NATIVE_IS_PLAYER_SWITCHING) & 1u) != 0u);
    step_content_monitor(now_tick, edges.content_action, is_loading, is_switching);

    /* Never mutate ped appearances during loads, black screens, character switches, or cutscene skips */
    bool in_transition = is_loading ||
                         ((nat0(NATIVE_IS_SCREEN_FADED) & 1u) != 0u) ||
                         is_switching ||
                         (g_scan_skipping_cutscene != 0u);
    if (in_transition) {
        if (g_job.active) {
            release_job_slot(&g_job);
            g_pending_snap.active = 0u;
            g_job.active = 0u;
            g_ctrl.active_req = 0u;
        }
        g_transition_cooldown = now_tick + 45u;
        goto out;
    }
    if ((int32_t)(now_tick - g_transition_cooldown) < 0) goto out;

    if (g_job.active) {
        step_job(now_tick);
        goto out;
    }

    uint8_t *local = *(uint8_t **)(uintptr_t)GAME_LOCAL_PED_POINTER;
    uint8_t *pool = *(uint8_t **)(uintptr_t)GAME_PED_POOL;
    if (!local || !pool) goto out;

    uint32_t mode = g_ctrl.mode;
    if (mode == MODEST_MODE_OFF) goto out;

    /* Mode 6: Instant restore of snapshotted outfits (Lucia first), then auto-pause to OFF */
    if (mode == MODEST_MODE_RESTORE) {
        for (uint32_t i = 0; i < MODEST_SNAP_MAX; ++i) {
            if (g_snaps[i].active && g_snaps[i].is_lucia) {
                if (start_restore_snap(i)) { g_restore_retries = 0u; goto out; }
            }
        }
        for (uint32_t step = 0; step < MODEST_SNAP_MAX; ++step) {
            uint32_t i = (g_restore_cursor + step) % MODEST_SNAP_MAX;
            if (!g_snaps[i].active) continue;
            g_restore_cursor = (i + 1u) % MODEST_SNAP_MAX;
            if (start_restore_snap(i)) { g_restore_retries = 0u; goto out; }
        }
        g_ctrl.snap_count = modest_snap_recount(g_snaps, MODEST_SNAP_MAX);
        if (g_ctrl.snap_count == 0u || ++g_restore_retries >= 60u) {
            g_restore_retries = 0u;
            g_ctrl.mode = MODEST_MODE_OFF;
        }
        goto out;
    }

    if (mode == MODEST_MODE_SCAN || mode == MODEST_MODE_DRESS_ONE) {
        uint32_t idx = 0u, sv = 0u;
        uintptr_t want = (uintptr_t)g_ctrl.target_ped;
        uintptr_t ped = want ? find_valid_pool_ped(pool, want, &idx, &sv)
                             : find_closest_npc(local, pool, &idx, &sv);
        if (ped) {
            bool started = inspect_or_dress_ped(ped, idx, sv, true, 0u, mode == MODEST_MODE_DRESS_ONE, true, now_tick);
            if (!started) g_ctrl.mode = MODEST_MODE_OFF;
        } else {
            g_ctrl.last_err = MODEST_ERR_NO_TARGET_PED;
            g_ctrl.mode = MODEST_MODE_OFF;
        }
        goto out;
    }

    if (mode == MODEST_MODE_CUSTOM) {
        uint32_t idx = 0u, sv = 0u;
        uintptr_t want = (uintptr_t)g_ctrl.target_ped;
        uintptr_t ped = want ? find_valid_pool_ped(pool, want, &idx, &sv)
                             : find_valid_pool_ped(pool, (uintptr_t)local, &idx, &sv);
        if (ped) {
            bool started = apply_custom_outfit_ped(ped, idx, sv, true);
            if (!started) g_ctrl.mode = (g_ctrl.custom_flags & 8u) ? MODEST_MODE_AUTO : MODEST_MODE_OFF;
        } else {
            g_ctrl.last_err = MODEST_ERR_NO_TARGET_PED;
            g_ctrl.mode = (g_ctrl.custom_flags & 8u) ? MODEST_MODE_AUTO : MODEST_MODE_OFF;
        }
        goto out;
    }

    /* Mode 3: Automatic Modest Dresser (ambient female NPCs + optional Lucia) */
    if (mode == MODEST_MODE_AUTO) {
        uint32_t cap = *(uint32_t *)(pool + 0x0c);
        if (cap == 0u || cap > 4096u) goto out;
        uint8_t *base = *(uint8_t **)pool;
        uint32_t stride = *(uint32_t *)(pool + 0x08);
        uint32_t *slots = *(uint32_t **)(pool + 0x20);
        uint8_t *states = *(uint8_t **)(uintptr_t)GAME_ENTITY_STATES;
        if (!base || !slots) goto out;

        if (g_ctrl.lucia_mode != LUCIA_MODE_OFF && (int32_t)(now_tick - g_lucia_next_tick) >= 0) {
            uint8_t *lmodel = *(uint8_t **)(local + 0x20);
            if (lmodel && *(uint64_t *)(lmodel + 0x60) == HASH_LUCIA) {
                uint32_t lidx = 0u, lsv = 0u;
                if (find_valid_pool_ped(pool, (uintptr_t)local, &lidx, &lsv)) {
                    g_lucia_next_tick = now_tick + 45u;
                    uint64_t lkey = ((uint64_t)lsv << 16) | (uint64_t)lidx;
                    if (inspect_or_dress_ped((uintptr_t)local, lidx, lsv, true, lkey, true, false, now_tick)) {
                        goto out;
                    }
                }
            } else {
                g_lucia_next_tick = now_tick + 60u;
            }
        }

        float lp[3];
        ped_world_pos(local, lp);
        float max_d2 = (float)g_ctrl.radius_sq;

        /* Nearest-first sweep: always dress closest visible NPCs before distant background crowd */
        ModestScanCand best[3];
        uint32_t best_n = 0u;
        for (uint32_t i = 0u; i < cap; ++i) {
            uint32_t sv = slots[i];
            if ((~sv & 0x1ffffu) != 0u) continue;

            uint8_t *ped = base + (uintptr_t)stride * i;
            if (ped == local) continue;
            uint8_t *model = *(uint8_t **)(ped + 0x20);
            if (!model || *(uint32_t *)(model + 0x264) != GAME_HUMAN_MODEL_TYPE) continue;
            uint64_t mh = *(uint64_t *)(model + 0x60);
            if (mh == HASH_JASON) continue;
            if (mh == HASH_LUCIA && g_ctrl.lucia_mode == LUCIA_MODE_OFF) continue;
            if (mh != HASH_LUCIA && is_mission_or_script_ped(ped)) continue;

            uint32_t m204 = *(uint32_t *)(model + 0x204);
            uint32_t m208 = *(uint32_t *)(model + 0x208);
            if (m204 == MODEL_MALE_204 || m208 == MODEL_MALE_208) continue;

            if (states) {
                uint8_t st = states[*(uint32_t *)(ped + 0x9c) & 0x1ffffu];
                if ((uint8_t)(st - 5u) < 2u) continue;
            }

            float pp[3];
            ped_world_pos(ped, pp);
            float dx = pp[0] - lp[0], dy = pp[1] - lp[1], dz = pp[2] - lp[2];
            float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > max_d2) continue;
            if (best_n >= 3u && d2 >= best[2].dist_sq) continue;

            uint64_t key = ((uint64_t)sv << 16) | (uint64_t)i;
            if (modest_cache_is_fresh(&g_cache, key, now_tick)) continue;

            ModestScanCand cand = {
                .pool_idx = i,
                .pool_sv = sv,
                .cache_key = key,
                .ped = (uintptr_t)ped,
                .dist_sq = d2,
            };
            modest_nearest_insert(best, &best_n, 3u, &cand);
        }

        for (uint32_t k = 0u; k < best_n; ++k) {
            if (inspect_or_dress_ped(best[k].ped, best[k].pool_idx, best[k].pool_sv,
                                     true, best[k].cache_key, true, false, now_tick)) {
                break;
            }
        }
    }

out:
    __atomic_store_n(&g_in_hook, 0, __ATOMIC_RELEASE);
}
