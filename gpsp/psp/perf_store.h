/* perf_store.h -- zero-I/O RAM ring buffer for perf_log_v2.csv.
 *
 * During gameplay, perf_ring_push() copies one compact row into a fixed
 * 512-entry ring in normal .bss (never .sbss, never the GE volatile pool).
 * No fopen/fseek/fprintf/fclose ever runs on the gameplay path.
 * Buffered rows flush to <base>/perf_log_v2.csv only on pause menu open
 * (when count > 0) and session teardown (return to ROM list / exit).
 *
 * schema=4 (Stage 6.4b): the Stage 6.4 Lite metrics reuse fields that no
 * longer had a reader; perf_row_t stays exactly 112 B. */
#ifndef PERF_STORE_H
#define PERF_STORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PERF_RING_ROWS 512u

#define PERF_CSV_V2_HEADER \
   "t_s,mhz,smooth,emu_fps,drw_fps,core_us,me_wait_us," \
   "me_busy_us,gu_us,ge_atlas_us,ge_emit_us,gba_mode,bld_mode,ge_why," \
   "ge_chk,ge_dec,ge_bld,ge_end,ge_room_sync_us,present_vb3,present_vb4plus," \
   "me81_lower_us,ge_syncs,me81_upper_us,me81_n,latch_unknown," \
   "clock_mode,bus_mhz,target_mhz,me_lower_us,me_upper_us," \
   "max_frame_us,ge_attempt,ge_accept,present_vb1,present_vb2,gov_reason\n"

typedef struct perf_row
{
   uint32_t t_s;
   uint32_t emu_fps;
   uint32_t drw_fps;
   uint32_t core_us;
   uint32_t me_wait_us;
   uint32_t me_lower_us;
   uint32_t me_upper_us;
   uint32_t gu_us;
   uint32_t max_frame_us;
   uint32_t ge_atlas_us;        /* was smc */
   uint32_t ge_emit_us;         /* was dma */
   uint32_t ge_why;
   uint32_t ge_chk;             /* window averages over accepted GE frames */
   uint32_t ge_dec;
   uint32_t ge_bld;
   uint32_t ge_end;
   uint32_t ge_room_sync_us;    /* was ge_bands */
   uint16_t present_vb3;        /* was ge_nobj */
   uint16_t present_vb4plus;
   uint32_t me81_lower_us;      /* was ge_aff */
   uint32_t ge_syncs;           /* window sum of room syncs */
   uint32_t me81_upper_us;      /* was ge_opv */
   uint16_t me81_n;             /* was ge_bldc */
   uint16_t latch_unknown;
   uint32_t ge_attempt;
   uint32_t ge_accept;
   uint16_t mhz;
   uint16_t bus_mhz;
   uint16_t target_mhz;
   int8_t   gba_mode;
   int8_t   bld_mode;
   uint8_t  clock_mode;
   uint8_t  smooth;
   uint16_t present_vb1;        /* was stut_20 */
   uint16_t present_vb2;        /* was stut_34 */
   uint8_t  gov_reason;
   uint8_t  pad[1];
} perf_row_t;

_Static_assert(sizeof(perf_row_t) <= 128, "perf row exceeded budget");
_Static_assert(sizeof(perf_row_t) == 112, "perf row must stay 112 bytes");

void perf_store_session(const char *build_tag, const char *time_stamp,
                        int clock_mode, int smooth, const char *game_name);
void perf_ring_push(const perf_row_t *row);
unsigned perf_store_count(void);
unsigned perf_store_lost(void);
void perf_store_flush(const char *base_dir);

#ifdef __cplusplus
}
#endif

#endif /* PERF_STORE_H */
