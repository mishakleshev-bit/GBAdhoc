/* Host test for psp/scale2x.h -- the shared Scale2x kernels.
 *
 * Checks the EPX rules on hand-computed neighbour patterns, the sharp
 * corner guard and the crisp unsharp mask, the edge clamping on all four
 * sides, the +1 duplicated edge column and row, and that nothing outside
 * (2h + 1) rows of (2w + 1) columns is ever written (canaries).  A naive
 * reference of each kernel's rules is compared against it over random
 * pictures and every small size.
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

static void ref_scale2x(const uint16_t *s, unsigned w, unsigned h, unsigned sp,
                        uint16_t *d, unsigned dp)
{
   unsigned x, y;
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
      {
         unsigned xm = x ? x - 1 : 0, xp = x + 1 < w ? x + 1 : x;
         unsigned ym = y ? y - 1 : 0, yp = y + 1 < h ? y + 1 : y;
         uint16_t e = s[y * sp + x], b = s[ym * sp + x];
         uint16_t dd = s[y * sp + xm], f = s[y * sp + xp];
         uint16_t hh = s[yp * sp + x];
         uint16_t e0 = e, e1 = e, e2 = e, e3 = e;
         if (b != hh && dd != f)
         {
            if (dd == b) e0 = dd;
            if (b == f)  e1 = f;
            if (dd == hh) e2 = dd;
            if (hh == f) e3 = f;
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

static unsigned crisp_ch(unsigned e, unsigned b, unsigned dd, unsigned f,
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
         uint16_t v = (uint16_t)(crisp_ch(e, b, dd, f, hh, 0, 31) |
                                 crisp_ch(e, b, dd, f, hh, 5, 63) |
                                 crisp_ch(e, b, dd, f, hh, 11, 31));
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

/* One picture through both, with canaries around the written region. */
static void compare(s2x_fn kern, s2x_fn ref, const uint16_t *s, unsigned w,
                    unsigned h, unsigned sp, unsigned dp)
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
                    "mismatch w=%u h=%u dp=%u at (%u,%u): got %04x want %04x\n",
                    w, h, dp, x, y, got[y * dp + x], exp);
            assert(0);
         }
      }
   for (i = rows * dp; i < total; i++)
      assert(got[i] == CANARY);          /* nothing below the picture */
   free(want);
   free(got);
}

static void rule_cases(void)
{
   /* E with B=1 D=1 F=9 H=7: only the top-left corner differs from E. */
   static const uint16_t a[9] = { 0, 1, 0, 1, 5, 9, 0, 7, 0 };
   /* B == H (a vertical bar): the whole 2x2 block stays E. */
   static const uint16_t b[9] = { 0, 1, 0, 1, 5, 9, 0, 1, 0 };
   /* D == F (a horizontal bar): the whole 2x2 block stays E. */
   static const uint16_t c[9] = { 0, 1, 0, 9, 5, 9, 0, 7, 0 };
   /* H == F: E3 takes F. */
   static const uint16_t d[9] = { 0, 1, 0, 1, 5, 9, 0, 9, 9 };
   uint16_t out[7 * 8];
   unsigned i;

   for (i = 0; i < 7 * 8; i++)
      out[i] = CANARY;
   /* E at (1,1) -> block at columns 2,3 of rows 2,3: E0 = D (D == B),
    * E1 = E (B != F), E2 = E (D != H), E3 = E (H != F). */
   scale2x_rgb565(a, 3, 3, 3, out, 8);
   assert(out[2 * 8 + 2] == 1);
   assert(out[2 * 8 + 3] == 5);
   assert(out[3 * 8 + 2] == 5);
   assert(out[3 * 8 + 3] == 5);

   scale2x_rgb565(b, 3, 3, 3, out, 8);
   assert(out[2 * 8 + 2] == 5 && out[2 * 8 + 3] == 5 &&
          out[3 * 8 + 2] == 5 && out[3 * 8 + 3] == 5);
   scale2x_rgb565(c, 3, 3, 3, out, 8);
   assert(out[2 * 8 + 2] == 5 && out[2 * 8 + 3] == 5 &&
          out[3 * 8 + 2] == 5 && out[3 * 8 + 3] == 5);
   scale2x_rgb565(d, 3, 3, 3, out, 8);
   assert(out[3 * 8 + 3] == 9);
}

static void sharp_cases(void)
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
   uint16_t src[16 * 9], out[33 * 34];
   unsigned i, y, x;

   /* A uniform fill is left bit-identical, the edge copies included. */
   for (i = 0; i < 16 * 9; i++)
      src[i] = 0x1234;
   for (i = 0; i < 33 * 34; i++)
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
   static const struct { s2x_fn kern, ref; } k[] = {
      { scale2x_rgb565,       ref_scale2x },
      { scale2x_sharp_rgb565, ref_sharp  },
      { crisp2x_rgb565,       ref_crisp  },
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
               compare(k[j].kern, k[j].ref, s, w, h, sp, dp);
         }
         free(s);
      }
   /* The real picture, too. */
   {
      unsigned sp = 240, dp = 512;
      uint16_t *s = (uint16_t *)malloc(sp * 160 * sizeof(uint16_t));
      assert(s);
      for (i = 0; i < sp * 160; i++)
         s[i] = (uint16_t)(rnd() & 0x7FFFu);
      for (j = 0; j < sizeof(k) / sizeof(k[0]); j++)
         compare(k[j].kern, k[j].ref, s, 240, 160, sp, dp);
      free(s);
   }
}

int main(void)
{
   rule_cases();
   sharp_cases();
   crisp_cases();
   random_pictures();
   printf("test_scale2x: PASS\n");
   return 0;
}
