/* me_fast_bitmap.h -- the Media Engine's fast, bit-exact path for a STATIC
 * bitmap frame (GBA modes 3/4/5), Step 3.1.
 *
 * The ME's ordinary renderer is video.cc: 122 KB of template code for every
 * mode, effect and pixel format, replayed line by line through the ME's
 * 16 KiB I-cache.  For the commonest frame of a bitmap game -- one plain BG2
 * bitmap, no objects, no window, no colour effect, no scaling -- the picture
 * is a straight copy with a palette lookup (mode 4) or a direct-colour
 * conversion (modes 3/5) over a backdrop fill, and this draws it with a few
 * hundred bytes of code.
 *
 * ELIGIBILITY is decided from the capture alone, for the WHOLE frame:
 *
 *   - no mid-frame log: log_n == 0 and no overflow flag;
 *   - DISPCNT identical on all 160 lines, its mode 3, 4 or 5, BG2 on, and
 *     forced blank, OBJ and the three window bits all off;
 *   - BG2CNT's mosaic bit clear on every line;
 *   - BLDCNT == 0 on every line (no colour effect);
 *   - identity affine on every line: BG2PA = BG2PD = 0x100, BG2PB = BG2PC =
 *     0, and the reference exactly (0, y << 8) -- the capture's own per-line
 *     values where it has them (ME_AFFINE_LINES), so a mid-frame reload
 *     falls back, and the line-0 seed otherwise.
 *
 * Everything else returns 0 and the caller runs me_replay_lines() as before,
 * so this can only change the cost of a frame, never its picture.  The one
 * side effect it does not reproduce is order_obj()'s work on the ME's OBJ
 * lists: with OBJ disabled nothing renders or blends them, and the next
 * render re-latches reg[OAM_UPDATED] from its own capture.
 *
 * Header-only and free of PSP calls: tools/test_me_fast_bitmap.c runs it on
 * the host against a model of what video.cc draws for the same frame.
 */
#ifndef ME_FAST_BITMAP_H
#define ME_FAST_BITMAP_H

#include <stdint.h>
/* The colour model video.cc uses for direct-colour pixels (needs u16/u32:
 * common.h provides them in the engine, the host test its own typedefs). */
#include "../../video_color.h"

/* video.h's ME_CAP_IOREGS, and the gba_memory.h REG_* indices read below
 * (the ME deliberately does not include gba_memory.h). */
#define MFB_IOREGS 64
#define MFB_DISPCNT 0x00
#define MFB_BG2CNT  0x06
#define MFB_BG2PA   0x10
#define MFB_BG2PB   0x11
#define MFB_BG2PC   0x12
#define MFB_BG2PD   0x13
#define MFB_BLDCNT  0x28
/* video.h's ME_LOGF_OVERFLOW. */
#define MFB_LOGF_OVERFLOW 1u

#define MFB_PITCH 240
#define MFB_LINES 160

/* Draw the whole frame into `out` (240 x 160, GBA_SCREEN_PITCH rows) when it
 * is the plain static bitmap described above; returns 1 then, 0 (nothing
 * written) otherwise.  `ioregs` is the capture's per-line LCD register file;
 * `affine_seed` is its {BG2X, BG3X, BG2Y, BG3Y} at line 0; `affine_line` its
 * per-line {BG2X, BG3X, BG2Y, BG3Y} (NULL when not captured); `pal` is the
 * converted palette, `vram` the renderer's VRAM copy (96 KiB), `color_mode` /
 * `color_lut` the presentation colour. */
