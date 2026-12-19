/* me_render_glue.cc — run the GBA scanline renderer (video.cc) ON the Media
 * Engine: the LIVE pipeline (mailbox v2).
 *
 * The input set and the 160-line replay loop are the ones proven bit-exact on
 * the desktop twice over: RENDER_REPLAY (~81k frames, full-register log) and
 * ME_CAP_VALIDATE (~61k frames, THIS slim capture struct).  What this file
 * adds is the two-phase hardware protocol:
 *
 *   phase 1 — SNAPSHOT: copy the live core vram/oam/palette into the
 *             engine's own copies (cached reads, invalidate first), then
 *             publish input_seq so the host resumes emulating the next frame.
 *   phase 2 — RENDER:   replay the me_capture_frame through update_scanline()
 *             into the engine's frame buffer, then write pitched rows to the host's
 *             staging buffer (uncached, so the GE sees them with no ME
 *             writeback), and return a frame checksum.
 *
 * ME rules (psp/me/main.c header): no syscalls, cache ops via
 * __builtin_allegrex_cache only.  The 122 KB of video.o .text vs the ME's
 * 16 KB I-cache measured ~10 ms/frame median on hardware (bench, 198 samples)
 * — viable against the ~16.7 ms frame budget. */
extern "C" {
#include "common.h"          /* update_scanline, gba_screen_pixels,
                              * affine_reference_x/y, reg, OAM_UPDATED,
                              * me_capture_frame (video.h), GBA_SCREEN_PITCH */
}
#include "me_mbox.h"
/* The 2x buffer is written CACHED on the engine (scale2x.h SCALE2X_ME_CACHE):
 * each output row is claimed, written and written back line by line, instead
 * of paying uncached read-modify-write through the bus. */
#ifdef __mips__
#define SCALE2X_ME_CACHE
#endif
#include "../scale2x.h"     /* the shared 2x kernels (host tests run them too) */
#include "me_fast_bitmap.h" /* the static bitmap 3/4/5 fast path (host test too) */

/* Must match gba_memory.h -- the ME does not include it. */
#define VRAM_DIRTY_SHIFT 10
#define VRAM_DIRTY_PAGES ((1024 * 96) >> VRAM_DIRTY_SHIFT)

/* THE WORK AREA (me_mbox.h): the VRAM mirror, the OBJ lists and the frame the
 * renderer draws into are the host's memory, named in every render desc.  The
 * first two are video.cc's (me_render_data.c holds the pointers it reads);
 * the frame is ours.  All three are set at the top of every render, from that
 * render's desc, and used by nothing outside it -- so there is no pointer here
 * that can outlive the memory it names. */
extern "C" {
extern u8 *me_work_vram, *me_work_vram_obj, *me_work_obj;
void me_obj_lists_reset(void);          /* video.cc */
}
static u16 *me_out;
/* The two sides agree on sizes through me_mbox.h alone; these are the shapes
 * the renderer actually uses (video.cc: obj_priority_list[5][160][128]). */
static_assert(GBA_SCREEN_PITCH * (160 + 1) * sizeof(u16) <= ME_WORK_OUT_BYTES,
              "the renderer's frame does not fit ME_WORK_OUT_BYTES");
static_assert(ME_SCALE2X_W == GBA_SCREEN_PITCH,
              "the GE stage checksum covers the visible 1x row");
static_assert(5 * 160 * 128 == ME_WORK_OBJ_BYTES && 1024 * 96 == ME_WORK_VRAM_BYTES,
              "ME_WORK_* no longer match the renderer's buffers");
static_assert((ME_WORK_BYTES & 63u) == 0 && (ME_WORK_OBJ_OFF & 63u) == 0 &&
              (ME_WORK_OUT_OFF & 63u) == 0,
              "the work area must be whole 64-byte cache lines");
/* The desc is handed over in 128 bytes of the host's carve: the appended
 * Scale2x fields must keep it inside. */
static_assert(sizeof(me_render_desc) <= 128,
              "me_render_desc outgrew the 128 bytes me_rend_init carves");

/* The work area this module last brought to a known state, and the host's
 * generation for it.  Module .bss, so zero -- "none" -- after every load; the
 * host's generations start at 1. */
