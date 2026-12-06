/*
 * Freestanding modesty policy, wardrobe classification, snapshot diff/merge,
 * ring cache, mission-ped guard, and DualSense edge-detection implementation.
 */
#include "modest_policy.h"

static void policy_zero(void *dst, size_t n) {
    volatile uint8_t *p = (volatile uint8_t *)dst;
    for (size_t i = 0; i < n; ++i) {
        p[i] = 0;
    }
}

static void policy_copy(void *dst, const void *src, size_t n) {
    volatile uint8_t *d = (volatile uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; ++i) {
        d[i] = s[i];
    }
}

bool modest_hash_in_sorted(const uint32_t *arr, uint32_t n, uint32_t h) {
    if (!arr || !h || !n) return false;
    uint32_t lo = 0;
    uint32_t hi = n;
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        uint32_t v = arr[mid];
        if (v == h) return true;
        if (v < h) lo = mid + 1u;
        else hi = mid;
    }
    return false;
}

bool modest_is_modest_base_top(uint32_t c) {
    return c == CAT_TSHIRTS || c == CAT_TSHIRT_SINGULAR || c == CAT_SHIRTS ||
           c == CAT_HOODIES || c == CAT_SWEATSHIRTS ||
           c == CAT_DRESSES || c == CAT_FULL_BODY || c == CAT_COSTUME;
}

bool modest_is_modest_top(uint32_t c) {
    return modest_is_modest_base_top(c) ||
           c == CAT_JACKETS || c == CAT_COATS || c == CAT_VESTS ||
           c == CAT_GILETS || c == CAT_APRONS;
}

bool modest_is_modest_bot(uint32_t c) {
    return c == CAT_PANTS || c == CAT_DRESSES ||
           c == CAT_FULL_BODY || c == CAT_COSTUME;
}

bool modest_is_revealing_top(uint32_t c, uint32_t strict) {
    if (c == CAT_BRAS || c == CAT_BODICES || c == CAT_LINGERIE || c == CAT_BASE_TOPS) {
        return true;
    }
    if ((strict & MODEST_STRICT_CROPS_TANKS) && c == CAT_TANK_TOPS) {
        return true;
    }
    return false;
}

bool modest_is_revealing_bot(uint32_t c, uint32_t strict) {
    if (c == CAT_UNDERWEAR || c == CAT_BASE_BOTTOMS) {
        return true;
    }
    if ((strict & MODEST_STRICT_SHORTS_SKIRT) && (c == CAT_SHORTS || c == CAT_SKIRTS)) {
        return true;
    }
    return false;
}

bool modest_is_swimsuit(uint32_t c) {
    return c == CAT_SWIMSUITS || c == CAT_BODYSUIT;
}

uint32_t modest_classify_tag_groups(const WdTagGroup *groups, uint16_t group_count,
                                    uint32_t cat, uint32_t strict) {
    if (!groups || group_count == 0 || group_count > 32u) return 0u;
    uint32_t bits = 0u;
    for (uint16_t k = 0; k < group_count; ++k) {
        uint32_t vc = groups[k].count;
        const uint32_t *vals = groups[k].vals;
        if (!vals || vc == 0 || vc > 16u) continue;
        for (uint32_t j = 0; j < vc; ++j) {
            uint32_t v = vals[j];
            if (v == TAG_BIKINI || v == TAG_SWIM || v == TAG_SWIMMING ||
                v == TAG_ROMPER || v == TAG_PLAY_SUIT || v == TAG_BODYSUIT ||
                v == TAG_BONDAGE || v == TAG_TEDDY || v == TAG_STRIP ||
                v == TAG_PAJAMA || v == TAG_ROBE || v == TAG_SHOWER) {
                bits |= 4u;
            } else if (v == TAG_LINGERIE || v == TAG_CORSET || v == TAG_HALTER ||
                       v == TAG_PLUNGE || v == TAG_STRAPLESS || v == TAG_OFF_SHOULDER) {
                bits |= 1u;
            } else if (v == TAG_TUBE) {
                if (cat == CAT_SKIRTS) bits |= 2u;
                else bits |= 1u;
            } else if (v == TAG_THONG || v == TAG_GSTRING || v == TAG_BRIEFS || v == TAG_TIGHTS) {
                bits |= 2u;
            } else if ((strict & MODEST_STRICT_CROPS_TANKS) && (v == TAG_CROP || v == TAG_CROPPED)) {
                if (cat != CAT_PANTS && cat != CAT_BASE_BOTTOMS) bits |= 1u;
            } else if ((strict & MODEST_STRICT_CROPS_TANKS) && v == TAG_MINI) {
                if (cat == CAT_DRESSES) bits |= 3u;
                else if (cat == CAT_SKIRTS) bits |= 2u;
            }
        }
    }
    return bits;
}