static int mfb_draw(const uint16_t ioregs[][MFB_IOREGS],
                    const int32_t *affine_seed,
                    const int32_t (*affine_line)[4],
                    uint32_t log_n, uint32_t log_flags,
                    uint16_t *out, const uint8_t *vram, const uint16_t *pal,
                    uint32_t color_mode, const uint16_t *color_lut)
{
   uint32_t d0 = ioregs[0][MFB_DISPCNT];
   uint32_t mode = d0 & 7u;
   uint32_t page;
   const uint8_t *src;
   int y, x;

   if (log_n || (log_flags & MFB_LOGF_OVERFLOW))
      return 0;
   if (mode < 3u || mode > 5u)
      return 0;
   if ((d0 & 0x0400u) == 0 || (d0 & (0x0080u | 0x1000u | 0xE000u)) != 0)
      return 0;
   if (affine_seed[0] != 0 || affine_seed[2] != 0)
      return 0;
   /* The whole frame must be one unchanging plain BG2 bitmap.  The BG0/BG1/
    * BG3 enable bits are not checked: in modes 3-5 active_layers masks them
    * out (video.cc), so they cannot reach the output. */
   for (y = 0; y < MFB_LINES; y++)
   {
      if ((uint32_t)ioregs[y][MFB_DISPCNT] != d0 ||
          ioregs[y][MFB_BLDCNT] != 0 ||
          (ioregs[y][MFB_BG2CNT] & 0x40u) != 0 ||
          (uint32_t)ioregs[y][MFB_BG2PA] != 0x0100u ||
          ioregs[y][MFB_BG2PB] != 0 ||
          ioregs[y][MFB_BG2PC] != 0 ||
          (uint32_t)ioregs[y][MFB_BG2PD] != 0x0100u)
         return 0;
      if (affine_line &&
          (affine_line[y][0] != 0 || affine_line[y][2] != (y << 8)))
         return 0;
   }

   /* The renderer: fill_line_background() of every line, then the BLIT
    * bitmap loop of render_scanline_bitmap() (identity transform takes the
    * dx == 256 / dy == 0 arm). */
   page = (mode != 3u && (d0 & 0x10u)) ? 0xA000u : 0u;
   src = vram + page;
   for (y = 0; y < MFB_LINES; y++)
   {
      uint16_t *d = out + y * MFB_PITCH;
      uint16_t bg = pal[0];

      if (mode == 4u)
      {
         /* 8-bit indices: nonzero ones take the palette, 0 keeps the
          * backdrop.  Four indices a word, two pixels a store. */
         const uint8_t *s = src + y * MFB_PITCH;
         for (x = 0; x < MFB_PITCH; x += 4)
         {
            uint32_t p4 = *(const uint32_t *)(s + x);
            uint32_t i0 = p4 & 0xFFu, i1 = (p4 >> 8) & 0xFFu;
            uint32_t i2 = (p4 >> 16) & 0xFFu, i3 = p4 >> 24;
            uint32_t o0 = i0 ? pal[i0] : bg;
            uint32_t o1 = i1 ? pal[i1] : bg;
            uint32_t o2 = i2 ? pal[i2] : bg;
            uint32_t o3 = i3 ? pal[i3] : bg;
            *(uint32_t *)(d + x)     = o0 | (o1 << 16);
            *(uint32_t *)(d + x + 2) = o2 | (o3 << 16);
         }
      }
      else if (mode == 3u || y < 128)
      {
         /* Direct 15-bit colour, every covered pixel written; mode 5 is
          * 160 x 128, so the right and bottom margins keep the backdrop. */
         int w = mode == 3u ? MFB_PITCH : 160;
         const uint16_t *s = (const uint16_t *)src + y * w;
         for (x = 0; x < w; x += 2)
         {
            uint32_t p2 = *(const uint32_t *)(s + x);
            uint32_t c0 = vcol_raw(p2 & 0xFFFFu, color_mode, color_lut);
            uint32_t c1 = vcol_raw(p2 >> 16, color_mode, color_lut);
            *(uint32_t *)(d + x) = c0 | (c1 << 16);
         }
         for (; x < MFB_PITCH; x++)
            d[x] = bg;
      }
      else
      {
         for (x = 0; x < MFB_PITCH; x++)
            d[x] = bg;
      }
   }
   return 1;
}

#endif /* ME_FAST_BITMAP_H */
