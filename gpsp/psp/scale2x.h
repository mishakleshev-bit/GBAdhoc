/* scale2x.h -- the 2x upscalers shared by the Media Engine, the CPU video
 * path and the host tests.  Header-only, no PSP headers: C and C++.
 *
 * Four kernels, all on the same contract:
 *
 *   - the source is a w x h RGB565 picture at src_pitch_px;
 *   - the output is (2h + 1) rows of (2w + 1) columns: column 2w repeats the
 *     last output column and row 2h repeats row 2h - 1, so a bilinear tap
 *     past the right or bottom edge reads the picture's edge;
 *   - dst is 4-byte aligned and dst_pitch_px even and >= 2w + 1 (pairs of
 *     output pixels are one 32-bit store);
 *   - nothing is written for an empty picture or a pitch that cannot hold a
 *     row.
 *
 * WRITE ORDER (the Media Engine's memory is uncached, 0x40000000): the top
 * output row streams straight to dst and the bottom row is built in a cached
 * row1[256] on the stack, then drained in one sequential pass.  Two
 * interleaved uncached streams 1 KiB apart defeat the ME's write buffer; one
 * at a time keeps its bursts whole.  A picture wider than 256 falls back to
 * interleaved direct writes.
 *
 * SCALE2X_ATTR lets the includer place the kernels: video_psp.c pins them into
 * its cold tail (so the CPU fallback's code does not crowd the frontend pins),
 * the Media Engine build leaves it empty and gets them inlined at -O2.
 */
#ifndef SCALE2X_H
#define SCALE2X_H

#include <stdint.h>

#ifndef SCALE2X_ATTR
#define SCALE2X_ATTR
#endif

/* The cached row1 is 256 pixels: every GBA / GB picture is at most 240 wide. */
#define SCALE2X_ROW1 256

SCALE2X_ATTR static inline int s2x_abs(int v)
{
   return v < 0 ? -v : v;
}

SCALE2X_ATTR static inline int s2x_clamp(int v, int lo, int hi)
{
   return v < lo ? lo : (v > hi ? hi : v);
}

/* ------------------------------------------------------------------------
 * SCALE2X SHARP: EPX with a 90-degree corner guard.
 *
 * Neighbours of E, clamped at the picture's edges:
 *
 *       A B C
 *       D E F
 *       G H I
 *
 * EPX alone rounds every corner, including square ones: a 1-px frame or a
 * block glyph loses its shape.  The guard asks whether the neighbour that
 * would fill the corner is part of a STRAIGHT run along both edges of that
 * corner; if it is, the corner is a right angle and stays square.  Genuine
 * 45-degree diagonals -- filled or one pixel wide -- have no such run and
 * are smoothed.
 * ---------------------------------------------------------------------- */
