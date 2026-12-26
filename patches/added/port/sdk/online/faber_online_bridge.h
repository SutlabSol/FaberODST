/*
 * FABER_ONLINE_BRIDGE.H
 *
 * Host-side FaberOnline integration seam for Halo 3 (faberh3) and Halo 3: ODST (faberodst).
 * Communicates strictly over process boundary, env vars, suite_hubs.ini, faberce_cosmetics.txt,
 * Local\FaberOnline_VoiceTalkers_v1 shared memory, FaberOnlineLite64.dll (frozen ABI 1U),
 * and signed WinHTTP HTTPS requests to halostats.cc.
 */
#ifndef PORT_ONLINE_FABER_ONLINE_BRIDGE_H
#define PORT_ONLINE_FABER_ONLINE_BRIDGE_H

#include "../runtime/port_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FB_MAX_ONLINE_LOBBIES 64
#define FB_MAX_LAN_LOBBIES    25
#define FB_MAX_VOICE_TALKERS  8

struct fb_voice_talker {
    char gamertag[40];
    float level;
};

struct fb_online_lobby {
    char lobby_id[64];
    char host_gamertag[40];
    char title[76];
    char map_name[44];
    char gametype[32];
    char lobby_code[180];
    char nat_mode[16];
    char difficulty[24];
    int players;
    int max_players;
    int mythic_dlc;
    int is_dedicated;
    int is_locked;
    int ping_ms;
    char region[12];
    char source[32];
    char rules[96];
};

struct fb_lan_entry {
    int squad_index;
    char host[40];
    char title[76];
    char map_name[44];
    char gametype[32];
    int players;
    int max_players;
    int is_locked;
};

struct fb_browser_view {
    int active;
    int is_odst;
    int mode_idx;
    int sort_col;
    int sort_asc;
    int selected_row;
    int scroll_top;
    int filters_open;
    int filters_cursor;
    int paste_open;
    int filter_hide_full;
    int filter_hide_empty;
    int filter_hide_locked;
    int filter_dedicated_only;
    int public_host;
    int fetching;
    int hover_tab;
    int hover_col;
    int hover_row;
    int hover_btn;
    char paste_buf[180];
    char notice[128];
    unsigned long notice_ms;
    int lan_count;
    struct fb_lan_entry lan_entries[FB_MAX_LAN_LOBBIES];
};

struct fb_emblem_state {
    int fg;
    int bg;
    int secondary_layer;
    int primary_color;
    int secondary_color;
    int background_color;
    int nameplate;
};

struct fb_h3_armor_state {
    int species;        /* 0=Spartan, 1=Elite */
    int helmet;         /* index into H3 mulg table */
    int chest;
    int left_shoulder;
    int right_shoulder;
    int primary_color;  /* 0..31 */
    int secondary_color;/* 0..31 */
};

struct fb_odst_armor_state {
    int character_idx;  /* 0=Rookie, 1=Buck, 2=Dare, 3=Dutch, 4=Mickey, 5=Romeo, 6=Johnson */
    int helmet_off;     /* 0=On, 1=Off */
    int primary_color;  /* 0..31 */
    int trim_color;     /* 0..31 */
    int visr_preset;    /* 0=Amber, 1=Cyan, 2=Crimson, 3=Emerald, 4=Silver */
};

/* Core lifecycle & overlay */
void PORT_MS_ABI faber_bridge_init(void);
void PORT_MS_ABI faber_bridge_shutdown(void);
void PORT_MS_ABI faber_bridge_tick(void);
int PORT_MS_ABI faber_bridge_open_overlay(void);
int PORT_MS_ABI faber_bridge_open_emblem_overlay(void);
void PORT_MS_ABI faber_bridge_on_achievement(unsigned int ach_id, const char *label, unsigned int gamerscore);
void PORT_MS_ABI faber_bridge_flush(void);

/* Universal identity & hot-reloaded cosmetics */
const char *PORT_MS_ABI faber_bridge_gamertag(void);
const char *PORT_MS_ABI faber_bridge_service_tag(void);
unsigned int PORT_MS_ABI faber_bridge_cosmetics_gen(void);
void PORT_MS_ABI faber_bridge_get_emblem(struct fb_emblem_state *out);
void PORT_MS_ABI faber_bridge_get_nameplate_prefs(int *out_enabled, int *out_corner);
void PORT_MS_ABI faber_bridge_set_nameplate_prefs(int enabled, int corner);
void PORT_MS_ABI faber_bridge_get_h3_armor(struct fb_h3_armor_state *out);
void PORT_MS_ABI faber_bridge_get_odst_armor(struct fb_odst_armor_state *out);
void PORT_MS_ABI faber_bridge_set_odst_visr_preset(int preset);
int PORT_MS_ABI faber_bridge_recon_unlocked(void);
void PORT_MS_ABI faber_bridge_get_rank_info(int *out_tour, int *out_rank, int *out_gamerscore, int *out_vidmasters);
int PORT_MS_ABI faber_bridge_get_cosmetics_cache_dir(char *out, unsigned int cap);
int PORT_MS_ABI faber_bridge_is_xbox360_pure(void);

/* Voice talking indicator IPC */
int PORT_MS_ABI faber_bridge_get_voice_talkers(struct fb_voice_talker *out, int max_n, int *out_party_active, int *out_mic_muted);

