/* test_ge_ppu.c -- the GE PPU's frame plan (psp/ge_ppu.h) on the host:
 * Mode 4 eligibility, the palette bands recovered from the mid-frame log,
 * the log regions that are safe to ignore and the ones that force a
 * fallback, and the sprite parse/decode rules.
 *
 * The model is video.cc's own reading of the same capture (render_scanline_
 * bitmap's Mode 4 arm over fill_line_background, and render_sprite's tile
 * arithmetic), written out here independently of the header. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../psp/ge_ppu.h"

static int fails;

#define CHECK(c, msg) \
   do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); } } while (0)

static uint16_t ioregs[GE_PPU_LINES][GE_PPU_IOREGS];
static int32_t  affine_seed[4];
static int32_t  affine_line[GE_PPU_LINES][4];
static uint16_t pal_end[512];
static uint16_t oam[512];
static ge_ppu_log_entry logbuf[256];
static ge_ppu_plan plan;

/* An eligible frame: one plain BG2 bitmap, identity affine, no effects. */
static void setup(void)
{
   int y;
   memset(ioregs, 0, sizeof(ioregs));
   memset(oam, 0, sizeof(oam));
   memset(logbuf, 0, sizeof(logbuf));
   memset(affine_seed, 0, sizeof(affine_seed));
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x0404;      /* BG2 on, mode 4 */
      ioregs[y][GE_REG_BG2PA] = 0x0100;
      ioregs[y][GE_REG_BG2PD] = 0x0100;
      affine_line[y][0] = 0;
      affine_line[y][2] = y << 8;
   }
   for (y = 0; y < 512; y++)
      pal_end[y] = (uint16_t)(0x100 + y);
}

static uint32_t check(uint32_t log_n, uint32_t log_flags)
{
   ge_ppu_input in;
   in.ioregs      = ioregs;
   in.affine_seed = affine_seed;
   in.affine_line = affine_line;
   in.log         = logbuf;
   in.log_n       = log_n;
   in.log_flags   = log_flags;
   in.palette     = pal_end;
   in.oam         = oam;
   return ge_ppu_check_mode4(&in, &plan);
}

static void entry(uint32_t line, uint32_t region, uint32_t idx,
                  uint32_t old_v, uint32_t new_v)
{
   logbuf[0].tag = line | (region << 8) | (idx << 10);
   logbuf[0].old_v = old_v;
   logbuf[0].new_v = new_v;
}

static void test_clean(void)
{
   setup();
   CHECK(check(0, 0) == 0, "a clean Mode 4 frame is refused");
   CHECK(plan.bands.n == 1 && plan.bands.y0[0] == 0, "one band for a clean frame");
   CHECK(plan.bands.k0[0] == 0, "clean frame's first cursor");
   CHECK(memcmp(plan.pal0, pal_end, sizeof(pal_end)) == 0,
         "clean frame's line-0 palette");
   CHECK(plan.nobj == 0, "no sprites without OBJ");
   CHECK(plan.bg2_prio == 0, "BG2 priority read");
}

static void test_obj(void)
{
   int y;
   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   /* y=20, x=30, 32x16 (wide, size 2), 4 bpp bank 3, priority 1, tile 512 */
   oam[0] = (uint16_t)(20 | (1 << 14));   /* y, wide shape */
   oam[1] = (uint16_t)(30 | (2 << 14) | 0x1000);   /* x, size, hflip */
   oam[2] = (uint16_t)(0x200 | (1 << 10) | (3 << 12));  /* tile, prio, bank */
   CHECK(check(0, 0) == 0, "Mode 4 + OBJ refused");
   CHECK(plan.nobj == 1, "one visible sprite");
   CHECK(plan.obj[0].x == 30 && plan.obj[0].y == 20, "sprite position");
   CHECK(plan.obj[0].w == 32 && plan.obj[0].h == 16, "sprite size");
   CHECK(plan.obj[0].bpp == 4 && plan.obj[0].bank == 3, "4 bpp bank");
   CHECK(plan.obj[0].prio == 1 && plan.obj[0].flip == 1, "priority and flip");
   CHECK(plan.obj[0].st == 0, "opaque sprite");
   CHECK(plan.obj[0].oam == 0, "OAM number kept");
   /* A wrapped sprite: x = 500 is -12, y = 250 is -6. */
   oam[1] = (uint16_t)(500 | (2 << 14));
   oam[0] = 250;
   CHECK(check(0, 0) == 0, "wrapped sprite refused");
   CHECK(plan.nobj == 1 && plan.obj[0].x == -12 && plan.obj[0].y == -6,
         "9-bit X / 8-bit Y wrap");
}

