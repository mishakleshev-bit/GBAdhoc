/* Host test for psp/scale2x.h -- the shared 2x kernels.
 *
 * A naive reference of each kernel's rules (written out the obvious way,
 * no fast paths, no row buffering) is compared against the real one over
 * random pictures and every small size, with canaries around the written
 * region: the EPX corner guard, the crisp mask, the reverse-AA cross and the
 * DDT weights all have to agree bit for bit, and nothing outside
 * (2h + 1) rows of (2w + 1) columns may be written.  Hand-computed cases pin
 * the corners the guard exists for, and the fixed sizes cover 1x1, 2x2, 3x3,
 * the real 240x160 picture and a 260-wide one (the > 256 fallback).
 *
 * Built by run_host_tests.py (suite video_buffers) with plain gcc: the
 * header has no PSP dependency.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../psp/scale2x.h"

#define CANARY 0xDEADu

typedef void (*s2x_fn)(const uint16_t *, unsigned, unsigned, unsigned,
                       uint16_t *, unsigned);

/* ---- the rules written out the obvious way, edge column and row included -- */

static void ref_sharp(const uint16_t *s, unsigned w, unsigned h, unsigned sp,
                      uint16_t *d, unsigned dp)
{
   unsigned x, y;
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
      {
         unsigned xm = x ? x - 1 : 0, xp = x + 1 < w ? x + 1 : x;
         unsigned ym = y ? y - 1 : 0, yp = y + 1 < h ? y + 1 : y;
         uint16_t a = s[ym * sp + xm], b = s[ym * sp + x], c = s[ym * sp + xp];
         uint16_t dd = s[y * sp + xm], e = s[y * sp + x], f = s[y * sp + xp];
         uint16_t g = s[yp * sp + xm], hh = s[yp * sp + x], i = s[yp * sp + xp];
         uint16_t e0 = e, e1 = e, e2 = e, e3 = e;
         if (b != hh && dd != f)
         {
            if (dd == b && !(a == b && c == b && g == dd)) e0 = dd;
            if (b == f && !(c == b && a == b && i == f))   e1 = f;
            if (dd == hh && !(g == hh && a == dd && i == hh)) e2 = dd;
            if (hh == f && !(i == hh && c == f && g == hh)) e3 = f;
         }
         d[(2 * y) * dp + 2 * x]         = e0;
         d[(2 * y) * dp + 2 * x + 1]     = e1;
         d[(2 * y + 1) * dp + 2 * x]     = e2;
         d[(2 * y + 1) * dp + 2 * x + 1] = e3;
      }
   for (y = 0; y < 2 * h; y++)
      d[y * dp + 2 * w] = d[y * dp + 2 * w - 1];
   for (x = 0; x < 2 * w + 1; x++)
      d[(2 * h) * dp + x] = d[(2 * h - 1) * dp + x];
}

static int r_clamp(int v, int lo, int hi)
{
   return v < lo ? lo : (v > hi ? hi : v);
}

static unsigned r_crisp_ch(unsigned e, unsigned b, unsigned dd, unsigned f,
                           unsigned hh, unsigned sh, unsigned mask)
{
   int ev  = (int)((e >> sh) & mask);
   int lap = 4 * ev - (int)((b >> sh) & mask) - (int)((dd >> sh) & mask) -
             (int)((f >> sh) & mask) - (int)((hh >> sh) & mask);
   int v   = ev + (lap >> 4);
   if (v < 0) v = 0;
   if ((unsigned)v > mask) v = (int)mask;
   return (unsigned)v << sh;
}

