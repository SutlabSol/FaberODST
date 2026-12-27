/*
 * mcc_v13_loader.cpp
 *
 * Layer 2 MCC v13 PC .map cache loader, 64-bit tag arena, linear BCn texture layout,
 * H3SP shader-pack rmt2 remapper, shared.map streamer, and FMOD FSB5 audio bank probe.
 * Zero external dependencies, no exceptions/RTTI/static constructors, 64-bit file I/O safe.
 * Shared across FaberH3 (engine_id 0x202) and FaberODST (engine_id 0x205).
 */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "mcc_v13_loader.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(snprintf) && defined(_WIN32)
#define snprintf _snprintf
#endif

#if defined(_WIN32)
#define MCC_FSEEK(f, off) _fseeki64((f), (long long)(off), SEEK_SET)
#define MCC_FSEEK_END(f)  _fseeki64((f), 0, SEEK_END)
#define MCC_FTELL(f)      ((uint64_t)_ftelli64((f)))
#ifndef PORT_HOST_IMPORT
#define PORT_HOST_IMPORT __declspec(dllimport)
#endif
extern "C" {
PORT_HOST_IMPORT unsigned long __stdcall GetModuleFileNameA(void *hModule, char *lpFilename, unsigned long nSize);
PORT_HOST_IMPORT unsigned long __stdcall GetEnvironmentVariableA(const char *lpName, char *lpBuffer, unsigned long nSize);
}
#else
#define MCC_FSEEK(f, off) fseeko((f), (off_t)(off), SEEK_SET)
#define MCC_FSEEK_END(f)  fseeko((f), 0, SEEK_END)
#define MCC_FTELL(f)      ((uint64_t)ftello((f)))
#endif

#define H3SP_MAGIC 0x50533348u /* 'H3SP' */

namespace {

static uint16_t rd_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t rd_i32(const uint8_t *p)
{
    return (int32_t)rd_u32(p);
}

static uint64_t rd_u64(const uint8_t *p)
{
    return (uint64_t)rd_u32(p) | ((uint64_t)rd_u32(p + 4) << 32);
}

static void copy_cstr(char *dst, size_t cap, const uint8_t *src, size_t src_len)
{
    if (!dst || cap == 0)
        return;
    size_t i = 0;
    while (i + 1 < cap && i < src_len && src[i] != 0) {
        dst[i] = (char)src[i];
        i++;
    }
    dst[i] = '\0';
}

static void group_tag_str(const uint8_t *g16, char out[5])
{
    out[0] = (char)g16[3];
    out[1] = (char)g16[2];
    out[2] = (char)g16[1];
    out[3] = (char)g16[0];
    out[4] = '\0';
}

static int str_eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca == '/') ca = '\\';
        if (cb == '/') cb = '\\';
        if (tolower(ca) != tolower(cb))
            return 0;
    }
    return (*a == '\0' && *b == '\0') ? 1 : 0;
}

static int str_contains_ci(const char *hay, const char *needle)
{
    if (!needle || !needle[0])
        return 1;
    if (!hay)
        return 0;
    for (const char *h = hay; *h; h++) {
        const char *p = h;
        const char *q = needle;
        while (*p && *q && tolower((unsigned char)*p) == tolower((unsigned char)*q)) {
            p++;
            q++;
        }
        if (*q == '\0')
            return 1;
    }
    return 0;
}

static uint32_t fnv1a_path_ci(const char *s)
{
    uint32_t h = 2166136261u;
    if (!s)
        return h;
    while (*s) {
        unsigned char c = (unsigned char)*s++;
        if (c == '/') c = '\\';
        c = (unsigned char)tolower(c);
        h ^= (uint32_t)c;
        h *= 16777619u;
    }
    return h;
}

static int file_exists_readable(const char *path)
{
    if (!path || !path[0])
        return 0;
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    fclose(f);
    return 1;
}

static void extract_shader_family(const char *path, char *out, size_t cap)
{
    if (!out || cap == 0)
        return;
    out[0] = '\0';
    if (!path)
        return;
    const char *sep = 0;
    for (const char *p = path; *p; p++) {
        if (*p == '\\' || *p == '/')
            sep = p;
    }
    if (!sep)
        return;
    size_t len = (size_t)(sep - path);
    if (len >= cap) len = cap - 1;
    for (size_t i = 0; i < len; i++) {
        char c = path[i];
        out[i] = (c == '/') ? '\\' : (char)tolower((unsigned char)c);
    }
    out[len] = '\0';
}

static void find_shared_map_path(const char *mcc_game_dir, const char *mod_dir, int *found, char *out_path, size_t out_cap)
{
    char cand[560];
    *found = 0;
    if (out_path && out_cap) out_path[0] = '\0';

    if (mod_dir && mod_dir[0]) {
        snprintf(cand, sizeof(cand), "%s\\maps\\shared.map", mod_dir);
        if (file_exists_readable(cand)) {
            *found = 1;
            snprintf(out_path, out_cap, "%s", cand);
            return;
        }
    }
    if (mcc_game_dir && mcc_game_dir[0]) {
        snprintf(cand, sizeof(cand), "%s\\maps\\shared.map", mcc_game_dir);
        if (file_exists_readable(cand)) {
            *found = 1;
            snprintf(out_path, out_cap, "%s", cand);
            return;
        }
        snprintf(cand, sizeof(cand), "%s\\shared.map", mcc_game_dir);
        if (file_exists_readable(cand)) {
            *found = 1;
            snprintf(out_path, out_cap, "%s", cand);
            return;
        }
    }
}

