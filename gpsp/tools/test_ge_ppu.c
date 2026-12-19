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

static uint32_t check_ex(uint32_t log_n, uint32_t log_flags,
                         const int32_t (*line)[4], const int32_t *seed)
{
   ge_ppu_input in;
   in.ioregs      = ioregs;
   in.affine_seed = seed;
   in.affine_line = line;
   in.log         = logbuf;
   in.log_n       = log_n;
   in.log_flags   = log_flags;
   in.palette     = pal_end;
   in.oam         = oam;
   return ge_ppu_check_mode4(&in, &plan);
}

static uint32_t check(uint32_t log_n, uint32_t log_flags)
{
   return check_ex(log_n, log_flags, affine_line, affine_seed);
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
   CHECK(check(0, 0) == 0, "Mode 4 BG2 mosaic bit with size 0 refused");
   ioregs[50][GE_REG_MOSAIC] = 0x0100;
   CHECK(check(0, 0) == 0, "Mode 4 BG2 mosaic bit with OBJ-only mosaic refused");
   ioregs[50][GE_REG_MOSAIC] = 0x0001;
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
   CHECK(check(0, 0) == GE_WHY_AFFINE, "a mid-frame BG2PA change accepted");
   setup();
   affine_line[77][2] += 0x100;
   CHECK(check(0, 0) == 0, "per-line Y reload refused");
   setup();
   affine_seed[0] = 0x100;
   CHECK(check(0, 0) == 0, "BG2X seed refused");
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
   /* semi-transparent OBJ in a bitmap mode: BG2 and the backdrop must agree
    * on the 2nd-target bit (a 0/0 pair is just as drawable as 1/1). */
   oam[0] = (uint16_t)(10 | (1 << 10));
   CHECK(check(0, 0) == 0, "ST-OBJ with no 2nd target refused");
   {
      static const uint16_t targets[] = { 0x0400, 0x2000, 0x2400, 0x0900 };
      unsigned i;
      int ln;
      for (i = 0; i < sizeof(targets) / sizeof(targets[0]); i++)
      {
         uint32_t want = (targets[i] == 0x0400 || targets[i] == 0x2000)
                            ? GE_WHY_BLD : 0;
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
   /* Line 0 no longer matches the rest: the per-line scan cuts at line 1. */
   CHECK(check(0, 0) == GE_WHY_BLD && plan.bldc == ((1u << 16) | 0x2400u),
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
   CHECK(check(0, 0) == 0, "Mode 3 BG2 mosaic bit with size 0 refused");
   ioregs[50][GE_REG_MOSAIC] = 0x0010;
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
   CHECK(check(0, 0) == 0, "Mode 5 BG2 mosaic bit with size 0 refused");
   ioregs[50][GE_REG_MOSAIC] = 0x0002;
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

/* ---- Mode 0 (Step 4.2a): the four text layers ---------------------------- */

static uint8_t g_vram[1024 * 96];

/* An eligible Mode 0 frame with only BG0 enabled, plain 4 bpp at the origin.
 * Every OAM entry is disabled first: in Mode 0 a zeroed entry IS a visible
 * 8x8 sprite (unlike the bitmap modes, which reject tiles 0-511). */
static void mode0_setup(uint16_t bg0cnt, uint16_t hofs, uint16_t vofs)
{
   int y, i;
   setup();
   for (i = 0; i < 128; i++)
      oam[i * 4] = 0x0200;
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x0100;      /* BG0 on, mode 0 */
      ioregs[y][GE_REG_BG0CNT] = bg0cnt;
      ioregs[y][GE_REG_BG0HOFS] = hofs;
      ioregs[y][GE_REG_BG0VOFS] = vofs;
   }
}

/* One GBA BG pixel at (x, y), read straight from the map and char data:
 * 0 = transparent, else the 8 bpp index or the 4 bpp bank*16+index.  This is
 * video.cc's render_scanline_text_fast read pixel by pixel, written out. */
static unsigned ref_bg_pixel(int bg, int x, int y, int regline)
{
   unsigned cnt = ioregs[regline][GE_REG_BG0CNT + bg];
   int is8 = (int)((cnt >> 7) & 1), size = (int)(cnt >> 14);
   int map_w = (size & 1) ? 512 : 256, map_h = (size & 2) ? 512 : 256;
   int hofs = ioregs[regline][GE_REG_BG0HOFS + 2 * bg] & 511;
   int vofs = ioregs[regline][GE_REG_BG0VOFS + 2 * bg] & 511;
   unsigned tx = (unsigned)(x + hofs) & (unsigned)(map_w - 1);
   unsigned ty = (unsigned)(y + vofs) & (unsigned)(map_h - 1);
   unsigned sb = ((ty >> 3) & 31) * 32 + ((tx >> 3) & 31);
   unsigned char_base = (cnt >> 2) & 3;
   unsigned entry, tile, bank, off, byte, px, py, p;
   if (size & 1)
      sb += (((tx >> 3) >> 5) & 1) * 1024;
   if (size & 2)
      sb += (((ty >> 3) >> 5) & 1) * ((size & 1) ? 2048 : 1024);
   sb += ((cnt >> 8) & 31) * 1024;
   entry = ((const uint16_t *)g_vram)[sb & 0x7FFF];
   tile = entry & 0x3FF;
   bank = entry >> 12;
   px = tx & 7; py = ty & 7;
   if (entry & 0x400) px = 7 - px;
   if (entry & 0x800) py = 7 - py;
   off = (char_base * 0x4000 + tile * (is8 ? 64u : 32u) + py * (is8 ? 8u : 4u) +
          (is8 ? px : px >> 1)) & 0xFFFF;
   byte = g_vram[off];
   p = is8 ? byte : ((px & 1) ? byte >> 4 : byte & 0xF);
   return p ? (is8 ? p : bank * 16 + p) : 0;
}

/* One GBA tile pixel from char data (the GE model reads the same tile). */
static unsigned tile_pixel(unsigned tile, unsigned py, unsigned px, int is8,
                           unsigned char_base)
{
   unsigned off = (char_base * 0x4000 + tile * (is8 ? 64u : 32u) +
                   py * (is8 ? 8u : 4u) + (is8 ? px : px >> 1)) & 0xFFFF;
   unsigned byte = g_vram[off];
   return is8 ? byte : ((px & 1) ? byte >> 4 : byte & 0xF);
}

/* What the GE draws for BG `bg` in [y0, y1): rasterize the header's tile
 * quads with nearest sampling, swapped UVs for flips, scissor clipping. */
static void ge_model_bg(int bg, int y0, int y1, unsigned *out)
{
   ge_ppu_tile tiles[GE_PPU_TILE_MAX];
   int n = ge_ppu_bg_band(&plan, ioregs, g_vram, bg, y0, y1, tiles,
                         GE_PPU_TILE_MAX);
   int is8 = plan.bg_is8bpp[bg];
   unsigned char_base = plan.bg_char_base[bg];
   int i, px, py;
   CHECK(n >= 0, "tile walk overflowed");
   for (i = 0; i < n; i++)
   {
      const ge_ppu_tile *t = &tiles[i];
      for (py = 0; py < 8; py++)
         for (px = 0; px < 8; px++)
         {
            int sx = t->x + px, sy = t->y + py;
            unsigned ux = (t->flip & 1) ? 7u - (unsigned)px : (unsigned)px;
            unsigned uy = (t->flip & 2) ? 7u - (unsigned)py : (unsigned)py;
            unsigned p;
            if (sx < 0 || sx >= 240 || sy < y0 || sy >= y1)
               continue;
            p = tile_pixel(t->tile, uy, ux, is8, char_base);
            if (p)
               out[sy * 240 + sx] = is8 ? p : t->bank * 16 + p;
         }
   }
}

static void test_mode0_plan(void)
{
   int y;
   mode0_setup(0, 0, 0);
   CHECK(check(0, 0) == 0, "a clean Mode 0 frame is refused");
   CHECK(plan.mode == 0, "Mode 0 planned");
   CHECK(plan.bg_mask == 1 && plan.bg_prio[0] == 0, "BG0 metadata");
   ioregs[50][GE_REG_DISPCNT] |= 0x0200;
   CHECK(check(0, 0) == GE_WHY_BG_CNT, "mid-frame BG enable accepted");
   mode0_setup(0, 0, 0);
   ioregs[50][GE_REG_BG0CNT] = 0x0002;
   CHECK(check(0, 0) == GE_WHY_BG_CNT, "mid-frame BGxCNT accepted");
   mode0_setup(0x40, 0, 0);
   CHECK(check(0, 0) == 0, "Mode 0 BG mosaic bit with size 0 refused");
   ioregs[50][GE_REG_MOSAIC] = 0x0F00;
   CHECK(check(0, 0) == 0, "Mode 0 BG mosaic bit with OBJ-only mosaic refused");
   ioregs[50][GE_REG_MOSAIC] = 0x0001;
   CHECK(check(0, 0) == GE_WHY_MOSAIC, "BG mosaic accepted");
   ioregs[50][GE_REG_MOSAIC] = 0x0010;
   CHECK(check(0, 0) == GE_WHY_MOSAIC, "BG V-mosaic accepted");
   mode0_setup(0, 0, 0);
   ioregs[50][GE_REG_DISPCNT] |= 0x2000;
   CHECK(check(0, 0) == GE_WHY_WIN, "Mode 0 window accepted");
   mode0_setup(0, 0, 0);
   ioregs[50][GE_REG_DISPCNT] |= 0x0080;
   CHECK(check(0, 0) == GE_WHY_BLANK, "Mode 0 forced blank accepted");
   mode0_setup(0, 0, 0);
   ioregs[50][GE_REG_DISPCNT] = (uint16_t)((ioregs[50][GE_REG_DISPCNT] & ~7u) | 4u);
   CHECK(check(0, 0) == GE_WHY_MODE, "a bitmap line inside Mode 0 accepted");
   mode0_setup(0, 0, 0);
   ioregs[50][GE_REG_BLDCNT] = 0x80;
   CHECK(check(0, 0) == GE_WHY_BLD, "Mode 0 brightness accepted");
   /* A mid-frame HOFS/VOFS write is a band, not a refusal. */
   mode0_setup(0, 0, 0);
   for (y = 80; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG0HOFS] = 17;
   CHECK(check(0, 0) == 0, "mid-frame scroll refused");
   CHECK(plan.bands.n == 2 && plan.bands.y0[1] == 80, "scroll band");
   /* A per-line parallax effect hits the band cap and falls back. */
   mode0_setup(0, 0, 0);
   for (y = 1; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG0VOFS] = (uint16_t)y;
   CHECK((check(0, 0) & GE_WHY_BANDS) != 0, "per-line scroll accepted");
   /* A disabled BG's scroll does not split the frame. */
   mode0_setup(0, 0, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] = 0;
   for (y = 1; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG1VOFS] = (uint16_t)y;
   CHECK(check(0, 0) == 0 && plan.bands.n == 1, "disabled BG split");
   /* Palette bands and scroll bands merge, sorted. */
   mode0_setup(0, 0, 0);
   for (y = 40; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG0HOFS] = 3;
   logbuf[0].tag = 20 | (GE_LOG_PAL << 8);
   logbuf[0].old_v = 0x100; logbuf[0].new_v = 0x200;
   CHECK(check(1, 0) == 0, "palette + scroll refused");
   CHECK(plan.bands.n == 3 && plan.bands.y0[1] == 20 && plan.bands.y0[2] == 40,
         "merged bands");
   CHECK(plan.bands.k0[0] == 0 && plan.bands.k0[1] == 1 && plan.bands.k0[2] == 1,
         "merged band cursors");
}

static void test_mode0_vram(void)
{
   int y;
   /* BG0 4 bpp: char 0 (0..0x8000) and map 0 (0..0x800). */
   mode0_setup(0, 0, 0);
   entry(40, GE_LOG_VRAM, 0x100 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "char data write ignored");
   entry(40, GE_LOG_VRAM, 0x9000 / 4, 0, 0);
   CHECK(check(1, 0) == 0, "a write outside BG0 refused");
   entry(40, GE_LOG_VRAM, 0x400 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "map write ignored");
   mode0_setup(4 << 8, 0, 0);
   entry(40, GE_LOG_VRAM, 0x2000 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "screenblock write ignored");
   mode0_setup(0x80, 0, 0);                   /* 8 bpp: the whole area */
   entry(40, GE_LOG_VRAM, 0xF000 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "8 bpp char write ignored");
   mode0_setup(0, 0, 0);
   entry(40, GE_LOG_VRAM, 0x14000 / 4, 0, 0);
   CHECK(check(1, 0) == 0, "OBJ write refused with OBJ off");
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "OBJ write ignored with OBJ on");
}

static void test_mode0_obj(void)
{
   int y;
   mode0_setup(0, 0, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   oam[0] = 20; oam[1] = 30; oam[2] = 0;       /* tile 0 exists in Mode 0 */
   CHECK(check(0, 0) == 0 && plan.nobj == 1, "Mode 0 OBJ tile 0 dropped");
}

static void test_mode0_tiles(void)
{
   static unsigned ref[240 * 160], got[240 * 160];
   unsigned s = 99;
   int c, i, x, y, bg;
   for (c = 0; c < 24; c++)
   {
      unsigned sz = (unsigned)c & 3u, is8 = ((unsigned)c >> 2) & 1u;
      unsigned cb = ((unsigned)c >> 3) & 3u, sb = ((unsigned)c >> 4) & 31u;
      unsigned hofs = (s = s * 1664525u + 1013904223u) & 511u;
      unsigned vofs = (s = s * 1664525u + 1013904223u) & 511u;
      unsigned cnt = (sz << 14) | (sb << 8) | (cb << 2) | (is8 << 7);
      for (i = 0; i < (int)sizeof(g_vram); i++)
      {
         s = s * 1664525u + 1013904223u;
         g_vram[i] = (uint8_t)(s >> 24);
      }
      mode0_setup((uint16_t)cnt, (uint16_t)hofs, (uint16_t)vofs);
      CHECK(check(0, 0) == 0, "Mode 0 tile frame refused");
      memset(got, 0, sizeof(got));
      ge_model_bg(0, 0, GE_PPU_LINES, got);
      for (y = 0; y < GE_PPU_LINES; y++)
         for (x = 0; x < 240; x++)
            ref[y * 240 + x] = ref_bg_pixel(0, x, y, y);
      CHECK(memcmp(ref, got, sizeof(ref)) == 0, "Mode 0 tile pixels differ");
      /* Four layers at once: each walks its own map, char base and bpp. */
      mode0_setup((uint16_t)cnt, (uint16_t)hofs, (uint16_t)vofs);
      for (y = 0; y < GE_PPU_LINES; y++)
      {
         ioregs[y][GE_REG_DISPCNT] = 0x0F00;
         for (bg = 1; bg < 4; bg++)
            ioregs[y][GE_REG_BG0CNT + bg] =
               (uint16_t)((bg << 8) | ((bg & 3) << 14) | (bg << 2) |
                          ((bg & 1) << 7));
         ioregs[y][GE_REG_BG1HOFS] = (uint16_t)(hofs + 3);
         ioregs[y][GE_REG_BG2VOFS] = (uint16_t)(vofs + 5);
      }
      CHECK(check(0, 0) == 0, "four-layer frame refused");
      for (bg = 0; bg < 4; bg++)
      {
         memset(got, 0, sizeof(got));
         ge_model_bg(bg, 0, GE_PPU_LINES, got);
         for (y = 0; y < GE_PPU_LINES; y++)
            for (x = 0; x < 240; x++)
               ref[y * 240 + x] = ref_bg_pixel(bg, x, y, y);
         CHECK(memcmp(ref, got, sizeof(ref)) == 0, "layer pixels differ");
      }
   }
}

static void test_mode0_tile_copy(void)
{
   static uint8_t atlas[64 * 1024];
   unsigned s = 5, tile, cb, slot;
   int is8;
   for (cb = 0; cb < (unsigned)sizeof(g_vram); cb++)
   {
      s = s * 1664525u + 1013904223u;
      g_vram[cb] = (uint8_t)(s >> 24);
   }
   for (is8 = 0; is8 < 2; is8++)
      for (cb = 0; cb < 4; cb++)
         for (tile = 0; tile < 1024; tile += 37)
            for (slot = 0; slot < 1024; slot += 91)
            {
               unsigned stride = is8 ? 256u : 128u, rb = is8 ? 8u : 4u;
               unsigned tu = (slot & 31u) * 8u, tv = (slot >> 5) * 8u;
               unsigned r, i;
               memset(atlas, 0xEE, sizeof(atlas));
               ge_ppu_tile_copy(g_vram, cb * 0x4000, tile, is8, slot, atlas);
               for (r = 0; r < 8; r++)
                  for (i = 0; i < rb; i++)
                     CHECK(atlas[(tv + r) * stride + tu / (is8 ? 1u : 2u) + i] ==
                           g_vram[(cb * 0x4000 + tile * (is8 ? 64u : 32u) +
                                   r * rb + i) & 0xFFFFu],
                           "tile copy differs from VRAM");
               if (tu > 0)
                  CHECK(atlas[tv * stride + tu / (is8 ? 1u : 2u) - 1] == 0xEE,
                        "tile copy wrote before the tile");
               if (tu < 248)
                  CHECK(atlas[tv * stride + tu / (is8 ? 1u : 2u) + rb] == 0xEE,
                        "tile copy wrote past the tile row");
               if (tv < 248)
                  CHECK(atlas[(tv + 8) * stride] == 0xEE,
                        "tile copy wrote past the tile");
            }
   /* Verify aligned 32-bit word copy and unaligned fallback match per-pixel
    * GBA tile layout identically for both 4bpp (2 pixels/byte) and 8bpp. */
   {
      static uint8_t aligned_atlas[64 * 1024] __attribute__((aligned(4)));
      static uint8_t unaligned_atlas[64 * 1024 + 4] __attribute__((aligned(4)));
      uint8_t *ua = unaligned_atlas + 1;
      for (is8 = 0; is8 < 2; is8++)
         for (cb = 0; cb < 4; cb++)
            for (tile = 0; tile < 1024; tile += 73)
               for (slot = 0; slot < 1024; slot += 113)
               {
                  unsigned stride = is8 ? 256u : 128u;
                  unsigned tu = (slot & 31u) * 8u, tv = (slot >> 5) * 8u;
                  unsigned r, px;
                  memset(aligned_atlas, 0xCC, sizeof(aligned_atlas));
                  memset(ua, 0xCC, 64 * 1024);
                  ge_ppu_tile_copy(g_vram, cb * 0x4000, tile, is8, slot, aligned_atlas);
                  ge_ppu_tile_copy(g_vram, cb * 0x4000, tile, is8, slot, ua);
                  for (r = 0; r < 8; r++)
                     for (px = 0; px < 8; px++)
                     {
                        uint32_t voff = (cb * 0x4000u + tile * (is8 ? 64u : 32u) +
                                         r * (is8 ? 8u : 4u) +
                                         (is8 ? px : (px >> 1))) & 0xFFFFu;
                        unsigned ref_idx = is8 ? g_vram[voff]
                                               : ((g_vram[voff] >> ((px & 1) * 4)) & 0xFu);
                        unsigned a_off = (tv + r) * stride +
                                         (is8 ? (tu + px) : ((tu + px) >> 1));
                        unsigned got_fast = is8 ? aligned_atlas[a_off]
                                                : ((aligned_atlas[a_off] >> ((px & 1) * 4)) & 0xFu);
                        unsigned got_fb = is8 ? ua[a_off]
                                              : ((ua[a_off] >> ((px & 1) * 4)) & 0xFu);
                        CHECK(got_fast == ref_idx, "32-bit tile copy pixel mismatch");
                        CHECK(got_fb == ref_idx, "unaligned tile copy pixel mismatch");
                     }
               }
   }
}

static void test_mode0_order(void)
{
   uint8_t order[8];
   int y, n;
   static const uint8_t want[] = { 0, 0x12, 3, 2, 1, 0x10 };
   mode0_setup(0, 0, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x1F00;
      ioregs[y][GE_REG_BG0CNT] = 2;
      ioregs[y][GE_REG_BG1CNT] = 0;
      ioregs[y][GE_REG_BG2CNT] = 0;
      ioregs[y][GE_REG_BG3CNT] = 1;
   }
   oam[0] = 10; oam[1] = 10; oam[2] = (uint16_t)(0 << 10);   /* priority 0 */
   oam[4] = 10; oam[5] = 60; oam[6] = (uint16_t)(2 << 10);   /* priority 2 */
   CHECK(check(0, 0) == 0, "priority frame refused");
   CHECK(plan.nobj == 2, "both sprites planned");
   n = ge_ppu_layer_order(&plan, order, 8);
   CHECK(n == (int)sizeof(want), "layer count");
   CHECK(memcmp(order, want, sizeof(want)) == 0, "layer order");
}

/* Full composite of four BGs plus one solid OBJ across a scroll+palette band
 * split: the GE model's painter order against the GBA's per-pixel priority. */
static void test_mode0_compose(void)
{
   static unsigned ref[240 * 160], got[240 * 160];
   unsigned s = 1234;
   int i, x, y, b, n;
   uint8_t order[8];
   const int obj_x = 100, obj_y = 40, obj_w = 16, obj_h = 16, obj_prio = 1;

   for (i = 0; i < (int)sizeof(g_vram); i++)
   {
      s = s * 1664525u + 1013904223u;
      g_vram[i] = (uint8_t)(s >> 24);
   }
   mode0_setup(0x0003, 0, 0);                 /* BG0 4 bpp, priority 3 */
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x1F00;     /* four BGs + OBJ */
      ioregs[y][GE_REG_BG0CNT] = (uint16_t)(0x0003 | (1 << 14)); /* 4 bpp p3 512x512 */
      ioregs[y][GE_REG_BG1CNT] = (uint16_t)(0x0082 | (2 << 8) | (1 << 7)); /* 8 bpp p2 */
      ioregs[y][GE_REG_BG2CNT] = (uint16_t)(0x0001 | (3 << 8) | (2 << 14)); /* 4 bpp p1 256x512 */
      ioregs[y][GE_REG_BG3CNT] = (uint16_t)((5 << 8) | (3 << 2));  /* 4 bpp p0 */
      ioregs[y][GE_REG_BG0HOFS] = 5;
      ioregs[y][GE_REG_BG0VOFS] = 9;
      ioregs[y][GE_REG_BG1HOFS] = 130;
      ioregs[y][GE_REG_BG1VOFS] = 250;
      ioregs[y][GE_REG_BG2HOFS] = 300;
      ioregs[y][GE_REG_BG2VOFS] = 17;
      ioregs[y][GE_REG_BG3HOFS] = 0;
      ioregs[y][GE_REG_BG3VOFS] = 400;
   }
   for (y = 90; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG1VOFS] = 33;         /* a scroll band at 90 */
   logbuf[0].tag = 50 | (GE_LOG_PAL << 8) | (7u << 10);
   logbuf[0].old_v = 0x107; logbuf[0].new_v = 0x207;
   oam[0] = (uint16_t)obj_y; oam[1] = (uint16_t)obj_x;
   oam[2] = (uint16_t)(0x200 | (obj_prio << 10));
   CHECK(check(1, 0) == 0, "composite frame refused");
   CHECK(plan.bands.n == 3 && plan.bands.y0[1] == 50 && plan.bands.y0[2] == 90,
         "composite bands");

   memset(got, 0, sizeof(got));
   for (b = 0; b < plan.bands.n; b++)
   {
      int y0 = plan.bands.y0[b];
      int y1 = (b + 1 < plan.bands.n) ? plan.bands.y0[b + 1] : GE_PPU_LINES;
      n = ge_ppu_layer_order(&plan, order, 8);
      for (i = 0; i < n; i++)
      {
         if (order[i] & GE_PPU_OBJ_LAYER)
         {
            int pr = order[i] & 3;
            if (pr != obj_prio)
               continue;
            for (y = obj_y; y < obj_y + obj_h; y++)
               for (x = obj_x; x < obj_x + obj_w; x++)
                  if (y >= y0 && y < y1)
                     got[y * 240 + x] = 0x1F0;
         }
         else
            ge_model_bg(order[i], y0, y1, got);
      }
   }
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      int regline = y < 50 ? 0 : (y < 90 ? 50 : 90);
      for (x = 0; x < 240; x++)
      {
         unsigned px = 0;
         int prio, l;
         /* Front to back: the first layer with a pixel wins. */
         for (prio = 0; prio <= 3 && !px; prio++)
         {
            if (x >= obj_x && x < obj_x + obj_w &&
                y >= obj_y && y < obj_y + obj_h && prio == obj_prio)
               px = 0x1F0;
            for (l = 0; l <= 3 && !px; l++)
               if ((plan.bg_mask & (1u << l)) && plan.bg_prio[l] == prio)
                  px = ref_bg_pixel(l, x, y, regline);
         }
         ref[y * 240 + x] = px;
      }
   }
   CHECK(memcmp(ref, got, sizeof(ref)) == 0, "composite pixels differ");
   /* Each layer alone, per band, against the same reference. */
   for (b = 0; b < plan.bands.n; b++)
   {
      int y0 = plan.bands.y0[b];
      int y1 = (b + 1 < plan.bands.n) ? plan.bands.y0[b + 1] : GE_PPU_LINES;
      int lb;
      for (lb = 0; lb < 4; lb++)
      {
         int bad = 0;
         memset(got, 0, sizeof(got));
         ge_model_bg(lb, y0, y1, got);
         for (y = y0; y < y1 && !bad; y++)
            for (x = 0; x < 240; x++)
               if (got[y * 240 + x] != ref_bg_pixel(lb, x, y, y0))
               {
                  bad = 1;
                  break;
               }
         CHECK(!bad, "a band's layer pixels differ");
      }
   }
}


/* ---- windows and colour effects (Step 4.3a) ------------------------------ */

/* video.cc's predicates, written out independently of ge_ppu.h. */
static int ref_win_x(int x, unsigned h)
{
   int l = (int)(h >> 8), r = (int)(h & 0xFF);
   if (l == r)
      return 0;
   if (l < r)
      return x >= l && x < r;
   return x < r || x >= l;
}
static int ref_win_y(int y, unsigned v)
{
   int t = (int)(v >> 8), b = (int)(v & 0xFF);
   if (t > 227)
      return 0;
   if (b > 227)
      return 1;
   if (t > b)
      return y > t || y <= b;
   return y >= t && y < b;
}
/* The nested passes: WIN0 wraps WIN1 wraps WINOUT. */
static unsigned ref_win_mask(int x, int y)
{
   unsigned d = ioregs[0][GE_REG_DISPCNT];
   unsigned m = ioregs[0][GE_REG_WINOUT] & 0x3F;
   if ((d & 0x4000u) && ref_win_y(y, ioregs[0][GE_REG_WIN1V]) &&
       ref_win_x(x, ioregs[0][GE_REG_WIN1H]))
      m = (ioregs[0][GE_REG_WININ] >> 8) & 0x3F;
   if ((d & 0x2000u) && ref_win_y(y, ioregs[0][GE_REG_WIN0V]) &&
       ref_win_x(x, ioregs[0][GE_REG_WIN0H]))
      m = ioregs[0][GE_REG_WININ] & 0x3F;
   return m;
}

/* Every pixel covered exactly once by the rect partition, with the mask the
 * nested passes give it. */
static void check_win_rects(void)
{
   ge_ppu_win_rect r[GE_PPU_WIN_RECTS];
   int n = ge_ppu_window_rects(ioregs, 0, GE_PPU_LINES, r, GE_PPU_WIN_RECTS);
   int x, y, i;
   CHECK(n > 0, "window partition overflowed");
   for (y = 0; y < GE_PPU_LINES; y++)
      for (x = 0; x < 240; x++)
      {
         int hits = 0;
         unsigned m = 0;
         for (i = 0; i < n; i++)
            if (x >= r[i].x0 && x < r[i].x1 && y >= r[i].y0 && y < r[i].y1)
            {
               hits++;
               m = r[i].mask;
            }
         CHECK(hits == 1, "a pixel is covered twice or not at all");
         CHECK(m == ref_win_mask(x, y), "a pixel has the wrong window mask");
      }
}

static void test_windows(void)
{
   int y;
   /* Constant WIN0 with all layers inside and a few outside. */
   mode0_setup(0, 0, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] |= 0x2000;
      ioregs[y][GE_REG_WIN0H] = (uint16_t)((20 << 8) | 180);
      ioregs[y][GE_REG_WIN0V] = (uint16_t)((30 << 8) | 100);
      ioregs[y][GE_REG_WININ] = 0x3F;
      ioregs[y][GE_REG_WINOUT] = 0x05;
   }
   CHECK(check(0, 0) == 0, "constant WIN0 refused");
   check_win_rects();
   /* Wrap-around: left > right is the inverted window. */
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_WIN0H] = (uint16_t)((200 << 8) | 50);
   CHECK(check(0, 0) == 0, "wrapped WIN0 refused");
   check_win_rects();
   /* x2 > 240 clamps, y2 > 160 clamps, and the reversed Y range. */
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_WIN0H] = (uint16_t)((10 << 8) | 250);
      ioregs[y][GE_REG_WIN0V] = (uint16_t)((120 << 8) | 40);
   }
   CHECK(check(0, 0) == 0, "clamped/reversed WIN0 refused");
   check_win_rects();
   /* The empty window (left == right) and a top past the screen: nothing
    * inside, the whole line is WINOUT. */
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_WIN0H] = (uint16_t)((70 << 8) | 70);
      ioregs[y][GE_REG_WIN0V] = (uint16_t)((250 << 8) | 20);
   }
   CHECK(check(0, 0) == 0, "empty WIN0 refused");
   check_win_rects();
   /* WIN0 nested in WIN1: WIN0 wins where both apply. */
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] |= 0x4000;
      ioregs[y][GE_REG_WIN0H] = (uint16_t)((0 << 8) | 120);
      ioregs[y][GE_REG_WIN0V] = (uint16_t)((0 << 8) | 100);
      ioregs[y][GE_REG_WIN1H] = (uint16_t)((60 << 8) | 200);
      ioregs[y][GE_REG_WIN1V] = (uint16_t)((50 << 8) | 150);
      ioregs[y][GE_REG_WININ] = 0x0A0A;
      ioregs[y][GE_REG_WINOUT] = 0x1F1F;
   }
   CHECK(check(0, 0) == 0, "WIN0+WIN1 refused");
   check_win_rects();
   CHECK(ge_ppu_win_mask(ioregs, 100, 80) == 0x0A, "WIN0 inside");
   CHECK(ge_ppu_win_mask(ioregs, 150, 80) == 0x0A, "WIN1 inside");
   CHECK(ge_ppu_win_mask(ioregs, 220, 80) == 0x1F, "WINOUT");
   /* The OBJ window is still refused, and a mid-frame window write too. */
   mode0_setup(0, 0, 0);
   ioregs[50][GE_REG_DISPCNT] |= 0x8000;
   CHECK(check(0, 0) == GE_WHY_WIN, "OBJ window accepted");
   mode0_setup(0, 0, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x2000;
   ioregs[50][GE_REG_WIN0H] = 0x2810;
   CHECK(check(0, 0) == GE_WHY_WIN, "mid-frame WIN0H accepted");
   /* Windowed bitmap mode too (the same rects, checked for Mode 4). */
   setup_mode(4, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] |= 0x2000;
      ioregs[y][GE_REG_WIN0H] = (uint16_t)((30 << 8) | 90);
      ioregs[y][GE_REG_WIN0V] = (uint16_t)((10 << 8) | 70);
      ioregs[y][GE_REG_WININ] = 0x15;
      ioregs[y][GE_REG_WINOUT] = 0x3F;
   }
   CHECK(check(0, 0) == 0, "windowed Mode 4 refused");
   check_win_rects();
}

