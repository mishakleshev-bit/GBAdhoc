/* ge_ppu.h -- the GBA PPU on the PSP's GE: the frame's PLAN, in pure C.
 * Steps 3.4, 4.1, 4.2a.
 *
 * The GE (the PSP's GPU) can draw a GBA frame far faster than the Media
 * Engine can run video.cc on it: a Mode 4 bitmap is one 256-colour texture,
 * Modes 3 and 5 are one direct-colour texture, Mode 0 is a handful of tile
 * quads, the sprites are a few dozen small textured quads, and a mid-frame
 * palette write is a new CLUT before the next band.  This header holds
 * everything that decides WHETHER it can -- and how the frame is split --
 * with no PSP call in it, so tools/test_ge_ppu.c runs every rule on the host.
 *
 * The contract is the same as the ME fast path's (me_fast_bitmap.h): the
 * check reads the capture the ME renderer already consumes (per-line LCD
 * registers, affine seed and per-line reference, the mid-frame log) plus the
 * line-160 graphics memory, and returns a BIT MASK of reasons to refuse.
 * 0 means "the GE can draw this frame"; anything else is reported in
 * perf_log.csv as ge_why, so a frame that unexpectedly falls back says why.
 *
 * ELIGIBLE FRAME (all 160 lines):
 *   - DISPCNT: one mode throughout -- 3, 4 or 5 (bitmap) or 0 (tiles) --
 *     the mode's layers on, forced blank off and the three window bits off,
 *     and the page (Modes 4/5), OBJ-enable and OBJ 1D/2D bits the same on
 *     every line;
 *   - bitmap modes: BG2 on, BG2CNT mosaic off, identity affine (BG2PA/PD =
 *     0x100, PB/PC = 0, the reference exactly (0, y << 8));
 *   - BLDCNT's effect mode 0 (none).  A semi-transparent OBJ is still
 *     supported when the layers below it are all in its second target;
 *   - the mid-frame log has not overflowed.  Palette writes are SUPPORTED:
 *     they split the frame into bands.  VRAM writes are ignored while they
 *     touch a hidden bitmap page (or a BG region below the screen) and
 *     refused when they touch a visible one (or OBJ VRAM with OBJ on); OAM
 *     writes are refused with OBJ on;
 *   - every VISIBLE OBJ is drawable: regular or affine (incl. double-size),
 *     no OBJ window, 4 or 8 bpp, any hardware size, flipped or not, 1D or 2D
 *     mapping, normal or semi-transparent.  OBJ mosaic is refused only when
 *     REG_MOSAIC's OBJ size is nonzero (video.cc ignores size 0 too).
 *
 * MODE 0 (Step 4.2a): the four text BG layers.  The enable mask, OBJ enable
 * and 1D/2D bit, and every enabled BG's control word (priority, char and map
 * base, size, bpp) hold over the frame; mosaic is off.  HOFS/VOFS are NOT
 * required to hold: a change starts a new band (ge_ppu_mode0_bands), up to
 * GE_PPU_MODE0_MAX_BANDS bands, so a per-line raster effect falls back.  The
 * map walk (ge_ppu_bg_band) is the GBA's 32x32 screenblock layout for all four
 * map sizes; VRAM writes to any byte a visible BG can fetch force a fallback.
 *
 * AFFINE LAYERS (Step 4.3b): Mode 1's BG2 and Mode 2's BG2/BG3, and BG2 of the
 * bitmap modes, may use any constant 8.8 matrix; the 24.8 reference is read
 * per line from the capture (or stepped from the seed).  ge_ppu_aff_poly
 * turns one band or line into a clipped triangle fan whose linear texture
 * interpolation lands exactly on the GBA's integer source pixels.  Textured
 * affine maps are materialised at 128x128 or 256x256; larger ones fall back.
 *
 * The palette bands: the log carries, for every palette write, the value
 * BEFORE it (old_v, the line-0 side) and from its line on (new_v).  Undoing
 * the log over the line-160 palette recovers line 0's, exactly as video.cc's
 * ml_undo does; redoing it line by line gives each band its palette.
 */
#ifndef GE_PPU_H
#define GE_PPU_H

#ifndef GE_PPU_ATTR
#define GE_PPU_ATTR static inline
#define GE_PPU_COMPACT static inline
#endif
#ifndef GE_PPU_HOT
#define GE_PPU_HOT inline
#endif

#include <stddef.h>
#include <stdint.h>

#define GE_PPU_IOREGS 64
#define GE_PPU_LINES  160
#define GE_PPU_PITCH  240

/* gba_memory.h's REG_* indices (the GBA register block video.cc reads). */
#define GE_REG_DISPCNT 0x00
#define GE_REG_BG0CNT  0x04
#define GE_REG_BG1CNT  0x05
#define GE_REG_BG2CNT  0x06
#define GE_REG_BG3CNT  0x07
#define GE_REG_BG0HOFS 0x08
#define GE_REG_BG0VOFS 0x09
#define GE_REG_BG1HOFS 0x0A
#define GE_REG_BG1VOFS 0x0B
#define GE_REG_BG2HOFS 0x0C
#define GE_REG_BG2VOFS 0x0D
#define GE_REG_BG3HOFS 0x0E
#define GE_REG_BG3VOFS 0x0F
#define GE_REG_BG2PA   0x10
#define GE_REG_BG2PB   0x11
#define GE_REG_BG2PC   0x12
#define GE_REG_BG2PD   0x13
#define GE_REG_BG2X_L  0x14
#define GE_REG_BG2X_H  0x15
#define GE_REG_BG2Y_L  0x16
#define GE_REG_BG2Y_H  0x17
#define GE_REG_BG3PA   0x18
#define GE_REG_BG3PB   0x19
#define GE_REG_BG3PC   0x1A
#define GE_REG_BG3PD   0x1B
#define GE_REG_BG3X_L  0x1C
#define GE_REG_BG3X_H  0x1D
#define GE_REG_BG3Y_L  0x1E
#define GE_REG_BG3Y_H  0x1F
#define GE_REG_WIN0H   0x20
#define GE_REG_WIN1H   0x21
#define GE_REG_WIN0V   0x22
#define GE_REG_WIN1V   0x23
#define GE_REG_WININ   0x24
#define GE_REG_WINOUT  0x25
#define GE_REG_MOSAIC  0x26
#define GE_REG_BLDCNT  0x28
#define GE_REG_BLDALPHA 0x29
#define GE_REG_BLDY    0x2A

/* video.h's ME_LOGF_OVERFLOW and ME_LOG_* regions. */
#define GE_LOGF_OVERFLOW 1u
#define GE_LOG_PAL       0
#define GE_LOG_OAM       1
#define GE_LOG_VRAM      2
#define GE_LOG_OAMREP    3

/* One mid-frame log entry.  LAYOUT-COMPATIBLE with video.h's me_log_entry
 * (tag, old_v, new_v); the caller asserts the sizes where it casts. */
typedef struct ge_ppu_log_entry
{
   uint32_t tag;     /* line (bits 0-7) | region << 8 | index << 10 */
   uint32_t old_v;
   uint32_t new_v;
} ge_ppu_log_entry;

static inline uint32_t ge_ppu_log_line(const ge_ppu_log_entry *e)
{
   return e->tag & 0xFFu;
}
static inline uint32_t ge_ppu_log_region(const ge_ppu_log_entry *e)
{
   return (e->tag >> 8) & 3u;
}
static inline uint32_t ge_ppu_log_index(const ge_ppu_log_entry *e)
{
   return e->tag >> 10;
}

/* ge_why: why the frame was refused (OR of these; 0 = the GE drew it). */
#define GE_WHY_LOG     0x0001u  /* log overflowed, or unusable without one   */
#define GE_WHY_MODE    0x0002u  /* not Mode 4, or the page bit changes       */
#define GE_WHY_BG2     0x0004u  /* BG2 off                                   */
#define GE_WHY_WIN     0x0008u  /* WIN0 / WIN1 / OBJ window                  */
#define GE_WHY_BLANK   0x0010u  /* forced blank                              */
#define GE_WHY_MOSAIC  0x0020u  /* BG2 mosaic                                */
#define GE_WHY_AFFINE  0x0040u  /* BG2 matrix not identity, or a shift       */
#define GE_WHY_BLD     0x0080u  /* an effect on the bitmap, or a bad ST mix   */
#define GE_WHY_VRAMLOG 0x0100u  /* mid-frame write to the visible page / OBJ  */
#define GE_WHY_OAMLOG  0x0200u  /* mid-frame OAM write with OBJ on           */
#define GE_WHY_OBJ     0x0400u  /* OBJ window, or active OBJ mosaic          */
#define GE_WHY_OBJ_SCRATCH 0x0800u /* no room for the OBJ picture in scratch */
#define GE_WHY_OBJ_DISPCNT 0x1000u /* OBJ enable or 1D/2D mapping changed    */
#define GE_WHY_BG_CNT  0x2000u  /* Mode 0: a BG's control word or the enable
                                  mask changed mid-frame                  */
#define GE_WHY_BANDS   0x4000u  /* Mode 0: more scroll/palette bands than the cap */
#define GE_WHY_ATLAS   0x8000u  /* Mode 0: the tile atlas has no room      */

/* The band split: band i covers [y0[i], y0[i + 1]) (the last one ends at
 * GE_PPU_LINES); k0[i] is the log cursor at its start -- the entries of
 * y0[i] already applied.  Band 0 always starts at line 0. */
#define GE_PPU_MAX_BANDS (GE_PPU_LINES + 1)
typedef struct ge_ppu_bands
{
   int      n;
   uint16_t y0[GE_PPU_MAX_BANDS];
   uint32_t k0[GE_PPU_MAX_BANDS];
} ge_ppu_bands;