static int parse_v13_header_from_file(FILE *f, struct s_mcc_v13_header_info *out_hdr, char *err_buf, size_t err_cap)
{
    memset(out_hdr, 0, sizeof(*out_hdr));
    if (MCC_FSEEK(f, 0) != 0) {
        if (err_buf) snprintf(err_buf, err_cap, "Seek failed.");
        return 0;
    }
    MCC_FSEEK_END(f);
    uint64_t fsize = MCC_FTELL(f);
    MCC_FSEEK(f, 0);
    out_hdr->file_size_on_disk = fsize;
    if (fsize < 0x4000ULL) {
        if (err_buf) snprintf(err_buf, err_cap, "File smaller than 0x4000 MCC v13 header.");
        return 0;
    }

    uint8_t *hdr = (uint8_t *)malloc(0x4000u);
    if (!hdr) {
        if (err_buf) snprintf(err_buf, err_cap, "Out of memory reading header.");
        return 0;
    }
    if (fread(hdr, 1, 0x4000u, f) != 0x4000u) {
        free(hdr);
        if (err_buf) snprintf(err_buf, err_cap, "Short header read.");
        return 0;
    }

    copy_cstr(out_hdr->magic, sizeof(out_hdr->magic), hdr + 0x0000, 4);
    if (memcmp(hdr + 0x0000, "daeh", 4) != 0 || memcmp(hdr + 0x3ffc, "toof", 4) != 0) {
        free(hdr);
        if (err_buf) snprintf(err_buf, err_cap, "Invalid map header/footer magic (expected daeh/toof).");
        return 0;
    }

    out_hdr->version = rd_u32(hdr + 0x0004);
    out_hdr->header_file_size = rd_u32(hdr + 0x0008);
    out_hdr->engine_id = rd_u32(hdr + 0x000c);
    out_hdr->tags_size = rd_u32(hdr + 0x0014);
    out_hdr->tag_name_count = rd_u32(hdr + 0x0020);
    out_hdr->tag_name_buf_off = rd_u32(hdr + 0x0024);
    out_hdr->tag_name_buf_size = rd_u32(hdr + 0x0028);
    out_hdr->tag_name_idx_off = rd_u32(hdr + 0x002c);
    out_hdr->string_id_count = rd_u32(hdr + 0x0030);
    out_hdr->string_id_buf_off = rd_u32(hdr + 0x0034);
    out_hdr->string_id_buf_size = rd_u32(hdr + 0x0038);
    out_hdr->string_id_idx_off = rd_u32(hdr + 0x003c);
    copy_cstr(out_hdr->build_date, sizeof(out_hdr->build_date), hdr + 0x00a0, 32);
    copy_cstr(out_hdr->name, sizeof(out_hdr->name), hdr + 0x00c0, 32);
    copy_cstr(out_hdr->scenario_path, sizeof(out_hdr->scenario_path), hdr + 0x00e0, 256);
    out_hdr->tag_memory_base = rd_u64(hdr + 0x02e0);
    out_hdr->tags_header_va = rd_u64(hdr + 0x02e8);

    for (int s = 0; s < 4; s++)
        out_hdr->section_masks[s] = rd_i32(hdr + 0x04cc + (size_t)s * 4u);

    uint32_t sec_off[4], sec_sz[4];
    for (int s = 0; s < 4; s++) {
        uint32_t raw_off = rd_u32(hdr + 0x04dc + (size_t)s * 8u);
        sec_sz[s] = rd_u32(hdr + 0x04e0 + (size_t)s * 8u);
        sec_off[s] = (uint32_t)((int64_t)(uint64_t)raw_off + (int64_t)out_hdr->section_masks[s]);
    }
    free(hdr);

    out_hdr->debug_file_off = sec_off[0];
    out_hdr->debug_size = sec_sz[0];
    out_hdr->resource_file_off = sec_off[1];
    out_hdr->resource_size = sec_sz[1];
    out_hdr->tag_file_off = sec_off[2];
    out_hdr->tag_size = sec_sz[2];
    out_hdr->localize_file_off = sec_off[3];
    out_hdr->localize_size = sec_sz[3];

    if (out_hdr->version != 13u) {
        if (err_buf) snprintf(err_buf, err_cap, "Unsupported map version %u (expected MCC v13).", out_hdr->version);
        return 0;
    }
    return 1;
}

static void read_tag_name(
    const uint32_t *idx_tab,
    uint32_t idx_cnt,
    const uint8_t *str_buf,
    uint32_t str_sz,
    uint32_t inst_idx,
    char *out,
    size_t out_cap)
{
    if (!out || out_cap == 0)
        return;
    out[0] = '\0';
    if (!idx_tab || !str_buf || inst_idx >= idx_cnt)
        return;
    uint32_t off = idx_tab[inst_idx];
    if (off == 0xffffffffu || off >= str_sz)
        return;
    size_t i = 0;
    while (i + 1 < out_cap && off + i < str_sz && str_buf[off + i] != 0) {
        out[i] = (char)str_buf[off + i];
        i++;
    }
    out[i] = '\0';
}

static void find_default_shader_pack(uint32_t engine_id, char *out, size_t cap)
{
    mcc_v13_resolve_shader_pack(engine_id == MCC_V13_ENGINE_ODST ? 1 : 0, out, cap);
}

static int probe_single_fsb5_file(const char *path, struct s_mcc_v13_audio_report *out_rep)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    uint8_t hdr[60];
    size_t got = fread(hdr, 1, sizeof(hdr), f);
    fclose(f);
    if (got < 28u)
        return 0;
    if (hdr[0] != 'F' || hdr[1] != 'S' || hdr[2] != 'B' || hdr[3] != '5')
        return 0;
    uint32_t ver = rd_u32(hdr + 4u);
    uint32_t num_samples = rd_u32(hdr + 8u);
    uint32_t mode = rd_u32(hdr + 24u);
    if (ver != 1u || num_samples == 0u || num_samples > 500000u || mode == 0u || mode > 20u)
        return 0;
    out_rep->scanned = 1;
    out_rep->fsb5_banks_found++;
    out_rep->fsb5_total_subsounds += num_samples;
    if (mode == 1u || mode == 2u) out_rep->fsb5_pcm_banks++;
    else if (mode == 11u) out_rep->fsb5_xma_banks++;
    else if (mode == 15u) out_rep->fsb5_vorbis_banks++;
    else if (mode == 16u) out_rep->fsb5_fadpcm_banks++;
    return 1;
}

static int is_known_v11_schema_delta_group(const char gs[5])
{
    return strcmp(gs, "weap") == 0 || strcmp(gs, "eqip") == 0 ||
           strcmp(gs, "bipd") == 0 || strcmp(gs, "scnr") == 0 ||
           strcmp(gs, "sbsp") == 0 || strcmp(gs, "snd!") == 0 ||
           strcmp(gs, "rmsh") == 0 || strcmp(gs, "play") == 0 ||
           strcmp(gs, "zone") == 0;
}

static int parse_v13_internal(
    const char *map_path,
    uint32_t expected_engine_id,
    const char *mcc_game_dir,
    const char *mod_dir,
    int do_stage_dry_run,
    struct s_mcc_v13_probe_report *rep)
{
    if (!rep)
        return 0;
    memset(rep, 0, sizeof(*rep));
    if (!map_path || !map_path[0]) {
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Empty map path.");
        return 0;
    }

    FILE *f = fopen(map_path, "rb");
    if (!f) {
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Cannot open map file.");
        return 0;
    }
    if (!parse_v13_header_from_file(f, &rep->hdr, rep->error_msg, sizeof(rep->error_msg))) {
        fclose(f);
        return 0;
    }
    uint64_t fsize = rep->hdr.file_size_on_disk;
    rep->exceeds_32bit_file_size = (fsize >= 0x100000000ULL) ? 1 : 0;
    rep->engine_matches_host = (expected_engine_id == 0u || rep->hdr.engine_id == expected_engine_id) ? 1 : 0;

