/*
 * faber_map_picker.cpp
 *
 * Authentic Halo 3 / ODST "Select Map" picker with XBOX 360 | MCC | WORKSHOP
 * categories, full mouse/keyboard/controller input, direct lobby loading for
 * matching retail maps, and deferred game-thread Layer 2 MCC v13 staging.
 */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "faber_map_picker.h"
#include "online/faber_online_bridge.h"

#include <stdio.h>
#include <string.h>
#if !defined(snprintf) && defined(_WIN32)
#define snprintf _snprintf
#endif

#ifndef FABER_PICKER_STANDALONE
extern "C" void port_write_error(const char *text);
#endif

static void picker_log(const char *msg)
{
#ifndef FABER_PICKER_STANDALONE
    if (msg && msg[0])
        port_write_error(msg);
#else
    (void)msg;
#endif
}

namespace {

/* XInput button bits */
enum {
    PAD_DPAD_UP    = 0x0001u,
    PAD_DPAD_DOWN  = 0x0002u,
    PAD_DPAD_LEFT  = 0x0004u,
    PAD_DPAD_RIGHT = 0x0008u,
    PAD_LB         = 0x0100u,
    PAD_RB         = 0x0200u,
    PAD_A          = 0x1000u,
    PAD_B          = 0x2000u,
    PAD_X          = 0x4000u,
    PAD_Y          = 0x8000u
};

struct s_picker_state {
    volatile int active;
    int is_odst;
    int mode;
    int tab; /* 0 = XBOX 360, 1 = MCC, 2 = WORKSHOP */
    int selected_row;
    int scroll_top;
    int hover_tab;
    int hover_row;
    int hover_btn;
    char mode_label[32];

    fb_open_native_map_fn open_native_cb;
    fb_select_map_by_name_fn select_map_cb;
    unsigned char ctx_buf[FB_PICKER_CTX_MAX];
    size_t ctx_size;

    volatile int pending_native_open;
    volatile int pending_select_map;
    char pending_select_name[96];
    volatile int pending_stage_map;
    int pending_stage_tab;
    int pending_stage_idx;
    volatile int staging_in_progress;
    volatile int pending_pick_dir;
    volatile int pending_rescan;

    struct s_mcc_dirs dirs;
    struct s_mcc_map_entry xbox_entries[MCC_MAX_SCAN_ENTRIES];
    int xbox_count;
    struct s_mcc_map_entry mcc_entries[MCC_MAX_SCAN_ENTRIES];
    int mcc_count;
    struct s_mcc_map_entry workshop_entries[MCC_MAX_SCAN_ENTRIES];
    int workshop_count;

    int probed_tab;
    int probed_idx;
    int probe_valid;
    struct s_mcc_v13_probe_report probe;
    int staged_tab;
    int staged_index;
    char stage_banner[256];
    int stage_ok;

