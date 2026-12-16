/* scale2x.h -- Scale2x (EPX) 2x upscaler, shared by the Media Engine, the
 * CPU video path and the host tests.  Header-only, no PSP headers: C and C++.
 *
 * EPX's rule, per source pixel E with B above, D left, F right and H below
 * (each clamped at the picture's edge):
 *
 *    if (B != H && D != F) {
 *       E0 = D == B ? D : E;   E1 = B == F ? F : E;   (top row)
 *       E2 = D == H ? D : E;   E3 = H == F ? F : E;   (bottom row)
 *    } else
 *       E0 = E1 = E2 = E3 = E;
 *
 * A diagonal step is filled in, a flat area is left alone: edges stay edges,
 * with none of the blur of a linear filter.
 *
 * The output is (2*src_h + 1) rows of (2*src_w + 1) columns: column
 * 2*src_w repeats the last output column and row 2*src_h repeats row
 * 2*src_h - 1, so a bilinear tap past the right or bottom edge reads the
 * picture's edge, never what the buffer held before.
 */
#ifndef SCALE2X_H
#define SCALE2X_H

#include <stdint.h>

/* Scale a src_w x src_h RGB565 picture (src_pitch_px stride) 2x into dst.
 * dst must be 4-byte aligned and dst_pitch_px even and at least 2*src_w + 1:
 * pairs of output pixels are written as one 32-bit word (little-endian, as
 * the PSP and the hosts are), so every output row starts 4-byte aligned.
 * Nothing is written for an empty picture or a pitch that cannot hold a
 * row. */
static inline void scale2x_rgb565(const uint16_t *src, unsigned src_w,
                                  unsigned src_h, unsigned src_pitch_px,
                                  uint16_t *dst, unsigned dst_pitch_px)
{
   unsigned x, y;

   if (!src || !dst || !src_w || !src_h || !src_pitch_px ||
       dst_pitch_px < 2 * src_w + 1 || (dst_pitch_px & 1))
      return;

   for (y = 0; y < src_h; y++)
   {
      /* The three source rows this one reads, clamped: B above, E here,
       * H below. */
      const uint16_t *rb = src + (y ? y - 1 : 0) * src_pitch_px;
      const uint16_t *re = src + y * src_pitch_px;
      const uint16_t *rh = src + (y + 1 < src_h ? y + 1 : y) * src_pitch_px;
      uint16_t *r0 = dst + (2 * y) * dst_pitch_px;
      uint16_t *r1 = dst + (2 * y + 1) * dst_pitch_px;
      uint32_t *o0 = (uint32_t *)r0;      /* one 32-bit store per pair */
      uint32_t *o1 = (uint32_t *)r1;
      uint16_t e1_last = 0, e3_last = 0;

      for (x = 0; x < src_w; x++)
      {
         uint16_t e = re[x], b = rb[x], h = rh[x];
         uint16_t d = re[x ? x - 1 : 0];
         uint16_t f = re[x + 1 < src_w ? x + 1 : x];
         uint16_t e0, e1, e2, e3;

         if (b != h && d != f)
         {
            e0 = d == b ? d : e;
            e1 = b == f ? f : e;
            e2 = d == h ? d : e;
            e3 = h == f ? f : e;
         }
         else
            e0 = e1 = e2 = e3 = e;

         o0[x] = (uint32_t)e0 | ((uint32_t)e1 << 16);
         o1[x] = (uint32_t)e2 | ((uint32_t)e3 << 16);
         e1_last = e1;
         e3_last = e3;
      }
      /* The +1 edge column: the last output column again.  Written from the
       * values, not read back from the pairs above (a 16-bit read of memory
       * written as 32-bit would lean on an aliasing rule). */
      r0[2 * src_w] = e1_last;
      r1[2 * src_w] = e3_last;
   }
   /* The +1 edge row: the last output row again, edge column included.  The
    * pair region stays pairs, 32-bit read and write. */
   {
      uint32_t *last = (uint32_t *)(dst + (2 * src_h - 1) * dst_pitch_px);
      uint32_t *edge = (uint32_t *)(dst + (2 * src_h) * dst_pitch_px);
      for (x = 0; x < src_w; x++)
         edge[x] = last[x];
      ((uint16_t *)edge)[2 * src_w] = ((uint16_t *)last)[2 * src_w];
   }
}

/* ---- Scale2x SHARP: EPX with a 90-degree corner guard ----------------------
 *
 * Plain EPX rounds every corner, including the square ones: a straight edge
 * meeting another at 90 degrees gets its corner eaten, and a 1-px frame or a
 * block glyph loses its shape.  The guard asks whether the neighbour that
 * would fill the corner is part of a STRAIGHT run along both edges of that
 * corner; if it is, the corner is a right angle and stays square.  Genuine
 * 45-degree diagonals -- filled or one pixel wide -- have no such run and are
 * smoothed as before.
 *
 * Neighbours of E, clamped at the picture's edges:
 *
 *       A B C
 *       D E F
 *       G H I
 */
