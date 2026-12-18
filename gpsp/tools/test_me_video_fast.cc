/* test_me_video_fast.cc -- video.cc's ME_PRX_BUILD fast arms against the
 * general ones, bit for bit: render_scanline_bitmap's bitmap blit (modes
 * 3/4/5, every render type) and merge_blend (every blend type, st_objs and
 * can_saturate arm, every start/end alignment).
 *
 * tools/tests/test_me_video_fast.py extracts the production regions of
 * video.cc into vdtypes.inc / bitmap.inc / merge.inc.  Each function is
 * compiled TWICE from the same text: once with ME_PRX_BUILD undefined (the
 * general code) and once with it defined (the engine's), in two namespaces,
 * and the two run on the same inputs.  Only the platform around them is
 * stubbed here.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int16_t  s16;
typedef int32_t  s32;

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define eswap16(v) (v)

/* gba_memory.h's REG_* indices (this test does not link the core). */
enum {
  REG_DISPCNT = 0x00, REG_BG2CNT = 0x06, REG_BG2PA = 0x10, REG_BG2PB = 0x11,
  REG_BG2PC = 0x12, REG_BG2PD = 0x13, REG_MOSAIC = 0x26, REG_BLDCNT = 0x28,
  REG_BLDALPHA = 0x29, REG_BLDY = 0x2A
};
static u16 io_registers[512];
#define read_ioreg(r) (io_registers[(r)])

static u8  vram[1024 * 96];
static s32 affine_reference_x[2], affine_reference_y[2];
static u16 palette_ram_converted[512];

/* The production direct-colour step, as a stand-in of the same shape: every
 * 15-bit value maps somewhere distinct, so a missed or doubled pixel shows. */
static u16 video_color_direct(u32 v)
{
  return (u16)((v * 2654435761u) >> 16);
}

#define VP_ENTER2(s) do {} while (0)
#define VP_CNT(c, n) do {} while (0)
#define VP_LEAVE2(s) do {} while (0)

#include "vdtypes.inc"

namespace ref {
#include "bitmap.inc"
#include "merge.inc"
}
#define ME_PRX_BUILD 1
namespace opt {
#include "bitmap.inc"
#include "merge.inc"
}
#undef ME_PRX_BUILD

static int fails;
#define CHECK(c, msg) \
   do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); } } while (0)

static u32 rnd_state = 1;
static u32 rnd(void)
{
   rnd_state = rnd_state * 1664525u + 1013904223u;
   return rnd_state;
}

/* ---- render_scanline_bitmap ------------------------------------------- */

static u32 line_ref[240], line_opt[240];

#define BM_AB(RDK, DSTT, MODE, SRC)                                            \
   do {                                                                       \
      ref::render_scanline_bitmap<RDK, DSTT, MODE, SRC, 240, 160,            \
                                  ref::BLIT, false>(                          \
         start, end, (DSTT *)line_ref, palette_ram_converted);                 \
      opt::render_scanline_bitmap<RDK, DSTT, MODE, SRC, 240, 160,            \
                                  opt::BLIT, false>(                          \
         start, end, (DSTT *)line_opt, palette_ram_converted);                 \
   } while (0)

static void bitmap_ab(int rd, int mode, u32 start, u32 end)
{
   memset(line_ref, 0x5A, sizeof(line_ref));
   memset(line_opt, 0x5A, sizeof(line_opt));
   switch (mode)
   {
   case 3:
      switch (rd)
      {
      case 0: BM_AB(FULLCOLOR, u16, 3, u16); break;
      case 1: BM_AB(INDXCOLOR, u16, 3, u16); break;
      default: BM_AB(STCKCOLOR, u32, 3, u16); break;
      }
      break;
   case 4:
      switch (rd)
      {
      case 0: BM_AB(FULLCOLOR, u16, 4, u8); break;
      case 1: BM_AB(INDXCOLOR, u16, 4, u8); break;
      default: BM_AB(STCKCOLOR, u32, 4, u8); break;
      }
      break;
   default:
      switch (rd)
      {
      case 0: BM_AB(FULLCOLOR, u16, 5, u16); break;
      case 1: BM_AB(INDXCOLOR, u16, 5, u16); break;
      default: BM_AB(STCKCOLOR, u32, 5, u16); break;
      }
      break;
   }
   if (memcmp(line_ref, line_opt, sizeof(line_ref)) != 0)
   {
      fails++;
      printf("FAIL bitmap rd=%d mode=%d start=%u end=%u ax=%d ay=%d\n",
             rd, mode, (unsigned)start, (unsigned)end,
             (int)affine_reference_x[0], (int)affine_reference_y[0]);
   }
}