    /* Gamepad edge-detection & anti-bounce state */
    unsigned short prev_buttons;
    int pad_wait_a_release;
    int stick_dir_y;
    int stick_dir_x;
    int repeat_ticks_y;
    unsigned long last_click_ms;
    int last_click_row;
};

static struct s_picker_state g_pk;

static const char *picker_engine_name(void)
{
    return g_pk.is_odst ? "Halo3ODST" : "Halo3";
}

static uint32_t picker_engine_id(void)
{
    return g_pk.is_odst ? MCC_V13_ENGINE_ODST : MCC_V13_ENGINE_HALO3;
}

static int current_row_count(void)
{
    if (g_pk.tab == FB_PICKER_TAB_XBOX)
        return g_pk.xbox_count + 1; /* +1 trailing row for Native Xbox Selector */
    if (g_pk.tab == FB_PICKER_TAB_MCC)
        return g_pk.mcc_count;
    return g_pk.workshop_count;
}

static const struct s_mcc_map_entry *entry_for(int tab, int idx)
{
    if (idx < 0) return 0;
    if (tab == FB_PICKER_TAB_XBOX)
        return (idx < g_pk.xbox_count) ? &g_pk.xbox_entries[idx] : 0;
    if (tab == FB_PICKER_TAB_MCC)
        return (idx < g_pk.mcc_count) ? &g_pk.mcc_entries[idx] : 0;
    if (tab == FB_PICKER_TAB_WORKSHOP)
        return (idx < g_pk.workshop_count) ? &g_pk.workshop_entries[idx] : 0;
    return 0;
}

static void clamp_scroll(void)
{
    int n = current_row_count();
    if (n <= 0) {
        g_pk.selected_row = 0;
        g_pk.scroll_top = 0;
        return;
    }
    if (g_pk.selected_row < 0) g_pk.selected_row = 0;
    if (g_pk.selected_row >= n) g_pk.selected_row = n - 1;
    if (g_pk.selected_row < g_pk.scroll_top)
        g_pk.scroll_top = g_pk.selected_row;
    if (g_pk.selected_row >= g_pk.scroll_top + FB_PICKER_VISIBLE_ROWS)
        g_pk.scroll_top = g_pk.selected_row - FB_PICKER_VISIBLE_ROWS + 1;
    int max_scroll = n - FB_PICKER_VISIBLE_ROWS;
    if (max_scroll < 0) max_scroll = 0;
    if (g_pk.scroll_top > max_scroll) g_pk.scroll_top = max_scroll;
    if (g_pk.scroll_top < 0) g_pk.scroll_top = 0;
}

static int str_eq_ci_local(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        int ca = (unsigned char)*a++;
        int cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
    }
    return (*a == '\0' && *b == '\0') ? 1 : 0;
}

static int mcc_entry_has_xbox_match(int mcc_idx)
{
    if (mcc_idx < 0 || mcc_idx >= g_pk.mcc_count) return 0;
    const struct s_mcc_map_entry *mc = &g_pk.mcc_entries[mcc_idx];
    for (int i = 0; i < g_pk.xbox_count; i++) {
        if (str_eq_ci_local(g_pk.xbox_entries[i].map_basename, mc->map_basename))
            return 1;
    }
    return 0;
}

static void ensure_probe_current(void)
{
    if (g_pk.tab == FB_PICKER_TAB_XBOX) {
        g_pk.probed_tab = -1;
        g_pk.probed_idx = -1;
        g_pk.probe_valid = 0;
        return;
    }
    int n = (g_pk.tab == FB_PICKER_TAB_MCC) ? g_pk.mcc_count : g_pk.workshop_count;
    if (n <= 0 || g_pk.selected_row < 0 || g_pk.selected_row >= n) {
        g_pk.probed_tab = -1;
        g_pk.probed_idx = -1;
        g_pk.probe_valid = 0;
        return;
    }
    if (g_pk.probed_tab == g_pk.tab && g_pk.probed_idx == g_pk.selected_row && g_pk.probe_valid)
        return;

    const struct s_mcc_map_entry *e = entry_for(g_pk.tab, g_pk.selected_row);
    if (!e) {
        g_pk.probed_tab = -1;
        g_pk.probed_idx = -1;
        g_pk.probe_valid = 0;
        return;
    }
    g_pk.probed_tab = g_pk.tab;
    g_pk.probed_idx = g_pk.selected_row;
    g_pk.probe_valid = mcc_v13_probe_map(
        e->map_path, picker_engine_id(), g_pk.dirs.mcc_game_dir, e->mod_dir, &g_pk.probe);
    if (g_pk.probe_valid) {
        g_pk.probe.has_matching_xbox_scenario =
            (g_pk.tab == FB_PICKER_TAB_MCC) ? mcc_entry_has_xbox_match(g_pk.selected_row) : 0;
    }
}

