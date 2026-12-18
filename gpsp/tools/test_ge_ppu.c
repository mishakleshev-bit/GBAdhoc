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

/* An eligible bitmap frame of `mode`, showing `page` (Modes 4/5). */
static void setup_mode(unsigned mode, unsigned page)
{
   int y;
   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] = (uint16_t)(0x0400u | mode | (page ? 0x10u : 0u));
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
   ioregs[50][GE_REG_BLDCNT] = 0x41;
   ioregs[80][GE_REG_BLDCNT] = 0x80;
   CHECK(check(0, 0) == GE_WHY_BLD, "brightness effect accepted");
   CHECK(plan.bldc == ((50u << 16) | 0x41u), "first blend refusal");
   ioregs[0][GE_REG_BLDCNT] = 0x2044;
   CHECK(check(0, 0) == GE_WHY_BLD && plan.bldc == 0x2044, "line 0 refusal");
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
   {
      static const uint16_t targets[] = { 0x0400, 0x2000, 0x2400, 0x0900 };
      unsigned i;
      int ln;
      for (i = 0; i < sizeof(targets) / sizeof(targets[0]); i++)
      {
         uint32_t want = targets[i] == 0x0900 ? GE_WHY_BLD : 0;
         for (ln = 0; ln < GE_PPU_LINES; ln++)
            ioregs[ln][GE_REG_BLDCNT] = targets[i];
         CHECK(check(0, 0) == want, "ST-OBJ 2nd-target eligibility");
         CHECK(plan.st_obj == 1, "ST-OBJ flagged");
         CHECK(plan.bldc == (want ? targets[i] : 0), "ST-OBJ refusal diagnostic");
      }
      for (ln = 0; ln < GE_PPU_LINES; ln++)
         ioregs[ln][GE_REG_BLDCNT] = 0x2400;
   }
   ioregs[50][GE_REG_BLDALPHA] = 0x0808;  /* a per-line EVA/EVB change */
   ioregs[80][GE_REG_BLDCNT] |= 0x40;
   CHECK(check(0, 0) == GE_WHY_BLD, "per-line BLDALPHA accepted");
   CHECK(plan.bldc == ((50u << 16) | 0x2400u), "earlier ST-OBJ refusal");
   ioregs[0][GE_REG_BLDCNT] = 0x10;
   CHECK(check(0, 0) == GE_WHY_BLD && plan.bldc == 0x10,
         "line 0 ST-OBJ target refusal");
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

static void test_mode3(void)
{
   setup_mode(3, 0);
   CHECK(check(0, 0) == 0, "a clean Mode 3 frame is refused");
   CHECK(plan.mode == 3, "Mode 3 planned");
   CHECK(plan.bands.n == 1, "one band for a clean Mode 3 frame");
   /* Mode 3 has no bitmap page: bit 4 is ignored, changing it changes nothing */
   ioregs[50][GE_REG_DISPCNT] ^= 0x0010;
   CHECK(check(0, 0) == 0, "Mode 3 page bit refused");
   /* BG2 off, mosaic, windows, forced blank and a scaled BG2 all refuse */
   setup_mode(3, 0);
   ioregs[50][GE_REG_DISPCNT] &= (uint16_t)~0x0400u;
   CHECK(check(0, 0) == GE_WHY_BG2, "Mode 3 BG2 off accepted");
   setup_mode(3, 0);
   ioregs[50][GE_REG_BG2CNT] |= 0x40;
   CHECK(check(0, 0) == GE_WHY_MOSAIC, "Mode 3 BG2 mosaic accepted");
   setup_mode(3, 0);
   ioregs[50][GE_REG_DISPCNT] |= 0x2000;
   CHECK(check(0, 0) == GE_WHY_WIN, "Mode 3 window accepted");
   setup_mode(3, 0);
   ioregs[50][GE_REG_DISPCNT] |= 0x0080;
   CHECK(check(0, 0) == GE_WHY_BLANK, "Mode 3 forced blank accepted");
   setup_mode(3, 0);
   ioregs[50][GE_REG_BG2PA] = 0x0080;
   CHECK(check(0, 0) == GE_WHY_AFFINE, "Mode 3 scaled BG2 accepted");
   /* another mode on one line refuses */
   setup_mode(3, 0);
   ioregs[50][GE_REG_DISPCNT] = (uint16_t)((ioregs[50][GE_REG_DISPCNT] & ~7u) | 4u);
   CHECK(check(0, 0) == GE_WHY_MODE, "Mode 4 line inside Mode 3 accepted");
   /* The bitmap is 240x160x2 = 0x12C00 bytes: a write inside it refuses, one
    * past it is ignored. */
   setup_mode(3, 0);
   entry(40, GE_LOG_VRAM, 0x12BF0 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "Mode 3 bitmap write ignored");
   entry(40, GE_LOG_VRAM, 0x12C00 / 4, 0, 0);
   CHECK(check(1, 0) == 0, "Mode 3 write past the bitmap refused");
   /* OBJ VRAM is 0x10000..0x18000: ignored with OBJ off, refused with it on */
   entry(40, GE_LOG_VRAM, 0x14000 / 4, 0, 0);
   CHECK(check(1, 0) == 0, "Mode 3 OBJ VRAM write refused with OBJ off");
   {
      int y;
      for (y = 0; y < GE_PPU_LINES; y++)
         ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   }
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "Mode 3 OBJ VRAM write accepted with OBJ on");
   /* In bitmap modes OBJ tiles 0-511 do not exist */
   setup_mode(3, 0);
   {
      int y;
      for (y = 0; y < GE_PPU_LINES; y++)
         ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   }
   oam[0] = 20; oam[1] = 30; oam[2] = 0x000;
   CHECK(check(0, 0) == 0 && plan.nobj == 0, "Mode 3 OBJ tile 0 planned");
   oam[2] = 0x200;
   CHECK(check(0, 0) == 0 && plan.nobj == 1, "Mode 3 OBJ tile 512 lost");
}

