#ifndef PORT_FABER_MAP_PICKER_H
#define PORT_FABER_MAP_PICKER_H

#include "mcc_v13_loader.h"
#include "mcc_workshop_scanner.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FB_PICKER_VISIBLE_ROWS 12
#define FB_PICKER_CTX_MAX      64

/* Category tabs */
#define FB_PICKER_TAB_XBOX     0
#define FB_PICKER_TAB_MCC      1
#define FB_PICKER_TAB_WORKSHOP 2

typedef void (*fb_open_native_map_fn)(const void *ctx);
typedef int (*fb_select_map_by_name_fn)(int mode, const char *basename, const void *ctx);

struct fb_map_picker_view {
    int active;
    int is_odst;
    int mode;
    int tab; /* 0 = XBOX 360, 1 = MCC, 2 = WORKSHOP */
    int selected_row;
    int scroll_top;
    int hover_tab; /* -1, 0, 1, 2 */
    int hover_row; /* -1 or visible row 0..11 */
    int hover_btn; /* -1, 0=back, 1=primary, 2=secondary(native/folder), 3=rescan */
    int xbox_count;
    int mcc_count;
    int workshop_count;
    int workshop_is_manual;
    int staged_tab;          /* -1 if none */
    int staged_index;        /* -1 if none */
    int staging_in_progress; /* 1 while game-thread L2 stage is queued/running */
    char mode_label[32];
    char workshop_dir[512];
    char mcc_game_dir[512];
    char stage_banner[256];
    int stage_ok;
    struct s_mcc_v13_probe_report probe;
    int probe_valid;
};

/* Open the authentic Select Map picker with XBOX 360 | MCC | WORKSHOP categories.
 * Preserves any select callback previously registered via faber_map_picker_set_select_cb(). */
void faber_map_picker_open(
    int is_odst,
    int mode,
    const char *mode_label,
    fb_open_native_map_fn open_native_cb,
    const void *ctx_buf,
    size_t ctx_size);

/* Register callback invoked on the game thread to load a scenario directly into the lobby. */
void faber_map_picker_set_select_cb(fb_select_map_by_name_fn cb);

/* Pump deferred game-thread actions (lobby selection, MCC v13 staging, native selector, folder picker). */
void faber_map_picker_pump_game_thread(void);

/* Snapshot state & entries for rendering. */
void faber_map_picker_get_view(struct fb_map_picker_view *out);
const struct s_mcc_map_entry *faber_map_picker_get_xbox_entry(int idx);
const struct s_mcc_map_entry *faber_map_picker_get_mcc_entry(int idx);
const struct s_mcc_map_entry *faber_map_picker_get_workshop_entry(int idx);
int faber_map_picker_mcc_has_xbox_match(int mcc_idx);

/* Handle XInput gamepad state while the picker is active. */
void __cdecl faber_map_picker_gamepad(unsigned short buttons, short thumb_lx, short thumb_ly);

#ifdef __cplusplus
}
#endif

#endif /* PORT_FABER_MAP_PICKER_H */
