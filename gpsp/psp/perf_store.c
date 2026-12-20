/* perf_store.c — zero-I/O RAM ring buffer for perf_log_v2.csv (Stage 5.1). */
#include "perf_store.h"

#include <stdio.h>
#include <string.h>

#ifdef __PSP__
#define PERF_STORE_SEC __attribute__((section(".text.fe_cold2"), noinline, optimize("Os")))
#else
#define PERF_STORE_SEC
#endif

/* Fixed ring in normal .bss (Makefile builds with -G0; never .sbss, never
 * the GE volatile pool).  512 * sizeof(perf_row_t) <= 64 KiB. */
static perf_row_t g_perf_ring[PERF_RING_ROWS];
static unsigned   g_perf_head;
static unsigned   g_perf_count;
static unsigned   g_perf_lost_rows;

static int  g_sess_pending;
static char g_sess_build[48];
static char g_sess_time[40];
static int  g_sess_clock_mode;
static int  g_sess_smooth;
static char g_sess_game[128];

static void copy_str(char *dst, size_t cap, const char *src)
{
   if (!cap)
      return;
   if (!src)
   {
      dst[0] = '\0';
      return;
   }
   snprintf(dst, cap, "%s", src);
}

PERF_STORE_SEC
void perf_store_session(const char *build_tag, const char *time_stamp,
                        int clock_mode, int smooth, const char *game_name)
{
   copy_str(g_sess_build, sizeof(g_sess_build), build_tag);
   copy_str(g_sess_time, sizeof(g_sess_time), time_stamp);
   g_sess_clock_mode = clock_mode;
   g_sess_smooth = smooth;
   copy_str(g_sess_game, sizeof(g_sess_game), game_name);
   g_sess_pending = 1;
}

PERF_STORE_SEC
void perf_ring_push(const perf_row_t *row)
{
   if (!row)
      return;
   g_perf_ring[g_perf_head] = *row;
   g_perf_head = (g_perf_head + 1u) % PERF_RING_ROWS;
   if (g_perf_count < PERF_RING_ROWS)
      g_perf_count++;
   else
      g_perf_lost_rows++;
}

PERF_STORE_SEC
unsigned perf_store_count(void)
{
   return g_perf_count;
}

PERF_STORE_SEC
unsigned perf_store_lost(void)
{
   return g_perf_lost_rows;
}

PERF_STORE_SEC
void perf_store_flush(const char *base_dir)
{
   char path[192];
   FILE *f;
   unsigned start, i;

   if (!base_dir || !base_dir[0] || !g_perf_count)
      return;
   snprintf(path, sizeof(path), "%s/perf_log_v2.csv", base_dir);
   f = fopen(path, "a");
   if (!f)
      return;
   fseek(f, 0, SEEK_END);
   if (ftell(f) == 0)
      fputs(PERF_CSV_V2_HEADER, f);
   if (g_sess_pending)
   {
      fprintf(f, "# session schema=4 build=%s time=%s clock_mode=%d "
              "smooth=%d game=%s\n",
              g_sess_build, g_sess_time, g_sess_clock_mode,
              g_sess_smooth, g_sess_game);
      g_sess_pending = 0;
   }
   if (g_perf_lost_rows)
   {
      fprintf(f, "# lost_rows=%u\n", g_perf_lost_rows);
      g_perf_lost_rows = 0;
   }
   start = (g_perf_head + PERF_RING_ROWS - g_perf_count) % PERF_RING_ROWS;
   for (i = 0; i < g_perf_count; i++)
   {
      const perf_row_t *r = &g_perf_ring[(start + i) % PERF_RING_ROWS];
      unsigned me_busy = (unsigned)((r->me_lower_us + r->me_upper_us) / 2u);
      fprintf(f, "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%d,%d,0x%x,"
              "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,"
              "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
              (unsigned)r->t_s, (unsigned)r->mhz, (unsigned)r->smooth,
              (unsigned)r->emu_fps, (unsigned)r->drw_fps,
              (unsigned)r->core_us, (unsigned)r->me_wait_us,
              me_busy, (unsigned)r->gu_us,
              (unsigned)r->ge_atlas_us, (unsigned)r->ge_emit_us,
              (int)r->gba_mode, (int)r->bld_mode, (unsigned)r->ge_why,
              (unsigned)r->ge_chk, (unsigned)r->ge_dec,
              (unsigned)r->ge_bld, (unsigned)r->ge_end,
              (unsigned)r->ge_room_sync_us, (unsigned)r->present_vb3,
              (unsigned)r->present_vb4plus, (unsigned)r->me81_lower_us,
              (unsigned)r->ge_syncs, (unsigned)r->me81_upper_us,
              (unsigned)r->me81_n, (unsigned)r->latch_unknown,
              (unsigned)r->clock_mode, (unsigned)r->bus_mhz,
              (unsigned)r->target_mhz, (unsigned)r->me_lower_us,
              (unsigned)r->me_upper_us, (unsigned)r->max_frame_us,
              (unsigned)r->ge_attempt, (unsigned)r->ge_accept,
              (unsigned)r->present_vb1, (unsigned)r->present_vb2,
              (unsigned)r->gov_reason);
   }
   g_perf_count = 0;
   fclose(f);
}
