/*
 * mcc_workshop_scanner.cpp
 *
 * Layer 1 Steam Workshop (app 976730), manual mods folder, retail MCC, and Xbox 360 v11
 * mode-filtered map scanner. Zero external dependencies; dynamically loads shell32/ole32
 * for the Win32 folder picker so probe link scripts need zero extra import libraries.
 */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "mcc_workshop_scanner.h"
#include "mcc_v13_loader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#if !defined(snprintf) && defined(_WIN32)
#define snprintf _snprintf
#endif

#ifdef _WIN32
/* Minimal Win32 kernel32 declarations: avoids pulling the host Windows SDK <windows.h>
 * into builds whose -isystem path contains the Xbox-API stub windef.h/winnt.h. */
extern "C" {
typedef unsigned long mc_dword;
typedef long mc_long;
typedef int mc_bool;
typedef void *mc_handle;
typedef void *mc_hmodule;
typedef void *mc_hkey;
typedef const char *mc_lpcstr;
typedef char *mc_lpstr;
typedef unsigned char *mc_lpbyte;
typedef long long mc_lparam;

#ifndef WINAPI
#define WINAPI __stdcall
#endif
#define MC_MAX_PATH 260
#define MC_INVALID_FILE_ATTRIBUTES ((mc_dword)-1)
#define MC_FILE_ATTRIBUTE_DIRECTORY 0x10u
#define MC_INVALID_HANDLE_VALUE ((mc_handle)(long long)-1)
#define MC_HKEY_CURRENT_USER ((mc_hkey)(unsigned long long)0x80000001ULL)
#define MC_KEY_READ 0x20019u
#define MC_ERROR_SUCCESS 0L

struct mc_filetime { mc_dword dwLowDateTime, dwHighDateTime; };
struct mc_find_data_a {
    mc_dword dwFileAttributes;
    struct mc_filetime ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    mc_dword nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    char cFileName[MC_MAX_PATH];
    char cAlternateFileName[14];
};

__declspec(dllimport) mc_dword WINAPI GetFileAttributesA(mc_lpcstr lpFileName);
__declspec(dllimport) mc_dword WINAPI GetEnvironmentVariableA(mc_lpcstr lpName, mc_lpstr lpBuffer, mc_dword nSize);
__declspec(dllimport) mc_handle WINAPI FindFirstFileA(mc_lpcstr lpFileName, struct mc_find_data_a *lpFindFileData);
__declspec(dllimport) mc_bool WINAPI FindNextFileA(mc_handle hFindFile, struct mc_find_data_a *lpFindFileData);
__declspec(dllimport) mc_bool WINAPI FindClose(mc_handle hFindFile);
__declspec(dllimport) mc_hmodule WINAPI LoadLibraryA(mc_lpcstr lpLibFileName);
__declspec(dllimport) void *WINAPI GetProcAddress(mc_hmodule hModule, mc_lpcstr lpProcName);
__declspec(dllimport) mc_bool WINAPI DeleteFileA(mc_lpcstr lpFileName);
}
#endif

namespace {

static int str_icmp(const char *a, const char *b)
{
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static int str_starts_with_ci(const char *s, const char *prefix)
{
    while (*prefix) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*prefix))
            return 0;
        s++;
        prefix++;
    }
    return 1;
}

static void trim_trailing_seps(char *p)
{
    size_t n = strlen(p);
    while (n > 0 && (p[n - 1] == '\\' || p[n - 1] == '/')) {
        if (n == 3 && p[1] == ':')
            break;
        p[--n] = '\0';
    }
}

static void norm_slashes(char *p)
{
    for (; *p; p++)
        if (*p == '/') *p = '\\';
}

static int dir_exists(const char *p)
{
#ifdef _WIN32
    if (!p || !p[0]) return 0;
    mc_dword attr = GetFileAttributesA(p);
    return (attr != MC_INVALID_FILE_ATTRIBUTES) && ((attr & MC_FILE_ATTRIBUTE_DIRECTORY) != 0);
#else
    (void)p;
    return 0;
#endif
}

