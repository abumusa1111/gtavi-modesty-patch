/*
 * Shared ABI between the injected GTA VI hook (src/hook/) and the PS5
 * background daemon (src/daemon/) + host CLI controller (tools/modest_ctl.py).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define MODEST_VERSION_STR         "1.0.2"
#define MODEST_MAGIC               UINT32_C(0x4D4F4456) /* "MODV" */
#define MODEST_ABI_VERSION         UINT32_C(1)

/* Operating modes for ModestCtrl.mode */
typedef enum {
    MODEST_MODE_OFF       = 0u, /* Standby / paused */
    MODEST_MODE_SCAN      = 1u, /* Single-shot inspect nearest or target ped */
    MODEST_MODE_DRESS_ONE = 2u, /* Single-shot dress nearest or target ped */
    MODEST_MODE_AUTO      = 3u, /* Automatic modest dressing + content monitor */
    MODEST_MODE_CUSTOM    = 5u, /* Single-shot apply custom_add[] list */
    MODEST_MODE_RESTORE   = 6u, /* Revert snapshotted outfits, then enter OFF */
} ModestMode;

/* Romance animation handling modes for ModestCtrl.romance_mode */
typedef enum {
    ROMANCE_MODE_OFF    = 0u, /* Disabled */
    ROMANCE_MODE_PROMPT = 1u, /* Alert on-screen; skip only when player presses R3 + Left */
    ROMANCE_MODE_AUTO   = 2u, /* Automatically skip detected romance animations */
} ModestRomanceMode;

/* Audio mute modes during screen hide / blackout (ModestCtrl.audio_mute_mode) */
typedef enum {
    AUDIO_MUTE_DIALOGUE      = 0u, /* Default: mute music, radio, SFX, vocalizations; keep dialogue */
    AUDIO_MUTE_SCRIPTED_ONLY = 1u, /* Also mute ambient NPC speech; keep scripted story dialogue only */
    AUDIO_MUTE_FULL          = 2u, /* Silence all PCM audio completely */
} ModestAudioMuteMode;

/* Strictness bitmask for ModestCtrl.strict */
#define MODEST_STRICT_CROPS_TANKS  UINT32_C(1u << 0) /* Tank tops, cropped tops, mini dresses/skirts */
#define MODEST_STRICT_SHORTS_SKIRT UINT32_C(1u << 1) /* All shorts and skirts */

/* Lucia modest dressing modes for ModestCtrl.lucia_mode */
#define LUCIA_MODE_OFF             0u /* Do not alter Lucia's outfit */
#define LUCIA_MODE_MODEST_GUARD    1u /* Dress Lucia when wearing revealing/underlayer items */
#define LUCIA_MODE_ALWAYS_PRESET   2u /* Keep Lucia in her full-coverage preset */

/* Toast notification IDs reported via ModestCtrl.last_toast_id */
typedef enum {
    TOAST_NONE                  = 0u,
    TOAST_MODEST_ON             = 1u,
    TOAST_MODEST_OFF            = 2u,
    TOAST_SCENE_SKIP_PROMPT     = 20u,
    TOAST_SCENE_HIDE_PROMPT     = 21u,
    TOAST_ANIM_NEARBY_PROMPT    = 22u,
    TOAST_SCENE_SKIPPING        = 23u,
    TOAST_SCENE_HIDDEN          = 24u,
    TOAST_VIEW_RESTORED         = 25u,
    TOAST_SCENE_ENDED_RESTORED  = 26u,
    TOAST_ANIMS_CLEARED         = 27u,
    TOAST_MANUAL_HIDDEN         = 28u,
    TOAST_ROMANCE_PROMPT        = 30u,
    TOAST_ROMANCE_SKIPPED       = 31u,
    TOAST_ROMANCE_MODE_PROMPT   = 32u,
    TOAST_ROMANCE_MODE_AUTO     = 33u,
    TOAST_ROMANCE_MODE_OFF      = 34u,
} ModestToastId;