static void test_mode5(void)
{
   setup_mode(5, 0);
   CHECK(check(0, 0) == 0, "a clean Mode 5 frame is refused");
   CHECK(plan.mode == 5, "Mode 5 planned");
   /* The page bit must hold: a mid-frame change shows two different images */
   ioregs[50][GE_REG_DISPCNT] ^= 0x0010;
   CHECK(check(0, 0) == GE_WHY_MODE, "Mode 5 page change accepted");
   /* Page 0 visible: 0x0000..0xA000 refuses, 0xA000.. (the hidden page) is
    * ignored */
   setup_mode(5, 0);
   entry(40, GE_LOG_VRAM, 0x9FF0 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "Mode 5 visible page write ignored");
   entry(40, GE_LOG_VRAM, 0xA000 / 4, 0, 0);
   CHECK(check(1, 0) == 0, "Mode 5 hidden page write refused");
   /* Page 1 visible: the ranges swap */
   setup_mode(5, 1);
   entry(40, GE_LOG_VRAM, 0xA000 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "Mode 5 page 1 write ignored");
   entry(40, GE_LOG_VRAM, 0x0000 / 4, 0, 0);
   CHECK(check(1, 0) == 0, "Mode 5 page 0 write refused while page 1 shows");
   /* page 1's bitmap runs into OBJ VRAM: with OBJ on both rules refuse */
   setup_mode(5, 1);
   entry(40, GE_LOG_VRAM, 0x10000 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "Mode 5 page 1 write at OBJ VRAM ignored");
   /* BG2 off and mosaic refuse as in Mode 4 */
   setup_mode(5, 0);
   ioregs[50][GE_REG_DISPCNT] &= (uint16_t)~0x0400u;
   CHECK(check(0, 0) == GE_WHY_BG2, "Mode 5 BG2 off accepted");
   setup_mode(5, 0);
   ioregs[50][GE_REG_BG2CNT] |= 0x40;
   CHECK(check(0, 0) == GE_WHY_MOSAIC, "Mode 5 BG2 mosaic accepted");
}

/* video_color.h's model in the GE's 5650 layout, written out independently
 * of ge_ppu.h: NATIVE is the fast shift, GBA the LUT, BW the luma. */
static uint16_t ref_bm565(uint16_t c, unsigned mode, const uint16_t *lut)
{
   unsigned r = c & 0x1Fu, g = (c >> 5) & 0x1Fu, b = (c >> 10) & 0x1Fu;
   if (mode == 1u && lut)
   {
      unsigned t = lut[(r << 10) | (g << 5) | b];
      r = (t >> 11) & 0x1Fu; g = (t >> 6) & 0x1Fu; b = t & 0x1Fu;
   }
   else if (mode == 2u)
      r = g = b = (r * 77u + g * 151u + b * 28u + 128u) >> 8;
   return (uint16_t)(r | (g << 6) | (b << 11));
}

