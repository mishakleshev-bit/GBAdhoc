/* scale2x.h -- the 2x upscalers shared by the Media Engine, the CPU video
 * path and the host tests.  Header-only, no PSP headers: C and C++.
 *
 * Three kernels, all on the same contract:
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
 * SCALE2X_ATTR lets the includer place the kernels: video_psp.c pins them into
 * its cold tail (so the CPU fallback's code does not crowd the frontend pins),
 * the Media Engine build leaves it empty and lets -O2 decide.
 */
#ifndef SCALE2X_H
#define SCALE2X_H

#include <stdint.h>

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

/* Branchless on Allegrex (subu + max). */
S2X_HOT_INLINE int s2x_abs(int v)
{
   int neg = -v;
   return v > neg ? v : neg;
}

/* Signed min/max: Allegrex max + min, no branches. */
S2X_HOT_INLINE int s2x_clamp(int v, int lo, int hi)
{
   return v < lo ? lo : (v > hi ? hi : v);
}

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
 * ---------------------------------------------------------------------- */
/* One output pixel pair of SCALE2X SHARP: E's 2x2 block, packed as
 * (E0,E1) | (E2,E3) << 32.  D E F come from the caller (the middle of a row
 * slides them); the diagonals are read only in the branch that needs them.
 *
 * Within b != h && d != f, the equalities can pair only OPPOSITE corners:
 * (d==b, h==f) or (d==h, b==f).  The branches below are therefore mutually
 * exclusive and each loads exactly the diagonals its tests read. */