static int file_exists(const char *p)
{
#ifdef _WIN32
    if (!p || !p[0]) return 0;
    mc_dword attr = GetFileAttributesA(p);
    return (attr != MC_INVALID_FILE_ATTRIBUTES) && ((attr & MC_FILE_ATTRIBUTE_DIRECTORY) == 0);
#else
    (void)p;
    return 0;
#endif
}

static void read_env_str(const char *name, char *out, size_t cap)
{
    out[0] = '\0';
#ifdef _WIN32
    mc_dword n = GetEnvironmentVariableA(name, out, (mc_dword)cap);
    if (n == 0 || n >= cap) out[0] = '\0';
#else
    const char *v = getenv(name);
    if (v && v[0]) snprintf(out, cap, "%s", v);
#endif
}

static char *read_text_file(const char *path, size_t max_bytes, size_t *out_len)
{
    if (out_len) *out_len = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) {
        fclose(f);
        return 0;
    }
    if ((size_t)sz > max_bytes)
        sz = (long)max_bytes;
    char *buf = (char *)malloc((size_t)sz + 1u);
    if (!buf) {
        fclose(f);
        return 0;
    }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[got] = '\0';
    if (out_len) *out_len = got;
    /* Skip UTF-8 BOM if present. */
    if (got >= 3u && (unsigned char)buf[0] == 0xef && (unsigned char)buf[1] == 0xbb && (unsigned char)buf[2] == 0xbf)
        memmove(buf, buf + 3, got - 2);
    return buf;
}

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}

static const char *read_json_string(const char *p, char *out, size_t cap)
{
    if (out && cap) out[0] = '\0';
    p = skip_ws(p);
    if (*p != '"') return 0;
    p++;
    size_t o = 0;
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\' && *p) {
            char e = *p++;
            if (e == 'n') c = ' ';
            else if (e == 'r') continue;
            else if (e == 't') c = ' ';
            else if (e == '\\' || e == '"' || e == '/') c = e;
            else c = e;
        }
        if (out && o + 1 < cap)
            out[o++] = c;
    }
    if (out && cap) out[o] = '\0';
    return (*p == '"') ? p + 1 : p;
}

/* Lightweight scoped JSON helper: extracts `"key": "value"` or `"key": { "Neutral": "value" }`. */
static int json_get_string(const char *json, const char *key, char *out, size_t cap)
{
    if (out && cap) out[0] = '\0';
    if (!json || !key) return 0;
    char pat[96];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = json;
    while ((p = strstr(p, pat)) != 0) {
        const char *q = skip_ws(p + strlen(pat));
        if (*q == ':') {
            q = skip_ws(q + 1);
            if (*q == '"') {
                return read_json_string(q, out, cap) != 0;
            }
            if (*q == '{') {
                const char *n = strstr(q, "\"Neutral\"");
                const char *end = strchr(q, '}');
                if (n && (!end || n < end)) {
                    const char *nq = skip_ws(n + 9);
                    if (*nq == ':' && read_json_string(nq + 1, out, cap) != 0)
                        return 1;
                }
            }
            return 0;
        }
        p += strlen(pat);
    }
    return 0;
}

/* Extract up to max_items string entries from `"key": [ "a", "b", ... ]`. */
static int json_get_string_array(const char *json, const char *key, char out[][160], int max_items)
{
    char pat[96];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return 0;
    p = skip_ws(p + strlen(pat));
    if (*p != ':') return 0;
    p = skip_ws(p + 1);
    if (*p != '[') return 0;
    p++;
    int cnt = 0;
    while (*p && *p != ']' && cnt < max_items) {
        p = skip_ws(p);
        if (*p == '"') {
            const char *nxt = read_json_string(p, out[cnt], 160);
            if (!nxt) break;
            if (out[cnt][0]) cnt++;
            p = nxt;
        } else {
            p++;
        }
    }
    return cnt;
}

static void path_basename_no_ext(const char *in, char *out, size_t cap)
{
    const char *base = in;
    for (const char *p = in; *p; p++)
        if (*p == '\\' || *p == '/') base = p + 1;
    snprintf(out, cap, "%s", base);
    size_t n = strlen(out);
    if (n > 4 && str_icmp(out + n - 4, ".map") == 0)
        out[n - 4] = '\0';
}

