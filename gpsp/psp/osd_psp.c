/* osd_psp.c — toast queue + status chips (see osd_psp.h). */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "osd_psp.h"
#include "video_psp.h"
#include "config_psp.h"
#include "ui_psp.h"       /* ui_batt_read: the battery the header shows */
#include "batt_osd.h"     /* the 5x7 mini font and the side-bar geometry */
#include "font_8x16.h"
#include "ui_pak.h"

#define TOAST_MAX     4
#define TOAST_FRAMES  150   /* ~2.5 s per toast */
#define TOAST_LEN     72   /* "Hosting Room 7 by Link Cable. Waiting for the other PSP." */

#define COL_TEXT   0xFFFF   /* white          */
#define COL_PANEL  0x0000   /* black          */
#define COL_FF     0xFEA0   /* warm yellow    */
/* The paper slip (the design's chip and toast, night palette in play and in
 * menus alike): round3 in panel at 240, its round3-line hairline in line2,
 * ink text; the chip's 7 px status dot after a 7 px pad, 5 px before the
 * words; 20 px tall.  Top right for the chip, top centre for a toast. */
#define SLIP_PANEL 0x10A3   /* #16161d        */
#define SLIP_LINE  0x39E9   /* #3d3c4c        */
#define SLIP_INK   0xEF5C   /* #ecebe4        */
#define SLIP_OK    0x9DE1   /* #9bbc0f        */
#define SLIP_BAD   0xEAE8   /* #ea5c44        */
#define SLIP_WAIT  0xE5AB   /* #e3b55a        */
#define SLIP_H     20

static char     toast_q[TOAST_MAX][TOAST_LEN];
static unsigned toast_head, toast_count;
static int      toast_timer;

static char chip_session_txt[32];
static char chip_ff_txt[24];   /* "<ff> Unlimited Smooth" + NUL */
/* Wide enough for the full diagnostic line, e.g.
 * "24.0 fps (24)  s1700 f1% x48000 r0" (34 chars).  This was 24 and silently
 * truncated the profiler fields mid-string — the chip looked like it simply
 * had no x/r counters.  480px / 8px per glyph = 60 chars fit on screen. */
static char chip_fps_txt[64];
static const char *chip_wait_txt;   /* a constant, never copied */

void osd_toast(const char *fmt, ...)
{
   va_list ap;
   unsigned slot;

   if (toast_count == TOAST_MAX)   /* full: drop the oldest */
   {
      toast_head = (toast_head + 1) % TOAST_MAX;
      toast_count--;
      toast_timer = TOAST_FRAMES;
   }
   slot = (toast_head + toast_count) % TOAST_MAX;
   va_start(ap, fmt);
   vsnprintf(toast_q[slot], TOAST_LEN, fmt, ap);
   va_end(ap);
   if (toast_count == 0)
      toast_timer = TOAST_FRAMES;
   toast_count++;
}

void osd_reset(void)
{
   toast_head = toast_count = 0;
   toast_timer = 0;
   chip_session_txt[0] = '\0';
   chip_ff_txt[0] = '\0';
   chip_fps_txt[0] = '\0';
   chip_wait_txt = NULL;
}

void osd_chip_session(const char *text)
{
   if (text && text[0])
      snprintf(chip_session_txt, sizeof(chip_session_txt), "%s", text);
   else
      chip_session_txt[0] = '\0';
}

void osd_chip_ff(const char *text)
{
   if (text && text[0])
      snprintf(chip_ff_txt, sizeof(chip_ff_txt), "%s", text);
   else
      chip_ff_txt[0] = '\0';
}

void osd_chip_fps(const char *text)
{
   if (text && text[0])
      snprintf(chip_fps_txt, sizeof(chip_fps_txt), "%s", text);
   else
      chip_fps_txt[0] = '\0';
}

void osd_chip_wait(const char *text)
{
   chip_wait_txt = text && text[0] ? text : NULL;
}

/* A slip w wide at x, y; with a dot of `dot` colour when dot != 0.
 * Returns the text's x. */