static void test_bld(void)
{
   int y;
   /* mode 0: no effect */
   mode0_setup(0, 0, 0);
   CHECK(check(0, 0) == 0 && plan.bld.mode == 0 && !plan.bld.apply,
         "a plain frame wants an effect");
   /* Alpha, 100 % / 0 %: nothing to do */
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_BLDCNT] = 0x0051;   /* alpha, BG0 + OBJ 1st */
      ioregs[y][GE_REG_BLDALPHA] = (uint16_t)((0 << 8) | 16);
   }
   CHECK(check(0, 0) == 0 && plan.bld.mode == 1 && !plan.bld.apply,
         "EVA 16 / EVB 0 should need no blend");
   /* Metroid Fusion's 0x3e41: BG0 1st, BG1/BG2/BG3/OBJ/BD 2nd */
   mode0_setup(0, 0, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x0F00;
      ioregs[y][GE_REG_BG0CNT] = 3;
      ioregs[y][GE_REG_BG1CNT] = 2;
      ioregs[y][GE_REG_BG2CNT] = 1;
      ioregs[y][GE_REG_BG3CNT] = 0;
      ioregs[y][GE_REG_BLDCNT] = 0x3E41;
      ioregs[y][GE_REG_BLDALPHA] = (uint16_t)((8 << 8) | 8);
   }
   CHECK(check(0, 0) == 0, "0x3e41 refused");
   CHECK(plan.bld.mode == 1 && plan.bld.apply && plan.bld.eva == 8,
         "0x3e41 planned");
   /* A mismatched case: the OBJ is the 1st target but the layers below it
    * are not all 2nd targets */
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x1F00;
      ioregs[y][GE_REG_BLDCNT] = 0x0250;   /* OBJ 1st, BG1 2nd */
      ioregs[y][GE_REG_BLDALPHA] = (uint16_t)((8 << 8) | 8);
   }
   oam[0] = 20; oam[1] = 30; oam[2] = 0;
   CHECK(check(0, 0) == GE_WHY_BLD, "0x0250 accepted with BG0/BG2/BG3/BD on");
   /* ...and once every layer below the OBJ is a 2nd target, it is drawable */
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x1400;   /* BG2 + OBJ */
      ioregs[y][GE_REG_BLDCNT] = 0x2450;   /* OBJ 1st; BG2 + BD 2nd */
   }
   CHECK(check(0, 0) == 0, "OBJ over a 2nd target refused");
   CHECK(plan.bld.apply, "OBJ blend not planned");
   /* A mid-frame BLDCNT change refuses */
   mode0_setup(0, 0, 0);
   ioregs[80][GE_REG_BLDCNT] = 0x0040;
   CHECK(check(0, 0) == GE_WHY_BLD, "mid-frame BLDCNT accepted");
   /* White fade: every layer + backdrop 1st target */
   mode0_setup(0, 0, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_BLDCNT] = 0x00BF;   /* 0x80 | all 1st targets */
      ioregs[y][GE_REG_BLDY] = 10;
   }
   CHECK(check(0, 0) == 0, "full white fade refused");
   CHECK(plan.bld.mode == 2 && plan.bld.apply && plan.bld.fade &&
         plan.bld.evy == 10, "white fade planned");
   /* EVY 0 is a no-op */
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BLDY] = 0;
   CHECK(check(0, 0) == 0 && !plan.bld.apply, "EVY 0 wants a fade");
   /* A layer left out of the 1st targets cannot be faded exactly */
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_BLDCNT] = 0x009F;   /* BG0..BG3 + BD, no OBJ */
      ioregs[y][GE_REG_BLDY] = 10;
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
      oam[y % 128 * 4] = 0x0200;
   }
   oam[0] = 20; oam[1] = 30; oam[2] = 0;
   CHECK(check(0, 0) == GE_WHY_BLD, "partial fade accepted");
   /* Black fade in a bitmap mode */
   setup_mode(4, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_BLDCNT] = 0x00E4;   /* black, BG2 + BD 1st */
      ioregs[y][GE_REG_BLDY] = 16;
   }
   CHECK(check(0, 0) == 0, "black fade refused");
   CHECK(plan.bld.mode == 3 && plan.bld.fade, "black fade planned");
}


