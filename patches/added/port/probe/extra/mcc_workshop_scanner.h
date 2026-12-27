#ifndef PORT_MCC_WORKSHOP_SCANNER_H
#define PORT_MCC_WORKSHOP_SCANNER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MCC_MAX_SCAN_ENTRIES 128

enum e_mcc_map_mode {
    k_mcc_mode_campaign = 0,
    k_mcc_mode_multiplayer = 1,
    k_mcc_mode_firefight = 2
};

struct s_mcc_map_entry {
    char title[128];
    char mod_title[128];
    char description[256];
    char map_path[512];
    char map_basename[96];
    char scenario_path[260];
    char workshop_id[32];
    char mod_dir[512];
    uint64_t file_size_bytes;
    int mode;
    int is_workshop;
    int inherit_shared_from_mcc;
};

struct s_mcc_dirs {
    char workshop_dir[512];
    char mcc_game_dir[512];
    char xbox_maps_dir[512];
    char saves_dir[512];
    int workshop_is_manual;
};

/* Resolve Workshop (976730), MCC game dir, and Xbox maps dir.
 * Priority: <saves_dir>\faber_workshop.ini -> HALO_FABER_WORKSHOP_DIR -> Steam libraryfolders.vdf */
void mcc_workshop_resolve_dirs(const char *engine_name, struct s_mcc_dirs *out_dirs);

/* Open native Win32 folder picker, save override to <saves_dir>\faber_workshop.ini. Returns 1 if chosen. */
int mcc_workshop_pick_and_save_override_dir(const char *saves_dir, char *out_path, size_t cap);

/* Asynchronous STA-thread Win32 folder picker for non-blocking in-game UI.
 * poll() returns: 0 = idle or still open, 1 = picked & saved to faber_workshop.ini, -1 = cancelled/failed. */
void mcc_workshop_pick_dir_begin(const char *saves_dir);
int mcc_workshop_pick_dir_poll(char *out_path, size_t cap);
int mcc_workshop_pick_dir_is_busy(void);

/* Clear manual override in <saves_dir>\faber_workshop.ini and revert to auto-detect. */
void mcc_workshop_clear_override_dir(const char *saves_dir);

/* Scan Steam Workshop (and optional manual mods folder) + retail MCC maps strictly filtered by
 * engine_name ("Halo3" or "Halo3ODST") and filter_mode (Campaign / Multiplayer / Firefight). */
int mcc_workshop_scan(
    const char *engine_name,
    int filter_mode,
    const struct s_mcc_dirs *dirs,
    struct s_mcc_map_entry *out_entries,
    int max_entries);

/* Scan installed Xbox 360 v11 .map files strictly filtered by mode. */
int mcc_xbox_scan_installed_maps(
    int filter_mode,
    const struct s_mcc_dirs *dirs,
    struct s_mcc_map_entry *out_entries,
    int max_entries);

/* Format byte size compactly (e.g. "1.37 GB", "144.8 MB"). */
void mcc_format_size(uint64_t bytes, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* PORT_MCC_WORKSHOP_SCANNER_H */