void modest_evaluate_outfit(const OutfitEvalInput *in, OutfitEvalResult *out) {
    policy_zero(out, sizeof(*out));
    if (!in) return;

    bool has_m_top = false;
    bool has_m_base_top = false;
    bool has_m_bot = false;
    bool has_shorts_or_skirt = false;
    bool has_s_top = false;
    bool has_s_bot = false;
    bool has_sw = false;
    bool is_male_item = false;
    bool is_female_item = false;
    bool has_lucia_headwrap = false;

    uint32_t n = in->item_count;
    if (in->items && n >= 1u && n <= 255u) {
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t ih = in->items[i].item_hash;
            uint32_t ch = in->items[i].cat_hash;
            uint32_t tags = in->items[i].tag_bits;

            if (ch == CAT_GENDER_BASE) {
                if (ih == ITEM_GENDER_MALE) is_male_item = true;
                else if (ih == ITEM_GENDER_FEMALE) is_female_item = true;
            }
            if (ch == CAT_HEADS && !out->orig_head) out->orig_head = ih;
            if (ch == CAT_EYES && !out->orig_eyes) out->orig_eyes = ih;
            if ((ch == CAT_HAIR_STYLES || ch == CAT_WIGS) && !out->orig_hair) out->orig_hair = ih;
            if (ih == ITEM_LUCIA_HEADWRAP_1 || ih == ITEM_LUCIA_HEADWRAP_2) {
                has_lucia_headwrap = true;
            }

            bool item_s_top = modest_is_revealing_top(ch, in->strict) || ((tags & 1u) != 0u);
            bool item_s_bot = modest_is_revealing_bot(ch, in->strict) || ((tags & 2u) != 0u);
            bool item_sw = modest_is_swimsuit(ch) || ((tags & 4u) != 0u);

            uint32_t fl = 0u;
            if (item_s_top) { has_s_top = true; fl |= 4u; }
            if (item_s_bot) { has_s_bot = true; fl |= 8u; }
            if (item_sw)    { has_sw = true;    fl |= 16u; }

            if (!item_s_top && !item_sw && modest_is_modest_top(ch)) has_m_top = true;
            if (!item_s_top && !item_sw && modest_is_modest_base_top(ch)) has_m_base_top = true;
            if (!item_s_bot && !item_sw && modest_is_modest_bot(ch)) has_m_bot = true;
            if (!item_s_bot && !item_sw && (ch == CAT_SHORTS || ch == CAT_SKIRTS)) {
                has_shorts_or_skirt = true;
            }

            if ((fl & (4u | 8u | 16u)) && out->rem_n < MODEST_MAX_REM_LIST) {
                out->rem_list[out->rem_n++] = ih;
            }
        }
    }

    bool is_male = is_male_item ||
                   (in->model_m204 == MODEL_MALE_204) ||
                   (in->model_m208 == MODEL_MALE_208);
    bool is_female = !is_male &&
                     (is_female_item ||
                      (in->model_m204 == MODEL_FEMALE_204) ||
                      (in->model_m208 == MODEL_FEMALE_208));

    bool exposed_underwear = has_s_bot && !has_m_bot && !has_shorts_or_skirt;
    bool strict_shorts = ((in->strict & MODEST_STRICT_SHORTS_SKIRT) != 0u) &&
                         has_shorts_or_skirt && !has_m_bot;

    /* Open jackets/cardigans/vests over a revealing underlayer without a closed base top still need a top. */
    bool need_top = has_sw || (has_s_top && !has_m_base_top) || (exposed_underwear && !has_m_top);
    bool need_bot = has_sw || exposed_underwear || strict_shorts;

    if (in->is_lucia && out->orig_head && out->orig_eyes) {
        if (in->lucia_mode == LUCIA_MODE_OFF) {
            need_top = false;
            need_bot = false;
        } else {
            if (!has_m_base_top) need_top = true;
            if (!has_m_bot && !has_shorts_or_skirt) need_bot = true;
            if (in->lucia_mode == LUCIA_MODE_ALWAYS_PRESET && !has_lucia_headwrap) {
                need_top = true;
                need_bot = true;
            }
        }
    }

    out->is_male = is_male;
    out->is_female = is_female;
    out->need_top = need_top;
    out->need_bot = need_bot;
    out->flags = (has_m_top ? 1u : 0u) |
                 (has_m_bot ? 2u : 0u) |
                 (has_s_top ? 4u : 0u) |
                 (has_s_bot ? 8u : 0u) |
                 (has_sw ? 16u : 0u) |
                 (need_top ? 32u : 0u) |
                 (need_bot ? 64u : 0u) |
                 (is_female ? 128u : 0u) |
                 (is_male ? 256u : 0u) |
                 (out->orig_head ? 512u : 0u);
}

