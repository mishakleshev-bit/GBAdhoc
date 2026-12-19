/* batt_osd.h -- the in-game side battery: a 5x7 mini font and the geometry
 * that keeps it inside a side bar (osd_psp.c draws it, tools/tests cover it).
 *
 * Pure C, no PSP headers: the host test includes it as it is.
 *
 * The font has only what the side plate needs -- 0-9, '.', '%', 'V', 'F',
 * '/', 'C', 'M', 'G' -- because the UI face (8x16) is wider than a Fit bar:
 * "3.90V" is 40 px there against the bar's 36.  A glyph is 5 px wide
 * ('.' 2, '/' 4) plus a 1 px gap. */
#ifndef BATT_OSD_H
#define BATT_OSD_H

#include <stddef.h>
#include <stdio.h>

#define BATT_MINI_H 7

/* Rows of glyph `c`, top to bottom, bit 4 = leftmost pixel; NULL for a
 * character the font does not have.  Width in *w when given (5, or 2 for
 * '.'). */
static inline const unsigned char *batt_mini_rows(char c, int *w)
{
   static const unsigned char t[15][BATT_MINI_H] = {
      { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E },  /* 0 */
      { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },  /* 1 */
      { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F },  /* 2 */
      { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E },  /* 3 */
      { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 },  /* 4 */
      { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E },  /* 5 */
      { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E },  /* 6 */
      { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },  /* 7 */
      { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E },  /* 8 */
      { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C },  /* 9 */
      { 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18 },  /* . */
      { 0x19, 0x1A, 0x02, 0x04, 0x08, 0x0B, 0x13 },  /* % */
      { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 },  /* V */
      { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 },  /* F */
      { 0x02, 0x04, 0x04, 0x08, 0x08, 0x10, 0x10 },  /* / */
   };
   static const char idx[15] = { '0', '1', '2', '3', '4', '5', '6', '7',
                                 '8', '9', '.', '%', 'V', 'F', '/' };
   /* The telemetry tags live in the text segment: adding them to the table
    * above would move .rodata's pinned anchor by a 64 B step. */
   static const unsigned char tag_t[3][BATT_MINI_H]
      __attribute__((section(".text.fe_cold_ro"))) = {
      { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E },  /* C */
      { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 },  /* M */
      { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F },  /* G */
   };
   static const char tag_idx[3]
      __attribute__((section(".text.fe_cold_ro"))) = { 'C', 'M', 'G' };
   int i;
   for (i = 0; i < 15; i++)
      if (idx[i] == c)
      {
         if (w)
            *w = c == '.' ? 2 : c == '/' ? 4 : 5;
         return t[i];
      }
   for (i = 0; i < 3; i++)
      if (tag_idx[i] == c)
      {
         if (w)
            *w = 5;
         return tag_t[i];
      }
   if (w)
      *w = 0;
   return NULL;
}

/* Width of `s` in the mini font: each glyph plus its 1 px gap, no gap after
 * the last ("75%" = 17, "100%" = 23, "3.90V" = 26). */
static inline int batt_mini_w(const char *s)
{
   int w = 0, gw;
   if (!s || !*s)
      return 0;
   for (; *s; s++)
      if (batt_mini_rows(*s, &gw))
         w += gw + 1;
   return w > 0 ? w - 1 : 0;
}

/* The FPS chip's text compressed for the side plate: the first integer, then
 * either "F" or, when a "(drawn)" follows, "/drawn".  "60(60) fps" -> "60F",
 * "59 fps" -> "59F", "44(21) fps" -> "44/21".  Returns the length written
 * (0 when there is no leading number). */
static inline int batt_fps_compact(const char *s, char *out, size_t n)
{
   int a = 0, b = -1, k, slash;
   size_t o = 0;
   char tmp[8];

   if (!s || !out || !n)
      return 0;
   while (*s == ' ')
      s++;
   if (*s < '0' || *s > '9')
      return 0;
   while (*s >= '0' && *s <= '9')
      a = a * 10 + (*s++ - '0');
   while (*s == ' ')
      s++;
   if (*s == '(' && s[1] >= '0' && s[1] <= '9')
   {
      b = 0;
      for (s++; *s >= '0' && *s <= '9'; s++)
         b = b * 10 + (*s - '0');
   }
   slash = b >= 0 && b != a;   /* decided before a is consumed below */
   k = 0;
   do
   {
      tmp[k++] = (char)('0' + a % 10);
      a /= 10;
   } while (a);
   while (k > 0 && o + 1 < n)
      out[o++] = tmp[--k];
   if (slash)
   {
      if (o + 1 < n)
         out[o++] = '/';
      k = 0;
      do
      {
         tmp[k++] = (char)('0' + b % 10);
         b /= 10;
      } while (b);
      while (k > 0 && o + 1 < n)
         out[o++] = tmp[--k];
   }
   else if (o + 1 < n)
      out[o++] = 'F';
   out[o] = '\0';
   return (int)o;
}