static int classify_scenario_mode(const char *scen, const char *name, const char *engine_name)
{
    /* In ODST, both Campaign (c100/c200/h100/l200/l300) and Firefight (sc100..sc150) live under levels\atlas\.
     * Check explicit map names BEFORE the generic folder prefix so Campaign and Firefight never collide. */
    if (name && name[0]) {
        if (str_starts_with_ci(name, "sc100") || str_starts_with_ci(name, "sc110") ||
            str_starts_with_ci(name, "sc120") || str_starts_with_ci(name, "sc130") ||
            str_starts_with_ci(name, "sc140") || str_starts_with_ci(name, "sc150"))
            return k_mcc_mode_firefight;
        if (str_icmp(engine_name, "Halo3ODST") == 0 &&
            (str_starts_with_ci(name, "c100") || str_starts_with_ci(name, "c200") ||
             str_starts_with_ci(name, "h100") || str_starts_with_ci(name, "l200") ||
             str_starts_with_ci(name, "l300")))
            return k_mcc_mode_campaign;
    }
    if (scen && scen[0]) {
        if (str_starts_with_ci(scen, "levels\\multi\\") || str_starts_with_ci(scen, "levels/multi/") ||
            str_starts_with_ci(scen, "levels\\dlc\\") || str_starts_with_ci(scen, "levels/dlc/"))
            return k_mcc_mode_multiplayer;
        if (str_starts_with_ci(scen, "levels\\atlas\\") || str_starts_with_ci(scen, "levels/atlas/"))
            return (str_icmp(engine_name, "Halo3ODST") == 0) ? k_mcc_mode_campaign : k_mcc_mode_firefight;
        if (str_starts_with_ci(scen, "levels\\solo\\") || str_starts_with_ci(scen, "levels/solo/"))
            return k_mcc_mode_campaign;
    }
    return -1;
}

static int is_skip_system_map(const char *fname)
{
    return str_icmp(fname, "mainmenu.map") == 0 ||
           str_icmp(fname, "shared.map") == 0 ||
           str_icmp(fname, "campaign.map") == 0 ||
           str_icmp(fname, "bitmaps.map") == 0 ||
           str_icmp(fname, "sounds.map") == 0;
}

static void unescape_vdf(const char *in, char *out, size_t cap)
{
    size_t i = 0, o = 0;
    while (in[i] && o + 1 < cap) {
        if (in[i] == '\\' && in[i + 1] == '\\') { out[o++] = '\\'; i += 2; }
        else out[o++] = in[i++];
    }
    out[o] = '\0';
    trim_trailing_seps(out);
}

