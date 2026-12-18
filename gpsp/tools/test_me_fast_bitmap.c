/* test_me_fast_bitmap.c -- the Media Engine's static-bitmap fast path
 * (psp/me/me_fast_bitmap.h) against a plain model of what video.cc draws
 * for the same capture: modes 3/4/5, both bitmap pages, the backdrop fill,
 * the presentation colour, and every refusal condition.
 *
 * The model is written from video.cc's own reading of the constrained frame
 * (render_scanline_bitmap's BLIT arm over fill_line_background), pixel by
 * pixel; the fast path is the word-wide version of it.  The colour model is
 * video_color.h's, the one video.cc uses. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
#include "../psp/me/me_fast_bitmap.h"

static u16 ioregs[MFB_LINES][MFB_IOREGS];
static s32 affine_line[MFB_LINES][4];
static s32 affine_seed[4];
static u8  vram[1024 * 96] __attribute__((aligned(64)));
static u16 pal[512];
static u16 lut[32768];
static u16 out[MFB_PITCH * (MFB_LINES + 1)] __attribute__((aligned(64)));
static u16 ref[MFB_PITCH * MFB_LINES];

static int fails;

#define CHECK(c, msg) \
   do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); } } while (0)

/* An eligible frame: one plain BG2 bitmap, identity affine, no effects. */
static void setup(unsigned mode, unsigned page)
{
   int y, k;

   memset(ioregs, 0, sizeof(ioregs));
   for (y = 0; y < MFB_LINES; y++)
   {
      ioregs[y][MFB_DISPCNT] = (u16)(0x0400u | mode | (page ? 0x10u : 0u));
      ioregs[y][MFB_BG2PA] = 0x0100;
      ioregs[y][MFB_BG2PD] = 0x0100;
      affine_line[y][0] = 0;
      affine_line[y][2] = y << 8;
   }
   for (k = 0; k < 4; k++)
      affine_seed[k] = 0;
}

/* Deterministic content: both VRAM pages, the palette and the colour LUT
 * all differ from each other, so a wrong page or a wrong lookup shows. */
static void fill_inputs(unsigned seed)
{
   unsigned i, s = seed;

   for (i = 0; i < sizeof(vram); i++)
   {
      s = s * 1664525u + 1013904223u;
      vram[i] = (u8)(s >> 24);
   }
   for (i = 0; i < 512; i++)
   {
      s = s * 1664525u + 1013904223u;
      pal[i] = (u16)(s >> 16);
   }
   for (i = 0; i < 32768; i++)
   {
      s = s * 1664525u + 1013904223u;
      lut[i] = (u16)(s >> 16);
   }
}

/* video.cc for the same frame: backdrop on every line, then the bitmap. */
static void reference(unsigned mode, unsigned color_mode, const u16 *clut)
{
   unsigned page = (mode != 3u && (ioregs[0][MFB_DISPCNT] & 0x10u)) ? 0xA000u : 0u;
   const u8 *src = vram + page;
   int y, x;

   for (y = 0; y < MFB_LINES; y++)
   {
      u16 *r = ref + y * MFB_PITCH;
      for (x = 0; x < MFB_PITCH; x++)
         r[x] = pal[0];
      if (mode == 4u)
      {
         /* nonzero indices take the converted palette, 0 keeps the backdrop */
         for (x = 0; x < MFB_PITCH; x++)
            if (src[y * MFB_PITCH + x])
               r[x] = pal[src[y * MFB_PITCH + x]];
      }
      else if (mode == 3u || y < 128)
      {
         unsigned w = mode == 3u ? MFB_PITCH : 160;
         const u16 *s = (const u16 *)src + (unsigned)y * w;
         for (x = 0; x < (int)w; x++)
            r[x] = vcol_raw(s[x], color_mode, clut);
      }
   }
}

static void run_one(unsigned mode, unsigned page, unsigned color_mode)
{
   const u16 *clut = color_mode == VIDEO_COLOR_GBA ? lut : NULL;
   unsigned i;
   uint32_t why = ~0u;
   int rc;

   setup(mode, page);
   reference(mode, color_mode, clut);
   for (i = 0; i < sizeof(out) / sizeof(out[0]); i++)
      out[i] = 0xDEAD;
   rc = mfb_draw(ioregs, affine_seed, affine_line, 0, 0, out, vram, pal,
                 color_mode, clut, &why);
   CHECK(rc == 1, "fast path refused an eligible frame");
   CHECK(why == 0, "an eligible frame reports a reason");
   CHECK(memcmp(out, ref, sizeof(ref)) == 0, "picture differs from the model");
   for (i = MFB_PITCH * MFB_LINES; i < sizeof(out) / sizeof(out[0]); i++)
      CHECK(out[i] == 0xDEAD, "row 160 was written");
}

/* One mutation of an eligible frame: the path must refuse, write nothing,
 * and report exactly `expect` in mfb_why. */
static void refusal(void (*mutate)(void), const char *what, uint32_t expect)
{
   unsigned i;
   uint32_t why = 0;
   int rc;

   setup(4, 0);
   mutate();
   for (i = 0; i < sizeof(out) / sizeof(out[0]); i++)
      out[i] = 0xDEAD;
   rc = mfb_draw(ioregs, affine_seed, affine_line, 0, 0, out, vram, pal,
                 VIDEO_COLOR_NATIVE, NULL, &why);
   CHECK(rc == 0, what);
   CHECK(why == expect, what);
   for (i = 0; i < sizeof(out) / sizeof(out[0]); i++)
      if (out[i] != 0xDEAD)
      {
         CHECK(0, what);
         break;
      }
}