    if (rep->hdr.tags_header_va < rep->hdr.tag_memory_base) {
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Invalid 64-bit tags_header_va.");
        return 0;
    }
    uint64_t thdr_file_off = (uint64_t)rep->hdr.tag_file_off + (rep->hdr.tags_header_va - rep->hdr.tag_memory_base);
    if (thdr_file_off + 0x48u > fsize) {
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "tags_header out of file bounds.");
        return 0;
    }

    uint8_t th[0x48];
    if (MCC_FSEEK(f, thdr_file_off) != 0 || fread(th, 1, sizeof(th), f) != sizeof(th)) {
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Failed reading 64-bit tags_header.");
        return 0;
    }
    if (memcmp(th + 0x44, "sgat", 4) != 0) {
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Bad tags_header signature (expected sgat).");
        return 0;
    }

    rep->group_count = rd_u32(th + 0x00);
    uint64_t groups_va = rd_u64(th + 0x08);
    rep->instance_count = rd_u32(th + 0x10);
    uint64_t instances_va = rd_u64(th + 0x18);
    rep->global_count = rd_u32(th + 0x20);

    if (rep->group_count == 0u || rep->group_count > 1024u ||
        rep->instance_count == 0u || rep->instance_count > 262144u ||
        groups_va < rep->hdr.tag_memory_base || instances_va < rep->hdr.tag_memory_base) {
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Tag table counts or VAs out of range.");
        return 0;
    }

    uint64_t groups_off = (uint64_t)rep->hdr.tag_file_off + (groups_va - rep->hdr.tag_memory_base);
    uint64_t inst_off = (uint64_t)rep->hdr.tag_file_off + (instances_va - rep->hdr.tag_memory_base);
    size_t groups_bytes = (size_t)rep->group_count * 16u;
    size_t inst_bytes = (size_t)rep->instance_count * 8u;
    if (groups_off + groups_bytes > fsize || inst_off + inst_bytes > fsize) {
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Tag groups/instances extend past EOF.");
        return 0;
    }

    uint8_t *groups_raw = (uint8_t *)malloc(groups_bytes);
    uint8_t *inst_raw = (uint8_t *)malloc(inst_bytes);
    if (!groups_raw || !inst_raw) {
        free(groups_raw);
        free(inst_raw);
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Out of memory allocating tag tables.");
        return 0;
    }
    if (MCC_FSEEK(f, groups_off) != 0 || fread(groups_raw, 1, groups_bytes, f) != groups_bytes ||
        MCC_FSEEK(f, inst_off) != 0 || fread(inst_raw, 1, inst_bytes, f) != inst_bytes) {
        free(groups_raw);
        free(inst_raw);
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Failed reading tag groups/instances.");
        return 0;
    }

    uint32_t *tname_idx = 0;
    uint8_t *tname_buf = 0;
    uint32_t tn_idx_off = (uint32_t)((int64_t)(uint64_t)rep->hdr.tag_name_idx_off + (int64_t)rep->hdr.section_masks[0]);
    uint32_t tn_buf_off = (uint32_t)((int64_t)(uint64_t)rep->hdr.tag_name_buf_off + (int64_t)rep->hdr.section_masks[0]);
    if (rep->hdr.tag_name_count > 0u && rep->hdr.tag_name_count <= 262144u &&
        rep->hdr.tag_name_buf_size > 0u && rep->hdr.tag_name_buf_size <= 32u * 1024u * 1024u &&
        (uint64_t)tn_idx_off + (uint64_t)rep->hdr.tag_name_count * 4u <= fsize &&
        (uint64_t)tn_buf_off + rep->hdr.tag_name_buf_size <= fsize) {
        tname_idx = (uint32_t *)malloc((size_t)rep->hdr.tag_name_count * 4u);
        tname_buf = (uint8_t *)malloc((size_t)rep->hdr.tag_name_buf_size);
        if (tname_idx && tname_buf) {
            if (MCC_FSEEK(f, tn_idx_off) != 0 ||
                fread(tname_idx, 1, (size_t)rep->hdr.tag_name_count * 4u, f) != (size_t)rep->hdr.tag_name_count * 4u ||
                MCC_FSEEK(f, tn_buf_off) != 0 ||
                fread(tname_buf, 1, (size_t)rep->hdr.tag_name_buf_size, f) != (size_t)rep->hdr.tag_name_buf_size) {
                free(tname_idx); tname_idx = 0;
                free(tname_buf); tname_buf = 0;
            }
        } else {
            free(tname_idx); tname_idx = 0;
            free(tname_buf); tname_buf = 0;
        }
    }

    uint32_t blocks_verified = 0;
    uint64_t tag_base = rep->hdr.tag_memory_base;
    uint64_t tag_limit = tag_base + (uint64_t)rep->hdr.tags_size;

    for (uint32_t i = 0; i < rep->instance_count; i++) {
        int16_t gidx = (int16_t)rd_u16(inst_raw + (size_t)i * 8u);
        uint32_t tok = rd_u32(inst_raw + (size_t)i * 8u + 4u);
        if (gidx < 0 || (uint32_t)gidx >= rep->group_count)
            continue;
        char gs[5];
        group_tag_str(groups_raw + (size_t)gidx * 16u, gs);
        uint64_t va = ((uint64_t)tok) << 2;

        if (strcmp(gs, "scnr") == 0) {
            rep->cnt_scnr++;
            if (!rep->scnr_tag_name[0])
                read_tag_name(tname_idx, rep->hdr.tag_name_count, tname_buf, rep->hdr.tag_name_buf_size,
                              i, rep->scnr_tag_name, sizeof(rep->scnr_tag_name));
            if (do_stage_dry_run && va >= tag_base && va + 0x40u <= tag_limit)
                blocks_verified++;
        } else if (strcmp(gs, "sbsp") == 0) {
            rep->cnt_sbsp++;
            if (do_stage_dry_run && va >= tag_base && va + 0x20u <= tag_limit)
                blocks_verified++;
        } else if (strcmp(gs, "bitm") == 0) {
            rep->cnt_bitm++;
            if (tok != 0u && va >= tag_base && va + 0x70u <= tag_limit) {
                if (rep->bitm_probed < (do_stage_dry_run ? rep->cnt_bitm : 128u)) {
                    uint8_t bt[0x68];
                    uint64_t bfile = (uint64_t)rep->hdr.tag_file_off + (va - tag_base);
                    if (bfile + sizeof(bt) <= fsize && MCC_FSEEK(f, bfile) == 0 &&
                        fread(bt, 1, sizeof(bt), f) == sizeof(bt)) {
                        uint32_t bcnt = rd_u32(bt + 0x60);
                        uint32_t btok = rd_u32(bt + 0x64);
                        uint64_t bva = ((uint64_t)btok) << 2;
                        if (bcnt > 0u && bcnt < 256u && bva >= tag_base && bva + 0x30u <= tag_limit) {
                            uint8_t bd[0x30];
                            uint64_t bd_file = (uint64_t)rep->hdr.tag_file_off + (bva - tag_base);
                            if (bd_file + sizeof(bd) <= fsize && MCC_FSEEK(f, bd_file) == 0 &&
                                fread(bd, 1, sizeof(bd), f) == sizeof(bd)) {
                                uint16_t bflags = rd_u16(bd + 12);
                                rep->bitm_probed++;
                                if (bflags & 0x0008u)
                                    rep->bitm_tiled_xenos++;
                                else
                                    rep->bitm_linear_pc++;
                                if (do_stage_dry_run)
                                    blocks_verified++;
                            }
                        }
                    }
                }
            }
        } else if (strcmp(gs, "snd!") == 0) {
            rep->cnt_snd++;
        } else if (strcmp(gs, "rmsh") == 0) {
            rep->cnt_rmsh++;
        } else if (strcmp(gs, "rmt2") == 0) {
            rep->cnt_rmt2++;
            rep->rmt2_total++;
            char rname[160];
            read_tag_name(tname_idx, rep->hdr.tag_name_count, tname_buf, rep->hdr.tag_name_buf_size,
                          i, rname, sizeof(rname));
            if (strncmp(rname, "shaders\\shader_templates\\", 25) == 0 ||
                strncmp(rname, "shaders\\decal_templates\\", 24) == 0 ||
                strncmp(rname, "shaders\\terrain_templates\\", 26) == 0 ||
                strncmp(rname, "shaders\\water_templates\\", 24) == 0) {
                rep->rmt2_standard_templates++;
            }
            if (do_stage_dry_run && va >= tag_base && va + 0x20u <= tag_limit)
                blocks_verified++;
        } else if (strcmp(gs, "pixl") == 0) {
            rep->cnt_pixl++;
        } else if (strcmp(gs, "vtsh") == 0) {
            rep->cnt_vtsh++;
        } else if (strcmp(gs, "zone") == 0) {
            rep->cnt_zone++;
        } else if (strcmp(gs, "play") == 0) {
            rep->cnt_play++;
        }
    }

    for (uint32_t i = 0; i < rep->group_count; i++) {
        char gs[5];
        group_tag_str(groups_raw + (size_t)i * 16u, gs);
        if (is_known_v11_schema_delta_group(gs))
            rep->v11_schema_delta_count++;
    }

    rep->needs_shared_map = (rep->cnt_play == 0u) ? 1 : 0;
    find_shared_map_path(mcc_game_dir, mod_dir, &rep->shared_map_found, rep->shared_map_path, sizeof(rep->shared_map_path));

    /* Always probe external MCC FMOD PC banks quickly (28-byte header reads). */
    {
        struct s_mcc_v13_audio_report ext_aud;
        if (mcc_v13_probe_external_fsb5(mcc_game_dir, mod_dir, &ext_aud) && ext_aud.fsb5_banks_found > 0u) {
            rep->fsb5_banks_found = ext_aud.fsb5_banks_found;
            rep->fsb5_vorbis_banks = ext_aud.fsb5_vorbis_banks;
            rep->fsb5_total_samples = ext_aud.fsb5_total_subsounds;
        }
    }

    free(tname_buf);
    free(tname_idx);
    free(inst_raw);
    free(groups_raw);
    fclose(f);

    if (do_stage_dry_run) {
        struct s_mcc_v13_arena arena;
        char aerr[128] = "";
        uint64_t tbytes = 0;
        if (mcc_v13_calc_linear_texture_layout(MCC_TEX_BC7, 1024u, 1024u, 1u, 11u, 1u, 0, 0u, &tbytes) &&
            tbytes > 1024u * 1024u) {
            rep->linear_tex_layout_ok = 1;
        }
        if (mcc_v13_load_tag_arena(map_path, expected_engine_id, mcc_game_dir, mod_dir, &arena, aerr, sizeof(aerr))) {
            rep->staged_tag_blocks_verified = blocks_verified;
            rep->shared_map_mounted = arena.shared_map_mounted;
            if (arena.shared_map_mounted)
                rep->shared_map_resource_mb = (uint32_t)(arena.shared_hdr.resource_size / (1024u * 1024u));

            char pack_path[512];
            find_default_shader_pack(rep->hdr.engine_id, pack_path, sizeof(pack_path));
            if (pack_path[0]) {
                struct s_mcc_v13_shader_remap_report srep;
                if (mcc_v13_remap_rmt2_against_pack(&arena, pack_path, &srep)) {
                    rep->rmt2_pack_template_count = srep.pack_template_count;
                    rep->rmt2_pack_exact_matches = srep.exact_matches;
                    rep->rmt2_pack_fallback_matches = srep.family_fallback_matches;
                }
            }

            struct s_mcc_v13_audio_report arep;
            if (mcc_v13_probe_audio_banks(map_path, &arena, &arep)) {
                rep->fsb5_banks_found += arep.fsb5_banks_found;
                rep->fsb5_vorbis_banks += arep.fsb5_vorbis_banks;
                rep->fsb5_total_samples += arep.fsb5_total_subsounds;
            }
            rep->staging_dry_run_ok = (rep->cnt_scnr > 0u && blocks_verified > 0u && arena.tag_data != 0) ? 1 : 0;
            mcc_v13_free_tag_arena(&arena);
        }
    }

    rep->valid_v13 = 1;
    if (do_stage_dry_run && rep->staging_dry_run_ok) {
        snprintf(rep->readiness_summary, sizeof(rep->readiness_summary),
                 "L2 OK: %u tags, rmt2 %u+%u/%u, shared=%uMB, FSB5=%u (%u smp), %d delta grp",
                 rep->instance_count,
                 rep->rmt2_pack_exact_matches, rep->rmt2_pack_fallback_matches, rep->rmt2_total,
                 rep->shared_map_resource_mb,
                 rep->fsb5_banks_found, rep->fsb5_total_samples,
                 rep->v11_schema_delta_count);
    } else if (!rep->engine_matches_host) {
        snprintf(rep->readiness_summary, sizeof(rep->readiness_summary),
                 "ENGINE MISMATCH: map engine_id=0x%x (host expects 0x%x)",
                 rep->hdr.engine_id, expected_engine_id);
    } else if (rep->needs_shared_map && !rep->shared_map_found) {
        snprintf(rep->readiness_summary, sizeof(rep->readiness_summary),
                 "VALID v13 (needs MCC shared.map — install/point MCC folder)");
    } else {
        snprintf(rep->readiness_summary, sizeof(rep->readiness_summary),
                 "VALID v13 (%u tags, %.1f MB arena, %u FSB5 smp) — ENTER to stage/load",
                 rep->instance_count, (double)rep->hdr.tags_size / (1024.0 * 1024.0),
                 rep->fsb5_total_samples);
    }
    return 1;
}

} // namespace