static unsigned int me_work_seen, me_work_gen_seen;
/* The colour LUT address this module has invalidated (0 = none yet). */
static unsigned int me_lut_seen;

/* Called by the dispatcher every time the ME comes out of reset.  The host
 * rebuilds the renderer after a sleep and says so with a new work_gen; this
 * is the same statement made from our side, for the sleep the host did not
 * manage to tear down for (main_psp.c, power_cb: teardown_skipped). */
extern "C" void me_render_boot(void)
{
   me_work_seen     = 0;
   me_work_gen_seen = 0;
   me_lut_seen      = 0;
}

/* Invalidate a main-RAM span in the ME D-cache before a cached read, so we see
 * the host's freshly written data and never a stale line. */
static void me_inv(unsigned int cached_addr, int nbytes)
{
   /* Line-aligned walk: stepping 64 from an UNALIGNED start misses the last
    * line whenever (addr % 64) + nbytes spills into one more line -- e.g. the
    * 96-byte vram_clean map at a line offset above 32 would leave the map's
    * tail (OBJ VRAM pages) served from a stale ME cache line. */
   unsigned int a   = cached_addr & ~63u;
   unsigned int end = cached_addr + (unsigned int)nbytes;
   for (; a < end; a += 64)
      __builtin_allegrex_cache(0x19, (int)a);
}

/* The page, OAM and palette copies of phase 1: whole 64-byte lines, each
 * aligned destination line claimed without a fetch (me_copy.cc). */
extern "C" void me_copy_span(void *dst, const void *src, unsigned int nbytes);

/* ONE 2x KERNEL PER FUNCTION, never inlined into the renderer.
 *
 * On the ME the kernels are always_inline (scale2x.h S2X_HOT_INLINE), so with
 * three of them in me_render_run the compiler had to fit three kernels' live
 * values into one function: it spilled to the stack in the hot loops and the
 * whole 7.5 KB body fought for the I-cache.  A noinline wrapper gives each
 * kernel the full MIPS register file and its own compact code; me_render_run
 * stays small.  Measured (psp-objdump): see the DEVLOG. */
static __attribute__((noinline)) void me_run_scale2x_sharp(const u16 *src,
                                                           unsigned src_pitch,
                                                           u16 *dst,
                                                           unsigned dst_pitch,
                                                           uint32_t *sum_out)
{
   scale2x_sharp_rgb565_ex(src, ME_SCALE2X_W, ME_SCALE2X_H, src_pitch,
                          dst, dst_pitch, sum_out);
}

/* A STATIC PLAIN BITMAP FRAME, DRAWN WITHOUT THE TEMPLATE RENDERER (Step 3.1):
 * modes 3/4/5 with only BG2, no OBJ, no window, no colour effect and an
 * identity affine transform on every line.  me_fast_bitmap.h holds the
 * checks and the loops; this names the engine's inputs.  Returns 1 when it
 * drew the frame -- the caller then skips the replay -- and 0 to replay,
 * with *why the MFB_WHY_* mask (Step 3.2).
 * noinline: it runs once a frame and must stay compact (16 KiB I-cache). */
static __attribute__((noinline)) int me_fast_bitmap(const me_capture_frame *cap,
                                                   u16 *out,
                                                   uint32_t *why)
{
   return mfb_draw(cap->ioregs,
                   cap->affine_seed,
#if ME_AFFINE_LINES
                   cap->affine_line,
#else
                   NULL,
#endif
#if ME_MIDFRAME_LOG
                   cap->log_n, cap->log_flags,
#else
                   0, 0,
#endif
                   out, me_work_vram, palette_ram_converted,
                   video_color_mode, video_color_lut, why);
}

/* Non-volatile local snapshot of me_render_desc, copied strictly after
 * me_inv() + sync so GCC never re-reads the shared descriptor or hoists any
 * field load ahead of cache invalidation (Stage 5.2, Mailbox v4). */
typedef struct me_render_local
{
   unsigned int vram;
   unsigned int oam;
   unsigned int palette;
   unsigned int capture;
   unsigned int out;
   unsigned int out_pitch;
   unsigned int vram_clean;
   unsigned int work;
   unsigned int work_bytes;
   unsigned int work_gen;
   unsigned int color_magic;
   unsigned int color_mode;
   unsigned int color_lut;
   unsigned int scale2x_magic;
   unsigned int scale2x_en;
   unsigned int scale2x_out;
   unsigned int scale2x_pitch;
} me_render_local;