/* Online settings & sync status */
int PORT_MS_ABI faber_bridge_relay_mode(void);
void PORT_MS_ABI faber_bridge_set_relay_mode(int auto_relay);
int PORT_MS_ABI faber_bridge_public_host_enabled(void);
void PORT_MS_ABI faber_bridge_set_public_host(int enabled);
int PORT_MS_ABI faber_bridge_last_sync_ok(void);
const char *PORT_MS_ABI faber_bridge_last_sync_label(void);
void PORT_MS_ABI faber_bridge_force_sync(void);
void PORT_MS_ABI faber_bridge_set_last_match_synced(int ok, const char *summary);
int PORT_MS_ABI faber_bridge_last_match_synced(char *out_summary, unsigned int cap);

/* Match reporting (offline-queued if halostats.cc unreachable) & Rich Presence */
void PORT_MS_ABI faber_bridge_submit_match_json(const char *match_id, const char *json_body, const char *toast_text);
void PORT_MS_ABI faber_bridge_submit_stats_json(const char *json_stats_obj);
void PORT_MS_ABI faber_bridge_update_presence(const char *mode, const char *map_name, const char *gametype,
    int players, int max_players, const char *detail);

/* Online lobbies browser, public hosting & 1-click lobby code join */
void PORT_MS_ABI faber_bridge_fetch_lobbies_async(void);
int PORT_MS_ABI faber_bridge_get_lobbies(struct fb_online_lobby *out, int max_n);
int PORT_MS_ABI faber_bridge_join_lobby_code(const char *code, const char **out_err);
int PORT_MS_ABI faber_bridge_poll_pending_join(char *out_code, unsigned int cap);
void PORT_MS_ABI faber_bridge_host_public_heartbeat(const char *map_name, const char *gametype,
    int players, int max_players, int mythic_dlc, const char *difficulty);

/* Notification callback helper (implemented weakly or wired to guide_toast_post) */
void PORT_MS_ABI faber_bridge_notify(int kind, const char *title, const char *text, const char *detail);

/* ---- Native Blam UI Helpers (PC variant only; disabled in pure Xbox 360 mode) ---- */
struct fb_ach_entry {
    unsigned int ach_id;
    unsigned int image_id;
    char title[56];
    char category[20];
    char desc[128];
    int points;
    int unlocked;
    int is_vidmaster;
};

int PORT_MS_ABI faber_bridge_get_achievements(struct fb_ach_entry *out, int max_n,
    int *out_unlocked, int *out_gs, int *out_max_gs);
int PORT_MS_ABI faber_bridge_is_fetching_lobbies(void);
int PORT_MS_ABI faber_bridge_copy_lobby_code(char *out_msg, unsigned int cap);
int PORT_MS_ABI faber_bridge_join_clipboard_code(char *out_msg, unsigned int cap);

/* ---- OpenCE-Layout Native Server Browser API (PC variant only) ---- */
#define FB_MAX_BROWSER_ROWS   (FB_MAX_ONLINE_LOBBIES + FB_MAX_LAN_LOBBIES)
#define FB_BROWSER_VISIBLE_ROWS 11

struct fb_browser_row {
    int is_lan;
    int lan_squad_index;
    int is_dedicated;
    int is_locked;
    int players;
    int max_players;
    int ping_ms;
    int mythic_dlc;
    char title[76];
    char host[40];
    char map_name[44];
    char gametype[32];
    char nat_mode[16];
    char difficulty[24];
    char region[12];
    char source[32];
    char rules[96];
    char lobby_code[180];
};

void PORT_MS_ABI faber_native_browser_open(void);
void PORT_MS_ABI faber_native_browser_close(void);
int PORT_MS_ABI faber_native_browser_is_active(void);
void PORT_MS_ABI faber_native_browser_set_lan(const struct fb_lan_entry *entries, int count);
void PORT_MS_ABI faber_native_browser_get_view(struct fb_browser_view *out);
int PORT_MS_ABI faber_native_browser_get_rows(struct fb_browser_row *out, int max_n,
    int *out_total_players, int *out_dedi_count);
int PORT_MS_ABI faber_native_browser_poll_action(int *out_action, int *out_lan_squad);
void PORT_MS_ABI faber_native_browser_nav(int delta_row, int delta_mode);
void PORT_MS_ABI faber_native_browser_cmd(int cmd);
int PORT_MS_ABI faber_native_browser_key(unsigned int vk, unsigned int ch, int down);
int PORT_MS_ABI faber_native_browser_pointer(int kind, int button, float ax, float ay, int wheel);

/* ---- Full-Screen Native Achievements API (PC variant only) ---- */
#define FB_ACH_VISIBLE_ROWS 10

struct fb_ach_view {
    int active;
    int is_odst;
    int tab_idx;      /* 0=All, 1=Campaign, 2=Multiplayer/Firefight, 3=Vidmaster, 4=Unlocked, 5=Locked */
    int selected_row;
    int scroll_top;
    int hover_tab;
    int hover_row;
    int hover_btn;    /* 0=Back */
    int total_count;
    int unlocked_count;
    int gs;
    int max_gs;
    int vidmaster_count;
    int vidmaster_total;
    int recon_unlocked;
};

void PORT_MS_ABI faber_native_achievements_open(void);
void PORT_MS_ABI faber_native_achievements_close(void);
int PORT_MS_ABI faber_native_achievements_is_active(void);
void PORT_MS_ABI faber_native_achievements_get_view(struct fb_ach_view *out);
int PORT_MS_ABI faber_native_achievements_get_rows(struct fb_ach_entry *out, int max_n);
void PORT_MS_ABI faber_native_achievements_nav(int delta_row, int delta_tab);
int PORT_MS_ABI faber_native_achievements_key(unsigned int vk, unsigned int ch, int down);
int PORT_MS_ABI faber_native_achievements_pointer(int kind, int button, float ax, float ay, int wheel);

#ifdef __cplusplus
}
#endif

#endif /* PORT_ONLINE_FABER_ONLINE_BRIDGE_H */