static void test_pal_bands(void)
{
   uint32_t why;
   setup();
   /* line 0: pal[7] 0x107 -> 0x707; line 50: pal[3] 0x103 -> 0xAAA;
    * line 100: pal[3] 0xAAA -> 0xBBB.  The end palette is the line-160 one. */
   pal_end[7] = 0x707;
   pal_end[3] = 0xBBB;
   logbuf[0].tag = 0 | (GE_LOG_PAL << 8) | (7u << 10);
   logbuf[0].old_v = 0x107; logbuf[0].new_v = 0x707;
   logbuf[1].tag = 50 | (GE_LOG_PAL << 8) | (3u << 10);
   logbuf[1].old_v = 0x103; logbuf[1].new_v = 0xAAA;
   logbuf[2].tag = 100 | (GE_LOG_PAL << 8) | (3u << 10);
   logbuf[2].old_v = 0xAAA; logbuf[2].new_v = 0xBBB;
   why = check(3, 0);
   CHECK(why == 0, "mid-frame palette writes refused");
   CHECK(plan.bands.n == 3, "three palette bands");
   CHECK(plan.bands.y0[0] == 0 && plan.bands.y0[1] == 50 &&
         plan.bands.y0[2] == 100, "band starts");
   CHECK(plan.bands.k0[0] == 1 && plan.bands.k0[1] == 2 &&
         plan.bands.k0[2] == 3, "band cursors");
   CHECK(plan.pal0[7] == 0x707, "line 0 draws with its own write");
   CHECK(plan.pal0[3] == 0x103, "line 0 keeps the value of line 50's old_v");
   /* Replay to each band, as the renderer does, and compare. */
   {
      uint16_t pal[512];
      uint32_t k = plan.bands.k0[0];
      int b;
      memcpy(pal, plan.pal0, sizeof(pal));
      CHECK(pal[3] == 0x103 && pal[7] == 0x707, "band 0 palette");
      for (b = 1; b < plan.bands.n; b++)
      {
         while (k < plan.bands.k0[b])
         {
            uint32_t idx = ge_ppu_log_index(&logbuf[k]);
            if (ge_ppu_log_region(&logbuf[k]) == GE_LOG_PAL)
               pal[idx] = (uint16_t)logbuf[k].new_v;
            k++;
         }
         if (b == 1)
            CHECK(pal[3] == 0xAAA && pal[7] == 0x707, "band 1 palette");
         else
            CHECK(pal[3] == 0xBBB, "band 2 palette");
      }
   }
}

static void test_log_regions(void)
{
   setup();
   /* hidden Mode 4 page (page 0 shown, write at 0xA000), OBJ off */
   entry(40, GE_LOG_VRAM, 0xA000 / 4, 0, 0);
   CHECK(check(1, 0) == 0, "hidden-page VRAM write refused");
   /* the visible page */
   entry(40, GE_LOG_VRAM, 0x100 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "visible-page VRAM write accepted");
   /* OBJ VRAM with OBJ off is ignored, with OBJ on it is not */
   entry(40, GE_LOG_VRAM, 0x14000 / 4, 0, 0);
   CHECK(check(1, 0) == 0, "OBJ VRAM write refused with OBJ off");
   {
      int y;
      for (y = 0; y < GE_PPU_LINES; y++)
         ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   }
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "OBJ VRAM write accepted with OBJ on");
   /* page 1 shown: its visible range is the one that matters */
   setup();
   {
      int y;
      for (y = 0; y < GE_PPU_LINES; y++)
         ioregs[y][GE_REG_DISPCNT] |= 0x0010;
   }
   entry(40, GE_LOG_VRAM, 0xA000 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "page 1 visible write accepted");
   entry(40, GE_LOG_VRAM, 0x0000 / 4, 0, 0);
   CHECK(check(1, 0) == 0, "page 0 write refused while page 1 shows");
   /* OAM: only refused with OBJ on */
   setup();
   entry(40, GE_LOG_OAM, 0, 0, 0);
   CHECK(check(1, 0) == 0, "OAM log refused with OBJ off");
   {
      int y;
      for (y = 0; y < GE_PPU_LINES; y++)
         ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   }
   CHECK(check(1, 0) == GE_WHY_OAMLOG, "OAM log accepted with OBJ on");
   entry(40, GE_LOG_OAMREP, 0, 0, 0);
   CHECK(check(1, 0) == GE_WHY_OAMLOG, "OAMREP log accepted with OBJ on");
   /* overflow */
   setup();
   CHECK(check(0, GE_LOGF_OVERFLOW) == GE_WHY_LOG, "overflowed log accepted");
}