/* A visible sprite, as the renderer needs it (the check filters them). */
typedef struct ge_ppu_obj
{
   int16_t  x, y;     /* screen position: X 9-bit wrapped, Y 8-bit wrapped */
   uint8_t  w, h;     /* hardware size, 8..64 (the base size for affine)  */
   uint8_t  prio;     /* 0 (front) .. 3                                 */
   uint8_t  st;       /* semi-transparent OBJ (attr0 mode 1)             */
   uint8_t  bpp;      /* 4 or 8                                         */
   uint8_t  flip;     /* 1 = X, 2 = Y (always 0 for affine)              */
   uint8_t  bank;     /* 4 bpp palette bank                             */
   uint8_t  affine;   /* 0 regular, 1 affine, 2 affine double-size       */
   uint8_t  aff_param;/* affine parameter set (attr1 bits 9-13)          */
   uint8_t  oam;      /* OAM entry number                               */
   uint16_t tile;     /* attr2 tile number, masked for bpp / mapping    */
   int16_t aff_dx, aff_dmx, aff_dy, aff_dmy;
   /* Where the clipped regular sprite or the affine base image is packed. */
   uint16_t tex_x, tex_y;
   uint8_t  vis_w, vis_h;
} ge_ppu_obj;

/* Step 4.3a: one disjoint window segment -- a rectangle of the screen and the
 * 6-bit GBA enable mask it draws with (bits 0-3 BG0-3, 4 OBJ, 5 SFX). */
#define GE_PPU_WIN_RECTS 16
typedef struct ge_ppu_win_rect
{
   uint8_t x0, y0, x1, y1;
   uint8_t mask;
} ge_ppu_win_rect;

/* Step 4.3a: the frame's colour effect, decided to be drawable exactly.
 * mode is BLDCNT's 0 none / 1 alpha / 2 white / 3 black; apply says the GE
 * has something to do (blend a 1st target, or fade); fade says draw the
 * white/black quad over every SFX rect.  t1/t2 are BLDCNT's 1st and 2nd
 * target masks; eva/evb/evy are clamped to 0..16. */
typedef struct ge_ppu_bld
{
   uint8_t mode, apply, fade;
   uint8_t eva, evb, evy;
   uint8_t t1, t2;
} ge_ppu_bld;

typedef struct ge_ppu_plan
{
   ge_ppu_bands bands;
   uint16_t     pal0[512];   /* the palette line 0 draws with            */
   uint8_t      mode;       /* 0, 1, 2, 3, 4 or 5                        */
   int          bg2_prio;   /* BG2CNT & 3                              */
   int          obj_1d;     /* DISPCNT & 0x40                          */
   int          obj_on;     /* DISPCNT & 0x1000                        */
   int          obj_pal_varies; /* OBJ half of the palette changes mid-frame */
   int          pal0_moves;  /* the backdrop colour changes mid-frame    */
   int          st_obj;     /* some semi-transparent OBJ               */
   int          st_blend;   /* ST OBJs really blend (their below layer
                               is a 2nd target)                        */
   uint32_t     bldc;       /* first blend refusal: line << 16 | BLDCNT */
   int          nobj;
   ge_ppu_obj   obj[128];
   /* Step 4.3a: windows (WIN0/WIN1, OBJWIN still refused) and the effect. */
   ge_ppu_bld   bld;
   /* Step 4.3b: affine layers.  aff_mask names the BGs drawn affine (bits
    * 2/3); aff_size/aff_wrap are BG2's and BG3's map size (0..3) and wrap
    * bit; bm_affine says a bitmap mode's BG2 is not the identity. */
   uint8_t      aff_mask;
   uint8_t      aff_size[2];
   uint8_t      aff_wrap[2];
   uint8_t      bm_affine;
   /* Mode 0 (Step 4.2a): the four text BG layers, constant over the frame. */
   uint8_t      bg_mask;       /* DISPCNT & 0x0F00 >> 8                 */
   uint8_t      bg_prio[4];
   uint8_t      bg_char_base[4];   /* 0..3, x 0x4000                    */
   uint8_t      bg_screen_base[4]; /* 0..31, x 0x800                    */
   uint8_t      bg_screen_size[4]; /* 0..3 (256x256 .. 512x512)          */
   uint8_t      bg_is8bpp[4];
} ge_ppu_plan;

typedef struct ge_ppu_input
{
   const uint16_t (*ioregs)[GE_PPU_IOREGS];
   const int32_t  *affine_seed;      /* {BG2X, BG3X, BG2Y, BG3Y} at line 0     */
   const int32_t  (*affine_line)[4]; /* per-line reference, or NULL           */
   const ge_ppu_log_entry *log;
   uint32_t log_n;
   uint32_t log_flags;
   const uint16_t *palette;          /* the converted palette at line 160     */
   const uint16_t *oam;             /* 512 halfwords                         */
} ge_ppu_input;

/* The log is ordered by line. Undo it to recover the line-0 palette, then
 * find each band and its cursor after all writes on the starting line. */
GE_PPU_COMPACT void ge_ppu_pal_plan(const ge_ppu_log_entry *log, uint32_t n,
                                   const uint16_t *end_pal,
                                   ge_ppu_bands *b, uint16_t pal0[512])
{
   uint32_t k = 0, i;
   int nb = 1;

   __builtin_memcpy(pal0, end_pal, 512 * sizeof(*pal0));
   for (i = n; i-- > 0; )
      if (ge_ppu_log_region(&log[i]) == GE_LOG_PAL && ge_ppu_log_index(&log[i]) < 512)
         pal0[ge_ppu_log_index(&log[i])] = (uint16_t)log[i].old_v;
   b->y0[0] = 0;
   b->k0[0] = 0;
   while (k < n)
   {
      unsigned line = ge_ppu_log_line(&log[k]);
      int hit = 0;
      if (line >= GE_PPU_LINES)
         break;
      do
      {
         unsigned idx = ge_ppu_log_index(&log[k]);
         if (ge_ppu_log_region(&log[k]) == GE_LOG_PAL && idx < 512)
         {
            if (!line)
               pal0[idx] = (uint16_t)log[k].new_v;
            hit = 1;
         }
         k++;
      } while (k < n && ge_ppu_log_line(&log[k]) == line);
      if (!line)
         b->k0[0] = k;
      else if (hit)
      {
         b->y0[nb] = (uint16_t)line;
         b->k0[nb++] = k;
      }
   }
   b->n = nb;
}

/* The GBA's OBJ size table: [shape][size] = width, height. */
static const uint8_t ge_ppu_obj_dims[3][4][2] = {
   { { 8, 8 }, { 16, 16 }, { 32, 32 }, { 64, 64 } },   /* square */
   { { 16, 8 }, { 32, 8 }, { 32, 16 }, { 64, 32 } },   /* wide   */
   { { 8, 16 }, { 8, 32 }, { 16, 32 }, { 32, 64 } },   /* tall   */
};

/* Parse OAM entry i.  Returns 1 and fills *o for a drawable visible sprite,
 * 0 for one that cannot reach the screen (disabled, prohibited, offscreen,
 * unusable tile in bitmap mode), or -1 when it is visible but uses something
 * this path does not draw (the mask in *why says which).  `obj_mosaic` is
 * nonzero when REG_MOSAIC gives OBJ mosaic a size (video.cc ignores 0).
 * `bitmap_mode` is true in Modes 3-5, where only OBJ tiles 512+ exist. */
static inline int ge_ppu_obj_parse(const uint16_t *oam, int i, int obj_1d,
                                   uint16_t dispcnt, int obj_mosaic,
                                   int bitmap_mode, ge_ppu_obj *o, uint32_t *why)
{
   uint16_t a0 = oam[i * 4 + 0];
   uint16_t a1 = oam[i * 4 + 1];
   uint16_t a2 = oam[i * 4 + 2];
   int shape, size, mode, x, y, w, h, scr_w, scr_h, dbl;

   if ((a0 & 0x0300u) == 0x0200u)
      return 0;                            /* bit 9: regular OBJ disabled */
   shape = a0 >> 14;
   if (shape == 3)
      return 0;                            /* prohibited shape */
   mode = (a0 >> 10) & 3;
   if (mode == 3)
      return 0;                            /* prohibited mode */
   /* In bitmap modes only OBJ tiles 512+ exist (video.cc order_obj). */
   if (bitmap_mode && (dispcnt & 0x1000u) && !(a2 & 0x200u))
      return 0;
   size = a1 >> 14;
   w = ge_ppu_obj_dims[shape][size][0];
   h = ge_ppu_obj_dims[shape][size][1];
   dbl = (a0 & 0x0100u) && (a0 & 0x0200u);  /* affine double-size */
   scr_w = dbl ? w * 2 : w;
   scr_h = dbl ? h * 2 : h;
   /* X is 9-bit and Y 8-bit: values past the screen wrap to negative.  For X
    * 240..255 both readings are fully offscreen, so the 9-bit subtraction the
    * hardware does is what this keeps. */
   x = a1 & 0x1FF;
   if (x >= GE_PPU_PITCH)
      x -= 512;
   y = a0 & 0xFF;
   if (y >= GE_PPU_LINES)
      y -= 256;
   if (x + scr_w <= 0 || x >= GE_PPU_PITCH ||
       y + scr_h <= 0 || y >= GE_PPU_LINES)
      return 0;                            /* not visible */
   if (((a0 >> 10) & 3) == 2)
   {
      *why |= GE_WHY_OBJ;                  /* OBJ window */
      return -1;
   }
   if ((a0 & 0x1000u) && obj_mosaic)
   {
      *why |= GE_WHY_OBJ;                  /* mosaic that would change pixels */
      return -1;
   }
   o->x = (int16_t)x;
   o->y = (int16_t)y;
   o->w = (uint8_t)w;
   o->h = (uint8_t)h;
   o->prio = (uint8_t)((a2 >> 10) & 3);
   o->st = (uint8_t)(mode == 1);
   o->bpp = (uint8_t)((a0 & 0x2000u) ? 8 : 4);
   o->bank = (uint8_t)((a2 >> 12) & 0xF);
   o->oam = (uint8_t)i;
   o->tile = (uint16_t)(a2 & ((o->bpp == 8 && !obj_1d) ? 0x3FEu : 0x3FFu));
   if (a0 & 0x0100u)
   {
      o->affine = (uint8_t)(dbl ? 2 : 1);
      o->aff_param = (uint8_t)((a1 >> 9) & 0x1F);
      o->aff_dx  = (int16_t)oam[o->aff_param * 16 + 3];
      o->aff_dmx = (int16_t)oam[o->aff_param * 16 + 7];
      o->aff_dy  = (int16_t)oam[o->aff_param * 16 + 11];
      o->aff_dmy = (int16_t)oam[o->aff_param * 16 + 15];
      o->flip = 0;
   }
   else
   {
      o->affine = 0;
      o->aff_param = 0;
      o->flip = (uint8_t)(((a1 & 0x1000u) ? 1 : 0) | ((a1 & 0x2000u) ? 2 : 0));
   }
   o->tex_x = o->tex_y = 0;
   o->vis_w = o->vis_h = 0;
   return 1;
}

