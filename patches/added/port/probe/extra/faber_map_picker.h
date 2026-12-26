#ifndef PORT_FABER_MAP_PICKER_H
#define PORT_FABER_MAP_PICKER_H

#include "mcc_v13_loader.h"
#include "mcc_workshop_scanner.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FB_PICKER_VISIBLE_ROWS 11
#define FB_PICKER_CTX_MAX      64

typedef void (*fb_open_native_map_fn)(const void *ctx);

struct fb_map_picker_view {
    int active;
    int is_odst;
    int mode;
    int tab; /* 0 = XBOX, 1 = MCC */
    int selected_row;
    int scroll_top;
    int hover_tab; /* -1, 0, 1 */
    int hover_row; /* -1 or visible row 0..10 */
    int hover_btn; /* -1, 0=back, 1=primary/select, 2=set_dir, 3=rescan */
    int xbox_count;
    int mcc_count;
    int workshop_is_manual;
    char mode_label[32];
    char workshop_dir[512];
    char mcc_game_dir[512];
    char stage_banner[256];
    int stage_ok;
    struct s_mcc_v13_probe_report probe;
    int probe_valid;
};

/* Open the authentic Select Map -> XBOX | MCC picker for a given mode.
 * ctx_buf (<= 64 bytes) is copied by value and passed back to open_native_cb
 * on the game thread if the user selects the native Xbox 360 selector. */
void faber_map_picker_open(
    int is_odst,
    int mode,
    const char *mode_label,
    fb_open_native_map_fn open_native_cb,
    const void *ctx_buf,
    size_t ctx_size);

/* Pump deferred game-thread actions (native Xbox selector open & Win32 folder picker). */
void faber_map_picker_pump_game_thread(void);

/* Snapshot state & entries for rendering. */
void faber_map_picker_get_view(struct fb_map_picker_view *out);
const struct s_mcc_map_entry *faber_map_picker_get_xbox_entry(int idx);
const struct s_mcc_map_entry *faber_map_picker_get_mcc_entry(int idx);

#ifdef __cplusplus
}
#endif

#endif /* PORT_FABER_MAP_PICKER_H */