bool modest_is_mission_or_script_ped_fields(uintptr_t script_ext_ptr,
                                            uint32_t pop_word,
                                            uint8_t delete_flags) {
    /*
     * Note: ambient venue/pool/club/scenario NPCs also receive a non-null ped+0x38
     * extension while keeping POPTYPE_RANDOM_AMBIENT (pop=10, pop_word&0x3e == 0x14).
     * Gate on POPTYPE_MISSION (pop=5, 0x0a) and pending-delete (ped+0xb0 & 1) so
     * story/mission actors stay protected without skipping ambient venues.
     */
    (void)script_ext_ptr;
    if ((pop_word & 0x3eu) == 0x0au) return true;
    if ((delete_flags & 1u) != 0u) return true;
    return false;
}

bool modest_items_preserve_identity(const uint32_t *item_pairs, uint32_t count,
                                    uint32_t orig_head, uint32_t orig_eyes,
                                    uint32_t orig_hair) {
    if (!item_pairs || count == 0 || count > 255u) return false;
    bool found_head = (orig_head == 0u);
    bool found_eyes = (orig_eyes == 0u);
    bool found_hair = (orig_hair == 0u);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t h = item_pairs[i * 2u];
        if (h == orig_head) found_head = true;
        if (h == orig_eyes) found_eyes = true;
        if (h == orig_hair) found_hair = true;
    }
    return found_head && found_eyes && found_hair;
}

void modest_check_category_coverage(const uint32_t *cats, uint32_t count,
                                    bool *has_upper, bool *has_lower) {
    *has_upper = false;
    *has_lower = false;
    if (!cats || count == 0 || count > 255u) return;

    for (uint32_t i = 0; i < count; ++i) {
        uint32_t c = cats[i];
        if (c == CAT_DRESSES || c == CAT_FULL_BODY || c == CAT_COSTUME ||
            c == CAT_SWIMSUITS || c == CAT_BODYSUIT || c == CAT_LINGERIE) {
            *has_upper = true;
            *has_lower = true;
            return;
        }
        if (c == CAT_TSHIRTS || c == CAT_TSHIRT_SINGULAR || c == CAT_SHIRTS ||
            c == CAT_TANK_TOPS || c == CAT_HOODIES || c == CAT_SWEATSHIRTS ||
            c == CAT_JACKETS || c == CAT_COATS || c == CAT_VESTS ||
            c == CAT_GILETS || c == CAT_APRONS || c == CAT_BODICES ||
            c == CAT_BRAS || c == CAT_BASE_TOPS) {
            *has_upper = true;
        }
        if (c == CAT_PANTS || c == CAT_SHORTS || c == CAT_SKIRTS ||
            c == CAT_UNDERWEAR || c == CAT_BASE_BOTTOMS) {
            *has_lower = true;
        }
    }
}