static inline void me_snapshot_desc(me_render_local *dst,
                                    const volatile me_render_desc *src)
{
   dst->vram          = src->vram;
   dst->oam           = src->oam;
   dst->palette       = src->palette;
   dst->capture       = src->capture;
   dst->out           = src->out;
   dst->out_pitch     = src->out_pitch;
   dst->vram_clean    = src->vram_clean;
   dst->work          = src->work;
   dst->work_bytes    = src->work_bytes;
   dst->work_gen      = src->work_gen;
   dst->color_magic   = src->color_magic;
   dst->color_mode    = src->color_mode;
   dst->color_lut     = src->color_lut;
   dst->scale2x_magic = src->scale2x_magic;
   dst->scale2x_en    = src->scale2x_en;
   dst->scale2x_out   = src->scale2x_out;
   dst->scale2x_pitch = src->scale2x_pitch;
}

static unsigned int me_render_refuse(volatile me_mbox *mb,
                                     unsigned int seq,
                                     unsigned int err)
{
   mb->render_error = err;
   mb->refused_seq  = seq;
#ifdef __mips__
   __asm__ volatile("sync" ::: "memory");
#endif
   mb->input_seq    = seq;
   return 0;
}

/* ME_CMD_RENDER entry (called from me_dispatch with the command's seq).
 * Returns an additive checksum of the output frame. */