static int find_steam_subdir(const char *rel_suffix, char *out, size_t cap)
{
#ifdef _WIN32
    char roots[4][512];
    int root_cnt = 0;
    mc_hmodule adv = LoadLibraryA("advapi32.dll");
    if (adv) {
        typedef mc_long (WINAPI *fn_reg_open_t)(mc_hkey, mc_lpcstr, mc_dword, mc_dword, mc_hkey *);
        typedef mc_long (WINAPI *fn_reg_query_t)(mc_hkey, mc_lpcstr, mc_dword *, mc_dword *, mc_lpbyte, mc_dword *);
        typedef mc_long (WINAPI *fn_reg_close_t)(mc_hkey);
        fn_reg_open_t pOpen = (fn_reg_open_t)GetProcAddress(adv, "RegOpenKeyExA");
        fn_reg_query_t pQuery = (fn_reg_query_t)GetProcAddress(adv, "RegQueryValueExA");
        fn_reg_close_t pClose = (fn_reg_close_t)GetProcAddress(adv, "RegCloseKey");
        mc_hkey hk = 0;
        if (pOpen && pQuery && pClose &&
            pOpen(MC_HKEY_CURRENT_USER, "Software\\Valve\\Steam", 0, MC_KEY_READ, &hk) == MC_ERROR_SUCCESS) {
            mc_dword sz = (mc_dword)sizeof(roots[0]);
            mc_dword typ = 0;
            if (pQuery(hk, "SteamPath", 0, &typ, (mc_lpbyte)roots[0], &sz) == MC_ERROR_SUCCESS && roots[0][0]) {
                norm_slashes(roots[0]);
                trim_trailing_seps(roots[0]);
                root_cnt = 1;
            }
            pClose(hk);
        }
    }
    if (root_cnt < 4) snprintf(roots[root_cnt++], sizeof(roots[0]), "C:\\Program Files (x86)\\Steam");
    if (root_cnt < 4) snprintf(roots[root_cnt++], sizeof(roots[0]), "C:\\Program Files\\Steam");

    for (int r = 0; r < root_cnt; r++) {
        char cand[640];
        snprintf(cand, sizeof(cand), "%s\\%s", roots[r], rel_suffix);
        if (dir_exists(cand)) {
            snprintf(out, cap, "%s", cand);
            return 1;
        }
        char vdf[640];
        snprintf(vdf, sizeof(vdf), "%s\\steamapps\\libraryfolders.vdf", roots[r]);
        FILE *f = fopen(vdf, "rb");
        if (!f) continue;
        char line[1024];
        while (fgets(line, sizeof(line), f)) {
            const char *k = strstr(line, "\"path\"");
            if (!k) continue;
            const char *q1 = strchr(k + 6, '"');
            if (!q1) continue;
            q1++;
            const char *q2 = strchr(q1, '"');
            if (!q2) continue;
            size_t len = (size_t)(q2 - q1);
            if (len == 0 || len >= 512) continue;
            char raw[512], clean[512];
            memcpy(raw, q1, len);
            raw[len] = '\0';
            unescape_vdf(raw, clean, sizeof(clean));
            snprintf(cand, sizeof(cand), "%s\\%s", clean, rel_suffix);
            if (dir_exists(cand)) {
                fclose(f);
                snprintf(out, cap, "%s", cand);
                return 1;
            }
        }
        fclose(f);
    }
#else
    (void)rel_suffix;
    (void)out;
    (void)cap;
#endif
    return 0;
}

static void workshop_ini_path(const char *saves_dir, char *out, size_t cap)
{
    if (saves_dir && saves_dir[0])
        snprintf(out, cap, "%s\\faber_workshop.ini", saves_dir);
    else
        snprintf(out, cap, "saves\\faber_workshop.ini");
}

static int read_override_ini(const char *saves_dir, char *out, size_t cap)
{
    out[0] = '\0';
    char ini[600];
    workshop_ini_path(saves_dir, ini, sizeof(ini));
    FILE *f = fopen(ini, "rb");
    if (!f) return 0;
    char line[640];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        if (str_starts_with_ci(line, "workshop_dir=")) {
            const char *v = line + 13;
            size_t n = strlen(v);
            while (n > 0 && (v[n - 1] == '\r' || v[n - 1] == '\n' || v[n - 1] == ' ')) n--;
            if (n > 0 && n < cap) {
                memcpy(out, v, n);
                out[n] = '\0';
                norm_slashes(out);
                trim_trailing_seps(out);
                found = dir_exists(out);
            }
            break;
        }
    }
    fclose(f);
    return found;
}

static int entry_cmp(const void *pa, const void *pb)
{
    const struct s_mcc_map_entry *a = (const struct s_mcc_map_entry *)pa;
    const struct s_mcc_map_entry *b = (const struct s_mcc_map_entry *)pb;
    if (a->is_workshop != b->is_workshop)
        return b->is_workshop - a->is_workshop;
    return str_icmp(a->title, b->title);
}