static int osd_slip(int x, int y, int w, uint16_t dot)
{
   ui_box(UIP_ROUND3, x, y, w, SLIP_H, SLIP_PANEL, 240);
   ui_box(UIP_ROUND3_LINE, x, y, w, SLIP_H, SLIP_LINE, 255);
   if (!dot)
      return x + 8;
   ui_piece(UIP_DOT7, x + 7, y + (SLIP_H - 7) / 2, dot, 255);
   return x + 7 + 7 + 5;
}

/* The drawing, out of the hot order: it runs only while something is shown. */
/* Cut `s` in place to `max` px (the slip's own width rule): toasts 320
 * (Open rooms' "Next: go upstairs in any Pokemon Center" is 290 px of text),
 * the chip 300 (as toasts; the owner, 2026-12-06), padding included. */
__attribute__((section(".text.fe_cold"), noinline))
static int osd_fit(char *s, int max)
{
   size_t n = strlen(s), cut = 0;
   while (n > 1 && vid_text_w(s) > max)
      s[--n] = '\0', cut = 1;
   while (cut && n > 1 && s[n - 1] != ' ')   /* a whole word, not half */
      s[--n] = '\0';
   while (n > 1 && s[n - 1] == ' ')
      s[--n] = '\0';
   return vid_text_w(s);
}

__attribute__((section(".text.fe_cold"), noinline))
int osd_toast_up(void)
{
   return toast_count != 0;
}

/* Every toast queued goes (Open rooms' card over the game says it all:
 * online_link.h online_ui2.toast_drop). */
__attribute__((section(".text.fe_cold2"), noinline))
void osd_toast_drop(void)
{
   toast_count = 0;
   toast_timer = TOAST_FRAMES;
}

/* ---- the side battery --------------------------------------------------
 *
 * In the black side bars of Fit (36 px) and 1x (120 px): the 8x16 UI face is
 * wider than a Fit bar, so a 5x7 mini font (batt_osd.h) carries the text.
 * Never over the game picture: the geometry comes from video_psp.c, and
 * nothing is drawn when the bar is under 32 px (Stretch, 2x). */
#define BATT_OSD_GRAY  0xB5B6   /* RGB565(180,180,180) */
#define BATT_OSD_GREEN 0x7EB1   /* soft green, charging  */
#define BATT_OSD_RED   0xEAE8   /* the OSD's warning red */
#define BATT_OSD_LOW   15      /* the percentage the header warns at */

static void batt_mini_draw(int x, int y, const char *s, uint16_t col)
{
   int row, w;
   for (; *s; s++)
   {
      const unsigned char *r = batt_mini_rows(*s, &w);
      if (!r)                              /* not in the font: a gap */
      {
         x += 6;
         continue;
      }
      for (row = 0; row < BATT_MINI_H; row++)
      {
         unsigned bits = r[row];
         int c = 0;
         while (c < w)
         {
            int run = 0;
            while (c + run < w && (bits & (1u << (4 - (c + run)))))
               run++;
            if (run)
            {
               vid_rect(x + c, y + row, run, 1, col, 255);
               c += run;
            }
            else
               c++;
         }
      }
      x += w + 1;
   }
}

static void batt_mini_center(int x, int y, int w, const char *s, uint16_t col)
{
   batt_mini_draw(x + (w - batt_mini_w(s)) / 2, y, s, col);
}

/* The side plate: battery, and the FPS / telemetry chip stacked vertically
 * when it parses.  Returns 1 when the FPS went into the plate (so the big
 * top-left chip must not be drawn over the game), 0 otherwise. */
/* Cold: drawn only while the OSD is up.  .text.unlikely fills the gap before
 * the frame_loop pin, so growing the side plate moves no pin. */