/* ---- affine layers (Step 4.3b) ------------------------------------------- */

/* Rasterize the triangle fan as the GE does (pixel centres, linear UV,
 * nearest sampling with clamp or repeat) and compare every pixel against the
 * GBA's own integer sample. */
static int tex_floor(float f)
{
   int i = (int)f;
   return (f < (float)i) ? i - 1 : i;
}

static void ge_model_poly(const ge_ppu_aff_vtx *v, int n, int wrap, int w, int h,
                          int *out)
{
   int i, x, y;
   for (i = 0; i < 240 * 160; i++)
      out[i] = -1;
   for (i = 0; i + 2 < n; i += 3)
   {
      const ge_ppu_aff_vtx *a = &v[i], *b = &v[i + 1], *c = &v[i + 2];
      double area = (b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x);
      int x0 = (int)a->x, x1 = (int)a->x, y0 = (int)a->y, y1 = (int)a->y;
      if ((int)b->x < x0) x0 = (int)b->x;
      if ((int)c->x < x0) x0 = (int)c->x;
      if ((int)b->x > x1) x1 = (int)b->x;
      if ((int)c->x > x1) x1 = (int)c->x;
      if ((int)b->y < y0) y0 = (int)b->y;
      if ((int)c->y < y0) y0 = (int)c->y;
      if ((int)b->y > y1) y1 = (int)b->y;
      if ((int)c->y > y1) y1 = (int)c->y;
      x1++;
      y1++;
      if (x0 < 0) x0 = 0;
      if (y0 < 0) y0 = 0;
      if (x1 > 240) x1 = 240;
      if (y1 > 160) y1 = 160;
      if (area == 0.0f)
         continue;
      for (y = y0; y < y1; y++)
         for (x = x0; x < x1; x++)
         {
            double px = x + 0.5, py = y + 0.5;
            double wa = ((b->x - px) * (c->y - py) - (b->y - py) * (c->x - px)) / area;
            double wb = ((c->x - px) * (a->y - py) - (c->y - py) * (a->x - px)) / area;
            double wc = 1.0 - wa - wb;
            double u, vv;
            int tu, tv;
            if (wa < -1e-6 || wb < -1e-6 || wc < -1e-6)
               continue;
            u = wa * a->u + wb * b->u + wc * c->u;
            vv = wa * a->v + wb * b->v + wc * c->v;
            /* The test's float interpolation can land a hair under an exact
             * integer texel; the GE's fixed-point interpolator lands on it. */
            tu = tex_floor((float)(u + 1e-4));
            tv = tex_floor((float)(vv + 1e-4));
            if (wrap)
            {
               tu &= w - 1;
               tv &= h - 1;
            }
            else
            {
               if (tu < 0) tu = 0;
               if (tv < 0) tv = 0;
               if (tu >= w) tu = w - 1;
               if (tv >= h) tv = h - 1;
            }
            out[y * 240 + x] = tv * w + tu;
         }
   }
}