S2X_HOT_INLINE unsigned long long s2x_sharp_px(const uint16_t *rb,
                                               const uint16_t *rh,
                                               unsigned xm, unsigned x,
                                               unsigned xp,
                                               uint16_t d, uint16_t e,
                                               uint16_t f)
{
   uint16_t b = rb[x], h = rh[x];
   uint16_t e0 = e, e1 = e, e2 = e, e3 = e;

   if (b != h && d != f)
   {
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
   return (unsigned long long)e0 | ((unsigned long long)e1 << 16) |
          ((unsigned long long)e2 << 32) | ((unsigned long long)e3 << 48);
}

SCALE2X_ATTR static inline void scale2x_sharp_rgb565(const uint16_t *src,
                                                    unsigned src_w,
                                                    unsigned src_h,
                                                    unsigned src_pitch_px,
                                                    uint16_t *dst,
                                                    unsigned dst_pitch_px)
{
   unsigned x, y;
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
#ifdef SCALE2X_ME_CACHE
      uint32_t *o1w = (uint32_t *)r1;
      unsigned row_bytes = (2 * src_w + 1) * sizeof(uint16_t);
      s2x_claim_row(r0, row_bytes);
      s2x_claim_row(r1, row_bytes);
#else
      uint32_t *o1w = small ? row1 : (uint32_t *)r1;
#endif
      unsigned long long pp;
      uint16_t e1_last = 0, e3_last = 0, d, e;

      /* x = 0: D clamps to E. */
      e = re[0];
      pp = s2x_sharp_px(rb, rh, 0, 0, src_w > 1 ? 1 : 0, e, e,
                        src_w > 1 ? re[1] : e);
      o0[0] = (uint32_t)pp;
      o1w[0] = (uint32_t)(pp >> 32);
      e1_last = (uint16_t)(pp >> 16);
      e3_last = (uint16_t)(pp >> 48);
      if (src_w > 1)
      {
         /* Middle: no bounds checks; D slides from the previous E. */
         d = e;
         for (x = 1; x + 1 < src_w; x++)
         {
            e = re[x];
            pp = s2x_sharp_px(rb, rh, x - 1, x, x + 1, d, e, re[x + 1]);
            o0[x] = (uint32_t)pp;
            o1w[x] = (uint32_t)(pp >> 32);
            d = e;
         }
         /* x = src_w - 1: F clamps to E. */
         x = src_w - 1;
         e = re[x];
         pp = s2x_sharp_px(rb, rh, x - 1, x, x, re[x - 1], e, e);
         o0[x] = (uint32_t)pp;
         o1w[x] = (uint32_t)(pp >> 32);
         e1_last = (uint16_t)(pp >> 16);
         e3_last = (uint16_t)(pp >> 48);
      }
      r0[2 * src_w] = e1_last;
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
/* The crisp colour of one source pixel: E plus a quarter of its Laplacian,
 * per 5-6-5 field.  The one formula the 2x and the 1x writers share. */
S2X_HOT_INLINE unsigned crisp2x_val(uint16_t e, uint16_t b, uint16_t d,
                                    uint16_t f, uint16_t h)
{
   uint32_t rb_sum;
   int g_sum, eb, eg, er, vb, vg, vr;

   /* Flat neighbourhood: nothing to unpack. */
   if (((b ^ e) | (d ^ e) | (f ^ e) | (h ^ e)) == 0)
      return e;
   /* SWAR: the 5-bit fields (B low, R high) sum without carrying into each
    * other (4 * 31 = 124 fits 7 bits), the 6-bit G field in place. */
   rb_sum = (uint32_t)(b & 0xF81Fu) + (uint32_t)(d & 0xF81Fu) +
            (uint32_t)(f & 0xF81Fu) + (uint32_t)(h & 0xF81Fu);
   g_sum  = (int)(((b & 0x07E0u) + (d & 0x07E0u) + (f & 0x07E0u) +
                   (h & 0x07E0u)) >> 5);
   eb = (int)(e & 31u);
   eg = (int)((e >> 5) & 63u);
   er = (int)(e >> 11);
   vb = s2x_clamp(eb + ((4 * eb - (int)(rb_sum & 0x7Fu)) >> 4), 0, 31);
   vg = s2x_clamp(eg + ((4 * eg - g_sum) >> 4), 0, 63);
   vr = s2x_clamp(er + ((4 * er - (int)(rb_sum >> 11)) >> 4), 0, 31);
   return (unsigned)vb | ((unsigned)vg << 5) | ((unsigned)vr << 11);
}

S2X_HOT_INLINE uint32_t crisp2x_px(uint16_t e, uint16_t b, uint16_t d,
                                   uint16_t f, uint16_t h)
{
   unsigned s = crisp2x_val(e, b, d, f, h);
   return (uint32_t)s | ((uint32_t)s << 16);
}

/* CRISP 1x, the hybrid writer: the same crisp colour, at the picture's own
 * size, into a 1x row.  The GE then doubles it nearest and scales it to the
 * screen exactly as sharp bilinear does -- the ME never touches the 2x
 * buffer, because crisp's 2x2 blocks are all one colour anyway.
 *
 * The destination may be the uncached alias (the 0x40000000 bit) or cached
 * main RAM; cached rows are claimed and written back like the 1x write-out
 * in me_render_glue.cc, with the same rule for the row's last, partial cache
 * line: claim only the whole lines, flush every line touched, so the stride
 * padding past the row survives. */
SCALE2X_ATTR static inline void crisp1x_rgb565(const uint16_t *src,
                                               unsigned src_w,
                                               unsigned src_h,
                                               unsigned src_pitch_px,
                                               uint16_t *dst,
                                               unsigned dst_pitch_px,
                                               unsigned *out_sum)
{
   unsigned x, y;

   if (!src || !dst || !src_w || !src_h || !src_pitch_px ||
       dst_pitch_px < src_w || (dst_pitch_px & 1))
      return;

   for (y = 0; y < src_h; y++)
   {
      const uint16_t *rb = src + (y ? y - 1 : 0) * src_pitch_px;
      const uint16_t *re = src + y * src_pitch_px;
      const uint16_t *rh = src + (y + 1 < src_h ? y + 1 : y) * src_pitch_px;
      uint16_t *o = dst + y * dst_pitch_px;
      uint32_t *o32 = (uint32_t *)o;
      unsigned row_bytes = src_w * 2u;
#ifdef SCALE2X_ME_CACHE
      int cached = !((unsigned)dst & 0x40000000u) && !((unsigned)o & 63u) &&
                   !(dst_pitch_px & 31u);
      if (cached)
         s2x_claim_row(o, row_bytes & ~63u);   /* whole lines only */
#endif

      /* Pairs: the row is written as 32-bit words, like the 1x write-out. */
      for (x = 0; x + 1 < src_w; x += 2)
      {
         unsigned xm = x ? x - 1 : 0, xp = x + 1;
         unsigned x2 = x + 1, x2m = x, x2p = x + 2 < src_w ? x + 2 : x2;
         unsigned s0 = crisp2x_val(re[x], rb[x], re[xm], re[xp], rh[x]);
         unsigned s1 = crisp2x_val(re[x2], rb[x2], re[x2m], re[x2p], rh[x2]);
         uint32_t word = s0 | (s1 << 16);
         o32[x >> 1] = word;
         if (out_sum)
            *out_sum += word;
      }
      if (src_w & 1u)
      {
         x = src_w - 1;
         o[x] = (uint16_t)crisp2x_val(re[x], rb[x], re[x ? x - 1 : 0], re[x],
                                     rh[x]);
         if (out_sum)
            *out_sum += o[x];
      }
#ifdef SCALE2X_ME_CACHE
      if (cached)
         s2x_flush_row(o, row_bytes);
#endif
   }
}

SCALE2X_ATTR static inline void crisp2x_rgb565(const uint16_t *src,
                                               unsigned src_w,
                                               unsigned src_h,
                                               unsigned src_pitch_px,
                                               uint16_t *dst,
                                               unsigned dst_pitch_px)
{
   unsigned x, y;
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
#ifdef SCALE2X_ME_CACHE
      uint32_t *o1w = (uint32_t *)r1;
      unsigned row_bytes = (2 * src_w + 1) * sizeof(uint16_t);
      s2x_claim_row(r0, row_bytes);
      s2x_claim_row(r1, row_bytes);
#else
      uint32_t *o1w = small ? row1 : (uint32_t *)r1;
#endif
      uint32_t p_last = 0;
      uint16_t s_last = 0;

      /* x = 0: D clamps to E. */
      p_last = crisp2x_px(re[0], rb[0], re[0],
                          src_w > 1 ? re[1] : re[0], rh[0]);
      o0[0] = p_last;
      o1w[0] = p_last;
      /* Middle: no bounds checks, D E F as sliding values -- one load
       * (re[x + 1]) per pixel. */
      if (src_w > 1)
      {
         uint16_t d = re[0], e = re[1];
         for (x = 1; x + 1 < src_w; x++)
         {
            uint16_t f = re[x + 1];
            p_last = crisp2x_px(e, rb[x], d, f, rh[x]);
            o0[x] = p_last;
            o1w[x] = p_last;
            d = e;
            e = f;
         }
      }
      /* x = src_w - 1: F clamps to E. */
      if (src_w > 1)
      {
         x = src_w - 1;
         p_last = crisp2x_px(re[x], rb[x], re[x - 1], re[x], rh[x]);
         o0[x] = p_last;
         o1w[x] = p_last;
      }
      s_last = (uint16_t)p_last;   /* the last written pair */
      r0[2 * src_w] = s_last;
#ifndef SCALE2X_ME_CACHE
      if (small)
         for (x = 0; x < src_w; x++)
            ((uint32_t *)r1)[x] = row1[x];
#endif
      r1[2 * src_w] = s_last;

#ifndef SCALE2X_ME_CACHE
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
#else
      if (y + 1 == src_h)
      {
         uint16_t *edge = dst + (2 * src_h) * dst_pitch_px;
         uint32_t *eo = (uint32_t *)edge, *l1 = (uint32_t *)r1;
         s2x_claim_row(edge, row_bytes);
         for (x = 0; x < src_w; x++)
            eo[x] = l1[x];
         edge[2 * src_w] = s_last;
      }
      s2x_flush_row(r0, row_bytes);
      s2x_flush_row(r1, row_bytes);
      if (y + 1 == src_h)
         s2x_flush_row((uint16_t *)dst + (2 * src_h) * dst_pitch_px, row_bytes);
#endif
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
S2X_HOT_INLINE unsigned long long raa_ch(int ev, int bv, int b1v, int hv,
                                         int h1v, int dv, int d1v, int fv,
                                         int f1v, int do_v, int do_h,
                                         unsigned sh, unsigned mask)
{
   int m_e = ev < (int)mask - ev ? ev : (int)mask - ev;
   int t16 = 0, s16 = 0, e0, e1, e2, e3;

   /* A zero neighbour distance already forces the limit to 0, and a centre
    * at 0 / max has none: skip the arithmetic, not just the clamp. */
   if (do_v && m_e > 0 && ev != bv && ev != hv)
   {
      int m = m_e, lim, v1 = s2x_abs(ev - bv), v2 = s2x_abs(hv - ev);
      if (v1 < m) m = v1;
      if (v2 < m) m = v2;
      lim = m << 4;
      t16 = s2x_clamp(7 * (hv - bv) - 3 * ((bv - b1v) + (h1v - hv)),
                      -lim, lim);
   }
   if (do_h && m_e > 0 && ev != dv && ev != fv)
   {
      int m = m_e, lim, v1 = s2x_abs(ev - dv), v2 = s2x_abs(fv - ev);
      if (v1 < m) m = v1;
      if (v2 < m) m = v2;
      lim = m << 4;
      s16 = s2x_clamp(7 * (fv - dv) - 3 * ((dv - d1v) + (f1v - fv)),
                      -lim, lim);
   }
   if (t16 == 0 && s16 == 0)
   {
      /* Nothing to correct: the four outputs are the centre. */
      unsigned v = (unsigned)ev << sh;
      unsigned long long q = (unsigned long long)(v | (v << 16));
      return q | (q << 32);
   }
   e0 = s2x_clamp((32 * ev - s16 - t16 + 16) >> 5, 0, (int)mask) << sh;
   e1 = s2x_clamp((32 * ev + s16 - t16 + 16) >> 5, 0, (int)mask) << sh;
   e2 = s2x_clamp((32 * ev - s16 + t16 + 16) >> 5, 0, (int)mask) << sh;
   e3 = s2x_clamp((32 * ev + s16 + t16 + 16) >> 5, 0, (int)mask) << sh;
   return (unsigned long long)((unsigned)e0 | ((unsigned)e1 << 16)) |
          ((unsigned long long)((unsigned)e2 | ((unsigned)e3 << 16)) << 32);
}

/* One output pixel pair of REVERSE-AA: E's 2x2 block, packed as
 * (E0,E1) | (E2,E3) << 32.  D E F (and D1 F1) come from the caller, which
 * slides them along the middle of a row; B1/H1 are read only when the
 * vertical edge exists. */
S2X_HOT_INLINE unsigned long long s2x_raa_px(const uint16_t *rb1,
                                             const uint16_t *rh1,
                                             unsigned x,
                                             uint16_t b, uint16_t h,
                                             uint16_t d, uint16_t e,
                                             uint16_t f,
                                             uint16_t d1, uint16_t f1)
{
   int do_v = b != e && h != e, do_h = d != e && f != e;
   uint16_t b1 = 0, h1 = 0;
   unsigned long long pp;

   if ((!do_v && !do_h) || e == 0x0000u || e == 0xFFFFu)
   {
      unsigned v = e | ((unsigned)e << 16);
      pp = (unsigned long long)v;
      return pp | (pp << 32);
   }
   if (do_v)
   {
      b1 = rb1[x];
      h1 = rh1[x];
   }
   pp  = raa_ch(e & 31, b & 31, b1 & 31, h & 31, h1 & 31, d & 31, d1 & 31,
                f & 31, f1 & 31, do_v, do_h, 0, 31);
   pp |= raa_ch((e >> 5) & 63, (b >> 5) & 63, (b1 >> 5) & 63, (h >> 5) & 63,
                (h1 >> 5) & 63, (d >> 5) & 63, (d1 >> 5) & 63, (f >> 5) & 63,
                (f1 >> 5) & 63, do_v, do_h, 5, 63);
   pp |= raa_ch(e >> 11, b >> 11, b1 >> 11, h >> 11, h1 >> 11, d >> 11,
                d1 >> 11, f >> 11, f1 >> 11, do_v, do_h, 11, 31);
   return pp;
}

SCALE2X_ATTR static inline void reverse_aa2x_rgb565(const uint16_t *src,
                                                    unsigned src_w,
                                                    unsigned src_h,
                                                    unsigned src_pitch_px,
                                                    uint16_t *dst,
                                                    unsigned dst_pitch_px)
{
   unsigned x, y;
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
      /* The cross's outer rows, clamped once per row, not per pixel. */
      const uint16_t *rb1 = src + (y > 1 ? y - 2 : 0) * src_pitch_px;
      const uint16_t *rh1 = src + (y + 2 < src_h ? y + 2 : src_h - 1) *
                            src_pitch_px;
      uint16_t *r0 = dst + (2 * y) * dst_pitch_px;
      uint16_t *r1 = dst + (2 * y + 1) * dst_pitch_px;
      uint32_t *o0 = (uint32_t *)r0;
#ifdef SCALE2X_ME_CACHE
      uint32_t *o1w = (uint32_t *)r1;
      unsigned row_bytes = (2 * src_w + 1) * sizeof(uint16_t);
      s2x_claim_row(r0, row_bytes);
      s2x_claim_row(r1, row_bytes);
#else
      uint32_t *o1w = small ? row1 : (uint32_t *)r1;
#endif
      unsigned long long pp;
      uint16_t e1_last = 0, e3_last = 0;

/* One pixel: the pair, the two writes, the right-edge values.  The values
 * are the caller's -- clamped indices at the row's ends, sliding registers
 * in the middle. */
#define RAA_ROW(XX, D1, D, E, F, F1) do {                                      \
      unsigned x_ = (XX);                                                      \
      pp = s2x_raa_px(rb1, rh1, x_, rb[x_], rh[x_], (D), (E), (F), (D1), (F1)); \
      o0[x_] = (uint32_t)pp;                                                    \
      o1w[x_] = (uint32_t)(pp >> 32);                                           \
      e1_last = (uint16_t)(pp >> 16);                                           \
      e3_last = (uint16_t)(pp >> 48);                                           \
   } while (0)

      if (src_w >= 6)
      {
         /* x = 0, 1: the clamps live only here. */
         for (x = 0; x < 2; x++)
            RAA_ROW(x, re[x > 1 ? x - 2 : 0], re[x ? x - 1 : 0], re[x],
                    re[x + 1], re[x + 2]);
         /* Middle x = 2 .. src_w - 4: no bounds checks, D1 D E F F1 slide
          * (one read, re[x + 3], per pixel). */
         {
            uint16_t d1 = re[0], d = re[1], e = re[2], f = re[3], f1 = re[4];
            for (x = 2; x + 4 <= src_w; x++)
            {
               RAA_ROW(x, d1, d, e, f, f1);
               d1 = d;
               d = e;
               e = f;
               f = f1;
               f1 = re[x + 3];
            }
         }
         /* x = src_w - 3 .. src_w - 1. */
         for (x = src_w - 3; x < src_w; x++)
            RAA_ROW(x, re[x - 2], re[x - 1], re[x], re[x + 1 < src_w ? x + 1 : x],
                    re[x + 2 < src_w ? x + 2 : src_w - 1]);
      }
      else
         for (x = 0; x < src_w; x++)
            RAA_ROW(x, re[x > 1 ? x - 2 : 0], re[x ? x - 1 : 0], re[x],
                    re[x + 1 < src_w ? x + 1 : x],
                    re[x + 2 < src_w ? x + 2 : src_w - 1]);
#undef RAA_ROW

      r0[2 * src_w] = e1_last;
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
            uint32_t *lastr = (uint32_t *)(edge - dst_pitch_px);
            for (x = 0; x < src_w; x++)
               eo[x] = lastr[x];
            edge[2 * src_w] = ((uint16_t *)lastr)[2 * src_w];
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
}

#endif /* SCALE2X_H */