extern "C" int mcc_v13_probe_map(
    const char *map_path,
    uint32_t expected_engine_id,
    const char *mcc_game_dir,
    const char *mod_dir,
    struct s_mcc_v13_probe_report *out_report)
{
    return parse_v13_internal(map_path, expected_engine_id, mcc_game_dir, mod_dir, 0, out_report);
}

extern "C" int mcc_v13_prototype_stage_tags(
    const char *map_path,
    uint32_t expected_engine_id,
    const char *mcc_game_dir,
    const char *mod_dir,
    struct s_mcc_v13_probe_report *out_report)
{
    return parse_v13_internal(map_path, expected_engine_id, mcc_game_dir, mod_dir, 1, out_report);
}

extern "C" int mcc_v13_load_tag_arena(
    const char *map_path,
    uint32_t expected_engine_id,
    const char *mcc_game_dir,
    const char *mod_dir,
    struct s_mcc_v13_arena *out_arena,
    char *err_buf,
    size_t err_cap)
{
    if (!out_arena)
        return 0;
    memset(out_arena, 0, sizeof(*out_arena));
    if (!map_path || !map_path[0]) {
        if (err_buf) snprintf(err_buf, err_cap, "Empty map path.");
        return 0;
    }

    FILE *f = fopen(map_path, "rb");
    if (!f) {
        if (err_buf) snprintf(err_buf, err_cap, "Cannot open map file.");
        return 0;
    }
    if (!parse_v13_header_from_file(f, &out_arena->hdr, err_buf, err_cap)) {
        fclose(f);
        return 0;
    }
    if (expected_engine_id != 0u && out_arena->hdr.engine_id != expected_engine_id) {
        fclose(f);
        if (err_buf) snprintf(err_buf, err_cap, "Engine ID mismatch.");
        return 0;
    }
    uint64_t fsize = out_arena->hdr.file_size_on_disk;
    uint32_t tsz = out_arena->hdr.tags_size;
    if (tsz == 0u || tsz > 512u * 1024u * 1024u) {
        fclose(f);
        if (err_buf) snprintf(err_buf, err_cap, "Invalid tag arena size.");
        return 0;
    }
    uint64_t t_end = (uint64_t)out_arena->hdr.tag_file_off + (uint64_t)tsz;
    if (t_end > fsize) {
        fclose(f);
        if (err_buf) snprintf(err_buf, err_cap, "Tag section exceeds EOF.");
        return 0;
    }

    out_arena->tag_data = (uint8_t *)malloc(tsz);
    if (!out_arena->tag_data) {
        fclose(f);
        if (err_buf) snprintf(err_buf, err_cap, "Out of memory for tag arena.");
        return 0;
    }
    if (MCC_FSEEK(f, out_arena->hdr.tag_file_off) != 0 ||
        fread(out_arena->tag_data, 1, tsz, f) != tsz) {
        mcc_v13_free_tag_arena(out_arena);
        fclose(f);
        if (err_buf) snprintf(err_buf, err_cap, "Failed reading tag arena.");
        return 0;
    }
    out_arena->tag_data_size = tsz;

    if (out_arena->hdr.tags_header_va < out_arena->hdr.tag_memory_base) {
        mcc_v13_free_tag_arena(out_arena);
        fclose(f);
        if (err_buf) snprintf(err_buf, err_cap, "Invalid tags_header_va.");
        return 0;
    }
    uint64_t th_off = out_arena->hdr.tags_header_va - out_arena->hdr.tag_memory_base;
    if (th_off + 0x48u > (uint64_t)tsz) {
        mcc_v13_free_tag_arena(out_arena);
        fclose(f);
        if (err_buf) snprintf(err_buf, err_cap, "tags_header outside tag arena.");
        return 0;
    }
    const uint8_t *th = out_arena->tag_data + th_off;
    if (memcmp(th + 0x44, "sgat", 4) != 0) {
        mcc_v13_free_tag_arena(out_arena);
        fclose(f);
        if (err_buf) snprintf(err_buf, err_cap, "Bad sgat signature.");
        return 0;
    }

    out_arena->group_count = rd_u32(th + 0x00);
    uint64_t groups_va = rd_u64(th + 0x08);
    out_arena->instance_count = rd_u32(th + 0x10);
    uint64_t inst_va = rd_u64(th + 0x18);
    out_arena->global_count = rd_u32(th + 0x20);
    if (out_arena->group_count == 0u || out_arena->group_count > 1024u ||
        out_arena->instance_count == 0u || out_arena->instance_count > 262144u ||
        groups_va < out_arena->hdr.tag_memory_base || inst_va < out_arena->hdr.tag_memory_base) {
        mcc_v13_free_tag_arena(out_arena);
        fclose(f);
        if (err_buf) snprintf(err_buf, err_cap, "Invalid tag table bounds.");
        return 0;
    }
    uint64_t g_off = groups_va - out_arena->hdr.tag_memory_base;
    uint64_t i_off = inst_va - out_arena->hdr.tag_memory_base;
    if (g_off + (uint64_t)out_arena->group_count * 16u > (uint64_t)tsz ||
        i_off + (uint64_t)out_arena->instance_count * 8u > (uint64_t)tsz) {
        mcc_v13_free_tag_arena(out_arena);
        fclose(f);
        if (err_buf) snprintf(err_buf, err_cap, "Tag tables outside arena.");
        return 0;
    }
    /* Direct zero-copy pointers inside little-endian arena (no X360 byte swap needed). */
    out_arena->groups_raw = out_arena->tag_data + g_off;
    out_arena->instances_raw = out_arena->tag_data + i_off;

    /* Load optional debug tag-name table for rmt2 remapping and tag lookup. */
    uint32_t tn_idx_off = (uint32_t)((int64_t)(uint64_t)out_arena->hdr.tag_name_idx_off + (int64_t)out_arena->hdr.section_masks[0]);
    uint32_t tn_buf_off = (uint32_t)((int64_t)(uint64_t)out_arena->hdr.tag_name_buf_off + (int64_t)out_arena->hdr.section_masks[0]);
    if (out_arena->hdr.tag_name_count > 0u && out_arena->hdr.tag_name_count <= 262144u &&
        out_arena->hdr.tag_name_buf_size > 0u && out_arena->hdr.tag_name_buf_size <= 32u * 1024u * 1024u &&
        (uint64_t)tn_idx_off + (uint64_t)out_arena->hdr.tag_name_count * 4u <= fsize &&
        (uint64_t)tn_buf_off + out_arena->hdr.tag_name_buf_size <= fsize) {
        out_arena->tag_name_idx = (uint32_t *)malloc((size_t)out_arena->hdr.tag_name_count * 4u);
        out_arena->tag_name_buf = (uint8_t *)malloc((size_t)out_arena->hdr.tag_name_buf_size);
        if (out_arena->tag_name_idx && out_arena->tag_name_buf) {
            if (MCC_FSEEK(f, tn_idx_off) == 0 &&
                fread(out_arena->tag_name_idx, 1, (size_t)out_arena->hdr.tag_name_count * 4u, f) == (size_t)out_arena->hdr.tag_name_count * 4u &&
                MCC_FSEEK(f, tn_buf_off) == 0 &&
                fread(out_arena->tag_name_buf, 1, (size_t)out_arena->hdr.tag_name_buf_size, f) == (size_t)out_arena->hdr.tag_name_buf_size) {
                out_arena->tag_name_buf_size = out_arena->hdr.tag_name_buf_size;
            } else {
                free(out_arena->tag_name_idx); out_arena->tag_name_idx = 0;
                free(out_arena->tag_name_buf); out_arena->tag_name_buf = 0;
            }
        } else {
            free(out_arena->tag_name_idx); out_arena->tag_name_idx = 0;
            free(out_arena->tag_name_buf); out_arena->tag_name_buf = 0;
        }
    }

    out_arena->map_file = f;

    /* Mount secondary read-only shared.map stream when available. */
    int sfound = 0;
    char spath[512];
    find_shared_map_path(mcc_game_dir, mod_dir, &sfound, spath, sizeof(spath));
    if (sfound) {
        FILE *sf = fopen(spath, "rb");
        if (sf) {
            char serr[128] = "";
            if (parse_v13_header_from_file(sf, &out_arena->shared_hdr, serr, sizeof(serr))) {
                out_arena->shared_map_file = sf;
                out_arena->shared_map_mounted = 1;
            } else {
                fclose(sf);
            }
        }
    }

    out_arena->valid = 1;
    return 1;
}

