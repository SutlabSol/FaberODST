/*
 * faber_map_picker.cpp
 *
 * Layer 1 authentic Halo 3 / ODST "Select Map -> XBOX | MCC" picker state,
 * input controller, and live Layer 2 MCC v13 preflight inspector cache.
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

namespace {

struct s_picker_state {
    volatile int active;
    int is_odst;
    int mode;
    int tab; /* 0 = XBOX, 1 = MCC */
    int selected_row;
    int scroll_top;
    int hover_tab;
    int hover_row;
    int hover_btn;
    char mode_label[32];

    fb_open_native_map_fn open_native_cb;
    unsigned char ctx_buf[FB_PICKER_CTX_MAX];
    size_t ctx_size;
    volatile int pending_native_open;
    volatile int pending_pick_dir;
    volatile int pending_rescan;

    struct s_mcc_dirs dirs;
    struct s_mcc_map_entry xbox_entries[MCC_MAX_SCAN_ENTRIES];
    int xbox_count;
    struct s_mcc_map_entry mcc_entries[MCC_MAX_SCAN_ENTRIES];
    int mcc_count;

    int probed_mcc_idx;
    int probe_valid;
    struct s_mcc_v13_probe_report probe;
    char stage_banner[256];
    int stage_ok;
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
    /* XBOX tab row 0 is always "OPEN NATIVE XBOX 360 MAP SELECTOR..." */
    return (g_pk.tab == 0) ? (1 + g_pk.xbox_count) : g_pk.mcc_count;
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

static void ensure_mcc_probe_current(void)
{
    if (g_pk.tab != 1 || g_pk.mcc_count <= 0) {
        g_pk.probed_mcc_idx = -1;
        g_pk.probe_valid = 0;
        return;
    }
    int idx = g_pk.selected_row;
    if (idx < 0 || idx >= g_pk.mcc_count)
        return;
    if (g_pk.probed_mcc_idx == idx && g_pk.probe_valid)
        return;
    g_pk.probed_mcc_idx = idx;
    const struct s_mcc_map_entry *e = &g_pk.mcc_entries[idx];
    g_pk.probe_valid = mcc_v13_probe_map(
        e->map_path, picker_engine_id(), g_pk.dirs.mcc_game_dir, e->mod_dir, &g_pk.probe);
}

static void rescan_all(void)
{
    mcc_workshop_resolve_dirs(picker_engine_name(), &g_pk.dirs);
    g_pk.xbox_count = mcc_xbox_scan_installed_maps(
        g_pk.mode, &g_pk.dirs, g_pk.xbox_entries, MCC_MAX_SCAN_ENTRIES);
    g_pk.mcc_count = mcc_workshop_scan(
        picker_engine_name(), g_pk.mode, &g_pk.dirs, g_pk.mcc_entries, MCC_MAX_SCAN_ENTRIES);
    g_pk.probed_mcc_idx = -1;
    g_pk.probe_valid = 0;
    clamp_scroll();
    ensure_mcc_probe_current();
}

static void activate_selection(void)
{
    if (g_pk.tab == 0) {
        if (g_pk.open_native_cb) {
            g_pk.active = 0;
            g_pk.pending_native_open = 1;
        } else {
            g_pk.active = 0;
        }
        return;
    }
    if (g_pk.mcc_count <= 0 || g_pk.selected_row < 0 || g_pk.selected_row >= g_pk.mcc_count)
        return;
    const struct s_mcc_map_entry *e = &g_pk.mcc_entries[g_pk.selected_row];
    int ok = mcc_v13_prototype_stage_tags(
        e->map_path, picker_engine_id(), g_pk.dirs.mcc_game_dir, e->mod_dir, &g_pk.probe);
    g_pk.probed_mcc_idx = g_pk.selected_row;
    g_pk.probe_valid = 1;
    g_pk.stage_ok = (ok && g_pk.probe.staging_dry_run_ok) ? 1 : 0;
    if (ok)
        snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner), "%s", g_pk.probe.readiness_summary);
    else
        snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner), "LAYER 2 ERROR: %s", g_pk.probe.error_msg);
}

static void switch_tab(int new_tab)
{
    if (new_tab < 0) new_tab = 0;
    if (new_tab > 1) new_tab = 1;
    if (g_pk.tab == new_tab)
        return;
    g_pk.tab = new_tab;
    g_pk.selected_row = 0;
    g_pk.scroll_top = 0;
    g_pk.stage_banner[0] = '\0';
    g_pk.stage_ok = 0;
    clamp_scroll();
    ensure_mcc_probe_current();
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
    memset(&g_pk, 0, sizeof(g_pk));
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
    g_pk.probed_mcc_idx = -1;
    rescan_all();
    g_pk.active = 1;
}