/* The visible rectangle of a sprite on the 240x160 screen (an affine
 * double-size sprite covers twice its base size). */
GE_PPU_COMPACT int ge_ppu_obj_rect(const ge_ppu_obj *o,
                                   int *x0, int *y0, int *x1, int *y1)
{
   int w = (o->affine == 2) ? o->w * 2 : o->w;
   int h = (o->affine == 2) ? o->h * 2 : o->h;
   *x0 = o->x < 0 ? 0 : o->x;
   *y0 = o->y < 0 ? 0 : o->y;
   *x1 = o->x + w > GE_PPU_PITCH ? GE_PPU_PITCH : o->x + w;
   *y1 = o->y + h > GE_PPU_LINES ? GE_PPU_LINES : o->y + h;
   return *x1 > *x0 && *y1 > *y0;
}

/* Source pixel (inside the unclipped sprite, before clipping) that screen
 * pixel (sx, sy) shows, honours the flips. */
static inline void ge_ppu_obj_src(const ge_ppu_obj *o, int sx, int sy,
                                   int *ux, int *uy)
{
   int dx = sx - o->x, dy = sy - o->y;
   *ux = (o->flip & 1) ? o->w - 1 - dx : dx;
   *uy = (o->flip & 2) ? o->h - 1 - dy : dy;
}

/* The palette index (already remapped for the shared OBJ CLUT: 0 stays
 * transparent, a 4 bpp pixel p of bank B is B*16+p) of sprite pixel ux, uy.
 * The address arithmetic is video.cc render_sprite's: tile numbers are
 * 32-byte units, a 1D row is (w/8) tiles of the sprite's own bpp, a 2D row is
 * 1024 bytes, and OBJ VRAM wraps at 32 KiB. */
static inline uint32_t ge_ppu_obj_index(const uint8_t *vram,
                                        const ge_ppu_obj *o, int ux, int uy,
                                        int obj_1d)
{
   uint32_t tile_bsize = o->bpp == 8 ? 64u : 32u;
   uint32_t pitch = obj_1d ? (uint32_t)(o->w >> 3) * tile_bsize : 1024u;
   uint32_t off = (uint32_t)o->tile * 32u +
                  (uint32_t)(uy >> 3) * pitch +
                  (uint32_t)(ux >> 3) * tile_bsize +
                  (uint32_t)(uy & 7) * (o->bpp == 8 ? 8u : 4u) +
                  (uint32_t)((ux & 7) >> (o->bpp == 8 ? 0 : 1));
   uint8_t byte = vram[0x10000u + (off & 0x7FFFu)];
   uint32_t idx = o->bpp == 8 ? byte
                              : (uint32_t)(byte >> (((ux & 1) ? 1 : 0) * 4)) & 0xFu;
   if (o->bpp == 4)
      idx = idx ? (uint32_t)o->bank * 16u + idx : 0u;
   return idx;
}

/* The OAM matrix maps screen deltas to 8.8 source coordinates. Invert it
 * for the GE strip (TL, TR, BL, BR). The GBA samples at integer screen
 * coordinates, so put its origin at the GE's half-integer pixel centre. */
GE_PPU_COMPACT __attribute__((unused))
int ge_ppu_affine_corners(const ge_ppu_obj *o, float xy[4][2])
{
   int64_t det = (int64_t)o->aff_dx * o->aff_dmy -
                 (int64_t)o->aff_dmx * o->aff_dy;
   float scale, cx, cy;
   int i;

   if (!det)
      return 0;
   scale = 256.0f / (float)det;
   cx = o->x + (o->affine == 2 ? o->w : o->w / 2) + 0.5f;
   cy = o->y + (o->affine == 2 ? o->h : o->h / 2) + 0.5f;
   /* GE triangles include left/top edges. On a reversed axis shift the
    * strip by one subpixel, so it covers source 0 and the far edge does
    * not read the next texture in the atlas. */
   if ((!o->aff_dmx && !o->aff_dy) || (!o->aff_dx && !o->aff_dmy))
   {
      if ((o->aff_dx | o->aff_dy) < 0)
         cx += 0.0625f;
      if ((o->aff_dmx | o->aff_dmy) < 0)
         cy += 0.0625f;
   }
   for (i = 0; i < 4; i++)
   {
      int u = (i & 1) ? o->w / 2 : -o->w / 2;
      int v = (i & 2) ? o->h / 2 : -o->h / 2;
      xy[i][0] = cx + (o->aff_dmy * u - o->aff_dmx * v) * scale;
      xy[i][1] = cy + (o->aff_dx * v - o->aff_dy * u) * scale;
   }
   return 1;
}

/* Full tile rows start at a word-aligned scratch offset on PSP. */
#ifdef __PSP__
#define GE_PPU_ROW_ALIGNED(ptr) __builtin_assume_aligned(ptr, 4)
#else
#define GE_PPU_ROW_ALIGNED(ptr) (ptr)
#endif

static inline __attribute__((always_inline)) uint32_t ge_ppu_row_word(uint32_t bits)
{
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
   return __builtin_bswap32(bits);
#else
   return bits;
#endif
}

static inline __attribute__((always_inline)) uint32_t
ge_ppu_pack4(uint32_t bits, const uint8_t lut[16])
{
   return (uint32_t)lut[bits & 15] |
          ((uint32_t)lut[(bits >> 4) & 15] << 8) |
          ((uint32_t)lut[(bits >> 8) & 15] << 16) |
          ((uint32_t)lut[(bits >> 12) & 15] << 24);
}

static inline __attribute__((always_inline)) void
ge_ppu_store4(uint8_t *dst, uint32_t bits, const uint8_t lut[16])
{
   uint32_t lo = ge_ppu_row_word(ge_ppu_pack4(bits, lut));
   uint32_t hi = ge_ppu_row_word(ge_ppu_pack4(bits >> 16, lut));
   dst = GE_PPU_ROW_ALIGNED(dst);
   __builtin_memcpy(dst, &lo, 4);
   __builtin_memcpy(dst + 4, &hi, 4);
}

typedef void (*ge_ppu_tiles_fn)(const uint8_t *, unsigned, uint8_t *, int,
                                const uint8_t *);

/* Keep only the full tile walk in the four specialized loops. */
#define GE_PPU_TILES(NAME, IS8, HFLIP)                                       \
   static GE_PPU_HOT void NAME(const uint8_t *vram, unsigned off,            \
                               uint8_t *dst, int tiles, const uint8_t *lut) \
   {                                                                         \
      do                                                                     \
      {                                                                      \
         const uint8_t *src = GE_PPU_ROW_ALIGNED(vram + (off & 0x7FFFu));    \
         if (!(IS8))                                                         \
         {                                                                   \
            uint32_t bits;                                                   \
            __builtin_memcpy(&bits, src, 4);                                 \
            bits = ge_ppu_row_word(bits);                                    \
            if (HFLIP)                                                       \
            {                                                                \
               bits = __builtin_bswap32(bits);                               \
               bits = ((bits & 0x0F0F0F0Fu) << 4) |                          \
                      ((bits & 0xF0F0F0F0u) >> 4);                           \
            }                                                                \
            ge_ppu_store4(dst, bits, lut);                                   \
         }                                                                   \
         else if (HFLIP)                                                     \
         {                                                                   \
            uint32_t lo, hi;                                                 \
            __builtin_memcpy(&lo, src + 4, 4);                               \
            __builtin_memcpy(&hi, src, 4);                                   \
            lo = __builtin_bswap32(lo);                                      \
            hi = __builtin_bswap32(hi);                                      \
            __builtin_memcpy(GE_PPU_ROW_ALIGNED(dst), &lo, 4);               \
            __builtin_memcpy(GE_PPU_ROW_ALIGNED(dst + 4), &hi, 4);           \
         }                                                                   \
         else                                                                \
            __builtin_memcpy(GE_PPU_ROW_ALIGNED(dst), src, 8);               \
         dst += 8;                                                           \
         off += ((HFLIP) ? -1 : 1) * ((IS8) ? 64 : 32);                      \
      } while (--tiles);                                                     \
   }

GE_PPU_TILES(ge_ppu_tiles4, 0, 0)
GE_PPU_TILES(ge_ppu_tiles4_flip, 0, 1)
GE_PPU_TILES(ge_ppu_tiles8, 1, 0)
GE_PPU_TILES(ge_ppu_tiles8_flip, 1, 1)
#undef GE_PPU_TILES