static void ref_crisp(const uint16_t *s, unsigned w, unsigned h, unsigned sp,
                      uint16_t *d, unsigned dp)
{
   unsigned x, y;
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
      {
         unsigned xm = x ? x - 1 : 0, xp = x + 1 < w ? x + 1 : x;
         unsigned ym = y ? y - 1 : 0, yp = y + 1 < h ? y + 1 : y;
         unsigned e = s[y * sp + x], b = s[ym * sp + x];
         unsigned dd = s[y * sp + xm], f = s[y * sp + xp];
         unsigned hh = s[yp * sp + x];
         uint16_t v = (uint16_t)(r_crisp_ch(e, b, dd, f, hh, 0, 31) |
                                 r_crisp_ch(e, b, dd, f, hh, 5, 63) |
                                 r_crisp_ch(e, b, dd, f, hh, 11, 31));
         d[(2 * y) * dp + 2 * x]         = v;
         d[(2 * y) * dp + 2 * x + 1]     = v;
         d[(2 * y + 1) * dp + 2 * x]     = v;
         d[(2 * y + 1) * dp + 2 * x + 1] = v;
      }
   for (y = 0; y < 2 * h; y++)
      d[y * dp + 2 * w] = d[y * dp + 2 * w - 1];
   for (x = 0; x < 2 * w + 1; x++)
      d[(2 * h) * dp + x] = d[(2 * h - 1) * dp + x];
}

static void r_raa_ch(int *o, int ev, int bv, int b1v, int hv, int h1v,
                     int dv, int d1v, int fv, int f1v, int do_v, int do_h,
                     int mask, int sh)
{
   int m_e = ev < mask - ev ? ev : mask - ev;
   int t16 = 0, s16 = 0, m, lim;
   int x1, x2;

   if (do_v && m_e > 0)
   {
      m = m_e;
      x1 = abs(ev - bv); x2 = abs(hv - ev);
      if (x1 < m) m = x1;
      if (x2 < m) m = x2;
      lim = m << 4;
      t16 = r_clamp(7 * (hv - bv) - 3 * ((bv - b1v) + (h1v - hv)), -lim, lim);
   }
   if (do_h && m_e > 0)
   {
      m = m_e;
      x1 = abs(ev - dv); x2 = abs(fv - ev);
      if (x1 < m) m = x1;
      if (x2 < m) m = x2;
      lim = m << 4;
      s16 = r_clamp(7 * (fv - dv) - 3 * ((dv - d1v) + (f1v - fv)), -lim, lim);
   }
   o[0] |= r_clamp((32 * ev - s16 - t16 + 16) >> 5, 0, mask) << sh;
   o[1] |= r_clamp((32 * ev + s16 - t16 + 16) >> 5, 0, mask) << sh;
   o[2] |= r_clamp((32 * ev - s16 + t16 + 16) >> 5, 0, mask) << sh;
   o[3] |= r_clamp((32 * ev + s16 + t16 + 16) >> 5, 0, mask) << sh;
}

static void ref_raa(const uint16_t *s, unsigned w, unsigned h, unsigned sp,
                    uint16_t *d, unsigned dp)
{
   unsigned x, y;
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
      {
         unsigned xm = x ? x - 1 : 0, xp = x + 1 < w ? x + 1 : x;
         unsigned ym = y ? y - 1 : 0, yp = y + 1 < h ? y + 1 : y;
         unsigned x2m = x > 1 ? x - 2 : 0, x2p = x + 2 < w ? x + 2 : w - 1;
         unsigned y2m = y > 1 ? y - 2 : 0, y2p = y + 2 < h ? y + 2 : h - 1;
         int e = s[y * sp + x], b = s[ym * sp + x], hh = s[yp * sp + x];
         int dd = s[y * sp + xm], f = s[y * sp + xp];
         int b1 = s[y2m * sp + x], h1 = s[y2p * sp + x];
         int d1 = s[y * sp + x2m], f1 = s[y * sp + x2p];
         int do_v = b != e && hh != e, do_h = dd != e && f != e;
         int o[4] = { 0, 0, 0, 0 };
         r_raa_ch(o, e & 31, b & 31, b1 & 31, hh & 31, h1 & 31, dd & 31,
                  d1 & 31, f & 31, f1 & 31, do_v, do_h, 31, 0);
         r_raa_ch(o, (e >> 5) & 63, (b >> 5) & 63, (b1 >> 5) & 63,
                  (hh >> 5) & 63, (h1 >> 5) & 63, (dd >> 5) & 63,
                  (d1 >> 5) & 63, (f >> 5) & 63, (f1 >> 5) & 63, do_v, do_h,
                  63, 5);
         r_raa_ch(o, e >> 11, b >> 11, b1 >> 11, hh >> 11, h1 >> 11, dd >> 11,
                  d1 >> 11, f >> 11, f1 >> 11, do_v, do_h, 31, 11);
         d[(2 * y) * dp + 2 * x]         = (uint16_t)o[0];
         d[(2 * y) * dp + 2 * x + 1]     = (uint16_t)o[1];
         d[(2 * y + 1) * dp + 2 * x]     = (uint16_t)o[2];
         d[(2 * y + 1) * dp + 2 * x + 1] = (uint16_t)o[3];
      }
   for (y = 0; y < 2 * h; y++)
      d[y * dp + 2 * w] = d[y * dp + 2 * w - 1];
   for (x = 0; x < 2 * w + 1; x++)
      d[(2 * h) * dp + x] = d[(2 * h - 1) * dp + x];
}