SCALE2X_ATTR static inline void scale2x_sharp_rgb565(const uint16_t *src,
                                                    unsigned src_w,
                                                    unsigned src_h,
                                                    unsigned src_pitch_px,
                                                    uint16_t *dst,
                                                    unsigned dst_pitch_px)
{
   unsigned x, y;
   uint32_t row1[SCALE2X_ROW1];
   int small;

   if (!src || !dst || !src_w || !src_h || !src_pitch_px ||
       dst_pitch_px < 2 * src_w + 1 || (dst_pitch_px & 1))
      return;
   small = src_w <= SCALE2X_ROW1;

   for (y = 0; y < src_h; y++)
   {
      const uint16_t *rb = src + (y ? y - 1 : 0) * src_pitch_px;
      const uint16_t *re = src + y * src_pitch_px;
      const uint16_t *rh = src + (y + 1 < src_h ? y + 1 : y) * src_pitch_px;
      uint16_t *r0 = dst + (2 * y) * dst_pitch_px;
      uint16_t *r1 = dst + (2 * y + 1) * dst_pitch_px;
      uint32_t *o0 = (uint32_t *)r0;
      uint32_t *o1w = small ? row1 : (uint32_t *)r1;
      uint16_t e1_last = 0, e3_last = 0;

      for (x = 0; x < src_w; x++)
      {
         unsigned xm = x ? x - 1 : 0, xp = x + 1 < src_w ? x + 1 : x;
         uint16_t e = re[x], b = rb[x], h = rh[x];
         uint16_t d = re[xm], f = re[xp];
         uint16_t e0, e1, e2, e3;

         if (b != h && d != f)
         {
            /* The diagonals are only needed here. */
            uint16_t a = rb[xm], c = rb[xp], g = rh[xm], i = rh[xp];
            e0 = (d == b && !(a == b && c == b && g == d)) ? d : e;
            e1 = (b == f && !(c == b && a == b && i == f)) ? f : e;
            e2 = (d == h && !(g == h && a == d && i == h)) ? d : e;
            e3 = (h == f && !(i == h && c == f && g == h)) ? f : e;
         }
         else
            e0 = e1 = e2 = e3 = e;

         o0[x] = (uint32_t)e0 | ((uint32_t)e1 << 16);
         o1w[x] = (uint32_t)e2 | ((uint32_t)e3 << 16);
         e1_last = e1;
         e3_last = e3;
      }
      r0[2 * src_w] = e1_last;
      if (small)
         for (x = 0; x < src_w; x++)
            ((uint32_t *)r1)[x] = row1[x];
      r1[2 * src_w] = e3_last;

      if (y + 1 == src_h)
      {
         uint16_t *edge = dst + (2 * src_h) * dst_pitch_px;
         uint32_t *eo = (uint32_t *)edge;
         if (small)
         {
            for (x = 0; x < src_w; x++)
               eo[x] = row1[x];
            edge[2 * src_w] = e3_last;
         }
         else
         {
            uint32_t *last = (uint32_t *)(edge - dst_pitch_px);
            for (x = 0; x < src_w; x++)
               eo[x] = last[x];
            edge[2 * src_w] = ((uint16_t *)last)[2 * src_w];
         }
      }
   }
}

/* ------------------------------------------------------------------------
 * CRISP 2x: a gentle unsharp mask, no corner rounding.
 *
 * Every source pixel becomes the same 2x2 square (0 % corner shaping), its
 * colour E plus a quarter of the Laplacian over its four neighbours:
 *
 *    lap = 4*E - B - D - F - H        (per colour field)
 *    out = clamp(E + (lap >> 4))
 *
 * The arithmetic shift rounds down, which only matters for a negative lap
 * (a pixel brighter than its surroundings), where it darkens by at most one
 * step: no division, and no channel can overflow (the shift caps the boost
 * at 7 for 5 bits, 15 for 6).  Fields are 5-6-5, not colours, so the kernel
 * is the same in either pixel order.
 * ---------------------------------------------------------------------- */
SCALE2X_ATTR static inline unsigned crisp2x_ch(unsigned e, unsigned b,
                                               unsigned d, unsigned f,
                                               unsigned h, unsigned sh,
                                               unsigned mask)
{
   int ev  = (int)((e >> sh) & mask);
   int lap = 4 * ev - (int)((b >> sh) & mask) - (int)((d >> sh) & mask) -
             (int)((f >> sh) & mask) - (int)((h >> sh) & mask);
   int v   = ev + (lap >> 4);
   if (v < 0)
      v = 0;
   else if ((unsigned)v > mask)
      v = (int)mask;
   return (unsigned)v << sh;
}

SCALE2X_ATTR static inline uint32_t crisp2x_px(uint16_t e, uint16_t b,
                                               uint16_t d, uint16_t f,
                                               uint16_t h)
{
   unsigned s;
   /* Flat neighbourhood: nothing to unpack. */
   if (((b ^ e) | (d ^ e) | (f ^ e) | (h ^ e)) == 0)
      return (uint32_t)e | ((uint32_t)e << 16);
   s = crisp2x_ch(e, b, d, f, h, 0, 31) | crisp2x_ch(e, b, d, f, h, 5, 63) |
       crisp2x_ch(e, b, d, f, h, 11, 31);
   return (uint32_t)s | ((uint32_t)s << 16);
}