/* Decode the visible regular rectangle or the full affine base into T8. */
static GE_PPU_HOT int ge_ppu_decode_objs(ge_ppu_plan *p, const uint8_t *vram,
                                     uint8_t *scratch, int sw, int sh,
                                     int *out_used_h)
{
   int i, x = 0, y = 0, rh = 0, last_bank = -1;
   uint8_t lut[16] = {0};

   for (i = 0; i < p->nobj; i++)
   {
      ge_ppu_obj *o = &p->obj[i];
      int x0, y0, x1, y1;
      int is8 = o->bpp == 8, hflip = o->flip & 1, vflip = o->flip & 2;
      unsigned row_bytes = is8 ? 8u : 4u;
      unsigned tile_bytes = row_bytes * 8;
      unsigned pitch = p->obj_1d ? (o->w / 8) * tile_bytes : 1024u;
      unsigned base = o->tile * 32u;

      if (o->affine)
      {
         x0 = y0 = 0;
         x1 = o->w;
         y1 = o->h;
      }
      else
      {
         if (!ge_ppu_obj_rect(o, &x0, &y0, &x1, &y1))
            return -1;
         x0 -= o->x;
         x1 -= o->x;
         y0 -= o->y;
         y1 -= o->y;
      }
      o->vis_w = (uint8_t)(x1 - x0);
      o->vis_h = (uint8_t)(y1 - y0);
      /* Align the destination of each full tile row, including after a
       * partial tile at the sprite's left edge. */
      x += (x0 - x) & 3;
      if (x + o->vis_w > sw)
      {
         x = x0 & 3;
         y += rh;
         rh = 0;
      }
      if (x + o->vis_w > sw || y + o->vis_h > sh)
         return -1;
      o->tex_x = (uint16_t)x;
      o->tex_y = (uint16_t)y;
      if (!is8 && o->bank != last_bank)
      {
         int c;
         last_bank = o->bank;
         for (c = 1; c < 16; c++)
            lut[c] = (uint8_t)(last_bank * 16 + c);
      }
      {
         ge_ppu_tiles_fn decode = is8 ? (hflip ? ge_ppu_tiles8_flip : ge_ppu_tiles8)
                                      : (hflip ? ge_ppu_tiles4_flip : ge_ppu_tiles4);
         int first = x0 & 7;
         int clipped = (x0 | x1) & 7;
         int tiles = (x1 + 7) / 8 - x0 / 8;
         int ystep = vflip ? -1 : 1;
         unsigned uy = vflip ? o->h - 1 - y0 : y0;
         unsigned tile = (hflip ? (o->w - 1 - x0) / 8 : x0 / 8) * tile_bytes;
         const uint8_t *obj_vram = vram + 0x10000u;
         size_t dst_off = (size_t)y * sw + x;
         uint32_t row_buf[64 / sizeof(uint32_t)];
         int rows = y1 - y0;

         /* Partial tiles use a word-aligned row buffer to keep the atlas
          * writes within the visible rectangle. */
         do
         {
            unsigned off = base + (uy / 8) * pitch + (uy & 7) * row_bytes + tile;
            uint8_t *dst = scratch + dst_off;
            decode(obj_vram, off, clipped ? (uint8_t *)row_buf : dst, tiles, lut);
            if (clipped)
               __builtin_memcpy(dst, (const uint8_t *)row_buf + first, o->vis_w);
            dst_off += sw;
            uy += ystep;
         } while (--rows);
      }
      x += o->vis_w;
      if (o->vis_h > rh)
         rh = o->vis_h;
   }
   if (out_used_h)
      *out_used_h = y + rh;
   return 0;
}


/* The visible bitmap page (Modes 3, 4 and 5; Mode 3 has no page bit). */
static inline uint32_t ge_ppu_bitmap_page(uint32_t mode, const uint16_t *r0)
{
   return (mode != 3u && (r0[GE_REG_DISPCNT] & 0x0010u)) ? 0xA000u : 0u;
}

/* The bitmap's extent: Mode 3 is 240x160 15-bit, Mode 4 240x160 8-bit,
 * Mode 5 160x128 15-bit. */
static inline uint32_t ge_ppu_bitmap_bytes(uint32_t mode)
{
   return mode == 3u ? 0x12C00u : (mode == 5u ? 0xA000u : 0x9600u);
}

/* Is VRAM byte b inside [base, base + bytes)?  The GBA's VRAM is 96 KiB and
 * a range that runs past it wraps, as the PPU's address arithmetic does. */
static inline int ge_ppu_vram_range(uint32_t b, uint32_t base, uint32_t bytes)
{
   if (b >= base && b - base < bytes)
      return 1;
   return base + bytes > 0x18000u && b + 0x18000u - base < bytes;
}

/* ---- Mode 0 (Step 4.2a): four scrolling text BG layers -------------------
 *
 * Everything below is pure C over the capture: which tile of which map block
 * covers a band, the entry's flip and bank, the 64 KiB BG area's wrap, the
 * layer order, and how many bands a frame's HOFS/VOFS writes may split it
 * into.  video_psp.c turns those tiles into GE sprites; test_ge_ppu.c
 * rasterizes them and compares against video.cc's own rules.
 */
#define GE_PPU_MODE0_MAX_BANDS 16
#define GE_PPU_AFF_MAX_BANDS   2   /* Mode 1/2: stay on ME for >2-band splits */
#define GE_PPU_TILE_MAX 704      /* a 160-line band: 32 columns x 21 rows + 1 */
#define GE_PPU_OBJ_LAYER 0x10    /* layer order marker: OBJ of priority n   */

/* Screenblocks a map spans: 256x256, 512x256, 256x512, 512x512. */
static const uint8_t ge_ppu_sb_blocks[4] = { 1, 2, 2, 4 };

/* One 8x8 tile of a text BG as the GE draws it: a sprite whose texel (0,0)
 * is the tile's GBA top-left (flips are applied by the caller swapping the
 * texture coordinates).  x and y can be negative (the tile starts left of,
 * or above, the screen/band) -- the caller's scissor clips it. */
typedef struct ge_ppu_tile
{
   int16_t  x, y;
   uint16_t tile;   /* GBA tile number 0..1023 */
   uint8_t  bank;   /* 4 bpp palette bank */
   uint8_t  flip;   /* 1 = hflip, 2 = vflip */
} ge_ppu_tile;

/* Clipped 8x8 tile sprite coordinates (screen-space [0, 240] x [0, 160]) with
 * UVs adjusted for H/V flips so GE 16-bit 2D sprites never see negative x/y. */
typedef struct ge_ppu_tile_quad
{
   uint16_t u0, v0, u1, v1;
   int16_t  x0, y0, x1, y1;
} ge_ppu_tile_quad;

static inline int ge_ppu_tile_clip(const ge_ppu_tile *t, ge_ppu_tile_quad *q)
{
   int x0 = t->x, y0 = t->y, x1 = x0 + 8, y1 = y0 + 8;
   int u0 = (t->tile & 31) * 8, v0 = (t->tile >> 5) * 8;
   int u1 = u0 + 8, v1 = v0 + 8;
   int du = (t->flip & 1) ? -1 : 1;
   int dv = (t->flip & 2) ? -1 : 1;
   if (du < 0) { int s = u0; u0 = u1; u1 = s; }
   if (dv < 0) { int s = v0; v0 = v1; v1 = s; }
   if (x0 < 0) { u0 += (-x0) * du; x0 = 0; }
   if (x1 > GE_PPU_PITCH) { u1 -= (x1 - GE_PPU_PITCH) * du; x1 = GE_PPU_PITCH; }
   if (y0 < 0) { v0 += (-y0) * dv; y0 = 0; }
   if (y1 > GE_PPU_LINES) { v1 -= (y1 - GE_PPU_LINES) * dv; y1 = GE_PPU_LINES; }
   if (x1 <= x0 || y1 <= y0)
      return 0;
   q->u0 = (uint16_t)u0; q->v0 = (uint16_t)v0;
   q->u1 = (uint16_t)u1; q->v1 = (uint16_t)v1;
   q->x0 = (int16_t)x0; q->y0 = (int16_t)y0;
   q->x1 = (int16_t)x1; q->y1 = (int16_t)y1;
   return 1;
}

/* Copy one 8x8 GBA tile into atlas slot `slot` of a 256-texel-wide atlas:
 * 32 bytes at 4 bpp (128-byte rows), 64 at 8 (256-byte rows).  The BG area
 * is 64 KiB and the PPU's fetch wraps inside it, so the copy does too (the
 * same wrap the map walk assumes). */
static GE_PPU_HOT void ge_ppu_tile_copy(const uint8_t *vram, uint32_t char_base,
                                        unsigned tile, int is8bpp, unsigned slot,
                                        uint8_t *atlas)
{
   uint32_t tile_bytes = is8bpp ? 64u : 32u;
   uint32_t off = (char_base + (uint32_t)tile * tile_bytes) & 0xFFFFu;
   unsigned stride = is8bpp ? 256u : 128u;
   unsigned col_off = (slot & 31u) * (is8bpp ? 8u : 4u);
   unsigned tv = (slot >> 5) * 8u;
   uint8_t *d = atlas + tv * stride + col_off;
   const uint8_t *s = vram + off;
   int r;

   /* Fast word-copy path: aligned 4bpp/8bpp rows never wrap inside 64 KiB. */
   if (!((off & (tile_bytes - 1u)) || (((uintptr_t)s | (uintptr_t)d) & 3u)))
   {
      if (is8bpp)
      {
         for (r = 0; r < 8; r++, d += 256, s += 8)
         {
            const uint8_t *sr = (const uint8_t *)GE_PPU_ROW_ALIGNED(s);
            uint8_t *dr = (uint8_t *)GE_PPU_ROW_ALIGNED(d);
            uint32_t w0, w1;
            __builtin_memcpy(&w0, sr, 4);
            __builtin_memcpy(&w1, sr + 4, 4);
            __builtin_memcpy(dr, &w0, 4);
            __builtin_memcpy(dr + 4, &w1, 4);
         }
      }
      else
      {
         for (r = 0; r < 8; r++, d += 128, s += 4)
         {
            const uint8_t *sr = (const uint8_t *)GE_PPU_ROW_ALIGNED(s);
            uint8_t *dr = (uint8_t *)GE_PPU_ROW_ALIGNED(d);
            uint32_t w0;
            __builtin_memcpy(&w0, sr, 4);
            __builtin_memcpy(dr, &w0, 4);
         }
      }
      return;
   }
   {
      unsigned row_bytes = is8bpp ? 8u : 4u;
      int i;
      for (r = 0; r < 8; r++)
      {
         uint8_t *dr = atlas + (tv + (unsigned)r) * stride + col_off;
         for (i = 0; i < (int)row_bytes; i++)
            dr[i] = vram[(off + (uint32_t)r * row_bytes + (uint32_t)i) & 0xFFFFu];
      }
   }
}
#undef GE_PPU_ROW_ALIGNED

/* Every tile of BG `bg` that can cover the band [y0, y1), top to bottom and
 * left to right: the GBA's 32x32 screenblock layout for all four map sizes,
 * the band's HOFS/VOFS, wrapping modulo the map, both bpp.  Returns the
 * count, -1 when `cap` is too small. */
