/*
 * GTA VI (PS5) game build offsets, engine symbols, and wardrobe constants.
 * Target: PPSA38500 v01.002.001 (eboot.bin base 0x00400000).
 *
 * Isolating all version-specific addresses here allows porting to future
 * title updates by updating a single header.
 */
#pragma once

#include <stdint.h>

#define GTAVI_TITLE_ID             "PPSA38500"
#define GTAVI_GAME_VERSION         "01.002.001"

/* ---- Hook injection site: PLAYER_ID native (zero conflict with loader hooks) ---- */
#define GTAVI_PROLOGUE_ADDR        UINT64_C(0x0707c550)
#define GTAVI_HOOK_CALL_ADDR       UINT64_C(0x0707c56a)
#define GTAVI_ORIG_CALL_TARGET     UINT64_C(0x00401050)

/* ---- Core wardrobe, entity, and appearance engine functions ---- */
#define GAME_WARDROBE_ITEM_LOOKUP  UINT64_C(0x0082deb0) /* uintptr_t(uintptr_t reg, uint32_t item_hash) */
#define GAME_HANDLE_FROM_ENTITY    UINT64_C(0x00c962f0) /* void(uintptr_t ent, EntityHandle *out, int mode) */
#define GAME_APPEARANCE_START      UINT64_C(0x01d07e80) /* void *(void *slot, int pri, void *z16, WdStreamArgs) */
#define GAME_REQUEST_VALID         UINT64_C(0x060383b0) /* int(void *slot) */
#define GAME_WARDROBE_LOCK         UINT64_C(0x0b4f8b50) /* mutex protecting GAME_APPEARANCE_SLOTS */

/* ---- Cutscene/AnimScene monitor, screen fade, audio mute, and task lookup ---- */
#define GAME_FADE_MGR_PTR          UINT64_C(0x0b278dc8) /* *(void **) -> CFadeMgr* */
#define GAME_FADE_START_OUT        UINT64_C(0x00e51fc0) /* uint32_t(void *mgr, uint32_t ms, uint32_t argb) */
#define GAME_FADE_STOP             UINT64_C(0x00b9e960) /* void(void *mgr, uint32_t handle, uint32_t ms, uint32_t argb) */
#define GAME_AUDIO_MIXER_PTR       UINT64_C(0x0ebbb860) /* *(uint8_t **) -> audMixerDevicePs5* */
#define AUDIO_MIXER_MUTE_FRAMES    0x3d150u             /* int32_t auto-decaying PCM silence counter */
#define GAME_AUDIO_CAT_MGR_COUNT   UINT64_C(0x0eb99770) /* uint32_t: audCategoryManager entry count (168) */
#define GAME_AUDIO_CAT_MGR_TABLE   UINT64_C(0x0eb99778) /* *(AudCatMapEntry **) -> sorted {cat*, hash, pad} */
#define AUDIO_CAT_DYN_VOL_OFF      0x70u                /* float: runtime category volume offset in dB */
#define AUDIO_CAT_HASH_OFF         0xe0u                /* uint32_t: category JOAAT-32 name hash */
#define AUDIO_CAT_PARENT_IDX_OFF   0x108u               /* int16_t: parent category index (-1 for BASE) */
#define AUDIO_CAT_SELF_IDX_OFF     0x10au               /* int16_t: self category index */

