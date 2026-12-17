/* batt_osd.h -- the in-game side battery: a 5x7 mini font and the geometry
 * that keeps it inside a side bar (osd_psp.c draws it, tools/tests cover it).
 *
 * Pure C, no PSP headers: the host test includes it as it is.
 *
 * The font has only what the battery text needs -- 0-9, '.', '%', 'V' --
 * because the UI face (8x16) is wider than a Fit bar: "3.90V" is 40 px there
 * against the bar's 36.  A glyph is 5 px wide ('.' 2) plus a 1 px gap. */
#ifndef BATT_OSD_H
#define BATT_OSD_H

#define BATT_MINI_H 7

/* Rows of glyph `c`, top to bottom, bit 4 = leftmost pixel; NULL for a
 * character the font does not have.  Width in *w when given (5, or 2 for
 * '.'). */
static inline const unsigned char *batt_mini_rows(char c, int *w)
{
   static const unsigned char t[13][BATT_MINI_H] = {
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
   };
   static const char idx[13] = { '0', '1', '2', '3', '4', '5', '6', '7',
                                 '8', '9', '.', '%', 'V' };
   int i;
   for (i = 0; i < 13; i++)
      if (idx[i] == c)
      {
         if (w)
            *w = c == '.' ? 2 : 5;
         return t[i];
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