static void add_workshop_map_from_json(
    const char *mod_dir,
    const char *ws_id,
    const char *mod_title,
    int inherit_shared,
    const char *rel_json,
    int mode,
    struct s_mcc_map_entry *out,
    int *cnt,
    int max_entries)
{
    if (*cnt >= max_entries) return;
    char rel_norm[260];
    snprintf(rel_norm, sizeof(rel_norm), "%s", rel_json);
    norm_slashes(rel_norm);

    char jpath[640];
    snprintf(jpath, sizeof(jpath), "%s\\%s", mod_dir, rel_norm);
    char *jtxt = read_text_file(jpath, 65536u, 0);
    if (!jtxt) return;

    char scen[260], title[128], desc[256], base[96];
    json_get_string(jtxt, "ScenarioFile", scen, sizeof(scen));
    json_get_string(jtxt, "Title", title, sizeof(title));
    json_get_string(jtxt, "Description", desc, sizeof(desc));
    free(jtxt);

    if (!scen[0]) return;
    path_basename_no_ext(scen, base, sizeof(base));
    if (!base[0]) return;

    char mpath[640];
    snprintf(mpath, sizeof(mpath), "%s\\maps\\%s.map", mod_dir, base);
    if (!file_exists(mpath))
        return;

    struct s_mcc_map_entry *e = &out[(*cnt)++];
    memset(e, 0, sizeof(*e));
    snprintf(e->title, sizeof(e->title), "%s", title[0] ? title : base);
    snprintf(e->mod_title, sizeof(e->mod_title), "%s", mod_title);
    snprintf(e->description, sizeof(e->description), "%s", desc);
    snprintf(e->map_path, sizeof(e->map_path), "%s", mpath);
    snprintf(e->map_basename, sizeof(e->map_basename), "%s", base);
    snprintf(e->scenario_path, sizeof(e->scenario_path), "%s", scen);
    snprintf(e->workshop_id, sizeof(e->workshop_id), "%s", ws_id);
    snprintf(e->mod_dir, sizeof(e->mod_dir), "%s", mod_dir);
    e->mode = mode;
    e->is_workshop = 1;
    e->inherit_shared_from_mcc = inherit_shared;
    mcc_v13_peek_header(mpath, 0, 0, 0, 0, 0, 0, &e->file_size_bytes);
}

static void scan_dir_loose_maps(
    const char *dir,
    const char *mod_title,
    int is_workshop,
    int expect_mcc_v13,
    uint32_t expected_eng,
    const char *engine_name,
    int filter_mode,
    struct s_mcc_map_entry *out,
    int *cnt,
    int max_entries)
{
#ifdef _WIN32
    if (!dir || !dir[0] || !dir_exists(dir)) return;
    char pat[640];
    snprintf(pat, sizeof(pat), "%s\\*.map", dir);
    struct mc_find_data_a fd;
    mc_handle h = FindFirstFileA(pat, &fd);
    if (h == MC_INVALID_HANDLE_VALUE) return;
    do {
        if (*cnt >= max_entries) break;
        if (fd.dwFileAttributes & MC_FILE_ATTRIBUTE_DIRECTORY) continue;
        if (is_skip_system_map(fd.cFileName)) continue;

        char mpath[640];
        snprintf(mpath, sizeof(mpath), "%s\\%s", dir, fd.cFileName);
        uint32_t ver = 0, eng = 0;
        uint64_t fsz = 0;
        char name[64], scen[260];
        if (!mcc_v13_peek_header(mpath, &ver, &eng, name, sizeof(name), scen, sizeof(scen), &fsz))
            continue;
        if (expect_mcc_v13 && (ver != 13u || (expected_eng && eng != expected_eng)))
            continue;
        if (!expect_mcc_v13 && eng != 0x360u)
            continue;

        int mode = classify_scenario_mode(scen, name, engine_name);
        if (mode != filter_mode)
            continue;

        /* Skip duplicates if already added from ModInfo JSON. */
        int dup = 0;
        for (int k = 0; k < *cnt; k++) {
            if (str_icmp(out[k].map_path, mpath) == 0) { dup = 1; break; }
        }
        if (dup) continue;

        char base[96];
        path_basename_no_ext(fd.cFileName, base, sizeof(base));
        struct s_mcc_map_entry *e = &out[(*cnt)++];
        memset(e, 0, sizeof(*e));
        snprintf(e->title, sizeof(e->title), "%s", name[0] ? name : base);
        snprintf(e->mod_title, sizeof(e->mod_title), "%s", mod_title);
        snprintf(e->description, sizeof(e->description), "%s", scen);
        snprintf(e->map_path, sizeof(e->map_path), "%s", mpath);
        snprintf(e->map_basename, sizeof(e->map_basename), "%s", base);
        snprintf(e->scenario_path, sizeof(e->scenario_path), "%s", scen);
        snprintf(e->mod_dir, sizeof(e->mod_dir), "%s", dir);
        e->file_size_bytes = fsz;
        e->mode = mode;
        e->is_workshop = is_workshop;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    (void)dir; (void)mod_title; (void)is_workshop; (void)expect_mcc_v13;
    (void)expected_eng; (void)engine_name; (void)filter_mode; (void)out; (void)cnt; (void)max_entries;
#endif
}

} // namespace