extern "C" void faber_map_picker_pump_game_thread(void)
{
    if (g_pk.pending_native_open) {
        g_pk.pending_native_open = 0;
        if (g_pk.open_native_cb)
            g_pk.open_native_cb(g_pk.ctx_buf);
        return;
    }
    if (g_pk.pending_pick_dir) {
        g_pk.pending_pick_dir = 0;
        char picked[512];
        if (mcc_workshop_pick_and_save_override_dir(g_pk.dirs.saves_dir, picked, sizeof(picked))) {
            g_pk.stage_ok = 1;
            snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner),
                     "Workshop folder saved: %s", picked);
            rescan_all();
        }
    }
    if (g_pk.pending_rescan) {
        g_pk.pending_rescan = 0;
        rescan_all();
        g_pk.stage_ok = 1;
        snprintf(g_pk.stage_banner, sizeof(g_pk.stage_banner),
                 "Rescanned: %d XBOX | %d MCC/Workshop (%s)",
                 g_pk.xbox_count, g_pk.mcc_count, g_pk.mode_label);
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
    out->workshop_is_manual = g_pk.dirs.workshop_is_manual;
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

extern "C" int PORT_MS_ABI faber_map_picker_is_active(void)
{
    return g_pk.active ? 1 : 0;
}

extern "C" void PORT_MS_ABI faber_map_picker_close(void)
{
    g_pk.active = 0;
    g_pk.pending_native_open = 0;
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
    case 0x51u: /* Q */
        switch_tab(0);
        return 1;
    case 0x27u: /* Right */
    case 0x45u: /* E */
        switch_tab(1);
        return 1;
    case 0x09u: /* Tab */
        switch_tab(g_pk.tab ^ 1);
        return 1;
    case 0x26u: /* Up */
        g_pk.selected_row--;
        g_pk.stage_banner[0] = '\0';
        clamp_scroll();
        ensure_mcc_probe_current();
        return 1;
    case 0x28u: /* Down */
        g_pk.selected_row++;
        g_pk.stage_banner[0] = '\0';
        clamp_scroll();
        ensure_mcc_probe_current();
        return 1;
    case 0x21u: /* PgUp */
        g_pk.selected_row -= FB_PICKER_VISIBLE_ROWS;
        clamp_scroll();
        ensure_mcc_probe_current();
        return 1;
    case 0x22u: /* PgDn */
        g_pk.selected_row += FB_PICKER_VISIBLE_ROWS;
        clamp_scroll();
        ensure_mcc_probe_current();
        return 1;
    case 0x0Du: /* Enter */
    case 0x20u: /* Space */
        activate_selection();
        return 1;
    case 0x46u: /* F */
        g_pk.pending_pick_dir = 1;
        return 1;
    case 0x52u: /* R */
        g_pk.pending_rescan = 1;
        return 1;
    default:
        return 1;
    }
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

    /* Update hover hits matching draw_faber_map_picker() 1:1. */
    g_pk.hover_tab = -1;
    g_pk.hover_row = -1;
    g_pk.hover_btn = -1;

    if (pt_in(ax, ay, 996.0f, 48.0f, 1100.0f, 78.0f)) g_pk.hover_btn = 0;      /* Back (top-right) */
    else if (pt_in(ax, ay, 52.0f, 562.0f, 342.0f, 592.0f)) g_pk.hover_btn = 1;  /* Select / Prototype Load */
    else if (pt_in(ax, ay, 354.0f, 562.0f, 616.0f, 592.0f)) g_pk.hover_btn = 2; /* Set Workshop Dir */
    else if (pt_in(ax, ay, 628.0f, 562.0f, 784.0f, 592.0f)) g_pk.hover_btn = 3; /* Rescan */
    else if (pt_in(ax, ay, 944.0f, 562.0f, 1100.0f, 592.0f)) g_pk.hover_btn = 0;/* Footer Back */

    if (pt_in(ax, ay, 96.0f, 99.0f, 576.0f, 129.0f)) g_pk.hover_tab = 0;
    else if (pt_in(ax, ay, 576.0f, 99.0f, 1056.0f, 129.0f)) g_pk.hover_tab = 1;

    if (pt_in(ax, ay, 52.0f, 174.0f, 546.0f, 174.0f + (float)FB_PICKER_VISIBLE_ROWS * 32.0f)) {
        int vi = (int)((ay - 174.0f) / 32.0f);
        if (vi >= 0 && vi < FB_PICKER_VISIBLE_ROWS && g_pk.scroll_top + vi < current_row_count())
            g_pk.hover_row = vi;
    }

    if (kind == 1 && button == 1) {
        if (g_pk.hover_btn == 0) { faber_map_picker_close(); return 1; }
        if (g_pk.hover_btn == 1) { activate_selection(); return 1; }
        if (g_pk.hover_btn == 2) { g_pk.pending_pick_dir = 1; return 1; }
        if (g_pk.hover_btn == 3) { g_pk.pending_rescan = 1; return 1; }
        if (g_pk.hover_tab >= 0) { switch_tab(g_pk.hover_tab); return 1; }
        if (g_pk.hover_row >= 0) {
            int clicked = g_pk.scroll_top + g_pk.hover_row;
            int was_sel = (clicked == g_pk.selected_row);
            g_pk.selected_row = clicked;
            g_pk.stage_banner[0] = '\0';
            ensure_mcc_probe_current();
            if (g_pk.tab == 0 || was_sel)
                activate_selection();
            return 1;
        }
    }
    return 1;
}