/* Verified audCategory JOAAT-32 hashes for selective dialogue-only muting */
#define AUDCAT_BASE                UINT32_C(0x44e21c90)
#define AUDCAT_SFX_SLIDER          UINT32_C(0xbad598c7)
#define AUDCAT_MUSIC_SLIDER        UINT32_C(0xa4d158b0)
#define AUDCAT_GAME_WORLD          UINT32_C(0x2729f75d)
#define AUDCAT_SPEECH              UINT32_C(0x09bbf7c4)
#define AUDCAT_SPEECH_AMBIENT      UINT32_C(0x18708016)
#define AUDCAT_SPEECH_SCRIPTED     UINT32_C(0xb77a4e4d)
#define AUDCAT_SPEECH_PAIN         UINT32_C(0x78764157)
#define AUDCAT_SPEECH_BREATHING    UINT32_C(0x9f25258e)
#define AUDCAT_SPEECH_VOCAL        UINT32_C(0x9018e4d0)
#define AUDCAT_CUTSCENES           UINT32_C(0x7f01b626)
#define AUDCAT_FRONTEND_MENU       UINT32_C(0xbf516eee)
#define GAME_ANIMSCENE_MGR_PTR     UINT64_C(0x0c7c0290) /* *(uint8_t **) -> CAnimSceneManager* */
#define GAME_ANIMSCENE_MGR_LOCK    UINT64_C(0x0b1b0918) /* sysReaderWriterLock protecting CAnimSceneManager */
#define GAME_ANIMSCENE_LOCKS       UINT64_C(0x0b279100) /* striped sysReaderWriterLock[64], stride 0x28 */
#define GAME_RWLOCK_READ_LOCK      UINT64_C(0x01a65410) /* void(uintptr_t lock) */
#define GAME_RWLOCK_READ_UNLOCK    UINT64_C(0x01a64bd0) /* void(uintptr_t lock) */
#define GAME_ANIMSCENE_LOOKUP      UINT64_C(0x01a675a0) /* uint8_t *(uint32_t handle, int flag) */
#define VTABLE_ANIMSCENE           UINT64_C(0x0a318410)
#define VTABLE_ANIMSCENE_META      UINT64_C(0x0a319800)
#define NATIVE_ANIMSCENE_SKIP      UINT64_C(0x06f07eb0) /* TRIGGER_ANIM_SCENE_SKIP(handle) */
#define GAME_ANIMSCENE_SET_RATE    UINT64_C(0x03ae4d30) /* void(const AnimSceneHandleBox *box, float rate) */
#define ANIMSCENE_CUR_TIME_OFF     0x460u               /* float: CAnimScene current playback time (seconds) */
#define GAME_SCRIPT_LOCK_OBJ       UINT64_C(0x0eab6f10) /* RAGE script entity/task mutex */
#define GAME_SCRIPT_LOCK           UINT64_C(0x00401050) /* void(uintptr_t lock) */
#define GAME_SCRIPT_UNLOCK         UINT64_C(0x00401000) /* void(uintptr_t lock) */
#define GAME_GET_SCRIPTED_ANIM     UINT64_C(0x06fa5410) /* uint8_t *(u64 lo, u64 hi, int flag, int primary) */
#define NATIVE_CLEAR_PED_TASKS     UINT64_C(0x0712e960) /* CLEAR_PED_TASKS_IMMEDIATELY(EntityHandle) */

/* ---- Native GTA VI in-game HUD feed ticker ---- */
#define GAME_HUD_FEED_MGR_PTR      UINT64_C(0x0b3b1b18)
#define GAME_HUD_READY_BYTE        UINT64_C(0x0b3a9500)
#define GAME_HUD_FEED_TICKER       UINT64_C(0x05712b80) /* void(void *mgr, const char *text) */

/* ---- Engine pools and DualSense input buffer ---- */
#define GAME_IS_LOADING_FLAG       UINT64_C(0x0b3ad5f0) /* uint32_t: 0 when world is loaded, non-zero during load */
#define GAME_APPEARANCE_SLOTS      UINT64_C(0x0b506570)
#define GAME_ENTITY_STATES         UINT64_C(0x0b4f6398)
#define GAME_LOCAL_PED_POINTER     UINT64_C(0x0e0dbcb0)
#define GAME_PED_POOL              UINT64_C(0x0e0ece80)
#define GAME_PAD_BASE              UINT64_C(0x0e463630) /* 4 pads, stride 0x5c0, buttons u32 at +0x30 */
#define GAME_PAD_STRIDE            UINT64_C(0x5c0)
#define GAME_PAD_COUNT             4u