extern "C" void mcc_v13_free_tag_arena(struct s_mcc_v13_arena *arena)
{
    if (!arena)
        return;
    if (arena->shared_map_file)
        fclose((FILE *)arena->shared_map_file);
    if (arena->map_file)
        fclose((FILE *)arena->map_file);
    free(arena->tag_name_buf);
    free(arena->tag_name_idx);
    free(arena->tag_data);
    memset(arena, 0, sizeof(*arena));
}

extern "C" void *mcc_v13_resolve_token(
    const struct s_mcc_v13_arena *arena,
    uint32_t addr_token,
    uint32_t min_bytes)
{
    if (!arena || !arena->valid || !arena->tag_data || addr_token == 0u)
        return 0;
    uint64_t va = ((uint64_t)addr_token) << 2;
    if (va < arena->hdr.tag_memory_base)
        return 0;
    uint64_t off = va - arena->hdr.tag_memory_base;
    if (off > (uint64_t)arena->tag_data_size || (uint64_t)min_bytes > (uint64_t)arena->tag_data_size - off)
        return 0;
    return arena->tag_data + off;
}

extern "C" int mcc_v13_find_tag(
    const struct s_mcc_v13_arena *arena,
    const char fourcc[4],
    const char *name_substr_opt,
    uint32_t *out_inst_idx)
{
    if (!arena || !arena->valid || !fourcc || !arena->groups_raw || !arena->instances_raw)
        return 0;
    for (uint32_t i = 0; i < arena->instance_count; i++) {
        int16_t gidx = (int16_t)rd_u16(arena->instances_raw + (size_t)i * 8u);
        if (gidx < 0 || (uint32_t)gidx >= arena->group_count)
            continue;
        char gs[5];
        group_tag_str(arena->groups_raw + (size_t)gidx * 16u, gs);
        if (memcmp(gs, fourcc, 4) != 0)
            continue;
        if (name_substr_opt && name_substr_opt[0]) {
            char tname[260];
            read_tag_name(arena->tag_name_idx, arena->hdr.tag_name_count,
                          arena->tag_name_buf, arena->tag_name_buf_size, i, tname, sizeof(tname));
            if (!str_contains_ci(tname, name_substr_opt))
                continue;
        }
        if (out_inst_idx) *out_inst_idx = i;
        return 1;
    }
    return 0;
}