static void rescan_all(void)
{
    mcc_workshop_resolve_dirs(picker_engine_name(), &g_pk.dirs);
    g_pk.xbox_count = mcc_xbox_scan_installed_maps(
        g_pk.mode, &g_pk.dirs, g_pk.xbox_entries, MCC_MAX_SCAN_ENTRIES);

    struct s_mcc_map_entry combined[MCC_MAX_SCAN_ENTRIES];
    int total = mcc_workshop_scan(
        picker_engine_name(), g_pk.mode, &g_pk.dirs, combined, MCC_MAX_SCAN_ENTRIES);
    g_pk.mcc_count = 0;
    g_pk.workshop_count = 0;
    for (int i = 0; i < total; i++) {
        if (combined[i].is_workshop) {
            if (g_pk.workshop_count < MCC_MAX_SCAN_ENTRIES)
                g_pk.workshop_entries[g_pk.workshop_count++] = combined[i];
        } else {
            if (g_pk.mcc_count < MCC_MAX_SCAN_ENTRIES)
                g_pk.mcc_entries[g_pk.mcc_count++] = combined[i];
        }
    }

    g_pk.probed_tab = -1;
    g_pk.probed_idx = -1;
    g_pk.probe_valid = 0;
    g_pk.staged_tab = -1;
    g_pk.staged_index = -1;
    clamp_scroll();
    ensure_probe_current();
}

static void queue_stage(int tab, int idx)
{
    const struct s_mcc_map_entry *e = entry_for(tab, idx);
    if (!e) return;
    g_pk.pending_stage_tab = tab;
    g_pk.pending_stage_idx = idx;
    g_pk.staging_in_progress = 1;
    g_pk.stage_ok = 1;
    snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner),
             "Inspecting %s (MCC v13 Layer 2 diagnostic — not playable yet)...", e->title);
    g_pk.pending_stage_map = 1;
}

static void activate_selection(void)
{
    if (g_pk.tab == FB_PICKER_TAB_XBOX) {
        if (g_pk.selected_row >= g_pk.xbox_count) {
            g_pk.active = 0;
            g_pk.pending_native_open = 1;
            return;
        }
        const struct s_mcc_map_entry *e = entry_for(FB_PICKER_TAB_XBOX, g_pk.selected_row);
        if (e && g_pk.select_map_cb) {
            snprintf(g_pk.pending_select_name, sizeof(g_pk.pending_select_name), "%s", e->map_basename);
            g_pk.pending_select_map = 1;
            return;
        }
        g_pk.active = 0;
        g_pk.pending_native_open = 1;
        return;
    }

    if (g_pk.tab == FB_PICKER_TAB_MCC) {
        if (g_pk.mcc_count <= 0 || g_pk.selected_row < 0 || g_pk.selected_row >= g_pk.mcc_count)
            return;
        const struct s_mcc_map_entry *e = &g_pk.mcc_entries[g_pk.selected_row];
        if (mcc_entry_has_xbox_match(g_pk.selected_row) && g_pk.select_map_cb) {
            snprintf(g_pk.pending_select_name, sizeof(g_pk.pending_select_name), "%s", e->map_basename);
            g_pk.pending_select_map = 1;
            return;
        }
        queue_stage(FB_PICKER_TAB_MCC, g_pk.selected_row);
        return;
    }

    if (g_pk.tab == FB_PICKER_TAB_WORKSHOP) {
        if (g_pk.workshop_count <= 0 || g_pk.selected_row < 0 || g_pk.selected_row >= g_pk.workshop_count)
            return;
        queue_stage(FB_PICKER_TAB_WORKSHOP, g_pk.selected_row);
    }
}

static void stage_current_selection(void)
{
    if (g_pk.tab == FB_PICKER_TAB_MCC) {
        if (g_pk.mcc_count <= 0 || g_pk.selected_row < 0 || g_pk.selected_row >= g_pk.mcc_count)
            return;
        queue_stage(FB_PICKER_TAB_MCC, g_pk.selected_row);
        return;
    }
    if (g_pk.tab == FB_PICKER_TAB_WORKSHOP) {
        if (g_pk.workshop_count <= 0 || g_pk.selected_row < 0 || g_pk.selected_row >= g_pk.workshop_count)
            return;
        queue_stage(FB_PICKER_TAB_WORKSHOP, g_pk.selected_row);
    }
}