static void test_affine_poly(void)
{
   static const struct { int pa, pb, pc, pd, rx, ry, w, h, wrap; } cases[] = {
      { 256, 0, 0, 256, 0, 0, 240, 160, 0 },                  /* 1:1 */
      { 128, 0, 0, 128, 0, 0, 240, 160, 0 },                  /* 2x in */
      { 512, 0, 0, 512, -(100 << 8), -(50 << 8), 240, 160, 0 }, /* 2x out */
      { 256, 40, -40, 256, 60 << 8, 20 << 8, 240, 160, 0 },   /* rotated */
      { -256, 0, 0, 256, 239 << 8, 0, 240, 160, 0 },          /* h flip */
      { 256, 0, 0, 256, 0, 0, 128, 128, 1 },                  /* wrap */
      { 200, 30, -30, 200, 900 << 8, -(300 << 8), 128, 128, 1 },
      { 310, 90, -70, 280, -(400 << 8), 500 << 8, 256, 256, 1 },
   };
   static int got[240 * 160];
   unsigned i;
   int x, y;
   for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
   {
      ge_ppu_aff a;
      ge_ppu_aff_vtx v[32];
      int n;
      a.ref_x = cases[i].rx; a.ref_y = cases[i].ry;
      a.pa = cases[i].pa; a.pb = cases[i].pb;
      a.pc = cases[i].pc; a.pd = cases[i].pd;
      a.w = cases[i].w; a.h = cases[i].h;
      a.wrap = cases[i].wrap;
      n = ge_ppu_aff_poly(&a, 0, GE_PPU_LINES, v, 32);
      CHECK(n > 0, "affine polygon is empty");
      ge_model_poly(v, n, a.wrap, a.w, a.h, got);
      for (y = 0; y < GE_PPU_LINES; y++)
         for (x = 0; x < 240; x++)
         {
            int sx = a.ref_x + a.pa * x + a.pb * y;
            int sy = a.ref_y + a.pc * x + a.pd * y;
            int want = -1;
            if (a.wrap)
               want = ((sy >> 8) & (a.h - 1)) * a.w + ((sx >> 8) & (a.w - 1));
            else if (sx >= 0 && sy >= 0 && (sx >> 8) < a.w && (sy >> 8) < a.h)
               want = (sy >> 8) * a.w + (sx >> 8);
            CHECK(got[y * 240 + x] == want, "affine polygon pixel differs");
         }
   }
}