extern "C" int mcc_v13_read_resource_bytes(
    const struct s_mcc_v13_arena *arena,
    int from_shared,
    uint64_t rel_offset,
    void *dst,
    size_t len)
{
    if (!arena || !arena->valid || !dst || len == 0)
        return 0;
    FILE *f = from_shared ? (FILE *)arena->shared_map_file : (FILE *)arena->map_file;
    const struct s_mcc_v13_header_info *h = from_shared ? &arena->shared_hdr : &arena->hdr;
    if (!f)
        return 0;
    uint64_t abs_off = (uint64_t)h->resource_file_off + rel_offset;
    if (rel_offset > (uint64_t)h->resource_size || len > (uint64_t)h->resource_size - rel_offset)
        return 0;
    if (abs_off > h->file_size_on_disk || len > h->file_size_on_disk - abs_off)
        return 0;
    if (MCC_FSEEK(f, abs_off) != 0)
        return 0;
    return (fread(dst, 1, len, f) == len) ? 1 : 0;
}

extern "C" int mcc_v13_calc_linear_texture_layout(
    int fmt,
    uint32_t width,
    uint32_t height,
    uint32_t depth,
    uint32_t mip_count,
    uint32_t array_layers,
    struct s_mcc_v13_tex_mip *out_mips,
    uint32_t max_mips,
    uint64_t *out_total_bytes)
{
    uint32_t bw = 1u, bh = 1u, bpb = 0u;
    switch (fmt) {
    case MCC_TEX_BC1:
    case MCC_TEX_BC4:
        bw = 4u; bh = 4u; bpb = 8u; break;
    case MCC_TEX_BC2:
    case MCC_TEX_BC3:
    case MCC_TEX_BC5:
    case MCC_TEX_BC7:
        bw = 4u; bh = 4u; bpb = 16u; break;
    case MCC_TEX_RGBA8:
    case MCC_TEX_BGRA8:
        bw = 1u; bh = 1u; bpb = 4u; break;
    case MCC_TEX_R8:
        bw = 1u; bh = 1u; bpb = 1u; break;
    case MCC_TEX_R8G8:
        bw = 1u; bh = 1u; bpb = 2u; break;
    default:
        return 0;
    }
    if (width == 0u || height == 0u || depth == 0u || mip_count == 0u || array_layers == 0u)
        return 0;

    uint64_t layer_bytes = 0u;
    uint32_t mw = width, mh = height, md = depth;
    for (uint32_t m = 0; m < mip_count; m++) {
        uint32_t bx = (mw + bw - 1u) / bw;
        uint32_t by = (mh + bh - 1u) / bh;
        uint32_t row_pitch = bx * bpb;
        uint64_t slice_pitch = (uint64_t)row_pitch * (uint64_t)by;
        uint64_t mip_sz = slice_pitch * (uint64_t)md;
        if (out_mips && m < max_mips) {
            out_mips[m].width = mw;
            out_mips[m].height = mh;
            out_mips[m].depth = md;
            out_mips[m].row_pitch = row_pitch;
            out_mips[m].slice_pitch = (uint32_t)slice_pitch;
            out_mips[m].offset = (uint32_t)layer_bytes;
            out_mips[m].size = (uint32_t)mip_sz;
        }
        layer_bytes += mip_sz;
        mw = (mw > 1u) ? (mw >> 1) : 1u;
        mh = (mh > 1u) ? (mh >> 1) : 1u;
        md = (md > 1u) ? (md >> 1) : 1u;
    }
    if (out_total_bytes)
        *out_total_bytes = layer_bytes * (uint64_t)array_layers;
    return 1;
}

extern "C" int mcc_v13_remap_rmt2_against_pack(
    const struct s_mcc_v13_arena *arena,
    const char *shader_pack_path,
    struct s_mcc_v13_shader_remap_report *out_rep)
{
    if (!out_rep)
        return 0;
    memset(out_rep, 0, sizeof(*out_rep));
    if (!arena || !arena->valid || !shader_pack_path || !shader_pack_path[0])
        return 0;