static GE_PPU_HOT int ge_ppu_bg_band(const ge_ppu_plan *p,
                                     const uint16_t (*ir)[GE_PPU_IOREGS],
                                     const uint8_t *vram, int bg, int y0, int y1,
                                     ge_ppu_tile *out, int cap)
{
   uint16_t cnt = ir[y0][GE_REG_BG0CNT + bg];
   int size = (cnt >> 14) & 3;
   int map_w = (size & 1) ? 512 : 256;
   int map_h = (size & 2) ? 512 : 256;
   int hofs = ir[y0][GE_REG_BG0HOFS + 2 * bg] & 511;
   int vofs = ir[y0][GE_REG_BG0VOFS + 2 * bg] & 511;
   uint32_t sbase = (uint32_t)((cnt >> 8) & 0x1F) * 0x800u;
   int n = 0, sy = y0;

   (void)p;
   while (sy < y1)
   {
      int ty = (vofs + sy) & (map_h - 1);
      int mrow = ty >> 3;
      int yb = sy + 8 - (ty & 7);
      int yt = sy - (ty & 7);
      int tc = hofs >> 3;
      int x = (tc << 3) - hofs;
      if (yb > y1)
         yb = y1;
      while (x < GE_PPU_PITCH)
      {
         int mcol = tc & (map_w / 8 - 1);
         uint32_t sb = (uint32_t)(mrow & 31) * 32u + (uint32_t)(mcol & 31);
         const uint16_t *map;
         uint16_t entry;
         if (size & 1)
            sb += (uint32_t)((mcol >> 5) & 1) * 1024u;
         if (size & 2)
            sb += (uint32_t)((mrow >> 5) & 1) * ((size & 1) ? 2048u : 1024u);
         map = (const uint16_t *)(vram + ((sbase + sb * 2u) & 0xFFFFu));
         entry = *map;
         if (n >= cap)
            return -1;
         out[n].x = (int16_t)x;
         out[n].y = (int16_t)yt;
         out[n].tile = entry & 0x3FFu;
         out[n].bank = (uint8_t)(entry >> 12);
         out[n].flip = (uint8_t)(((entry & 0x400u) ? 1 : 0) |
                                ((entry & 0x800u) ? 2 : 0));
         n++;
         x += 8;
         tc++;
      }
      sy = yb;
   }
   return n;
}

/* The draw order inside one band, back to front, as the GBA composites it:
 * priority 3..0, BG number 3..0 within a priority, then the OBJs of that
 * priority on top.  A BG entry is its number 0..3; an OBJ entry is
 * GE_PPU_OBJ_LAYER | priority.  Returns the count, -1 if `cap` is too small. */
static inline int ge_ppu_layer_order(const ge_ppu_plan *p, uint8_t *out,
                                     int cap)
{
   uint8_t omask = 0;
   int n = 0, prio, bg, i;
   for (i = 0; i < p->nobj; i++)
      omask |= (uint8_t)(1u << p->obj[i].prio);
   for (prio = 3; prio >= 0; prio--)
   {
      for (bg = 3; bg >= 0; bg--)
         if ((p->bg_mask & (1u << bg)) && p->bg_prio[bg] == prio)
         {
            if (n >= cap)
               return -1;
            out[n++] = (uint8_t)bg;
         }
      if (p->obj_on && (omask & (1u << prio)))
      {
         if (n >= cap)
            return -1;
         out[n++] = (uint8_t)(GE_PPU_OBJ_LAYER | prio);
      }
   }
   return n;
}

/* Mode 0/1's band split: the palette bands ge_ppu_pal_plan finds, plus a band
 * at every line an enabled TEXT BG's (`scroll_mask`) HOFS or VOFS changes.
 * Fills p->bands and p->pal0; returns 0, or -1 when the frame needs more than
 * GE_PPU_MODE0_MAX_BANDS (a per-line raster effect falls back to the ME). */
static inline int ge_ppu_mode0_bands(const ge_ppu_input *in, ge_ppu_plan *p,
                                    unsigned scroll_mask)
{
   uint8_t hit[GE_PPU_LINES];
   int y, b, nst = 0;

   ge_ppu_pal_plan(in->log, in->log_n, in->palette, &p->bands, p->pal0);
   __builtin_memset(hit, 0, sizeof(hit));
   hit[0] = 1;
   for (b = 0; b < p->bands.n; b++)
      hit[p->bands.y0[b]] = 1;
   for (y = 1; y < GE_PPU_LINES; y++)
      for (b = 0; b < 4; b++)
      {
         if (!(scroll_mask & (1u << b)))
            continue;
         if ((in->ioregs[y][GE_REG_BG0HOFS + 2 * b] & 511u) !=
                (in->ioregs[y - 1][GE_REG_BG0HOFS + 2 * b] & 511u) ||
             (in->ioregs[y][GE_REG_BG0VOFS + 2 * b] & 511u) !=
                (in->ioregs[y - 1][GE_REG_BG0VOFS + 2 * b] & 511u))
            hit[y] = 1;
      }
   for (y = 0; y < GE_PPU_LINES; y++)
      if (hit[y])
         nst++;
   if (nst > GE_PPU_MODE0_MAX_BANDS)
      return -1;
   p->bands.n = nst;
   nst = 0;
   {
      uint32_t k = 0;
      for (y = 0; y < GE_PPU_LINES; y++)
         if (hit[y])
         {
            while (k < in->log_n && ge_ppu_log_line(&in->log[k]) <= (uint32_t)y)
               k++;
            p->bands.y0[nst] = (uint16_t)y;
            p->bands.k0[nst] = k;
            nst++;
         }
   }
   return 0;
}

/* ---- windows (Step 4.3a) -------------------------------------------------
 *
 * video.cc's own semantics, reproduced exactly: WIN0 is checked first, then
 * WIN1, then WINOUT; a Y range whose top is past the screen hides the window
 * and one whose bottom is past it shows the window (in_window_y's 227
 * quirks); a left > right rectangle is the inverted window, left == right is
 * empty.  Only the OBJ window is refused (DISPCNT bit 15).
 */
static inline int ge_ppu_win_in_y(int y, unsigned vreg)
{
   unsigned top = vreg >> 8, bot = vreg & 0xFFu;
   if (top > 227u)
      return 0;
   if (bot > 227u)
      return 1;
   if (top > bot)
      return y > (int)top || y <= (int)bot;
   return y >= (int)top && y < (int)bot;
}

static inline int ge_ppu_win_in_x(int x, unsigned hreg)
{
   unsigned l = hreg >> 8, r = hreg & 0xFFu;
   if (l == r)
      return 0;
   if (l < r)
      return (unsigned)x >= l && (unsigned)x < r;
   return (unsigned)x < r || (unsigned)x >= l;
}

/* The enable mask at one pixel: WIN0's WININ byte, else WIN1's, else WINOUT
 * (the nested passes of video.cc's render_scanline_window). */
static inline unsigned ge_ppu_win_mask(const uint16_t (*ir)[GE_PPU_IOREGS],
                                       int x, int y)
{
   uint16_t d = ir[0][GE_REG_DISPCNT];
   if ((d & 0x2000u) && ge_ppu_win_in_y(y, ir[0][GE_REG_WIN0V]) &&
       ge_ppu_win_in_x(x, ir[0][GE_REG_WIN0H]))
      return ir[0][GE_REG_WININ] & 0x3Fu;
   if ((d & 0x4000u) && ge_ppu_win_in_y(y, ir[0][GE_REG_WIN1V]) &&
       ge_ppu_win_in_x(x, ir[0][GE_REG_WIN1H]))
      return (ir[0][GE_REG_WININ] >> 8) & 0x3Fu;
   return ir[0][GE_REG_WINOUT] & 0x3Fu;
}

static inline void ge_ppu_win_sort(int *v, int n)
{
   int i, j;
   for (i = 1; i < n; i++)
      for (j = i; j > 0 && v[j - 1] > v[j]; j--)
      {
         int t = v[j];
         v[j] = v[j - 1];
         v[j - 1] = t;
      }
}

/* Partition [0, 240) x [y0, y1) into disjoint rectangles of one enable mask
 * each: the X and Y cuts of the active windows, merged while the mask holds.
 * Returns the count, -1 when `cap` is too small.  With no window active the
 * whole band is one rect with every layer and SFX on (0x3F), as
 * render_scanline_conditional's default flags. */
static inline int ge_ppu_window_rects(const uint16_t (*ir)[GE_PPU_IOREGS],
                                      int y0, int y1,
                                      ge_ppu_win_rect *out, int cap)
{
   uint16_t d = ir[0][GE_REG_DISPCNT];
   int xs[6], ys[10];
   int nx = 0, ny = 0, n = 0, i, j, y, k, same = 1;

   if (!(d & 0x6000u))
   {
      if (cap < 1)
         return -1;
      out[0].x0 = 0; out[0].y0 = (uint8_t)y0;
      out[0].x1 = 240; out[0].y1 = (uint8_t)y1;
      out[0].mask = 0x3F;
      return 1;
   }
   xs[nx++] = 0;
   xs[nx++] = 240;
   for (i = 0; i < 2; i++)
   {
      uint16_t h;
      if (!(d & (0x2000u << i)))
         continue;
      h = ir[0][GE_REG_WIN0H + i];
      for (j = 0; j < 2; j++)
      {
         int c = j ? (int)(h & 0xFFu) : (int)(h >> 8);
         if (c > 0 && c < 240)
            xs[nx++] = c;
      }
   }
   ge_ppu_win_sort(xs, nx);
   for (i = 1, k = 1; i < nx; i++)
      if (xs[i] != xs[k - 1])
         xs[k++] = xs[i];
   nx = k;

   ys[ny++] = y0;
   for (y = y0 + 1; y < y1; y++)
      if (ge_ppu_win_in_y(y, ir[0][GE_REG_WIN0V]) !=
             ge_ppu_win_in_y(y - 1, ir[0][GE_REG_WIN0V]) ||
          ge_ppu_win_in_y(y, ir[0][GE_REG_WIN1V]) !=
             ge_ppu_win_in_y(y - 1, ir[0][GE_REG_WIN1V]))
         ys[ny++] = y;
   ys[ny++] = y1;

   for (j = 0; j + 1 < ny; j++)
      for (i = 0; i + 1 < nx; i++)
      {
         unsigned mask = ge_ppu_win_mask(ir, xs[i], ys[j]);
         if (n && out[n - 1].y0 == ys[j] && out[n - 1].y1 == ys[j + 1] &&
             out[n - 1].x1 == xs[i] && out[n - 1].mask == mask)
            out[n - 1].x1 = (uint8_t)xs[i + 1];
         else
         {
            if (n >= cap)
               return -1;
            out[n].x0 = (uint8_t)xs[i]; out[n].y0 = (uint8_t)ys[j];
            out[n].x1 = (uint8_t)xs[i + 1]; out[n].y1 = (uint8_t)ys[j + 1];
            out[n].mask = (uint8_t)mask;
            n++;
         }
      }
   /* One mask everywhere (a full-screen WIN0, or WINOUT covering all):
    * collapse to the band. */
   for (i = 1; i < n; i++)
      if (out[i].mask != out[0].mask)
         same = 0;
   if (same && n)
   {
      out[0].x0 = 0; out[0].x1 = 240;
      out[0].y0 = (uint8_t)y0; out[0].y1 = (uint8_t)y1;
      n = 1;
   }
   return n;
}