static unsigned r_diff(uint16_t p, uint16_t q)
{
   int c0 = (p & 31) - (q & 31);
   int c1 = (int)((p >> 5) & 63) - (int)((q >> 5) & 63);
   int c2 = (int)(p >> 11) - (int)(q >> 11);
   return (unsigned)(abs(c0) + (abs(c1) << 1) + abs(c2));
}

static void r_ddt_ch(int *o, int a, int b, int c, int d, int wd1, int wd2,
                     int sh, int mask)
{
   int av = (a >> sh) & mask, bv = (b >> sh) & mask;
   int cv = (c >> sh) & mask, dv = (d >> sh) & mask;
   int e0, e1, e2, e3;

   if (wd1 < wd2)
   {
      e0 = (7 * av + dv + 4) >> 3;
      e1 = (3 * av + 4 * bv + dv + 4) >> 3;
      e2 = (3 * av + 4 * cv + dv + 4) >> 3;
      e3 = (3 * av + 5 * dv + 4) >> 3;
   }
   else if (wd2 < wd1)
   {
      e0 = (6 * av + bv + cv + 4) >> 3;
      e1 = (2 * av + 5 * bv + cv + 4) >> 3;
      e2 = (2 * av + bv + 5 * cv + 4) >> 3;
      e3 = (2 * dv + 3 * bv + 3 * cv + 4) >> 3;
   }
   else
   {
      e0 = (49 * av + 7 * bv + 7 * cv + dv + 32) >> 6;
      e1 = (21 * av + 35 * bv + 3 * cv + 5 * dv + 32) >> 6;
      e2 = (21 * av + 3 * bv + 35 * cv + 5 * dv + 32) >> 6;
      e3 = (9 * av + 15 * bv + 15 * cv + 25 * dv + 32) >> 6;
   }
   o[0] |= e0 << sh;
   o[1] |= e1 << sh;
   o[2] |= e2 << sh;
   o[3] |= e3 << sh;
}

static void ref_ddt(const uint16_t *s, unsigned w, unsigned h, unsigned sp,
                    uint16_t *d, unsigned dp)
{
   unsigned x, y;
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
      {
         unsigned xp = x + 1 < w ? x + 1 : x;
         unsigned yp = y + 1 < h ? y + 1 : y;
         int A = s[y * sp + x], B = s[y * sp + xp];
         int C = s[yp * sp + x], D = s[yp * sp + xp];
         int wd1 = (int)r_diff((uint16_t)A, (uint16_t)D);
         int wd2 = (int)r_diff((uint16_t)B, (uint16_t)C);
         int o[4] = { 0, 0, 0, 0 };
         r_ddt_ch(o, A, B, C, D, wd1, wd2, 0, 31);
         r_ddt_ch(o, A, B, C, D, wd1, wd2, 5, 63);
         r_ddt_ch(o, A, B, C, D, wd1, wd2, 11, 31);
         d[(2 * y) * dp + 2 * x]         = (uint16_t)o[0];
         d[(2 * y) * dp + 2 * x + 1]     = (uint16_t)o[1];
         d[(2 * y + 1) * dp + 2 * x]     = (uint16_t)o[2];
         d[(2 * y + 1) * dp + 2 * x + 1] = (uint16_t)o[3];
      }
   for (y = 0; y < 2 * h; y++)
      d[y * dp + 2 * w] = d[y * dp + 2 * w - 1];
   for (x = 0; x < 2 * w + 1; x++)
      d[(2 * h) * dp + x] = d[(2 * h - 1) * dp + x];
}

