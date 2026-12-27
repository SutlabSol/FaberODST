/*
 * FABER_ONLINE_BRIDGE_WINDOWS.C
 *
 * Pure Windows host-side FaberOnline bridge for Halo 3 (faberh3) & Halo 3: ODST (faberodst).
 * Zero <windows.h> / import-lib dependencies: uses PORT_HOST_IMPORT (kernel32.dll)
 * and runtime LoadLibraryA / GetProcAddress for FaberOnlineLite64.dll, winhttp.dll, bcrypt.dll.
 */
#include "faber_online_bridge.h"
#include "faber_lite_loader.h"
#include "invite.h"
#include "lan.h"
#include "../runtime/port_config.h"
#include "../input/kbm_bindings.h"
#include "../xam/clipboard.h"
#include "../xam/guide.h"
#include "../xam/guide_ingame.h"
#include "../kernel/win32_host.h"

#ifndef FABER_DEFAULT_GAME_ID
#define FABER_DEFAULT_GAME_ID "faberodst"
#endif
#ifndef FABER_APP_VERSION
#define FABER_APP_VERSION "0.8.0"
#endif

#define FB_MAX_PATH 512
#define FB_EVENT_MODIFY_STATE 0x0002u
#define FB_INVALID_ATTR 0xFFFFFFFFu
#define FB_LOAD_WITH_ALTERED_SEARCH_PATH 0x00000008u
#define FB_GENERIC_READ 0x80000000u
#define FB_GENERIC_WRITE 0x40000000u
#define FB_FILE_APPEND_DATA 0x0004u
#define FB_FILE_SHARE_READ 0x00000001u
#define FB_FILE_SHARE_WRITE 0x00000002u
#define FB_OPEN_EXISTING 3u
#define FB_OPEN_ALWAYS 4u
#define FB_CREATE_ALWAYS 2u
#define FB_FILE_ATTRIBUTE_NORMAL 0x00000080u
#define FB_FILE_MAP_READ 0x0004u
#define FB_INVALID_HANDLE ((void *)(__INTPTR_TYPE__)-1)

#define FB_CP_UTF8 65001u
#define FB_WINHTTP_ACCESS_TYPE_DEFAULT_PROXY 0u
#define FB_WINHTTP_FLAG_SECURE 0x00800000u
#define FB_WINHTTP_ADDREQ_ADD 0x20000000u
#define FB_WINHTTP_ADDREQ_REPLACE 0x80000000u
#define FB_WINHTTP_QUERY_STATUS_CODE 19u
#define FB_WINHTTP_QUERY_FLAG_NUMBER 0x20000000u
#define FB_BCRYPT_HMAC_FLAG 0x00000008u

typedef struct {
    unsigned long dwLowDateTime;
    unsigned long dwHighDateTime;
} fb_filetime;

#pragma pack(push, 4)
typedef struct {
    unsigned int magic;
    unsigned int version;
    unsigned int seq;
    unsigned int updated_tick_ms;
    unsigned int party_active;
    unsigned int mic_muted;
    unsigned int talker_count;
    struct {
        char gamertag[40];
        float level;
    } talkers[8];
} fb_voice_ipc_block;
#pragma pack(pop)

PORT_HOST_IMPORT(void *, LoadLibraryA, 4, (const char *name));
PORT_HOST_IMPORT(void *, LoadLibraryExA, 12, (const char *name, void *file, unsigned long flags));
PORT_HOST_IMPORT(void *, GetProcAddress, 8, (void *module, const char *name));
PORT_HOST_IMPORT(int, FreeLibrary, 4, (void *module));
PORT_HOST_IMPORT(unsigned long, GetEnvironmentVariableA, 12, (const char *name, char *buf, unsigned long size));
PORT_HOST_IMPORT(unsigned long, GetFileAttributesA, 4, (const char *path));
PORT_HOST_IMPORT(int, GetFileTime, 16, (void *h, fb_filetime *ct, fb_filetime *at, fb_filetime *wt));
PORT_HOST_IMPORT(unsigned long, GetModuleFileNameA, 12, (void *mod, char *buf, unsigned long size));
PORT_HOST_IMPORT(unsigned long, GetTickCount, 0, (void));
PORT_HOST_IMPORT(void *, OpenEventA, 12, (unsigned long access, int inherit, const char *name));
PORT_HOST_IMPORT(int, SetEvent, 4, (void *ev));
PORT_HOST_IMPORT(int, CloseHandle, 4, (void *h));
PORT_HOST_IMPORT(void *, OpenFileMappingA, 12, (unsigned long access, int inherit, const char *name));
PORT_HOST_IMPORT(void *, MapViewOfFile, 20, (void *h, unsigned long access, unsigned long off_hi, unsigned long off_lo, __SIZE_TYPE__ bytes));
PORT_HOST_IMPORT(int, UnmapViewOfFile, 4, (const void *ptr));
PORT_HOST_IMPORT(void *, CreateThread, 24,
    (void *sec, __SIZE_TYPE__ stack, unsigned long(__stdcall *start)(void *), void *param,
        unsigned long flags, unsigned long *tid));
PORT_HOST_IMPORT(void *, CreateFileA, 28,
    (const char *name, unsigned long access, unsigned long share, void *sec, unsigned long disp,
        unsigned long flags, void *tmpl));
PORT_HOST_IMPORT(int, ReadFile, 20, (void *h, void *buf, unsigned long len, unsigned long *out_n, void *ov));
PORT_HOST_IMPORT(int, WriteFile, 20, (void *h, const void *buf, unsigned long len, unsigned long *out_n, void *ov));
PORT_HOST_IMPORT(int, DeleteFileA, 4, (const char *path));
PORT_HOST_IMPORT(int, MultiByteToWideChar, 24,
    (unsigned int cp, unsigned long flags, const char *src, int src_len, unsigned short *dst, int dst_len));
PORT_HOST_IMPORT(void, AcquireSRWLockExclusive, 4, (void **lock));
PORT_HOST_IMPORT(void, ReleaseSRWLockExclusive, 4, (void **lock));

__declspec(dllimport) long long __cdecl _time64(long long *timer);
__declspec(dllimport) int __cdecl atoi(const char *s);

typedef struct {
    unsigned long dwStructSize;
    unsigned short *lpszScheme;
    unsigned long dwSchemeLength;
    int nScheme;
    unsigned short *lpszHostName;
    unsigned long dwHostNameLength;
    unsigned short nPort;
    unsigned short *lpszUserName;
    unsigned long dwUserNameLength;
    unsigned short *lpszPassword;
    unsigned long dwPasswordLength;
    unsigned short *lpszUrlPath;
    unsigned long dwUrlPathLength;
    unsigned short *lpszExtraInfo;
    unsigned long dwExtraInfoLength;
} fb_url_components;

typedef struct {
    unsigned int xuid_ach_id;
    const char *key;
    const char *match;
    unsigned int points;
} fb_ach_def;

/* Halo 3 catalog: 49 retail Xbox 360 base SPA achievements (1,000G) + 4 Vidmasters (0G) */
static const fb_ach_def k_h3_achs[] = {
    { 0x06, "h3_sierra", "landfall", 20 },
    { 0x07, "h3_crows_nest", "holdout", 20 },
    { 0x08, "h3_tsavo", "the road", 20 },
    { 0x09, "h3_storm", "assault", 30 },
    { 0x0A, "h3_floodgate", "cleansing", 30 },
    { 0x0B, "h3_ark", "refuge", 30 },
    { 0x0C, "h3_covenant", "last stand", 40 },
    { 0x0D, "h3_cortana", "the key", 40 },
    { 0x0E, "h3_halo", "return", 50 },
    { 0x10, "h3_normal", "campaign complete:  normal", 125 },
    { 0x11, "h3_heroic", "campaign complete:  heroic", 125 },
    { 0x12, "h3_legendary", "campaign complete:  legendary", 125 },
    { 0x13, "h3_skull_iron", "iron", 10 },
    { 0x14, "h3_skull_black_eye", "black eye", 10 },
    { 0x15, "h3_skull_tough_luck", "tough luck", 10 },
    { 0x16, "h3_skull_catch", "catch", 10 },
    { 0x17, "h3_skull_fog", "fog", 10 },
    { 0x18, "h3_skull_famine", "famine", 10 },
    { 0x19, "h3_skull_thunderstorm", "thunderstorm", 10 },
    { 0x1A, "h3_skull_tilt", "tilt", 10 },
    { 0x1B, "h3_skull_mythic", "mythic", 10 },
    { 0x1F, "h3_graduate", "graduate", 10 },
    { 0x20, "h3_unsc_spartan", "unsc spartan", 15 },
    { 0x21, "h3_skill_40", "spartan officer", 25 },
    { 0x22, "h3_two_for_one", "two for one", 5 },
    { 0x23, "h3_too_close", "too close to the sun", 5 },
    { 0x24, "h3_triple_kill", "triple kill", 5 },
    { 0x25, "h3_overkill", "overkill", 5 },
    { 0x26, "h3_lee_r_wilson", "lee r wilson", 5 },
    { 0x28, "h3_some_chop", "some chop", 5 },
    { 0x2A, "h3_killing_frenzy", "killing frenzy", 5 },
    { 0x2B, "h3_steppin_razor", "steppin", 5 },
    { 0x2C, "h3_mongoose_mowdown", "mongoose mowdown", 5 },
    { 0x2D, "h3_up_close", "up close and personal", 5 },
    { 0x2E, "h3_pink_mist", "fear the pink mist", 5 },
    { 0x30, "h3_headshot_honcho", "headshot honcho", 5 },
    { 0x31, "h3_used_car", "used car salesman", 5 },
    { 0x33, "h3_marathon_man", "marathon man", 40 },
    { 0x34, "h3_mvp", "mvp", 5 },
    { 0x35, "h3_next_time", "maybe next time", 5 },
    { 0x36, "h3_meta_guerilla", "guerilla", 10 },
    { 0x37, "h3_meta_demon", "demon", 10 },
    { 0x38, "h3_meta_cavalier", "cavalier", 10 },
    { 0x39, "h3_meta_askar", "askar", 10 },
    { 0x3A, "h3_meta_exterminator", "exterminator", 10 },
    { 0x3B, "h3_meta_ranger", "ranger", 10 },
    { 0x3C, "h3_meta_vanguard", "vanguard", 10 },
    { 0x3D, "h3_meta_orpheus", "orpheus", 10 },
    { 0x3E, "h3_meta_reclaimer", "reclaimer", 10 },
    { 0x56, "h3_vid_lightswitch", "lightswitch", 0 },
    { 0x57, "h3_vid_seven", "7 on the 7th", 0 },
    { 0x58, "h3_vid_annual", "annual", 0 },
    { 0x59, "h3_vid_brainpan", "brainpan", 0 },
};

/* ODST catalog: all 47 retail Xbox 360 SPA achievements (0x3F..0x6D, exactly 1,000G) */
static const fb_ach_def k_odst_achs[] = {
    { 0x3F, "odst_heal_up", "heal up", 5 },
    { 0x40, "odst_tourist", "tourist", 5 },
    { 0x41, "odst_dark_times", "dark times", 5 },
    { 0x42, "odst_boom_headshot", "boom, headshot", 5 },
    { 0x43, "odst_stunning", "stunning", 5 },
    { 0x44, "odst_ewww_sticky", "ewww, sticky", 5 },
    { 0x45, "odst_my_clothes", "my clothes", 5 },
    { 0x46, "odst_pink_deadly", "pink and deadly", 5 },
    { 0x47, "odst_trading_down", "trading down", 5 },
    { 0x48, "odst_headcase", "headcase", 5 },
    { 0x49, "odst_tayari", "tayari plaza", 30 },
    { 0x4A, "odst_uplift", "uplift reserve", 30 },
    { 0x4B, "odst_kizingo", "kizingo boulevard", 30 },
    { 0x4C, "odst_alpha", "oni alpha site", 30 },
    { 0x4D, "odst_nmpd", "nmpd hq", 30 },
    { 0x4E, "odst_kikowani", "kikowani station", 30 },
    { 0x4F, "odst_data_hive", "data hive", 50 },
    { 0x50, "odst_coastal", "coastal highway", 50 },
    { 0x51, "odst_normal", "campaign complete: normal", 100 },
    { 0x52, "odst_heroic", "campaign complete: heroic", 100 },
    { 0x53, "odst_legendary", "campaign complete: legendary", 100 },
    { 0x54, "odst_junior_detective", "junior detective", 10 },
    { 0x55, "odst_gumshoe", "gumshoe", 10 },
    { 0x56, "odst_super_sleuth", "super sleuth", 10 },
    { 0x57, "odst_wraith_killer", "wraith killer", 5 },
    { 0x58, "odst_both_tubes", "both tubes", 5 },
    { 0x59, "odst_laser_blaster", "laser blaster", 5 },
    { 0x5A, "odst_dome_inspector", "dome inspector", 5 },
    { 0x5B, "odst_i_like_fire", "i like fire", 5 },
    { 0x5C, "odst_good_samaritan", "good samaritan", 20 },
    { 0x5D, "odst_naughty", "naughty naughty", 5 },
    { 0x5E, "odst_listener", "listener", 5 },
    { 0x5F, "odst_tuned_in", "tuned in", 15 },
    { 0x60, "odst_all_ears", "all ears", 30 },
    { 0x61, "odst_audiophile", "audiophile", 75 },
    { 0x62, "odst_be_like_marty", "be like marty", 10 },
    { 0x63, "odst_ff_crater", "firefight: crater", 10 },
    { 0x64, "odst_ff_lost", "firefight: lost platoon", 10 },
    { 0x65, "odst_ff_rally", "firefight: rally point", 10 },
    { 0x66, "odst_ff_security", "firefight: security zone", 10 },
    { 0x67, "odst_ff_alpha", "firefight: alpha site", 10 },
    { 0x68, "odst_ff_windward", "firefight: windward", 10 },
    { 0x69, "odst_ff_chasm", "firefight: chasm ten", 10 },
    { 0x6A, "odst_ff_last_exit", "firefight: last exit", 10 },
    { 0x6B, "odst_vid_classic", "classic", 25 },
    { 0x6C, "odst_vid_endure", "endure", 25 },
    { 0x6D, "odst_vid_deja_vu", "deja vu", 25 },
};

static struct {
    volatile long init_state;
    volatile long sync_inflight;
    volatile long lobbies_inflight;
    volatile long post_inflight;
    volatile long invites_inflight;
    void *lock;
    int hub_managed;
    int is_odst;
    char game_id[24];
    char gamertag[40];
    char service_tag[8];
    char player_id[32];
    char stats_key[48];
    char api_url[256];
    char saves_dir[FB_MAX_PATH];
    char hubs_file[FB_MAX_PATH];
    char cosmetics_file[FB_MAX_PATH];
    char cache_dir[FB_MAX_PATH];
    char progress_file[FB_MAX_PATH];
    char pending_file[FB_MAX_PATH];
    char presence_file[FB_MAX_PATH];
    char pending_join_code[180];
    char relay_addr[128];

    unsigned int cosmetics_gen;
    unsigned long last_mtime_poll_ms;
    unsigned long last_queue_poll_ms;
    unsigned long last_invite_poll_ms;
    unsigned long last_host_hb_ms;
    unsigned long last_seen_invite_id;
    fb_filetime cos_mtime;
    fb_filetime hub_mtime;

    struct fb_emblem_state emblem;
    int nameplate_enabled;
    int nameplate_corner;
    int pure_x360_mode;
    int env_nameplate_disabled;
    struct fb_h3_armor_state h3_armor;
    struct fb_odst_armor_state odst_armor;
    int vidmasters_done;
    int recon_unlocked;
    int combined_gamerscore;
    int game_gamerscore;
    int relay_auto;
    int public_host;
    int last_sync_ok;
    char last_sync_label[48];
    int has_match_synced;
    char last_match_summary[96];

    struct fb_online_lobby lobbies[FB_MAX_ONLINE_LOBBIES];
    int lobby_count;

    unsigned char unlocked[64];
    unsigned int spa_unlocked_ids[64];
    int spa_unlocked_count;
    int spa_gamerscore;
    int spa_backfilled;
    unsigned long last_spa_poll_ms;
    void *lite_dll;
    const struct fl_api_v1 *lite_api;
} g_fb;

static void fb_ach_refresh_spa(int sync_if_changed);

static int fb_record_spa_id_locked(unsigned int ach_id)
{
    int i;
    if (ach_id == 0) return 0;
    for (i = 0; i < g_fb.spa_unlocked_count; i++) {
        if (g_fb.spa_unlocked_ids[i] == ach_id) return 0;
    }
    if (g_fb.spa_unlocked_count < 64) {
        g_fb.spa_unlocked_ids[g_fb.spa_unlocked_count++] = ach_id;
        return 1;
    }
    return 0;
}

static __SIZE_TYPE__ fb_strlen(const char *s)
{
    __SIZE_TYPE__ n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static void fb_copy(char *dst, __SIZE_TYPE__ cap, const char *src)
{
    __SIZE_TYPE__ i = 0;
    if (!dst || cap == 0) return;
    if (src) {
        while (i + 1 < cap && src[i]) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}

static void fb_append(char *dst, __SIZE_TYPE__ cap, const char *src)
{
    __SIZE_TYPE__ n, i = 0;
    if (!dst || !src || cap == 0) return;
    n = fb_strlen(dst);
    while (n + 1 < cap && src[i]) dst[n++] = src[i++];
    dst[n] = 0;
}

static void fb_append_uint(char *dst, __SIZE_TYPE__ cap, unsigned long val)
{
    char rev[24];
    unsigned int ri = 0;
    __SIZE_TYPE__ n;
    if (!dst || cap == 0) return;
    if (val == 0) { fb_append(dst, cap, "0"); return; }
    while (val > 0 && ri < sizeof(rev)) {
        rev[ri++] = (char)('0' + (val % 10ul));
        val /= 10ul;
    }
    n = fb_strlen(dst);
    while (ri > 0 && n + 1 < cap) dst[n++] = rev[--ri];
    dst[n] = 0;
}

static char fb_lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static int fb_streq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == 0 && *b == 0;
}

static int fb_streq_i(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b && fb_lower(*a) == fb_lower(*b)) { a++; b++; }
    return *a == 0 && *b == 0;
}

static int fb_startswith(const char *s, const char *prefix)
{
    __SIZE_TYPE__ i = 0;
    if (!s || !prefix) return 0;
    while (prefix[i]) { if (s[i] != prefix[i]) return 0; i++; }
    return 1;
}

static int fb_contains_i(const char *hay, const char *needle)
{
    __SIZE_TYPE__ i, j;
    if (!hay || !needle || !needle[0]) return 0;
    for (i = 0; hay[i]; i++) {
        j = 0;
        while (needle[j] && hay[i + j] && fb_lower(hay[i + j]) == fb_lower(needle[j])) j++;
        if (needle[j] == 0) return 1;
    }
    return 0;
}

static int fb_env(const char *name, char *out, unsigned long cap)
{
    unsigned long n;
    if (!out || cap == 0) return 0;
    out[0] = 0;
    n = host_GetEnvironmentVariableA(name, out, cap);
    return (n > 0 && n < cap) ? 1 : 0;
}

static void fb_trim_crlf(char *s)
{
    __SIZE_TYPE__ n = fb_strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
}

static int fb_read_file_text(const char *path, char *out, unsigned long cap)
{
    void *h;
    unsigned long got = 0;
    if (!path || !path[0] || !out || cap < 2) return 0;
    h = host_CreateFileA(path, FB_GENERIC_READ, FB_FILE_SHARE_READ | FB_FILE_SHARE_WRITE, 0, FB_OPEN_EXISTING, FB_FILE_ATTRIBUTE_NORMAL, 0);
    if (h == FB_INVALID_HANDLE) return 0;
    out[0] = 0;
    host_ReadFile(h, out, cap - 1, &got, 0);
    host_CloseHandle(h);
    out[got] = 0;
    return got > 0;
}

