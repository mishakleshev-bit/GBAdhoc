/* ge_ppu.h -- the GBA PPU on the PSP's GE: the frame's PLAN, in pure C.
 * Step 3.4.
 *
 * The GE (the PSP's GPU) can draw a GBA Mode 4 frame far faster than the
 * Media Engine can run video.cc on it: the bitmap is one 256-colour texture,
 * the sprites are a few dozen small textured quads, and a mid-frame palette
 * write is a new CLUT before the next band.  This header holds everything
 * that decides WHETHER it can -- and how the frame is split -- with no PSP
 * call in it, so tools/test_ge_ppu.c runs every rule on the host.
 *
 * The contract is the same as the ME fast path's (me_fast_bitmap.h): the
 * check reads the capture the ME renderer already consumes (per-line LCD
 * registers, affine seed and per-line reference, the mid-frame log) plus the
 * line-160 graphics memory, and returns a BIT MASK of reasons to refuse.
 * 0 means "the GE can draw this frame"; anything else is reported in
 * perf_log.csv as ge_why, so a frame that unexpectedly falls back says why.
 *
 * ELIGIBLE FRAME (all 160 lines):
 *   - DISPCNT: mode 4, BG2 on, forced blank off, the three window bits off,
 *     and the page, OBJ-enable and OBJ 1D/2D bits the same on every line;
 *   - BG2CNT mosaic off, identity affine (BG2PA/PD = 0x100, PB/PC = 0, the
 *     reference exactly (0, y << 8));
 *   - BLDCNT's effect mode 0 (none).  A semi-transparent OBJ is still
 *     supported when BG2 or the backdrop is in its second target;
 *   - the mid-frame log has not overflowed.  Palette writes are SUPPORTED:
 *     they split the frame into bands.  VRAM writes are ignored while they
 *     touch the hidden Mode 4 page and refused when they touch the visible
 *     one (or OBJ VRAM with OBJ on); OAM writes are refused with OBJ on;
 *   - every VISIBLE OBJ is drawable: regular or affine (incl. double-size),
 *     no OBJ window, 4 or 8 bpp, any hardware size, flipped or not, 1D or 2D
 *     mapping, normal or semi-transparent.  OBJ mosaic is refused only when
 *     REG_MOSAIC's OBJ size is nonzero (video.cc ignores size 0 too).
 *
 * The palette bands: the log carries, for every palette write, the value
 * BEFORE it (old_v, the line-0 side) and from its line on (new_v).  Undoing
 * the log over the line-160 palette recovers line 0's, exactly as video.cc's
 * ml_undo does; redoing it line by line gives each band its palette.
 */
#ifndef GE_PPU_H
#define GE_PPU_H

#include <stdint.h>

#define GE_PPU_IOREGS 64
#define GE_PPU_LINES  160
#define GE_PPU_PITCH  240

/* gba_memory.h's REG_* indices (the GBA register block video.cc reads). */
#define GE_REG_DISPCNT 0x00
#define GE_REG_BG2CNT  0x06
#define GE_REG_BG2PA   0x10
#define GE_REG_BG2PB   0x11
#define GE_REG_BG2PC   0x12
#define GE_REG_BG2PD   0x13
#define GE_REG_MOSAIC  0x26
#define GE_REG_BLDCNT  0x28
#define GE_REG_BLDALPHA 0x29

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
   /* Filled by ge_ppu_decode_objs: where the visible part was placed in the
    * T8 scratch and how big it is. */
   uint16_t tex_x, tex_y;
   uint8_t  vis_w, vis_h;
} ge_ppu_obj;