/* ---- affine tile BGs and bitmap affine (Step 4.3b) ----------------------- */

static void test_affine_modes_plan(void)
{
   int y;
   /* Mode 1: text BG0 + affine BG2 (128x128 fits the GE budget) */
   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x0501;
      ioregs[y][GE_REG_BG0CNT] = 0x0000;
      ioregs[y][GE_REG_BG2CNT] = (uint16_t)(1 << 8);
      ioregs[y][GE_REG_BG2PA] = 0x0100;
      ioregs[y][GE_REG_BG2PD] = 0x0100;
   }
   CHECK(check(0, 0) == 0, "Mode 1 refused");
   CHECK(plan.mode == 1 && plan.aff_mask == 0x04 && plan.aff_size[0] == 0,
         "Mode 1 affine metadata");
   /* A 256x256 or 512x512 affine map stays on the ME (Step 4.5). */
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG2CNT] = (uint16_t)(0x4000 | (1 << 8));
   CHECK(check(0, 0) == GE_WHY_ATLAS, "a 256 affine map accepted");
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG2CNT] = (uint16_t)(0x8000 | (1 << 8));
   CHECK(check(0, 0) == GE_WHY_ATLAS, "a 512 affine map accepted");
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG2CNT] = (uint16_t)(1 << 8);
   /* The affine matrix must hold; the reference may move per line. */
   ioregs[50][GE_REG_BG2PA] = 0x0080;
   CHECK(check(0, 0) == GE_WHY_AFFINE, "a mid-frame affine matrix accepted");
   ioregs[50][GE_REG_BG2PA] = 0x0100;
   affine_line[77][0] += 0x40;
   CHECK(check(0, 0) == 0, "a per-line affine reference refused");
   CHECK(plan.bands.n == 1, "an affine reference split a band");
   /* Text scroll still splits; the affine BG's HOFS does not. */
   ioregs[60][GE_REG_BG0HOFS] = 9;
   for (y = 60; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG0HOFS] = 9;
   CHECK(check(0, 0) == 0 && plan.bands.n == 2 && plan.bands.y0[1] == 60,
         "text scroll band in Mode 1");
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG0HOFS] = 0;
   for (y = 70; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG2HOFS] = 21;
   CHECK(check(0, 0) == 0 && plan.bands.n == 1,
         "the affine BG's HOFS split a band");
   /* The map and char data are live VRAM: writes there refuse. */
   entry(40, GE_LOG_VRAM, 0x1000 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "affine char write ignored");
   entry(40, GE_LOG_VRAM, 0x9000 / 4, 0, 0);
   CHECK(check(1, 0) == GE_WHY_VRAMLOG, "affine map write ignored");

   /* Mode 2: affine BG2 + affine BG3 (128x128) */
   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x0C02;
      ioregs[y][GE_REG_BG2CNT] = (uint16_t)((2 << 8) | 1);
      ioregs[y][GE_REG_BG3CNT] = (uint16_t)((4 << 8) | 2);
      ioregs[y][GE_REG_BG2PA] = 0x00B0;
      ioregs[y][GE_REG_BG2PC] = -(0x20);
      ioregs[y][GE_REG_BG3PD] = 0x0120;
      affine_line[y][0] = y << 7;
      affine_line[y][1] = 0x1000 - y * 0x30;
      affine_line[y][2] = 0;
      affine_line[y][3] = y << 8;
   }
   CHECK(check(0, 0) == 0, "Mode 2 refused");
   CHECK(plan.mode == 2 && plan.aff_mask == 0x0C && plan.bg_mask == 0x0C,
         "Mode 2 metadata");
   CHECK(plan.bands.n == 1, "Mode 2 should need one band");
   /* A palette write still bands it. */
   logbuf[0].tag = 30 | (GE_LOG_PAL << 8);
   logbuf[0].old_v = 0x100;
   logbuf[0].new_v = 0x200;
   CHECK(check(1, 0) == 0 && plan.bands.n == 2 && plan.bands.y0[1] == 30,
         "Mode 2 palette band");
}

