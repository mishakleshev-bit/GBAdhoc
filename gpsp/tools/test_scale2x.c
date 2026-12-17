/* Host test for psp/scale2x.h -- the shared 2x kernels.
 *
 * A naive reference of each kernel's rules (written out the obvious way,
 * no fast paths, no row buffering) is compared against the real one over
 * random pictures and every small size, with canaries around the written
 * region: the EPX corner guard and the edge clamping
 * all have to agree bit for bit, and nothing outside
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

static unsigned rnd(void);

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
   scale2x_sharp_rgb565(src, 2, 2, 2, out, 4);      /* 4 < 2*2 + 1 */
   for (i = 0; i < 64; i++)
      assert(out[i] == CANARY);
}

int main(void)
{
   sharp_corners();
   guards();
   random_pictures();
   printf("test_scale2x: PASS\n");
   return 0;
}