void modest_cache_reset(ModestCache *cache) {
    if (!cache) return;
    policy_zero(cache, sizeof(*cache));
}

bool modest_cache_is_fresh(const ModestCache *cache, uint64_t key, uint32_t now_tick) {
    if (!cache || !key) return false;
    for (uint32_t i = 0; i < MODEST_CACHE_SIZE; ++i) {
        if (cache->entries[i].key == key) {
            return (int32_t)(cache->entries[i].expire_tick - now_tick) > 0;
        }
    }
    return false;
}

void modest_cache_set(ModestCache *cache, uint64_t key, uint32_t now_tick, uint32_t ttl_ticks) {
    if (!cache || !key) return;
    uint32_t exp = now_tick + ttl_ticks;
    for (uint32_t i = 0; i < MODEST_CACHE_SIZE; ++i) {
        if (cache->entries[i].key == key) {
            cache->entries[i].expire_tick = exp;
            return;
        }
    }
    cache->entries[cache->pos].key = key;
    cache->entries[cache->pos].expire_tick = exp;
    cache->pos = (cache->pos + 1u) & (MODEST_CACHE_SIZE - 1u);
}

bool modest_snap_build_diff(const CustomItem *pre, uint32_t pre_n,
                            const CustomItem *post, uint32_t post_n,
                            uint32_t pool_idx, uint32_t pool_sv, bool is_lucia,
                            OutfitSnap *out_snap) {
    if (!pre || !post || !out_snap || pre_n == 0 || post_n == 0) return false;

    policy_zero(out_snap, sizeof(*out_snap));
    out_snap->active = 1u;
    out_snap->pool_idx = pool_idx;
    out_snap->pool_sv = pool_sv;
    out_snap->is_lucia = is_lucia ? 1u : 0u;

    for (uint32_t i = 0; i < pre_n && out_snap->rem_n < MODEST_SNAP_MAX_REM; ++i) {
        bool kept = false;
        for (uint32_t j = 0; j < post_n; ++j) {
            if (post[j].item_hash == pre[i].item_hash && post[j].var_hash == pre[i].var_hash) {
                kept = true;
                break;
            }
        }
        if (!kept) {
            out_snap->rem[out_snap->rem_n++] = pre[i];
        }
    }

    for (uint32_t j = 0; j < post_n && out_snap->add_n < MODEST_SNAP_MAX_ADD; ++j) {
        bool existed = false;
        for (uint32_t i = 0; i < pre_n; ++i) {
            if (pre[i].item_hash == post[j].item_hash) {
                existed = true;
                break;
            }
        }
        if (!existed) {
            out_snap->add[out_snap->add_n++] = post[j];
        }
    }

    if (out_snap->rem_n == 0 && out_snap->add_n == 0) {
        out_snap->active = 0u;
        return false;
    }
    return true;
}

uint32_t modest_snap_recount(const OutfitSnap *snaps, uint32_t snap_max) {
    if (!snaps) return 0u;
    uint32_t count = 0u;
    for (uint32_t i = 0; i < snap_max; ++i) {
        if (snaps[i].active) count++;
    }
    return count;
}