/* Diagnostic error codes reported via ModestCtrl.last_err */
#define MODEST_ERR_NONE            UINT32_C(0x0000)
#define MODEST_ERR_STREAM_TIMEOUT  UINT32_C(0xE001)
#define MODEST_ERR_SET_APP_FAILED  UINT32_C(0xE002)
#define MODEST_ERR_NO_MODEL        UINT32_C(0xE010)
#define MODEST_ERR_NO_HANDLE       UINT32_C(0xE011)
#define MODEST_ERR_ALLOC_FAILED    UINT32_C(0xE012)
#define MODEST_ERR_GET_APP_FAILED  UINT32_C(0xE013)
#define MODEST_ERR_ADD_ITEM_FAILED UINT32_C(0xE014)
#define MODEST_ERR_INVALID_SLOT    UINT32_C(0xE015)
#define MODEST_ERR_STREAM_START    UINT32_C(0xE016)
#define MODEST_ERR_PED_DESPAWNED   UINT32_C(0xE018)
#define MODEST_ERR_HEAD_GUARD      UINT32_C(0xE019)
#define MODEST_ERR_NO_TARGET_PED   UINT32_C(0xE020)

/* Active scene flags bitmask in ModestCtrl.active_scene_flags */
#define SCENE_FLAG_MATURE_ACTIVE   UINT32_C(1u << 0)
#define SCENE_FLAG_MATURE_SKIP     UINT32_C(1u << 1)
#define SCENE_FLAG_ANIM_NEARBY     UINT32_C(1u << 2)
#define SCENE_FLAG_BLACKOUT_ACTIVE UINT32_C(1u << 3)
#define SCENE_FLAG_ANY_SKIPPABLE   UINT32_C(1u << 4)
#define SCENE_FLAG_ROMANCE_ACTIVE  UINT32_C(1u << 5)

typedef struct {
    uint32_t item_hash;
    uint32_t variant_hash;
    uint32_t cat_hash;
    uint32_t flags;
} DiagItem;

typedef struct {
    uint32_t item_hash;
    uint32_t var_hash;
} CustomItem;

