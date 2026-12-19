/* test_batt_osd.c -- the side plate's mini font and telemetry parser.
 *
 * batt_perf_lines() splits the 2 Hz chip into the five vertical lines the
 * 36 px sidebar can hold.  Each line must stay <= 28 px so batt_osd_x()
 * still centres it with its 4 px margins, and the plain "60(60) fps" chip
 * must keep working through batt_fps_compact().
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "batt_osd.h"

static void check_lines(const char *text,
                        const char *const want[BATT_PERF_LINES])
{
   char out[BATT_PERF_LINES][BATT_PERF_LEN];
   int n, i, w;

   n = batt_perf_lines(text, out);
   assert(n == BATT_PERF_LINES);
   for (i = 0; i < BATT_PERF_LINES; i++)
   {
      assert(strcmp(out[i], want[i]) == 0);
      w = batt_mini_w(out[i]);
      assert(w > 0 && w <= 28);
      assert(batt_osd_x(36, w) > 0);
      assert(batt_osd_x(36, w) + w <= 36 - 4);
   }
}

static void test_perf_lines(void)
{
   static const char *const perf[BATT_PERF_LINES] =
      { "60F", "266M", "C61%", "M74%", "G12%" };
   static const char *const eco[BATT_PERF_LINES] =
      { "60/30", "166M", "C31%", "M24%", "G10%" };
   static const char *const full[BATT_PERF_LINES] =
      { "60F", "333M", "C100", "M100", "G100" };
   char out[BATT_PERF_LINES][BATT_PERF_LEN];

   check_lines("59.7 (59.7) 266MHz C61% M74% G12%", perf);
   check_lines("59.6 (29.8) 166MHz C31% M24% G10%", eco);
   check_lines("60.0 (60.0) 333MHz C100% M100% G100%", full);
   /* Values above 100 are clamped to the same 23 px form. */
   check_lines("60.0 (60.0) 333MHz C150% M120% G101%", full);

   /* Not this format: the caller keeps the old compact FPS path. */
   assert(batt_perf_lines("60(60) fps", out) == 0);
   assert(batt_perf_lines("44(21) fps", out) == 0);
   assert(batt_perf_lines("", out) == 0);
   assert(batt_perf_lines(NULL, out) == 0);

   /* Backward compatibility of the plain chip. */
   {
      char fps[12];
      assert(batt_fps_compact("60(60) fps", fps, sizeof(fps)) == 3);
      assert(strcmp(fps, "60F") == 0);
      assert(batt_fps_compact("44(21) fps", fps, sizeof(fps)) == 5);
      assert(strcmp(fps, "44/21") == 0);
   }
}

static void test_glyphs(void)
{
   static const char tags[] = { 'C', 'M', 'G' };
   int i, w;

   for (i = 0; i < 3; i++)
   {
      assert(batt_mini_rows(tags[i], &w) != NULL);
      assert(w == 5);
   }
   assert(batt_mini_w("C100") == 23);
   assert(batt_mini_w("60/30") == 28);
}

int main(void)
{
   test_perf_lines();
   test_glyphs();
   printf("test_batt_osd: ok (perf lines, 100%% clamp, widths, legacy FPS)\n");
   return 0;
}