    FILE *pf = fopen(shader_pack_path, "rb");
    if (!pf)
        return 0;
    uint8_t ph[96];
    if (fread(ph, 1, sizeof(ph), pf) != sizeof(ph) || rd_u32(ph + 0x00) != H3SP_MAGIC) {
        fclose(pf);
        return 0;
    }
    uint32_t pver = rd_u32(ph + 0x04);
    uint32_t sh_cnt = rd_u32(ph + 0x18);
    uint32_t sh_off = rd_u32(ph + 0x1c);
    uint32_t st_sz = rd_u32(ph + 0x28);
    uint32_t st_off = rd_u32(ph + 0x2c);
    if (pver < 2u || sh_cnt == 0u || sh_cnt > 262144u || st_sz == 0u || st_sz > 64u * 1024u * 1024u) {
        fclose(pf);
        return 0;
    }

    size_t sh_bytes = (size_t)sh_cnt * 36u;
    uint8_t *sh_tab = (uint8_t *)malloc(sh_bytes);
    char *str_tab = (char *)malloc((size_t)st_sz + 1u);
    if (!sh_tab || !str_tab) {
        free(sh_tab); free(str_tab); fclose(pf);
        return 0;
    }
    if (MCC_FSEEK(pf, sh_off) != 0 || fread(sh_tab, 1, sh_bytes, pf) != sh_bytes ||
        MCC_FSEEK(pf, st_off) != 0 || fread(str_tab, 1, st_sz, pf) != st_sz) {
        free(sh_tab); free(str_tab); fclose(pf);
        return 0;
    }
    str_tab[st_sz] = '\0';
    fclose(pf);

    /* Deduplicate template hashes & family prefixes into simple flat arrays for zero-STL speed. */
    uint32_t *tpl_hashes = (uint32_t *)malloc((size_t)sh_cnt * sizeof(uint32_t));
    uint32_t *tpl_offsets = (uint32_t *)malloc((size_t)sh_cnt * sizeof(uint32_t));
    uint32_t *fam_hashes = (uint32_t *)malloc(256u * sizeof(uint32_t));
    uint32_t tpl_n = 0, fam_n = 0;
    if (!tpl_hashes || !tpl_offsets || !fam_hashes) {
        free(tpl_hashes); free(tpl_offsets); free(fam_hashes);
        free(sh_tab); free(str_tab);
        return 0;
    }
    for (uint32_t i = 0; i < sh_cnt; i++) {
        const uint8_t *se = sh_tab + (size_t)i * 36u;
        if (se[0] != 1u) /* k_shader_pack_kind_template */
            continue;
        uint32_t noff = rd_u32(se + 8u);
        if (noff >= st_sz)
            continue;
        const char *name = str_tab + noff;
        uint32_t nh = fnv1a_path_ci(name);
        int dup = 0;
        if (tpl_n > 0u && tpl_hashes[tpl_n - 1u] == nh && str_eq_ci(str_tab + tpl_offsets[tpl_n - 1u], name))
            dup = 1;
        if (!dup) {
            tpl_hashes[tpl_n] = nh;
            tpl_offsets[tpl_n] = noff;
            tpl_n++;
        }
        char fam[160];
        extract_shader_family(name, fam, sizeof(fam));
        if (fam[0]) {
            uint32_t fh = fnv1a_path_ci(fam);
            int fdup = 0;
            for (uint32_t k = 0; k < fam_n; k++) {
                if (fam_hashes[k] == fh) { fdup = 1; break; }
            }
            if (!fdup && fam_n < 256u)
                fam_hashes[fam_n++] = fh;
        }
    }

    out_rep->pack_opened = 1;
    out_rep->pack_version = pver;
    out_rep->pack_shader_count = sh_cnt;
    out_rep->pack_template_count = tpl_n;

    for (uint32_t i = 0; i < arena->instance_count; i++) {
        int16_t gidx = (int16_t)rd_u16(arena->instances_raw + (size_t)i * 8u);
        if (gidx < 0 || (uint32_t)gidx >= arena->group_count)
            continue;
        char gs[5];
        group_tag_str(arena->groups_raw + (size_t)gidx * 16u, gs);
        if (strcmp(gs, "rmt2") != 0)
            continue;
        out_rep->rmt2_total++;

        char rname[260];
        read_tag_name(arena->tag_name_idx, arena->hdr.tag_name_count,
                      arena->tag_name_buf, arena->tag_name_buf_size, i, rname, sizeof(rname));
        if (!rname[0]) {
            out_rep->unmatched++;
            continue;
        }
        uint32_t rh = fnv1a_path_ci(rname);
        int matched = 0;
        for (uint32_t t = 0; t < tpl_n; t++) {
            if (tpl_hashes[t] == rh && str_eq_ci(str_tab + tpl_offsets[t], rname)) {
                out_rep->exact_matches++;
                matched = 1;
                break;
            }
        }
        if (!matched) {
            char fam[160];
            extract_shader_family(rname, fam, sizeof(fam));
            uint32_t fh = fnv1a_path_ci(fam);
            for (uint32_t k = 0; k < fam_n; k++) {
                if (fam_hashes[k] == fh) {
                    out_rep->family_fallback_matches++;
                    matched = 1;
                    break;
                }
            }
        }
        if (!matched)
            out_rep->unmatched++;
    }

    free(fam_hashes);
    free(tpl_offsets);
    free(tpl_hashes);
    free(str_tab);
    free(sh_tab);
    return 1;
}