static void test_reg_refusals(void)
{
   setup();
   ioregs[50][GE_REG_DISPCNT] |= 0x2000;
   CHECK(check(0, 0) == GE_WHY_WIN, "WIN0 accepted");
   setup();
   ioregs[50][GE_REG_DISPCNT] |= 0x0080;
   CHECK(check(0, 0) == GE_WHY_BLANK, "forced blank accepted");
   setup();
   ioregs[50][GE_REG_DISPCNT] &= (uint16_t)~0x0400u;
   CHECK(check(0, 0) == GE_WHY_BG2, "BG2 off accepted");
   setup();
   ioregs[50][GE_REG_DISPCNT] = (uint16_t)((ioregs[50][GE_REG_DISPCNT] & ~7u) | 5u);
   CHECK(check(0, 0) == GE_WHY_MODE, "Mode 5 accepted");
   setup();
   ioregs[50][GE_REG_DISPCNT] ^= 0x0010;
   CHECK(check(0, 0) == GE_WHY_MODE, "page change accepted");
   setup();
   ioregs[50][GE_REG_BG2CNT] |= 0x40;
   CHECK(check(0, 0) == GE_WHY_MOSAIC, "BG2 mosaic accepted");
   setup();
   ioregs[50][GE_REG_BLDCNT] = 0x40;
   CHECK(check(0, 0) == GE_WHY_BLD, "brightness effect accepted");
   setup();
   ioregs[50][GE_REG_BG2PA] = 0x0080;
   CHECK(check(0, 0) == GE_WHY_AFFINE, "scaled BG2 accepted");
   setup();
   affine_line[77][2] += 0x100;
   CHECK(check(0, 0) == GE_WHY_AFFINE, "per-line Y reload accepted");
   setup();
   affine_seed[0] = 0x100;
   CHECK(check(0, 0) == GE_WHY_AFFINE, "BG2X seed accepted");
}

static void test_obj_refusals(void)
{
   int y;
   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   oam[1] = 10;
   oam[2] = 0x200;
   oam[0] = 10;
   oam[0] |= 0x0100;                      /* affine */
   CHECK(check(0, 0) == 0, "affine OBJ refused");
   CHECK(plan.nobj == 1 && plan.obj[0].affine == 1, "affine OBJ not planned");
   oam[0] |= 0x0200;                      /* affine double-size */
   CHECK(check(0, 0) == 0, "double-size OBJ refused");
   CHECK(plan.nobj == 1 && plan.obj[0].affine == 2, "double-size not planned");
   oam[0] = (uint16_t)(10 | (2 << 10));   /* OBJ window */
   CHECK(check(0, 0) == GE_WHY_OBJ, "OBJ window accepted");
   oam[0] = (uint16_t)(10 | 0x1000);      /* mosaic, REG_MOSAIC = 0 */
   CHECK(check(0, 0) == 0, "mosaic with size 0 refused");
   ioregs[80][GE_REG_MOSAIC] = 0x0100;    /* OBJ mosaic size 1 */
   CHECK(check(0, 0) == GE_WHY_OBJ, "active mosaic OBJ accepted");
   ioregs[80][GE_REG_MOSAIC] = 0;
   /* a disabled sprite is not checked */
   oam[0] = (uint16_t)(10 | 0x0200);
   CHECK(check(0, 0) == 0, "disabled OBJ refused");
   /* semi-transparent OBJ: needs BG2 or the backdrop in the 2nd target */
   oam[0] = (uint16_t)(10 | (1 << 10));
   CHECK(check(0, 0) == GE_WHY_BLD, "ST-OBJ with no 2nd target accepted");
   ioregs[0][GE_REG_BLDCNT] = 0x0800;     /* 2nd target: BG2 */
   {
      int ln;
      for (ln = 0; ln < GE_PPU_LINES; ln++)
         ioregs[ln][GE_REG_BLDCNT] = 0x0800;
   }
   CHECK(check(0, 0) == 0, "ST-OBJ over BG2 refused");
   CHECK(plan.st_obj == 1, "ST-OBJ flagged");
   ioregs[50][GE_REG_BLDALPHA] = 0x0808;  /* a per-line EVA/EVB change */
   CHECK(check(0, 0) == GE_WHY_BLD, "per-line BLDALPHA accepted");
}