/* Decide the frame's colour effect: no-op, exactly drawable, or refusal.
 * `layers` is the set of active layers (bits 0-3 BG, 4 OBJ).  Fills
 * p->bld and returns 1 when it must be refused (the caller reports
 * GE_WHY_BLD).  Exactness is the rule:
 *   - alpha (mode 1): at most one active layer may be a 1st target, and
 *     everything that can sit below it -- the other layers and the
 *     backdrop -- must be a 2nd target.  EVA 16 / EVB 0 is a no-op.
 *   - white/black (modes 2/3): every active layer AND the backdrop must be
 *     a 1st target, so one fade quad over the picture is the whole effect.
 *     EVY 0 is a no-op. */
static inline int ge_ppu_bld_plan(const ge_ppu_input *in, ge_ppu_plan *p,
                                 unsigned layers)
{
   uint16_t b0 = in->ioregs[0][GE_REG_BLDCNT];
   uint16_t a0 = in->ioregs[0][GE_REG_BLDALPHA];
   uint16_t yr = in->ioregs[0][GE_REG_BLDY];
   unsigned mode = (b0 >> 6) & 3u;
   int y, uniform = 1;

   p->bld.mode = (uint8_t)mode;
   p->bld.t1 = (uint8_t)(b0 & 0x3Fu);
   p->bld.t2 = (uint8_t)((b0 >> 8) & 0x3Fu);
   p->bld.eva = (uint8_t)((a0 & 0x1Fu) > 16u ? 16u : (a0 & 0x1Fu));
   p->bld.evb = (uint8_t)(((a0 >> 8) & 0x1Fu) > 16u ? 16u : ((a0 >> 8) & 0x1Fu));
   p->bld.evy = (uint8_t)((yr & 0x1Fu) > 16u ? 16u : (yr & 0x1Fu));
   p->bld.apply = 0;
   p->bld.fade = 0;
   for (y = 1; y < GE_PPU_LINES; y++)
      if (in->ioregs[y][GE_REG_BLDCNT] != b0 ||
          (mode == 1u && in->ioregs[y][GE_REG_BLDALPHA] != a0) ||
          (mode >= 2u && in->ioregs[y][GE_REG_BLDY] != yr))
      {
         uniform = 0;
         break;
      }
   if (!uniform)
      return 1;
   if (mode == 0u)
      return 0;
   if (mode == 1u)
   {
      unsigned n1 = 0, l, first = 0;
      if (p->bld.eva >= 16u && p->bld.evb == 0u)
         return 0;
      for (l = 0; l < 5; l++)
         if ((layers & (1u << l)) && (p->bld.t1 & (1u << l)))
         {
            n1++;
            first = l;
         }
      if (!n1)
         return 0;               /* no 1st target above the backdrop */
      if (n1 > 1)
         return 1;               /* 1st target over 1st target */
      if (((p->bld.t2 & (layers & ~(1u << first))) !=
           (layers & ~(1u << first))) || !(p->bld.t2 & 0x20u))
         return 1;               /* something below it is not a 2nd target */
      p->bld.apply = 1;
      return 0;
   }
   if (p->bld.evy == 0)
      return 0;
   {
      unsigned all = layers | 0x20u;     /* the backdrop is always drawn */
      if ((p->bld.t1 & all) != all)
         return 1;
   }
   p->bld.apply = 1;
   p->bld.fade = 1;
   return 0;
}

/* ---- affine layers (Step 4.3b) ------------------------------------------
 *
 * One affine layer at one scanline: the GBA's mapping
 *   src_x = ref_x + pa * x + pb * (y - y0)   (24.8, screen pixel x)
 *   src_y = ref_y + pc * x + pd * (y - y0)
 * with pa..pd the 8.8 matrix and (ref_x, ref_y) the line's 24.8 reference.
 * The GE samples at pixel CENTRES (x + 0.5); the GBA at integer x.  The
 * polygon below is built in GBA coordinates -- integer x IS the pixel -- and
 * shifted by half a pixel only when its vertices are handed to the GE, so the
 * linear texture interpolation lands exactly on the GBA's source point.
 */
typedef struct ge_ppu_aff
{
   int32_t ref_x, ref_y;   /* 24.8 at x = 0, this line */
   int32_t pa, pb, pc, pd; /* 8.8 */
   int     w, h;          /* source size in pixels */
   int     wrap;          /* the source repeats instead of clipping */
} ge_ppu_aff;

typedef struct ge_ppu_aff_vtx
{
   float u, v;
   float x, y, z;
} ge_ppu_aff_vtx;

/* Clip the convex polygon (xs, ys) against a*x + b*y + c >= 0. */
static inline int ge_ppu_clip_half(const float *xs, const float *ys, int n,
                                   float a, float b, float c,
                                   float *ox, float *oy)
{
   int i, m = 0;
   for (i = 0; i < n; i++)
   {
      int j = (i + 1 == n) ? 0 : i + 1;
      float ei = a * xs[i] + b * ys[i] + c;
      float ej = a * xs[j] + b * ys[j] + c;
      if (ei >= 0.0f)
      {
         ox[m] = xs[i];
         oy[m] = ys[i];
         m++;
      }
      if ((ei >= 0.0f) != (ej >= 0.0f))
      {
         float t = ei / (ei - ej);
         ox[m] = xs[i] + t * (xs[j] - xs[i]);
         oy[m] = ys[i] + t * (ys[j] - ys[i]);
         m++;
      }
   }
   return m;
}

/* The screen band [y0, y1) as a triangle fan for one affine layer: the band
 * rectangle clipped to the source (unless it wraps), every vertex carrying
 * its source texture coordinate.  Returns the vertex count, -1 if `cap` is
 * too small (18 is the most a clipped rect can need). */
static inline int ge_ppu_aff_poly(const ge_ppu_aff *a, int y0, int y1,
                                  ge_ppu_aff_vtx *out, int cap)
{
   float xs[16], ys[16], tx[16], ty[16], vx[16], vy[16];
   float rx, ry;
   int n = 4, i, cnt = 0;

   /* ref_x/ref_y are at y0: bring them back to the band's origin before
    * applying pb/pd to (y - y0). */
   rx = (float)a->ref_x - (float)a->pb * (float)y0;
   ry = (float)a->ref_y - (float)a->pd * (float)y0;
   xs[0] = 0;    ys[0] = (float)y0;
   xs[1] = 240;  ys[1] = (float)y0;
   xs[2] = 240;  ys[2] = (float)y1;
   xs[3] = 0;    ys[3] = (float)y1;
   if (!a->wrap)
   {
      /* Half-texel bounds: integer source points 0..w*256-1 stay in. */
      n = ge_ppu_clip_half(xs, ys, n, (float)a->pa, (float)a->pb,
                           rx + 0.5f, tx, ty);
      n = ge_ppu_clip_half(tx, ty, n, (float)-a->pa, (float)-a->pb,
                           (float)a->w * 256.0f - 0.5f - rx,
                           xs, ys);
      n = ge_ppu_clip_half(xs, ys, n, (float)a->pc, (float)a->pd,
                           ry + 0.5f, tx, ty);
      n = ge_ppu_clip_half(tx, ty, n, (float)-a->pc, (float)-a->pd,
                           (float)a->h * 256.0f - 0.5f - ry,
                           xs, ys);
   }
   if (n < 3)
      return 0;
   for (i = 0; i < n; i++)
   {
      vx[i] = xs[i] + 0.5f;
      vy[i] = ys[i] + 0.5f;
      tx[i] = ((float)a->pa * xs[i] + (float)a->pb * ys[i] + rx) / 256.0f;
      ty[i] = ((float)a->pc * xs[i] + (float)a->pd * ys[i] + ry) / 256.0f;
   }
   for (i = 1; i + 1 < n; i++)
   {
      if (cnt + 3 > cap)
         return -1;
      out[cnt].u = tx[0]; out[cnt].v = ty[0];
      out[cnt].x = vx[0]; out[cnt].y = vy[0]; out[cnt].z = 0.0f;
      cnt++;
      out[cnt].u = tx[i]; out[cnt].v = ty[i];
      out[cnt].x = vx[i]; out[cnt].y = vy[i]; out[cnt].z = 0.0f;
      cnt++;
      out[cnt].u = tx[i + 1]; out[cnt].v = ty[i + 1];
      out[cnt].x = vx[i + 1]; out[cnt].y = vy[i + 1]; out[cnt].z = 0.0f;
      cnt++;
   }
   return cnt;
}

/* One affine OBJ over the screen rect [x0, x1] x [y0, y1], as a clipped
 * triangle fan.  GBA OAM maps texel (u, v) to
 *   u = (pa*x + pb*y + rx) / 256,  v = (pc*x + pd*y + ry) / 256
 * around the sprite's centre.  The rect is clipped to the texture bounds
 * exactly as ge_ppu_aff_poly clips a BG, so every emitted vertex is inside
 * the rect and every UV inside the sprite.  Returns the vertex count, 0 for
 * nothing visible, -1 if cap is too small (18 is the maximum). */
