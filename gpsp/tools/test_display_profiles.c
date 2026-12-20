/* Per-console display profiles (docs/DISPLAY-FEATURES.md) against the real
 * config_psp.c and INI writer: migration from the pre-profile keys, profile
 * isolation, the live-console guard, clamping, and the I/O budget of the
 * in-game TRIANGLE save.  Linked with -Wl,--wrap=fopen to count rewrites. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../psp/config_psp.h"
#include "../psp/video_psp.h"
#include "../psp/batt_osd.h"
#include "fe_util.h"

static unsigned reads, writes;
FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *path, const char *mode)
{
   if (mode[0] == 'r') reads++;
   if (mode[0] == 'w') writes++;
   return __real_fopen(path, mode);
}
void fe_log(const char *fmt, ...) { (void)fmt; }
const char *vid_scale_name(int mode) { (void)mode; return "test"; }
const char *vid_filter_name(int mode) { (void)mode; return "test"; }

static const char *path = "/tmp/display-profiles-test.ini";

static void write_file(const char *text)
{
   FILE *f = fopen(path, "w");
   assert(f);
   fputs(text, f);
   fclose(f);
}

static long key(const char *k)
{
   return fe_ini_get_int(path, k, -99);
}

int main(void)
{
   int c;

   /* 1. MIGRATION: a pre-profile file.  Every console starts from today's
    *    values, so the first boot after the upgrade looks identical. */
   write_file("scale = 2\nfilter = 1\ngb_palette = 3\nconsole = 1\n");
   reads = writes = 0;
   pcfg_load(path);
   assert(writes == 0);                         /* loading never writes */
   assert(reads == 1);                          /* ...and reads the file ONCE */
   for (c = 0; c < FE_CONSOLE_COUNT; c++)
   {
      assert(g_pdisp[c].scale == 2);
      assert(g_pdisp[c].filter == 1);
      assert(g_pdisp[c].ambient == PCFG_AMBIENT_DEF);
      assert(g_pdisp[c].gb_palette == 3);
   }
   assert(pcfg_display_console() == FE_CONSOLE_GB);
   assert(g_pcfg.scale == 2 && g_pcfg.filter == 1 && g_pcfg.gb_palette == 3);
   puts("PASS migration: legacy scale/filter/gb_palette seed all three");

   /* 2. Editing the live (GB) profile, then the TRIANGLE-style save: only
    *    the GB keys change, and the file is read once and written once (it
    *    was 4 whole-file rewrites before fe_ini_doc, one per key). */
   g_pcfg.scale = VID_SCALE_INT2;
   g_pcfg.ambient = PCFG_AMB_ART;
   pcfg_display_commit();
   assert(g_pdisp[FE_CONSOLE_GB].scale == VID_SCALE_INT2);
   assert(g_pdisp[FE_CONSOLE_GBA].scale == 2);
   assert(g_pdisp[FE_CONSOLE_GBC].scale == 2);
   reads = writes = 0;
   assert(pcfg_display_save() == 0);
   assert(reads == 1 && writes == 1);           /* path.tmp, then renames */
   assert(key("scale_gb") == VID_SCALE_INT2 && key("bars_gb") == 1 &&
          key("ambient_gb") == -99);
   assert(key("scale_gba") == -99);             /* untouched consoles: absent */
   assert(key("scale") == 2);                   /* legacy key untouched */
   printf("PASS display save: %u read, %u write for one console\n", reads,
          writes);

   /* 3. Reload: GB keeps its edit, the others still migrate from legacy. */
   pcfg_load(path);
   assert(g_pdisp[FE_CONSOLE_GB].scale == VID_SCALE_INT2);
   assert(g_pdisp[FE_CONSOLE_GB].ambient == PCFG_AMB_ART);
   assert(g_pdisp[FE_CONSOLE_GBA].scale == 2);
   assert(g_pdisp[FE_CONSOLE_GBC].scale == 2);
   assert(g_pcfg.scale == VID_SCALE_INT2);      /* console = 1 (GB) is live */

   /* 4. The browser's console switch selects the profile it edits. */
   assert(pcfg_remember_console(FE_CONSOLE_GBA) == 0);
   assert(pcfg_display_console() == FE_CONSOLE_GBA);
   assert(g_pcfg.scale == 2 && g_pcfg.ambient == PCFG_AMBIENT_DEF);
   g_pcfg.filter = 0;
   pcfg_display_commit();

   /* 5. Live-console guard: g_pcfg.console moved WITHOUT a select (as a
    *    harness launch does before main selects) must not pour the GBA
    *    mirror into the GBC profile on save. */
   g_pcfg.console = FE_CONSOLE_GBC;
   pcfg_save();
   pcfg_load(path);
   assert(g_pdisp[FE_CONSOLE_GBA].filter == 0);
   assert(g_pdisp[FE_CONSOLE_GBC].filter == 1);
   assert(g_pdisp[FE_CONSOLE_GBC].scale == 2);
   assert(g_pdisp[FE_CONSOLE_GB].scale == VID_SCALE_INT2);
   /* Legacy keys mirror GBA (scale/filter) and GB (palette), for an older
    * build reading this file. */
   assert(key("scale") == 2 && key("filter") == 0 && key("gb_palette") == 3);
   assert(key("scale_gba") == 2 && key("filter_gba") == 0);
   assert(key("gb_palette_gba") == -99);         /* GBA has no DMG palette */
   assert(key("gb_palette_gbc") == 3);
   puts("PASS isolation: per-console edits, legacy mirror, live-console guard");

   /* 6. Hand-edited and corrupt values: each key migrates independently;
    *    out-of-range values clamp. */
   write_file("scale = 1\nscale_gb = 3\nscale_gbc = 9\nambient_gb = 7\n"
              "ambient_gbc = 2\nfilter_gba = 9\n");
   pcfg_load(path);
   assert(g_pdisp[FE_CONSOLE_GBA].scale == 1);
   assert(g_pdisp[FE_CONSOLE_GB].scale == VID_SCALE_INT2);
   assert(g_pdisp[FE_CONSOLE_GBC].scale == VID_SCALE_1X);
   assert(g_pdisp[FE_CONSOLE_GB].ambient == PCFG_AMBIENT_DEF);
   /* the old "art, else game" (2) is Art (with its game fallback) */
   assert(g_pdisp[FE_CONSOLE_GBC].ambient == PCFG_AMB_ART);
   assert(g_pdisp[FE_CONSOLE_GBA].filter == 1);
   assert(g_pcfg.console == FE_CONSOLE_GBA && g_pcfg.scale == 1);
   puts("PASS partial files and clamping");

   /* 6a. Ambient bars none / art / game: bars_<c> wins over the old key;
    *     the old 1 (art, palette fallback) is Art too. */
   write_file("ambient_gba = 1\nambient_gb = 2\nbars_gb = 2\n"
              "ambient_gbc = 2\nbars_gbc = 0\n");
   pcfg_load(path);
   assert(g_pdisp[FE_CONSOLE_GBA].ambient == PCFG_AMB_ART);
   assert(g_pdisp[FE_CONSOLE_GB].ambient == PCFG_AMB_GAME);
   assert(g_pdisp[FE_CONSOLE_GBC].ambient == PCFG_AMB_OFF);
   assert(strcmp(pcfg_ambient_name(PCFG_AMB_OFF), "none") == 0 &&
          strcmp(pcfg_ambient_name(PCFG_AMB_ART), "art") == 0 &&
          strcmp(pcfg_ambient_name(PCFG_AMB_GAME), "game") == 0);
   puts("PASS ambient bars: none/art/game, old key migrated");

   /* 6b. Sharp bilinear (VID_FILTER_SHARP = 2) is a third filter value: it
    *     loads per console and through the legacy key, any OTHER non-zero
    *     value is still bilinear, and a sharp GBA profile writes 2 to the
    *     legacy key too (an older build reads that as bilinear). */
   write_file("filter = 2\nfilter_gb = 0\nfilter_gbc = -3\n");
   pcfg_load(path);
   assert(g_pdisp[FE_CONSOLE_GBA].filter == VID_FILTER_SHARP);
   assert(g_pdisp[FE_CONSOLE_GB].filter == VID_FILTER_NEAREST);
   assert(g_pdisp[FE_CONSOLE_GBC].filter == VID_FILTER_BILINEAR);
   assert(g_pcfg.filter == VID_FILTER_SHARP);
   pcfg_display_select(FE_CONSOLE_GBA);
   assert(pcfg_display_save() == 0);
   assert(key("filter") == 2 && key("filter_gba") == 2);
   pcfg_display_select(FE_CONSOLE_GB);
   g_pcfg.filter = VID_FILTER_SHARP;
   assert(pcfg_display_save() == 0);
   assert(key("filter_gb") == 2 && key("filter") == 2);
   pcfg_load(path);
   assert(g_pdisp[FE_CONSOLE_GB].filter == VID_FILTER_SHARP);
   puts("PASS sharp bilinear: third filter value, per console, INI-compatible");

   /* 6c. Grid filters (VID_FILTER_LCD/DOT/SCAN = 3..5) load as themselves,
    *     per console; 6 and up is still bilinear (6. above uses 9). */
   write_file("filter_gba = 3\nfilter_gb = 4\nfilter_gbc = 5\n");
   pcfg_load(path);
   assert(g_pdisp[FE_CONSOLE_GBA].filter == VID_FILTER_LCD);
   assert(g_pdisp[FE_CONSOLE_GB].filter == VID_FILTER_DOT);
   assert(g_pdisp[FE_CONSOLE_GBC].filter == VID_FILTER_SCAN);
   write_file("filter_gba = 6\n");
   pcfg_load(path);
   assert(g_pdisp[FE_CONSOLE_GBA].filter == VID_FILTER_BILINEAR);
   puts("PASS grid filters: values 3..5 load per console, 6+ is bilinear");

   /* 6d. FILTERS V2: the three rows.  An old single value 0..5 splits
    *     exactly; the rows are written beside it (filter = their join, so
    *     an older build reading the file keeps the same smoothing or grid);
    *     an older build that CHANGED the filter afterwards wins over the
    *     stale rows; colour is GBA only; GB/GBC-only effects clamp on GBA. */
   {
      static const int sm_of[6] = { 0, 1, 2, 0, 0, 0 };
      static const int fx_of[6] = { 0, 0, 0, VID_FX_LCD, VID_FX_DOT,
                                    VID_FX_SCAN };
      int f, sm;
      for (f = 0; f < 6; f++)
      {
         char t[64];
         snprintf(t, sizeof(t), "filter_gba = %d\nfilter_gb = %d\n", f, f);
         write_file(t);
         pcfg_load(path);
         assert(g_pdisp[FE_CONSOLE_GBA].smooth == sm_of[f]);
         assert(g_pdisp[FE_CONSOLE_GBA].effect == fx_of[f]);
         assert(g_pdisp[FE_CONSOLE_GB].smooth == sm_of[f]);
         assert(g_pdisp[FE_CONSOLE_GB].effect == fx_of[f]);
         assert(g_pdisp[FE_CONSOLE_GBA].filter == f);
         assert(g_pdisp[FE_CONSOLE_GBA].color == 0);
         assert(vid_filter_join(sm_of[f], fx_of[f]) == f);
      }
      /* New combinations round-trip through the new keys. */
      write_file("console = 0\n");
      pcfg_load(path);
      pcfg_display_select(FE_CONSOLE_GBA);
      pcfg_display_set_rows(VID_SMOOTH_SHARP, VID_FX_VINTAGE, 2);
      assert(g_pcfg.smooth == VID_SMOOTH_SHARP &&
             g_pcfg.effect == VID_FX_VINTAGE && g_pcfg.color == 2);
      assert(g_pcfg.filter == VID_FILTER_LCD);       /* the legacy join */
      assert(pcfg_display_save() == 0);
      assert(key("smooth_gba") == VID_SMOOTH_SHARP);
      assert(key("effect_gba") == VID_FX_VINTAGE);
      assert(key("color_gba") == 2);
      assert(key("filter_gba") == VID_FILTER_LCD && key("filter") == 3);
      pcfg_load(path);
      assert(g_pdisp[FE_CONSOLE_GBA].smooth == VID_SMOOTH_SHARP);
      assert(g_pdisp[FE_CONSOLE_GBA].effect == VID_FX_VINTAGE);
      assert(g_pdisp[FE_CONSOLE_GBA].color == 2);
      /* An older build changes the filter to 1 (bilinear) and rewrites only
       * filter_gba: the stale rows no longer join to it, so it wins. */
      fe_ini_set_int(path, "filter_gba", 1);
      pcfg_load(path);
      assert(g_pdisp[FE_CONSOLE_GBA].smooth == VID_SMOOTH_BILINEAR);
      assert(g_pdisp[FE_CONSOLE_GBA].effect == VID_FX_NONE);
      assert(g_pdisp[FE_CONSOLE_GBA].color == 2);     /* untouched key */
      /* The Scale2x family (smooth 3..5) has no legacy number of its own:
       * each saves beside filter = 1 (bilinear), so an older build reads
       * bilinear -- not the LCD grid that legacy 3 means -- and this build
       * keeps the row. */
      for (sm = VID_SMOOTH_SCALE2X_SHARP; sm < VID_SMOOTH_MODES; sm++)
      {
         pcfg_display_select(FE_CONSOLE_GBA);
         pcfg_display_set_rows(sm, VID_FX_NONE, 0);
         assert(g_pcfg.filter == VID_FILTER_BILINEAR);
         assert(pcfg_display_save() == 0);
         assert(key("smooth_gba") == sm && key("filter_gba") == 1);
         pcfg_load(path);
         assert(g_pdisp[FE_CONSOLE_GBA].smooth == sm);
         assert(g_pdisp[FE_CONSOLE_GBA].filter == VID_FILTER_BILINEAR);
         /* An older build shows bilinear and rewrites filter = 1 only: the
          * row still joins to it, so it is kept. */
         fe_ini_set_int(path, "filter_gba", 1);
         pcfg_load(path);
         assert(g_pdisp[FE_CONSOLE_GBA].smooth == sm);
      }
      /* A legacy 3 (the LCD grid, no rows) is still the grid, not scale2x. */
      write_file("filter_gba = 3\n");
      pcfg_load(path);
      assert(g_pdisp[FE_CONSOLE_GBA].smooth == VID_SMOOTH_NEAREST);
      assert(g_pdisp[FE_CONSOLE_GBA].effect == VID_FX_LCD);
      /* RGB stripes are GB/GBC only; colour is GBA only. */
      write_file("smooth_gba = 0\neffect_gba = 5\nfilter_gba = 3\n"
                 "smooth_gb = 0\neffect_gb = 5\nfilter_gb = 3\n"
                 "color_gb = 2\ncolor_gba = 7\n");
      pcfg_load(path);
      assert(g_pdisp[FE_CONSOLE_GBA].effect == VID_FX_NONE);
      assert(g_pdisp[FE_CONSOLE_GB].effect == VID_FX_RGB);
      assert(g_pdisp[FE_CONSOLE_GB].color == 0);
      assert(g_pdisp[FE_CONSOLE_GBA].color == 0);      /* 7 out of range */
      /* A legacy-only write by old code (g_pcfg.filter) still decides. */
      pcfg_display_select(FE_CONSOLE_GB);
      g_pcfg.filter = VID_FILTER_SCAN;
      pcfg_display_commit();
      assert(g_pdisp[FE_CONSOLE_GB].smooth == VID_SMOOTH_NEAREST);
      assert(g_pdisp[FE_CONSOLE_GB].effect == VID_FX_SCAN);
      assert(PCFG_COLOR_MODES == 3);
   }
   puts("PASS filters v2: 0..5 split exactly, rows beside the legacy key, "
        "older-build edits win, per-console clamps");

   /* 7. The battery curve (batt_volt_to_pct), the ten PSP Street points:
    *    every node exactly, interpolation between two of them, the clamps
    *    at both ends, monotonicity over the whole range, the charger's
    *    +80 mV shift and its 99 % ceiling. */
   {
      static const int pt[10][2] = {
         { 3450, 0 }, { 3500, 5 }, { 3600, 15 }, { 3650, 28 }, { 3700, 48 },
         { 3800, 69 }, { 3900, 84 }, { 4000, 92 }, { 4050, 97 },
         { 4100, 100 }
      };
      int i, mv, prev;
      for (i = 0; i < 10; i++)
         assert(batt_volt_to_pct(pt[i][0], 0, 0) == pt[i][1]);
      assert(batt_volt_to_pct(3000, 0, 0) == 0);
      assert(batt_volt_to_pct(3449, 0, 0) == 0);
      assert(batt_volt_to_pct(4101, 0, 0) == 100);
      assert(batt_volt_to_pct(4300, 0, 0) == 100);
      assert(batt_volt_to_pct(0, 0, 0) == 0);
      assert(batt_volt_to_pct(0, 1, 0) == 0);
      assert(batt_volt_to_pct(10000, 1, 1) == 99);
      /* 3750 is halfway through 3700 (48) -> 3800 (69): 48 + 10. */
      assert(batt_volt_to_pct(3750, 0, 0) == 58);
      /* 3550 is halfway through 3500 (5) -> 3600 (15). */
      assert(batt_volt_to_pct(3550, 0, 0) == 10);
      /* Monotonic, discharge and plugged alike, every 10 mV. */
      prev = -1;
      for (mv = 3400; mv <= 4200; mv += 10)
      {
         int p = batt_volt_to_pct(mv, 0, 0);
         assert(p >= prev && p >= 0 && p <= 100);
         prev = p;
      }
      /* The charger shift raises the reading (80 mV at the low end is more
       * than 0 %, and never less than the discharge value). */
      for (mv = 3450; mv <= 4100; mv += 10)
         assert(batt_volt_to_pct(mv, 1, 0) >= batt_volt_to_pct(mv, 0, 0));
      /* While charging, full is held at 99; done (charging == 0) is 100. */
      assert(batt_volt_to_pct(4100, 1, 1) == 99);
      assert(batt_volt_to_pct(4200, 1, 0) == 100);
      assert(batt_volt_to_pct(3370, 1, 1) == 0);   /* 3450 after the shift */
   }
   puts("PASS battery curve: 10 PSP Street points, clamps, monotonic, "
        "charger shift and 99 % ceiling");

   /* 8. Side battery: the mini font's widths, the bar geometry (text and
    *    its margins strictly inside), and the monotonic discharge. */
   {
      static const char *const t[] = { "75%", "100%", "3.90V" };
      static const int bars[] = { 36, 120 };
      int i, j, c;
      assert(batt_mini_w("75%") == 17);
      assert(batt_mini_w("100%") == 23);
      assert(batt_mini_w("3.90V") == 26);
      assert(batt_mini_w("") == 0);
      for (c = 1; c <= 4; c++)
         for (j = 0; j < 2; j++)
            for (i = 0; i < 3; i++)
            {
               int tw = batt_mini_w(t[i]);
               int bh = 7, x = batt_osd_x(bars[j], tw);
               int y = batt_osd_y(272, bh, c);
               assert(x >= 4 && x + tw <= bars[j] - 4);
               assert(y >= 6 && y + bh <= 272 - 6);
            }
      assert(batt_osd_x(20, 17) == 0);       /* no room: not drawn */
      /* The compact FPS line, and that it fits the 36 px Fit bar. */
      {
         char fb[12];
         assert(batt_fps_compact("60(60) fps", fb, sizeof(fb)) == 2 &&
                !strcmp(fb, "60"));
         assert(batt_fps_compact("59 fps", fb, sizeof(fb)) == 2 &&
                !strcmp(fb, "59"));
         assert(batt_fps_compact("44(21) fps", fb, sizeof(fb)) == 5 &&
                !strcmp(fb, "44/21"));
         assert(batt_fps_compact("59.7", fb, sizeof(fb)) == 2 &&
                !strcmp(fb, "60"));
         assert(batt_fps_compact("59.7 (29.9)", fb, sizeof(fb)) == 5 &&
                !strcmp(fb, "60/30"));
         assert(batt_fps_compact("fps", fb, sizeof(fb)) == 0);
         assert(batt_mini_w("60") == 11);
         assert(batt_mini_w("44/21") == 28);
         assert(batt_osd_x(36, batt_mini_w("44/21")) >= 4);
         assert(batt_osd_x(36, batt_mini_w("44/21")) +
                batt_mini_w("44/21") <= 36 - 4);
      }
      assert(batt_osd_y(272, 16, 1) == 8);
      assert(batt_osd_y(272, 16, 4) == 272 - 8 - 16);
      /* Discharge may only fall; the charger lifts the ceiling. */
      assert(batt_mono_pct(40, 50, 1, 0) == 40);
      assert(batt_mono_pct(60, 50, 1, 0) == 50);
      assert(batt_mono_pct(60, 50, 1, 1) == 60);
      assert(batt_mono_pct(60, 50, 0, 0) == 60);
      /* The x8 EMA has no dead zone: a -1 mV raw step shows within five
       * samples and then settles exactly. */
      {
         int fp = 0, shown = batt_ema_step(&fp, 0, 3900), prev = shown;
         int k, moved = 0;
         assert(shown == 3900);
         for (k = 0; k < 5; k++)
         {
            shown = batt_ema_step(&fp, 1, 3899);
            assert(shown <= prev);
            prev = shown;
            if (shown < 3900)
               moved = 1;
         }
         assert(moved && shown == 3899);
         for (k = 0; k < 200; k++)
            shown = batt_ema_step(&fp, 1, 3899);
         assert(shown == 3899);
      }
   }
   puts("PASS side battery: 5x7 widths, in-bar geometry, monotonic "
        "discharge, no EMA dead zone");

   /* 9. The backlight scale: 21 values (System, 5..100), wrapping both
    *    ways, and the two layers each value maps to. */
   {
      int v = 0, n = 0, b;
      do
      {
         v = pcfg_bright_step(v, 1);
         n++;
      } while (v != 0 && n < 100);
      assert(n == 21);
      assert(pcfg_bright_step(0, -1) == 100);
      assert(pcfg_bright_step(100, 1) == 0);
      /* Old values snap to the nearest step. */
      assert(pcfg_bright_snap(1) == 0 && pcfg_bright_snap(2) == 0);
      assert(pcfg_bright_snap(3) == 5 && pcfg_bright_snap(7) == 5);
      assert(pcfg_bright_snap(8) == 10 && pcfg_bright_snap(99) == 100);
      for (b = 0; b <= 100; b += 5)
      {
         int pwm, dim;
         pcfg_bright_layers(b, &pwm, &dim);
         assert(pwm >= 0 && pwm <= 100 && dim >= 52 && dim <= 255);
         if (b == 0)
            assert(pwm == 0 && dim == 255);
         else if (b >= 30)
         {
            assert(dim == 255);
            assert(pwm == 30 + ((b - 30) * 58 + 35) / 70);
            assert(pwm >= 30 && pwm <= 88);
         }
         else
         {
            assert(pwm == 30);
            assert(dim == 52 + (b - 5) * 8);
         }
      }
      {
         int pwm, dim;
         pcfg_bright_layers(30, &pwm, &dim);
         assert(pwm == 30 && dim == 255);
         pcfg_bright_layers(100, &pwm, &dim);
         assert(pwm == 88 && dim == 255);
         pcfg_bright_layers(5, &pwm, &dim);
         assert(pwm == 30 && dim == 52);
         pcfg_bright_layers(25, &pwm, &dim);
         assert(pwm == 30 && dim == 212);
      }
   }
   puts("PASS brightness scale: 21 steps, 30..88 PWM, dimmer below 30");

   /* 9b. Night filter names: Off, 1..10, clamped. */
   assert(!strcmp(pcfg_night_name(0), "Off"));
   assert(!strcmp(pcfg_night_name(-1), "Off"));
   assert(!strcmp(pcfg_night_name(5), "5"));
   assert(!strcmp(pcfg_night_name(10), "10"));
   assert(!strcmp(pcfg_night_name(11), "10"));
   puts("PASS night filter names: Off, 1..10");

   /* 10. No config path: nothing persists, nothing crashes. */
   pcfg_load("");
   assert(pcfg_display_save() == -1);

   remove(path);
   return 0;
}