static void secondary_action(void)
{
    if (g_pk.tab == FB_PICKER_TAB_XBOX) {
        g_pk.active = 0;
        g_pk.pending_native_open = 1;
    } else {
        g_pk.pending_pick_dir = 1;
    }
}

static void gamepad_x_action(void)
{
    if (g_pk.tab == FB_PICKER_TAB_MCC)
        stage_current_selection();
    else
        secondary_action();
}

static void switch_tab(int new_tab)
{
    if (new_tab < 0) new_tab = 2;
    if (new_tab > 2) new_tab = 0;
    if (g_pk.tab == new_tab)
        return;
    g_pk.tab = new_tab;
    g_pk.selected_row = 0;
    g_pk.scroll_top = 0;
    g_pk.stage_banner[0] = '\0';
    g_pk.stage_ok = 0;
    g_pk.staging_in_progress = 0;
    clamp_scroll();
    ensure_probe_current();
}

static void move_selection(int delta)
{
    int n = current_row_count();
    if (n <= 0) return;
    g_pk.selected_row += delta;
    g_pk.stage_banner[0] = '\0';
    g_pk.staging_in_progress = 0;
    clamp_scroll();
    ensure_probe_current();
}

static int pt_in(float x, float y, float x0, float y0, float x1, float y1)
{
    return x >= x0 && x <= x1 && y >= y0 && y <= y1;
}

} // namespace

extern "C" void faber_map_picker_open(
    int is_odst,
    int mode,
    const char *mode_label,
    fb_open_native_map_fn open_native_cb,
    const void *ctx_buf,
    size_t ctx_size)
{
    /* Preserve select_map_cb registered before open()! */
    fb_select_map_by_name_fn saved_select = g_pk.select_map_cb;
    memset(&g_pk, 0, sizeof(g_pk));
    g_pk.select_map_cb = saved_select;
    g_pk.is_odst = is_odst ? 1 : 0;
    g_pk.mode = mode;
    snprintf(g_pk.mode_label, sizeof(g_pk.mode_label), "%s", (mode_label && mode_label[0]) ? mode_label : "MAPS");
    g_pk.open_native_cb = open_native_cb;
    if (ctx_buf && ctx_size > 0u) {
        if (ctx_size > sizeof(g_pk.ctx_buf)) ctx_size = sizeof(g_pk.ctx_buf);
        memcpy(g_pk.ctx_buf, ctx_buf, ctx_size);
        g_pk.ctx_size = ctx_size;
    }
    g_pk.hover_tab = -1;
    g_pk.hover_row = -1;
    g_pk.hover_btn = -1;
    g_pk.probed_tab = -1;
    g_pk.probed_idx = -1;
    g_pk.staged_tab = -1;
    g_pk.staged_index = -1;
    g_pk.last_click_row = -1;
    g_pk.pad_wait_a_release = 1; /* Ignore held A button from the lobby open click */
    rescan_all();
    g_pk.active = 1;
}

extern "C" void faber_map_picker_set_select_cb(fb_select_map_by_name_fn cb)
{
    g_pk.select_map_cb = cb;
}

