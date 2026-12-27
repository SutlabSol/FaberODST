#ifndef PORT_MCC_V13_LOADER_H
#define PORT_MCC_V13_LOADER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MCC_V13_ENGINE_HALO3 0x202u
#define MCC_V13_ENGINE_ODST  0x205u

enum e_mcc_v13_tex_fmt {
    MCC_TEX_BC1   = 0,
    MCC_TEX_BC2   = 1,
    MCC_TEX_BC3   = 2,
    MCC_TEX_BC4   = 3,
    MCC_TEX_BC5   = 4,
    MCC_TEX_BC7   = 5,
    MCC_TEX_RGBA8 = 6,
    MCC_TEX_BGRA8 = 7,
    MCC_TEX_R8    = 8,
    MCC_TEX_R8G8  = 9
};

struct s_mcc_v13_tex_mip {
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t row_pitch;
    uint32_t slice_pitch;
    uint32_t offset;
    uint32_t size;
};

struct s_mcc_v13_header_info {
    char magic[5];
    uint32_t version;
    uint64_t file_size_on_disk;
    uint32_t header_file_size;
    uint32_t engine_id;
    char name[36];
    char scenario_path[260];
    char build_date[36];
    uint64_t tag_memory_base;
    uint64_t tags_header_va;
    uint32_t tags_size;
    uint32_t debug_file_off;
    uint32_t debug_size;
    uint32_t resource_file_off;
    uint32_t resource_size;
    uint32_t tag_file_off;
    uint32_t tag_size;
    uint32_t localize_file_off;
    uint32_t localize_size;
    int32_t section_masks[4];
    uint32_t tag_name_count;
    uint32_t tag_name_buf_off;
    uint32_t tag_name_buf_size;
    uint32_t tag_name_idx_off;
    uint32_t string_id_count;
    uint32_t string_id_buf_off;
    uint32_t string_id_buf_size;
    uint32_t string_id_idx_off;
};

struct s_mcc_v13_arena {
    int valid;
    struct s_mcc_v13_header_info hdr;
    uint8_t *tag_data;
    uint32_t tag_data_size;
    uint32_t group_count;
    uint8_t *groups_raw;
    uint32_t instance_count;
    uint8_t *instances_raw;
    uint32_t global_count;
    uint32_t *tag_name_idx;
    uint8_t *tag_name_buf;
    uint32_t tag_name_buf_size;
    void *map_file;
    void *shared_map_file;
    int shared_map_mounted;
    struct s_mcc_v13_header_info shared_hdr;
};

struct s_mcc_v13_shader_remap_report {
    int pack_opened;
    uint32_t pack_version;
    uint32_t pack_shader_count;
    uint32_t pack_template_count;
    uint32_t rmt2_total;
    uint32_t exact_matches;
    uint32_t family_fallback_matches;
    uint32_t unmatched;
};

struct s_mcc_v13_audio_report {
    int scanned;
    uint64_t bytes_scanned;
    uint32_t fsb5_banks_found;
    uint32_t fsb5_total_subsounds;
    uint32_t fsb5_pcm_banks;
    uint32_t fsb5_vorbis_banks;
    uint32_t fsb5_xma_banks;
    uint32_t fsb5_fadpcm_banks;
};

struct s_mcc_v13_probe_report {
    int valid_v13;
    int engine_matches_host;
    char error_msg[256];
    struct s_mcc_v13_header_info hdr;
    uint32_t group_count;
    uint32_t instance_count;
    uint32_t global_count;
    uint32_t cnt_scnr;
    uint32_t cnt_sbsp;
    uint32_t cnt_bitm;
    uint32_t cnt_snd;
    uint32_t cnt_rmsh;
    uint32_t cnt_rmt2;
    uint32_t cnt_pixl;
    uint32_t cnt_vtsh;
    uint32_t cnt_zone;
    uint32_t cnt_play;
    uint32_t bitm_probed;
    uint32_t bitm_linear_pc;
    uint32_t bitm_tiled_xenos;
    uint32_t rmt2_total;
    uint32_t rmt2_standard_templates;
    char scnr_tag_name[260];
    int needs_shared_map;
    int shared_map_found;
    char shared_map_path[512];
    int exceeds_32bit_file_size;
    int staging_dry_run_ok;
    uint32_t staged_tag_blocks_verified;
    /* Layer 2+ runtime adapter results */
    int linear_tex_layout_ok;
    uint32_t rmt2_pack_template_count;
    uint32_t rmt2_pack_exact_matches;
    uint32_t rmt2_pack_fallback_matches;
    int shared_map_mounted;
    uint32_t shared_map_resource_mb;
    uint32_t fsb5_banks_found;
    uint32_t fsb5_vorbis_banks;
    uint32_t fsb5_total_samples;
    int v11_schema_delta_count;
    int has_matching_xbox_scenario;
    char readiness_summary[256];
};