SCALE2X_ATTR static inline void crisp2x_rgb565(const uint16_t *src,
                                               unsigned src_w,
                                               unsigned src_h,
                                               unsigned src_pitch_px,
                                               uint16_t *dst,
                                               unsigned dst_pitch_px)
{
   unsigned x, y;
   uint32_t row1[SCALE2X_ROW1];
   int small;

   if (!src || !dst || !src_w || !src_h || !src_pitch_px ||
       dst_pitch_px < 2 * src_w + 1 || (dst_pitch_px & 1))
      return;
   small = src_w <= SCALE2X_ROW1;

   for (y = 0; y < src_h; y++)
   {
      const uint16_t *rb = src + (y ? y - 1 : 0) * src_pitch_px;
      const uint16_t *re = src + y * src_pitch_px;
      const uint16_t *rh = src + (y + 1 < src_h ? y + 1 : y) * src_pitch_px;
      uint16_t *r0 = dst + (2 * y) * dst_pitch_px;
      uint16_t *r1 = dst + (2 * y + 1) * dst_pitch_px;
      uint32_t *o0 = (uint32_t *)r0;
      uint32_t *o1w = small ? row1 : (uint32_t *)r1;
      uint32_t p_last = 0;
      uint16_t s_last = 0;

      /* x = 0: D clamps to E. */
      p_last = crisp2x_px(re[0], rb[0], re[0],
                          src_w > 1 ? re[1] : re[0], rh[0]);
      s_last = (uint16_t)p_last;
      o0[0] = p_last;
      o1w[0] = p_last;
      /* Middle: no bounds checks, D E F as sliding values. */
      {
         uint16_t d = re[0];
         for (x = 1; x + 1 < src_w; x++)
         {
            uint16_t e = re[x];
            p_last = crisp2x_px(e, rb[x], d, re[x + 1], rh[x]);
            s_last = (uint16_t)p_last;
            o0[x] = p_last;
            o1w[x] = p_last;
            d = e;
         }
      }
      /* x = src_w - 1: F clamps to E. */
      if (src_w > 1)
      {
         x = src_w - 1;
         p_last = crisp2x_px(re[x], rb[x], re[x - 1], re[x], rh[x]);
         s_last = (uint16_t)p_last;
         o0[x] = p_last;
         o1w[x] = p_last;
      }
      r0[2 * src_w] = s_last;
      if (small)
         for (x = 0; x < src_w; x++)
            ((uint32_t *)r1)[x] = row1[x];
      r1[2 * src_w] = s_last;

      if (y + 1 == src_h)
      {
         uint16_t *edge = dst + (2 * src_h) * dst_pitch_px;
         uint32_t *eo = (uint32_t *)edge;
         if (small)
         {
            for (x = 0; x < src_w; x++)
               eo[x] = row1[x];
            edge[2 * src_w] = s_last;
         }
         else
         {
            uint32_t *lastr = (uint32_t *)(edge - dst_pitch_px);
            for (x = 0; x < src_w; x++)
               eo[x] = lastr[x];
            edge[2 * src_w] = ((uint16_t *)lastr)[2 * src_w];
         }
      }
   }
}

/* ------------------------------------------------------------------------
 * REVERSE-AA 2x: directional anti-aliasing from a 5x5 cross.
 *
 *       b1
 *    d1 b  f1
 *    d  e  f
 *    h  h1
 *
 * A value channel's vertical correction t16 runs against the step B -> H
 * (with the outer B1/H1 bending it), the horizontal s16 against D -> F
 * (D1/F1), each limited by how close the centre is to its neighbours and to
 * the channel's extremes.  The four output pixels take the corrections with
 * opposite signs.  Exact fast path: no vertical and no horizontal edge, or
 * a centre at 0 / max -- the full formula gives the centre back there, and
 * the outer ring is not even read.
 * ---------------------------------------------------------------------- */