extern "C" void faber_map_picker_pump_game_thread(void)
{
    if (g_pk.pending_native_open) {
        g_pk.pending_native_open = 0;
        if (g_pk.open_native_cb)
            g_pk.open_native_cb(g_pk.ctx_buf);
        return;
    }
    if (g_pk.pending_select_map) {
        g_pk.pending_select_map = 0;
        if (g_pk.select_map_cb && g_pk.select_map_cb(g_pk.mode, g_pk.pending_select_name, g_pk.ctx_buf)) {
            g_pk.active = 0;
            return;
        }
        /* Fallback: on XBOX tab open the native selector; on MCC tab fall back to v13 staging. */
        if (g_pk.tab == FB_PICKER_TAB_XBOX && g_pk.open_native_cb) {
            g_pk.active = 0;
            g_pk.open_native_cb(g_pk.ctx_buf);
            return;
        }
        g_pk.stage_ok = 0;
        snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner),
                 "Lobby lookup missed '%s' — staging v13 diagnostics...",
                 g_pk.pending_select_name);
        if (g_pk.tab == FB_PICKER_TAB_MCC && g_pk.selected_row >= 0 && g_pk.selected_row < g_pk.mcc_count) {
            g_pk.pending_stage_tab = g_pk.tab;
            g_pk.pending_stage_idx = g_pk.selected_row;
            g_pk.pending_stage_map = 1;
        }
        return;
    }
    if (g_pk.pending_stage_map) {
        g_pk.pending_stage_map = 0;
        int st_tab = g_pk.pending_stage_tab;
        int st_idx = g_pk.pending_stage_idx;
        const struct s_mcc_map_entry *e = entry_for(st_tab, st_idx);
        if (e) {
            char logbuf[512];
            snprintf(logbuf, sizeof(logbuf),
                     "faber_map_picker: inspecting tab=%d idx=%d title='%s' path='%s' mcc_dir='%s' mod_dir='%s'\n",
                     st_tab, st_idx, e->title, e->map_path, g_pk.dirs.mcc_game_dir, e->mod_dir);
            picker_log(logbuf);
            struct s_mcc_v13_probe_report rep;
            int ok = mcc_v13_prototype_stage_tags(
                e->map_path, picker_engine_id(), g_pk.dirs.mcc_game_dir, e->mod_dir, &rep);
            g_pk.probed_tab = st_tab;
            g_pk.probed_idx = st_idx;
            g_pk.probe = rep;
            g_pk.probe_valid = 1;
            g_pk.probe.has_matching_xbox_scenario =
                (st_tab == FB_PICKER_TAB_MCC) ? mcc_entry_has_xbox_match(st_idx) : 0;
            if (ok && rep.staging_dry_run_ok) {
                g_pk.staged_tab = st_tab;
                g_pk.staged_index = st_idx;
                g_pk.stage_ok = 1;
                snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner),
                         "L2 VERIFIED (DIAGNOSTIC ONLY - v13 boot WIP): %s", rep.readiness_summary);
                snprintf(logbuf, sizeof(logbuf),
                         "faber_map_picker: L2 verified '%s': %s\n", e->title, rep.readiness_summary);
                picker_log(logbuf);
            } else {
                g_pk.stage_ok = 0;
                snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner),
                         "L2 VERIFY FAILED: %s",
                         rep.error_msg[0] ? rep.error_msg : (rep.readiness_summary[0] ? rep.readiness_summary : "Unknown v13 error"));
                snprintf(logbuf, sizeof(logbuf),
                         "faber_map_picker: L2 verify FAILED '%s': %s\n", e->title, g_pk.stage_banner);
                picker_log(logbuf);
            }
        }
        g_pk.staging_in_progress = 0;
        return;
    }
    if (g_pk.pending_pick_dir) {
        g_pk.pending_pick_dir = 0;
        if (!mcc_workshop_pick_dir_is_busy()) {
            mcc_workshop_pick_dir_begin(g_pk.dirs.saves_dir);
            g_pk.stage_ok = 1;
            snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner),
                     "Opening Windows folder picker...");
        }
    }
    {
        char picked[512];
        int pr = mcc_workshop_pick_dir_poll(picked, sizeof(picked));
        if (pr == 1) {
            rescan_all();
            g_pk.stage_ok = 1;
            snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner),
                     "Folder saved: %s (%d MCC | %d Workshop)",
                     picked, g_pk.mcc_count, g_pk.workshop_count);
        } else if (pr < 0) {
            g_pk.stage_ok = 0;
            snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner),
                     "Folder selection cancelled.");
        }
    }
    if (g_pk.pending_rescan) {
        g_pk.pending_rescan = 0;
        rescan_all();
        g_pk.stage_ok = 1;
        snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner),
                 "Rescanned: %d XBOX | %d MCC | %d Workshop (%s)",
                 g_pk.xbox_count, g_pk.mcc_count, g_pk.workshop_count, g_pk.mode_label);
    }
}