extern "C" int mcc_v13_resolve_shader_pack(int is_odst, char *out_path, size_t cap)
{
    if (!out_path || cap == 0)
        return 0;
    out_path[0] = '\0';

    const char *env_name = is_odst ? "ODST_SHADER_PACK" : "HALO3_SHADER_PACK";
    const char *pack_file = is_odst ? "odst_shaders_performance.pack" : "halo3_shaders_performance.pack";
#if defined(_WIN32)
    char env_buf[512];
    unsigned long en = GetEnvironmentVariableA(env_name, env_buf, (unsigned long)sizeof(env_buf));
    if (en > 0u && en < sizeof(env_buf) && file_exists_readable(env_buf)) {
        snprintf(out_path, cap, "%s", env_buf);
        return 1;
    }
    char exe_buf[512];
    unsigned long mn = GetModuleFileNameA(0, exe_buf, (unsigned long)sizeof(exe_buf));
    if (mn > 0u && mn < sizeof(exe_buf)) {
        char *slash = 0;
        for (char *p = exe_buf; *p; p++) {
            if (*p == '\\' || *p == '/') slash = p;
        }
        if (slash) {
            slash[1] = '\0';
            char cand[640];
            snprintf(cand, sizeof(cand), "%s%s", exe_buf, pack_file);
            if (file_exists_readable(cand)) {
                snprintf(out_path, cap, "%s", cand);
                return 1;
            }
            snprintf(cand, sizeof(cand), "%sshaders\\%s", exe_buf, pack_file);
            if (file_exists_readable(cand)) {
                snprintf(out_path, cap, "%s", cand);
                return 1;
            }
        }
    }
#else
    const char *env_val = getenv(env_name);
    if (env_val && env_val[0] && file_exists_readable(env_val)) {
        snprintf(out_path, cap, "%s", env_val);
        return 1;
    }
#endif

    const char *cands_h3[5] = {
        "halo3_shaders_performance.pack",
        "shaders\\halo3_shaders_performance.pack",
        "Suite\\FaberH3\\halo3_shaders_performance.pack",
        "FaberH3\\FaberH3 - Testing\\build\\windows\\halo3_shaders_performance.pack",
        "FaberOnline\\FaberOnline - Testing\\build\\windows\\Suite\\FaberH3\\halo3_shaders_performance.pack"
    };
    const char *cands_odst[5] = {
        "odst_shaders_performance.pack",
        "shaders\\odst_shaders_performance.pack",
        "Suite\\FaberODST\\odst_shaders_performance.pack",
        "FaberODST\\FaberODST - Testing\\build\\windows\\odst_shaders_performance.pack",
        "FaberOnline\\FaberOnline - Testing\\build\\windows\\Suite\\FaberODST\\odst_shaders_performance.pack"
    };
    const char *const *cands = is_odst ? cands_odst : cands_h3;
    for (int i = 0; i < 5; i++) {
        if (file_exists_readable(cands[i])) {
            snprintf(out_path, cap, "%s", cands[i]);
            return 1;
        }
    }
    return 0;
}

extern "C" int mcc_v13_probe_external_fsb5(
    const char *mcc_game_dir,
    const char *mod_dir,
    struct s_mcc_v13_audio_report *out_rep)
{
    if (!out_rep)
        return 0;
    memset(out_rep, 0, sizeof(*out_rep));

    const char *banks[5] = { "english.fsb", "sfx.fsb", "music.fsb", "dialog.fsb", "ambient.fsb" };
    const char *roots[2] = { mod_dir, mcc_game_dir };
    char path[640];
    int found = 0;
    for (int r = 0; r < 2; r++) {
        if (!roots[r] || !roots[r][0])
            continue;
        for (int b = 0; b < 5; b++) {
            snprintf(path, sizeof(path), "%s\\fmod\\pc\\%s", roots[r], banks[b]);
            if (probe_single_fsb5_file(path, out_rep))
                found = 1;
        }
    }
    return found;
}

extern "C" int mcc_v13_probe_audio_banks(
    const char *map_path,
    const struct s_mcc_v13_arena *arena,
    struct s_mcc_v13_audio_report *out_rep)
{
    if (!out_rep)
        return 0;
    memset(out_rep, 0, sizeof(*out_rep));
    if (!map_path || !map_path[0] || !arena || !arena->valid)
        return 0;

    FILE *f = (FILE *)arena->map_file;
    if (!f)
        return 0;

    /* Bounded scan (up to 64 MB of resource section) for FMOD FSB5 headers. */
    uint64_t scan_limit = (uint64_t)arena->hdr.resource_size;
    if (scan_limit > 64ULL * 1024ULL * 1024ULL)
        scan_limit = 64ULL * 1024ULL * 1024ULL;
    const size_t chunk_sz = 1u * 1024u * 1024u;
    uint8_t *buf = (uint8_t *)malloc(chunk_sz + 64u);
    if (!buf)
        return 0;

    out_rep->scanned = 1;
    uint64_t off = 0;
    while (off < scan_limit) {
        size_t want = (size_t)((scan_limit - off > chunk_sz) ? chunk_sz : (scan_limit - off));
        uint64_t abs_off = (uint64_t)arena->hdr.resource_file_off + off;
        if (abs_off + want > arena->hdr.file_size_on_disk)
            break;
        if (MCC_FSEEK(f, abs_off) != 0)
            break;
        size_t got = fread(buf, 1, want, f);
        if (got < 60u)
            break;
        out_rep->bytes_scanned += (uint64_t)got;

        for (size_t i = 0; i + 60u <= got; i += 4u) {
            if (buf[i] == 'F' && buf[i + 1] == 'S' && buf[i + 2] == 'B' && buf[i + 3] == '5') {
                uint32_t ver = rd_u32(buf + i + 4u);
                uint32_t num_samples = rd_u32(buf + i + 8u);
                uint32_t mode = rd_u32(buf + i + 24u);
                if (ver == 1u && num_samples > 0u && num_samples < 65536u && mode > 0u && mode <= 20u) {
                    out_rep->fsb5_banks_found++;
                    out_rep->fsb5_total_subsounds += num_samples;
                    if (mode == 1u || mode == 2u) out_rep->fsb5_pcm_banks++;
                    else if (mode == 11u) out_rep->fsb5_xma_banks++;
                    else if (mode == 15u) out_rep->fsb5_vorbis_banks++;
                    else if (mode == 16u) out_rep->fsb5_fadpcm_banks++;
                }
            }
        }
        off += (uint64_t)got;
    }

    free(buf);
    return 1;
}

extern "C" int mcc_v13_peek_header(
    const char *map_path,
    uint32_t *out_version,
    uint32_t *out_engine_id,
    char *out_name,
    size_t name_cap,
    char *out_scenario,
    size_t scen_cap,
    uint64_t *out_file_size)
{
    if (out_version) *out_version = 0;
    if (out_engine_id) *out_engine_id = 0;
    if (out_name && name_cap) out_name[0] = '\0';
    if (out_scenario && scen_cap) out_scenario[0] = '\0';
    if (out_file_size) *out_file_size = 0;
    if (!map_path || !map_path[0])
        return 0;

    FILE *f = fopen(map_path, "rb");
    if (!f)
        return 0;
    MCC_FSEEK_END(f);
    uint64_t fsz = MCC_FTELL(f);
    if (out_file_size) *out_file_size = fsz;
    if (fsz < 0x200ULL || MCC_FSEEK(f, 0) != 0) {
        fclose(f);
        return 0;
    }
    uint8_t buf[0x200];
    size_t got = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (got < 0x200u)
        return 0;

    if (memcmp(buf, "daeh", 4) == 0) {
        if (out_version) *out_version = rd_u32(buf + 0x04);
        if (out_engine_id) *out_engine_id = rd_u32(buf + 0x0c);
    } else if (memcmp(buf, "head", 4) == 0) {
        uint32_t ver_be = ((uint32_t)buf[4] << 24) | ((uint32_t)buf[5] << 16) | ((uint32_t)buf[6] << 8) | buf[7];
        if (out_version) *out_version = ver_be;
        if (out_engine_id) *out_engine_id = 0x360u;
    } else {
        return 0;
    }
    if (out_name && name_cap) copy_cstr(out_name, name_cap, buf + 0x00c0, 32);
    if (out_scenario && scen_cap) copy_cstr(out_scenario, scen_cap, buf + 0x00e0, 256);
    return 1;
}