extern "C" void mcc_workshop_resolve_dirs(const char *engine_name, struct s_mcc_dirs *out_dirs)
{
    if (!out_dirs) return;
    memset(out_dirs, 0, sizeof(*out_dirs));

    read_env_str("HALO_FABER_SAVES_DIR", out_dirs->saves_dir, sizeof(out_dirs->saves_dir));
    trim_trailing_seps(out_dirs->saves_dir);

    /* 1. Manual in-game override (faber_workshop.ini) */
    if (read_override_ini(out_dirs->saves_dir, out_dirs->workshop_dir, sizeof(out_dirs->workshop_dir))) {
        out_dirs->workshop_is_manual = 1;
    } else {
        /* 2. FaberOnline-passed env var */
        char env_ws[512];
        read_env_str("HALO_FABER_WORKSHOP_DIR", env_ws, sizeof(env_ws));
        norm_slashes(env_ws);
        trim_trailing_seps(env_ws);
        if (env_ws[0] && dir_exists(env_ws)) {
            snprintf(out_dirs->workshop_dir, sizeof(out_dirs->workshop_dir), "%s", env_ws);
        } else {
            /* 3. Steam auto-detect across all libraries */
            find_steam_subdir("steamapps\\workshop\\content\\976730",
                              out_dirs->workshop_dir, sizeof(out_dirs->workshop_dir));
        }
    }

    char env_mcc[512];
    read_env_str("HALO_FABER_MCC_DIR", env_mcc, sizeof(env_mcc));
    norm_slashes(env_mcc);
    trim_trailing_seps(env_mcc);
    if (env_mcc[0] && dir_exists(env_mcc)) {
        snprintf(out_dirs->mcc_game_dir, sizeof(out_dirs->mcc_game_dir), "%s", env_mcc);
    } else {
        const char *sub = (str_icmp(engine_name, "Halo3ODST") == 0)
            ? "steamapps\\common\\Halo The Master Chief Collection\\halo3odst"
            : "steamapps\\common\\Halo The Master Chief Collection\\halo3";
        find_steam_subdir(sub, out_dirs->mcc_game_dir, sizeof(out_dirs->mcc_game_dir));
    }

    char env_xb[512];
    read_env_str("HALO_FABER_DATA_DIR", env_xb, sizeof(env_xb));
    if (!env_xb[0]) read_env_str("HALO_FABER_XBOX_DIR", env_xb, sizeof(env_xb));
    norm_slashes(env_xb);
    trim_trailing_seps(env_xb);
    if (env_xb[0]) {
        char cand[600];
        snprintf(cand, sizeof(cand), "%s\\maps", env_xb);
        if (dir_exists(cand))
            snprintf(out_dirs->xbox_maps_dir, sizeof(out_dirs->xbox_maps_dir), "%s", cand);
        else
            snprintf(out_dirs->xbox_maps_dir, sizeof(out_dirs->xbox_maps_dir), "%s", env_xb);
    }
}