__attribute__((section(".text.unlikely.osdbatt"), noinline))
static int osd_side_batt(void)
{
   char l1[20], l2[20], fps[12];
   char perf[BATT_PERF_LINES][BATT_PERF_LEN];
   const char *ln[8];
   uint16_t lc[8];
   const char *b = NULL;
   int pct, mv, plugged, w, h, bar, x, y, col, i, n = 0;
   int fps_on = 0, perf_n = 0, plate_w, plate_h, yy;
   int corner = g_pcfg.batt_osd;

   if (!corner)
      return 0;
   /* Strictly the game: the menu, pause screen and any overlay own the
    * frame while they are up. */
   if (ui_active())
      return 0;
   if (!ui_batt_read(&pct, &mv, &plugged))
      return 0;
   if (g_pcfg.console == FE_CONSOLE_GBA)
   {
      w = 240; h = 160;
   }
   else
   {
      w = 160; h = 144;
   }
   bar = vid_side_bar_px((unsigned)w, (unsigned)h);
   if (bar < 32)
      return 0;
   if (g_pcfg.batt_disp == 1 && mv > 0)
      snprintf(l1, sizeof(l1), "%d.%02dV", mv / 1000, (mv % 1000) / 10);
   else if (g_pcfg.batt_disp == 2 && mv > 0)
   {
      snprintf(l1, sizeof(l1), "%d%%", pct);
      snprintf(l2, sizeof(l2), "%d.%02dV", mv / 1000, (mv % 1000) / 10);
      b = l2;
   }
   else
      snprintf(l1, sizeof(l1), "%d%%", pct);
   col = !plugged && pct <= BATT_OSD_LOW ? BATT_OSD_RED
       : plugged ? BATT_OSD_GREEN : BATT_OSD_GRAY;

   /* The full telemetry (FPS, MHz, C/M/G) takes the plate when it parses;
    * the bench suffixes are not this format.  Otherwise the plain FPS chip
    * keeps its old compact line, and never swallows a diagnostic overlay
    * that includes MHz. */
   if (chip_fps_txt[0] && !g_pcfg.bench_mode)
      perf_n = batt_perf_lines(chip_fps_txt, perf);
   if (!perf_n && chip_fps_txt[0] &&
       !strstr(chip_fps_txt, "MHz") &&
       batt_fps_compact(chip_fps_txt, fps, sizeof(fps)) > 0)
   {
      if (batt_osd_x(bar, batt_mini_w(fps)))
         fps_on = 1;
   }

   if (corner <= 2)
   {
      /* Top corners: battery on top, then FPS, MHz, C, M, G underneath. */
      ln[n] = l1; lc[n++] = (uint16_t)col;
      if (b) { ln[n] = b; lc[n++] = (uint16_t)col; }
      if (perf_n)
         for (i = 0; i < perf_n; i++) { ln[n] = perf[i]; lc[n++] = BATT_OSD_GRAY; }
      else if (fps_on)
      { ln[n] = fps; lc[n++] = BATT_OSD_GRAY; }
   }
   else
   {
      /* Bottom corners: telemetry on top, battery hugging the bottom edge. */
      if (perf_n)
         for (i = 0; i < perf_n; i++) { ln[n] = perf[i]; lc[n++] = BATT_OSD_GRAY; }
      else if (fps_on)
      { ln[n] = fps; lc[n++] = BATT_OSD_GRAY; }
      ln[n] = l1; lc[n++] = (uint16_t)col;
      if (b) { ln[n] = b; lc[n++] = (uint16_t)col; }
   }

   plate_w = 0;
   for (i = 0; i < n; i++)
   {
      int tw = batt_mini_w(ln[i]);
      if (tw > plate_w)
         plate_w = tw;
   }
   x = batt_osd_x(bar, plate_w);
   if (!x)                                  /* cannot fit with its margins */
      return 0;
   plate_h = n * BATT_MINI_H + (n - 1) * 3;
   y = batt_osd_y(VID_SCR_H, plate_h, corner);
   if (corner == 2 || corner == 4)           /* right-hand bar */
      x += VID_SCR_W - bar;
   vid_rect(x - 2, y - 2, plate_w + 4, plate_h + 4, 0x0000, 130);
   yy = y;
   for (i = 0; i < n; i++)
   {
      batt_mini_center(x, yy, plate_w, ln[i], lc[i]);
      yy += BATT_MINI_H + 3;
   }
   return perf_n ? 1 : fps_on;
}