static void m_obj(void)      { ioregs[50][MFB_DISPCNT] |= 0x1000; }
static void m_win0(void)     { ioregs[50][MFB_DISPCNT] |= 0x2000; }
static void m_win1(void)     { ioregs[50][MFB_DISPCNT] |= 0x4000; }
static void m_winobj(void)   { ioregs[50][MFB_DISPCNT] |= 0x8000; }
static void m_blank(void)    { ioregs[50][MFB_DISPCNT] |= 0x0080; }
static void m_bg2off(void)   { ioregs[50][MFB_DISPCNT] &= (u16)~0x0400; }
static void m_mode0(void)    { ioregs[50][MFB_DISPCNT] &= (u16)~7u; }
static void m_mode2(void)    { ioregs[50][MFB_DISPCNT] =
                                 (u16)((ioregs[50][MFB_DISPCNT] & ~7u) | 2u); }
static void m_page(void)     { ioregs[100][MFB_DISPCNT] ^= 0x10; }
static void m_bld(void)      { ioregs[100][MFB_BLDCNT] = 1; }
static void m_mosaic(void)   { ioregs[100][MFB_BG2CNT] |= 0x40; }
static void m_pa(void)       { ioregs[100][MFB_BG2PA] = 0x0080; }
static void m_pb(void)       { ioregs[100][MFB_BG2PB] = 1; }
static void m_pc(void)       { ioregs[100][MFB_BG2PC] = 1; }
static void m_pd(void)       { ioregs[100][MFB_BG2PD] = 0x0080; }
static void m_seedx(void)    { affine_seed[0] = 0x100; }
static void m_seedy(void)    { affine_seed[2] = 0x100; }
static void m_linex(void)    { affine_line[77][0] = 0x100; }
static void m_liney(void)    { affine_line[77][2] += 0x100; }

int main(void)
{
   static const unsigned modes[] = { 3, 4, 5 };
   static const unsigned colors[] =
      { VIDEO_COLOR_NATIVE, VIDEO_COLOR_GBA, VIDEO_COLOR_BW };
   unsigned i, j, p;

   fill_inputs(1);
   for (i = 0; i < 3; i++)
      for (p = 0; p < (modes[i] == 3u ? 1u : 2u); p++)
         for (j = 0; j < 3; j++)
            run_one(modes[i], p, colors[j]);

   /* no per-line affine captured: the line-0 seed alone must still be
    * accepted as the identity */
   setup(4, 0);
   reference(4, VIDEO_COLOR_NATIVE, NULL);
   {
      uint32_t why = ~0u;
      CHECK(mfb_draw(ioregs, affine_seed, NULL, 0, 0, out, vram, pal,
                     VIDEO_COLOR_NATIVE, NULL, &why) == 1,
            "no per-line affine: seed identity refused");
      CHECK(why == 0, "no per-line affine: a reason reported");
   }
   CHECK(memcmp(out, ref, sizeof(ref)) == 0, "no per-line affine picture");

   /* the log, before any register check */
   setup(4, 0);
   {
      uint32_t why = 0;
      CHECK(mfb_draw(ioregs, affine_seed, affine_line, 1, 0, out, vram, pal,
                     VIDEO_COLOR_NATIVE, NULL, &why) == 0,
            "mid-frame log accepted");
      CHECK(why == MFB_WHY_LOG, "mid-frame log mask");
      why = 0;
      CHECK(mfb_draw(ioregs, affine_seed, affine_line, 0, MFB_LOGF_OVERFLOW,
                     out, vram, pal, VIDEO_COLOR_NATIVE, NULL, &why) == 0,
            "overflowed log accepted");
      CHECK(why == MFB_WHY_LOG, "overflowed log mask");
   }

   refusal(m_obj,    "OBJ enabled",            MFB_WHY_OBJ | MFB_WHY_BG2);
   refusal(m_win0,   "WINDOW0 enabled",        MFB_WHY_WIN | MFB_WHY_BG2);
   refusal(m_win1,   "WINDOW1 enabled",        MFB_WHY_WIN | MFB_WHY_BG2);
   refusal(m_winobj, "OBJ window enabled",     MFB_WHY_WIN | MFB_WHY_BG2);
   refusal(m_blank,  "forced blank",           MFB_WHY_BLANK | MFB_WHY_BG2);
   refusal(m_bg2off, "BG2 off",                MFB_WHY_BG2);
   refusal(m_mode0,  "mode 0",                 MFB_WHY_MODE | MFB_WHY_BG2);
   refusal(m_mode2,  "mode 2",                 MFB_WHY_MODE | MFB_WHY_BG2);
   refusal(m_page,   "page bit changed mid-frame", MFB_WHY_BG2);
   refusal(m_bld,    "BLDCNT set",             MFB_WHY_BLD);
   refusal(m_mosaic, "BG2 mosaic",            MFB_WHY_MOSAIC);
   refusal(m_pa,     "BG2PA scaled",           MFB_WHY_AFFINE);
   refusal(m_pb,     "BG2PB set",              MFB_WHY_AFFINE);
   refusal(m_pc,     "BG2PC set",              MFB_WHY_AFFINE);
   refusal(m_pd,     "BG2PD scaled",           MFB_WHY_AFFINE);
   refusal(m_seedx,  "BG2X nonzero",           MFB_WHY_AFFINE);
   refusal(m_seedy,  "BG2Y nonzero",           MFB_WHY_AFFINE);
   refusal(m_linex,  "per-line X reload",      MFB_WHY_AFFINE);
   refusal(m_liney,  "per-line Y reload",      MFB_WHY_AFFINE);

   if (fails)
   {
      printf("test_me_fast_bitmap: %d FAIL\n", fails);
      return 1;
   }
   printf("test_me_fast_bitmap: ok (modes 3/4/5, pages, colour modes, "
          "refusals)\n");
   return 0;
}