static void test_affine_bitmap(void)
{
   static int got[240 * 160];
   int y, x;
   ge_ppu_aff a;
   ge_ppu_aff_vtx v[32];
   int n;
   setup_mode(4, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_BG2PA] = 0x0080;     /* 2x zoom in */
      ioregs[y][GE_REG_BG2PD] = 0x0080;
      affine_line[y][0] = 0x1000 + y * 0x20;
      affine_line[y][2] = 0x0800;
   }
   CHECK(check(0, 0) == 0, "scaled Mode 4 refused");
   CHECK(plan.bm_affine == 1, "scaled Mode 4 not marked affine");
   ioregs[50][GE_REG_BG2PB] = 0x10;
   CHECK(check(0, 0) == GE_WHY_AFFINE, "a mid-frame BG2PB change accepted");
   ioregs[50][GE_REG_BG2PB] = 0;
   /* The polygon for one band samples exactly the GBA's bitmap pixels. */
   a.pa = 0x0080; a.pb = 0; a.pc = 0; a.pd = 0x0080;
   a.ref_x = 0x1000; a.ref_y = 0x0800;
   a.w = 240; a.h = 160; a.wrap = 0;
   n = ge_ppu_aff_poly(&a, 0, GE_PPU_LINES, v, 32);
   CHECK(n > 0, "bitmap affine polygon empty");
   ge_model_poly(v, n, 0, 240, 160, got);
   for (y = 0; y < GE_PPU_LINES; y++)
      for (x = 0; x < 240; x++)
      {
         int sx = a.ref_x + a.pa * x;
         int sy = a.ref_y + a.pd * y;
         int want = -1;
         if (sx >= 0 && sy >= 0 && (sx >> 8) < 240 && (sy >> 8) < 160)
            want = (sy >> 8) * 240 + (sx >> 8);
         CHECK(got[y * 240 + x] == want, "bitmap affine pixel differs");
      }
}


static void test_tile_clip(void)
{
   ge_ppu_tile t;
   ge_ppu_tile_quad q;
   int flip, tx, ty;

   /* Negative top-left offset: (-3, -2), tile 33 (u=8, v=8) */
   t.x = -3; t.y = -2; t.tile = 33; t.bank = 0;
   t.flip = 0;
   CHECK(ge_ppu_tile_clip(&t, &q) == 1, "clipped tile normal returned 0");
   CHECK(q.x0 == 0 && q.y0 == 0 && q.x1 == 5 && q.y1 == 6, "clipped neg xy");
   CHECK(q.u0 == 11 && q.v0 == 10 && q.u1 == 16 && q.v1 == 16, "clipped neg uv normal");

   t.flip = 1;
   CHECK(ge_ppu_tile_clip(&t, &q) == 1 && q.x0 == 0 && q.y0 == 0, "clipped neg hflip");
   CHECK(q.u0 == 13 && q.u1 == 8 && q.v0 == 10 && q.v1 == 16, "clipped neg uv hflip");

   t.flip = 2;
   CHECK(ge_ppu_tile_clip(&t, &q) == 1 && q.x0 == 0 && q.y0 == 0, "clipped neg vflip");
   CHECK(q.u0 == 11 && q.u1 == 16 && q.v0 == 14 && q.v1 == 8, "clipped neg uv vflip");

   t.flip = 3;
   CHECK(ge_ppu_tile_clip(&t, &q) == 1 && q.x0 == 0 && q.y0 == 0, "clipped neg hvflip");
   CHECK(q.u0 == 13 && q.u1 == 8 && q.v0 == 14 && q.v1 == 8, "clipped neg uv hvflip");

   /* Right/bottom edge clipping */
   t.x = 236; t.y = 155; t.flip = 0;
   CHECK(ge_ppu_tile_clip(&t, &q) == 1, "clipped rb normal");
   CHECK(q.x0 == 236 && q.y0 == 155 && q.x1 == 240 && q.y1 == 160, "clipped rb xy");
   CHECK(q.u0 == 8 && q.u1 == 12 && q.v0 == 8 && q.v1 == 13, "clipped rb uv normal");

   t.flip = 3;
   CHECK(ge_ppu_tile_clip(&t, &q) == 1, "clipped rb hvflip");
   CHECK(q.u0 == 16 && q.u1 == 12 && q.v0 == 16 && q.v1 == 11, "clipped rb uv hvflip");

   /* Exhaustive per-pixel check over edge positions and all flips */
   for (flip = 0; flip < 4; flip++)
      for (tx = -7; tx <= 239; tx += (tx == 0 ? 232 : 1))
         for (ty = -7; ty <= 159; ty += (ty == 0 ? 152 : 1))
         {
            int sx, sy;
            int du = (flip & 1) ? -1 : 1;
            int dv = (flip & 2) ? -1 : 1;
            t.x = (int16_t)tx; t.y = (int16_t)ty;
            t.tile = 33; t.flip = (uint8_t)flip;
            CHECK(ge_ppu_tile_clip(&t, &q) == 1, "edge tile clipped away");
            CHECK(q.x0 >= 0 && q.y0 >= 0 && q.x1 <= 240 && q.y1 <= 160,
                  "clipped tile out of screen bounds");
            for (sy = q.y0; sy < q.y1; sy++)
               for (sx = q.x0; sx < q.x1; sx++)
               {
                  int got_u = (int)q.u0 + (sx - q.x0) * du - (du < 0 ? 1 : 0);
                  int got_v = (int)q.v0 + (sy - q.y0) * dv - (dv < 0 ? 1 : 0);
                  int want_u = 8 + ((flip & 1) ? (7 - (sx - tx)) : (sx - tx));
                  int want_v = 8 + ((flip & 2) ? (7 - (sy - ty)) : (sy - ty));
                  CHECK(got_u == want_u && got_v == want_v, "clipped pixel UV mismatch");
               }
         }

   /* Completely offscreen tiles return 0 */
   t.flip = 0; t.tile = 0;
   t.x = -8; t.y = 0;  CHECK(ge_ppu_tile_clip(&t, &q) == 0, "left offscreen tile kept");
   t.x = 0;  t.y = -8; CHECK(ge_ppu_tile_clip(&t, &q) == 0, "top offscreen tile kept");
   t.x = 240; t.y = 0; CHECK(ge_ppu_tile_clip(&t, &q) == 0, "right offscreen tile kept");
   t.x = 0; t.y = 160; CHECK(ge_ppu_tile_clip(&t, &q) == 0, "bottom offscreen tile kept");
}