__attribute__((section(".text.fe_cold"), noinline))
static void osd_draw_body(int list)
{
   int took_fps = 0;
   vid_overlay_begin(0);
   /* The side plate first: it may take the FPS into itself. */
   if (!list)
      took_fps = osd_side_batt();

   if (toast_count)
   {
      char *msg = toast_q[toast_head];
      int tw = osd_fit(msg, 320 - 16);
      int y = list ? 12 : chip_session_txt[0] ? 32 : 8;
      vid_text(osd_slip(list ? 146 : (VID_SCR_W - tw - 16) / 2, y, tw + 16, 0),
               vid_text_y_in(y, SLIP_H), msg, SLIP_INK);

      if (--toast_timer <= 0)
      {
         toast_head = (toast_head + 1) % TOAST_MAX;
         toast_count--;
         toast_timer = TOAST_FRAMES;
      }
   }

   if (chip_fps_txt[0] && !took_fps)
   {
      /* Top-left, mirroring the FF chip's top-right — the two are designed
       * to be on screen together (FPS is most interesting DURING FF). */
      int tw = vid_text_w(chip_fps_txt);
      vid_rect(10, 6, tw + 12, FE_FONT_H + 4, COL_PANEL, 180);
      vid_text(16, 8, chip_fps_txt, COL_TEXT);
   }

   if (chip_ff_txt[0])
   {
      int tw = vid_text_w(chip_ff_txt);
      int px = VID_SCR_W - tw - 14, py = chip_session_txt[0] ? 32 : 6;
      if (!chip_session_txt[0] && chip_fps_txt[0] && !took_fps &&
          10 + vid_text_w(chip_fps_txt) + 12 + 4 > px - 4)
         py = 6 + FE_FONT_H + 6;
      vid_rect(px - 4, py, tw + 12, FE_FONT_H + 4, COL_PANEL, 180);
      vid_text(px + 2, py + 2, chip_ff_txt, COL_FF);
   }

   if (chip_session_txt[0])
   {
      int w = 7 + 7 + 5 + osd_fit(chip_session_txt, 300 - 20) + 8;
      /* the dot: red for the radio off, green once linked (or a room
       * joined, an adapter session), amber while it waits or joins */
      const char *t = chip_session_txt;
      vid_text(osd_slip(470 - w, 8, w,
                        strstr(t, "OFF") ? SLIP_BAD :
                        (t[0] == 'L' || (t[0] == 'W' && t[1] == 'i') ||
                         (t[0] == 'J' && t[4] == 'e')) ? SLIP_OK : SLIP_WAIT),
               vid_text_y_in(8, SLIP_H), chip_session_txt, SLIP_INK);
   }

   if (chip_wait_txt)
   {
      /* Bottom-left, mirroring the session chip: the same panel, white
       * text -- it is news, the session chip is a label. */
      int tw = vid_text_w(chip_wait_txt);
      int py = VID_SCR_H - FE_FONT_H - 8;
      vid_rect(10, py - 2, tw + 12, FE_FONT_H + 4, COL_PANEL, 180);
      vid_text(16, py, chip_wait_txt, COL_TEXT);
   }

   vid_overlay_end();
}

/* PER FRAME (psp/layout/hot.ord): every presented frame calls this, so it
 * keeps its place and its size in the hot order -- the early-out, then the
 * drawing, which is cold (osd_draw_body), then OSD_PAD_WORDS words that are
 * branched over, so the functions after it stay on their I-cache sets.  The
 * pad is never executed: nothing shown costs what it always did. */
#define OSD_PAD_WORDS 157
void osd_draw(void)
{
   int any = toast_count || chip_session_txt[0] || chip_ff_txt[0] ||
             chip_fps_txt[0] || chip_wait_txt || g_pcfg.batt_osd;
   if (!any)
      return;
   osd_draw_body(0);
   __asm__ __volatile__(".set push\n.set noreorder\nb 1f\nnop\n"
                        ".rept %0\nnop\n.endr\n1:\n.set pop"
                        : : "i"(OSD_PAD_WORDS));
}

__attribute__((section(".text.fe_cold"), noinline))
void osd_draw_list(void)
{
   if (toast_count)
      osd_draw_body(1);
}