extern "C" int mcc_workshop_pick_and_save_override_dir(const char *saves_dir, char *out_path, size_t cap)
{
    if (out_path && cap) out_path[0] = '\0';
#ifdef _WIN32
    typedef struct {
        void *hwndOwner;
        void *pidlRoot;
        mc_lpstr pszDisplayName;
        mc_lpcstr lpszTitle;
        unsigned int ulFlags;
        void *lpfn;
        mc_lparam lParam;
        int iImage;
    } fb_browse_info_a;
    typedef void *(WINAPI *fn_browse_t)(fb_browse_info_a *);
    typedef mc_bool (WINAPI *fn_get_path_t)(void *, mc_lpstr);
    typedef void (WINAPI *fn_cotaskfree_t)(void *);

    mc_hmodule sh32 = LoadLibraryA("shell32.dll");
    mc_hmodule ole = LoadLibraryA("ole32.dll");
    if (!sh32) return 0;
    fn_browse_t pBrowse = (fn_browse_t)GetProcAddress(sh32, "SHBrowseForFolderA");
    fn_get_path_t pGetPath = (fn_get_path_t)GetProcAddress(sh32, "SHGetPathFromIDListA");
    fn_cotaskfree_t pFree = ole ? (fn_cotaskfree_t)GetProcAddress(ole, "CoTaskMemFree") : 0;
    if (!pBrowse || !pGetPath) return 0;

    char display[MC_MAX_PATH] = "";
    char picked[MC_MAX_PATH] = "";
    fb_browse_info_a bi;
    memset(&bi, 0, sizeof(bi));
    bi.pszDisplayName = display;
    bi.lpszTitle = "Select Steam Workshop / MCC Mods Folder (976730)";
    bi.ulFlags = 0x0001u | 0x0040u; /* BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE */
    void *pidl = pBrowse(&bi);
    if (!pidl) return 0;
    mc_bool ok = pGetPath(pidl, picked);
    if (pFree) pFree(pidl);
    if (!ok || !picked[0]) return 0;
    norm_slashes(picked);
    trim_trailing_seps(picked);

    char ini[600];
    workshop_ini_path(saves_dir, ini, sizeof(ini));
    FILE *f = fopen(ini, "wb");
    if (f) {
        fprintf(f, "workshop_dir=%s\n", picked);
        fclose(f);
    }
    if (out_path && cap)
        snprintf(out_path, cap, "%s", picked);
    return 1;
#else
    (void)saves_dir;
    return 0;
#endif
}

extern "C" void mcc_workshop_clear_override_dir(const char *saves_dir)
{
    char ini[600];
    workshop_ini_path(saves_dir, ini, sizeof(ini));
#ifdef _WIN32
    DeleteFileA(ini);
#else
    remove(ini);
#endif
}

