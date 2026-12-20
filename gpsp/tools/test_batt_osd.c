/* test_batt_osd.c -- the side plate's mini font and compact FPS formatter.
 *
 * batt_fps_compact() turns the clean FPS chip ("59.7", "59.7 (29.9)") into
 * the narrow sidebar's rounded form ("60", "60/30"), parsing tenths instead
 * of stopping at the decimal point.  The 36 px sidebar still has to fit
 * every string the plate can draw.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "batt_osd.h"

static void check_compact(const char *text, const char *want)
{
   char out[12];
   int n = batt_fps_compact(text, out, sizeof(out));
   assert(n > 0);
   assert(strcmp(out, want) == 0);
   assert(batt_mini_w(out) <= 28);
   assert(batt_osd_x(36, batt_mini_w(out)) > 0);
}

static void test_compact(void)
{
   char out[12];

   check_compact("59.7", "60");
   check_compact("59.7 (29.9)", "60/30");
   check_compact("60(60) fps", "60");
   check_compact("44(21) fps", "44/21");
   check_compact("59 fps", "59");

   assert(batt_fps_compact("fps", out, sizeof(out)) == 0);
   assert(batt_fps_compact("", out, sizeof(out)) == 0);
   assert(batt_fps_compact(NULL, out, sizeof(out)) == 0);
}

static void test_font(void)
{
   int w;
   assert(batt_mini_rows('0', &w) != NULL && w == 5);
   assert(batt_mini_rows('.', &w) != NULL && w == 2);
   assert(batt_mini_rows('%', &w) != NULL && w == 5);
   assert(batt_mini_rows('V', &w) != NULL && w == 5);
   assert(batt_mini_rows('/', &w) != NULL && w == 4);
   assert(batt_mini_rows('z', &w) == NULL && w == 0);
   assert(batt_mini_w("75%") == 17);
   assert(batt_mini_w("100%") == 23);
   assert(batt_mini_w("3.90V") == 26);
   assert(batt_mini_w("") == 0);
}

int main(void)
{
   test_compact();
   test_font();
   printf("test_batt_osd: ok (compact FPS rounds tenths, legacy chip, widths)\n");
   return 0;
}