/* Verified DualSense bitmask in [GAME_PAD_BASE + p * GAME_PAD_STRIDE + 0x30] */
#define PAD_L3                     UINT32_C(0x0200)
#define PAD_R3                     UINT32_C(0x0400)
#define PAD_DPAD_UP                UINT32_C(0x1000)
#define PAD_DPAD_RIGHT             UINT32_C(0x2000)
#define PAD_DPAD_DOWN              UINT32_C(0x4000)
#define PAD_DPAD_LEFT              UINT32_C(0x8000)

/* ---- Direct RAGE native handlers ---- */
#define NATIVE_IS_LOADING          UINT64_C(0x06f0ff40)
#define NATIVE_IS_SCREEN_FADED     UINT64_C(0x06f19d60)
#define NATIVE_IS_PLAYER_SWITCHING UINT64_C(0x070d5770)
#define NATIVE_SET_PED_APPEARANCE  UINT64_C(0x06facbf0) /* 0x33E80177B03DA5B6 */
#define NATIVE_RELEASE_APPEARANCE  UINT64_C(0x06fad040) /* 0x73D9CF64D8561193 */
#define NATIVE_IS_APPEARANCE_READY UINT64_C(0x06fadd30) /* 0xFCB8DFE9665755DB */
#define NATIVE_FREE_APPEARANCE     UINT64_C(0x06faeea0) /* 0x8D7FC24751107432 */
#define NATIVE_ALLOC_APPEARANCE    UINT64_C(0x06faefa0) /* 0xF3C87E2F9F2FF6B1 */
#define NATIVE_ADD_WARDROBE_ITEM   UINT64_C(0x06faf1d0) /* 0x702229C7017811F7 */
#define NATIVE_REM_WARDROBE_ITEM   UINT64_C(0x06fb1940) /* 0x015459341C6A1F83 */
#define NATIVE_GET_PED_APPEARANCE  UINT64_C(0x06fb2990) /* 0xB50C7619AE6B8700 */

/* ---- Wardrobe registry & ped model identifiers ---- */
#define GAME_WARDROBE_REGISTRY     UINT64_C(0x0e95fb08)
#define GAME_HUMAN_MODEL_TYPE      UINT32_C(0xf6a70676)
#define GAME_BASE_VARIANT          UINT32_C(0x44e21c90)
#define GAME_BASE_VARIANT_HI       UINT64_C(0x44e21c9000000000)

#define HASH_LUCIA                 UINT64_C(0x6b13b6b43f959856)
#define HASH_JASON                 UINT64_C(0xfbf1dae41545b75d)

/* Verified CModelInfo gender hashes (+0x204 / +0x208) and base gender category */
#define MODEL_FEMALE_204           UINT32_C(0xc2025e07)
#define MODEL_FEMALE_208           UINT32_C(0x5dd85727)
#define MODEL_MALE_204             UINT32_C(0x58eeb7e9)
#define MODEL_MALE_208             UINT32_C(0xd62bb082)
#define CAT_GENDER_BASE            UINT32_C(0xf87ba513)
#define ITEM_GENDER_FEMALE         UINT32_C(0xadb206b7)
#define ITEM_GENDER_MALE           UINT32_C(0xbf43d9dd)

/* Identity preservation categories */
#define CAT_HEADS                  UINT32_C(0x378ad10c)
#define CAT_EYES                   UINT32_C(0xea24b45e)
#define CAT_HAIR_STYLES            UINT32_C(0x864b03ae)
#define CAT_WIGS                   UINT32_C(0x50fa3613)

/* Wardrobe category hashes — revealing / underlayer */
#define CAT_BRAS                   UINT32_C(0xa997270c)
#define CAT_SWIMSUITS              UINT32_C(0x1fa32872)
#define CAT_UNDERWEAR              UINT32_C(0x768bc00a)
#define CAT_BODICES                UINT32_C(0x96b79275)
#define CAT_LINGERIE               UINT32_C(0xb26e035d)
#define CAT_BODYSUIT               UINT32_C(0x908852af)
#define CAT_TANK_TOPS              UINT32_C(0x3f50f104)
#define CAT_SHORTS                 UINT32_C(0x917311a8)
#define CAT_SKIRTS                 UINT32_C(0xa0e3ab7f)