extern "C" int mcc_workshop_scan(
    const char *engine_name,
    int filter_mode,
    const struct s_mcc_dirs *dirs,
    struct s_mcc_map_entry *out_entries,
    int max_entries)
{
    if (!dirs || !out_entries || max_entries <= 0)
        return 0;
    uint32_t expected_eng = (str_icmp(engine_name, "Halo3ODST") == 0) ? MCC_V13_ENGINE_ODST : MCC_V13_ENGINE_HALO3;
    int cnt = 0;

#ifdef _WIN32
    if (dirs->workshop_dir[0] && dir_exists(dirs->workshop_dir)) {
        char pat[640];
        snprintf(pat, sizeof(pat), "%s\\*", dirs->workshop_dir);
        struct mc_find_data_a fd;
        mc_handle h = FindFirstFileA(pat, &fd);
        if (h != MC_INVALID_HANDLE_VALUE) {
            do {
                if (cnt >= max_entries) break;
                if (!(fd.dwFileAttributes & MC_FILE_ATTRIBUTE_DIRECTORY)) continue;
                if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;

                char mod_dir[640], mi_path[700];
                snprintf(mod_dir, sizeof(mod_dir), "%s\\%s", dirs->workshop_dir, fd.cFileName);
                snprintf(mi_path, sizeof(mi_path), "%s\\ModInfo.json", mod_dir);
                char *mi = read_text_file(mi_path, 65536u, 0);
                if (!mi) continue;

                char eng[48], mod_title[128], inh[48];
                json_get_string(mi, "Engine", eng, sizeof(eng));
                if (str_icmp(eng, engine_name) != 0) {
                    free(mi);
                    continue;
                }
                json_get_string(mi, "Title", mod_title, sizeof(mod_title));
                json_get_string(mi, "InheritSharedFiles", inh, sizeof(inh));
                int inherit_mcc = (str_icmp(inh, "FromMCC") == 0) ? 1 : 0;

                if (filter_mode == k_mcc_mode_campaign) {
                    char ci_path[700];
                    snprintf(ci_path, sizeof(ci_path), "%s\\CampaignInfo.json", mod_dir);
                    char *ci = read_text_file(ci_path, 65536u, 0);
                    if (ci) {
                        char cmaps[32][160];
                        int ncm = json_get_string_array(ci, "CampaignMaps", cmaps, 32);
                        for (int i = 0; i < ncm; i++) {
                            add_workshop_map_from_json(mod_dir, fd.cFileName,
                                mod_title[0] ? mod_title : fd.cFileName, inherit_mcc,
                                cmaps[i], k_mcc_mode_campaign, out_entries, &cnt, max_entries);
                        }
                        free(ci);
                    }
                } else if (filter_mode == k_mcc_mode_multiplayer) {
                    char mmaps[32][160];
                    int nmm = json_get_string_array(mi, "MultiplayerMaps", mmaps, 32);
                    for (int i = 0; i < nmm; i++) {
                        add_workshop_map_from_json(mod_dir, fd.cFileName,
                            mod_title[0] ? mod_title : fd.cFileName, inherit_mcc,
                            mmaps[i], k_mcc_mode_multiplayer, out_entries, &cnt, max_entries);
                    }
                } else if (filter_mode == k_mcc_mode_firefight) {
                    char fmaps[32][160];
                    int nfm = json_get_string_array(mi, "FirefightMaps", fmaps, 32);
                    if (nfm == 0) nfm = json_get_string_array(mi, "SurvivalMaps", fmaps, 32);
                    for (int i = 0; i < nfm; i++) {
                        add_workshop_map_from_json(mod_dir, fd.cFileName,
                            mod_title[0] ? mod_title : fd.cFileName, inherit_mcc,
                            fmaps[i], k_mcc_mode_firefight, out_entries, &cnt, max_entries);
                    }
                }
                free(mi);
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
        /* Also allow loose .map files placed directly in a manual custom mods folder. */
        scan_dir_loose_maps(dirs->workshop_dir, "Custom Mods", 1, 1, expected_eng, engine_name, filter_mode, out_entries, &cnt, max_entries);
    }
#endif

    /* Secondary source: retail Steam MCC maps badged [MCC]. */
    if (dirs->mcc_game_dir[0]) {
        char mcc_maps[640];
        snprintf(mcc_maps, sizeof(mcc_maps), "%s\\maps", dirs->mcc_game_dir);
        if (dir_exists(mcc_maps))
            scan_dir_loose_maps(mcc_maps, "Steam MCC", 0, 1, expected_eng, engine_name, filter_mode, out_entries, &cnt, max_entries);
        else
            scan_dir_loose_maps(dirs->mcc_game_dir, "Steam MCC", 0, 1, expected_eng, engine_name, filter_mode, out_entries, &cnt, max_entries);
    }

    if (cnt > 1)
        qsort(out_entries, (size_t)cnt, sizeof(out_entries[0]), entry_cmp);
    return cnt;
}

extern "C" int mcc_xbox_scan_installed_maps(
    int filter_mode,
    const struct s_mcc_dirs *dirs,
    struct s_mcc_map_entry *out_entries,
    int max_entries)
{
    if (!dirs || !out_entries || max_entries <= 0 || !dirs->xbox_maps_dir[0])
        return 0;
    int cnt = 0;
    scan_dir_loose_maps(dirs->xbox_maps_dir, "Xbox 360 Disc", 0, 0, 0, "Halo3ODST", filter_mode, out_entries, &cnt, max_entries);
    if (cnt > 1)
        qsort(out_entries, (size_t)cnt, sizeof(out_entries[0]), entry_cmp);
    return cnt;
}

extern "C" void mcc_format_size(uint64_t bytes, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (bytes >= 1024ULL * 1024ULL * 1024ULL)
        snprintf(out, cap, "%.2f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    else if (bytes >= 1024ULL * 1024ULL)
        snprintf(out, cap, "%.1f MB", (double)bytes / (1024.0 * 1024.0));
    else if (bytes >= 1024ULL)
        snprintf(out, cap, "%.0f KB", (double)bytes / 1024.0);
    else
        snprintf(out, cap, "%llu B", (unsigned long long)bytes);
}