extern "C" unsigned int me_render_run(volatile me_mbox *mb, unsigned int seq)
{
   const unsigned int addr = mb->arg0 & ~0x40000000u;
   const volatile me_render_desc *shared;
   me_render_local d;
   const me_capture_frame *cap;
   uint32_t sum = 0;
   unsigned int work, fresh;
   bool has_s2x, from_out, want_2x, only_2x;
   unsigned int s2x_mode;

   if (!addr || (addr & 63u))
      return me_render_refuse(mb, seq, ME_ERR_DESC);

   /* Invalidate BOTH 64-byte cache lines of me_render_desc BEFORE reading any
    * field of the shared descriptor (fixes the 0x81 -> 0x01 stale-cache race). */
   me_inv(addr, (int)sizeof(me_render_desc));
#ifdef __mips__
   __asm__ volatile("sync" ::: "memory");
#else
   __asm__ volatile("" ::: "memory");
#endif
   shared = (const volatile me_render_desc *)addr;
   me_snapshot_desc(&d, shared);
   __asm__ volatile("" ::: "memory");

   has_s2x = (d.scale2x_magic == ME_SCALE2X_MAGIC);
   if (!has_s2x && d.scale2x_en)
      return me_render_refuse(mb, seq, ME_ERR_FLAGS);
   s2x_mode = has_s2x ? d.scale2x_en : ME_SCALE2X_OFF;
   if (s2x_mode != ME_SCALE2X_OFF &&
       s2x_mode != ME_SCALE2X_SHARP &&
       s2x_mode != (ME_SCALE2X_SHARP | ME_SCALE2X_FROM_OUT))
      return me_render_refuse(mb, seq, ME_ERR_SCALE2X);

   from_out = (s2x_mode == (ME_SCALE2X_SHARP | ME_SCALE2X_FROM_OUT));
   want_2x  = (s2x_mode == ME_SCALE2X_SHARP) || from_out;
   only_2x  = (s2x_mode == ME_SCALE2X_SHARP) && !d.out;

   if (want_2x)
   {
      if (!d.scale2x_out || (d.scale2x_out & 63u) ||
          (d.scale2x_pitch & 31u) ||
          d.scale2x_pitch < 2u * ME_SCALE2X_W + 1u)
         return me_render_refuse(mb, seq, ME_ERR_SCALE2X);
   }

   /* ---- Step 3.4: 2x ONLY, FROM THE HOST'S GE-DRAWN STAGE ----------------
    * The host drew the 1x frame on the GE into d.out and asks for nothing
    * but the 2x kernel over it.  No live core array is read, so input_seq is
    * published at once: the host resumes emulation with no wait at all. */
   if (from_out)
   {
      unsigned int src_a = d.out & ~0x40000000u;
      unsigned int dst_a = d.scale2x_out & ~0x40000000u;
      unsigned int src_bytes, dst_bytes;
      const u16 *src;
      u16 *dst;

      if (!src_a || (src_a & 63u) ||
          (d.out_pitch & 31u) || d.out_pitch < GBA_SCREEN_PITCH)
         return me_render_refuse(mb, seq, ME_ERR_OUTPUT);
      src_bytes = d.out_pitch * ME_SCALE2X_H * 2u;
      dst_bytes = d.scale2x_pitch * (2u * ME_SCALE2X_H + 1u) * 2u;
      if (src_a < dst_a + dst_bytes && dst_a < src_a + src_bytes)
         return me_render_refuse(mb, seq, ME_ERR_OUTPUT);

      src = (const u16 *)src_a;
      dst = (u16 *)dst_a;
      mb->input_seq = seq;          /* host may resume emulation NOW */
      me_inv(src_a, (int)src_bytes);
      me_run_scale2x_sharp(src, d.out_pitch, dst, d.scale2x_pitch, &sum);
#ifdef __mips__
      /* Every writeback is in RAM before the host can read the picture (and
       * before render_ok_seq / done_seq publish this render). */
      __asm__ volatile("sync" ::: "memory");
#endif
      mb->mfb_why       = 0;
      mb->render_error  = ME_ERR_NONE;
      mb->render_ok_seq = seq;
      return sum;
   }

   if (!d.vram || !d.oam || !d.palette || !d.capture)
      return me_render_refuse(mb, seq, ME_ERR_INPUT);
   if ((!d.out && !only_2x) || (d.out && d.out_pitch < GBA_SCREEN_PITCH))
      return me_render_refuse(mb, seq, ME_ERR_OUTPUT);

   /* NO WORK AREA, NO RENDER.  There is nothing in this module to fall back
    * on -- that is the point of the change -- so a desc without a usable area
    * is refused, out loud: the host reads refused_seq / render_error when it
    * retires the command and goes back to drawing on the main CPU. */
   work = d.work & ~0x40000000u;
   if (!work || (work & 63u) || d.work_bytes < ME_WORK_BYTES)
      return me_render_refuse(mb, seq, ME_ERR_WORK);

   me_work_vram     = (u8 *)(work + ME_WORK_VRAM_OFF);
   me_work_vram_obj = me_work_vram + 0x10000;
   me_work_obj      = (u8 *)(work + ME_WORK_OBJ_OFF);
   me_out           = (u16 *)(work + ME_WORK_OUT_OFF);
   fresh = (work != me_work_seen || d.work_gen != me_work_gen_seen);

   /* ---- phase 1: snapshot the live core arrays ------------------------- */
   if (d.vram_clean && !fresh)
   {
      const unsigned char *cl =
         (const unsigned char *)(d.vram_clean & ~0x40000000u);
      const unsigned char *src =
         (const unsigned char *)(d.vram & ~0x40000000u);
      unsigned int p;
      me_inv(d.vram_clean & ~0x40000000u, VRAM_DIRTY_PAGES);
      for (p = 0; p < VRAM_DIRTY_PAGES; p++)
      {
         if (cl[p])
            continue;                       /* clean: eDRAM copy still valid */
         me_inv((unsigned int)(src + (p << VRAM_DIRTY_SHIFT)),
                1u << VRAM_DIRTY_SHIFT);
         me_copy_span(me_work_vram + (p << VRAM_DIRTY_SHIFT),
                      src + (p << VRAM_DIRTY_SHIFT), 1u << VRAM_DIRTY_SHIFT);
      }
   }
   else
   {
      me_inv(d.vram & ~0x40000000u, 1024 * 96);
      me_copy_span(me_work_vram, (const void *)(d.vram & ~0x40000000u), 1024 * 96);
   }
   me_inv(d.oam     & ~0x40000000u, 512 * 2);
   me_copy_span(oam_ram, (const void *)(d.oam & ~0x40000000u), 512 * 2);
   me_inv(d.palette & ~0x40000000u, 512 * 2);
   me_copy_span(palette_ram_converted,
                (const void *)(d.palette & ~0x40000000u), 512 * 2);
   {
      unsigned int mode = d.color_magic == ME_COLOR_MAGIC ? d.color_mode : 0;
      unsigned int lut  = d.color_lut & ~0x40000000u;
      if (mode >= VIDEO_COLOR_MODES || (mode == VIDEO_COLOR_GBA && !lut))
         mode = VIDEO_COLOR_NATIVE;
      if (mode == VIDEO_COLOR_GBA && lut != me_lut_seen)
      {
         me_inv(lut, ME_COLOR_LUT_BYTES);   /* read only: never dirty here */
         me_lut_seen = lut;
      }
      video_color_mode = mode;
      video_color_lut  = (const u16 *)lut;
      video_color_palette(palette_ram_converted);
   }
#ifdef __mips__
   __asm__ volatile("sync" ::: "memory");
#endif
   mb->input_seq = seq;              /* host may resume emulation NOW */

   me_inv(d.capture & ~0x40000000u, sizeof(me_capture_frame));
#if ME_MIDFRAME_LOG
   {
      const me_capture_frame *c =
         (const me_capture_frame *)(d.capture & ~0x40000000u);
      if (c->log_n && c->log_addr)
         me_inv(c->log_addr & ~0x40000000u, c->log_n * sizeof(me_log_entry));
   }
#endif

   if (fresh)
   {
      me_obj_lists_reset();
      memset(me_work_obj, 0, ME_WORK_OBJ_BYTES);
      memset(me_out, 0, ME_WORK_OUT_BYTES);
      me_work_seen     = work;
      me_work_gen_seen = d.work_gen;
   }

   /* ---- phase 2: render from the capture ------------------------------- */
   cap = (const me_capture_frame *)(d.capture & ~0x40000000u);
   sprite_limit      = 1;
   skip_next_frame   = 0;
   gba_screen_pixels = me_out;
   affine_reference_x[0] = cap->affine_seed[0];
   affine_reference_x[1] = cap->affine_seed[1];
   affine_reference_y[0] = cap->affine_seed[2];
   affine_reference_y[1] = cap->affine_seed[3];
   reg[OAM_UPDATED] = cap->oam_updated;

   {
      uint32_t why = 0;
      if (!me_fast_bitmap(cap, me_out, &why))
         me_replay_lines(cap, NULL, 1);
      mb->mfb_why = why;
   }

   if (d.out)
   {
      const unsigned int *src = (const unsigned int *)me_out;
      unsigned int pitchb = d.out_pitch * 2;
      int row;
#ifdef __mips__
      if (!(d.out & 63u) && !(d.out_pitch & 31u))
      {
         unsigned int dst = d.out & ~0x40000000u;
         for (row = 0; row < 160; row++)
         {
            unsigned int *o = (unsigned int *)(dst + (unsigned)row * pitchb);
            unsigned int w;
            s2x_claim_row(o, GBA_SCREEN_PITCH * 2u - 32u);   /* 7 lines */
            for (w = 0; w < (GBA_SCREEN_PITCH * 2u) / 4u; w++)
            {
               o[w] = src[w];
               sum += src[w];
            }
            s2x_flush_row(o, GBA_SCREEN_PITCH * 2u + 32u);    /* 8 lines */
            src += (GBA_SCREEN_PITCH * 2u) / 4u;
         }
         __asm__ volatile("sync" ::: "memory");
      }
      else
#endif
      {
         unsigned int dst = d.out | 0x40000000u;
         for (row = 0; row < 160; row++)
         {
            unsigned int *o = (unsigned int *)(dst + (unsigned)row * pitchb);
            unsigned int w;
            for (w = 0; w < (GBA_SCREEN_PITCH * 2u) / 4u; w++)
            {
               o[w] = src[w];
               sum += src[w];
            }
            src += (GBA_SCREEN_PITCH * 2u) / 4u;
         }
      }
   }
   if (want_2x)
   {
      u16 *dst = (u16 *)(d.scale2x_out & ~0x40000000u);
      me_run_scale2x_sharp(me_out, GBA_SCREEN_PITCH, dst, d.scale2x_pitch, NULL);
#ifdef __mips__
      __asm__ volatile("sync" ::: "memory");
#endif
   }
#ifdef __mips__
   __asm__ volatile("sync" ::: "memory");
#endif
   mb->render_error  = ME_ERR_NONE;
   mb->render_ok_seq = seq;
   return sum;
}