SCALE2X_ATTR static inline void raa_ch(unsigned *o,
                                       int ev, int bv, int b1v, int hv,
                                       int h1v, int dv, int d1v, int fv,
                                       int f1v, int do_v, int do_h,
                                       unsigned sh, unsigned mask)
{
   int m_e = ev < (int)mask - ev ? ev : (int)mask - ev;
   int t16 = 0, s16 = 0;

   if (do_v && m_e > 0)
   {
      int m = m_e, lim;
      int dv1 = s2x_abs(ev - bv), dv2 = s2x_abs(hv - ev);
      if (dv1 < m) m = dv1;
      if (dv2 < m) m = dv2;
      lim = m << 4;
      t16 = s2x_clamp(7 * (hv - bv) - 3 * ((bv - b1v) + (h1v - hv)),
                      -lim, lim);
   }
   if (do_h && m_e > 0)
   {
      int m = m_e, lim;
      int dh1 = s2x_abs(ev - dv), dh2 = s2x_abs(fv - ev);
      if (dh1 < m) m = dh1;
      if (dh2 < m) m = dh2;
      lim = m << 4;
      s16 = s2x_clamp(7 * (fv - dv) - 3 * ((dv - d1v) + (f1v - fv)),
                      -lim, lim);
   }
   o[0] |= (unsigned)s2x_clamp((32 * ev - s16 - t16 + 16) >> 5, 0,
                              (int)mask) << sh;
   o[1] |= (unsigned)s2x_clamp((32 * ev + s16 - t16 + 16) >> 5, 0,
                              (int)mask) << sh;
   o[2] |= (unsigned)s2x_clamp((32 * ev - s16 + t16 + 16) >> 5, 0,
                              (int)mask) << sh;
   o[3] |= (unsigned)s2x_clamp((32 * ev + s16 + t16 + 16) >> 5, 0,
                              (int)mask) << sh;
}