static void test_bm565(void)
{
   static uint16_t lut[32768];
   unsigned s = 7, i;
   for (i = 0; i < 32768; i++)
   {
      s = s * 1664525u + 1013904223u;
      lut[i] = (uint16_t)(s >> 16);
   }
   for (i = 0; i < 65536; i++)
   {
      uint16_t c = (uint16_t)(i * 2654435761u);
      CHECK(ge_ppu_bm565(c, 0, NULL) == ref_bm565(c, 0, NULL),
            "native bitmap conversion");
      CHECK(ge_ppu_bm565(c, 1, lut) == ref_bm565(c, 1, lut),
            "GBA-colour bitmap conversion");
      CHECK(ge_ppu_bm565(c, 2, NULL) == ref_bm565(c, 2, NULL),
            "black-and-white bitmap conversion");
      CHECK(ge_ppu_bm565(c, 1, NULL) == ref_bm565(c, 1, NULL),
            "GBA colour without a LUT");
   }
   for (i = 0; i < 65536; i += 3)
   {
      uint32_t p = (uint32_t)(uint16_t)(i * 40503u) |
                   ((uint32_t)(uint16_t)(i * 17u) << 16);
      uint32_t o = ge_ppu_bm565_pair(p);
      CHECK((uint16_t)o == ref_bm565((uint16_t)p, 0, NULL), "pixel pair, low");
      CHECK((uint16_t)(o >> 16) == ref_bm565((uint16_t)(p >> 16), 0, NULL),
            "pixel pair, high");
   }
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
      CHECK(ge_ppu_decode_objs(&plan, vram, scratch, 256, 64,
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
      CHECK(ge_ppu_decode_objs(&plan, vram, scratch, 256, 64,
                               &used_h) == 0,
            "8 bpp sprite did not fit");
      for (y = 0; y < 8; y++)
         for (x = 0; x < 8; x++)
            CHECK(scratch[y * 256 + x] == (uint8_t)(y * 8 + x + 1),
                  "decoded 8 bpp pixel");
   }
}

static void test_affine_decode(void)
{
   static uint8_t vram[1024 * 96];
   static uint8_t scratch[256 * 16];
   static const struct {
      int16_t dx, dmx, dy, dmy;
      int dbl;
      float xy[4][2];
   } cases[] = {
      { 0, 256, -256, 0, 0,
        {{8.5625f, 0.5f}, {8.5625f, 8.5f}, {0.5625f, 0.5f}, {0.5625f, 8.5f}} },
      { 128, 0, 0, 128, 1,
        {{0.5f, 0.5f}, {16.5f, 0.5f}, {0.5f, 16.5f}, {16.5f, 16.5f}} },
      { 256, 0, 0, 256, 1,
        {{4.5f, 4.5f}, {12.5f, 4.5f}, {4.5f, 12.5f}, {12.5f, 12.5f}} },
      { -256, 0, 0, 256, 0,
        {{8.5625f, 0.5f}, {0.5625f, 0.5f}, {8.5625f, 8.5f}, {0.5625f, 8.5f}} },
   };
   unsigned i;
   int x, y;
   float xy[4][2];

   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   oam[2] = 0xF200;
   for (i = 0; i < 64; i++)
      vram[0x14000 + i] = (uint8_t)(17 * i + 3);
   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
   {
      const ge_ppu_obj *o = &plan.obj[0];
      int j, used_h = -1;
      /* Clip the screen rectangle without shrinking its base texture. */
      oam[0] = (uint16_t)(253 | 0x0100 | (cases[i].dbl ? 0x0200 : 0) |
                           ((i & 1) ? 0x2000 : 0));
      oam[1] = (1 << 9) | 507;
      oam[16 + 3] = (uint16_t)cases[i].dx;
      oam[16 + 7] = (uint16_t)cases[i].dmx;
      oam[16 + 11] = (uint16_t)cases[i].dy;
      oam[16 + 15] = (uint16_t)cases[i].dmy;
      memset(scratch, 0xEE, sizeof(scratch));
      CHECK(check(0, 0) == 0 && plan.nobj == 1, "affine OBJ planned");
      CHECK(ge_ppu_decode_objs(&plan, vram, scratch, 256, 8, &used_h) == 0,
            "affine base should fit in 8 rows");
      CHECK(used_h == 8 && o->vis_w == 8 && o->vis_h == 8, "affine base size");
      for (y = 0; y < 8; y++)
         for (x = 0; x < 8; x++)
            CHECK(scratch[y * 256 + x] == ge_ppu_obj_index(vram, o, x, y, plan.obj_1d),
                  "affine decode differs from base tiles");
      CHECK(scratch[8] == 0xEE && scratch[8 * 256] == 0xEE,
            "affine decode wrote beyond the base");
      CHECK(ge_ppu_affine_corners(o, xy), "nondegenerate affine projection");
      for (j = 0; j < 4; j++)
         CHECK(xy[j][0] == cases[i].xy[j][0] - 5 &&
               xy[j][1] == cases[i].xy[j][1] - 3, "affine corner coordinates");
   }
   oam[16 + 3] = oam[16 + 7] = oam[16 + 11] = oam[16 + 15] = 256;
   CHECK(check(0, 0) == 0 && plan.nobj == 1, "singular affine OBJ planned");
   CHECK(!ge_ppu_affine_corners(&plan.obj[0], xy), "singular affine projection");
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
   CHECK(ge_ppu_decode_objs(&plan, vram, small, 256, 4, &used_h) == -1,
         "an 8x8 sprite fit in 4 rows");
}

/* Both bpp and mappings, all shapes/sizes and flips, partial tile rows at
 * either edge, and tiles that wrap past the end of OBJ VRAM. */
static void test_fast_decode_matches(void)
{
   static uint8_t vram[1024 * 96];
   static uint8_t scratch[73 * 64];
   unsigned s = 12345, i;
   int n, y, x;

   for (i = 0; i < sizeof(vram); i++)
   {
      s = s * 1664525u + 1013904223u;
      vram[i] = (uint8_t)(s >> 24);
   }
   for (n = 0; n < 3 * 4 * 2 * 2 * 4 * 3; n++)
   {
      int shape = n % 3, size = n / 3 % 4, bpp8 = n / 12 % 2;
      int mapping = n / 24 % 2, flip = n / 48 % 4, clip = n / 192;
      int xpos = clip == 0 ? 20 : (clip == 1 ? 509 : 235);
      int ypos = clip == 0 ? 20 : (clip == 1 ? 253 : 155);
      const ge_ppu_obj *o = &plan.obj[0];
      int x0, y0, x1, y1;
      setup();
      for (y = 0; y < GE_PPU_LINES; y++)
         ioregs[y][GE_REG_DISPCNT] |= (uint16_t)(0x1000 | (mapping << 6));
      oam[0] = (uint16_t)(ypos | (shape << 14) | (bpp8 << 13));
      oam[1] = (uint16_t)(xpos | (size << 14) | (flip << 12));
      oam[2] = (uint16_t)(0x3FF | ((n & 0xF) << 12));
      CHECK(check(0, 0) == 0 && plan.nobj == 1, "regular OBJ planned");
      memset(scratch, 0xEE, sizeof(scratch));
      CHECK(ge_ppu_decode_objs(&plan, vram, scratch, 73, 64, NULL) == 0,
            "regular sprite did not fit");
      if (!ge_ppu_obj_rect(o, &x0, &y0, &x1, &y1))
         continue;
      for (y = y0; y < y1; y++)
      {
         const uint8_t *row = scratch + (o->tex_y + y - y0) * 73 + o->tex_x;
         for (x = x0; x < x1; x++)
         {
            int ux, uy;
            ge_ppu_obj_src(o, x, y, &ux, &uy);
            CHECK(row[x - x0] == ge_ppu_obj_index(vram, o, ux, uy, plan.obj_1d),
                  "fast decode differs from ge_ppu_obj_index");
         }
         CHECK(row[x1 - x0] == 0xEE, "decode wrote past the clipped row");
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
   test_mode3();
   test_mode5();
   test_bm565();
   test_decode();
   test_affine_decode();
   test_fast_decode_matches();
   test_scratch();
   if (fails)
   {
      printf("test_ge_ppu: %d FAIL\n", fails);
      return 1;
   }
   printf("test_ge_ppu: ok (Mode 3/4/5 plan, palette bands, log regions, "
          "OBJ parse/decode, affine OBJ, scratch, bitmap colour)\n");
   return 0;
}