static int fb_write_file_text(const char *path, const char *text)
{
    void *h;
    unsigned long len, written = 0;
    if (!path || !path[0] || !text) return 0;
    h = host_CreateFileA(path, FB_GENERIC_WRITE, 0, 0, FB_CREATE_ALWAYS, FB_FILE_ATTRIBUTE_NORMAL, 0);
    if (h == FB_INVALID_HANDLE) return 0;
    len = (unsigned long)fb_strlen(text);
    host_WriteFile(h, text, len, &written, 0);
    host_CloseHandle(h);
    return written == len;
}

static int fb_append_file_line(const char *path, const char *line)
{
    void *h;
    unsigned long len, written = 0;
    if (!path || !path[0] || !line) return 0;
    h = host_CreateFileA(path, FB_FILE_APPEND_DATA, FB_FILE_SHARE_READ, 0, FB_OPEN_ALWAYS, FB_FILE_ATTRIBUTE_NORMAL, 0);
    if (h == FB_INVALID_HANDLE) return 0;
    len = (unsigned long)fb_strlen(line);
    host_WriteFile(h, line, len, &written, 0);
    host_WriteFile(h, "\n", 1, &written, 0);
    host_CloseHandle(h);
    return 1;
}

static int fb_get_mtime(const char *path, fb_filetime *out)
{
    void *h;
    int ok = 0;
    out->dwLowDateTime = 0;
    out->dwHighDateTime = 0;
    if (!path || !path[0]) return 0;
    h = host_CreateFileA(path, FB_GENERIC_READ, FB_FILE_SHARE_READ | FB_FILE_SHARE_WRITE, 0, FB_OPEN_EXISTING, FB_FILE_ATTRIBUTE_NORMAL, 0);
    if (h == FB_INVALID_HANDLE) return 0;
    ok = host_GetFileTime(h, 0, 0, out);
    host_CloseHandle(h);
    return ok;
}

static int fb_mtime_changed(const fb_filetime *a, const fb_filetime *b)
{
    return (a->dwLowDateTime != b->dwLowDateTime || a->dwHighDateTime != b->dwHighDateTime);
}

static void fb_bytes_to_hex(const unsigned char *in, unsigned int n, char *out)
{
    static const char hx[] = "0123456789abcdef";
    unsigned int i;
    for (i = 0; i < n; i++) {
        out[i * 2] = hx[(in[i] >> 4) & 0xF];
        out[i * 2 + 1] = hx[in[i] & 0xF];
    }
    out[n * 2] = 0;
}

static int fb_pid_digits(const char *pid)
{
    __SIZE_TYPE__ i = 0;
    if (!pid || !pid[0]) return 0;
    for (; pid[i]; i++) {
        if (pid[i] < '0' || pid[i] > '9' || i >= 16) return 0;
    }
    return 1;
}

static int fb_parse_int(const char **pp)
{
    const char *p = *pp;
    int neg = 0, v = 0;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '-') { neg = 1; p++; }
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; }
    *pp = p;
    return neg ? -v : v;
}

static int fb_map_hex_color(const char *hex)
{
    /* Nearest match to Halo 3 / ODST 32-color palette indices (approximate classic mapping) */
    if (!hex || hex[0] != '#') return 0;
    if (fb_streq_i(hex, "#475569")) return 0;  /* Steel */
    if (fb_streq_i(hex, "#0f172a")) return 0;  /* Charcoal/Steel */
    if (fb_streq_i(hex, "#e2e8f0")) return 1;  /* Silver/White */
    if (fb_streq_i(hex, "#dc2626")) return 2;  /* Crimson/Red */
    if (fb_streq_i(hex, "#d97706")) return 5;  /* Amber/Orange */
    if (fb_streq_i(hex, "#f5b041") || fb_streq_i(hex, "#f5c430")) return 6; /* Gold */
    if (fb_streq_i(hex, "#4d7c0f")) return 10; /* Olive/Sage */
    if (fb_streq_i(hex, "#38bdf8")) return 15; /* Cyan/Teal */
    if (fb_streq_i(hex, "#2563eb")) return 18; /* Cobalt/Blue */
    if (fb_streq_i(hex, "#7c3aed")) return 22; /* Violet */
    return 0;
}

static int fb_map_h3_helmet(const char *name)
{
    if (!name) return 0;
    if (fb_streq_i(name, "Mark VI")) return 0;
    if (fb_streq_i(name, "CQB")) return 1;
    if (fb_streq_i(name, "EVA")) return 2;
    if (fb_streq_i(name, "Recon")) return 3;
    if (fb_streq_i(name, "EOD")) return 4;
    if (fb_streq_i(name, "Hayabusa")) return 5;
    if (fb_streq_i(name, "Rogue")) return 6;
    if (fb_streq_i(name, "Security")) return 7;
    if (fb_streq_i(name, "ODST")) return 8;
    return 0;
}

static int fb_map_h3_chest(const char *name)
{
    if (!name) return 0;
    if (fb_streq_i(name, "Mark VI")) return 0;
    if (fb_streq_i(name, "CQB")) return 1;
    if (fb_streq_i(name, "EVA")) return 2;
    if (fb_streq_i(name, "Recon")) return 3;
    if (fb_streq_i(name, "Hayabusa")) return 4;
    if (fb_streq_i(name, "EOD")) return 5;
    if (fb_streq_i(name, "Scout")) return 6;
    if (fb_streq_i(name, "Katana")) return 7;
    return 0;
}

static int fb_map_h3_shoulder(const char *name)
{
    if (!name) return 0;
    if (fb_streq_i(name, "Mark VI")) return 0;
    if (fb_streq_i(name, "CQB")) return 1;
    if (fb_streq_i(name, "EVA")) return 2;
    if (fb_streq_i(name, "Recon")) return 3;
    if (fb_streq_i(name, "Hayabusa")) return 4;
    if (fb_streq_i(name, "Security")) return 5;
    return 0;
}

static int fb_map_odst_char(const char *name)
{
    if (!name) return 0;
    if (fb_contains_i(name, "buck")) return 1;
    if (fb_contains_i(name, "dare")) return 2;
    if (fb_contains_i(name, "dutch")) return 3;
    if (fb_contains_i(name, "mickey")) return 4;
    if (fb_contains_i(name, "romeo")) return 5;
    if (fb_contains_i(name, "johnson")) return 6;
    return 0;
}

static int fb_map_visr_preset(const char *name)
{
    if (!name) return 0;
    if (fb_contains_i(name, "cyan")) return 1;
    if (fb_contains_i(name, "crimson") || fb_contains_i(name, "red")) return 2;
    if (fb_contains_i(name, "emerald") || fb_contains_i(name, "green")) return 3;
    if (fb_contains_i(name, "silver") || fb_contains_i(name, "white")) return 4;
    return 0;
}

static const char *fb_visr_name(int preset)
{
    switch (preset) {
    case 1: return "Tactical Cyan";
    case 2: return "Crimson";
    case 3: return "Emerald";
    case 4: return "Silver";
    default: return "Amber (Classic)";
    }
}

static const fb_ach_def *fb_catalog(unsigned int *out_count)
{
    if (g_fb.is_odst) {
        *out_count = (unsigned int)(sizeof(k_odst_achs) / sizeof(k_odst_achs[0]));
        return k_odst_achs;
    }
    *out_count = (unsigned int)(sizeof(k_h3_achs) / sizeof(k_h3_achs[0]));
    return k_h3_achs;
}

static void fb_calc_score_locked(unsigned int *out_score, unsigned int *out_count, unsigned int *out_total)
{
    unsigned int total = 0, i, score = 0, cnt = 0;
    const fb_ach_def *defs = fb_catalog(&total);
    for (i = 0; i < total && i < sizeof(g_fb.unlocked); i++) {
        if (g_fb.unlocked[i]) { score += defs[i].points; cnt++; }
    }
    *out_score = score;
    *out_count = cnt;
    *out_total = total;
}

static void fb_parse_cosmetics_locked(void)
{
    char buf[4096], line[256];
    const char *p;
    __SIZE_TYPE__ i;
    if (!g_fb.cosmetics_file[0] || !fb_read_file_text(g_fb.cosmetics_file, buf, sizeof(buf)))
        return;
    p = buf;
    while (*p) {
        i = 0;
        while (*p && *p != '\n' && i + 1 < sizeof(line)) line[i++] = *p++;
        if (*p == '\n') p++;
        line[i] = 0;
        fb_trim_crlf(line);
        if (fb_startswith(line, "EMBLEM:")) {
            const char *q = line + 7;
            g_fb.emblem.fg = fb_parse_int(&q); if (*q == ':') q++;
            g_fb.emblem.bg = fb_parse_int(&q); if (*q == ':') q++;
            g_fb.emblem.secondary_layer = fb_parse_int(&q); if (*q == ':') q++;
            g_fb.emblem.primary_color = fb_parse_int(&q); if (*q == ':') q++;
            g_fb.emblem.secondary_color = fb_parse_int(&q); if (*q == ':') q++;
            g_fb.emblem.background_color = fb_parse_int(&q); if (*q == ':') q++;
            g_fb.emblem.nameplate = fb_parse_int(&q);
        } else if (fb_startswith(line, "CLAN:") && line[5]) {
            fb_copy(g_fb.service_tag, sizeof(g_fb.service_tag), line + 5);
        } else if (fb_startswith(line, "NAMEPLATE_DISPLAY:")) {
            const char *q = line + 18;
            g_fb.nameplate_enabled = fb_parse_int(&q) ? 1 : 0;
        } else if (fb_startswith(line, "NAMEPLATE_CORNER:")) {
            const char *q = line + 17;
            int c = fb_parse_int(&q);
            g_fb.nameplate_corner = (c >= 0 && c <= 3) ? c : 0;
        }
    }
    fb_get_mtime(g_fb.cosmetics_file, &g_fb.cos_mtime);
    if (g_fb.pure_x360_mode || g_fb.env_nameplate_disabled)
        g_fb.nameplate_enabled = 0;
}

static void fb_parse_hubs_locked(void)
{
    char buf[8192], line[256], section[32];
    const char *p;
    __SIZE_TYPE__ i;
    if (!g_fb.hubs_file[0] || !fb_read_file_text(g_fb.hubs_file, buf, sizeof(buf)))
        return;
    section[0] = 0;
    p = buf;
    while (*p) {
        char *eq;
        i = 0;
        while (*p && *p != '\n' && i + 1 < sizeof(line)) line[i++] = *p++;
        if (*p == '\n') p++;
        line[i] = 0;
        fb_trim_crlf(line);
        if (!line[0] || line[0] == '#' || line[0] == ';') continue;
        if (line[0] == '[') {
            char *rb = line + 1;
            while (*rb && *rb != ']') rb++;
            *rb = 0;
            fb_copy(section, sizeof(section), line + 1);
            continue;
        }
        for (eq = line; *eq && *eq != '='; eq++) ;
        if (*eq != '=') continue;
        *eq++ = 0;
        if (fb_streq(section, "global")) {
            if (fb_streq(line, "service_tag") && eq[0]) fb_copy(g_fb.service_tag, sizeof(g_fb.service_tag), eq);
            else if (fb_streq(line, "combined_gamerscore")) g_fb.combined_gamerscore = atoi(eq);
            else if (fb_streq(line, "vidmasters_done")) g_fb.vidmasters_done = atoi(eq);
            else if (fb_streq(line, "recon_unlocked")) g_fb.recon_unlocked = atoi(eq) ? 1 : 0;
        } else if (fb_streq(section, "faberh3")) {
            if (fb_streq(line, "species")) g_fb.h3_armor.species = fb_streq_i(eq, "elite") ? 1 : 0;
            else if (fb_streq(line, "helmet")) g_fb.h3_armor.helmet = fb_map_h3_helmet(eq);
            else if (fb_streq(line, "chest")) g_fb.h3_armor.chest = fb_map_h3_chest(eq);
            else if (fb_streq(line, "left_shoulder")) g_fb.h3_armor.left_shoulder = fb_map_h3_shoulder(eq);
            else if (fb_streq(line, "right_shoulder")) g_fb.h3_armor.right_shoulder = fb_map_h3_shoulder(eq);
            else if (fb_streq(line, "primary")) g_fb.h3_armor.primary_color = fb_map_hex_color(eq);
            else if (fb_streq(line, "secondary")) g_fb.h3_armor.secondary_color = fb_map_hex_color(eq);
            else if (fb_streq(line, "gamerscore") && !g_fb.is_odst) g_fb.game_gamerscore = atoi(eq);
        } else if (fb_streq(section, "faberodst")) {
            if (fb_streq(line, "character")) g_fb.odst_armor.character_idx = fb_map_odst_char(eq);
            else if (fb_streq(line, "helmet")) g_fb.odst_armor.helmet_off = fb_streq_i(eq, "off") ? 1 : 0;
            else if (fb_streq(line, "primary")) g_fb.odst_armor.primary_color = fb_map_hex_color(eq);
            else if (fb_streq(line, "trim")) g_fb.odst_armor.trim_color = fb_map_hex_color(eq);
            else if (fb_streq(line, "visr_color")) g_fb.odst_armor.visr_preset = fb_map_visr_preset(eq);
            else if (fb_streq(line, "gamerscore") && g_fb.is_odst) g_fb.game_gamerscore = atoi(eq);
        }
    }
    fb_get_mtime(g_fb.hubs_file, &g_fb.hub_mtime);
}

static void fb_load_identity_and_hubs(void)
{
    char id_file[FB_MAX_PATH], local_app[FB_MAX_PATH], np_env[16], buf[4096];
    char *nl, *colon;
    __SIZE_TYPE__ i;

    fb_env("HALO_FABER_GAMERTAG", g_fb.gamertag, sizeof(g_fb.gamertag));
    fb_env("HALO_FABER_COSMETICS_FILE", g_fb.cosmetics_file, sizeof(g_fb.cosmetics_file));
    fb_env("HALO_FABER_HUBS_FILE", g_fb.hubs_file, sizeof(g_fb.hubs_file));
    fb_env("HALO_FABER_RELAY_ADDR", g_fb.relay_addr, sizeof(g_fb.relay_addr));
    fb_env("HALO_JOIN_INVITE", g_fb.pending_join_code, sizeof(g_fb.pending_join_code));
    if (!fb_env("HALO_FABER_API_URL", g_fb.api_url, sizeof(g_fb.api_url)))
        fb_copy(g_fb.api_url, sizeof(g_fb.api_url), "https://halostats.cc");
    if (!fb_env("HALO_FABER_COSMETICS_DIR", g_fb.cache_dir, sizeof(g_fb.cache_dir))) {
        if (fb_env("LOCALAPPDATA", local_app, sizeof(local_app))) {
            fb_copy(g_fb.cache_dir, sizeof(g_fb.cache_dir), local_app);
            fb_append(g_fb.cache_dir, sizeof(g_fb.cache_dir), "\\FaberOnline\\cosmetics_cache");
        }
    }
    if (fb_env("LOCALAPPDATA", local_app, sizeof(local_app))) {
        if (!g_fb.cosmetics_file[0]) {
            fb_copy(g_fb.cosmetics_file, sizeof(g_fb.cosmetics_file), local_app);
            fb_append(g_fb.cosmetics_file, sizeof(g_fb.cosmetics_file), "\\FaberOnline\\cosmetics.txt");
        }
    }
    fb_copy(g_fb.service_tag, sizeof(g_fb.service_tag), "FABR");
    g_fb.pure_x360_mode = 0;
    g_fb.env_nameplate_disabled = 0;
    if (fb_env("ODST_XBOX360_PURE", np_env, sizeof(np_env)) &&
        (fb_streq(np_env, "1") || fb_streq_i(np_env, "true")))
        g_fb.pure_x360_mode = 1;
    if (fb_env("HALO_XBOX360_MODE", np_env, sizeof(np_env)) &&
        (fb_streq(np_env, "1") || fb_streq_i(np_env, "true")))
        g_fb.pure_x360_mode = 1;
    g_fb.nameplate_enabled = 1;
    g_fb.nameplate_corner = 0;
    if (fb_env("HALO_NAMEPLATE_ENABLED", np_env, sizeof(np_env))) {
        if (fb_streq_i(np_env, "false") || fb_streq(np_env, "0")) {
            g_fb.env_nameplate_disabled = 1;
            g_fb.nameplate_enabled = 0;
        }
    }
    if (g_fb.pure_x360_mode)
        g_fb.nameplate_enabled = 0;
    g_fb.relay_auto = 1;
    fb_copy(g_fb.last_sync_label, sizeof(g_fb.last_sync_label), "Ready");

    if (fb_env("HALO_FABER_IDENTITY_FILE", id_file, sizeof(id_file)) && fb_read_file_text(id_file, buf, sizeof(buf))) {
        colon = 0;
        nl = buf;
        while (*nl && *nl != '\r' && *nl != '\n') {
            if (*nl == ':' && !colon) colon = nl;
            nl++;
        }
        *nl = 0;
        if (colon) {
            *colon = 0;
            fb_copy(g_fb.stats_key, sizeof(g_fb.stats_key), colon + 1);
            fb_trim_crlf(g_fb.stats_key);
        }
        fb_trim_crlf(buf);
        for (i = 0; buf[i] && i + 1 < sizeof(g_fb.player_id); i++) {
            char c = buf[i];
            if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            g_fb.player_id[i] = c;
        }
        g_fb.player_id[i] = 0;
    }

    if (fb_env("HALO_FABER_SAVES_DIR", g_fb.saves_dir, sizeof(g_fb.saves_dir)) ||
        fb_env(g_fb.is_odst ? "ODST_DATA" : "HALO3_DATA", g_fb.saves_dir, sizeof(g_fb.saves_dir))) {
        fb_copy(g_fb.progress_file, sizeof(g_fb.progress_file), g_fb.saves_dir);
        fb_append(g_fb.progress_file, sizeof(g_fb.progress_file), "\\");
        fb_append(g_fb.progress_file, sizeof(g_fb.progress_file), g_fb.game_id);
        fb_append(g_fb.progress_file, sizeof(g_fb.progress_file), "_progress.json");

        fb_copy(g_fb.pending_file, sizeof(g_fb.pending_file), g_fb.saves_dir);
        fb_append(g_fb.pending_file, sizeof(g_fb.pending_file), "\\pending_matches.jsonl");

        fb_copy(g_fb.presence_file, sizeof(g_fb.presence_file), g_fb.saves_dir);
        fb_append(g_fb.presence_file, sizeof(g_fb.presence_file), "\\faber_presence.txt");
    }

    fb_parse_cosmetics_locked();
    fb_parse_hubs_locked();
    g_fb.cosmetics_gen = 1;

    if (g_fb.progress_file[0] && fb_read_file_text(g_fb.progress_file, buf, sizeof(buf))) {
        unsigned int total = 0;
        const fb_ach_def *defs = fb_catalog(&total);
        const char *p;
        for (i = 0; i < total && i < sizeof(g_fb.unlocked); i++) {
            char needle[64];
            needle[0] = 0;
            fb_append(needle, sizeof(needle), "\"");
            fb_append(needle, sizeof(needle), defs[i].key);
            fb_append(needle, sizeof(needle), "\":true");
            if (fb_contains_i(buf, needle)) g_fb.unlocked[i] = 1;
        }
        p = buf;
        while (*p) {
            if (fb_startswith(p, "\"spa_gamerscore\":")) {
                const char *q = p + 17;
                int v = fb_parse_int(&q);
                if (v > g_fb.spa_gamerscore) g_fb.spa_gamerscore = v;
                if (v > g_fb.game_gamerscore) g_fb.game_gamerscore = v;
            } else if (fb_startswith(p, "\"spa_unlocked\":[")) {
                const char *q = p + 16;
                while (*q && *q != ']') {
                    while (*q == ' ' || *q == '\t' || *q == ',') q++;
                    if (*q >= '0' && *q <= '9') {
                        int id = fb_parse_int(&q);
                        if (id > 0) fb_record_spa_id_locked((unsigned int)id);
                    } else {
                        break;
                    }
                }
            }
            p++;
        }
    }
}