SCALE2X_ATTR static inline void reverse_aa2x_rgb565(const uint16_t *src,
                                                    unsigned src_w,
                                                    unsigned src_h,
                                                    unsigned src_pitch_px,
                                                    uint16_t *dst,
                                                    unsigned dst_pitch_px)
{
   unsigned x, y;
   uint32_t row1[SCALE2X_ROW1];
   int small;

   if (!src || !dst || !src_w || !src_h || !src_pitch_px ||
       dst_pitch_px < 2 * src_w + 1 || (dst_pitch_px & 1))
      return;
   small = src_w <= SCALE2X_ROW1;

   for (y = 0; y < src_h; y++)
   {
      const uint16_t *rb = src + (y ? y - 1 : 0) * src_pitch_px;
      const uint16_t *re = src + y * src_pitch_px;
      const uint16_t *rh = src + (y + 1 < src_h ? y + 1 : y) * src_pitch_px;
      uint16_t *r0 = dst + (2 * y) * dst_pitch_px;
      uint16_t *r1 = dst + (2 * y + 1) * dst_pitch_px;
      uint32_t *o0 = (uint32_t *)r0;
      uint32_t *o1w = small ? row1 : (uint32_t *)r1;
      uint16_t e1_last = 0, e3_last = 0;

      for (x = 0; x < src_w; x++)
      {
         unsigned xm = x ? x - 1 : 0, xp = x + 1 < src_w ? x + 1 : x;
         uint16_t e = re[x], b = rb[x], h = rh[x];
         uint16_t d = re[xm], f = re[xp];
         int do_v = b != e && h != e, do_h = d != e && f != e;
         uint32_t p0, p1;
         uint16_t e1, e3;

         if ((!do_v && !do_h) || e == 0x0000u || e == 0xFFFFu)
         {
            p0 = p1 = (uint32_t)e | ((uint32_t)e << 16);
            e1 = e3 = e;
         }
         else
         {
            uint16_t b1 = 0, h1 = 0, d1 = 0, f1 = 0;
            unsigned o[4] = { 0, 0, 0, 0 };
            if (do_v)
            {
               b1 = src[(y > 1 ? y - 2 : 0) * src_pitch_px + x];
               h1 = src[(y + 2 < src_h ? y + 2 : src_h - 1) * src_pitch_px + x];
            }
            if (do_h)
            {
               d1 = re[x > 1 ? x - 2 : 0];
               f1 = re[x + 2 < src_w ? x + 2 : src_w - 1];
            }
            raa_ch(o, e & 31, b & 31, b1 & 31, h & 31, h1 & 31, d & 31,
                   d1 & 31, f & 31, f1 & 31, do_v, do_h, 0, 31);
            raa_ch(o, (e >> 5) & 63, (b >> 5) & 63, (b1 >> 5) & 63,
                   (h >> 5) & 63, (h1 >> 5) & 63, (d >> 5) & 63,
                   (d1 >> 5) & 63, (f >> 5) & 63, (f1 >> 5) & 63, do_v, do_h,
                   5, 63);
            raa_ch(o, e >> 11, b >> 11, b1 >> 11, h >> 11, h1 >> 11, d >> 11,
                   d1 >> 11, f >> 11, f1 >> 11, do_v, do_h, 11, 31);
            p0 = o[0] | (o[1] << 16);
            p1 = o[2] | (o[3] << 16);
            e1 = (uint16_t)o[1];
            e3 = (uint16_t)o[3];
         }
         o0[x] = p0;
         o1w[x] = p1;
         e1_last = e1;
         e3_last = e3;
      }
      r0[2 * src_w] = e1_last;
      if (small)
         for (x = 0; x < src_w; x++)
            ((uint32_t *)r1)[x] = row1[x];
      r1[2 * src_w] = e3_last;

      if (y + 1 == src_h)
      {
         uint16_t *edge = dst + (2 * src_h) * dst_pitch_px;
         uint32_t *eo = (uint32_t *)edge;
         if (small)
         {
            for (x = 0; x < src_w; x++)
               eo[x] = row1[x];
            edge[2 * src_w] = e3_last;
         }
         else
         {
            uint32_t *lastr = (uint32_t *)(edge - dst_pitch_px);
            for (x = 0; x < src_w; x++)
               eo[x] = lastr[x];
            edge[2 * src_w] = ((uint16_t *)lastr)[2 * src_w];
         }
      }
   }
}

/* ------------------------------------------------------------------------
 * DDT 2x: distance-directed interpolation over each 2x2 source cell.
 *
 * The cell is A B / C D (clamped).  The diagonal distances wd1 = |A - D|
 * and wd2 = |B - C| (a symmetric, channel-weighted sum) decide which
 * diagonal is the edge: closer neighbours get more weight, and the two
 * distances equal is a 4x4-style blend.  Each of the four output pixels is
 * a barycentric mix of the four corners; the formulas are convex, so no
 * channel can overflow.
 * ---------------------------------------------------------------------- */
SCALE2X_ATTR static inline unsigned ddt_diff(uint16_t p, uint16_t q)
{
   int c0 = (int)(p & 31) - (int)(q & 31);
   int c1 = (int)((p >> 5) & 63) - (int)((q >> 5) & 63);
   int c2 = (int)(p >> 11) - (int)(q >> 11);
   return (unsigned)(s2x_abs(c0) + (s2x_abs(c1) << 1) + s2x_abs(c2));
}

