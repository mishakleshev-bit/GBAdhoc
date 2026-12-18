/* scale2x.h -- the 2x upscaler shared by the Media Engine, the CPU video
 * path and the host tests.  Header-only, no PSP headers: C and C++.
 *
 * Contract:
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
 * WRITE ORDER.  By default the top output row streams straight to dst and the
 * bottom row is built in a cached row1[256] on the stack, then drained in one
 * sequential pass: two interleaved uncached streams 1 KiB apart defeat the
 * ME's write buffer, one at a time keeps its bursts whole.  A picture wider
 * than 256 falls back to interleaved direct writes.
 *
 * SCALE2X_ME_CACHE (the Media Engine only, set by me_render_glue.cc) replaces
 * that with cached rows: each output row is claimed dirty-exclusive
 * (cache 0x18), written in place, and written back line by line
 * (cache 0x1b), so the ME never pays an uncached read-modify-write and the
 * mailbox is published only after the flushes (the glue's `sync`).
 *
 * SCALE2X_ATTR lets the includer place the kernel: video_psp.c pins it into
 * its cold tail (so the CPU fallback's code does not crowd the frontend pins),
 * the Media Engine build leaves it empty and lets -O2 decide.
 */
#ifndef SCALE2X_H
#define SCALE2X_H

#include <stdint.h>
#include <stddef.h>

#ifndef SCALE2X_ATTR
#define SCALE2X_ATTR
#endif

/* Hot helpers: on the ME (SCALE2X_ME_CACHE) they are forced inline at -O2;
 * elsewhere they keep the includer's placement (video_psp.c pins them into
 * its cold tail). */
#ifdef SCALE2X_ME_CACHE
#define S2X_HOT_INLINE static inline __attribute__((always_inline))
#else
#define S2X_HOT_INLINE SCALE2X_ATTR static inline
#endif

/* The cached row1 is 256 pixels: every GBA / GB picture is at most 240 wide. */
#define SCALE2X_ROW1 256

#ifdef SCALE2X_ME_CACHE
/* The ME's destination is CACHED memory here (me_render_glue.cc): one whole
 * cache line at a time, claimed before it is written and written back after.
 * A plain store to an unclaimed line would FETCH it from RAM first, only to
 * overwrite it.  `bytes` is rounded up to whole lines; the caller keeps that
 * inside the row's stride. */
S2X_HOT_INLINE void s2x_claim_row(void *row, unsigned bytes)
{
   unsigned char *p = (unsigned char *)row;
   unsigned char *end = p + ((bytes + 63u) & ~63u);
   for (; p < end; p += 64)
      __asm__ volatile("cache 0x18, 0(%0)" : : "r"(p) : "memory");
}

S2X_HOT_INLINE void s2x_flush_row(void *row, unsigned bytes)
{
   unsigned char *p = (unsigned char *)row;
   unsigned char *end = p + ((bytes + 63u) & ~63u);
   for (; p < end; p += 64)
      __asm__ volatile("cache 0x1b, 0(%0)" : : "r"(p) : "memory");
}
#endif /* SCALE2X_ME_CACHE */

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
 *
 * One pixel, written straight to the two output rows: D E F are
 * the caller's, so a row can slide them; the diagonals are read only in the
 * branch that tests them.
 * ---------------------------------------------------------------------- */