/* Wardrobe category hashes — modest / full coverage */
#define CAT_TSHIRTS                UINT32_C(0xb7174333)
#define CAT_TSHIRT_SINGULAR        UINT32_C(0xc2f6269a)
#define CAT_SHIRTS                 UINT32_C(0x1b3e549c)
#define CAT_BASE_TOPS              UINT32_C(0x34596ce1)
#define CAT_HOODIES                UINT32_C(0x70d4be6a)
#define CAT_SWEATSHIRTS            UINT32_C(0x690ffee0)
#define CAT_JACKETS                UINT32_C(0xb82d0dba)
#define CAT_COATS                  UINT32_C(0xe06d30ce)
#define CAT_VESTS                  UINT32_C(0x485ee834)
#define CAT_GILETS                 UINT32_C(0xac641c9a)
#define CAT_APRONS                 UINT32_C(0x76f0e272)
#define CAT_WRAPS                  UINT32_C(0xbf718b3a)
#define CAT_PANTS                  UINT32_C(0x1d4c528a)
#define CAT_BASE_BOTTOMS           UINT32_C(0x4e347dc1)
#define CAT_DRESSES                UINT32_C(0xe067789f)
#define CAT_FULL_BODY              UINT32_C(0xac82ad6b)
#define CAT_COSTUME                UINT32_C(0x596dbab8)
#define CAT_HATS                   UINT32_C(0x9925c067)
#define CAT_BANDANAS               UINT32_C(0xb8f8d0ae)
#define CAT_HAIR_ACCESSORIES       UINT32_C(0x5438003c)
#define CAT_MASKS                  UINT32_C(0x7505ef42)

/* Wardrobe item metadata tags (from def+0x30 WdTagGroup array) */
#define TAG_CROP                   UINT32_C(0xaf362052)
#define TAG_CROPPED                UINT32_C(0x118c7be0)
#define TAG_BIKINI                 UINT32_C(0x4629d693)
#define TAG_SWIM                   UINT32_C(0x04ad48d2)
#define TAG_SWIMMING               UINT32_C(0x5da2a411)
#define TAG_THONG                  UINT32_C(0x4ec7b713)
#define TAG_GSTRING                UINT32_C(0xff3d8bd3)
#define TAG_BRIEFS                 UINT32_C(0x47e502d0)
#define TAG_CORSET                 UINT32_C(0x17c19591)
#define TAG_HALTER                 UINT32_C(0x4cc943d6)
#define TAG_TUBE                   UINT32_C(0xa96e1f1c)
#define TAG_LINGERIE               UINT32_C(0xb26e035d)
#define TAG_MINI                   UINT32_C(0x1289c7c8)
#define TAG_ROMPER                 UINT32_C(0x81d8f780)
#define TAG_PLAY_SUIT              UINT32_C(0xd85d8cf9)
#define TAG_BODYSUIT               UINT32_C(0x908852af)
#define TAG_BONDAGE                UINT32_C(0xf7f55cb5)
#define TAG_TEDDY                  UINT32_C(0x418c1c12)
#define TAG_STRIP                  UINT32_C(0xf218788a)
#define TAG_PLUNGE                 UINT32_C(0x3beba9a8)
#define TAG_STRAPLESS              UINT32_C(0x3f376734)
#define TAG_OFF_SHOULDER           UINT32_C(0x6e9c2ed8)
#define TAG_TIGHTS                 UINT32_C(0x4217f5c3)
#define TAG_PAJAMA                 UINT32_C(0x3ed1251b)
#define TAG_ROBE                   UINT32_C(0x61b16101)
#define TAG_SHOWER                 UINT32_C(0xe72679d5)

/* Variant hashes */
#define VAR_HOOD_UP                UINT32_C(0xa03cdd16)

/* Lucia modest headwrap item hashes (used to check lucia_mode == 2 coverage) */
#define ITEM_LUCIA_HEADWRAP_1      UINT32_C(0x37c2c754)
#define ITEM_LUCIA_HEADWRAP_2      UINT32_C(0x5f5ca9d3)