void modest_snap_commit(OutfitSnap *snaps, uint32_t snap_max, uint32_t *evict_rr,
                        OutfitSnap *pending, ModestPoolAliveFn alive_fn, void *alive_ctx) {
    if (!snaps || !snap_max || !pending || !pending->active) return;
    if (pending->rem_n == 0 && pending->add_n == 0) {
        pending->active = 0u;
        return;
    }

    /* 1. Compositional merge if this live ped already has a snapshot */
    for (uint32_t i = 0; i < snap_max; ++i) {
        OutfitSnap *s = &snaps[i];
        if (s->active && s->pool_idx == pending->pool_idx && s->pool_sv == pending->pool_sv) {
            for (uint32_t r = 0; r < pending->rem_n; ++r) {
                uint32_t ih = pending->rem[r].item_hash;
                bool was_added = false;
                for (uint32_t k = 0; k < s->add_n; ++k) {
                    if (s->add[k].item_hash == ih) {
                        s->add[k] = s->add[--s->add_n];
                        was_added = true;
                        break;
                    }
                }
                if (!was_added && s->rem_n < MODEST_SNAP_MAX_REM) {
                    bool dup = false;
                    for (uint32_t k = 0; k < s->rem_n; ++k) {
                        if (s->rem[k].item_hash == ih) dup = true;
                    }
                    if (!dup) s->rem[s->rem_n++] = pending->rem[r];
                }
            }
            for (uint32_t a = 0; a < pending->add_n && s->add_n < MODEST_SNAP_MAX_ADD; ++a) {
                uint32_t ih = pending->add[a].item_hash;
                bool in_orig = false;
                for (uint32_t k = 0; k < s->rem_n; ++k) {
                    if (s->rem[k].item_hash == ih) in_orig = true;
                }
                bool dup = false;
                for (uint32_t k = 0; k < s->add_n; ++k) {
                    if (s->add[k].item_hash == ih) dup = true;
                }
                if (!in_orig && !dup) s->add[s->add_n++] = pending->add[a];
            }
            pending->active = 0u;
            return;
        }
    }

    int32_t dst = -1;
    for (uint32_t i = 0; i < snap_max; ++i) {
        if (!snaps[i].active) {
            dst = (int32_t)i;
            break;
        }
    }
    if (dst < 0 && alive_fn) {
        for (uint32_t i = 0; i < snap_max; ++i) {
            if (!alive_fn(snaps[i].pool_idx, snaps[i].pool_sv, alive_ctx)) {
                snaps[i].active = 0u;
                dst = (int32_t)i;
                break;
            }
        }
    }
    if (dst < 0) {
        uint32_t rr = evict_rr ? *evict_rr : 0u;
        for (uint32_t step = 0; step < snap_max; ++step) {
            uint32_t idx = (rr++) % snap_max;
            if (!snaps[idx].is_lucia) {
                dst = (int32_t)idx;
                break;
            }
        }
        if (evict_rr) *evict_rr = rr;
        if (dst < 0) dst = 0;
    }

    policy_copy(&snaps[dst], pending, sizeof(OutfitSnap));
    pending->active = 0u;
}

void modest_pad_poll_edges(const uint32_t cur_buttons[GAME_PAD_COUNT],
                           uint32_t prev_buttons[GAME_PAD_COUNT],
                           PadEdges *out_edges) {
    out_edges->modest_toggle = false;
    out_edges->content_action = false;
    out_edges->romance_cycle = false;

    const uint32_t m_act = PAD_R3 | PAD_DPAD_LEFT;
    const uint32_t m_mod = PAD_L3 | PAD_DPAD_DOWN;
    const uint32_t m_rom = PAD_R3 | PAD_DPAD_DOWN;

    for (uint32_t p = 0; p < GAME_PAD_COUNT; ++p) {
        uint32_t cur = cur_buttons[p];
        uint32_t prev = prev_buttons[p];
        prev_buttons[p] = cur;

        if ((cur & m_act) == m_act && (prev & m_act) != m_act) {
            out_edges->content_action = true;
        }
        if ((cur & m_rom) == m_rom && (prev & m_rom) != m_rom) {
            out_edges->romance_cycle = true;
        }
        if ((cur & m_mod) == m_mod && (prev & m_mod) != m_mod) {
            out_edges->modest_toggle = true;
        }
    }
}