/* One picture through both, with canaries around the written region. */
static void compare(s2x_fn kern, s2x_fn ref, const char *name, const uint16_t *s,
                    unsigned w, unsigned h, unsigned sp, unsigned dp)
{
   unsigned rows = 2 * h + 1, cols = 2 * w + 1;
   unsigned total = rows * dp + 16;
   uint16_t *want = (uint16_t *)malloc(total * sizeof(uint16_t));
   uint16_t *got  = (uint16_t *)malloc(total * sizeof(uint16_t));
   unsigned i, y, x;

   assert(want && got);
   for (i = 0; i < total; i++)
      want[i] = got[i] = CANARY;
   ref(s, w, h, sp, want, dp);
   kern(s, w, h, sp, got, dp);

   for (y = 0; y < rows; y++)
      for (x = 0; x < dp; x++)
      {
         uint16_t exp = x < cols ? want[y * dp + x] : CANARY;
         if (got[y * dp + x] != exp)
         {
            fprintf(stderr,
                    "mismatch %s w=%u h=%u dp=%u at (%u,%u): got %04x want %04x\n",
                    name, w, h, dp, x, y, got[y * dp + x], exp);
            fprintf(stderr, "src: ");
            for (i = 0; i < sp * h && i < 12; i++)
               fprintf(stderr, "%04x ", s[i]);
            fprintf(stderr, "\ngot: ");
            for (i = 0; i < 4 * dp && i < 16; i++)
               fprintf(stderr, "%04x ", got[i]);
            fprintf(stderr, "\n");
            assert(0);
         }
      }
   for (i = rows * dp; i < total; i++)
      assert(got[i] == CANARY);          /* nothing below the picture */
   free(want);
   free(got);
}

