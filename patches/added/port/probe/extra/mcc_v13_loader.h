#ifndef PORT_MCC_V13_LOADER_H
#define PORT_MCC_V13_LOADER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MCC_V13_ENGINE_HALO3 0x202u
#define MCC_V13_ENGINE_ODST  0x205u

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
    char readiness_summary[256];
};

/* Parse and inspect an MCC v13 .map file (supports 64-bit offsets > 4 GB and Workshop/retail masks). */
int mcc_v13_probe_map(
    const char *map_path,
    uint32_t expected_engine_id,
    const char *mcc_game_dir,
    const char *mod_dir,
    struct s_mcc_v13_probe_report *out_report);

/* Layer 2 prototype dry-run: stages tag group/instance tables and validates shifted (token << 2)
 * pointer fixups across scnr, bitm, and rmt2 blocks inside a temporary host arena. */
int mcc_v13_prototype_stage_tags(
    const char *map_path,
    uint32_t expected_engine_id,
    const char *mcc_game_dir,
    const char *mod_dir,
    struct s_mcc_v13_probe_report *out_report);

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