static void fb_save_local_cache_locked(void)
{
    static char json[4096];
    unsigned int score = 0, cnt = 0, total = 0, i, out_gs;
    const fb_ach_def *defs = fb_catalog(&total);
    int first = 1, k;

    fb_calc_score_locked(&score, &cnt, &total);
    out_gs = (unsigned int)g_fb.spa_gamerscore > score ? (unsigned int)g_fb.spa_gamerscore : score;
    if (out_gs > (unsigned int)g_fb.game_gamerscore) g_fb.game_gamerscore = (int)out_gs;
    if (g_fb.progress_file[0]) {
        json[0] = 0;
        fb_append(json, sizeof(json), "{\"gamerscore\":");
        fb_append_uint(json, sizeof(json), out_gs);
        fb_append(json, sizeof(json), ",\"spa_gamerscore\":");
        fb_append_uint(json, sizeof(json), (unsigned long)(g_fb.spa_gamerscore > 0 ? g_fb.spa_gamerscore : 0));
        fb_append(json, sizeof(json), ",\"spa_unlocked\":[");
        for (k = 0; k < g_fb.spa_unlocked_count; k++) {
            if (k > 0) fb_append(json, sizeof(json), ",");
            fb_append_uint(json, sizeof(json), (unsigned long)g_fb.spa_unlocked_ids[k]);
        }
        fb_append(json, sizeof(json), "],\"achievements\":{");
        for (i = 0; i < total && i < sizeof(g_fb.unlocked); i++) {
            if (!g_fb.unlocked[i]) continue;
            if (!first) fb_append(json, sizeof(json), ",");
            fb_append(json, sizeof(json), "\"");
            fb_append(json, sizeof(json), defs[i].key);
            fb_append(json, sizeof(json), "\":true");
            first = 0;
        }
        fb_append(json, sizeof(json), "}}");
        fb_write_file_text(g_fb.progress_file, json);
    }
}

static int fb_sha256_hex(const char *msg, const char *key, char out_hex[65])
{
    void *bcrypt;
    long(__stdcall *open_alg)(void **, const unsigned short *, const unsigned short *, unsigned long);
    long(__stdcall *close_alg)(void *, unsigned long);
    long(__stdcall *create_hash)(void *, void **, unsigned char *, unsigned long, unsigned char *, unsigned long, unsigned long);
    long(__stdcall *hash_data)(void *, unsigned char *, unsigned long, unsigned long);
    long(__stdcall *finish_hash)(void *, unsigned char *, unsigned long, unsigned long);
    long(__stdcall *destroy_hash)(void *);
    static const unsigned short k_sha256[] = { 'S', 'H', 'A', '2', '5', '6', 0 };
    void *alg = 0, *hash = 0;
    unsigned char digest[32];
    int ok = 0;

    out_hex[0] = 0;
    bcrypt = host_LoadLibraryA("bcrypt.dll");
    if (!bcrypt) return 0;
    open_alg = (long(__stdcall *)(void **, const unsigned short *, const unsigned short *, unsigned long))host_GetProcAddress(bcrypt, "BCryptOpenAlgorithmProvider");
    close_alg = (long(__stdcall *)(void *, unsigned long))host_GetProcAddress(bcrypt, "BCryptCloseAlgorithmProvider");
    create_hash = (long(__stdcall *)(void *, void **, unsigned char *, unsigned long, unsigned char *, unsigned long, unsigned long))host_GetProcAddress(bcrypt, "BCryptCreateHash");
    hash_data = (long(__stdcall *)(void *, unsigned char *, unsigned long, unsigned long))host_GetProcAddress(bcrypt, "BCryptHashData");
    finish_hash = (long(__stdcall *)(void *, unsigned char *, unsigned long, unsigned long))host_GetProcAddress(bcrypt, "BCryptFinishHash");
    destroy_hash = (long(__stdcall *)(void *))host_GetProcAddress(bcrypt, "BCryptDestroyHash");
    if (!open_alg || !close_alg || !create_hash || !hash_data || !finish_hash || !destroy_hash) return 0;
    if (open_alg(&alg, k_sha256, 0, key ? FB_BCRYPT_HMAC_FLAG : 0u) == 0) {
        if (create_hash(alg, &hash, 0, 0, (unsigned char *)key, key ? (unsigned long)fb_strlen(key) : 0u, 0) == 0) {
            if (hash_data(hash, (unsigned char *)msg, (unsigned long)fb_strlen(msg), 0) == 0 &&
                finish_hash(hash, digest, sizeof(digest), 0) == 0) {
                fb_bytes_to_hex(digest, 32, out_hex);
                ok = 1;
            }
            destroy_hash(hash);
        }
        close_alg(alg, 0);
    }
    return ok;
}

static int fb_http_req_url(const char *method_a, const char *full_url_a, const char *body_a,
    const char *hdrs_a, char *resp_out, unsigned long resp_cap, unsigned long *out_status)
{
    void *wh;
    int(__stdcall *crack)(const unsigned short *, unsigned long, unsigned long, fb_url_components *);
    void *(__stdcall *wh_open)(const unsigned short *, unsigned long, const unsigned short *, const unsigned short *, unsigned long);
    int(__stdcall *wh_timeouts)(void *, int, int, int, int);
    void *(__stdcall *wh_connect)(void *, const unsigned short *, unsigned short, unsigned long);
    void *(__stdcall *wh_open_req)(void *, const unsigned short *, const unsigned short *, const unsigned short *, const unsigned short *, const unsigned short **, unsigned long);
    int(__stdcall *wh_add_hdr)(void *, const unsigned short *, unsigned long, unsigned long);
    int(__stdcall *wh_send)(void *, const unsigned short *, unsigned long, void *, unsigned long, unsigned long, __UINTPTR_TYPE__);
    int(__stdcall *wh_recv)(void *, void *);
    int(__stdcall *wh_query_hdr)(void *, unsigned long, const unsigned short *, void *, unsigned long *, unsigned long *);
    int(__stdcall *wh_read)(void *, void *, unsigned long, unsigned long *);
    int(__stdcall *wh_close)(void *);

    unsigned short wurl[384], whost[128], wpath[256], whdrs[640], wmethod[16];
    static const unsigned short k_ua[] = { 'F', 'a', 'b', 'e', 'r', 'H', '3', 'O', 'D', 'S', 'T', '/', '0', '.', '7', '.', '0', 0 };
    fb_url_components uc;
    unsigned int i, wlen;
    unsigned long status = 0, st_sz = sizeof(status);
    void *ses = 0, *con = 0, *req = 0;
    int ok = 0;

    if (resp_out && resp_cap) resp_out[0] = 0;
    if (out_status) *out_status = 0;
    if (!full_url_a || !full_url_a[0]) return 0;

    wh = host_LoadLibraryA("winhttp.dll");
    if (!wh) return 0;
    crack = (int(__stdcall *)(const unsigned short *, unsigned long, unsigned long, fb_url_components *))host_GetProcAddress(wh, "WinHttpCrackUrl");
    wh_open = (void *(__stdcall *)(const unsigned short *, unsigned long, const unsigned short *, const unsigned short *, unsigned long))host_GetProcAddress(wh, "WinHttpOpen");
    wh_timeouts = (int(__stdcall *)(void *, int, int, int, int))host_GetProcAddress(wh, "WinHttpSetTimeouts");
    wh_connect = (void *(__stdcall *)(void *, const unsigned short *, unsigned short, unsigned long))host_GetProcAddress(wh, "WinHttpConnect");
    wh_open_req = (void *(__stdcall *)(void *, const unsigned short *, const unsigned short *, const unsigned short *, const unsigned short *, const unsigned short **, unsigned long))host_GetProcAddress(wh, "WinHttpOpenRequest");
    wh_add_hdr = (int(__stdcall *)(void *, const unsigned short *, unsigned long, unsigned long))host_GetProcAddress(wh, "WinHttpAddRequestHeaders");
    wh_send = (int(__stdcall *)(void *, const unsigned short *, unsigned long, void *, unsigned long, unsigned long, __UINTPTR_TYPE__))host_GetProcAddress(wh, "WinHttpSendRequest");
    wh_recv = (int(__stdcall *)(void *, void *))host_GetProcAddress(wh, "WinHttpReceiveResponse");
    wh_query_hdr = (int(__stdcall *)(void *, unsigned long, const unsigned short *, void *, unsigned long *, unsigned long *))host_GetProcAddress(wh, "WinHttpQueryHeaders");
    wh_read = (int(__stdcall *)(void *, void *, unsigned long, unsigned long *))host_GetProcAddress(wh, "WinHttpReadData");
    wh_close = (int(__stdcall *)(void *))host_GetProcAddress(wh, "WinHttpCloseHandle");
    if (!crack || !wh_open || !wh_timeouts || !wh_connect || !wh_open_req || !wh_add_hdr || !wh_send || !wh_recv || !wh_query_hdr || !wh_read || !wh_close)
        return 0;

    wlen = (unsigned int)host_MultiByteToWideChar(FB_CP_UTF8, 0, full_url_a, -1, wurl, 384);
    host_MultiByteToWideChar(FB_CP_UTF8, 0, method_a, -1, wmethod, 16);
    if (wlen == 0) return 0;

    __builtin_memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = 0xFFFFFFFFu;
    uc.dwHostNameLength = 0xFFFFFFFFu;
    uc.dwUrlPathLength = 0xFFFFFFFFu;
    uc.dwExtraInfoLength = 0xFFFFFFFFu;
    if (crack(wurl, (unsigned long)(wlen - 1), 0, &uc) &&
        uc.dwHostNameLength < 127 && uc.dwUrlPathLength + uc.dwExtraInfoLength < 254) {
        __SIZE_TYPE__ pos = 0;
        for (i = 0; i < uc.dwHostNameLength; i++) whost[i] = uc.lpszHostName[i];
        whost[i] = 0;
        for (i = 0; i < uc.dwUrlPathLength; i++) wpath[pos++] = uc.lpszUrlPath[i];
        for (i = 0; i < uc.dwExtraInfoLength; i++) wpath[pos++] = uc.lpszExtraInfo[i];
        wpath[pos] = 0;
        ses = wh_open(k_ua, FB_WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, 0, 0, 0);
        if (ses) {
            wh_timeouts(ses, 2500, 2500, 3500, 3500);
            con = wh_connect(ses, whost, uc.nPort, 0);
            if (con) {
                unsigned long flags = (uc.nScheme == 2) ? FB_WINHTTP_FLAG_SECURE : 0u;
                req = wh_open_req(con, wmethod, wpath, 0, 0, 0, flags);
                if (req) {
                    unsigned long blen = body_a ? (unsigned long)fb_strlen(body_a) : 0u;
                    if (hdrs_a && hdrs_a[0]) {
                        int hwlen = host_MultiByteToWideChar(FB_CP_UTF8, 0, hdrs_a, -1, whdrs, 640);
                        if (hwlen > 1)
                            wh_add_hdr(req, whdrs, (unsigned long)(hwlen - 1), FB_WINHTTP_ADDREQ_ADD | FB_WINHTTP_ADDREQ_REPLACE);
                    }
                    if (wh_send(req, 0, 0, (void *)body_a, blen, blen, 0) && wh_recv(req, 0)) {
                        wh_query_hdr(req, FB_WINHTTP_QUERY_STATUS_CODE | FB_WINHTTP_QUERY_FLAG_NUMBER, 0, &status, &st_sz, 0);
                        if (out_status) *out_status = status;
                        if (resp_out && resp_cap > 1) {
                            unsigned long total_r = 0, chunk = 0;
                            while (total_r + 1 < resp_cap && wh_read(req, resp_out + total_r, resp_cap - 1 - total_r, &chunk) && chunk > 0)
                                total_r += chunk;
                            resp_out[total_r] = 0;
                        }
                        ok = (status >= 200 && status < 300) ? 1 : 0;
                    }
                    wh_close(req);
                }
                wh_close(con);
            }
            wh_close(ses);
        }
    }
    return ok;
}

static int fb_http_req(const char *method_a, const char *path_a, const char *body_a, int signed_post,
    char *resp_out, unsigned long resp_cap, unsigned long *out_status)
{
    char url_a[384], hdrs_a[640], sign_path[128];
    hdrs_a[0] = 0;
    if (signed_post && body_a && g_fb.player_id[0] && g_fb.stats_key[0]) {
        char enroll_in[80], enroll_hex[65], bhash_hex[65], canon[256], sig_hex[65];
        long long ts = _time64(0);
        __SIZE_TYPE__ q = 0;
        while (path_a[q] && path_a[q] != '?' && q + 1 < sizeof(sign_path)) { sign_path[q] = path_a[q]; q++; }
        sign_path[q] = 0;
        enroll_in[0] = 0;
        fb_append(enroll_in, sizeof(enroll_in), "faber_auth_v1:");
        fb_append(enroll_in, sizeof(enroll_in), g_fb.stats_key);
        if (!fb_sha256_hex(enroll_in, 0, enroll_hex) || !fb_sha256_hex(body_a, 0, bhash_hex))
            return 0;
        canon[0] = 0;
        fb_append(canon, sizeof(canon), method_a);
        fb_append(canon, sizeof(canon), "\n");
        fb_append(canon, sizeof(canon), sign_path);
        fb_append(canon, sizeof(canon), "\n");
        fb_append_uint(canon, sizeof(canon), (unsigned long)ts);
        fb_append(canon, sizeof(canon), "\n");
        fb_append(canon, sizeof(canon), g_fb.player_id);
        fb_append(canon, sizeof(canon), "\n");
        fb_append(canon, sizeof(canon), bhash_hex);
        if (!fb_sha256_hex(canon, enroll_hex, sig_hex))
            return 0;
        fb_append(hdrs_a, sizeof(hdrs_a), "Content-Type: application/json; charset=utf-8\r\nX-Faber-Player: ");
        fb_append(hdrs_a, sizeof(hdrs_a), g_fb.player_id);
        fb_append(hdrs_a, sizeof(hdrs_a), "\r\nX-Faber-Ts: ");
        fb_append_uint(hdrs_a, sizeof(hdrs_a), (unsigned long)ts);
        fb_append(hdrs_a, sizeof(hdrs_a), "\r\nX-Faber-Enroll: ");
        fb_append(hdrs_a, sizeof(hdrs_a), enroll_hex);
        fb_append(hdrs_a, sizeof(hdrs_a), "\r\nX-Faber-Sig: ");
        fb_append(hdrs_a, sizeof(hdrs_a), sig_hex);
        fb_append(hdrs_a, sizeof(hdrs_a), "\r\n");
    }
    url_a[0] = 0;
    fb_append(url_a, sizeof(url_a), g_fb.api_url);
    fb_append(url_a, sizeof(url_a), path_a);
    return fb_http_req_url(method_a, url_a, body_a, hdrs_a, resp_out, resp_cap, out_status);
}

static unsigned long __stdcall fb_sync_worker(void *param)
{
    char body[4096], resp[1024];
    unsigned int total = 0, i;
    const fb_ach_def *defs;
    int first = 1;
    unsigned long st = 0;
    (void)param;

    host_AcquireSRWLockExclusive(&g_fb.lock);
    defs = fb_catalog(&total);
    body[0] = 0;
    fb_append(body, sizeof(body), "{\"action\":\"save_game_stats\",\"player_id\":\"");
    fb_append(body, sizeof(body), g_fb.player_id);
    fb_append(body, sizeof(body), "\",\"game_id\":\"");
    fb_append(body, sizeof(body), g_fb.game_id);
    fb_append(body, sizeof(body), "\",\"stats\":{");
    if (g_fb.spa_unlocked_count > 0) {
        int k;
        fb_append(body, sizeof(body), "\"native_gamerscore\":");
        fb_append_uint(body, sizeof(body), (unsigned long)(g_fb.spa_gamerscore > 0 ? g_fb.spa_gamerscore : 0));
        fb_append(body, sizeof(body), ",\"native_achievements\":[");
        for (k = 0; k < g_fb.spa_unlocked_count; k++) {
            if (k > 0) fb_append(body, sizeof(body), ",");
            fb_append_uint(body, sizeof(body), (unsigned long)g_fb.spa_unlocked_ids[k]);
        }
        fb_append(body, sizeof(body), "]");
    }
    fb_append(body, sizeof(body), "},\"achievements\":{");
    for (i = 0; i < total && i < sizeof(g_fb.unlocked); i++) {
        if (!g_fb.unlocked[i]) continue;
        if (!first) fb_append(body, sizeof(body), ",");
        fb_append(body, sizeof(body), "\"");
        fb_append(body, sizeof(body), defs[i].key);
        fb_append(body, sizeof(body), "\":true");
        first = 0;
    }
    fb_append(body, sizeof(body), "}}");
    host_ReleaseSRWLockExclusive(&g_fb.lock);

    if (fb_http_req("POST", "/api/game_hubs", body, 1, resp, sizeof(resp), &st)) {
        host_AcquireSRWLockExclusive(&g_fb.lock);
        g_fb.last_sync_ok = 1;
        fb_copy(g_fb.last_sync_label, sizeof(g_fb.last_sync_label), "Connected");
        if (fb_contains_i(resp, "\"recon_unlocked\":true")) {
            g_fb.recon_unlocked = 1;
            g_fb.vidmasters_done = 7;
            g_fb.cosmetics_gen++;
        }
        host_ReleaseSRWLockExclusive(&g_fb.lock);
    } else {
        host_AcquireSRWLockExclusive(&g_fb.lock);
        g_fb.last_sync_ok = 0;
        fb_copy(g_fb.last_sync_label, sizeof(g_fb.last_sync_label), "Offline");
        host_ReleaseSRWLockExclusive(&g_fb.lock);
    }
    if (!g_fb.pure_x360_mode && g_fb.lite_api && g_fb.cache_dir[0]) {
        char fg_p[FB_MAX_PATH], bg_p[FB_MAX_PATH], np_p[FB_MAX_PATH];
        int np_id = g_fb.emblem.nameplate;
        int bumped = 0;
        if (np_id < 0) np_id = 0;
        fg_p[0] = 0; fb_append(fg_p, sizeof(fg_p), g_fb.cache_dir); fb_append(fg_p, sizeof(fg_p), "\\emblems_fg_atlas.png");
        bg_p[0] = 0; fb_append(bg_p, sizeof(bg_p), g_fb.cache_dir); fb_append(bg_p, sizeof(bg_p), "\\emblems_bg_atlas.png");
        if ((host_GetFileAttributesA(fg_p) == FB_INVALID_ATTR || host_GetFileAttributesA(bg_p) == FB_INVALID_ATTR) &&
            g_fb.lite_api->get_emblem_atlases) {
            if (g_fb.lite_api->get_emblem_atlases(fg_p, sizeof(fg_p), bg_p, sizeof(bg_p)))
                bumped = 1;
        }
        np_p[0] = 0; fb_append(np_p, sizeof(np_p), g_fb.cache_dir); fb_append(np_p, sizeof(np_p), "\\np_");
        if (np_id < 10) fb_append(np_p, sizeof(np_p), "0");
        fb_append_uint(np_p, sizeof(np_p), (unsigned long)np_id);
        fb_append(np_p, sizeof(np_p), ".png");
        if (host_GetFileAttributesA(np_p) == FB_INVALID_ATTR && g_fb.lite_api->get_cosmetic_png) {
            if (g_fb.lite_api->get_cosmetic_png(np_id, np_p, sizeof(np_p)))
                bumped = 1;
        }
        if (bumped) {
            host_AcquireSRWLockExclusive(&g_fb.lock);
            g_fb.cosmetics_gen++;
            host_ReleaseSRWLockExclusive(&g_fb.lock);
        }
    }
    __atomic_store_n(&g_fb.sync_inflight, 0, __ATOMIC_RELEASE);
    return 0;
}

static void fb_queue_sync_async(void)
{
    void *t;
    if (!g_fb.player_id[0] || !g_fb.stats_key[0]) return;
    if (__atomic_exchange_n(&g_fb.sync_inflight, 1, __ATOMIC_ACQ_REL) != 0) return;
    t = host_CreateThread(0, 0, fb_sync_worker, 0, 0, 0);
    if (t) host_CloseHandle(t);
    else __atomic_store_n(&g_fb.sync_inflight, 0, __ATOMIC_RELEASE);
}