static void sharp_corners(void)
{
   /* Convex 90-degree corner: the block's corner stays solid. */
   static const uint16_t convex[9] = { 0, 0, 0, 0, 1, 1, 0, 1, 1 };
   /* Concave 90-degree corner: the hole stays square too. */
   static const uint16_t concave[9] = { 1, 1, 1, 1, 0, 0, 1, 0, 0 };
   /* An L of a glyph. */
   static const uint16_t ell[9] = { 0, 0, 0, 0, 1, 1, 0, 1, 0 };
   /* A true filled 45-degree diagonal: its corner IS filled. */
   static const uint16_t diag[9] = { 0, 0, 1, 0, 1, 1, 1, 1, 1 };
   /* A one-pixel diagonal line: the line's corner is filled. */
   static const uint16_t diag1[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
   uint16_t out[7 * 8];

   scale2x_sharp_rgb565(convex, 3, 3, 3, out, 8);
   assert(out[2 * 8 + 2] == 1);          /* E0 == E: not rounded */
   scale2x_sharp_rgb565(concave, 3, 3, 3, out, 8);
   assert(out[2 * 8 + 2] == 0);
   scale2x_sharp_rgb565(ell, 3, 3, 3, out, 8);
   assert(out[2 * 8 + 2] == 1);
   scale2x_sharp_rgb565(diag, 3, 3, 3, out, 8);
   assert(out[2 * 8 + 2] == 0);          /* E0 = D: the diagonal smoothed */
   scale2x_sharp_rgb565(diag1, 3, 3, 3, out, 8);
   assert(out[1 * 8 + 1] == 0);          /* E3 of (0,0): the line corner */
}

static void crisp_cases(void)
{
   uint16_t src[16 * 9], out[20 * 34];
   unsigned i, y, x;

   /* A uniform fill is left bit-identical, the edge copies included. */
   for (i = 0; i < 16 * 9; i++)
      src[i] = 0x1234;
   for (i = 0; i < 20 * 34; i++)
      out[i] = CANARY;
   crisp2x_rgb565(src, 16, 9, 16, out, 34);
   for (y = 0; y <= 2 * 9; y++)
   {
      for (x = 0; x <= 2 * 16; x++)
         assert(out[y * 34 + x] == 0x1234);
      assert(out[y * 34 + 33] == CANARY);
   }
   assert(out[19 * 34] == CANARY);

   /* A checkerboard of black and white: each 2x2 block is one square, and
    * the extremes clamp instead of wrapping. */
   for (y = 0; y < 9; y++)
      for (x = 0; x < 16; x++)
         src[y * 16 + x] = ((x ^ y) & 1) ? 0xFFFF : 0x0000;
   crisp2x_rgb565(src, 16, 9, 16, out, 34);
   for (y = 0; y < 9; y++)
      for (x = 0; x < 16; x++)
      {
         uint16_t v = out[(2 * y) * 34 + 2 * x];
         assert(v == out[(2 * y) * 34 + 2 * x + 1]);
         assert(v == out[(2 * y + 1) * 34 + 2 * x]);
         assert(v == out[(2 * y + 1) * 34 + 2 * x + 1]);
         assert(v == (((x ^ y) & 1) ? 0xFFFF : 0x0000));
      }
}

static unsigned rnd_state = 0x12345678u;
static unsigned rnd(void)
{
   rnd_state ^= rnd_state << 13;
   rnd_state ^= rnd_state >> 17;
   rnd_state ^= rnd_state << 5;
   return rnd_state;
}

static void random_pictures(void)
{
   static const struct { s2x_fn kern, ref; const char *name; } k[] = {
      { scale2x_sharp_rgb565, ref_sharp, "sharp" },
      { crisp2x_rgb565,       ref_crisp, "crisp" },
      { reverse_aa2x_rgb565,  ref_raa,   "raa"   },
      { ddt2x_rgb565,         ref_ddt,   "ddt"   },
   };
   unsigned w, h, n, i, j;

   for (w = 1; w <= 9; w++)
      for (h = 1; h <= 9; h++)
      {
         unsigned sp = w + (rnd() % 4), dp = 2 * w + 2 + 2 * (rnd() % 3);
         uint16_t *s = (uint16_t *)malloc(sp * h * sizeof(uint16_t));
         assert(s);
         for (n = 0; n < 6; n++)
         {
            /* Few colours make the equality rules fire often; one pass is
             * full noise. */
            unsigned palette = n < 4 ? 2 + n : 0x10000;
            for (i = 0; i < sp * h; i++)
               s[i] = palette == 0x10000 ? (uint16_t)rnd()
                                        : (uint16_t)(rnd() % palette);
            for (j = 0; j < sizeof(k) / sizeof(k[0]); j++)
               compare(k[j].kern, k[j].ref, k[j].name, s, w, h, sp, dp);
         }
         free(s);
      }
   /* Fixed sizes: the real picture, and one wider than the 256 cached row. */
   {
      static const struct { unsigned w, h, sp, dp; } c[] = {
         {   1,   1,   1,    4 },
         {   2,   2,   2,    6 },
         {   3,   3,   3,    8 },
         { 240, 160, 240,  512 },
         { 260,   4, 264,  522 },   /* > SCALE2X_ROW1: the direct fallback */
      };
      for (i = 0; i < sizeof(c) / sizeof(c[0]); i++)
      {
         uint16_t *s = (uint16_t *)malloc(c[i].sp * c[i].h * sizeof(uint16_t));
         assert(s);
         for (j = 0; j < c[i].sp * c[i].h; j++)
            s[j] = (uint16_t)(rnd() & 0x7FFFu);
         for (j = 0; j < sizeof(k) / sizeof(k[0]); j++)
            compare(k[j].kern, k[j].ref, k[j].name, s, c[i].w, c[i].h, c[i].sp, c[i].dp);
         free(s);
      }
   }
}

static void guards(void)
{
   uint16_t src[4] = { 1, 2, 3, 4 };
   uint16_t out[64];
   unsigned i;
   for (i = 0; i < 64; i++) out[i] = CANARY;
   reverse_aa2x_rgb565(src, 0, 1, 1, out, 4);
   ddt2x_rgb565(src, 1, 0, 1, out, 4);
   scale2x_sharp_rgb565(src, 2, 2, 2, out, 4);      /* 4 < 2*2 + 1 */
   crisp2x_rgb565(src, 2, 2, 2, out, 5);            /* odd pitch */
   crisp2x_rgb565(NULL, 2, 2, 2, out, 6);
   ddt2x_rgb565(src, 2, 2, 2, NULL, 6);
   for (i = 0; i < 64; i++)
      assert(out[i] == CANARY);
}

int main(void)
{
   sharp_corners();
   crisp_cases();
   guards();
   random_pictures();
   printf("test_scale2x: PASS\n");
   return 0;
}