typedef struct {
    uint32_t magic;                      /* 0x000: MODEST_MAGIC ("MODV") */
    volatile uint32_t mode;              /* 0x004: ModestMode */
    volatile uint32_t strict;            /* 0x008: MODEST_STRICT_* bitmask */
    volatile uint32_t radius_sq;         /* 0x00c: squared scan radius in meters (default 90^2 = 8100) */

    volatile uint64_t target_ped;        /* 0x010: optional CPed* for single-shot modes */

    /* Replacement modest item pools (primary shared female rig 0x23889f9d) */
    uint32_t rep_top[4];                 /* 0x018 */
    uint32_t rep_bot[4];                 /* 0x028 */

    /* Live telemetry */
    volatile uint32_t ticks;             /* 0x038 */
    volatile uint32_t scanned;           /* 0x03c */
    volatile uint32_t skimpy_found;      /* 0x040 */
    volatile uint32_t dressed_ok;        /* 0x044 */
    volatile uint32_t dressed_fail;      /* 0x048 */
    volatile uint32_t active_req;        /* 0x04c */
    volatile uint32_t last_err;          /* 0x050 */
    volatile uint32_t last_flags;        /* 0x054 */

    volatile uint64_t diag_ped;          /* 0x058 */
    volatile uint64_t diag_model;        /* 0x060 */
    volatile uint64_t diag_ent_lo;       /* 0x068 */
    volatile uint64_t diag_ent_hi;       /* 0x070 */
    volatile uint32_t diag_count;        /* 0x078 */
    volatile uint32_t clear_cache;       /* 0x07c */

    DiagItem diag_items[48];             /* 0x080..0x37f */

    volatile uint32_t custom_n;          /* 0x380 */
    volatile uint32_t custom_flags;      /* 0x384: bit0=clear_tops, bit1=clear_head, bit2=clear_bots, bit3=resume */
    volatile uint32_t custom_res_mask;   /* 0x388 */
    volatile uint32_t lucia_mode;        /* 0x38c: LUCIA_MODE_* */
    CustomItem custom_add[8];            /* 0x390..0x3cf */
    volatile uint32_t lucia_preset;      /* 0x3d0: 0=alternate 1B/2B, 1=always 1B, 2=always 2B */
    volatile uint32_t lucia_dressed;     /* 0x3d4: telemetry counter for Lucia auto-dresses */
    volatile uint32_t toggle_seq;        /* 0x3d8: increments on every HUD/toast event */
    volatile uint32_t pad_toggle_en;     /* 0x3dc: 1=enable DualSense hotkeys */
    volatile uint32_t restored_ok;       /* 0x3e0: restored outfits counter */
    volatile uint32_t snap_count;        /* 0x3e4: active outfit snapshots held */
    volatile uint32_t abi_version;       /* 0x3e8: MODEST_ABI_VERSION */
    volatile uint32_t audio_mute_mode;   /* 0x3ec: ModestAudioMuteMode (0=dialogue-only, 1=scripted, 2=full) */
    volatile uint32_t reserved1;         /* 0x3f0 */
    volatile uint32_t last_toast_id;     /* 0x3f4: ModestToastId */
    volatile uint32_t content_filter_en; /* 0x3f8: 1=enable mature scene/anim alerts in Modest Mode */
    volatile uint32_t active_scene_hash; /* 0x3fc: JOAAT hash of active flagged scene (0=none) */
    volatile uint32_t active_scene_handle; /* 0x400: handle of active flagged scene (0=none) */
    volatile uint32_t active_scene_flags;  /* 0x404: SCENE_FLAG_* bitmask */
    volatile uint32_t scenes_alerted;    /* 0x408: count of flagged mature scenes alerted */
    volatile uint32_t scenes_skipped;    /* 0x40c: count of scenes skipped via R3 + Left */
    volatile uint32_t blackouts_used;    /* 0x410: count of blackout+mute activations */
    volatile uint32_t anims_cleared;     /* 0x414: count of mature NPC animations cleared */
    volatile uint32_t romance_mode;      /* 0x418: ModestRomanceMode */
    volatile uint32_t romance_alerted;   /* 0x41c: count of Jason & Lucia romance anims alerted */
    volatile uint32_t romance_skipped;   /* 0x420: count of Jason & Lucia romance anims skipped */
    uint32_t reserved2;                  /* 0x424: explicit 8-byte alignment tail */
} ModestCtrl;

_Static_assert(offsetof(ModestCtrl, magic) == 0x000, "ModestCtrl.magic offset mismatch");
_Static_assert(offsetof(ModestCtrl, mode) == 0x004, "ModestCtrl.mode offset mismatch");
_Static_assert(offsetof(ModestCtrl, ticks) == 0x038, "ModestCtrl.ticks offset mismatch");
_Static_assert(offsetof(ModestCtrl, diag_items) == 0x080, "ModestCtrl.diag_items offset mismatch");
_Static_assert(offsetof(ModestCtrl, toggle_seq) == 0x3d8, "ModestCtrl.toggle_seq offset mismatch");
_Static_assert(offsetof(ModestCtrl, pad_toggle_en) == 0x3dc, "ModestCtrl.pad_toggle_en offset mismatch");
_Static_assert(offsetof(ModestCtrl, abi_version) == 0x3e8, "ModestCtrl.abi_version offset mismatch");
_Static_assert(offsetof(ModestCtrl, audio_mute_mode) == 0x3ec, "ModestCtrl.audio_mute_mode offset mismatch");
_Static_assert(offsetof(ModestCtrl, last_toast_id) == 0x3f4, "ModestCtrl.last_toast_id offset mismatch");
_Static_assert(offsetof(ModestCtrl, romance_mode) == 0x418, "ModestCtrl.romance_mode offset mismatch");
_Static_assert(sizeof(ModestCtrl) == 0x428, "ModestCtrl size mismatch");