static void test_obj_dispcnt(void)
{
   int y;
   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   ioregs[70][GE_REG_DISPCNT] ^= 0x1000;  /* OBJ off on one line */
   CHECK(check(0, 0) == GE_WHY_OBJ_DISPCNT, "mid-frame OBJ enable accepted");
   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   ioregs[70][GE_REG_DISPCNT] ^= 0x0040;  /* 1D/2D mapping change */
   CHECK(check(0, 0) == GE_WHY_OBJ_DISPCNT, "mid-frame OBJ mapping accepted");
}

static void test_decode(void)
{
   int y, x;
   static uint8_t scratch[256 * 64];
   int used_h = -1;

   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   /* 8x8 4 bpp, bank 2, tile 512, at (4, 6) */
   oam[0] = 6;
   oam[1] = 4;
   oam[2] = (uint16_t)(0x200 | (2 << 12));
   memset(scratch, 0xEE, sizeof(scratch));
   /* The tile: row r has pixels 1..8 (nibbles), so each byte is 0x21 etc. */
   {
      static uint8_t vram[1024 * 96];
      uint8_t *tile = vram + 0x10000 + 512 * 32;
      memset(vram, 0, sizeof(vram));
      for (y = 0; y < 8; y++)
         for (x = 0; x < 4; x++)
            tile[y * 4 + x] = (uint8_t)(0x21 * (x + 1));  /* pixels 1,2 / 3,4 ... */
      CHECK(check(0, 0) == 0, "decode frame refused");
      CHECK(ge_ppu_decode_objs(&plan, vram, oam, scratch, 256, 64,
                               &used_h) == 0,
            "sprite did not fit the scratch");
      CHECK(used_h == 8, "used height of one 8x8 sprite");
      for (y = 0; y < 8; y++)
         for (x = 0; x < 8; x++)
         {
            /* nibble of the tile byte: even x is the low nibble */
            uint8_t b = (uint8_t)(0x21 * ((x / 2) + 1));
            uint8_t pix = (x & 1) ? (uint8_t)(b >> 4) : (uint8_t)(b & 0xF);
            uint8_t want = (uint8_t)(2 * 16 + pix);
            CHECK(scratch[y * 256 + x] == want, "decoded 4 bpp pixel");
         }
      for (x = 8; x < 256; x++)
         CHECK(scratch[x] == 0xEE, "decode wrote past the sprite");
   }
   /* 8 bpp: the same tile read as bytes, palette index unchanged */
   {
      static uint8_t vram[1024 * 96];
      uint8_t *tile = vram + 0x10000 + 512 * 32;
      memset(vram, 0, sizeof(vram));
      memset(scratch, 0xEE, sizeof(scratch));
      oam[0] = 0x2000;                 /* 8 bpp */
      for (y = 0; y < 8; y++)
         for (x = 0; x < 8; x++)
            tile[y * 8 + x] = (uint8_t)(y * 8 + x + 1);
      CHECK(check(0, 0) == 0, "8 bpp decode frame refused");
      CHECK(ge_ppu_decode_objs(&plan, vram, oam, scratch, 256, 64,
                               &used_h) == 0,
            "8 bpp sprite did not fit");
      for (y = 0; y < 8; y++)
         for (x = 0; x < 8; x++)
            CHECK(scratch[y * 256 + x] == (uint8_t)(y * 8 + x + 1),
                  "decoded 8 bpp pixel");
   }
}