typedef struct {
    char path[64];
    char body[4096];
    char toast[128];
} fb_post_job;

static unsigned long __stdcall fb_post_worker(void *param)
{
    fb_post_job *job = (fb_post_job *)param;
    char resp[512];
    unsigned long st = 0;
    int ok = 0;
    if (job) {
        ok = fb_http_req("POST", job->path, job->body, 1, resp, sizeof(resp), &st);
        if (ok) {
            host_AcquireSRWLockExclusive(&g_fb.lock);
            g_fb.last_sync_ok = 1;
            fb_copy(g_fb.last_sync_label, sizeof(g_fb.last_sync_label), "Connected");
            if (fb_contains_i(resp, "\"recon_unlocked\":true")) {
                g_fb.recon_unlocked = 1;
                g_fb.vidmasters_done = 7;
                g_fb.cosmetics_gen++;
            }
            if (job->toast[0]) {
                g_fb.has_match_synced = 1;
                fb_copy(g_fb.last_match_summary, sizeof(g_fb.last_match_summary), job->toast);
            }
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            if (job->toast[0])
                faber_bridge_notify(GUIDE_TOAST_ACHIEVEMENT, g_fb.is_odst ? "RUN SYNCED" : "MATCH SYNCED", job->toast, "halostats.cc");
        } else if (fb_streq(job->path, "/api/matches") && g_fb.pending_file[0]) {
            fb_append_file_line(g_fb.pending_file, job->body);
            host_AcquireSRWLockExclusive(&g_fb.lock);
            g_fb.last_sync_ok = 0;
            fb_copy(g_fb.last_sync_label, sizeof(g_fb.last_sync_label), "Queued Offline");
            host_ReleaseSRWLockExclusive(&g_fb.lock);
        }
    }
    __atomic_store_n(&g_fb.post_inflight, 0, __ATOMIC_RELEASE);
    return 0;
}

static fb_post_job g_post_job;

static int fb_json_extract_str(const char *obj, const char *key, char *out, __SIZE_TYPE__ cap)
{
    char pat[48];
    const char *p, *q;
    __SIZE_TYPE__ oi = 0;
    out[0] = 0;
    pat[0] = 0;
    fb_append(pat, sizeof(pat), "\"");
    fb_append(pat, sizeof(pat), key);
    fb_append(pat, sizeof(pat), "\":");
    for (p = obj; *p && *p != '}'; p++) {
        if (fb_startswith(p, pat)) {
            q = p + fb_strlen(pat);
            while (*q == ' ' || *q == '\t') q++;
            if (*q != '"') return 0;
            q++;
            while (*q && *q != '"' && oi + 1 < cap) {
                if (*q == '\\' && q[1]) q++;
                out[oi++] = *q++;
            }
            out[oi] = 0;
            return 1;
        }
    }
    return 0;
}

static int fb_json_extract_int(const char *obj, const char *key)
{
    char pat[48];
    const char *p, *q;
    pat[0] = 0;
    fb_append(pat, sizeof(pat), "\"");
    fb_append(pat, sizeof(pat), key);
    fb_append(pat, sizeof(pat), "\":");
    for (p = obj; *p && *p != '}'; p++) {
        if (fb_startswith(p, pat)) {
            q = p + fb_strlen(pat);
            return fb_parse_int(&q);
        }
    }
    return 0;
}

static void fb_parse_lobbies_array(const char *resp, const char *arr_key, const char *default_source,
    int default_dedicated, struct fb_online_lobby *dst, int *io_n, int max_n)
{
    const char *arr = resp;
    while (*arr && !fb_startswith(arr, arr_key)) arr++;
    if (!*arr && resp[0] == '[') arr = resp;
    while (*arr && *arr != '[') arr++;
    if (*arr != '[') return;
    arr++;
    while (*arr && *arr != ']' && *io_n < max_n) {
        while (*arr && *arr != '{' && *arr != ']') arr++;
        if (*arr != '{') break;
        {
            struct fb_online_lobby *l = &dst[*io_n];
            __builtin_memset(l, 0, sizeof(*l));
            fb_json_extract_str(arr, "lobby_id", l->lobby_id, sizeof(l->lobby_id));
            fb_json_extract_str(arr, "host_gamertag", l->host_gamertag, sizeof(l->host_gamertag));
            if (!l->host_gamertag[0]) fb_json_extract_str(arr, "host", l->host_gamertag, sizeof(l->host_gamertag));
            fb_json_extract_str(arr, "title", l->title, sizeof(l->title));
            if (!l->title[0]) fb_json_extract_str(arr, "name", l->title, sizeof(l->title));
            fb_json_extract_str(arr, "map_name", l->map_name, sizeof(l->map_name));
            if (!l->map_name[0]) fb_json_extract_str(arr, "map", l->map_name, sizeof(l->map_name));
            fb_json_extract_str(arr, "gametype", l->gametype, sizeof(l->gametype));
            fb_json_extract_str(arr, "lobby_code", l->lobby_code, sizeof(l->lobby_code));
            if (!l->lobby_code[0]) fb_json_extract_str(arr, "connect_token", l->lobby_code, sizeof(l->lobby_code));
            if (!l->lobby_code[0]) fb_json_extract_str(arr, "address", l->lobby_code, sizeof(l->lobby_code));
            fb_json_extract_str(arr, "nat_mode", l->nat_mode, sizeof(l->nat_mode));
            fb_json_extract_str(arr, "difficulty", l->difficulty, sizeof(l->difficulty));
            fb_json_extract_str(arr, "region", l->region, sizeof(l->region));
            fb_json_extract_str(arr, "source", l->source, sizeof(l->source));
            fb_json_extract_str(arr, "rules", l->rules, sizeof(l->rules));
            l->players = fb_json_extract_int(arr, "players");
            l->max_players = fb_json_extract_int(arr, "max_players");
            l->mythic_dlc = fb_json_extract_int(arr, "mythic_dlc");
            l->is_dedicated = fb_json_extract_int(arr, "is_dedicated");
            l->is_locked = fb_json_extract_int(arr, "is_locked");
            l->ping_ms = fb_json_extract_int(arr, "ping_ms");
            if (default_dedicated) l->is_dedicated = 1;
            if (!l->region[0]) fb_copy(l->region, sizeof(l->region), "AUTO");
            if (!l->source[0]) fb_copy(l->source, sizeof(l->source), default_source);
            if (!l->title[0]) fb_copy(l->title, sizeof(l->title), l->host_gamertag[0] ? l->host_gamertag : "Faber Server");
            if (l->max_players <= 0) l->max_players = g_fb.is_odst ? 4 : 16;
            if (l->lobby_code[0]) (*io_n)++;
        }
        while (*arr && *arr != '}') arr++;
        if (*arr == '}') arr++;
    }
}

static unsigned long __stdcall fb_lobbies_worker(void *param)
{
    static char resp[32768];
    static struct fb_online_lobby tmp[FB_MAX_ONLINE_LOBBIES];
    char path[96], exe_path[FB_MAX_PATH], masters_path[FB_MAX_PATH], mtext[2048];
    int n = 0, got_any = 0;
    unsigned long st = 0;
    (void)param;

    path[0] = 0;
    fb_append(path, sizeof(path), "/api/lobbies?edition=");
    fb_append(path, sizeof(path), g_fb.game_id);
    if (fb_http_req("GET", path, 0, 0, resp, sizeof(resp), &st)) {
        got_any = 1;
        fb_parse_lobbies_array(resp, "\"lobbies\":", "halostats.cc", 0, tmp, &n, FB_MAX_ONLINE_LOBBIES);
    }

    /* Optional multi-game dedicated master servers (game_id=3 for H3, 4 for ODST) */
    if (host_GetModuleFileNameA(0, exe_path, sizeof(exe_path)) > 0) {
        char *sl = 0;
        __SIZE_TYPE__ i;
        for (i = 0; exe_path[i]; i++) if (exe_path[i] == '\\') sl = &exe_path[i];
        if (sl) {
            *sl = 0;
            fb_copy(masters_path, sizeof(masters_path), exe_path);
            fb_append(masters_path, sizeof(masters_path), "\\masters.txt");
            if (fb_read_file_text(masters_path, mtext, sizeof(mtext))) {
                const char *p = mtext;
                while (*p && n < FB_MAX_ONLINE_LOBBIES) {
                    char line[256], url[320], host_lbl[32];
                    __SIZE_TYPE__ li = 0, hi = 0;
                    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
                    while (*p && *p != '\r' && *p != '\n' && li + 1 < sizeof(line)) line[li++] = *p++;
                    line[li] = 0;
                    fb_trim_crlf(line);
                    if (!line[0] || line[0] == '#' || line[0] == ';') continue;
                    url[0] = 0;
                    if (fb_startswith(line, "http://")) {
                        int is_lo127 = fb_startswith(line, "http://127.0.0.1") &&
                            (line[16] == '\0' || line[16] == ':' || line[16] == '/');
                        int is_lolocal = fb_startswith(line, "http://localhost") &&
                            (line[16] == '\0' || line[16] == ':' || line[16] == '/');
                        if (!is_lo127 && !is_lolocal) continue;
                    } else if (!fb_startswith(line, "https://")) {
                        fb_append(url, sizeof(url), "https://");
                    }
                    fb_append(url, sizeof(url), line);
                    if (url[fb_strlen(url) - 1] == '/') url[fb_strlen(url) - 1] = 0;
                    fb_copy(host_lbl, sizeof(host_lbl), line);
                    while (host_lbl[hi] && host_lbl[hi] != '/' && hi + 1 < sizeof(host_lbl)) hi++;
                    host_lbl[hi] = 0;
                    fb_append(url, sizeof(url), g_fb.is_odst ? "/v1/servers?game_id=4" : "/v1/servers?game_id=3");
                    if (fb_http_req_url("GET", url, 0, 0, resp, sizeof(resp), &st)) {
                        got_any = 1;
                        fb_parse_lobbies_array(resp, "\"servers\":", host_lbl[0] ? host_lbl : "master", 1, tmp, &n, FB_MAX_ONLINE_LOBBIES);
                    }
                }
            }
        }
    }

    if (got_any) {
        int i;
        host_AcquireSRWLockExclusive(&g_fb.lock);
        for (i = 0; i < n; i++) g_fb.lobbies[i] = tmp[i];
        g_fb.lobby_count = n;
        g_fb.last_sync_ok = 1;
        fb_copy(g_fb.last_sync_label, sizeof(g_fb.last_sync_label), "Connected");
        host_ReleaseSRWLockExclusive(&g_fb.lock);
    }
    __atomic_store_n(&g_fb.lobbies_inflight, 0, __ATOMIC_RELEASE);
    return 0;
}

static void fb_parse_and_set_relay(const char *addr_port)
{
    unsigned int oct[4] = { 0, 0, 0, 0 };
    unsigned int oi = 0, cur = 0, port = 47800;
    const char *p = addr_port;
    if (!addr_port || !addr_port[0] || !g_fb.relay_auto) {
        port_lan_clear_relay();
        return;
    }
    while (*p && *p != ':' && oi < 4) {
        if (*p >= '0' && *p <= '9') {
            cur = cur * 10u + (unsigned int)(*p - '0');
        } else if (*p == '.') {
            oct[oi++] = cur & 0xFFu;
            cur = 0;
        } else {
            return;
        }
        p++;
    }
    if (oi == 3) oct[3] = cur & 0xFFu;
    else return;
    if (*p == ':') {
        p++;
        port = 0;
        while (*p >= '0' && *p <= '9') { port = port * 10u + (unsigned int)(*p - '0'); p++; }
    }
    if (port > 0 && port <= 65535u) {
        unsigned int ip = (oct[0] << 24) | (oct[1] << 16) | (oct[2] << 8) | oct[3];
        if (ip != 0 && ip != 0x7f000001u)
            port_lan_set_relay(ip, (unsigned short)port, 0x0009000000000001ull, "faber");
    }
}

static void fb_load_lite64(void)
{
    char local_app[FB_MAX_PATH], dll_path[FB_MAX_PATH], exe_path[FB_MAX_PATH];
    void *mod = 0;
    if (fb_env("LOCALAPPDATA", local_app, sizeof(local_app))) {
        fb_copy(dll_path, sizeof(dll_path), local_app);
        fb_append(dll_path, sizeof(dll_path), "\\FaberOnline\\runtime\\FaberOnlineLite64.dll");
        if (host_GetFileAttributesA(dll_path) != FB_INVALID_ATTR)
            mod = host_LoadLibraryExA(dll_path, 0, FB_LOAD_WITH_ALTERED_SEARCH_PATH);
    }
    if (!mod) {
        unsigned long len = host_GetModuleFileNameA(0, exe_path, sizeof(exe_path));
        if (len > 0 && len < sizeof(exe_path)) {
            char *sl = 0;
            unsigned long i;
            for (i = 0; exe_path[i]; i++) if (exe_path[i] == '\\') sl = &exe_path[i];
            if (sl) {
                *sl = 0;
                fb_copy(dll_path, sizeof(dll_path), exe_path);
                fb_append(dll_path, sizeof(dll_path), "\\FaberOnlineLite64.dll");
                if (host_GetFileAttributesA(dll_path) != FB_INVALID_ATTR)
                    mod = host_LoadLibraryExA(dll_path, 0, FB_LOAD_WITH_ALTERED_SEARCH_PATH);
            }
        }
    }
    if (mod) {
        fl_query_api_fn q = (fl_query_api_fn)host_GetProcAddress(mod, "faber_lite_query_api");
        const struct fl_api_v1 *api = q ? q(FABER_LITE_ABI_VERSION) : 0;
        if (api && api->abi_version == FABER_LITE_ABI_VERSION && api->init &&
            api->init(0, g_fb.game_id, FABER_APP_VERSION)) {
            g_fb.lite_dll = mod;
            g_fb.lite_api = api;
            return;
        }
        host_FreeLibrary(mod);
    }
}

