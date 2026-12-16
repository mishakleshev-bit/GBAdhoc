/* Host test for psp/scale2x.h -- the shared Scale2x (EPX) kernel.
 *
 * Checks the EPX rules on hand-computed neighbour patterns, the edge
 * clamping on all four sides, the +1 duplicated edge column and row, and
 * that nothing outside (2h + 1) rows of (2w + 1) columns is ever written
 * (canaries).  A naive reference of the same rules is compared against the
 * kernel over random pictures and every small size.
 *
 * Built by run_host_tests.py (suite video_buffers) with plain gcc: the
 * kernel has no PSP dependency.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../psp/scale2x.h"

#define CANARY 0xDEADu

/* The rules written out the obvious way, edge column and row included. */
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

/* One picture through both, with canaries around the written region. */
static void compare(const uint16_t *s, unsigned w, unsigned h, unsigned sp,
                    unsigned dp)
{
   unsigned rows = 2 * h + 1, cols = 2 * w + 1;
   unsigned total = rows * dp + 16;
   uint16_t *want = (uint16_t *)malloc(total * sizeof(uint16_t));
   uint16_t *got  = (uint16_t *)malloc(total * sizeof(uint16_t));
   unsigned i, y, x;

   assert(want && got);
   for (i = 0; i < total; i++)
      want[i] = got[i] = CANARY;
   ref_scale2x(s, w, h, sp, want, dp);
   scale2x_rgb565(s, w, h, sp, got, dp);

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
   /* E with B=1 D=1 F=9 H=7. */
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

static void uniform(void)
{
   uint16_t src[4 * 3], out[9 * 10];
   unsigned i, y, x;

   for (i = 0; i < 4 * 3; i++)
      src[i] = 0x7BDE;
   for (i = 0; i < 9 * 10; i++)
      out[i] = CANARY;
   scale2x_rgb565(src, 4, 3, 4, out, 10);
   /* 7 rows (2h + 1) of 9 columns (2w + 1): all the colour, the edge copies
    * included; column 9 and row 7 are canary. */
   for (y = 0; y <= 2 * 3; y++)
   {
      for (x = 0; x <= 2 * 4; x++)
         assert(out[y * 10 + x] == 0x7BDE);
      assert(out[y * 10 + 9] == CANARY);
   }
   assert(out[7 * 10] == CANARY);        /* one row past the edge row */
}

static void tiny_and_guards(void)
{
   uint16_t src[4] = { 1, 2, 3, 4 };
   uint16_t out[64];
   unsigned i;

   /* 1x1: a 3x3 block of the one pixel. */
   for (i = 0; i < 64; i++) out[i] = CANARY;
   scale2x_rgb565(src, 1, 1, 1, out, 4);
   for (i = 0; i < 9; i++)
      assert(out[(i / 3) * 4 + (i % 3)] == 1);
   assert(out[3 * 4] == CANARY);

   /* Empty pictures and a pitch that cannot hold a row write nothing. */
   for (i = 0; i < 64; i++) out[i] = CANARY;
   scale2x_rgb565(src, 0, 1, 1, out, 4);
   scale2x_rgb565(src, 1, 0, 1, out, 4);
   scale2x_rgb565(src, 2, 2, 2, out, 4);     /* 4 < 2*2 + 1 */
   scale2x_rgb565(src, 2, 2, 2, out, 5);     /* odd pitch */
   scale2x_rgb565(NULL, 2, 2, 2, out, 5);
   scale2x_rgb565(src, 2, 2, 2, NULL, 5);
   for (i = 0; i < 64; i++)
      assert(out[i] == CANARY);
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
   unsigned w, h, n, i;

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
            compare(s, w, h, sp, dp);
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
      compare(s, 240, 160, sp, dp);
      free(s);
   }
}

int main(void)
{
   rule_cases();
   uniform();
   tiny_and_guards();
   random_pictures();
   printf("test_scale2x: PASS\n");
   return 0;
}