/* Parse and inspect an MCC v13 .map file (supports 64-bit offsets > 4 GB and Workshop/retail masks). */
int mcc_v13_probe_map(
    const char *map_path,
    uint32_t expected_engine_id,
    const char *mcc_game_dir,
    const char *mod_dir,
    struct s_mcc_v13_probe_report *out_report);

/* Layer 2 staging: loads 64-bit tag arena, verifies shifted (token << 2) pointers,
 * tests linear BCn layout, remaps rmt2 against local shader pack, mounts shared.map,
 * and probes FSB5 audio banks. */
int mcc_v13_prototype_stage_tags(
    const char *map_path,
    uint32_t expected_engine_id,
    const char *mcc_game_dir,
    const char *mod_dir,
    struct s_mcc_v13_probe_report *out_report);

/* Layer 2+ 64-bit Tag Arena loader (bypasses BE byte-swapping; mounts shared.map read-only when present). */
int mcc_v13_load_tag_arena(
    const char *map_path,
    uint32_t expected_engine_id,
    const char *mcc_game_dir,
    const char *mod_dir,
    struct s_mcc_v13_arena *out_arena,
    char *err_buf,
    size_t err_cap);

void mcc_v13_free_tag_arena(struct s_mcc_v13_arena *arena);

/* Resolves an MCC v13 shifted 32-bit address token (va = token << 2) directly into host tag_data. */
void *mcc_v13_resolve_token(
    const struct s_mcc_v13_arena *arena,
    uint32_t addr_token,
    uint32_t min_bytes);

/* Finds a tag instance index by 4-character group code and optional case-insensitive name substring. */
int mcc_v13_find_tag(
    const struct s_mcc_v13_arena *arena,
    const char fourcc[4],
    const char *name_substr_opt,
    uint32_t *out_inst_idx);

/* Reads resource bytes from the active map or mounted shared.map via 64-bit file I/O. */
int mcc_v13_read_resource_bytes(
    const struct s_mcc_v13_arena *arena,
    int from_shared,
    uint64_t rel_offset,
    void *dst,
    size_t len);

/* Vulkan/DX11 linear row-major texture layout calculator (bypasses Xenos untiling). */
int mcc_v13_calc_linear_texture_layout(
    int fmt,
    uint32_t width,
    uint32_t height,
    uint32_t depth,
    uint32_t mip_count,
    uint32_t array_layers,
    struct s_mcc_v13_tex_mip *out_mips,
    uint32_t max_mips,
    uint64_t *out_total_bytes);

/* Matches all map rmt2 tags against a real H3SP v2/v3/v4 shader pack. */
int mcc_v13_remap_rmt2_against_pack(
    const struct s_mcc_v13_arena *arena,
    const char *shader_pack_path,
    struct s_mcc_v13_shader_remap_report *out_rep);

/* Resolve active H3SP shader pack path (HALO3_SHADER_PACK / ODST_SHADER_PACK env, then default paths). */
int mcc_v13_resolve_shader_pack(int is_odst, char *out_path, size_t cap);

/* Probe external MCC FMOD PC banks (<mcc_game_dir>\fmod\pc\english.fsb, sfx.fsb, music.fsb, etc.). */
int mcc_v13_probe_external_fsb5(
    const char *mcc_game_dir,
    const char *mod_dir,
    struct s_mcc_v13_audio_report *out_rep);

/* Bounded chunked scan of resource section for FMOD FSB5 audio banks & codecs. */
int mcc_v13_probe_audio_banks(
    const char *map_path,
    const struct s_mcc_v13_arena *arena,
    struct s_mcc_v13_audio_report *out_rep);

/* Fast 512-byte header peek for instant mode filtering without reading full tag tables. */
int mcc_v13_peek_header(
    const char *map_path,
    uint32_t *out_version,
    uint32_t *out_engine_id,
    char *out_name,
    size_t name_cap,
    char *out_scenario,
    size_t scen_cap,
    uint64_t *out_file_size);

#ifdef __cplusplus
}
#endif

#endif /* PORT_MCC_V13_LOADER_H */