extern "C" void faber_map_picker_get_view(struct fb_map_picker_view *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->active = g_pk.active ? 1 : 0;
    out->is_odst = g_pk.is_odst;
    out->mode = g_pk.mode;
    out->tab = g_pk.tab;
    out->selected_row = g_pk.selected_row;
    out->scroll_top = g_pk.scroll_top;
    out->hover_tab = g_pk.hover_tab;
    out->hover_row = g_pk.hover_row;
    out->hover_btn = g_pk.hover_btn;
    out->xbox_count = g_pk.xbox_count;
    out->mcc_count = g_pk.mcc_count;
    out->workshop_count = g_pk.workshop_count;
    out->workshop_is_manual = g_pk.dirs.workshop_is_manual;
    out->staged_tab = g_pk.staged_tab;
    out->staged_index = g_pk.staged_index;
    out->staging_in_progress = g_pk.staging_in_progress;
    snprintf(out->mode_label, sizeof(out->mode_label), "%s", g_pk.mode_label);
    snprintf(out->workshop_dir, sizeof(out->workshop_dir), "%s", g_pk.dirs.workshop_dir);
    snprintf(out->mcc_game_dir, sizeof(out->mcc_game_dir), "%s", g_pk.dirs.mcc_game_dir);
    snprintf(out->stage_banner, sizeof(out->stage_banner), "%s", g_pk.stage_banner);
    out->stage_ok = g_pk.stage_ok;
    out->probe_valid = g_pk.probe_valid;
    if (g_pk.probe_valid)
        out->probe = g_pk.probe;
}

extern "C" const struct s_mcc_map_entry *faber_map_picker_get_xbox_entry(int idx)
{
    if (idx < 0 || idx >= g_pk.xbox_count) return 0;
    return &g_pk.xbox_entries[idx];
}

extern "C" const struct s_mcc_map_entry *faber_map_picker_get_mcc_entry(int idx)
{
    if (idx < 0 || idx >= g_pk.mcc_count) return 0;
    return &g_pk.mcc_entries[idx];
}

extern "C" const struct s_mcc_map_entry *faber_map_picker_get_workshop_entry(int idx)
{
    if (idx < 0 || idx >= g_pk.workshop_count) return 0;
    return &g_pk.workshop_entries[idx];
}

extern "C" int faber_map_picker_mcc_has_xbox_match(int mcc_idx)
{
    return mcc_entry_has_xbox_match(mcc_idx);
}

extern "C" int PORT_MS_ABI faber_map_picker_is_active(void)
{
    return g_pk.active ? 1 : 0;
}

extern "C" void PORT_MS_ABI faber_map_picker_close(void)
{
    g_pk.active = 0;
    g_pk.pending_native_open = 0;
    g_pk.pending_stage_map = 0;
    g_pk.staging_in_progress = 0;
}

extern "C" int PORT_MS_ABI faber_map_picker_key(unsigned int vk, unsigned int ch, int down)
{
    (void)ch;
    if (!g_pk.active) return 0;
    if (!down) return 1;

    switch (vk) {
    case 0x1Bu: /* Esc */
    case 0x08u: /* Backspace */
        faber_map_picker_close();
        return 1;
    case 0x25u: /* Left */
    case 0x41u: /* A */
    case 0x51u: /* Q */
        switch_tab(g_pk.tab - 1);
        return 1;
    case 0x27u: /* Right */
    case 0x44u: /* D */
    case 0x45u: /* E */
    case 0x09u: /* Tab */
        switch_tab(g_pk.tab + 1);
        return 1;
    case 0x26u: /* Up */
    case 0x57u: /* W */
        move_selection(-1);
        return 1;
    case 0x28u: /* Down */
    case 0x53u: /* S */
        move_selection(1);
        return 1;
    case 0x21u: /* PgUp */
        move_selection(-FB_PICKER_VISIBLE_ROWS);
        return 1;
    case 0x22u: /* PgDn */
        move_selection(FB_PICKER_VISIBLE_ROWS);
        return 1;
    case 0x0Du: /* Enter */
    case 0x20u: /* Space */
        activate_selection();
        return 1;
    case 0x46u: /* F */
    case 0x4Eu: /* N */
        secondary_action();
        return 1;
    case 0x47u: /* G: dedicated Stage MCC v13 */
        stage_current_selection();
        return 1;
    case 0x52u: /* R */
        g_pk.pending_rescan = 1;
        return 1;
    default:
        return 1;
    }
}