static void test_mode1_bld_and_bands(void)
{
   int y, i;

   /* Mode 1 BLDCNT checks BG0/BG1 as well as BG2 */
   setup();
   for (i = 0; i < 128; i++)
      oam[i * 4] = 0x0200;
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x0701;      /* Mode 1: BG0 + BG1 + BG2 (128x128) */
      ioregs[y][GE_REG_BG2CNT] = (uint16_t)(1 << 8);
      ioregs[y][GE_REG_BG2PA] = 0x0100;
      ioregs[y][GE_REG_BG2PD] = 0x0100;
      ioregs[y][GE_REG_BLDALPHA] = (uint16_t)((8 << 8) | 8);
   }
   /* BG0 1st target; only BG2 + BD are 2nd target (BG1 missing) -> refuse */
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BLDCNT] = 0x2441;
   CHECK(check(0, 0) == GE_WHY_BLD, "Mode 1 BLDCNT ignored missing BG1 2nd target");
   /* BG0 1st target; BG1 + BG2 + BD are 2nd target -> accept */
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BLDCNT] = 0x2641;
   CHECK(check(0, 0) == 0 && plan.bld.apply == 1, "Mode 1 valid alpha refused");
   /* Two 1st targets (BG0 + BG1) -> refuse */
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BLDCNT] = 0x2443;
   CHECK(check(0, 0) == GE_WHY_BLD, "Mode 1 two 1st targets accepted");
   /* White fade missing BG0 -> refuse */
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_BLDCNT] = 0x00BE;
      ioregs[y][GE_REG_BLDY] = 8;
   }
   CHECK(check(0, 0) == GE_WHY_BLD, "Mode 1 partial fade missing BG0 accepted");
   /* White fade covering BG0 + BG1 + BG2 + BD -> accept */
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BLDCNT] = 0x00A7;
   CHECK(check(0, 0) == 0 && plan.bld.fade == 1, "Mode 1 full white fade refused");

   /* Smart GE routing band caps (Step 4.5):
    *   Mode 0: <= 16 accepted, > 16 refused with GE_WHY_BANDS
    *   Mode 1/2: <= 2 accepted, > 2 refused with GE_WHY_BANDS; 256x256 -> GE_WHY_ATLAS */
   mode0_setup(0, 0, 0);
   for (y = 10; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG0HOFS] = (uint16_t)(y / 10);
   CHECK(check(0, 0) == 0 && plan.bands.n == 16, "Mode 0 16-band frame refused");
   for (y = 9; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG0HOFS] = (uint16_t)(y < 153 ? y / 9 : 16);
   CHECK((check(0, 0) & GE_WHY_BANDS) != 0, "Mode 0 17-band frame accepted");

   /* Mode 1: 2 bands ok (128x128), 3 bands refused */
   setup();
   for (i = 0; i < 128; i++)
      oam[i * 4] = 0x0200;
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x0501;
      ioregs[y][GE_REG_BG2CNT] = (uint16_t)(1 << 8);
      ioregs[y][GE_REG_BG2PA] = 0x0100;
      ioregs[y][GE_REG_BG2PD] = 0x0100;
      if (y >= 80)
         ioregs[y][GE_REG_BG0HOFS] = 1;
   }
   CHECK(check(0, 0) == 0 && plan.bands.n == 2, "Mode 1 2-band frame refused");
   for (y = 120; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG0HOFS] = 2;
   CHECK((check(0, 0) & GE_WHY_BANDS) != 0, "Mode 1 3-band frame accepted");

   /* Mode 2: 2 palette bands ok (128x128), 3 refused; 256x256 refused */
   setup();
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] = 0x0C02;
      ioregs[y][GE_REG_BG2CNT] = (uint16_t)((2 << 8) | 1);
      ioregs[y][GE_REG_BG3CNT] = (uint16_t)((4 << 8) | 2);
      ioregs[y][GE_REG_BG2PA] = 0x0100;
      ioregs[y][GE_REG_BG2PD] = 0x0100;
      ioregs[y][GE_REG_BG3PA] = 0x0100;
      ioregs[y][GE_REG_BG3PD] = 0x0100;
   }
   logbuf[0].tag = 80 | (GE_LOG_PAL << 8);
   logbuf[0].old_v = 0x100; logbuf[0].new_v = 0x200;
   CHECK(check(1, 0) == 0 && plan.bands.n == 2, "Mode 2 2-band frame refused");
   logbuf[1].tag = 120 | (GE_LOG_PAL << 8);
   logbuf[1].old_v = 0x200; logbuf[1].new_v = 0x201;
   CHECK((check(2, 0) & GE_WHY_BANDS) != 0, "Mode 2 3-band frame accepted");
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BG3CNT] = (uint16_t)(0x4000 | (4 << 8) | 2);
   CHECK((check(1, 0) & GE_WHY_ATLAS) != 0, "Mode 2 256x256 affine map accepted");
}

static void test_mode12_bg_mask(void)
{
   uint8_t order[8];
   int y, n, i, has3;

   setup_mode(1, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x0800;   /* BG3, which Mode 1 lacks */
   ioregs[0][GE_REG_BG3CNT] = 1;             /* would sort high if present */
   CHECK(check(0, 0) == 0, "Mode 1 BG3 bit refused");
   CHECK((plan.bg_mask & 0x08u) == 0, "Mode 1 masks BG3");
   n = ge_ppu_layer_order(&plan, order, 8);
   has3 = 0;
   for (i = 0; i < n; i++)
      if (order[i] == 3)
         has3 = 1;
   CHECK(!has3, "Mode 1 layer order has no BG3");
   ioregs[50][GE_REG_BG3CNT] = 3;
   CHECK(check(0, 0) == 0, "Mode 1 BG3 control change refused");

   setup_mode(2, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_DISPCNT] |= 0x0300;   /* BG0/BG1, which Mode 2 lacks */
   CHECK(check(0, 0) == 0, "Mode 2 BG0/1 bit refused");
   CHECK((plan.bg_mask & 0x03u) == 0, "Mode 2 masks BG0/BG1");
}

static void test_mode12_st_targets(void)
{
   int y;

   setup_mode(1, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] |= 0x1700;   /* OBJ + BG0/BG1/BG2 */
      ioregs[y][GE_REG_BLDCNT] = 0x2700;     /* BG0/1/2 + backdrop 2nd */
   }
   oam[0] = (uint16_t)(10 | (1 << 10));      /* semi-transparent OBJ */
   CHECK(check(0, 0) == 0, "Mode 1 agreeing ST targets refused");
   CHECK(plan.st_blend == 1, "Mode 1 ST blend when all agree on 1");
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BLDCNT] = 0x0100;     /* only BG0 */
   CHECK((check(0, 0) & GE_WHY_BLD) != 0, "Mode 1 disagreeing ST targets accepted");

   setup_mode(4, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
      ioregs[y][GE_REG_BLDCNT] = 0x2400;     /* BG2 + backdrop */
   }
   oam[0] = (uint16_t)(10 | (1 << 10));      /* semi-transparent OBJ */
   oam[2] = 0x200;                          /* bitmap modes: tile 512+ */
   CHECK(check(0, 0) == 0, "Mode 4 agreeing ST targets refused");
   CHECK(plan.st_blend == 1, "Mode 4 ST blend when BG2 and backdrop both 1");
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BLDCNT] = 0x0400;     /* BG2 only */
   CHECK((check(0, 0) & GE_WHY_BLD) != 0, "Mode 4 disagreeing ST targets accepted");
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BLDCNT] = 0x0000;     /* both 0 */
   CHECK(check(0, 0) == 0 && plan.st_blend == 0, "Mode 4 0/0 ST targets refused");
}