static void bitmap_sweep(void)
{
   static const u32 spans[][2] = {
      { 0, 240 }, { 0, 239 }, { 1, 240 }, { 1, 239 }, { 5, 200 },
      { 10, 11 }, { 239, 240 }, { 0, 1 }, { 120, 120 }
   };
   static const s32 ax[] = { 0, 0x123, -100, 300, 0xFFFF };
   static const s32 ay[] = { 0, 0x100, 0x4500, 0x7F00 };
   unsigned i, a, k;

   for (i = 0; i < sizeof(vram); i++)
      vram[i] = (u8)rnd();
   for (i = 0; i < 512; i++)
      palette_ram_converted[i] = (u16)rnd();
   io_registers[REG_BG2PA] = 0x100;
   io_registers[REG_BG2PB] = 0;
   io_registers[REG_BG2PC] = 0;
   io_registers[REG_BG2PD] = 0x100;
   io_registers[REG_MOSAIC] = 0;
   for (a = 0; a < sizeof(ax) / sizeof(ax[0]); a++)
      for (k = 0; k < sizeof(spans) / sizeof(spans[0]); k++)
      {
         int mode;
         affine_reference_x[0] = ax[a];
         affine_reference_y[0] = ay[a % (sizeof(ay) / sizeof(ay[0]))];
         for (mode = 3; mode <= 5; mode++)
         {
            int rd;
            io_registers[REG_DISPCNT] = (u16)(0x0400 | mode);
            for (rd = 0; rd < 3; rd++)
               bitmap_ab(rd, mode, spans[k][0], spans[k][1]);
         }
      }
}

/* ---- merge_blend ------------------------------------------------------- */

static u16 dst_ref[240], dst_opt[240];
static u32 src32[240];

template <bool st>
static void merge_ab(int bld, u32 start, u32 end)
{
   int i;
   for (i = 0; i < 240; i++)
      dst_ref[i] = dst_opt[i] = (u16)(i * 37 + 11);
   switch (bld)
   {
   case 0:
      ref::merge_blend<ref::OBJ_BLEND, st>(start, end, dst_ref, src32);
      opt::merge_blend<opt::OBJ_BLEND, st>(start, end, dst_opt, src32);
      break;
   case 1:
      ref::merge_blend<ref::BLEND_ONLY, st>(start, end, dst_ref, src32);
      opt::merge_blend<opt::BLEND_ONLY, st>(start, end, dst_opt, src32);
      break;
   case 2:
      ref::merge_blend<ref::BLEND_BRIGHT, st>(start, end, dst_ref, src32);
      opt::merge_blend<opt::BLEND_BRIGHT, st>(start, end, dst_opt, src32);
      break;
   default:
      ref::merge_blend<ref::BLEND_DARK, st>(start, end, dst_ref, src32);
      opt::merge_blend<opt::BLEND_DARK, st>(start, end, dst_opt, src32);
      break;
   }
   CHECK(memcmp(dst_ref, dst_opt, sizeof(dst_ref)) == 0, "merge_blend differs");
}

static void fill_src(int kind)
{
   int i;
   for (i = 0; i < 240; i++)
   {
      u32 p = rnd();
      switch (kind)
      {
      case 1:  p &= 0x1FF; break;                        /* plain index   */
      case 2:  p = (p & 0x1FF) | 0x200; break;           /* 1st target    */
      case 3:  p = (p & 0x1FF) | 0x400; break;           /* 2nd target    */
      case 4:  p = (p & 0x1FF) | 0x600; break;           /* both          */
      case 5:  p = (p & 0x1FF) | 0x800; break;           /* ST object     */
      case 6:  p = (p & 0x1FF) | 0xC00; break;           /* ST + both     */
      case 7:  p = (p & 0x1FF) | ((rnd() & 0x1FF) << 16); break;
      default: break;                                   /* anything      */
      }
      src32[i] = p;
   }
}

static void merge_sweep(void)
{
   static const u16 alphas[] = { 0x0808, 0x1010, 0x1008, 0x0507, 0x0000, 0x1F1F };
   static const u16 bldys[]  = { 0, 7, 0x1F };
   static const u32 spans[][2] = {
      { 0, 240 }, { 1, 240 }, { 0, 239 }, { 1, 239 }, { 5, 6 },
      { 7, 8 }, { 239, 240 }, { 0, 1 }
   };
   unsigned a, b, k, s;

   for (a = 0; a < sizeof(alphas) / sizeof(alphas[0]); a++)
   {
      io_registers[REG_BLDALPHA] = alphas[a];
      for (b = 0; b < sizeof(bldys) / sizeof(bldys[0]); b++)
      {
         io_registers[REG_BLDY] = bldys[b];
         for (s = 0; s < sizeof(spans) / sizeof(spans[0]); s++)
            for (k = 0; k < 8; k++)
            {
               int bld;
               fill_src((int)k);
               for (bld = 0; bld < 4; bld++)
               {
                  merge_ab<true>(bld, spans[s][0], spans[s][1]);
                  merge_ab<false>(bld, spans[s][0], spans[s][1]);
               }
            }
      }
   }
}

int main(void)
{
   bitmap_sweep();
   merge_sweep();
   if (fails)
   {
      printf("test_me_video_fast: %d FAIL\n", fails);
      return 1;
   }
   printf("test_me_video_fast: ok (bitmap blit and merge_blend, ME arm == "
          "general arm)\n");
   return 0;
}