/* Affine OBJ decoding against render_affine_object()'s own arithmetic: the
 * sprite centre is the reference point and the parameter set's matrix maps
 * screen deltas to source pixels. */
static void test_affine_decode(void)
{
   static uint8_t vram[1024 * 96];
   static uint8_t scratch[256 * 256];
   ge_ppu_obj *o;
   int y, x, used_h = -1;

   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   memset(vram, 0, sizeof(vram));
   /* 8x8 4 bpp, bank 0, tile 512, affine, parameter set 1, at (0, 0) */
   oam[0] = 0x0100;
   oam[1] = (uint16_t)(1 << 9);
   oam[2] = 0x200;
   oam[16 + 3]  = 0x0000;      /* dx  */
   oam[16 + 7]  = 0x0100;      /* dmx */
   oam[16 + 11] = 0xFF00;      /* dy = -0x100 */
   oam[16 + 15] = 0x0000;      /* dmy */
   {
      uint8_t *tile = vram + 0x10000 + 512 * 32;
      for (y = 0; y < 8; y++)
         for (x = 0; x < 8; x += 2)
            tile[y * 4 + x / 2] =
               (uint8_t)((((x + y) & 7) + 1) | ((((x + 1 + y) & 7) + 1) << 4));
   }
   memset(scratch, 0xEE, sizeof(scratch));
   CHECK(check(0, 0) == 0, "affine decode frame refused");
   CHECK(ge_ppu_decode_objs(&plan, vram, oam, scratch, 256, 256,
                            &used_h) == 0, "affine sprite did not fit");
   CHECK(used_h == 8, "affine used height");
   o = &plan.obj[0];
   CHECK(scratch[4 * 256 + 4] == (uint8_t)ge_ppu_obj_index(vram, o, 4, 4, plan.obj_1d),
         "affine centre");
   CHECK(scratch[4 * 256 + 5] == (uint8_t)ge_ppu_obj_index(vram, o, 4, 3, plan.obj_1d),
         "affine +x samples -y (90 degrees)");
   CHECK(scratch[4 * 256 + 3] == (uint8_t)ge_ppu_obj_index(vram, o, 4, 5, plan.obj_1d),
         "affine -x samples +y (90 degrees)");

   /* double size: 16x16 on screen, centre at (8, 8), source 8x8 */
   oam[0] = (uint16_t)(0x0100 | 0x0200);
   memset(scratch, 0xEE, sizeof(scratch));
   CHECK(check(0, 0) == 0, "double-size frame refused");
   CHECK(ge_ppu_decode_objs(&plan, vram, oam, scratch, 256, 256,
                            &used_h) == 0, "double-size sprite did not fit");
   CHECK(used_h == 16, "double-size used height");
   o = &plan.obj[0];
   CHECK(scratch[8 * 256 + 8] == (uint8_t)ge_ppu_obj_index(vram, o, 4, 4, plan.obj_1d),
         "double-size centre");
   CHECK(scratch[0] == 0, "double-size corner is not transparent");

   /* scale by two on the x axis and the y axis (dx/dmy = 0.5) */
   oam[16 + 3] = 0x0080;       /* dx  */
   oam[16 + 7] = 0x0000;       /* dmx */
   oam[16 + 11] = 0x0000;      /* dy  */
   oam[16 + 15] = 0x0080;      /* dmy */
   memset(scratch, 0xEE, sizeof(scratch));
   CHECK(check(0, 0) == 0, "scaled frame refused");
   CHECK(ge_ppu_decode_objs(&plan, vram, oam, scratch, 256, 256,
                            &used_h) == 0, "scaled sprite did not fit");
   o = &plan.obj[0];
   CHECK(scratch[8 * 256 + 10] == (uint8_t)ge_ppu_obj_index(vram, o, 5, 4, plan.obj_1d),
         "2x scale samples +1 x");
   CHECK(scratch[10 * 256 + 8] == (uint8_t)ge_ppu_obj_index(vram, o, 4, 5, plan.obj_1d),
         "2x scale samples +1 y");
}