extern "C" void PORT_MS_ABI faber_map_picker_gamepad(unsigned short buttons, short thumb_lx, short thumb_ly)
{
    if (!g_pk.active) return;

    unsigned short prev = g_pk.prev_buttons;
    unsigned short pressed = (unsigned short)(buttons & (unsigned short)~prev);
    g_pk.prev_buttons = buttons;

    if (g_pk.pad_wait_a_release) {
        if ((buttons & PAD_A) == 0u)
            g_pk.pad_wait_a_release = 0;
        pressed &= (unsigned short)~PAD_A;
    }

    if (pressed & PAD_B) {
        faber_map_picker_close();
        return;
    }
    if (pressed & (PAD_LB | PAD_DPAD_LEFT)) {
        switch_tab(g_pk.tab - 1);
        return;
    }
    if (pressed & (PAD_RB | PAD_DPAD_RIGHT)) {
        switch_tab(g_pk.tab + 1);
        return;
    }
    if (pressed & PAD_A) {
        activate_selection();
        return;
    }
    if (pressed & PAD_X) {
        gamepad_x_action();
        return;
    }
    if (pressed & PAD_Y) {
        g_pk.pending_rescan = 1;
        return;
    }

    /* D-Pad or Left Stick Y navigation with simple auto-repeat */
    int dir_y = 0;
    if ((buttons & PAD_DPAD_UP) || thumb_ly > 16000) dir_y = -1;
    else if ((buttons & PAD_DPAD_DOWN) || thumb_ly < -16000) dir_y = 1;

    if (dir_y != 0) {
        if (dir_y != g_pk.stick_dir_y) {
            g_pk.stick_dir_y = dir_y;
            g_pk.repeat_ticks_y = 18;
            move_selection(dir_y);
        } else if (--g_pk.repeat_ticks_y <= 0) {
            g_pk.repeat_ticks_y = 5;
            move_selection(dir_y);
        }
    } else {
        g_pk.stick_dir_y = 0;
        g_pk.repeat_ticks_y = 0;
    }

    /* Left Stick X tab switch (edge triggered) */
    int dir_x = 0;
    if (thumb_lx < -20000) dir_x = -1;
    else if (thumb_lx > 20000) dir_x = 1;
    if (dir_x != 0 && dir_x != g_pk.stick_dir_x) {
        switch_tab(g_pk.tab + dir_x);
    }
    g_pk.stick_dir_x = dir_x;
}