S2X_HOT_INLINE void s2x_sharp_px(const uint16_t *rb, const uint16_t *rh,
                                 uint32_t *o0, uint32_t *o1w, unsigned x,
                                 unsigned xm, unsigned xp,
                                 uint16_t d, uint16_t e, uint16_t f)
{
   if (d == f)
   {
      o0[x] = o1w[x] = (uint32_t)e | ((uint32_t)e << 16);
      return;
   }

   uint16_t b = rb[x], h = rh[x];
   uint16_t e0 = e, e1 = e, e2 = e, e3 = e;

   if (b != h)
   {
      /* b != h and d != f together allow at most one of (d==b, h==f) and one
       * of (d==h, b==f): the pairs below are mutually exclusive. */
      if (d == b)
      {
         uint16_t a = rb[xm], c = rb[xp], g = rh[xm];
         e0 = (a == b && c == b && g == d) ? e : d;
         if (h == f)
         {
            uint16_t i = rh[xp];
            e3 = (i == h && c == f && g == h) ? e : f;
         }
      }
      else if (d == h)
      {
         uint16_t g = rh[xm], a = rb[xm], i = rh[xp];
         e2 = (g == h && a == d && i == h) ? e : d;
         if (b == f)
         {
            uint16_t c = rb[xp];
            e1 = (c == b && a == b && i == f) ? e : f;
         }
      }
      else if (b == f)
      {
         uint16_t c = rb[xp], a = rb[xm], i = rh[xp];
         e1 = (c == b && a == b && i == f) ? e : f;
      }
      else if (h == f)
      {
         uint16_t i = rh[xp], c = rb[xp], g = rh[xm];
         e3 = (i == h && c == f && g == h) ? e : f;
      }
   }
   o0[x]  = (uint32_t)e0 | ((uint32_t)e1 << 16);
   o1w[x] = (uint32_t)e2 | ((uint32_t)e3 << 16);
}

S2X_HOT_INLINE void s2x_flat_pair(uint32_t *o0, uint32_t *o1w,
                                  unsigned x, uint32_t ep)
{
   uint32_t lo = ep & 0xFFFFu, hi = ep >> 16;
   o0[x] = o1w[x] = lo | (lo << 16);
   o0[x + 1] = o1w[x + 1] = hi | (hi << 16);
}

S2X_HOT_INLINE uint32_t s2x_sum_row(const uint16_t *row, unsigned words)
{
   uint32_t sum = 0;
   if (!((uintptr_t)row & 3u))
   {
      const uint32_t *row32 = (const uint32_t *)row;
      for (unsigned i = 0; i < words; i++)
         sum += row32[i];
   }
   else
   {
      for (unsigned i = 0; i < words; i++)
      {
         uint32_t word;
         __builtin_memcpy(&word, row + 2 * i, sizeof(word));
         sum += word;
      }
   }
   return sum;
}

