/* perf_store.h — zero-I/O RAM ring buffer for perf_log_v2.csv (Stage 5.1).
 *
 * During gameplay, perf_ring_push() copies one compact row into a fixed
 * 512-entry ring in normal .bss (never .sbss, never the GE volatile pool).
 * No fopen/fseek/fprintf/fclose ever runs on the gameplay path.
 * Buffered rows flush to <base>/perf_log_v2.csv only on pause menu open
 * (when count > 0) and session teardown (return to ROM list / exit). */
#ifndef PERF_STORE_H
#define PERF_STORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PERF_RING_ROWS 512u

#define PERF_CSV_V2_HEADER \
   "t_s,mhz,smooth,emu_fps,drw_fps,core_us,me_wait_us," \
   "me_busy_us,gu_us,smc,dma,gba_mode,bld_mode,ge_why," \
   "ge_chk,ge_dec,ge_bld,ge_end,ge_bands,ge_nobj,ge_aff," \
   "ge_syncs,ge_opv,ge_bldc," \
   "clock_mode,bus_mhz,target_mhz,me_lower_us,me_upper_us," \
   "max_frame_us,ge_attempt,ge_accept,stut_20,stut_34,gov_reason\n"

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
   uint32_t smc;
   uint32_t dma;
   uint32_t ge_why;
   uint32_t ge_chk;
   uint32_t ge_dec;
   uint32_t ge_bld;
   uint32_t ge_end;
   uint32_t ge_bands;
   uint32_t ge_nobj;
   uint32_t ge_aff;
   uint32_t ge_syncs;
   uint32_t ge_opv;
   uint32_t ge_bldc;
   uint32_t ge_attempt;
   uint32_t ge_accept;
   uint16_t mhz;
   uint16_t bus_mhz;
   uint16_t target_mhz;
   uint16_t stut_20;
   uint16_t stut_34;
   int8_t   gba_mode;
   int8_t   bld_mode;
   uint8_t  clock_mode;
   uint8_t  smooth;
   uint8_t  gov_reason;
   uint8_t  pad[1];
} perf_row_t;

_Static_assert(sizeof(perf_row_t) <= 128, "perf row exceeded budget");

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