static void test_scratch(void)
{
   static uint8_t vram[1024 * 96];
   static uint8_t small[256 * 4];
   int y, used_h = -1;

   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   memset(vram, 0, sizeof(vram));
   oam[0] = 0; oam[1] = 0; oam[2] = 0x200;
   CHECK(check(0, 0) == 0, "scratch frame refused");
   CHECK(ge_ppu_decode_objs(&plan, vram, oam, small, 256, 4, &used_h) == -1,
         "an 8x8 sprite fit in 4 rows");
}

/* The hoisted regular decode must be bit-identical to ge_ppu_obj_index(),
 * over random sprites: every shape/size, 4/8 bpp, both mappings, both flips,
 * palette banks, offscreen and wrapped positions. */
static void test_fast_decode_matches(void)
{
   static uint8_t vram[1024 * 96];
   static uint8_t scratch[256 * 256];
   unsigned s = 12345, i;
   int n, y, x;

   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   for (i = 0; i < sizeof(vram); i++)
   {
      s = s * 1664525u + 1013904223u;
      vram[i] = (uint8_t)(s >> 24);
   }
   for (n = 0; n < 64; n++)
   {
      ge_ppu_obj *o;
      int x0, y0, x1, y1;
      s = s * 1664525u + 1013904223u;
      oam[0] = (uint16_t)(((s >> 16) & 0xFF) | ((n % 3) << 14)); /* y, shape */
      oam[1] = (uint16_t)(20 | (((n / 3) % 4) << 14) |
                         (((n >> 2) & 3) << 12));       /* x, size, flips */
      oam[2] = (uint16_t)((512 + (n * 7) % 512) |
                         ((n & 0xF) << 12) | ((n & 1) << 13));
      ioregs[0][GE_REG_DISPCNT] =
         (uint16_t)((ioregs[0][GE_REG_DISPCNT] & ~0x0040u) |
                    (((n >> 1) & 1) << 6));
      for (y = 0; y < GE_PPU_LINES; y++)
         ioregs[y][GE_REG_DISPCNT] =
            (uint16_t)((ioregs[y][GE_REG_DISPCNT] & ~0x0040u) |
                       (((n >> 1) & 1) << 6));
      CHECK(check(0, 0) == 0, "random decode frame refused");
      if (plan.nobj != 1)
         continue;                     /* random y can put it offscreen */
      CHECK(ge_ppu_decode_objs(&plan, vram, oam, scratch, 256, 256,
                               NULL) == 0, "random sprite did not fit");
      o = &plan.obj[0];
      if (!ge_ppu_obj_rect(o, &x0, &y0, &x1, &y1))
         continue;
      for (y = y0; y < y1; y++)
         for (x = x0; x < x1; x++)
         {
            int ux, uy;
            uint8_t want;
            ge_ppu_obj_src(o, x, y, &ux, &uy);
            want = (uint8_t)ge_ppu_obj_index(vram, o, ux, uy, plan.obj_1d);
            CHECK(scratch[(o->tex_y + y - y0) * 256 + o->tex_x + x - x0] == want,
                  "fast decode differs from ge_ppu_obj_index");
         }
   }
}

int main(void)
{
   test_clean();
   test_obj();
   test_pal_bands();
   test_log_regions();
   test_reg_refusals();
   test_obj_refusals();
   test_obj_dispcnt();
   test_decode();
   test_affine_decode();
   test_fast_decode_matches();
   test_scratch();
   if (fails)
   {
      printf("test_ge_ppu: %d FAIL\n", fails);
      return 1;
   }
   printf("test_ge_ppu: ok (Mode 4 plan, palette bands, log regions, "
          "OBJ parse/decode, affine OBJ, scratch)\n");
   return 0;
}