extern "C" int PORT_MS_ABI faber_map_picker_pointer(int kind, int button, float ax, float ay, int wheel)
{
    if (!g_pk.active) return 0;

    if (kind == 2) { /* wheel */
        g_pk.scroll_top += (wheel > 0) ? -2 : 2;
        int n = current_row_count();
        int max_scroll = n - FB_PICKER_VISIBLE_ROWS;
        if (max_scroll < 0) max_scroll = 0;
        if (g_pk.scroll_top < 0) g_pk.scroll_top = 0;
        if (g_pk.scroll_top > max_scroll) g_pk.scroll_top = max_scroll;
        return 1;
    }

    if (kind == 1 && button == 3) { /* right-click = back */
        faber_map_picker_close();
        return 1;
    }

    /* Hitboxes match draw_faber_map_picker() 1:1 */
    g_pk.hover_tab = -1;
    g_pk.hover_row = -1;
    g_pk.hover_btn = -1;

    /* Category tabs: x 84..470, y 104..136 (3 tabs) */
    if (pt_in(ax, ay, 84.0f, 104.0f, 212.0f, 136.0f)) g_pk.hover_tab = FB_PICKER_TAB_XBOX;
    else if (pt_in(ax, ay, 213.0f, 104.0f, 341.0f, 136.0f)) g_pk.hover_tab = FB_PICKER_TAB_MCC;
    else if (pt_in(ax, ay, 342.0f, 104.0f, 470.0f, 136.0f)) g_pk.hover_tab = FB_PICKER_TAB_WORKSHOP;

    /* Footer inline prompts: y 566..606 (1:1 match with draw_faber_map_picker) */
    if (pt_in(ax, ay, 56.0f, 566.0f, 268.0f, 606.0f)) g_pk.hover_btn = 1;
    else if (pt_in(ax, ay, 278.0f, 566.0f, 474.0f, 606.0f)) g_pk.hover_btn = 2;
    else if (pt_in(ax, ay, 484.0f, 566.0f, 694.0f, 606.0f)) g_pk.hover_btn = 3;
    else if (g_pk.tab == FB_PICKER_TAB_MCC && pt_in(ax, ay, 704.0f, 566.0f, 840.0f, 606.0f)) g_pk.hover_btn = 4;
    else if (pt_in(ax, ay, 960.0f, 566.0f, 1096.0f, 606.0f)) g_pk.hover_btn = 0;
    /* Right-pane Stage Banner / Action Strip (x: 536..1080, y: 478..528) */
    else if (g_pk.tab != FB_PICKER_TAB_XBOX && pt_in(ax, ay, 536.0f, 478.0f, 1080.0f, 528.0f)) g_pk.hover_btn = 5;

    /* Left list rows: x 56..498, y 148..148+12*32 */
    if (pt_in(ax, ay, 56.0f, 148.0f, 498.0f, 148.0f + (float)FB_PICKER_VISIBLE_ROWS * 32.0f)) {
        int vi = (int)((ay - 148.0f) / 32.0f);
        if (vi >= 0 && vi < FB_PICKER_VISIBLE_ROWS && g_pk.scroll_top + vi < current_row_count())
            g_pk.hover_row = vi;
    }

    if (kind == 1 && button == 1) {
        if (g_pk.hover_btn == 0) { faber_map_picker_close(); return 1; }
        if (g_pk.hover_btn == 1) { activate_selection(); return 1; }
        if (g_pk.hover_btn == 2) {
            if (g_pk.tab == FB_PICKER_TAB_MCC) stage_current_selection();
            else secondary_action();
            return 1;
        }
        if (g_pk.hover_btn == 3) {
            if (g_pk.tab == FB_PICKER_TAB_MCC) g_pk.pending_pick_dir = 1;
            else g_pk.pending_rescan = 1;
            return 1;
        }
        if (g_pk.hover_btn == 4) { g_pk.pending_rescan = 1; return 1; }
        if (g_pk.hover_btn == 5) { stage_current_selection(); return 1; }
        if (g_pk.hover_tab >= 0) { switch_tab(g_pk.hover_tab); return 1; }
        if (g_pk.hover_row >= 0) {
            int clicked = g_pk.scroll_top + g_pk.hover_row;
            int was_sel = (clicked == g_pk.selected_row);
            g_pk.selected_row = clicked;
            if (!was_sel) {
                g_pk.stage_banner[0] = '\0';
                g_pk.staging_in_progress = 0;
            }
            ensure_probe_current();
            if (was_sel || (g_pk.tab == FB_PICKER_TAB_XBOX && clicked == g_pk.xbox_count))
                activate_selection();
            return 1;
        }
    }
    return 1;
}