static inline __attribute__((always_inline))
int ge_ppu_aff_obj_poly(const ge_ppu_obj *o, int x0, int y0,
                        int x1, int y1, ge_ppu_aff_vtx *out, int cap)
{
   float xs[16], ys[16], tx[16], ty[16], vx[16], vy[16];
   float pa, pb, pc, pd, rx, ry;
   int cx, cy, n = 4, i, cnt = 0;

   if (!o || x0 >= x1 || y0 >= y1)
      return 0;
   cx = o->x + (o->affine == 2 ? o->w : o->w / 2);
   cy = o->y + (o->affine == 2 ? o->h : o->h / 2);
   pa = (float)o->aff_dx;  pb = (float)o->aff_dmx;
   pc = (float)o->aff_dy;  pd = (float)o->aff_dmy;
   rx = (float)(o->w * 128) - pa * (float)cx - pb * (float)cy;
   ry = (float)(o->h * 128) - pc * (float)cx - pd * (float)cy;

   xs[0] = (float)x0; ys[0] = (float)y0;
   xs[1] = (float)x1; ys[1] = (float)y0;
   xs[2] = (float)x1; ys[2] = (float)y1;
   xs[3] = (float)x0; ys[3] = (float)y1;
   n = ge_ppu_clip_half(xs, ys, n, pa, pb, rx + 0.5f, tx, ty);
   n = ge_ppu_clip_half(tx, ty, n, -pa, -pb,
                        (float)o->w * 256.0f - 0.5f - rx, xs, ys);
   n = ge_ppu_clip_half(xs, ys, n, pc, pd, ry + 0.5f, tx, ty);
   n = ge_ppu_clip_half(tx, ty, n, -pc, -pd,
                        (float)o->h * 256.0f - 0.5f - ry, xs, ys);
   if (n < 3)
      return 0;
   for (i = 0; i < n; i++)
   {
      vx[i] = xs[i] + 0.5f;
      vy[i] = ys[i] + 0.5f;
      tx[i] = (pa * xs[i] + pb * ys[i] + rx) / 256.0f;
      ty[i] = (pc * xs[i] + pd * ys[i] + ry) / 256.0f;
   }
   for (i = 1; i + 1 < n; i++)
   {
      if (cnt + 3 > cap)
         return -1;
      out[cnt].u = (float)o->tex_x + tx[0];
      out[cnt].v = (float)o->tex_y + ty[0];
      out[cnt].x = vx[0]; out[cnt].y = vy[0]; out[cnt].z = 0.0f;
      cnt++;
      out[cnt].u = (float)o->tex_x + tx[i];
      out[cnt].v = (float)o->tex_y + ty[i];
      out[cnt].x = vx[i]; out[cnt].y = vy[i]; out[cnt].z = 0.0f;
      cnt++;
      out[cnt].u = (float)o->tex_x + tx[i + 1];
      out[cnt].v = (float)o->tex_y + ty[i + 1];
      out[cnt].x = vx[i + 1]; out[cnt].y = vy[i + 1]; out[cnt].z = 0.0f;
      cnt++;
   }
   return cnt;
}

/* THE CHECK: fill *plan and return the GE_WHY_* mask (0 = draw it on the GE).
 * Reads only the capture and the line-160 memory; no PSP call. */