#define BATT_PERF_LINES 5
#define BATT_PERF_LEN   8

static inline void batt_pct_line(char *o, char tag, unsigned v)
{
   if (v > 100u)
      v = 100u;
   if (v == 100u)
      snprintf(o, BATT_PERF_LEN, "%c100", tag);
   else
      snprintf(o, BATT_PERF_LEN, "%c%u%%", tag, v);
}

/* The 2 Hz telemetry chip, split into the side plate's five lines:
 *   "59.7 (59.7) 266MHz C61% M74% G12%"
 *     -> "60F", "266M", "C61%", "M74%", "G12%"
 * (drawn differs -> "60/30"; 100% -> "C100" to stay 23 px wide).
 * Returns BATT_PERF_LINES on success, 0 when the text is not this format
 * (the plain "60(60) fps" chip keeps using batt_fps_compact). */
static inline int batt_perf_lines(const char *s,
                                  char out[BATT_PERF_LINES][BATT_PERF_LEN])
{
   unsigned ew, ef, dw, df, mhz, cpu, me, ge, emu, drw;
   int i;

   if (!s || !out)
      return 0;
   if (sscanf(s, "%u.%u (%u.%u) %uMHz C%u%% M%u%% G%u%%",
              &ew, &ef, &dw, &df, &mhz, &cpu, &me, &ge) != 8)
      return 0;
   emu = (ew * 10u + ef + 5u) / 10u;
   drw = (dw * 10u + df + 5u) / 10u;
   /* Bounded so the lines are provably shorter than BATT_PERF_LEN. */
   emu = emu > 999u ? 999u : emu;
   drw = drw > 999u ? 999u : drw;
   mhz = mhz > 999u ? 999u : mhz;
   if (drw != emu)
      snprintf(out[0], BATT_PERF_LEN, "%u/%u", emu, drw);
   else
      snprintf(out[0], BATT_PERF_LEN, "%uF", emu);
   snprintf(out[1], BATT_PERF_LEN, "%uM", mhz);
   batt_pct_line(out[2], 'C', cpu);
   batt_pct_line(out[3], 'M', me);
   batt_pct_line(out[4], 'G', ge);
   for (i = 0; i < BATT_PERF_LINES; i++)
      if (batt_mini_w(out[i]) > 28)
         return 0;
   return BATT_PERF_LINES;
}

/* Text x inside a bar `bar_w` wide: centred, but never closer than 4 px to
 * either edge of the bar.  0 when the text cannot fit at all. */
static inline int batt_osd_x(int bar_w, int text_w)
{
   int x = (bar_w - text_w) / 2;
   if (bar_w < text_w + 8)
      return 0;
   if (x < 4)
      x = 4;
   if (x + text_w > bar_w - 4)
      x = bar_w - 4 - text_w;
   return x;
}

/* Text y for a block `block_h` tall on a screen `scr_h` tall: 8 px from the
 * top in a top corner (1, 2), 8 px from the bottom in a bottom one (3, 4). */
static inline int batt_osd_y(int scr_h, int block_h, int corner)
{
   return corner >= 3 ? scr_h - 8 - block_h : 8;
}

/* The percentage a discharge may show: once a reading exists while the
 * charger is out, it can only fall -- a pause drops the load and the pack's
 * voltage bounces up, which must not read as charge gained.  Plugged in,
 * there is no limit (the pack really is going up). */
static inline int batt_mono_pct(int pct, int prev, int have_prev, int plugged)
{
   if (!plugged && have_prev && pct > prev)
      return prev;
   return pct;
}

/* The voltage EMA in eighths of a millivolt.  Rounding a plain integer EMA
 * leaves a 1-4 mV dead zone (a raw reading that never moves the displayed
 * value); keeping the fraction in *mv_fp removes it.  The error is taken
 * against the ROUNDED current value, not its floor: with the floor the
 * accumulator can park on a fraction where fp>>3 already equals the raw
 * value and never move again -- the same dead zone one level down.  Each
 * sample then moves the accumulator by the whole remaining error, and the
 * display follows within five samples of a 1 mV step.  Returns the
 * displayed millivolts. */
static inline int batt_ema_step(int *mv_fp, int have, int raw)
{
   if (!have)
      *mv_fp = raw * 8;
   else
      *mv_fp += raw - ((*mv_fp + 4) >> 3);
   return (*mv_fp + 4) >> 3;
}

#endif /* BATT_OSD_H */