SCALE2X_ATTR static inline void ddt_ch(unsigned *o, unsigned a, unsigned b,
                                       unsigned c, unsigned d, int wd1,
                                       int wd2, unsigned sh, unsigned mask)
{
   int av = (int)((a >> sh) & mask), bv = (int)((b >> sh) & mask);
   int cv = (int)((c >> sh) & mask), dv = (int)((d >> sh) & mask);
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
   o[0] |= (unsigned)e0 << sh;
   o[1] |= (unsigned)e1 << sh;
   o[2] |= (unsigned)e2 << sh;
   o[3] |= (unsigned)e3 << sh;
}

SCALE2X_ATTR static inline void ddt2x_rgb565(const uint16_t *src,
                                             unsigned src_w,
                                             unsigned src_h,
                                             unsigned src_pitch_px,
                                             uint16_t *dst,
                                             unsigned dst_pitch_px)
{
   unsigned x, y;
   uint32_t row1[SCALE2X_ROW1];
   int small;

   if (!src || !dst || !src_w || !src_h || !src_pitch_px ||
       dst_pitch_px < 2 * src_w + 1 || (dst_pitch_px & 1))
      return;
   small = src_w <= SCALE2X_ROW1;

   for (y = 0; y < src_h; y++)
   {
      const uint16_t *re = src + y * src_pitch_px;
      const uint16_t *rh = src + (y + 1 < src_h ? y + 1 : y) * src_pitch_px;
      uint16_t *r0 = dst + (2 * y) * dst_pitch_px;
      uint16_t *r1 = dst + (2 * y + 1) * dst_pitch_px;
      uint32_t *o0 = (uint32_t *)r0;
      uint32_t *o1w = small ? row1 : (uint32_t *)r1;
      uint16_t e1_last = 0, e3_last = 0;
      /* The cell's left column slides: this iteration's B, D are the next
       * A, C. */
      uint16_t A = re[0], C = rh[0];

      for (x = 0; x < src_w; x++)
      {
         unsigned xp = x + 1 < src_w ? x + 1 : x;
         uint16_t B = re[xp], D = rh[xp];
         uint32_t p0, p1;
         uint16_t e1, e3;

         if (((A ^ B) | (A ^ C) | (A ^ D)) == 0)
         {
            p0 = p1 = (uint32_t)A | ((uint32_t)A << 16);
            e1 = e3 = A;
         }
         else
         {
            int wd1 = (int)ddt_diff(A, D), wd2 = (int)ddt_diff(B, C);
            unsigned o[4] = { 0, 0, 0, 0 };
            ddt_ch(o, A, B, C, D, wd1, wd2, 0, 31);
            ddt_ch(o, A, B, C, D, wd1, wd2, 5, 63);
            ddt_ch(o, A, B, C, D, wd1, wd2, 11, 31);
            p0 = o[0] | (o[1] << 16);
            p1 = o[2] | (o[3] << 16);
            e1 = (uint16_t)o[1];
            e3 = (uint16_t)o[3];
         }
         o0[x] = p0;
         o1w[x] = p1;
         e1_last = e1;
         e3_last = e3;
         A = B;
         C = D;
      }
      r0[2 * src_w] = e1_last;
      if (small)
         for (x = 0; x < src_w; x++)
            ((uint32_t *)r1)[x] = row1[x];
      r1[2 * src_w] = e3_last;

      if (y + 1 == src_h)
      {
         uint16_t *edge = dst + (2 * src_h) * dst_pitch_px;
         uint32_t *eo = (uint32_t *)edge;
         if (small)
         {
            for (x = 0; x < src_w; x++)
               eo[x] = row1[x];
            edge[2 * src_w] = e3_last;
         }
         else
         {
            uint32_t *lastr = (uint32_t *)(edge - dst_pitch_px);
            for (x = 0; x < src_w; x++)
               eo[x] = lastr[x];
            edge[2 * src_w] = ((uint16_t *)lastr)[2 * src_w];
         }
      }
   }
}

#endif /* SCALE2X_H */