GE_PPU_COMPACT uint32_t ge_ppu_check(const ge_ppu_input *in,
                                     ge_ppu_plan *plan)
{
   uint32_t why = 0, k, mode;
   uint16_t d0;
   unsigned valid_bg;
   int y, i, b, bld_line = GE_PPU_LINES;

   if (!in->log || (in->log_flags & GE_LOGF_OVERFLOW))
      why |= GE_WHY_LOG;
   d0 = in->ioregs[0][GE_REG_DISPCNT];
   mode = d0 & 7u;
   plan->mode = (uint8_t)mode;
   if (mode > 5u)
      why |= GE_WHY_MODE;
   /* The tile modes' four layers, read from line 0 (BGxCNT is required
    * constant).  In Mode 1 only BG2 is affine; in Mode 2 only BG2/BG3.
    * A BG the mode does not have is not a layer, whatever DISPCNT says. */
   valid_bg = (mode == 1u) ? 0x07u : (mode == 2u) ? 0x0Cu : 0x0Fu;
   plan->bg_mask = (uint8_t)(((d0 >> 8) & 0x0Fu) & valid_bg);
   for (b = 0; b < 4; b++)
   {
      uint16_t cnt = in->ioregs[0][GE_REG_BG0CNT + b];
      plan->bg_prio[b] = (uint8_t)(cnt & 3u);
      plan->bg_char_base[b] = (uint8_t)((cnt >> 2) & 3u);
      plan->bg_screen_base[b] = (uint8_t)((cnt >> 8) & 0x1Fu);
      plan->bg_screen_size[b] = (uint8_t)((cnt >> 14) & 3u);
      plan->bg_is8bpp[b] = (uint8_t)((cnt >> 7) & 1u);
   }
   plan->aff_mask = (uint8_t)(mode == 1u ? 0x04u : mode == 2u ? 0x0Cu : 0u);
   for (b = 0; b < 2; b++)
   {
      plan->aff_size[b] = plan->bg_screen_size[b + 2];
      plan->aff_wrap[b] = (uint8_t)((in->ioregs[0][GE_REG_BG2CNT + b] >> 13) & 1u);
   }
   plan->bm_affine = 0;
   for (y = 0; y < GE_PPU_LINES && mode >= 3u; y++)
   {
      /* A plain quad is exact only for an identity MATRIX and an identity
       * REFERENCE (the reference may move every line, so check each one). */
      if (in->ioregs[y][GE_REG_BG2PA] != 0x0100u ||
          in->ioregs[y][GE_REG_BG2PB] != 0u ||
          in->ioregs[y][GE_REG_BG2PC] != 0u ||
          in->ioregs[y][GE_REG_BG2PD] != 0x0100u)
      {
         plan->bm_affine = 1;
         break;
      }
      if (in->affine_line)
      {
         if (in->affine_line[y][0] != 0 ||
             in->affine_line[y][2] != (int32_t)((unsigned)y << 8))
         {
            plan->bm_affine = 1;
            break;
         }
      }
      else if (in->affine_seed[0] != 0 || in->affine_seed[2] != 0)
      {
         plan->bm_affine = 1;
         break;
      }
   }
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      const uint16_t *r = in->ioregs[y];
      uint16_t d = r[GE_REG_DISPCNT];
      if ((d & 7u) != mode)
         why |= GE_WHY_MODE;
      if (d & 0x0080u)
         why |= GE_WHY_BLANK;
      if (d & 0x8000u)
         why |= GE_WHY_WIN;               /* the OBJ window is refused */
      /* WIN0/WIN1 are drawn as scissored rects, so their rectangles, masks
       * and enable bits must hold for the frame. */
      if (((d ^ d0) & 0x6000u) ||
          ((d & 0x6000u) &&
           (r[GE_REG_WIN0H] != in->ioregs[0][GE_REG_WIN0H] ||
            r[GE_REG_WIN1H] != in->ioregs[0][GE_REG_WIN1H] ||
            r[GE_REG_WIN0V] != in->ioregs[0][GE_REG_WIN0V] ||
            r[GE_REG_WIN1V] != in->ioregs[0][GE_REG_WIN1V] ||
            r[GE_REG_WININ] != in->ioregs[0][GE_REG_WININ] ||
            r[GE_REG_WINOUT] != in->ioregs[0][GE_REG_WINOUT])))
         why |= GE_WHY_WIN;
      if ((d ^ d0) & 0x1000u)
         why |= GE_WHY_OBJ_DISPCNT;        /* OBJ enabled mid-frame  */
      if ((d ^ d0) & 0x0040u)
         why |= GE_WHY_OBJ_DISPCNT;        /* 1D/2D mapping changed  */
      if (mode < 3u)
      {
         /* The tile modes: the enable mask and every enabled BG's control
          * word hold; mosaic is off (per-line HOFS/VOFS of a text BG is the
          * one thing followed, and affine references are read per line). */
         if ((d ^ d0) & (valid_bg << 8))
            why |= GE_WHY_BG_CNT;
         for (b = 0; b < 4; b++)
            if ((plan->bg_mask & (1u << b)) && r[GE_REG_BG0CNT + b] !=
                                            in->ioregs[0][GE_REG_BG0CNT + b])
               why |= GE_WHY_BG_CNT;
         if (r[GE_REG_MOSAIC] & 0x00FFu)
            for (b = 0; b < 4; b++)
               if ((plan->bg_mask & (1u << b)) &&
                   (r[GE_REG_BG0CNT + b] & 0x40u))
                  why |= GE_WHY_MOSAIC;
         for (b = 2; b < 4; b++)
            if (plan->aff_mask & (1u << b))
            {
               int o = (b - 2) * 8;
               if (r[GE_REG_BG2PA + o] != in->ioregs[0][GE_REG_BG2PA + o] ||
                   r[GE_REG_BG2PB + o] != in->ioregs[0][GE_REG_BG2PB + o] ||
                   r[GE_REG_BG2PC + o] != in->ioregs[0][GE_REG_BG2PC + o] ||
                   r[GE_REG_BG2PD + o] != in->ioregs[0][GE_REG_BG2PD + o])
                  why |= GE_WHY_AFFINE;
            }
      }
      else
      {
         /* The bitmap modes all draw BG2.  Mode 3's bitmap is fixed at
          * 0x0000; Modes 4/5 show one page.  BG2's affine matrix (PA-PD)
          * must hold; the reference may move every line. */
         if (!(d & 0x0400u))
            why |= GE_WHY_BG2;
         if (mode != 3u && ((d ^ d0) & 0x0010u))
            why |= GE_WHY_MODE;            /* the bitmap page changed */
         if ((r[GE_REG_BG2CNT] & 0x40u) && (r[GE_REG_MOSAIC] & 0x00FFu))
            why |= GE_WHY_MOSAIC;
         /* OBJs are sorted by priority against BG2: a mid-frame priority
          * change would put them on the wrong side of the bitmap. */
         if (((r[GE_REG_BG2CNT] ^ in->ioregs[0][GE_REG_BG2CNT]) & 3u) &&
             (d0 & 0x1000u))
            why |= GE_WHY_BG_CNT;
         if (r[GE_REG_BG2PA] != in->ioregs[0][GE_REG_BG2PA] ||
             r[GE_REG_BG2PB] != in->ioregs[0][GE_REG_BG2PB] ||
             r[GE_REG_BG2PC] != in->ioregs[0][GE_REG_BG2PC] ||
             r[GE_REG_BG2PD] != in->ioregs[0][GE_REG_BG2PD])
            why |= GE_WHY_AFFINE;
      }
      if ((r[GE_REG_BLDCNT] & 0xC0u) && bld_line == GE_PPU_LINES)
         bld_line = y;
   }

   plan->obj_pal_varies = 0;
   plan->pal0_moves = 0;
   /* The mid-frame log: what the GE path can follow. */
   for (k = 0; k < in->log_n; k++)
   {
      const ge_ppu_log_entry *e = &in->log[k];
      uint32_t region = ge_ppu_log_region(e), idx = ge_ppu_log_index(e);
      if (region == GE_LOG_VRAM)
      {
         uint32_t bo = idx * 4u;
         if (mode < 3u)
         {
            /* Every byte a visible BG can fetch (char data and map, the BG
             * area wrapping at 64 KiB) forces a fallback. */
            for (b = 0; b < 4; b++)
            {
               uint32_t cb, sb, nb, sz;
               if (!(plan->bg_mask & (1u << b)) || bo >= 0x10000u)
                  continue;
               cb = (uint32_t)plan->bg_char_base[b] * 0x4000u;
               if (plan->aff_mask & (1u << b))
               {
                  /* 8 bpp tiles: the whole 64 KiB char area can be read */
                  sz = 0x10000u;
                  nb = (uint32_t)(128 << plan->aff_size[b - 2]) *
                       (uint32_t)(128 << plan->aff_size[b - 2]);
               }
               else
               {
                  sz = plan->bg_is8bpp[b] ? 0x10000u : 0x8000u;
                  nb = (uint32_t)ge_ppu_sb_blocks[plan->bg_screen_size[b]] * 0x800u;
               }
               if (((bo - cb) & 0xFFFFu) < sz)
                  why |= GE_WHY_VRAMLOG;
               sb = (uint32_t)plan->bg_screen_base[b] * 0x800u;
               if (((bo - sb) & 0xFFFFu) < nb)
                  why |= GE_WHY_VRAMLOG;
            }
         }
         else
         {
            uint32_t vis = ge_ppu_bitmap_page(mode, in->ioregs[0]);
            if (ge_ppu_vram_range(bo, vis, ge_ppu_bitmap_bytes(mode)))
               why |= GE_WHY_VRAMLOG;
         }
         if ((d0 & 0x1000u) && ge_ppu_vram_range(bo, 0x10000u, 0x8000u))
            why |= GE_WHY_VRAMLOG;
      }
      else if (region == GE_LOG_OAM || region == GE_LOG_OAMREP)
      {
         if (d0 & 0x1000u)
            why |= GE_WHY_OAMLOG;
      }
      else if (region == GE_LOG_PAL && ge_ppu_log_line(e) < GE_PPU_LINES)
      {
         if (idx >= 256)
            plan->obj_pal_varies = 1;
         if (idx == 0 && ge_ppu_log_line(e) > 0)
            plan->pal0_moves = 1;
      }
   }

   plan->bg2_prio = in->ioregs[0][GE_REG_BG2CNT] & 3;
   plan->obj_1d = (d0 & 0x0040u) != 0;
   plan->obj_on = (d0 & 0x1000u) != 0;
   plan->st_obj = 0;
   if (mode == 0u || mode == 1u)
   {
      /* Only text BGs scroll: Mode 1's BG0/BG1 (BG2 is affine). */
      unsigned sm = mode == 0u ? (unsigned)plan->bg_mask
                               : (unsigned)(plan->bg_mask & 0x03u);
      if (ge_ppu_mode0_bands(in, plan, sm) != 0 ||
          (mode == 1u && plan->bands.n > GE_PPU_AFF_MAX_BANDS))
         why |= GE_WHY_BANDS;
   }
   else
   {
      ge_ppu_pal_plan(in->log, in->log_n, in->palette, &plan->bands,
                      plan->pal0);
      if (mode == 2u && plan->bands.n > GE_PPU_AFF_MAX_BANDS)
         why |= GE_WHY_BANDS;
   }
   /* Step 4.5: on PSP Street (222 MHz), materializing 256x256+ affine maps on
    * the Main CPU is slower than the ME renderer; keep only 128x128 on GE. */
   if (mode == 1u || mode == 2u)
      for (b = 2; b < 4; b++)
         if ((plan->aff_mask & (1u << b)) && (plan->bg_mask & (1u << b)) &&
             plan->aff_size[b - 2] >= 1u)
            why |= GE_WHY_ATLAS;

   plan->nobj = 0;
   if (plan->obj_on)
   {
      /* OBJ mosaic is only real when REG_MOSAIC gives it a size (video.cc
       * checks the same: games enable the bit with size 0). */
      int obj_mosaic = 0;
      int bitmap_mode = mode >= 3u;
      for (y = 0; y < GE_PPU_LINES; y++)
         if (in->ioregs[y][GE_REG_MOSAIC] & 0xFF00u)
            obj_mosaic = 1;
      for (i = 0; i < 128; i++)
      {
         int r = ge_ppu_obj_parse(in->oam, i, plan->obj_1d, d0, obj_mosaic,
                                  bitmap_mode, &plan->obj[plan->nobj], &why);
         if (r < 0)
         {
            /* visible but unsupported: the parse set the mask */
         }
         else if (r > 0)
            plan->st_obj |= plan->obj[plan->nobj++].st;
      }
   }
   /* Colour effect (Step 4.3a): no-op, exactly drawable, or refused. */
   {
      unsigned layers = (mode <= 2u ? (unsigned)plan->bg_mask : 0x04u) |
                        ((plan->obj_on && plan->nobj) ? 0x10u : 0u);
      if (ge_ppu_bld_plan(in, plan, layers))
         bld_line = bld_line < GE_PPU_LINES ? bld_line : 0;
      else
         bld_line = GE_PPU_LINES;
   }
   /* A semi-transparent OBJ is drawn with one EVA/EVB pair and one target
    * mask; per-line changes of either are not followed. */
   plan->st_blend = 0;
   if (plan->st_obj)
   {
      uint16_t b0 = in->ioregs[0][GE_REG_BLDCNT];
      uint16_t a0 = in->ioregs[0][GE_REG_BLDALPHA];
      if (mode <= 2u)
      {
         /* The GE blends one OBJ over whatever is below it: every layer
          * that can be below (the enabled BGs and the backdrop) must agree
          * on the 2nd-target bit, and blending happens only when it is set. */
         unsigned t2 = (b0 >> 13) & 1u;
         for (b = 0; b < 4; b++)
            if ((plan->bg_mask & (1u << b)) && (((b0 >> (8 + b)) & 1u) != t2))
               bld_line = 0;
         plan->st_blend = (int)t2;
      }
      else
      {
         /* Bitmap modes draw BG2 over the backdrop: they must agree too. */
         unsigned t2 = (b0 >> 13) & 1u;
         if (((b0 >> 10) & 1u) != t2)
            bld_line = 0;
         plan->st_blend = (int)t2;
      }
      /* A semi-transparent OBJ overrides a white/black fade on the GBA; the
       * GE would fade it too, so let the ME draw this frame. */
      if (plan->bld.fade)
         bld_line = 0;
      for (y = 1; y < bld_line; y++)
         if (in->ioregs[y][GE_REG_BLDCNT] != b0 ||
             in->ioregs[y][GE_REG_BLDALPHA] != a0)
            bld_line = y;
   }
   /* Overlapping blended OBJs: the GE draws them one after another, so the
    * second would blend into the first, while GBA hardware picks one winning
    * OBJ pixel and blends that with the BG/backdrop.  Refuse the frame. */
   if (bld_line == GE_PPU_LINES && plan->nobj > 1)
   {
      int obj_blend_all = plan->bld.apply && plan->bld.mode == 1u &&
                          (plan->bld.t1 & 0x10u);
      if (obj_blend_all || (plan->st_obj && plan->st_blend))
      {
         int oi, oj;
         for (oi = 0; oi < plan->nobj; oi++)
         {
            for (oj = oi + 1; oj < plan->nobj; oj++)
            {
               int ax0, ay0, ax1, ay1, bx0, by0, bx1, by1;
               if (!(obj_blend_all ||
                     (plan->obj[oi].st && plan->st_blend) ||
                     (plan->obj[oj].st && plan->st_blend)))
                  continue;
               if (!ge_ppu_obj_rect(&plan->obj[oi], &ax0, &ay0, &ax1, &ay1) ||
                   !ge_ppu_obj_rect(&plan->obj[oj], &bx0, &by0, &bx1, &by1))
                  continue;
               if (ax0 < bx1 && bx0 < ax1 && ay0 < by1 && by0 < ay1)
               {
                  bld_line = 0;
                  break;
               }
            }
            if (bld_line != GE_PPU_LINES)
               break;
         }
      }
   }
   plan->bldc = 0;
   if (bld_line < GE_PPU_LINES)
   {
      why |= GE_WHY_BLD;
      plan->bldc = ((uint32_t)bld_line << 16) | in->ioregs[bld_line][GE_REG_BLDCNT];
   }
   return why;
}

/* The name the Mode 4 renderer and its tests have used; the check now covers
 * every mode this path draws.  Unused in the PSP build, which calls the
 * general name. */
GE_PPU_COMPACT __attribute__((unused))
uint32_t ge_ppu_check_mode4(const ge_ppu_input *in, ge_ppu_plan *plan)
{
   return ge_ppu_check(in, plan);
}

/* One GBA BGR555 direct-colour pixel as the GE's GU_PSM_5650 (R 0-4,
 * G 5-10, B 11-15), the presentation colour applied: video_color.h's model
 * in the GE's fixed layout.  NATIVE is convert_palette()'s fast shift. */
static inline uint16_t ge_ppu_bm565(uint16_t c, unsigned mode,
                                   const uint16_t *lut)
{
   unsigned r = c & 0x1Fu, g = (c >> 5) & 0x1Fu, b = (c >> 10) & 0x1Fu;
   if (mode == 1u && lut)              /* VIDEO_COLOR_GBA */
   {
      unsigned t = lut[(r << 10) | (g << 5) | b];
      r = (t >> 11) & 0x1Fu; g = (t >> 6) & 0x1Fu; b = t & 0x1Fu;
   }
   else if (mode == 2u)               /* VIDEO_COLOR_BW */
      r = g = b = (r * 77u + g * 151u + b * 28u + 128u) >> 8;
   return (uint16_t)(r | (g << 6) | (b << 11));
}

/* Two NATIVE pixels at once: one 32-bit little-endian word of the bitmap
 * (low half = left pixel) to two GU_PSM_5650 pixels. */
static inline uint32_t ge_ppu_bm565_pair(uint32_t p)
{
   return (p & 0x001F001Fu) | ((p & 0x03E003E0u) << 1) |
          ((p & 0x7C007C00u) << 1);
}

#endif /* GE_PPU_H */