SCALE2X_ATTR static inline void scale2x_sharp_rgb565_ex(const uint16_t *src,
                                                       unsigned src_w,
                                                       unsigned src_h,
                                                       unsigned src_pitch_px,
                                                       uint16_t *dst,
                                                       unsigned dst_pitch_px,
                                                       uint32_t *sum_out)
{
   unsigned x, y;
   uint32_t sum = 0;
#ifndef SCALE2X_ME_CACHE
   uint32_t row1[SCALE2X_ROW1];
   int small;
#endif

   if (!src || !dst || !src_w || !src_h || !src_pitch_px ||
       dst_pitch_px < 2 * src_w + 1 || (dst_pitch_px & 1))
      return;
#ifndef SCALE2X_ME_CACHE
   small = src_w <= SCALE2X_ROW1;
#endif

   for (y = 0; y < src_h; y++)
   {
      const uint16_t *rb = src + (y ? y - 1 : 0) * src_pitch_px;
      const uint16_t *re = src + y * src_pitch_px;
      const uint16_t *rh = src + (y + 1 < src_h ? y + 1 : y) * src_pitch_px;
      uint16_t *r0 = dst + (2 * y) * dst_pitch_px;
      uint16_t *r1 = dst + (2 * y + 1) * dst_pitch_px;
      uint32_t *o0 = (uint32_t *)r0;
      /* Fold the 1x checksum while this row is active in the scaler. */
      if (sum_out)
         sum += s2x_sum_row(re, src_w / 2u);

#ifdef SCALE2X_ME_CACHE
      uint32_t *o1w = (uint32_t *)r1;
      unsigned row_bytes = (2 * src_w + 1) * sizeof(uint16_t);
      s2x_claim_row(r0, row_bytes);
      s2x_claim_row(r1, row_bytes);
#else
      uint32_t *o1w = small ? row1 : (uint32_t *)r1;
#endif
      /* 32-bit pair view of the three source rows: 4-byte aligned rows only
       * (a GBA frame's 240-pixel pitch always is). */
      int pairs = src_w >= 2 &&
                  !((uintptr_t)rb & 3u) && !((uintptr_t)re & 3u) &&
                  !((uintptr_t)rh & 3u);
      const uint32_t *rb32 = (const uint32_t *)rb;
      const uint32_t *re32 = (const uint32_t *)re;
      const uint32_t *rh32 = (const uint32_t *)rh;

      if (src_w >= 4 && !(src_w & 1u) && pairs)
      {
         /* Clamp the two edge pairs separately and carry D between pairs. */
         uint16_t d = re[1];
         s2x_sharp_px(rb, rh, o0, o1w, 0, 0, 1, re[0], re[0], d);
         s2x_sharp_px(rb, rh, o0, o1w, 1, 0, 2, re[0], d, re[2]);

         for (x = 2; x < src_w - 2; x += 2)
         {
            uint32_t ep = re32[x >> 1];
            uint16_t e1 = ep >> 16;
            if (rb32[x >> 1] == rh32[x >> 1])
               s2x_flat_pair(o0, o1w, x, ep);
            else
            {
               uint16_t e0 = ep & 0xFFFFu, f1 = re[x + 2];
               s2x_sharp_px(rb, rh, o0, o1w, x, x - 1, x + 1, d, e0, e1);
               s2x_sharp_px(rb, rh, o0, o1w, x + 1, x, x + 2, e0, e1, f1);
            }
            d = e1;
         }

         uint16_t e0 = re[x], e1 = re[x + 1];
         s2x_sharp_px(rb, rh, o0, o1w, x, x - 1, x + 1, d, e0, e1);
         s2x_sharp_px(rb, rh, o0, o1w, x + 1, x, x + 1, e0, e1, e1);
      }
      else
      {
         for (x = 0; x + 1 < src_w; x += 2)
         {
            unsigned xm = x ? x - 1 : 0;
            unsigned xp1 = x + 2 < src_w ? x + 2 : x + 1;
            if (pairs && rb32[x >> 1] == rh32[x >> 1])
            {
               s2x_flat_pair(o0, o1w, x, re32[x >> 1]);
               continue;
            }
            s2x_sharp_px(rb, rh, o0, o1w, x, xm, x + 1,
                         re[xm], re[x], re[x + 1]);
            s2x_sharp_px(rb, rh, o0, o1w, x + 1, x, xp1,
                         re[x], re[x + 1], re[xp1]);
         }
         if (src_w & 1u)
         {
            unsigned xm = x ? x - 1 : 0;
            s2x_sharp_px(rb, rh, o0, o1w, x, xm, x, re[xm], re[x], re[x]);
         }
      }
      /* The duplicated right edge takes the last pixel's right halves. */
      r0[2 * src_w] = (uint16_t)(o0[src_w - 1] >> 16);
      uint16_t e3_last = (uint16_t)(o1w[src_w - 1] >> 16);
#ifndef SCALE2X_ME_CACHE
      if (small)
         for (x = 0; x < src_w; x++)
            ((uint32_t *)r1)[x] = row1[x];
#endif
      r1[2 * src_w] = e3_last;

#ifndef SCALE2X_ME_CACHE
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
#else
      if (y + 1 == src_h)
      {
         uint16_t *edge = dst + (2 * src_h) * dst_pitch_px;
         uint32_t *eo = (uint32_t *)edge, *l1 = (uint32_t *)r1;
         s2x_claim_row(edge, row_bytes);
         for (x = 0; x < src_w; x++)
            eo[x] = l1[x];
         edge[2 * src_w] = r1[2 * src_w];
      }
      s2x_flush_row(r0, row_bytes);
      s2x_flush_row(r1, row_bytes);
      if (y + 1 == src_h)
         s2x_flush_row((uint16_t *)dst + (2 * src_h) * dst_pitch_px, row_bytes);
#endif
   }
   if (sum_out)
      *sum_out = sum;
}

SCALE2X_ATTR static inline void scale2x_sharp_rgb565(const uint16_t *src,
                                                    unsigned src_w,
                                                    unsigned src_h,
                                                    unsigned src_pitch_px,
                                                    uint16_t *dst,
                                                    unsigned dst_pitch_px)
{
   scale2x_sharp_rgb565_ex(src, src_w, src_h, src_pitch_px,
                          dst, dst_pitch_px, NULL);
}

#endif /* SCALE2X_H */
