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

#endif /* SCALE2X_H */