typedef struct ge_ppu_plan
{
   ge_ppu_bands bands;
   uint16_t     pal0[512];   /* the palette line 0 draws with            */
   int          bg2_prio;   /* BG2CNT & 3                              */
   int          obj_1d;     /* DISPCNT & 0x40                          */
   int          obj_on;     /* DISPCNT & 0x1000                        */
   int          obj_pal_varies; /* OBJ half of the palette changes mid-frame */
   int          pal0_moves;  /* the backdrop colour changes mid-frame    */
   int          st_obj;     /* some semi-transparent OBJ               */
   int          nobj;
   ge_ppu_obj   obj[128];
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

/* Apply one line's palette entries to `pal`; advances *k past every entry of
 * the line (whatever its region).  Returns 1 when a palette entry applied. */
static inline int ge_ppu_pal_line(const ge_ppu_log_entry *log, uint32_t n,
                                  uint32_t *k, int y, uint16_t pal[512])
{
   int hit = 0;
   while (*k < n && ge_ppu_log_line(&log[*k]) == (uint32_t)y)
   {
      if (ge_ppu_log_region(&log[*k]) == GE_LOG_PAL)
      {
         uint32_t idx = ge_ppu_log_index(&log[*k]);
         if (idx < 512)
         {
            pal[idx] = (uint16_t)log[*k].new_v;
            hit = 1;
         }
      }
      (*k)++;
   }
   return hit;
}

/* Recover line 0's palette from the line-160 one by undoing the log, then
 * split [0, 160) into bands at every line with palette writes.  pal0 gets the
 * palette line 0 draws with (line 0's own entries included). */
static inline void ge_ppu_pal_plan(const ge_ppu_log_entry *log, uint32_t n,
                                   const uint16_t *end_pal,
                                   ge_ppu_bands *b, uint16_t pal0[512])
{
   uint16_t pal[512];
   uint32_t i, k = 0;
   int y, nb = 0;

   for (i = 0; i < 512; i++)
      pal[i] = end_pal[i];
   for (i = n; i-- > 0; )
      if (ge_ppu_log_region(&log[i]) == GE_LOG_PAL)
      {
         uint32_t idx = ge_ppu_log_index(&log[i]);
         if (idx < 512)
            pal[idx] = (uint16_t)log[i].old_v;
      }
   ge_ppu_pal_line(log, n, &k, 0, pal);
   for (i = 0; i < 512; i++)
      pal0[i] = pal[i];
   b->y0[nb] = 0;
   b->k0[nb] = k;
   nb++;
   for (y = 1; y < GE_PPU_LINES; y++)
      if (ge_ppu_pal_line(log, n, &k, y, pal))
      {
         b->y0[nb] = (uint16_t)y;
         b->k0[nb] = k;
         nb++;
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
 * nonzero when REG_MOSAIC gives OBJ mosaic a size (video.cc ignores 0). */
static inline int ge_ppu_obj_parse(const uint16_t *oam, int i, int obj_1d,
                                   uint16_t dispcnt, int obj_mosaic,
                                   ge_ppu_obj *o, uint32_t *why)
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
   if ((dispcnt & 0x1000u) && !(a2 & 0x200u))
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
static inline int ge_ppu_obj_rect(const ge_ppu_obj *o,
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

/* Decode every planned sprite into a T8 scratch (sw x sh, row-major), so one
 * 256-entry OBJ CLUT serves 4 and 8 bpp.  `oam` is the 512-halfword table the
 * affine parameter sets live in.  Returns 0 when all fit, -1 when the scratch
 * ran out (the caller then falls back; the check cannot know the packing).
 * *out_used_h (optional) receives the shelf-packed height actually used, 0
 * with no sprites, so the caller can write back only those lines. */
static inline int ge_ppu_decode_objs(ge_ppu_plan *p, const uint8_t *vram,
                                     const uint16_t *oam,
                                     uint8_t *scratch, int sw, int sh,
                                     int *out_used_h)
{
   int i, x = 0, y = 0, rh = 0;

   for (i = 0; i < p->nobj; i++)
   {
      ge_ppu_obj *o = &p->obj[i];
      int x0, y0, x1, y1, tx, ty;
      if (!ge_ppu_obj_rect(o, &x0, &y0, &x1, &y1))
         return -1;
      o->vis_w = (uint8_t)(x1 - x0);
      o->vis_h = (uint8_t)(y1 - y0);
      if (x + o->vis_w > sw)
      {
         x = 0;
         y += rh;
         rh = 0;
      }
      if (y + o->vis_h > sh)
         return -1;
      o->tex_x = (uint16_t)x;
      o->tex_y = (uint16_t)y;
      if (o->affine)
      {
         /* render_affine_object() of video.cc, pixel for pixel: the sprite's
          * centre is its reference point, the matrix maps screen deltas to
          * source coordinates (8.8 fixed point). */
         int32_t dx  = (int16_t)oam[o->aff_param * 16 + 3];
         int32_t dmx = (int16_t)oam[o->aff_param * 16 + 7];
         int32_t dy  = (int16_t)oam[o->aff_param * 16 + 11];
         int32_t dmy = (int16_t)oam[o->aff_param * 16 + 15];
         int32_t mid_x = ((o->affine == 2 ? o->w * 2 : o->w) >> 1);
         int32_t mid_y = ((o->affine == 2 ? o->h * 2 : o->h) >> 1);
         for (ty = 0; ty < o->vis_h; ty++)
         {
            int32_t yd = (y0 + ty) - (o->y + mid_y);
            int32_t xd0 = x0 - (o->x + mid_x);
            int32_t sx = ((int32_t)o->w << 7) + yd * dmx + xd0 * dx;
            int32_t sy = ((int32_t)o->h << 7) + yd * dmy + xd0 * dy;
            uint8_t *row = scratch + (size_t)(y + ty) * sw + x;
            for (tx = 0; tx < o->vis_w; tx++)
            {
               uint32_t ux = (uint32_t)(sx >> 8);
               uint32_t uy = (uint32_t)(sy >> 8);
               row[tx] = (ux < o->w && uy < o->h)
                  ? (uint8_t)ge_ppu_obj_index(vram, o, (int)ux, (int)uy,
                                             p->obj_1d)
                  : 0u;
               sx += dx;
               sy += dy;
            }
         }
      }
      else
      {
         /* The regular sprite, hoisted: the tile row's byte offset once per
          * row, then a byte walk per pixel (bit-identical to
          * ge_ppu_obj_index() above, which the test cross-checks). */
         uint32_t base_off = (uint32_t)o->tile * 32u;
         uint32_t tile_bsize = o->bpp == 8 ? 64u : 32u;
         uint32_t pitch = p->obj_1d ? (uint32_t)(o->w >> 3) * tile_bsize
                                   : 1024u;
         for (ty = 0; ty < o->vis_h; ty++)
         {
            int sy = y0 + ty;
            int uy = (o->flip & 2) ? o->h - 1 - (sy - o->y) : sy - o->y;
            uint32_t row_off = base_off + (uint32_t)(uy >> 3) * pitch +
                               (uint32_t)(uy & 7) * (o->bpp == 8 ? 8u : 4u);
            uint8_t *drow = scratch + (size_t)(y + ty) * sw + x;
            for (tx = 0; tx < o->vis_w; tx++)
            {
               int sx = x0 + tx;
               int ux = (o->flip & 1) ? o->w - 1 - (sx - o->x) : sx - o->x;
               uint32_t off = row_off + (uint32_t)(ux >> 3) * tile_bsize +
                              (uint32_t)((ux & 7) >> (o->bpp == 8 ? 0 : 1));
               uint8_t byte = vram[0x10000u + (off & 0x7FFFu)];
               uint32_t idx;
               if (o->bpp == 8)
                  idx = byte;
               else
               {
                  idx = (uint32_t)(byte >> (((ux & 1) ? 1 : 0) * 4)) & 0xFu;
                  idx = idx ? (uint32_t)o->bank * 16u + idx : 0u;
               }
               drow[tx] = (uint8_t)idx;
            }
         }
      }
      x += o->vis_w;
      if (o->vis_h > rh)
         rh = o->vis_h;
   }
   if (out_used_h)
      *out_used_h = p->nobj ? y + rh : 0;
   return 0;
}

/* THE CHECK: fill *plan and return the GE_WHY_* mask (0 = draw it on the GE).
 * Reads only the capture and the line-160 memory; no PSP call. */
static inline uint32_t ge_ppu_check_mode4(const ge_ppu_input *in,
                                          ge_ppu_plan *plan)
{
   uint32_t why = 0, k;
   uint16_t d0;
   int y, i;

   if (!in->log || (in->log_flags & GE_LOGF_OVERFLOW))
      why |= GE_WHY_LOG;
   d0 = in->ioregs[0][GE_REG_DISPCNT];
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      const uint16_t *r = in->ioregs[y];
      uint16_t d = r[GE_REG_DISPCNT];
      if ((d & 7u) != 4u)
         why |= GE_WHY_MODE;
      if (!(d & 0x0400u))
         why |= GE_WHY_BG2;
      if (d & 0x0080u)
         why |= GE_WHY_BLANK;
      if (d & 0xE000u)
         why |= GE_WHY_WIN;
      if ((d ^ d0) & 0x0010u)
         why |= GE_WHY_MODE;               /* the bitmap page changed */
      if ((d ^ d0) & 0x1000u)
         why |= GE_WHY_OBJ_DISPCNT;        /* OBJ enabled mid-frame  */
      if ((d ^ d0) & 0x0040u)
         why |= GE_WHY_OBJ_DISPCNT;        /* 1D/2D mapping changed  */
      if (r[GE_REG_BG2CNT] & 0x40u)
         why |= GE_WHY_MOSAIC;
      if (r[GE_REG_BLDCNT] & 0xC0u)
         why |= GE_WHY_BLD;
      if (r[GE_REG_BG2PA] != 0x0100u || r[GE_REG_BG2PB] != 0u ||
          r[GE_REG_BG2PC] != 0u || r[GE_REG_BG2PD] != 0x0100u)
         why |= GE_WHY_AFFINE;
      if (in->affine_line &&
          (in->affine_line[y][0] != 0 || in->affine_line[y][2] != (y << 8)))
         why |= GE_WHY_AFFINE;
   }
   if (in->affine_seed[0] != 0 || in->affine_seed[2] != 0)
      why |= GE_WHY_AFFINE;

   /* The mid-frame log: what the GE path can follow. */
   for (k = 0; k < in->log_n; k++)
   {
      const ge_ppu_log_entry *e = &in->log[k];
      uint32_t region = ge_ppu_log_region(e), idx = ge_ppu_log_index(e);
      if (region == GE_LOG_VRAM)
      {
         uint32_t b = idx * 4u;
         uint32_t vis = (d0 & 0x10u) ? 0xA000u : 0x0000u;
         if (b >= vis && b < vis + 0x9600u)
            why |= GE_WHY_VRAMLOG;
         if ((d0 & 0x1000u) && b >= 0x10000u && b < 0x18000u)
            why |= GE_WHY_VRAMLOG;
      }
      else if (region == GE_LOG_OAM || region == GE_LOG_OAMREP)
      {
         if (d0 & 0x1000u)
            why |= GE_WHY_OAMLOG;
      }
   }

   plan->bg2_prio = in->ioregs[0][GE_REG_BG2CNT] & 3;
   plan->obj_1d = (d0 & 0x0040u) != 0;
   plan->obj_on = (d0 & 0x1000u) != 0;
   plan->st_obj = 0;
   plan->obj_pal_varies = 0;
   plan->pal0_moves = 0;
   for (k = 0; k < in->log_n; k++)
      if (ge_ppu_log_region(&in->log[k]) == GE_LOG_PAL &&
          ge_ppu_log_line(&in->log[k]) < GE_PPU_LINES)
      {
         if (ge_ppu_log_index(&in->log[k]) >= 256)
            plan->obj_pal_varies = 1;
         if (ge_ppu_log_index(&in->log[k]) == 0 &&
             ge_ppu_log_line(&in->log[k]) > 0)
            plan->pal0_moves = 1;
      }
   ge_ppu_pal_plan(in->log, in->log_n, in->palette, &plan->bands,
                   plan->pal0);

   plan->nobj = 0;
   if (plan->obj_on)
   {
      /* OBJ mosaic is only real when REG_MOSAIC gives it a size (video.cc
       * checks the same: games enable the bit with size 0). */
      int obj_mosaic = 0;
      for (y = 0; y < GE_PPU_LINES; y++)
         if (in->ioregs[y][GE_REG_MOSAIC] & 0xFF00u)
            obj_mosaic = 1;
      for (i = 0; i < 128; i++)
      {
         int r = ge_ppu_obj_parse(in->oam, i, plan->obj_1d, d0, obj_mosaic,
                                  &plan->obj[plan->nobj], &why);
         if (r < 0)
         {
            /* visible but unsupported: the parse set the mask */
         }
         else if (r > 0)
         {
            if (plan->obj[plan->nobj].st)
            {
               uint16_t bt = in->ioregs[0][GE_REG_BLDCNT];
               /* 2nd target: bit 8 backdrop, bit 11 BG2. */
               if (!(bt & 0x0900u))
                  why |= GE_WHY_BLD;
               plan->st_obj = 1;
            }
            plan->nobj++;
         }
      }
   }
   /* A semi-transparent OBJ is drawn with one EVA/EVB pair and one target
    * mask; per-line changes of either are not followed. */
   if (plan->st_obj)
   {
      uint16_t b0 = in->ioregs[0][GE_REG_BLDCNT];
      uint16_t a0 = in->ioregs[0][GE_REG_BLDALPHA];
      for (y = 0; y < GE_PPU_LINES; y++)
         if (in->ioregs[y][GE_REG_BLDCNT] != b0 ||
             in->ioregs[y][GE_REG_BLDALPHA] != a0)
            why |= GE_WHY_BLD;
   }
   return why;
}

#endif /* GE_PPU_H */