void PORT_MS_ABI faber_bridge_init(void)
{
    char ov[16], mode[32];
    long expected = 0;
    if (!__atomic_compare_exchange_n(&g_fb.init_state, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;

    if (fb_env("HALO_SUITE_MODE", mode, sizeof(mode)) && fb_streq_i(mode, "faberodst"))
        g_fb.is_odst = 1;
    else if (fb_streq_i(FABER_DEFAULT_GAME_ID, "faberodst"))
        g_fb.is_odst = 1;
    fb_copy(g_fb.game_id, sizeof(g_fb.game_id), g_fb.is_odst ? "faberodst" : "faberh3");

    g_fb.hub_managed = (fb_env("HALO_FABERLIVE_OVERLAY", ov, sizeof(ov)) && fb_streq(ov, "1")) ? 1 : 0;
    fb_load_identity_and_hubs();
    if (!g_fb.hub_managed)
        fb_load_lite64();
    if (g_fb.relay_addr[0])
        fb_parse_and_set_relay(g_fb.relay_addr);
    if (g_fb.player_id[0] && g_fb.stats_key[0])
        fb_queue_sync_async();

    __atomic_store_n(&g_fb.init_state, 2, __ATOMIC_RELEASE);
}

void PORT_MS_ABI faber_bridge_shutdown(void)
{
    if (__atomic_load_n(&g_fb.init_state, __ATOMIC_ACQUIRE) != 2) return;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    fb_save_local_cache_locked();
    host_ReleaseSRWLockExclusive(&g_fb.lock);
    if (g_fb.lite_api && g_fb.lite_api->shutdown) g_fb.lite_api->shutdown();
    g_fb.lite_api = 0;
    if (g_fb.lite_dll) { host_FreeLibrary(g_fb.lite_dll); g_fb.lite_dll = 0; }
}

void PORT_MS_ABI faber_bridge_tick(void)
{
    unsigned long now;
    if (__atomic_load_n(&g_fb.init_state, __ATOMIC_ACQUIRE) != 2) return;
    now = host_GetTickCount();
    if (g_fb.lite_api && g_fb.lite_api->poll) g_fb.lite_api->poll();

    if (now - g_fb.last_mtime_poll_ms >= 1000u) {
        fb_filetime ct, ht;
        int dirty = 0;
        g_fb.last_mtime_poll_ms = now;
        if (g_fb.cosmetics_file[0] && fb_get_mtime(g_fb.cosmetics_file, &ct) && fb_mtime_changed(&ct, &g_fb.cos_mtime))
            dirty = 1;
        if (g_fb.hubs_file[0] && fb_get_mtime(g_fb.hubs_file, &ht) && fb_mtime_changed(&ht, &g_fb.hub_mtime))
            dirty = 1;
        if (dirty) {
            host_AcquireSRWLockExclusive(&g_fb.lock);
            fb_parse_cosmetics_locked();
            fb_parse_hubs_locked();
            g_fb.cosmetics_gen++;
            host_ReleaseSRWLockExclusive(&g_fb.lock);
        }
    }

    if (!g_fb.spa_backfilled && (g_fb.last_spa_poll_ms == 0 || now - g_fb.last_spa_poll_ms >= 2000u)) {
        g_fb.last_spa_poll_ms = now;
        fb_ach_refresh_spa(1);
    }

    if (now - g_fb.last_queue_poll_ms >= 30000u && g_fb.pending_file[0] &&
        __atomic_load_n(&g_fb.post_inflight, __ATOMIC_ACQUIRE) == 0 &&
        g_fb.player_id[0] && g_fb.stats_key[0]) {
        static char qbuf[8192];
        g_fb.last_queue_poll_ms = now;
        if (fb_read_file_text(g_fb.pending_file, qbuf, sizeof(qbuf))) {
            char first_line[4096];
            __SIZE_TYPE__ i = 0;
            while (qbuf[i] && qbuf[i] != '\n' && i + 1 < sizeof(first_line)) { first_line[i] = qbuf[i]; i++; }
            first_line[i] = 0;
            fb_trim_crlf(first_line);
            if (first_line[0] == '{') {
                const char *rest = qbuf[i] == '\n' ? (qbuf + i + 1) : "";
                if (rest[0]) fb_write_file_text(g_fb.pending_file, rest);
                else host_DeleteFileA(g_fb.pending_file);
                faber_bridge_submit_match_json("retry", first_line, "Queued match synced");
            }
        }
    }
}

int PORT_MS_ABI faber_bridge_open_overlay(void)
{
    char pid[24], ev_name[96];
    int pass;
    if (__atomic_load_n(&g_fb.init_state, __ATOMIC_ACQUIRE) != 2) faber_bridge_init();
    if (g_fb.hub_managed && fb_env("HALO_FABERLIVE_OVERLAY_PID", pid, sizeof(pid)) && fb_pid_digits(pid)) {
        for (pass = 0; pass < 2; pass++) {
            void *ev;
            ev_name[0] = 0;
            fb_append(ev_name, sizeof(ev_name), pass == 0 ? "Local\\FaberOnline_OverlayGuide_" : "Local\\FaberSuite_OverlayGuide_");
            fb_append(ev_name, sizeof(ev_name), pid);
            ev = host_OpenEventA(FB_EVENT_MODIFY_STATE, 0, ev_name);
            if (ev) {
                int ok = host_SetEvent(ev);
                host_CloseHandle(ev);
                if (ok) return 1;
            }
        }
    }
    if (g_fb.lite_api && g_fb.lite_api->open_guide) return g_fb.lite_api->open_guide(0);
    return 0;
}

int PORT_MS_ABI faber_bridge_open_emblem_overlay(void)
{
    char pid[24], ev_name[96];
    void *ev;
    if (g_fb.pure_x360_mode) return 0;
    if (__atomic_load_n(&g_fb.init_state, __ATOMIC_ACQUIRE) != 2) faber_bridge_init();
    if (g_fb.hub_managed && fb_env("HALO_FABERLIVE_OVERLAY_PID", pid, sizeof(pid)) && fb_pid_digits(pid)) {
        ev_name[0] = 0;
        fb_append(ev_name, sizeof(ev_name), "Local\\FaberOnline_OverlayEmblem_");
        fb_append(ev_name, sizeof(ev_name), pid);
        ev = host_OpenEventA(FB_EVENT_MODIFY_STATE, 0, ev_name);
        if (ev) {
            int ok = host_SetEvent(ev);
            host_CloseHandle(ev);
            if (ok) return 1;
        }
    }
    return 0;
}

void PORT_MS_ABI faber_bridge_on_achievement(unsigned int ach_id, const char *label, unsigned int gamerscore)
{
    unsigned int total = 0, i;
    const fb_ach_def *defs;
    int changed = 0;
    if (__atomic_load_n(&g_fb.init_state, __ATOMIC_ACQUIRE) != 2) faber_bridge_init();

    host_AcquireSRWLockExclusive(&g_fb.lock);
    if (fb_record_spa_id_locked(ach_id)) {
        changed = 1;
        if (gamerscore > 0) {
            g_fb.spa_gamerscore += (int)gamerscore;
            if (g_fb.spa_gamerscore > g_fb.game_gamerscore)
                g_fb.game_gamerscore = g_fb.spa_gamerscore;
        }
    }
    defs = fb_catalog(&total);
    for (i = 0; i < total && i < sizeof(g_fb.unlocked); i++) {
        if ((ach_id != 0 && defs[i].xuid_ach_id == ach_id) ||
            (label && label[0] && fb_contains_i(label, defs[i].match))) {
            if (!g_fb.unlocked[i]) { g_fb.unlocked[i] = 1; changed = 1; }
            break;
        }
    }
    if (changed) fb_save_local_cache_locked();
    host_ReleaseSRWLockExclusive(&g_fb.lock);
    fb_ach_refresh_spa(1);
    if (changed) fb_queue_sync_async();
}

void PORT_MS_ABI faber_bridge_flush(void)
{
    if (__atomic_load_n(&g_fb.init_state, __ATOMIC_ACQUIRE) != 2) return;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    fb_save_local_cache_locked();
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

const char *PORT_MS_ABI faber_bridge_gamertag(void) { return g_fb.gamertag[0] ? g_fb.gamertag : ""; }
const char *PORT_MS_ABI faber_bridge_service_tag(void) { return g_fb.service_tag[0] ? g_fb.service_tag : "FABR"; }
unsigned int PORT_MS_ABI faber_bridge_cosmetics_gen(void) { return g_fb.cosmetics_gen; }

void PORT_MS_ABI faber_bridge_get_emblem(struct fb_emblem_state *out)
{
    if (!out) return;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    *out = g_fb.emblem;
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

void PORT_MS_ABI faber_bridge_get_nameplate_prefs(int *out_enabled, int *out_corner)
{
    if (out_enabled) *out_enabled = (g_fb.pure_x360_mode || g_fb.env_nameplate_disabled) ? 0 : g_fb.nameplate_enabled;
    if (out_corner) *out_corner = g_fb.nameplate_corner;
}

void PORT_MS_ABI faber_bridge_set_nameplate_prefs(int enabled, int corner)
{
    char buf[4096], out[4608], line[256];
    const char *p;
    int wrote_d = 0, wrote_c = 0;
    if (corner < 0 || corner > 3) corner = 0;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    g_fb.nameplate_enabled = enabled ? 1 : 0;
    g_fb.nameplate_corner = corner;
    g_fb.cosmetics_gen++;
    if (g_fb.cosmetics_file[0]) {
        out[0] = 0;
        if (fb_read_file_text(g_fb.cosmetics_file, buf, sizeof(buf))) {
            p = buf;
            while (*p) {
                __SIZE_TYPE__ li = 0;
                while (*p && *p != '\n' && li + 1 < sizeof(line)) line[li++] = *p++;
                if (*p == '\n') p++;
                line[li] = 0;
                fb_trim_crlf(line);
                if (fb_startswith(line, "NAMEPLATE_DISPLAY:")) {
                    fb_append(out, sizeof(out), "NAMEPLATE_DISPLAY:");
                    fb_append_uint(out, sizeof(out), (unsigned long)g_fb.nameplate_enabled);
                    fb_append(out, sizeof(out), "\n");
                    wrote_d = 1;
                } else if (fb_startswith(line, "NAMEPLATE_CORNER:")) {
                    fb_append(out, sizeof(out), "NAMEPLATE_CORNER:");
                    fb_append_uint(out, sizeof(out), (unsigned long)g_fb.nameplate_corner);
                    fb_append(out, sizeof(out), "\n");
                    wrote_c = 1;
                } else if (line[0]) {
                    fb_append(out, sizeof(out), line);
                    fb_append(out, sizeof(out), "\n");
                }
            }
        }
        if (!wrote_d) {
            fb_append(out, sizeof(out), "NAMEPLATE_DISPLAY:");
            fb_append_uint(out, sizeof(out), (unsigned long)g_fb.nameplate_enabled);
            fb_append(out, sizeof(out), "\n");
        }
        if (!wrote_c) {
            fb_append(out, sizeof(out), "NAMEPLATE_CORNER:");
            fb_append_uint(out, sizeof(out), (unsigned long)g_fb.nameplate_corner);
            fb_append(out, sizeof(out), "\n");
        }
        fb_write_file_text(g_fb.cosmetics_file, out);
        fb_get_mtime(g_fb.cosmetics_file, &g_fb.cos_mtime);
    }
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

void PORT_MS_ABI faber_bridge_get_h3_armor(struct fb_h3_armor_state *out)
{
    if (!out) return;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    *out = g_fb.h3_armor;
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

void PORT_MS_ABI faber_bridge_get_odst_armor(struct fb_odst_armor_state *out)
{
    if (!out) return;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    *out = g_fb.odst_armor;
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

void PORT_MS_ABI faber_bridge_set_odst_visr_preset(int preset)
{
    static char in_b[8192], out_b[8704];
    char line[256];
    const char *p;
    int in_sec = 0, found_sec = 0, wrote = 0;
    if (preset < 0 || preset > 4) preset = 0;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    g_fb.odst_armor.visr_preset = preset;
    g_fb.cosmetics_gen++;
    if (g_fb.hubs_file[0]) {
        out_b[0] = 0;
        if (fb_read_file_text(g_fb.hubs_file, in_b, sizeof(in_b))) {
            p = in_b;
            while (*p) {
                __SIZE_TYPE__ li = 0;
                while (*p && *p != '\n' && li + 1 < sizeof(line)) line[li++] = *p++;
                if (*p == '\n') p++;
                line[li] = 0;
                fb_trim_crlf(line);
                if (line[0] == '[') {
                    if (in_sec && !wrote) {
                        fb_append(out_b, sizeof(out_b), "visr_color=");
                        fb_append(out_b, sizeof(out_b), fb_visr_name(preset));
                        fb_append(out_b, sizeof(out_b), "\n");
                        wrote = 1;
                    }
                    in_sec = fb_streq(line, "[faberodst]");
                    if (in_sec) found_sec = 1;
                    fb_append(out_b, sizeof(out_b), line);
                    fb_append(out_b, sizeof(out_b), "\n");
                } else if (in_sec && fb_startswith(line, "visr_color=")) {
                    fb_append(out_b, sizeof(out_b), "visr_color=");
                    fb_append(out_b, sizeof(out_b), fb_visr_name(preset));
                    fb_append(out_b, sizeof(out_b), "\n");
                    wrote = 1;
                } else {
                    fb_append(out_b, sizeof(out_b), line);
                    fb_append(out_b, sizeof(out_b), "\n");
                }
            }
            if (in_sec && !wrote) {
                fb_append(out_b, sizeof(out_b), "visr_color=");
                fb_append(out_b, sizeof(out_b), fb_visr_name(preset));
                fb_append(out_b, sizeof(out_b), "\n");
            }
        }
        if (!found_sec) {
            fb_append(out_b, sizeof(out_b), "\n[faberodst]\nvisr_color=");
            fb_append(out_b, sizeof(out_b), fb_visr_name(preset));
            fb_append(out_b, sizeof(out_b), "\n");
        }
        fb_write_file_text(g_fb.hubs_file, out_b);
        fb_get_mtime(g_fb.hubs_file, &g_fb.hub_mtime);
    }
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

int PORT_MS_ABI faber_bridge_recon_unlocked(void) { return g_fb.recon_unlocked ? 1 : 0; }

void PORT_MS_ABI faber_bridge_get_rank_info(int *out_tour, int *out_rank, int *out_gamerscore, int *out_vidmasters)
{
    int gs = g_fb.game_gamerscore;
    if (out_tour) *out_tour = 1;
    if (out_rank) *out_rank = 1 + (gs / 100);
    if (out_gamerscore) *out_gamerscore = gs;
    if (out_vidmasters) *out_vidmasters = g_fb.vidmasters_done;
}

int PORT_MS_ABI faber_bridge_get_cosmetics_cache_dir(char *out, unsigned int cap)
{
    if (!out || cap == 0 || !g_fb.cache_dir[0]) return 0;
    fb_copy(out, cap, g_fb.cache_dir);
    return 1;
}

int PORT_MS_ABI faber_bridge_is_xbox360_pure(void)
{
    return g_fb.pure_x360_mode ? 1 : 0;
}

int PORT_MS_ABI faber_bridge_get_voice_talkers(struct fb_voice_talker *out, int max_n, int *out_party_active, int *out_mic_muted)
{
    void *hmap;
    const fb_voice_ipc_block *blk;
    unsigned long now_ms;
    int n = 0, i;
    if (out_party_active) *out_party_active = 0;
    if (out_mic_muted) *out_mic_muted = 0;
    if (!out || max_n <= 0) return 0;
    hmap = host_OpenFileMappingA(FB_FILE_MAP_READ, 0, "Local\\FaberOnline_VoiceTalkers_v1");
    if (!hmap) return 0;
    blk = (const fb_voice_ipc_block *)host_MapViewOfFile(hmap, FB_FILE_MAP_READ, 0, 0, sizeof(*blk));
    if (!blk) { host_CloseHandle(hmap); return 0; }
    now_ms = host_GetTickCount();
    if (blk->magic == 0x46565431u && blk->version == 1u && (now_ms - blk->updated_tick_ms) <= 2000u) {
        if (out_party_active) *out_party_active = blk->party_active ? 1 : 0;
        if (out_mic_muted) *out_mic_muted = blk->mic_muted ? 1 : 0;
        n = (int)blk->talker_count;
        if (n > 8) n = 8;
        if (n > max_n) n = max_n;
        for (i = 0; i < n; i++) {
            fb_copy(out[i].gamertag, sizeof(out[i].gamertag), blk->talkers[i].gamertag);
            out[i].level = blk->talkers[i].level;
        }
    }
    host_UnmapViewOfFile(blk);
    host_CloseHandle(hmap);
    return n;
}

int PORT_MS_ABI faber_bridge_relay_mode(void) { return g_fb.relay_auto; }
void PORT_MS_ABI faber_bridge_set_relay_mode(int auto_relay)
{
    g_fb.relay_auto = auto_relay ? 1 : 0;
    if (g_fb.relay_auto && g_fb.relay_addr[0]) fb_parse_and_set_relay(g_fb.relay_addr);
    else port_lan_clear_relay();
}

int PORT_MS_ABI faber_bridge_public_host_enabled(void) { return g_fb.public_host; }
void PORT_MS_ABI faber_bridge_set_public_host(int enabled) { g_fb.public_host = enabled ? 1 : 0; }
int PORT_MS_ABI faber_bridge_last_sync_ok(void) { return g_fb.last_sync_ok; }
const char *PORT_MS_ABI faber_bridge_last_sync_label(void) { return g_fb.last_sync_label[0] ? g_fb.last_sync_label : "Ready"; }
void PORT_MS_ABI faber_bridge_force_sync(void) { fb_queue_sync_async(); }

void PORT_MS_ABI faber_bridge_set_last_match_synced(int ok, const char *summary)
{
    host_AcquireSRWLockExclusive(&g_fb.lock);
    g_fb.has_match_synced = ok ? 1 : 0;
    if (summary) fb_copy(g_fb.last_match_summary, sizeof(g_fb.last_match_summary), summary);
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

int PORT_MS_ABI faber_bridge_last_match_synced(char *out_summary, unsigned int cap)
{
    if (!g_fb.has_match_synced) return 0;
    if (out_summary && cap) fb_copy(out_summary, cap, g_fb.last_match_summary);
    return 1;
}

void PORT_MS_ABI faber_bridge_submit_match_json(const char *match_id, const char *json_body, const char *toast_text)
{
    static char wrapped[4096];
    const char *payload = json_body;
    void *t;
    (void)match_id;
    if (!json_body || !json_body[0]) return;
    if (json_body[0] == '{' && g_fb.player_id[0] && !fb_contains_i(json_body, "\"player_id\":")) {
        wrapped[0] = 0;
        fb_append(wrapped, sizeof(wrapped), "{\"player_id\":\"");
        fb_append(wrapped, sizeof(wrapped), g_fb.player_id);
        fb_append(wrapped, sizeof(wrapped), "\",");
        fb_append(wrapped, sizeof(wrapped), json_body + 1);
        payload = wrapped;
    }
    if (!g_fb.player_id[0] || !g_fb.stats_key[0]) {
        if (g_fb.pending_file[0]) fb_append_file_line(g_fb.pending_file, payload);
        return;
    }
    if (__atomic_exchange_n(&g_fb.post_inflight, 1, __ATOMIC_ACQ_REL) != 0) {
        if (g_fb.pending_file[0]) fb_append_file_line(g_fb.pending_file, payload);
        return;
    }
    fb_copy(g_post_job.path, sizeof(g_post_job.path), "/api/matches");
    fb_copy(g_post_job.body, sizeof(g_post_job.body), payload);
    fb_copy(g_post_job.toast, sizeof(g_post_job.toast), toast_text ? toast_text : "");
    t = host_CreateThread(0, 0, fb_post_worker, &g_post_job, 0, 0);
    if (t) host_CloseHandle(t);
    else __atomic_store_n(&g_fb.post_inflight, 0, __ATOMIC_RELEASE);
}

void PORT_MS_ABI faber_bridge_submit_stats_json(const char *json_stats_obj)
{
    void *t;
    if (!json_stats_obj || !json_stats_obj[0] || !g_fb.player_id[0] || !g_fb.stats_key[0]) return;
    if (__atomic_exchange_n(&g_fb.post_inflight, 1, __ATOMIC_ACQ_REL) != 0) return;
    fb_copy(g_post_job.path, sizeof(g_post_job.path), "/api/game_hubs");
    g_post_job.body[0] = 0;
    fb_append(g_post_job.body, sizeof(g_post_job.body), "{\"action\":\"save_game_stats\",\"player_id\":\"");
    fb_append(g_post_job.body, sizeof(g_post_job.body), g_fb.player_id);
    fb_append(g_post_job.body, sizeof(g_post_job.body), "\",\"game_id\":\"");
    fb_append(g_post_job.body, sizeof(g_post_job.body), g_fb.game_id);
    fb_append(g_post_job.body, sizeof(g_post_job.body), "\",\"stats\":");
    fb_append(g_post_job.body, sizeof(g_post_job.body), json_stats_obj);
    fb_append(g_post_job.body, sizeof(g_post_job.body), ",\"achievements\":{}}");
    g_post_job.toast[0] = 0;
    t = host_CreateThread(0, 0, fb_post_worker, &g_post_job, 0, 0);
    if (t) host_CloseHandle(t);
    else __atomic_store_n(&g_fb.post_inflight, 0, __ATOMIC_RELEASE);
}

void PORT_MS_ABI faber_bridge_update_presence(const char *mode, const char *map_name, const char *gametype,
    int players, int max_players, const char *detail)
{
    char line[256];
    if (!g_fb.presence_file[0]) return;
    line[0] = 0;
    fb_append(line, sizeof(line), mode ? mode : "menu");
    fb_append(line, sizeof(line), "|");
    fb_append(line, sizeof(line), map_name ? map_name : "");
    fb_append(line, sizeof(line), "|");
    fb_append(line, sizeof(line), gametype ? gametype : "");
    fb_append(line, sizeof(line), "|");
    fb_append_uint(line, sizeof(line), (unsigned long)(players > 0 ? players : 1));
    fb_append(line, sizeof(line), "|");
    fb_append_uint(line, sizeof(line), (unsigned long)(max_players > 0 ? max_players : 16));
    fb_append(line, sizeof(line), "|");
    fb_append(line, sizeof(line), detail ? detail : "");
    fb_append(line, sizeof(line), "\n");
    fb_write_file_text(g_fb.presence_file, line);
}

void PORT_MS_ABI faber_bridge_fetch_lobbies_async(void)
{
    void *t;
    if (__atomic_exchange_n(&g_fb.lobbies_inflight, 1, __ATOMIC_ACQ_REL) != 0) return;
    t = host_CreateThread(0, 0, fb_lobbies_worker, 0, 0, 0);
    if (t) host_CloseHandle(t);
    else __atomic_store_n(&g_fb.lobbies_inflight, 0, __ATOMIC_RELEASE);
}

int PORT_MS_ABI faber_bridge_get_lobbies(struct fb_online_lobby *out, int max_n)
{
    int n, i;
    if (!out || max_n <= 0) return 0;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    n = g_fb.lobby_count;
    if (n > max_n) n = max_n;
    for (i = 0; i < n; i++) out[i] = g_fb.lobbies[i];
    host_ReleaseSRWLockExclusive(&g_fb.lock);
    return n;
}

int PORT_MS_ABI faber_bridge_join_lobby_code(const char *code, const char **out_err)
{
    port_invite inv;
    int rc;
    if (!code || !code[0]) {
        if (out_err) *out_err = "Empty lobby code";
        return 0;
    }
    rc = port_invite_code_decode(code, &inv);
    if (rc != PORT_INVITE_CODE_OK) {
        if (out_err) *out_err = port_invite_code_message(rc);
        return 0;
    }
    rc = port_invite_accept(0, &inv);
    if (rc != PORT_INVITE_OK) {
        if (out_err) *out_err = port_invite_error_message(rc);
        return 0;
    }
    if (out_err) *out_err = "";
    return 1;
}

int PORT_MS_ABI faber_bridge_poll_pending_join(char *out_code, unsigned int cap)
{
    if (!g_fb.pending_join_code[0]) return 0;
    if (out_code && cap) fb_copy(out_code, cap, g_fb.pending_join_code);
    g_fb.pending_join_code[0] = 0;
    return 1;
}

void PORT_MS_ABI faber_bridge_host_public_heartbeat(const char *map_name, const char *gametype,
    int players, int max_players, int mythic_dlc, const char *difficulty)
{
    char code[PORT_INVITE_CODE_MAX];
    unsigned long now;
    void *t;
    if (!g_fb.public_host || !g_fb.player_id[0] || !g_fb.stats_key[0]) return;
    now = host_GetTickCount();
    if (now - g_fb.last_host_hb_ms < 15000u) return;
    if (port_invite_lobby_code(0, code, sizeof(code), 0) == 0) return;
    if (__atomic_exchange_n(&g_fb.post_inflight, 1, __ATOMIC_ACQ_REL) != 0) return;
    g_fb.last_host_hb_ms = now;
    fb_copy(g_post_job.path, sizeof(g_post_job.path), "/api/lobbies");
    g_post_job.body[0] = 0;
    fb_append(g_post_job.body, sizeof(g_post_job.body), "{\"action\":\"host_heartbeat\",\"player_id\":\"");
    fb_append(g_post_job.body, sizeof(g_post_job.body), g_fb.player_id);
    fb_append(g_post_job.body, sizeof(g_post_job.body), "\",\"gamertag\":\"");
    fb_append(g_post_job.body, sizeof(g_post_job.body), g_fb.gamertag[0] ? g_fb.gamertag : "Spartan");
    fb_append(g_post_job.body, sizeof(g_post_job.body), "\",\"edition\":\"");
    fb_append(g_post_job.body, sizeof(g_post_job.body), g_fb.game_id);
    fb_append(g_post_job.body, sizeof(g_post_job.body), "\",\"map_name\":\"");
    fb_append(g_post_job.body, sizeof(g_post_job.body), map_name ? map_name : "Lobby");
    fb_append(g_post_job.body, sizeof(g_post_job.body), "\",\"gametype\":\"");
    fb_append(g_post_job.body, sizeof(g_post_job.body), gametype ? gametype : "Custom Games");
    fb_append(g_post_job.body, sizeof(g_post_job.body), "\",\"players\":");
    fb_append_uint(g_post_job.body, sizeof(g_post_job.body), (unsigned long)(players > 0 ? players : 1));
    fb_append(g_post_job.body, sizeof(g_post_job.body), ",\"max_players\":");
    fb_append_uint(g_post_job.body, sizeof(g_post_job.body), (unsigned long)(max_players > 0 ? max_players : 16));
    fb_append(g_post_job.body, sizeof(g_post_job.body), ",\"mythic_dlc\":");
    fb_append_uint(g_post_job.body, sizeof(g_post_job.body), mythic_dlc ? 1ul : 0ul);
    fb_append(g_post_job.body, sizeof(g_post_job.body), ",\"difficulty\":\"");
    fb_append(g_post_job.body, sizeof(g_post_job.body), difficulty ? difficulty : "");
    fb_append(g_post_job.body, sizeof(g_post_job.body), "\",\"lobby_code\":\"");
    fb_append(g_post_job.body, sizeof(g_post_job.body), code);
    fb_append(g_post_job.body, sizeof(g_post_job.body), "\",\"connect_token\":\"");
    fb_append(g_post_job.body, sizeof(g_post_job.body), code);
    fb_append(g_post_job.body, sizeof(g_post_job.body), "\",\"nat_mode\":\"");
    fb_append(g_post_job.body, sizeof(g_post_job.body), g_fb.relay_auto ? "relay" : "direct");
    fb_append(g_post_job.body, sizeof(g_post_job.body), "\"}");
    g_post_job.toast[0] = 0;
    t = host_CreateThread(0, 0, fb_post_worker, &g_post_job, 0, 0);
    if (t) host_CloseHandle(t);
    else __atomic_store_n(&g_fb.post_inflight, 0, __ATOMIC_RELEASE);
}

void PORT_MS_ABI faber_bridge_notify(int kind, const char *title, const char *text, const char *detail)
{
    guide_toast_post(kind, title ? title : "", text ? text : "", detail ? detail : "", "");
}

/* ---- Native Blam UI Helpers (PC variant only) ---- */

static const struct {
    const char *title;
    const char *category;
    const char *desc;
    int is_vid;
} k_h3_ach_meta[] = {
    { "Landfall", "Campaign", "Completed the first mission of the Campaign.", 0 },
    { "Holdout", "Campaign", "Completed the second mission of the Campaign.", 0 },
    { "The Road", "Campaign", "Completed the third mission of the Campaign.", 0 },
    { "Assault", "Campaign", "Completed the fourth mission of the Campaign.", 0 },
    { "Cleansing", "Campaign", "Completed the fifth mission of the Campaign.", 0 },
    { "Refuge", "Campaign", "Completed the sixth mission of the Campaign.", 0 },
    { "Last Stand", "Campaign", "Completed the seventh mission of the Campaign.", 0 },
    { "The Key", "Campaign", "Completed the eighth mission of the Campaign.", 0 },
    { "Return", "Campaign", "Completed the final mission of the Campaign.", 0 },
    { "Campaign Complete: Normal", "Campaign", "Completed the Campaign on Normal difficulty.", 0 },
    { "Campaign Complete: Heroic", "Campaign", "Completed the Campaign on Heroic difficulty.", 0 },
    { "Campaign Complete: Legendary", "Campaign", "Completed the Campaign on Legendary difficulty.", 0 },
    { "Iron", "Campaign", "Claimed Iron skull.", 0 },
    { "Black Eye", "Campaign", "Claimed Black Eye skull.", 0 },
    { "Tough Luck", "Campaign", "Claimed Tough Luck skull.", 0 },
    { "Catch", "Campaign", "Claimed Catch skull.", 0 },
    { "Fog", "Campaign", "Claimed Fog skull.", 0 },
    { "Famine", "Campaign", "Claimed Famine skull.", 0 },
    { "Thunderstorm", "Campaign", "Claimed Thunderstorm skull.", 0 },
    { "Tilt", "Campaign", "Claimed Tilt skull.", 0 },
    { "Mythic", "Campaign", "Claimed Mythic skull.", 0 },
    { "Graduate", "Multiplayer", "Graduated from basic training.", 0 },
    { "UNSC Spartan", "Multiplayer", "Promoted to Sergeant.", 0 },
    { "Spartan Officer", "Multiplayer", "True veteran of many battles, you are a Spartan Officer.", 0 },
    { "Two for One", "Multiplayer", "Double Kill with a single Spartan Laser shot in ranked FFA.", 0 },
    { "Too Close to the Sun", "Multiplayer", "Destroyed a banshee with laser or missile pod.", 0 },
    { "Triple Kill", "Multiplayer", "Killed 3 enemies within 4 seconds in ranked FFA.", 0 },
    { "Overkill", "Multiplayer", "Killed 4 enemies within 4 seconds in ranked FFA.", 0 },
    { "Lee R Wilson Memorial", "Multiplayer", "Scored 5 grenade sticks in ranked FFA.", 0 },
    { "We're in for some Chop", "Multiplayer", "Destroyed an enemy vehicle with equipment.", 0 },
    { "Killing Frenzy", "Multiplayer", "Killed 10 enemies without dying in ranked FFA.", 0 },
    { "Steppin' Razor", "Multiplayer", "Triple Kill with the sword in ranked FFA.", 0 },
    { "Mongoose Mowdown", "Multiplayer", "Splattered an enemy with the mongoose in ranked FFA.", 0 },
    { "Up Close and Personal", "Multiplayer", "Killed 5 enemies by melee or assassination in ranked FFA.", 0 },
    { "Fear the Pink Mist", "Multiplayer", "Killed 5 enemies with the needler.", 0 },
    { "Headshot Honcho", "Multiplayer", "Killed 10 enemies with headshots.", 0 },
    { "Used Car Salesman", "Multiplayer", "Destroyed a vehicle with three enemies in it.", 0 },
    { "Marathon Man", "Campaign", "Accessed all Terminals in the Campaign.", 0 },
    { "MVP", "Multiplayer", "Earned the MVP in a ranked playlist.", 0 },
    { "Maybe Next Time Buddy", "Multiplayer", "Boarded the same vehicle within 10s of being boarded.", 0 },
    { "Guerilla", "Campaign", "Earned over 15,000 points on Sierra 117.", 0 },
    { "Demon", "Campaign", "Earned over 15,000 points on Crow's Nest.", 0 },
    { "Cavalier", "Campaign", "Earned over 15,000 points on Tsavo Highway.", 0 },
    { "Askar", "Campaign", "Earned over 15,000 points on The Storm.", 0 },
    { "Exterminator", "Campaign", "Earned over 15,000 points on Floodgate.", 0 },
    { "Ranger", "Campaign", "Earned over 50,000 points on The Ark.", 0 },
    { "Vanguard", "Campaign", "Earned over 50,000 points on The Covenant.", 0 },
    { "Orpheus", "Campaign", "Earned over 15,000 points on Cortana.", 0 },
    { "Reclaimer", "Campaign", "Earned over 15,000 points on Halo.", 0 },
    { "Vidmaster: Lightswitch", "Vidmaster", "Reach Lieutenant in any EXP playlist.", 1 },
    { "Vidmaster: 7 on the 7th", "Vidmaster", "Enter a playlist with 7 EXP on the 7th.", 1 },
    { "Vidmaster: Annual", "Vidmaster", "4-player Ghost run on Halo (Legendary, Iron).", 1 },
    { "Vidmaster: Brainpan", "Vidmaster", "Collect all Mythic map pack skulls.", 1 },
};

static const struct {
    const char *title;
    const char *category;
    const char *desc;
    int is_vid;
} k_odst_ach_meta[] = {
    { "Heal Up", "Campaign", "Found the first Medical Kiosk and healed yourself.", 0 },
    { "Tourist", "Campaign", "Accessed and downloaded the city map to your VISR.", 0 },
    { "Dark Times", "Campaign", "Killed 5 enemies while using VISR mode.", 0 },
    { "Boom, Headshot", "Campaign", "Got 10 automag headshot kills in any level.", 0 },
    { "Stunning!", "Campaign", "Stunned a vehicle with overcharged plasma pistol and killed driver.", 0 },
    { "Ewww, Sticky", "Campaign", "Got 5 sticky grenade kills in any level.", 0 },
    { "My Clothes!", "Campaign", "Plasma Pistol Overcharged and quickly killed 10 Brutes.", 0 },
    { "Pink and Deadly", "Campaign", "Got 10 Needler supercombine kills on any covenant.", 0 },
    { "Trading Down", "Campaign", "Traded weapons with a fellow character.", 0 },
    { "Headcase", "Campaign", "Finished any level with at least one Skull activated.", 0 },
    { "Tayari Plaza", "Campaign", "Completed Tayari Plaza.", 0 },
    { "Uplift Reserve", "Campaign", "Completed Uplift Reserve.", 0 },
    { "Kizingo Boulevard", "Campaign", "Completed Kizingo Blvd.", 0 },
    { "ONI Alpha Site", "Campaign", "Completed ONI Alpha Site.", 0 },
    { "NMPD HQ", "Campaign", "Completed NMPD HQ.", 0 },
    { "Kikowani Station", "Campaign", "Completed Kikowani Station.", 0 },
    { "Data Hive", "Campaign", "Completed Data Hive.", 0 },
    { "Coastal Highway", "Campaign", "Completed Coastal Highway.", 0 },
    { "Campaign Complete: Normal", "Campaign", "Completed the Campaign on Normal difficulty.", 0 },
    { "Campaign Complete: Heroic", "Campaign", "Completed the Campaign on Heroic difficulty.", 0 },
    { "Campaign Complete: Legendary", "Campaign", "Completed the Campaign on Legendary difficulty.", 0 },
    { "Junior Detective", "Campaign", "Found the first clue unraveling the mystery.", 0 },
    { "Gumshoe", "Campaign", "Found the 3rd clue unraveling the mystery.", 0 },
    { "Super Sleuth", "Campaign", "Found the final clue unraveling the mystery.", 0 },
    { "Wraith Killer", "Campaign", "Killed all Wraiths in Uplift Reserve.", 0 },
    { "Both Tubes", "Campaign", "Got 10 Rocket kills on Kizingo Boulevard.", 0 },
    { "Laser Blaster", "Campaign", "Got 10 Spartan Laser kills on ONI Alpha Site.", 0 },
    { "Dome Inspector", "Campaign", "Got 15 headshot kills on NMPD HQ.", 0 },
    { "I Like Fire", "Campaign", "Killed 10 enemies with the Flamethrower on Data Hive.", 0 },
    { "Good Samaritan", "Campaign", "Killed no Engineers in the city at night.", 0 },
    { "Naughty Naughty", "Campaign", "Killed 10 Engineers in the city at night.", 0 },
    { "Listener", "Campaign", "Found the first Audio Log.", 0 },
    { "Tuned In", "Campaign", "Found 3 Audio Logs.", 0 },
    { "All Ears", "Campaign", "Found 15 Audio Logs.", 0 },
    { "Audiophile", "Campaign", "Found all Audio Logs.", 0 },
    { "Be Like Marty", "Firefight", "Finished a full Firefight round without killing an enemy.", 0 },
    { "Firefight: Crater", "Firefight", "Scored over 200,000 points in Firefight on Crater.", 0 },
    { "Firefight: Lost Platoon", "Firefight", "Scored over 200,000 points in Firefight on Lost Platoon.", 0 },
    { "Firefight: Rally Point", "Firefight", "Scored over 200,000 points in Firefight on Rally Point.", 0 },
    { "Firefight: Security Zone", "Firefight", "Scored over 200,000 points in Firefight on Security Zone.", 0 },
    { "Firefight: Alpha Site", "Firefight", "Scored over 200,000 points in Firefight on Alpha Site.", 0 },
    { "Firefight: Windward", "Firefight", "Scored over 200,000 points in Firefight on Windward.", 0 },
    { "Firefight: Chasm Ten", "Firefight", "Scored over 200,000 points in Firefight on Chasm Ten.", 0 },
    { "Firefight: Last Exit", "Firefight", "Scored over 200,000 points in Firefight on Last Exit.", 0 },
    { "Vidmaster: Classic", "Vidmaster", "Finished any level solo Legendary, no shots or grenades.", 1 },
    { "Vidmaster: Endure", "Vidmaster", "Passed the 4th Set on 4-player Heroic Firefight.", 1 },
    { "Vidmaster: Deja Vu", "Vidmaster", "Completed Highway on 4P Legendary, Iron, no Hog/Tank.", 1 },
};

static void fb_trim_spaces(char *s)
{
    __SIZE_TYPE__ n, start = 0, i;
    if (!s) return;
    while (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n') start++;
    if (start > 0) {
        i = 0;
        while (s[start + i]) { s[i] = s[start + i]; i++; }
        s[i] = 0;
    }
    n = fb_strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) {
        s[--n] = 0;
    }
}

int PORT_MS_ABI faber_bridge_is_fetching_lobbies(void)
{
    return __atomic_load_n(&g_fb.lobbies_inflight, __ATOMIC_ACQUIRE) != 0;
}

int PORT_MS_ABI faber_bridge_copy_lobby_code(char *out_msg, unsigned int cap)
{
    char code[PORT_INVITE_CODE_MAX];
    const char *why = 0;
    if (out_msg && cap > 0) out_msg[0] = 0;
    if (g_fb.pure_x360_mode) return 0;
    if (port_invite_lobby_code(0, code, sizeof(code), &why) > 0 && code[0]) {
        port_clipboard_set(code);
        if (out_msg && cap > 0) {
            fb_copy(out_msg, cap, "Copied: ");
            fb_append(out_msg, cap, code);
        }
        return 1;
    }
    if (out_msg && cap > 0)
        fb_copy(out_msg, cap, (why && why[0]) ? why : "Enter a Multiplayer or Co-op lobby first");
    return 0;
}

int PORT_MS_ABI faber_bridge_join_clipboard_code(char *out_msg, unsigned int cap)
{
    char clip[PORT_CLIPBOARD_MAX];
    const char *err = 0;
    if (out_msg && cap > 0) out_msg[0] = 0;
    if (g_fb.pure_x360_mode) return 0;
    if (!port_clipboard_get(clip, sizeof(clip)) || !clip[0]) {
        if (out_msg && cap > 0) fb_copy(out_msg, cap, "Clipboard is empty");
        return 0;
    }
    fb_trim_spaces(clip);
    if (!clip[0]) {
        if (out_msg && cap > 0) fb_copy(out_msg, cap, "Clipboard has no lobby code");
        return 0;
    }
    if (faber_bridge_join_lobby_code(clip, &err)) {
        if (out_msg && cap > 0) fb_copy(out_msg, cap, "Joining lobby via FaberOnline...");
        return 1;
    }
    if (out_msg && cap > 0) {
        fb_copy(out_msg, cap, "Join failed: ");
        fb_append(out_msg, cap, (err && err[0]) ? err : "Invalid code");
    }
    return 0;
}

static struct {
    int spa_loaded;
    unsigned int spa_count;
    guide_achievement spa_items[GUIDE_ITEMS];
    int active;
    int tab_idx;
    int selected_row;
    int scroll_top;
    int hover_tab;
    int hover_row;
    int hover_btn;
} g_ach_ui = { 0, 0, {{0}}, 0, 0, 0, 0, -1, -1, -1 };

static void fb_ach_refresh_spa(int sync_if_changed)
{
    guide_achievement tmp_items[GUIDE_ITEMS];
    unsigned int cnt = port_guide_achievements(0, tmp_items, GUIDE_ITEMS);
    unsigned int j, total = 0, i;
    const fb_ach_def *defs;
    int changed = 0, spa_gs = 0;

    if (cnt == 0) return;

    host_AcquireSRWLockExclusive(&g_fb.lock);
    if (cnt > GUIDE_ITEMS) cnt = GUIDE_ITEMS;
    for (j = 0; j < cnt; j++) g_ach_ui.spa_items[j] = tmp_items[j];
    g_ach_ui.spa_count = cnt;
    g_ach_ui.spa_loaded = 1;
    g_fb.spa_backfilled = 1;

    defs = fb_catalog(&total);
    for (j = 0; j < cnt; j++) {
        if (!g_ach_ui.spa_items[j].earned) continue;
        spa_gs += (int)g_ach_ui.spa_items[j].gamerscore;
        if (fb_record_spa_id_locked(g_ach_ui.spa_items[j].id)) changed = 1;
        for (i = 0; i < total && i < sizeof(g_fb.unlocked); i++) {
            if (defs[i].xuid_ach_id == g_ach_ui.spa_items[j].id ||
                (g_ach_ui.spa_items[j].label[0] && fb_contains_i(g_ach_ui.spa_items[j].label, defs[i].match))) {
                if (!g_fb.unlocked[i]) { g_fb.unlocked[i] = 1; changed = 1; }
                break;
            }
        }
    }
    if (spa_gs > g_fb.spa_gamerscore) {
        g_fb.spa_gamerscore = spa_gs;
        changed = 1;
    }
    if (g_fb.spa_gamerscore > g_fb.game_gamerscore)
        g_fb.game_gamerscore = g_fb.spa_gamerscore;
    if (changed) fb_save_local_cache_locked();
    host_ReleaseSRWLockExclusive(&g_fb.lock);
    if (changed && sync_if_changed) fb_queue_sync_async();
}

static unsigned int fb_ach_find_spa_image(unsigned int ach_id, const char **out_desc, int *out_earned)
{
    unsigned int j;
    if (out_desc) *out_desc = 0;
    if (out_earned) *out_earned = 0;
    for (j = 0; j < g_ach_ui.spa_count && j < GUIDE_ITEMS; j++) {
        if (g_ach_ui.spa_items[j].id == ach_id) {
            if (out_desc && g_ach_ui.spa_items[j].description[0])
                *out_desc = g_ach_ui.spa_items[j].description;
            if (out_earned && g_ach_ui.spa_items[j].earned)
                *out_earned = 1;
            return g_ach_ui.spa_items[j].image_id;
        }
    }
    return 0;
}

int PORT_MS_ABI faber_bridge_get_achievements(struct fb_ach_entry *out, int max_n,
    int *out_unlocked, int *out_gs, int *out_max_gs)
{
    unsigned int total = 0, i, j;
    const fb_ach_def *defs = fb_catalog(&total);
    int unl = 0, gs = 0, max_gs = 0, wrote = 0;

    if (!g_ach_ui.spa_loaded || g_ach_ui.spa_count == 0)
        fb_ach_refresh_spa(0);

    host_AcquireSRWLockExclusive(&g_fb.lock);
    if (g_ach_ui.spa_count > 0) {
        for (j = 0; j < g_ach_ui.spa_count && j < GUIDE_ITEMS; j++) {
            const guide_achievement *s = &g_ach_ui.spa_items[j];
            int match_k = -1;
            int is_unl = s->earned ? 1 : 0;
            const char *title = s->label;
            const char *cat = "Campaign";
            const char *desc = s->description;
            int is_vid = 0;

            for (i = 0; i < total && i < sizeof(g_fb.unlocked); i++) {
                if (defs[i].xuid_ach_id == s->id ||
                    (s->label[0] && fb_contains_i(s->label, defs[i].match))) {
                    match_k = (int)i;
                    if (g_fb.unlocked[i]) is_unl = 1;
                    break;
                }
            }
            if (match_k >= 0) {
                if (!g_fb.is_odst && (unsigned int)match_k < sizeof(k_h3_ach_meta) / sizeof(k_h3_ach_meta[0])) {
                    if (!title[0]) title = k_h3_ach_meta[match_k].title;
                    cat = k_h3_ach_meta[match_k].category;
                    if (!desc[0]) desc = k_h3_ach_meta[match_k].desc;
                    is_vid = k_h3_ach_meta[match_k].is_vid;
                } else if (g_fb.is_odst && (unsigned int)match_k < sizeof(k_odst_ach_meta) / sizeof(k_odst_ach_meta[0])) {
                    if (!title[0]) title = k_odst_ach_meta[match_k].title;
                    cat = k_odst_ach_meta[match_k].category;
                    if (!desc[0]) desc = k_odst_ach_meta[match_k].desc;
                    is_vid = k_odst_ach_meta[match_k].is_vid;
                }
            } else if (fb_contains_i(title, "vidmaster")) {
                cat = "Vidmaster";
                is_vid = 1;
            } else if (g_fb.is_odst && (fb_contains_i(title, "firefight") || fb_contains_i(desc, "firefight") ||
                       (s->id >= 0x5E && s->id <= 0x6A))) {
                cat = "Firefight";
            } else if (!g_fb.is_odst && (fb_contains_i(desc, "ranked") || fb_contains_i(desc, "multiplayer") ||
                       fb_contains_i(desc, "matchmaking") || fb_contains_i(desc, "lone wolves") ||
                       (s->id >= 0x15 && s->id <= 0x31))) {
                cat = "Multiplayer";
            }

            max_gs += (int)s->gamerscore;
            if (is_unl) {
                unl++;
                gs += (int)s->gamerscore;
            }
            if (out && wrote < max_n) {
                out[wrote].ach_id = s->id;
                out[wrote].image_id = s->image_id;
                fb_copy(out[wrote].title, sizeof(out[wrote].title), title);
                fb_copy(out[wrote].category, sizeof(out[wrote].category), cat);
                fb_copy(out[wrote].desc, sizeof(out[wrote].desc), desc);
                out[wrote].points = (int)s->gamerscore;
                out[wrote].unlocked = is_unl;
                out[wrote].is_vidmaster = is_vid;
                wrote++;
            }
        }
    } else {
        for (i = 0; i < total && i < sizeof(g_fb.unlocked); i++) {
            const char *spa_desc = 0;
            int spa_earned = 0;
            unsigned int img_id = g_ach_ui.spa_loaded ? fb_ach_find_spa_image(defs[i].xuid_ach_id, &spa_desc, &spa_earned) : 0;
            int is_unl = (g_fb.unlocked[i] || spa_earned) ? 1 : 0;
            max_gs += (int)defs[i].points;
            if (is_unl) {
                unl++;
                gs += (int)defs[i].points;
            }
            if (out && wrote < max_n) {
                const char *title = defs[i].key;
                const char *cat = "Campaign";
                const char *desc = "";
                int is_vid = 0;
                if (!g_fb.is_odst && i < sizeof(k_h3_ach_meta) / sizeof(k_h3_ach_meta[0])) {
                    title = k_h3_ach_meta[i].title;
                    cat = k_h3_ach_meta[i].category;
                    desc = k_h3_ach_meta[i].desc;
                    is_vid = k_h3_ach_meta[i].is_vid;
                } else if (g_fb.is_odst && i < sizeof(k_odst_ach_meta) / sizeof(k_odst_ach_meta[0])) {
                    title = k_odst_ach_meta[i].title;
                    cat = k_odst_ach_meta[i].category;
                    desc = k_odst_ach_meta[i].desc;
                    is_vid = k_odst_ach_meta[i].is_vid;
                }
                if (spa_desc && spa_desc[0]) desc = spa_desc;
                out[wrote].ach_id = defs[i].xuid_ach_id;
                out[wrote].image_id = img_id;
                fb_copy(out[wrote].title, sizeof(out[wrote].title), title);
                fb_copy(out[wrote].category, sizeof(out[wrote].category), cat);
                fb_copy(out[wrote].desc, sizeof(out[wrote].desc), desc);
                out[wrote].points = (int)defs[i].points;
                out[wrote].unlocked = is_unl;
                out[wrote].is_vidmaster = is_vid;
                wrote++;
            }
        }
    }
    if (out_unlocked) *out_unlocked = unl;
    if (out_gs) *out_gs = g_fb.game_gamerscore > gs ? g_fb.game_gamerscore : gs;
    if (out_max_gs) *out_max_gs = max_gs > 0 ? max_gs : 1000;
    host_ReleaseSRWLockExclusive(&g_fb.lock);
    return wrote;
}

static int fb_ach_matches_tab(const struct fb_ach_entry *e, int tab)
{
    if (tab == 0) return 1;
    if (tab == 1) return fb_contains_i(e->category, "Campaign");
    if (tab == 2) return g_fb.is_odst ? fb_contains_i(e->category, "Firefight") : fb_contains_i(e->category, "Multiplayer");
    if (tab == 3) return e->is_vidmaster != 0;
    if (tab == 4) return e->unlocked != 0;
    if (tab == 5) return e->unlocked == 0;
    return 1;
}

void PORT_MS_ABI faber_native_achievements_open(void)
{
    if (g_fb.pure_x360_mode) return;
    if (__atomic_load_n(&g_fb.init_state, __ATOMIC_ACQUIRE) != 2) faber_bridge_init();
    fb_ach_refresh_spa(1);
    host_AcquireSRWLockExclusive(&g_fb.lock);
    g_ach_ui.active = 1;
    g_ach_ui.selected_row = 0;
    g_ach_ui.scroll_top = 0;
    g_ach_ui.hover_tab = -1;
    g_ach_ui.hover_row = -1;
    g_ach_ui.hover_btn = -1;
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

void PORT_MS_ABI faber_native_achievements_close(void)
{
    host_AcquireSRWLockExclusive(&g_fb.lock);
    g_ach_ui.active = 0;
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

int PORT_MS_ABI faber_native_achievements_is_active(void)
{
    return (!g_fb.pure_x360_mode && g_ach_ui.active) ? 1 : 0;
}

void PORT_MS_ABI faber_native_achievements_get_view(struct fb_ach_view *out)
{
    struct fb_ach_entry all[64];
    int n, unl = 0, gs = 0, max_gs = 0;
    if (!out) return;
    n = faber_bridge_get_achievements(all, 64, &unl, &gs, &max_gs);
    host_AcquireSRWLockExclusive(&g_fb.lock);
    out->active = g_ach_ui.active;
    out->is_odst = g_fb.is_odst;
    out->tab_idx = g_ach_ui.tab_idx;
    out->selected_row = g_ach_ui.selected_row;
    out->scroll_top = g_ach_ui.scroll_top;
    out->hover_tab = g_ach_ui.hover_tab;
    out->hover_row = g_ach_ui.hover_row;
    out->hover_btn = g_ach_ui.hover_btn;
    out->total_count = n;
    out->unlocked_count = unl;
    out->gs = gs;
    out->max_gs = max_gs;
    out->vidmaster_count = g_fb.vidmasters_done;
    out->vidmaster_total = 7;
    out->recon_unlocked = g_fb.recon_unlocked;
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

int PORT_MS_ABI faber_native_achievements_get_rows(struct fb_ach_entry *out, int max_n)
{
    struct fb_ach_entry all[64];
    int n, i, wrote = 0, tab;
    n = faber_bridge_get_achievements(all, 64, 0, 0, 0);
    host_AcquireSRWLockExclusive(&g_fb.lock);
    tab = g_ach_ui.tab_idx;
    host_ReleaseSRWLockExclusive(&g_fb.lock);
    for (i = 0; i < n && wrote < max_n; i++) {
        if (fb_ach_matches_tab(&all[i], tab)) {
            if (out) out[wrote] = all[i];
            wrote++;
        }
    }
    return wrote;
}

void PORT_MS_ABI faber_native_achievements_nav(int delta_row, int delta_tab)
{
    struct fb_ach_entry rows[64];
    int n;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    if (delta_tab != 0) {
        g_ach_ui.tab_idx = (g_ach_ui.tab_idx + delta_tab + 6) % 6;
        g_ach_ui.selected_row = 0;
        g_ach_ui.scroll_top = 0;
    }
    host_ReleaseSRWLockExclusive(&g_fb.lock);
    n = faber_native_achievements_get_rows(rows, 64);
    host_AcquireSRWLockExclusive(&g_fb.lock);
    if (n <= 0) {
        g_ach_ui.selected_row = 0;
        g_ach_ui.scroll_top = 0;
    } else {
        g_ach_ui.selected_row += delta_row;
        if (g_ach_ui.selected_row < 0) g_ach_ui.selected_row = 0;
        if (g_ach_ui.selected_row >= n) g_ach_ui.selected_row = n - 1;
        if (g_ach_ui.selected_row < g_ach_ui.scroll_top)
            g_ach_ui.scroll_top = g_ach_ui.selected_row;
        if (g_ach_ui.selected_row >= g_ach_ui.scroll_top + FB_ACH_VISIBLE_ROWS)
            g_ach_ui.scroll_top = g_ach_ui.selected_row - FB_ACH_VISIBLE_ROWS + 1;
        if (g_ach_ui.scroll_top + FB_ACH_VISIBLE_ROWS > n)
            g_ach_ui.scroll_top = n > FB_ACH_VISIBLE_ROWS ? n - FB_ACH_VISIBLE_ROWS : 0;
    }
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

int PORT_MS_ABI faber_native_achievements_key(unsigned int vk, unsigned int ch, int down)
{
    (void)ch;
    if (!faber_native_achievements_is_active()) return 0;
    if (!down) return 1;
    switch (vk) {
    case 0x1bu:
    case 0x08u:
        faber_native_achievements_close();
        return 1;
    case 0x26u:
    case 'W':
        faber_native_achievements_nav(-1, 0);
        return 1;
    case 0x28u:
    case 'S':
        faber_native_achievements_nav(1, 0);
        return 1;
    case 0x21u:
        faber_native_achievements_nav(-FB_ACH_VISIBLE_ROWS, 0);
        return 1;
    case 0x22u:
        faber_native_achievements_nav(FB_ACH_VISIBLE_ROWS, 0);
        return 1;
    case 0x25u:
    case 'A':
    case 'Q':
        faber_native_achievements_nav(0, -1);
        return 1;
    case 0x27u:
    case 'D':
    case 'E':
        faber_native_achievements_nav(0, 1);
        return 1;
    case 0x23u:
        faber_native_achievements_nav(999, 0);
        return 1;
    default:
        break;
    }
    return 1;
}

int PORT_MS_ABI faber_native_achievements_pointer(int kind, int button, float ax, float ay, int wheel)
{
    int ht = -1, hr = -1, hb = -1;
    const float tx_start = 94.0f, tw = 158.0f;
    if (!faber_native_achievements_is_active()) return 0;
    if (kind == 2) {
        faber_native_achievements_nav(wheel > 0 ? -3 : 3, 0);
        return 1;
    }
    if (kind == 1 && button == 3) {
        faber_native_achievements_close();
        return 1;
    }
    if (ay >= 108.0f && ay <= 138.0f && ax >= tx_start && ax < tx_start + tw * 6.0f) {
        ht = (int)((ax - tx_start) / tw);
        if (ht < 0 || ht >= 6) ht = -1;
    }
    if (ay >= 144.0f && ay < 144.0f + (float)FB_ACH_VISIBLE_ROWS * 36.0f && ax >= 52.0f && ax <= 1094.0f) {
        hr = (int)((ay - 144.0f) / 36.0f);
    }
    if (ay >= 562.0f && ay <= 598.0f && ax >= 960.0f && ax <= 1100.0f) {
        hb = 0;
    }
    if (kind == 0) {
        host_AcquireSRWLockExclusive(&g_fb.lock);
        g_ach_ui.hover_tab = ht;
        g_ach_ui.hover_row = hr;
        g_ach_ui.hover_btn = hb;
        host_ReleaseSRWLockExclusive(&g_fb.lock);
        return 1;
    }
    if (kind == 1 && button == 1) {
        if (ht >= 0) {
            host_AcquireSRWLockExclusive(&g_fb.lock);
            g_ach_ui.tab_idx = ht;
            g_ach_ui.selected_row = 0;
            g_ach_ui.scroll_top = 0;
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            return 1;
        }
        if (hr >= 0) {
            struct fb_ach_entry rows[64];
            int n = faber_native_achievements_get_rows(rows, 64);
            host_AcquireSRWLockExclusive(&g_fb.lock);
            if (g_ach_ui.scroll_top + hr >= 0 && g_ach_ui.scroll_top + hr < n)
                g_ach_ui.selected_row = g_ach_ui.scroll_top + hr;
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            return 1;
        }
        if (hb == 0) {
            faber_native_achievements_close();
            return 1;
        }
    }
    return 1;
}

/* ---- OpenCE-Layout Native Server Browser State & Input Engine ---- */

static struct {
    int initialized;
    int active;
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
    int hover_tab;
    int hover_col;
    int hover_row;
    int hover_btn;
    int pending_action;
    int pending_lan_squad;
    int last_click_row;
    unsigned long last_click_ms;
    char paste_buf[180];
    char notice[128];
    unsigned long notice_ms;
    int lan_count;
    struct fb_lan_entry lan_entries[FB_MAX_LAN_LOBBIES];
} g_br;

static int fb_br_tab_count(void) { return g_fb.is_odst ? 5 : 6; }

static void fb_br_set_notice(const char *msg)
{
    fb_copy(g_br.notice, sizeof(g_br.notice), msg ? msg : "");
    g_br.notice_ms = host_GetTickCount();
}

static int fb_br_ci_cmp(const char *a, const char *b)
{
    while (*a && *b) {
        int ca = (int)(unsigned char)fb_lower(*a);
        int cb = (int)(unsigned char)fb_lower(*b);
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static int fb_br_row_matches_mode(const struct fb_browser_row *r, int mode_idx)
{
    if (mode_idx == 0) return 1;
    if (mode_idx == 1) return r->is_dedicated ? 1 : 0;
    if (g_fb.is_odst) {
        if (mode_idx == 2) return fb_contains_i(r->gametype, "firefight") || fb_contains_i(r->gametype, "survival");
        if (mode_idx == 3) return fb_contains_i(r->gametype, "co-op") || fb_contains_i(r->gametype, "coop") || fb_contains_i(r->gametype, "campaign");
        if (mode_idx == 4) return r->is_lan ? 1 : 0;
    } else {
        if (mode_idx == 2) return fb_contains_i(r->gametype, "multi") || fb_contains_i(r->gametype, "mp") ||
                                  fb_contains_i(r->gametype, "slayer") || fb_contains_i(r->gametype, "ctf") ||
                                  fb_contains_i(r->gametype, "custom") || fb_contains_i(r->gametype, "odd") ||
                                  fb_contains_i(r->gametype, "king") || fb_contains_i(r->gametype, "swat");
        if (mode_idx == 3) return fb_contains_i(r->gametype, "co-op") || fb_contains_i(r->gametype, "coop") || fb_contains_i(r->gametype, "campaign");
        if (mode_idx == 4) return fb_contains_i(r->gametype, "forge") || fb_contains_i(r->gametype, "editor");
        if (mode_idx == 5) return r->is_lan ? 1 : 0;
    }
    return 1;
}

static int fb_br_row_less(const struct fb_browser_row *a, const struct fb_browser_row *b, int col, int asc)
{
    int cmp = 0;
    switch (col) {
    case 1: cmp = fb_br_ci_cmp(a->map_name, b->map_name); break;
    case 2: cmp = fb_br_ci_cmp(a->gametype, b->gametype); break;
    case 3: cmp = a->players - b->players; break;
    case 4: {
        int pa = (a->ping_ms > 0) ? a->ping_ms : 9999;
        int pb = (b->ping_ms > 0) ? b->ping_ms : 9999;
        cmp = pa - pb;
        break;
    }
    default:
        cmp = fb_br_ci_cmp(a->title, b->title);
        break;
    }
    if (cmp == 0) cmp = fb_br_ci_cmp(a->title, b->title);
    return asc ? (cmp < 0) : (cmp > 0);
}

static int fb_br_build_rows_locked(struct fb_browser_row *out, int max_n,
    int *out_total_players, int *out_dedi_count)
{
    int n = 0, i, j, tp = 0, dc = 0;
    for (i = 0; i < g_br.lan_count && n < max_n; i++) {
        struct fb_browser_row r;
        __builtin_memset(&r, 0, sizeof(r));
        r.is_lan = 1;
        r.lan_squad_index = g_br.lan_entries[i].squad_index;
        r.is_dedicated = 0;
        r.is_locked = g_br.lan_entries[i].is_locked;
        r.players = g_br.lan_entries[i].players;
        r.max_players = g_br.lan_entries[i].max_players > 0 ? g_br.lan_entries[i].max_players : (g_fb.is_odst ? 4 : 16);
        r.ping_ms = 1;
        fb_copy(r.title, sizeof(r.title), g_br.lan_entries[i].title[0] ? g_br.lan_entries[i].title : g_br.lan_entries[i].host);
        fb_copy(r.host, sizeof(r.host), g_br.lan_entries[i].host);
        fb_copy(r.map_name, sizeof(r.map_name), g_br.lan_entries[i].map_name[0] ? g_br.lan_entries[i].map_name : "Unknown");
        fb_copy(r.gametype, sizeof(r.gametype), g_br.lan_entries[i].gametype[0] ? g_br.lan_entries[i].gametype : "System Link");
        fb_copy(r.nat_mode, sizeof(r.nat_mode), "LAN");
        fb_copy(r.region, sizeof(r.region), "LAN");
        fb_copy(r.source, sizeof(r.source), "System Link");
        fb_copy(r.rules, sizeof(r.rules), "Local Network Session");
        if (!fb_br_row_matches_mode(&r, g_br.mode_idx)) continue;
        if (g_br.filter_dedicated_only) continue;
        if (g_br.filter_hide_full && r.players >= r.max_players) continue;
        if (g_br.filter_hide_empty && r.players <= 0) continue;
        if (g_br.filter_hide_locked && r.is_locked) continue;
        tp += r.players;
        out[n++] = r;
    }
    for (i = 0; i < g_fb.lobby_count && n < max_n; i++) {
        const struct fb_online_lobby *l = &g_fb.lobbies[i];
        struct fb_browser_row r;
        __builtin_memset(&r, 0, sizeof(r));
        r.is_lan = 0;
        r.lan_squad_index = -1;
        r.is_dedicated = l->is_dedicated;
        r.is_locked = l->is_locked;
        r.players = l->players;
        r.max_players = l->max_players > 0 ? l->max_players : (g_fb.is_odst ? 4 : 16);
        r.ping_ms = l->ping_ms;
        r.mythic_dlc = l->mythic_dlc;
        fb_copy(r.title, sizeof(r.title), l->title[0] ? l->title : (l->host_gamertag[0] ? l->host_gamertag : "Online Lobby"));
        fb_copy(r.host, sizeof(r.host), l->host_gamertag[0] ? l->host_gamertag : "Host");
        fb_copy(r.map_name, sizeof(r.map_name), l->map_name[0] ? l->map_name : "Unknown");
        fb_copy(r.gametype, sizeof(r.gametype), l->gametype[0] ? l->gametype : (g_fb.is_odst ? "Firefight" : "Custom Game"));
        fb_copy(r.nat_mode, sizeof(r.nat_mode), l->nat_mode[0] ? l->nat_mode : "relay");
        fb_copy(r.difficulty, sizeof(r.difficulty), l->difficulty);
        fb_copy(r.region, sizeof(r.region), l->region[0] ? l->region : "AUTO");
        fb_copy(r.source, sizeof(r.source), l->source[0] ? l->source : "halostats.cc");
        fb_copy(r.rules, sizeof(r.rules), l->rules[0] ? l->rules : (l->mythic_dlc ? "Mythic DLC Required" : "Standard Rules"));
        fb_copy(r.lobby_code, sizeof(r.lobby_code), l->lobby_code);
        if (!fb_br_row_matches_mode(&r, g_br.mode_idx)) continue;
        if (g_br.filter_dedicated_only && !r.is_dedicated) continue;
        if (g_br.filter_hide_full && r.players >= r.max_players) continue;
        if (g_br.filter_hide_empty && r.players <= 0) continue;
        if (g_br.filter_hide_locked && r.is_locked) continue;
        tp += r.players;
        if (r.is_dedicated) dc++;
        out[n++] = r;
    }
    for (i = 1; i < n; i++) {
        struct fb_browser_row key = out[i];
        j = i - 1;
        while (j >= 0 && fb_br_row_less(&key, &out[j], g_br.sort_col, g_br.sort_asc)) {
            out[j + 1] = out[j];
            j--;
        }
        out[j + 1] = key;
    }
    if (out_total_players) *out_total_players = tp;
    if (out_dedi_count) *out_dedi_count = dc;
    return n;
}

static void fb_br_clamp_scroll_locked(int count)
{
    if (count <= 0) {
        g_br.selected_row = 0;
        g_br.scroll_top = 0;
        return;
    }
    if (g_br.selected_row < 0) g_br.selected_row = 0;
    if (g_br.selected_row >= count) g_br.selected_row = count - 1;
    if (g_br.selected_row < g_br.scroll_top) g_br.scroll_top = g_br.selected_row;
    if (g_br.selected_row >= g_br.scroll_top + FB_BROWSER_VISIBLE_ROWS)
        g_br.scroll_top = g_br.selected_row - FB_BROWSER_VISIBLE_ROWS + 1;
    if (g_br.scroll_top < 0) g_br.scroll_top = 0;
    if (count > FB_BROWSER_VISIBLE_ROWS && g_br.scroll_top > count - FB_BROWSER_VISIBLE_ROWS)
        g_br.scroll_top = count - FB_BROWSER_VISIBLE_ROWS;
}

void PORT_MS_ABI faber_native_browser_open(void)
{
    if (g_fb.pure_x360_mode) return;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    g_br.active = 1;
    g_br.filters_open = 0;
    g_br.paste_open = 0;
    g_br.hover_tab = -1;
    g_br.hover_col = -1;
    g_br.hover_row = -1;
    g_br.hover_btn = -1;
    g_br.pending_action = 0;
    g_br.pending_lan_squad = -1;
    if (!g_br.initialized) { g_br.initialized = 1; g_br.sort_col = 3; g_br.sort_asc = 0; }
    host_ReleaseSRWLockExclusive(&g_fb.lock);
    fb_br_set_notice("Refreshing servers from halostats.cc...");
    faber_bridge_fetch_lobbies_async();
}

void PORT_MS_ABI faber_native_browser_close(void)
{
    host_AcquireSRWLockExclusive(&g_fb.lock);
    g_br.active = 0;
    g_br.filters_open = 0;
    g_br.paste_open = 0;
    g_br.pending_action = 0;
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

int PORT_MS_ABI faber_native_browser_is_active(void)
{
    if (g_fb.pure_x360_mode) return 0;
    return __atomic_load_n(&g_br.active, __ATOMIC_ACQUIRE) != 0;
}

void PORT_MS_ABI faber_native_browser_set_lan(const struct fb_lan_entry *entries, int count)
{
    int i;
    if (count < 0) count = 0;
    if (count > FB_MAX_LAN_LOBBIES) count = FB_MAX_LAN_LOBBIES;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    for (i = 0; i < count; i++) g_br.lan_entries[i] = entries[i];
    g_br.lan_count = count;
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

void PORT_MS_ABI faber_native_browser_get_view(struct fb_browser_view *out)
{
    int i;
    if (!out) return;
    __builtin_memset(out, 0, sizeof(*out));
    host_AcquireSRWLockExclusive(&g_fb.lock);
    out->active = g_br.active;
    out->is_odst = g_fb.is_odst;
    out->mode_idx = g_br.mode_idx;
    out->sort_col = g_br.sort_col;
    out->sort_asc = g_br.sort_asc;
    out->selected_row = g_br.selected_row;
    out->scroll_top = g_br.scroll_top;
    out->filters_open = g_br.filters_open;
    out->filters_cursor = g_br.filters_cursor;
    out->paste_open = g_br.paste_open;
    out->filter_hide_full = g_br.filter_hide_full;
    out->filter_hide_empty = g_br.filter_hide_empty;
    out->filter_hide_locked = g_br.filter_hide_locked;
    out->filter_dedicated_only = g_br.filter_dedicated_only;
    out->public_host = g_fb.public_host;
    out->fetching = __atomic_load_n(&g_fb.lobbies_inflight, __ATOMIC_ACQUIRE) != 0;
    out->hover_tab = g_br.hover_tab;
    out->hover_col = g_br.hover_col;
    out->hover_row = g_br.hover_row;
    out->hover_btn = g_br.hover_btn;
    fb_copy(out->paste_buf, sizeof(out->paste_buf), g_br.paste_buf);
    fb_copy(out->notice, sizeof(out->notice), g_br.notice);
    out->notice_ms = g_br.notice_ms;
    out->lan_count = g_br.lan_count;
    for (i = 0; i < g_br.lan_count; i++) out->lan_entries[i] = g_br.lan_entries[i];
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

int PORT_MS_ABI faber_native_browser_get_rows(struct fb_browser_row *out, int max_n,
    int *out_total_players, int *out_dedi_count)
{
    int n;
    if (!out || max_n <= 0) return 0;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    n = fb_br_build_rows_locked(out, max_n, out_total_players, out_dedi_count);
    fb_br_clamp_scroll_locked(n);
    host_ReleaseSRWLockExclusive(&g_fb.lock);
    return n;
}

int PORT_MS_ABI faber_native_browser_poll_action(int *out_action, int *out_lan_squad)
{
    int act = 0, sq = -1;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    act = g_br.pending_action;
    sq = g_br.pending_lan_squad;
    g_br.pending_action = 0;
    g_br.pending_lan_squad = -1;
    host_ReleaseSRWLockExclusive(&g_fb.lock);
    if (out_action) *out_action = act;
    if (out_lan_squad) *out_lan_squad = sq;
    return act != 0;
}

void PORT_MS_ABI faber_native_browser_nav(int delta_row, int delta_mode)
{
    struct fb_browser_row rows[FB_MAX_BROWSER_ROWS];
    int n;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    if (g_br.filters_open) {
        if (delta_row != 0)
            g_br.filters_cursor = (g_br.filters_cursor + delta_row + 4) % 4;
        host_ReleaseSRWLockExclusive(&g_fb.lock);
        return;
    }
    if (g_br.paste_open) {
        host_ReleaseSRWLockExclusive(&g_fb.lock);
        return;
    }
    if (delta_mode != 0) {
        int tc = fb_br_tab_count();
        g_br.mode_idx = (g_br.mode_idx + delta_mode + tc) % tc;
        g_br.selected_row = 0;
        g_br.scroll_top = 0;
    }
    n = fb_br_build_rows_locked(rows, FB_MAX_BROWSER_ROWS, 0, 0);
    if (delta_row != 0) {
        g_br.selected_row += delta_row;
    }
    fb_br_clamp_scroll_locked(n);
    host_ReleaseSRWLockExclusive(&g_fb.lock);
}

static void fb_br_join_selected(void)
{
    struct fb_browser_row rows[FB_MAX_BROWSER_ROWS];
    struct fb_browser_row sel;
    int n, have = 0;
    host_AcquireSRWLockExclusive(&g_fb.lock);
    n = fb_br_build_rows_locked(rows, FB_MAX_BROWSER_ROWS, 0, 0);
    fb_br_clamp_scroll_locked(n);
    if (n > 0 && g_br.selected_row >= 0 && g_br.selected_row < n) {
        sel = rows[g_br.selected_row];
        have = 1;
        if (sel.is_lan) {
            g_br.pending_action = 2;
            g_br.pending_lan_squad = sel.lan_squad_index;
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            return;
        }
    }
    host_ReleaseSRWLockExclusive(&g_fb.lock);
    if (!have) {
        fb_br_set_notice("No server selected");
        return;
    }
    {
        const char *err = 0;
        if (sel.lobby_code[0] && faber_bridge_join_lobby_code(sel.lobby_code, &err)) {
            host_AcquireSRWLockExclusive(&g_fb.lock);
            g_br.pending_action = 1;
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            fb_br_set_notice("Joining lobby via FaberOnline...");
        } else {
            char msg[128];
            fb_copy(msg, sizeof(msg), "Join failed: ");
            fb_append(msg, sizeof(msg), (err && err[0]) ? err : "Invalid code");
            fb_br_set_notice(msg);
        }
    }
}

void PORT_MS_ABI faber_native_browser_cmd(int cmd)
{
    if (cmd == 0) {
        if (g_br.filters_open) {
            host_AcquireSRWLockExclusive(&g_fb.lock);
            switch (g_br.filters_cursor) {
            case 0: g_br.filter_hide_full = !g_br.filter_hide_full; break;
            case 1: g_br.filter_hide_empty = !g_br.filter_hide_empty; break;
            case 2: g_br.filter_hide_locked = !g_br.filter_hide_locked; break;
            case 3: g_br.filter_dedicated_only = !g_br.filter_dedicated_only; break;
            }
            g_br.selected_row = 0;
            g_br.scroll_top = 0;
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            return;
        }
        if (g_br.paste_open) {
            char code[180];
            const char *err = 0;
            host_AcquireSRWLockExclusive(&g_fb.lock);
            fb_copy(code, sizeof(code), g_br.paste_buf);
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            fb_trim_spaces(code);
            if (code[0] && faber_bridge_join_lobby_code(code, &err)) {
                host_AcquireSRWLockExclusive(&g_fb.lock);
                g_br.paste_open = 0;
                g_br.pending_action = 1;
                host_ReleaseSRWLockExclusive(&g_fb.lock);
            } else {
                char msg[128];
                fb_copy(msg, sizeof(msg), "Code failed: ");
                fb_append(msg, sizeof(msg), (err && err[0]) ? err : "Enter a valid lobby code");
                fb_br_set_notice(msg);
            }
            return;
        }
        fb_br_join_selected();
    } else if (cmd == 1) {
        host_AcquireSRWLockExclusive(&g_fb.lock);
        if (g_br.paste_open) { g_br.paste_open = 0; }
        else if (g_br.filters_open) { g_br.filters_open = 0; }
        else { g_br.pending_action = 1; }
        host_ReleaseSRWLockExclusive(&g_fb.lock);
    } else if (cmd == 2) {
        fb_br_set_notice("Refreshing servers from halostats.cc...");
        faber_bridge_fetch_lobbies_async();
    } else if (cmd == 3) {
        host_AcquireSRWLockExclusive(&g_fb.lock);
        g_br.paste_open = 0;
        g_br.filters_open = !g_br.filters_open;
        g_br.filters_cursor = 0;
        host_ReleaseSRWLockExclusive(&g_fb.lock);
    } else if (cmd == 4) {
        char clip[180];
        host_AcquireSRWLockExclusive(&g_fb.lock);
        g_br.filters_open = 0;
        g_br.paste_open = !g_br.paste_open;
        if (g_br.paste_open && !g_br.paste_buf[0] && port_clipboard_get(clip, sizeof(clip)) && clip[0]) {
            fb_trim_spaces(clip);
            fb_copy(g_br.paste_buf, sizeof(g_br.paste_buf), clip);
        }
        host_ReleaseSRWLockExclusive(&g_fb.lock);
    } else if (cmd == 5) {
        int next = !faber_bridge_public_host_enabled();
        faber_bridge_set_public_host(next);
        fb_br_set_notice(next ? "Public Hosting ENABLED (FaberRelay CGNAT)" : "Public Hosting DISABLED");
    } else if (cmd == 6) {
        char clip[180];
        if (port_clipboard_get(clip, sizeof(clip)) && clip[0]) {
            fb_trim_spaces(clip);
            host_AcquireSRWLockExclusive(&g_fb.lock);
            fb_copy(g_br.paste_buf, sizeof(g_br.paste_buf), clip);
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            fb_br_set_notice("Pasted lobby code from clipboard");
        } else {
            fb_br_set_notice("Clipboard is empty");
        }
    } else if (cmd == 7) {
        host_AcquireSRWLockExclusive(&g_fb.lock);
        g_br.sort_col = (g_br.sort_col + 1) % 5;
        g_br.sort_asc = (g_br.sort_col < 3) ? 1 : 0;
        host_ReleaseSRWLockExclusive(&g_fb.lock);
    }
}

int PORT_MS_ABI faber_native_browser_key(unsigned int vk, unsigned int ch, int down)
{
    if (!faber_native_browser_is_active()) return 0;
    if (!down) return 1;
    if (ch != 0) {
        if (g_br.paste_open) {
            if (ch == 22u) {
                faber_native_browser_cmd(6);
                return 1;
            }
            if (ch >= 32u && ch < 127u) {
                host_AcquireSRWLockExclusive(&g_fb.lock);
                __SIZE_TYPE__ len = fb_strlen(g_br.paste_buf);
                if (len + 1 < sizeof(g_br.paste_buf)) {
                    g_br.paste_buf[len] = (char)ch;
                    g_br.paste_buf[len + 1] = 0;
                }
                host_ReleaseSRWLockExclusive(&g_fb.lock);
            }
        }
        return 1;
    }
    if (g_br.paste_open) {
        if (vk == 0x1bu) { faber_native_browser_cmd(1); return 1; }
        if (vk == 0x0du) { faber_native_browser_cmd(0); return 1; }
        if (vk == 0x08u) {
            host_AcquireSRWLockExclusive(&g_fb.lock);
            __SIZE_TYPE__ len = fb_strlen(g_br.paste_buf);
            if (len > 0) g_br.paste_buf[len - 1] = 0;
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            return 1;
        }
        return 1;
    }
    switch (vk) {
    case 0x26u: faber_native_browser_nav(-1, 0); return 1;
    case 0x28u: faber_native_browser_nav(1, 0); return 1;
    case 0x21u: faber_native_browser_nav(-FB_BROWSER_VISIBLE_ROWS, 0); return 1;
    case 0x22u: faber_native_browser_nav(FB_BROWSER_VISIBLE_ROWS, 0); return 1;
    case 0x25u: faber_native_browser_nav(0, -1); return 1;
    case 0x27u: faber_native_browser_nav(0, 1); return 1;
    case 0x09u: faber_native_browser_nav(0, 1); return 1;
    case 0x0du: faber_native_browser_cmd(0); return 1;
    case 0x1bu: faber_native_browser_cmd(1); return 1;
    case 'R':   faber_native_browser_cmd(2); return 1;
    case 0x74u: faber_native_browser_cmd(2); return 1; /* F5 */
    case 'F':   faber_native_browser_cmd(3); return 1;
    case 'V':   faber_native_browser_cmd(4); return 1;
    case 'H':   faber_native_browser_cmd(5); return 1;
    case 'S':   faber_native_browser_cmd(7); return 1;
    default: break;
    }
    return 1;
}

int PORT_MS_ABI faber_native_browser_pointer(int kind, int button, float ax, float ay, int wheel)
{
    int i, tc, ht = -1, hc = -1, hr = -1, hb = -1;
    const float col_x[6] = { 56.0f, 496.0f, 696.0f, 880.0f, 996.0f, 1096.0f };
    if (!faber_native_browser_is_active()) return 0;

    if (kind == 2) {
        faber_native_browser_nav(wheel > 0 ? -3 : 3, 0);
        return 1;
    }
    if (kind == 1 && button == 3) {
        faber_native_browser_cmd(1);
        return 1;
    }

    if (g_br.filters_open) {
        if (kind == 1 && button == 1) {
            if (ax >= 386.0f && ax <= 766.0f) {
                for (i = 0; i < 4; i++) {
                    float ry = 245.0f + (float)i * 36.0f;
                    if (ay >= ry && ay <= ry + 30.0f) {
                        host_AcquireSRWLockExclusive(&g_fb.lock);
                        g_br.filters_cursor = i;
                        host_ReleaseSRWLockExclusive(&g_fb.lock);
                        faber_native_browser_cmd(0);
                        return 1;
                    }
                }
            }
            if ((ax >= 516.0f && ax <= 636.0f && ay >= 406.0f && ay <= 438.0f) ||
                ax < 366.0f || ax > 786.0f || ay < 185.0f || ay > 455.0f) {
                faber_native_browser_cmd(1);
            }
        }
        return 1;
    }

    if (g_br.paste_open) {
        if (kind == 1 && button == 1) {
            if (ay >= 360.0f && ay <= 394.0f) {
                if (ax >= 330.0f && ax <= 480.0f) faber_native_browser_cmd(0);
                else if (ax >= 496.0f && ax <= 656.0f) faber_native_browser_cmd(6);
                else if (ax >= 672.0f && ax <= 822.0f) faber_native_browser_cmd(1);
            } else if (ax < 306.0f || ax > 846.0f || ay < 215.0f || ay > 425.0f) {
                faber_native_browser_cmd(1);
            }
        }
        return 1;
    }

    tc = fb_br_tab_count();
    if (ay >= 100.0f && ay <= 130.0f && ax >= 96.0f && ax <= 1056.0f) {
        float tw = (1056.0f - 96.0f) / (float)tc;
        ht = (int)((ax - 96.0f) / tw);
        if (ht >= tc) ht = tc - 1;
    }
    if (ay >= 134.0f && ay <= 160.0f && ax >= 56.0f && ax <= 1096.0f) {
        for (i = 0; i < 5; i++) {
            if (ax >= col_x[i] && ax < col_x[i + 1]) { hc = i; break; }
        }
    }
    if (ay >= 162.0f && ay < 162.0f + (float)FB_BROWSER_VISIBLE_ROWS * 30.0f && ax >= 56.0f && ax <= 1096.0f) {
        hr = (int)((ay - 162.0f) / 30.0f);
    }
    /* Borderless native footer prompts: 5 left actions + flush-right [Esc] BACK */
    if (ay >= 560.0f && ay <= 598.0f) {
        static const float k_bx0[6] = { 56.0f, 168.0f, 294.0f, 412.0f, 594.0f, 968.0f };
        static const float k_bx1[6] = { 162.0f, 288.0f, 406.0f, 588.0f, 800.0f, 1100.0f };
        for (i = 0; i < 6; i++) {
            if (ax >= k_bx0[i] && ax <= k_bx1[i]) { hb = i; break; }
        }
    }

    if (kind == 0) {
        host_AcquireSRWLockExclusive(&g_fb.lock);
        g_br.hover_tab = ht;
        g_br.hover_col = hc;
        g_br.hover_row = hr;
        g_br.hover_btn = hb;
        host_ReleaseSRWLockExclusive(&g_fb.lock);
        return 1;
    }

    if (kind == 1 && button == 1) {
        if (ht >= 0) {
            host_AcquireSRWLockExclusive(&g_fb.lock);
            g_br.mode_idx = ht;
            g_br.selected_row = 0;
            g_br.scroll_top = 0;
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            return 1;
        }
        if (hc >= 0) {
            host_AcquireSRWLockExclusive(&g_fb.lock);
            if (g_br.sort_col == hc) g_br.sort_asc = !g_br.sort_asc;
            else { g_br.sort_col = hc; g_br.sort_asc = (hc < 3) ? 1 : 0; }
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            return 1;
        }
        if (hr >= 0) {
            struct fb_browser_row rows[FB_MAX_BROWSER_ROWS];
            int n, target, dbl = 0;
            unsigned long now = host_GetTickCount();
            host_AcquireSRWLockExclusive(&g_fb.lock);
            n = fb_br_build_rows_locked(rows, FB_MAX_BROWSER_ROWS, 0, 0);
            target = g_br.scroll_top + hr;
            if (target >= 0 && target < n) {
                dbl = (g_br.last_click_row == target && (now - g_br.last_click_ms) < 420u);
                g_br.selected_row = target;
                g_br.last_click_row = target;
                g_br.last_click_ms = now;
            }
            host_ReleaseSRWLockExclusive(&g_fb.lock);
            if (dbl) fb_br_join_selected();
            return 1;
        }
        if (hb >= 0 && hb < 6) {
            static const int k_btn_cmd[6] = { 0, 2, 3, 4, 5, 1 };
            faber_native_browser_cmd(k_btn_cmd[hb]);
            return 1;
        }
    }
    return 1;
}