static void put_obj(int n, int x, int y, int st)
{
   oam[n * 4 + 0] = (uint16_t)(y | (st ? (1 << 10) : 0));
   oam[n * 4 + 1] = (uint16_t)x;
   oam[n * 4 + 2] = 0x200;                  /* bitmap modes: tile 512+ */
}

static void test_overlapping_blended_obj(void)
{
   int y;

   setup_mode(4, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
      ioregs[y][GE_REG_BLDCNT] = 0x2400;
   }
   put_obj(0, 10, 10, 1);
   put_obj(1, 12, 12, 1);
   {
      uint32_t w = check(0, 0);
      CHECK(plan.nobj == 2, "two OBJs planned");
      CHECK(plan.st_obj == 1, "ST OBJ flagged");
      CHECK(plan.st_blend == 1, "ST OBJ blends");
      CHECK((w & GE_WHY_BLD) != 0, "overlapping ST OBJs accepted");
   }

   put_obj(1, 12, 12, 0);                    /* ST over an opaque OBJ */
   CHECK((check(0, 0) & GE_WHY_BLD) != 0, "ST OBJ over an overlapping OBJ accepted");

   put_obj(1, 40, 40, 1);                    /* no overlap */
   CHECK(check(0, 0) == 0, "non-overlapping ST OBJs refused");

   /* Two opaque OBJs, but OBJ is a 1st target of alpha blending. */
   for (y = 0; y < GE_PPU_LINES; y++)
      ioregs[y][GE_REG_BLDCNT] = 0x2050;     /* OBJ 1st, backdrop 2nd */
   put_obj(1, 12, 12, 0);
   CHECK((check(0, 0) & GE_WHY_BLD) != 0, "overlapping blended OBJs accepted");
}

static void test_aff_poly_y0(void)
{
   ge_ppu_aff a;
   ge_ppu_aff_vtx v[18];
   int n, i, on_y0 = 0;

   memset(&a, 0, sizeof(a));
   a.ref_x = 1000;
   a.ref_y = 1000;
   a.pa = 0x100; a.pb = 0x40;
   a.pc = 0x20;  a.pd = 0x100;
   a.w = 200; a.h = 200;
   n = ge_ppu_aff_poly(&a, 40, 41, v, 18);
   CHECK(n > 0, "affine BG band outside the source");
   for (i = 0; i < n; i++)
   {
      float x = v[i].x - 0.5f, y = v[i].y - 0.5f;
      if (y > 40.01f || y < 39.99f)
         continue;
      float want = (float)a.ref_x + (float)a.pa * x;
      on_y0 = 1;
      /* At y == y0 the sample is (ref_x + pa*x)/256: no pb*y0. */
      CHECK(v[i].u * 256.0f - want < 2.0f && want - v[i].u * 256.0f < 2.0f,
            "affine BG y0 reference double-counted");
   }
   CHECK(on_y0, "no vertex on the band's first line");
}

static void test_aff_obj_poly_clip(void)
{
   ge_ppu_obj o;
   ge_ppu_aff_vtx v[18];
   int n, i;

   memset(&o, 0, sizeof(o));
   o.x = 110; o.y = -8;
   o.w = 32;  o.h = 32;
   o.affine = 1;
   o.aff_dx = 0x200;  o.aff_dmx = 0;
   o.aff_dy = 0;      o.aff_dmy = 0x200;   /* 2x scale */
   o.tex_x = 0; o.tex_y = 64;

   n = ge_ppu_aff_obj_poly(&o, 0, 0, 240, 160, v, 18);
   CHECK(n > 0, "affine OBJ crossing the top edge produced nothing");
   for (i = 0; i < n; i++)
   {
      CHECK(v[i].x >= 0.0f && v[i].x <= 240.5f, "affine OBJ vertex x outside");
      CHECK(v[i].y >= 0.0f && v[i].y <= 160.5f, "affine OBJ vertex y outside");
      CHECK(v[i].u >= -0.01f && v[i].u <= 32.01f, "affine OBJ u outside");
      CHECK(v[i].v >= 63.99f && v[i].v <= 96.01f, "affine OBJ v outside");
   }
}

static void test_st_obj_fade_refused(void)
{
   int y;

   setup_mode(4, 0);
   for (y = 0; y < GE_PPU_LINES; y++)
   {
      ioregs[y][GE_REG_DISPCNT] |= 0x1000;
      ioregs[y][GE_REG_BLDCNT] = 0x20B4;   /* fade, BG2+OBJ+backdrop 1st */
      ioregs[y][GE_REG_BLDY] = 8;
   }
   oam[0] = (uint16_t)(10 | (1 << 10));
   oam[2] = 0x200;
   CHECK((check(0, 0) & GE_WHY_BLD) != 0, "ST OBJ under a fade accepted");
   oam[0] = 10;                            /* plain OBJ: the fade is fine */
   CHECK(check(0, 0) == 0, "plain OBJ under a fade refused");
}

static void test_bitmap_affine_identity(void)
{
   int y, m;

   for (m = 3; m <= 4; m++)
   {
      setup_mode((unsigned)m, 0);
      CHECK(check(0, 0) == 0 && plan.bm_affine == 0,
            "identity bitmap marked affine");
      for (y = 0; y < GE_PPU_LINES; y++)
         affine_line[y][0] = 8 << 8;              /* BG2X = +8 px */
      CHECK(check(0, 0) == 0 && plan.bm_affine == 1,
            "BG2X shift drawn as a plain quad");
      for (y = 0; y < GE_PPU_LINES; y++)
         affine_line[y][0] = 0;
      for (y = 0; y < GE_PPU_LINES; y++)
         affine_line[y][2] = (y << 8) - (4 << 8);  /* BG2Y = -4 px */
      CHECK(check(0, 0) == 0 && plan.bm_affine == 1,
            "BG2Y shift drawn as a plain quad");
      for (y = 0; y < GE_PPU_LINES; y++)
         affine_line[y][2] = y << 8;
      affine_line[80][2] += 0x100;                /* mid-frame shift */
      CHECK(check(0, 0) == 0 && plan.bm_affine == 1,
            "mid-frame reference shift drawn as a plain quad");
      for (y = 0; y < GE_PPU_LINES; y++)
         affine_line[y][2] = y << 8;
   }

   /* No per-line reference array: the seed decides. */
   setup_mode(4, 0);
   affine_seed[0] = 0;
   affine_seed[2] = -(4 << 8);
   CHECK(check_ex(0, 0, NULL, affine_seed) == 0 && plan.bm_affine == 1,
         "non-zero seed drawn as a plain quad");
   affine_seed[2] = 0;
   CHECK(check_ex(0, 0, NULL, affine_seed) == 0 && plan.bm_affine == 0,
         "identity seed marked affine");
}

static void test_bitmap_bg2_prio_midframe(void)
{
   setup_mode(4, 0);
   ioregs[80][GE_REG_BG2CNT] ^= 1;              /* priority change */
   CHECK((check(0, 0) & GE_WHY_BG_CNT) == 0,
         "BG2 priority change without OBJs refused");
   setup_mode(4, 0);
   {
      int y;
      for (y = 0; y < GE_PPU_LINES; y++)
         ioregs[y][GE_REG_DISPCNT] |= 0x1000;
   }
   ioregs[80][GE_REG_BG2CNT] ^= 1;
   CHECK((check(0, 0) & GE_WHY_BG_CNT) != 0,
         "BG2 priority change under OBJs accepted");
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
   test_bitmap_affine_identity();
   test_bitmap_bg2_prio_midframe();
   test_mode5();
   test_bm565();
   test_mode0_plan();
   test_mode0_vram();
   test_mode0_obj();
   test_mode0_tiles();
   test_mode0_tile_copy();
   test_mode0_order();
   test_mode0_compose();
   test_tile_clip();
   test_mode1_bld_and_bands();
   test_windows();
   test_bld();
   test_affine_poly();
   test_aff_poly_y0();
   test_aff_obj_poly_clip();
   test_st_obj_fade_refused();
   test_affine_modes_plan();
   test_affine_bitmap();
   test_mode12_bg_mask();
   test_mode12_st_targets();
   test_overlapping_blended_obj();
   test_decode();
   test_affine_decode();
   test_fast_decode_matches();
   test_scratch();
   if (fails)
   {
      printf("test_ge_ppu: %d FAIL\n", fails);
      return 1;
   }
   printf("test_ge_ppu: ok (Mode 0/3/4/5 plan, palette bands, log regions, "
          "OBJ parse/decode, affine OBJ, scratch, bitmap colour, tile walk, "
          "windows, colour effects, affine layers)\n");
   return 0;
}