bool modest_audio_cat_should_mute(const AudioCatNode *nodes, uint32_t count,
                                  uint32_t node_pos, uint32_t mute_mode) {
    if (!nodes || count == 0u || node_pos >= count) return false;
    if (mute_mode >= AUDIO_MUTE_FULL) return false;

    int16_t idx_world = -1;
    int16_t idx_speech = -1;
    for (uint32_t i = 0; i < count; ++i) {
        if (nodes[i].name_hash == AUDCAT_GAME_WORLD) idx_world = nodes[i].self_idx;
        else if (nodes[i].name_hash == AUDCAT_SPEECH) idx_speech = nodes[i].self_idx;
    }

    const AudioCatNode *n = &nodes[node_pos];
    /* Mute all music, score, interactive music, and radio */
    if (n->name_hash == AUDCAT_MUSIC_SLIDER) return true;
    /* Mute cutscene SFX / reverb bed (scripted dialogue runs on SPEECH_SCRIPTED) */
    if (n->name_hash == AUDCAT_CUTSCENES) return true;

    /* Mute all non-speech world SFX subtrees (ambience, water, peds, vehicles, weapons, etc.) */
    if (idx_world >= 0 && n->parent_idx == idx_world) {
        return n->name_hash != AUDCAT_SPEECH;
    }

    /* Within SPEECH, mute pain/breathing/non-verbal vocalizations; optionally mute ambient chatter */
    if (idx_speech >= 0 && n->parent_idx == idx_speech) {
        if (n->name_hash == AUDCAT_SPEECH_PAIN ||
            n->name_hash == AUDCAT_SPEECH_BREATHING ||
            n->name_hash == AUDCAT_SPEECH_VOCAL) {
            return true;
        }
        if (mute_mode == AUDIO_MUTE_SCRIPTED_ONLY && n->name_hash == AUDCAT_SPEECH_AMBIENT) {
            return true;
        }
        return false;
    }

    return false;
}

ModestFastFwdAction modest_fastfwd_evaluate(uint32_t elapsed_ticks,
                                            float cur_time,
                                            float max_time_seen,
                                            bool rate_restored,
                                            uint32_t rate_restored_elapsed) {
    /* Hard ceiling (~6s at 30 Hz): never stay trapped in a blackout */
    if (elapsed_ticks >= 180u) {
        return FASTFWD_ABORT_BLACKOUT;
    }

    if (!rate_restored) {
        /* Playback timeline wrapped backwards (looping AnimScene or overshot end trigger) */
        if (cur_time >= 0.0f && max_time_seen > 0.5f && (cur_time + 0.25f) < max_time_seen) {
            return FASTFWD_RESTORE_RATE_1X;
        }
        /* Soft cap (~3s at 6x = 18s of scene time): restore 1.0x so script exit windows fire cleanly */
        if (elapsed_ticks >= 90u) {
            return FASTFWD_RESTORE_RATE_1X;
        }
        return FASTFWD_CONTINUE;
    }

    /* After restoring 1.0x, allow ~2s for the scene's normal exit trigger before aborting blackout */
    if (elapsed_ticks >= rate_restored_elapsed && (elapsed_ticks - rate_restored_elapsed) >= 60u) {
        return FASTFWD_ABORT_BLACKOUT;
    }

    return FASTFWD_CONTINUE;
}

void modest_nearest_insert(ModestScanCand *best, uint32_t *count, uint32_t max_n,
                           const ModestScanCand *cand) {
    if (!best || !count || !cand || max_n == 0u) return;
    uint32_t n = *count;
    if (n >= max_n && cand->dist_sq >= best[max_n - 1u].dist_sq) {
        return;
    }
    uint32_t pos = n < max_n ? n : (max_n - 1u);
    while (pos > 0u && cand->dist_sq < best[pos - 1u].dist_sq) {
        best[pos] = best[pos - 1u];
        pos--;
    }
    best[pos] = *cand;
    if (n < max_n) {
        *count = n + 1u;
    }
}