static inline void scale2x_sharp_rgb565(const uint16_t *src, unsigned src_w,
                                        unsigned src_h, unsigned src_pitch_px,
                                        uint16_t *dst, unsigned dst_pitch_px)
{
   unsigned x, y;

   if (!src || !dst || !src_w || !src_h || !src_pitch_px ||
       dst_pitch_px < 2 * src_w + 1 || (dst_pitch_px & 1))
      return;

   for (y = 0; y < src_h; y++)
   {
      const uint16_t *rb = src + (y ? y - 1 : 0) * src_pitch_px;
      const uint16_t *re = src + y * src_pitch_px;
      const uint16_t *rh = src + (y + 1 < src_h ? y + 1 : y) * src_pitch_px;
      uint16_t *r0 = dst + (2 * y) * dst_pitch_px;
      uint16_t *r1 = dst + (2 * y + 1) * dst_pitch_px;
      uint32_t *o0 = (uint32_t *)r0;
      uint32_t *o1 = (uint32_t *)r1;
      uint16_t e1_last = 0, e3_last = 0;

      for (x = 0; x < src_w; x++)
      {
         unsigned xm = x ? x - 1 : 0, xp = x + 1 < src_w ? x + 1 : x;
         uint16_t e = re[x];
         uint16_t a = rb[xm], b = rb[x], c = rb[xp];
         uint16_t d = re[xm], f = re[xp];
         uint16_t g = rh[xm], h = rh[x], i2 = rh[xp];
         uint16_t e0, e1, e2, e3;

         if (b != h && d != f)
         {
            e0 = (d == b && !(a == b && c == b && g == d)) ? d : e;
            e1 = (b == f && !(c == b && a == b && i2 == f)) ? f : e;
            e2 = (d == h && !(g == h && a == d && i2 == h)) ? d : e;
            e3 = (h == f && !(i2 == h && c == f && g == h)) ? f : e;
         }
         else
            e0 = e1 = e2 = e3 = e;

         o0[x] = (uint32_t)e0 | ((uint32_t)e1 << 16);
         o1[x] = (uint32_t)e2 | ((uint32_t)e3 << 16);
         e1_last = e1;
         e3_last = e3;
      }
      r0[2 * src_w] = e1_last;
      r1[2 * src_w] = e3_last;
   }
   {
      uint32_t *last = (uint32_t *)(dst + (2 * src_h - 1) * dst_pitch_px);
      uint32_t *edge = (uint32_t *)(dst + (2 * src_h) * dst_pitch_px);
      for (x = 0; x < src_w; x++)
         edge[x] = last[x];
      ((uint16_t *)edge)[2 * src_w] = ((uint16_t *)last)[2 * src_w];
   }
}

/* ---- CRISP 2x: a gentle unsharp mask, no corner rounding -------------------
 *
 * Every source pixel becomes the same 2x2 square (0 % corner shaping), and
 * its colour is E plus a quarter of the Laplacian over its four neighbours:
 *
 *    lap  = 4*E - B - D - F - H           (per colour channel)
 *    out  = clamp(E + (lap >> 4))
 *
 * The arithmetic shift rounds down, which only ever matters for a negative
 * lap (a pixel brighter than its surroundings), where it darkens by at most
 * one step -- there is no division, and no channel can overflow: the shift
 * caps the boost at 7 (5-bit) / 15 (6-bit).  Channels are 5-6-5 FIELDS, not
 * colours, so the kernel is the same in either pixel order.
 */
static inline unsigned crisp2x_ch(unsigned e, unsigned b, unsigned d,
                                  unsigned f, unsigned h,
                                  unsigned sh, unsigned mask)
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

static inline void crisp2x_rgb565(const uint16_t *src, unsigned src_w,
                                  unsigned src_h, unsigned src_pitch_px,
                                  uint16_t *dst, unsigned dst_pitch_px)
{
   unsigned x, y;

   if (!src || !dst || !src_w || !src_h || !src_pitch_px ||
       dst_pitch_px < 2 * src_w + 1 || (dst_pitch_px & 1))
      return;

   for (y = 0; y < src_h; y++)
   {
      const uint16_t *rb = src + (y ? y - 1 : 0) * src_pitch_px;
      const uint16_t *re = src + y * src_pitch_px;
      const uint16_t *rh = src + (y + 1 < src_h ? y + 1 : y) * src_pitch_px;
      uint16_t *r0 = dst + (2 * y) * dst_pitch_px;
      uint16_t *r1 = dst + (2 * y + 1) * dst_pitch_px;
      uint32_t *o0 = (uint32_t *)r0;
      uint32_t *o1 = (uint32_t *)r1;
      uint16_t last = 0;

      for (x = 0; x < src_w; x++)
      {
         unsigned xm = x ? x - 1 : 0, xp = x + 1 < src_w ? x + 1 : x;
         unsigned e = re[x], b = rb[x], d = re[xm], f = re[xp], h = rh[x];
         unsigned s = crisp2x_ch(e, b, d, f, h, 0, 31) |
                      crisp2x_ch(e, b, d, f, h, 5, 63) |
                      crisp2x_ch(e, b, d, f, h, 11, 31);
         o0[x] = s | (s << 16);
         o1[x] = s | (s << 16);
         last = (uint16_t)s;
      }
      r0[2 * src_w] = last;
      r1[2 * src_w] = last;
   }
   {
      uint32_t *last = (uint32_t *)(dst + (2 * src_h - 1) * dst_pitch_px);
      uint32_t *edge = (uint32_t *)(dst + (2 * src_h) * dst_pitch_px);
      for (x = 0; x < src_w; x++)
         edge[x] = last[x];
      ((uint16_t *)edge)[2 * src_w] = ((uint16_t *)last)[2 * src_w];
   }
}

#endif /* SCALE2X_H */
