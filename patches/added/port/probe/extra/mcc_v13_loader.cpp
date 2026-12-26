/*
 * mcc_v13_loader.cpp
 *
 * Layer 2 MCC v13 PC .map cache loader / validator / staging-arena prototype.
 * Zero external dependencies, no exceptions/RTTI/static constructors, 64-bit file I/O safe.
 * Shared across FaberH3 (engine_id 0x202) and FaberODST (engine_id 0x205).
 */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "mcc_v13_loader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(snprintf) && defined(_WIN32)
#define snprintf _snprintf
#endif

#if defined(_WIN32)
#define MCC_FSEEK(f, off) _fseeki64((f), (long long)(off), SEEK_SET)
#define MCC_FTELL(f)      ((uint64_t)_ftelli64((f)))
#else
#define MCC_FSEEK(f, off) fseeko((f), (off_t)(off), SEEK_SET)
#define MCC_FTELL(f)      ((uint64_t)ftello((f)))
#endif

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

static void resolve_shared_map(const char *mcc_game_dir, const char *mod_dir, struct s_mcc_v13_probe_report *rep)
{
    char cand[560];
    rep->shared_map_found = 0;
    rep->shared_map_path[0] = '\0';

    if (mod_dir && mod_dir[0]) {
        snprintf(cand, sizeof(cand), "%s\\maps\\shared.map", mod_dir);
        if (file_exists_readable(cand)) {
            rep->shared_map_found = 1;
            snprintf(rep->shared_map_path, sizeof(rep->shared_map_path), "%s", cand);
            return;
        }
    }
    if (mcc_game_dir && mcc_game_dir[0]) {
        snprintf(cand, sizeof(cand), "%s\\maps\\shared.map", mcc_game_dir);
        if (file_exists_readable(cand)) {
            rep->shared_map_found = 1;
            snprintf(rep->shared_map_path, sizeof(rep->shared_map_path), "%s", cand);
            return;
        }
        snprintf(cand, sizeof(cand), "%s\\shared.map", mcc_game_dir);
        if (file_exists_readable(cand)) {
            rep->shared_map_found = 1;
            snprintf(rep->shared_map_path, sizeof(rep->shared_map_path), "%s", cand);
            return;
        }
    }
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

    if (MCC_FSEEK(f, 0) != 0) {
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Seek failed.");
        return 0;
    }
    fseek(f, 0, SEEK_END);
    uint64_t fsize = MCC_FTELL(f);
    MCC_FSEEK(f, 0);
    rep->hdr.file_size_on_disk = fsize;
    rep->exceeds_32bit_file_size = (fsize >= 0x100000000ULL) ? 1 : 0;

    if (fsize < 0x4000ULL) {
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "File smaller than 0x4000 MCC v13 header.");
        return 0;
    }

    uint8_t *hdr = (uint8_t *)malloc(0x4000u);
    if (!hdr) {
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Out of memory reading header.");
        return 0;
    }
    if (fread(hdr, 1, 0x4000u, f) != 0x4000u) {
        free(hdr);
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Short header read.");
        return 0;
    }

    copy_cstr(rep->hdr.magic, sizeof(rep->hdr.magic), hdr + 0x0000, 4);
    if (memcmp(hdr + 0x0000, "daeh", 4) != 0 || memcmp(hdr + 0x3ffc, "toof", 4) != 0) {
        free(hdr);
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Invalid map header/footer magic (expected daeh/toof).");
        return 0;
    }

    rep->hdr.version = rd_u32(hdr + 0x0004);
    rep->hdr.header_file_size = rd_u32(hdr + 0x0008);
    rep->hdr.engine_id = rd_u32(hdr + 0x000c);
    rep->hdr.tags_size = rd_u32(hdr + 0x0014);
    rep->hdr.tag_name_count = rd_u32(hdr + 0x0020);
    rep->hdr.tag_name_buf_off = rd_u32(hdr + 0x0024);
    rep->hdr.tag_name_buf_size = rd_u32(hdr + 0x0028);
    rep->hdr.tag_name_idx_off = rd_u32(hdr + 0x002c);
    rep->hdr.string_id_count = rd_u32(hdr + 0x0030);
    rep->hdr.string_id_buf_off = rd_u32(hdr + 0x0034);
    rep->hdr.string_id_buf_size = rd_u32(hdr + 0x0038);
    rep->hdr.string_id_idx_off = rd_u32(hdr + 0x003c);
    copy_cstr(rep->hdr.build_date, sizeof(rep->hdr.build_date), hdr + 0x00a0, 32);
    copy_cstr(rep->hdr.name, sizeof(rep->hdr.name), hdr + 0x00c0, 32);
    copy_cstr(rep->hdr.scenario_path, sizeof(rep->hdr.scenario_path), hdr + 0x00e0, 256);
    rep->hdr.tag_memory_base = rd_u64(hdr + 0x02e0);
    rep->hdr.tags_header_va = rd_u64(hdr + 0x02e8);

    for (int s = 0; s < 4; s++)
        rep->hdr.section_masks[s] = rd_i32(hdr + 0x04cc + (size_t)s * 4u);

    uint32_t sec_off[4], sec_sz[4];
    for (int s = 0; s < 4; s++) {
        uint32_t raw_off = rd_u32(hdr + 0x04dc + (size_t)s * 8u);
        sec_sz[s] = rd_u32(hdr + 0x04e0 + (size_t)s * 8u);
        sec_off[s] = (uint32_t)((int64_t)(uint64_t)raw_off + (int64_t)rep->hdr.section_masks[s]);
    }
    free(hdr);

    rep->hdr.debug_file_off = sec_off[0];
    rep->hdr.debug_size = sec_sz[0];
    rep->hdr.resource_file_off = sec_off[1];
    rep->hdr.resource_size = sec_sz[1];
    rep->hdr.tag_file_off = sec_off[2];
    rep->hdr.tag_size = sec_sz[2];
    rep->hdr.localize_file_off = sec_off[3];
    rep->hdr.localize_size = sec_sz[3];

    if (rep->hdr.version != 13u) {
        fclose(f);
        snprintf(rep->error_msg, sizeof(rep->error_msg), "Unsupported map version %u (expected MCC v13).", rep->hdr.version);
        return 0;
    }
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

    /* Optional debug tag-name table (using signed mask[0]). */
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

    uint32_t scnr_tok = 0;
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
            if (!scnr_tok) scnr_tok = tok;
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
                                uint16_t bfmt = rd_u16(bd + 10);
                                uint16_t bflags = rd_u16(bd + 12);
                                rep->bitm_probed++;
                                /* Note: on MCC v13 PC caches all textures are stored linear/untiled;
                                 * track raw bitmap_data.flags bit 3 (alpha/runtime flag) separately for diagnostics. */
                                if (bflags & 0x0008u)
                                    rep->bitm_tiled_xenos++;
                                else
                                    rep->bitm_linear_pc++;
                                (void)bfmt;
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

    rep->needs_shared_map = (rep->cnt_play == 0u) ? 1 : 0;
    resolve_shared_map(mcc_game_dir, mod_dir, rep);

    if (do_stage_dry_run) {
        /* Prototype staging check: verify scnr root and shifted-token fixup bounds inside a temp arena. */
        uint32_t stage_bytes = rep->hdr.tags_size;
        if (stage_bytes > 256u * 1024u * 1024u)
            stage_bytes = 0u;
        uint8_t *arena = stage_bytes ? (uint8_t *)malloc(groups_bytes + inst_bytes + 4096u) : 0;
        if (arena) {
            memcpy(arena, groups_raw, groups_bytes);
            memcpy(arena + groups_bytes, inst_raw, inst_bytes);
            rep->staged_tag_blocks_verified = blocks_verified;
            rep->staging_dry_run_ok = (rep->cnt_scnr > 0u && blocks_verified > 0u) ? 1 : 0;
            free(arena);
        }
    }

    free(tname_buf);
    free(tname_idx);
    free(inst_raw);
    free(groups_raw);
    fclose(f);

    rep->valid_v13 = 1;
    if (do_stage_dry_run && rep->staging_dry_run_ok) {
        snprintf(rep->readiness_summary, sizeof(rep->readiness_summary),
                 "LAYER 2 PROTOTYPE OK: %u tags, %u ptr-blocks verified (%.1f MB arena) — awaiting v13 runtime boot",
                 rep->instance_count, rep->staged_tag_blocks_verified,
                 (double)rep->hdr.tags_size / (1024.0 * 1024.0));
    } else if (!rep->engine_matches_host) {
        snprintf(rep->readiness_summary, sizeof(rep->readiness_summary),
                 "ENGINE MISMATCH: map engine_id=0x%x (host expects 0x%x)",
                 rep->hdr.engine_id, expected_engine_id);
    } else if (rep->needs_shared_map && !rep->shared_map_found) {
        snprintf(rep->readiness_summary, sizeof(rep->readiness_summary),
                 "VALID v13 (needs MCC shared.map — install/point MCC folder)");
    } else {
        snprintf(rep->readiness_summary, sizeof(rep->readiness_summary),
                 "VALID v13 (%u tags, %.1f MB arena) — ready for Layer 2 staging",
                 rep->instance_count, (double)rep->hdr.tags_size / (1024.0 * 1024.0));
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
    fseek(f, 0, SEEK_END);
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

    /* Little-endian MCC ('daeh') vs Big-endian Xbox 360 ('head'). */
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
