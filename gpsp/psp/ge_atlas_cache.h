/* ge_atlas_cache.h -- the GE text atlas cache, pure C (Stage 6.1).
 *
 * A tile is keyed by its PHYSICAL BG VRAM offset, not by (BG, tile number):
 * two layers that point at the same bytes share one atlas slot.  Each entry
 * remembers the VRAM page generation it was copied at, so a frame whose BG
 * VRAM did not change copies nothing and flushes nothing.
 *
 * video_psp.c owns the actual atlas bytes and calls ge_ppu_tile_copy() for a
 * NEW or STALE result; this header only decides.  test_ge_atlas.c exercises
 * it on the host. */
#ifndef GE_ATLAS_CACHE_H
#define GE_ATLAS_CACHE_H

#include <stdint.h>
#include <string.h>

#define GEAC_T4_PHYS 2048u   /* 64 KiB / 32 B */
#define GEAC_T8_PHYS 1024u   /* 64 KiB / 64 B */
#define GEAC_BANKS   16u

#define GEAC_HIT   0
#define GEAC_NEW   1
#define GEAC_STALE 2
#define GEAC_FULL  (-1)

typedef struct ge_atlas_cache
{
   uint16_t slot4[GEAC_T4_PHYS];
   uint32_t gen4[GEAC_T4_PHYS];
   uint16_t slot8[GEAC_T8_PHYS];
   uint32_t gen8[GEAC_T8_PHYS];
   int n4, n8;
   int cap4, cap8;
   const void *t4, *t8;
} ge_atlas_cache;

static inline void ge_atlas_cache_init(ge_atlas_cache *c)
{
   memset(c, 0, sizeof(*c));
   memset(c->slot4, 0xFF, sizeof(c->slot4));
   memset(c->slot8, 0xFF, sizeof(c->slot8));
}

static inline void ge_atlas_cache_invalidate4(ge_atlas_cache *c)
{
   c->n4 = 0;
   memset(c->slot4, 0xFF, sizeof(c->slot4));
}

static inline void ge_atlas_cache_invalidate8(ge_atlas_cache *c)
{
   c->n8 = 0;
   memset(c->slot8, 0xFF, sizeof(c->slot8));
}

static inline void ge_atlas_cache_invalidate(ge_atlas_cache *c)
{
   ge_atlas_cache_invalidate4(c);
   ge_atlas_cache_invalidate8(c);
}

/* The pool split can change between frames (Mode 0 vs Mode 1/2, affine maps).
 * Any change of base or capacity makes every slot address meaningless.
 * Returns 1 when it invalidated. */
static inline int ge_atlas_cache_set_pool(ge_atlas_cache *c,
   const void *t4, const void *t8, int cap4, int cap8)
{
   if (c->t4 == t4 && c->t8 == t8 && c->cap4 == cap4 && c->cap8 == cap8)
      return 0;
   c->t4 = t4;
   c->t8 = t8;
   c->cap4 = cap4;
   c->cap8 = cap8;
   ge_atlas_cache_invalidate(c);
   return 1;
}

/* Resolve one visible tile.  `off` is the physical BG VRAM offset (0..65535),
 * `eff_gen` the effective page generation for off >> 10.  On NEW/STALE the
 * caller copies the tile into *slot; on HIT it does nothing.  `dirty_rows`
 * is a bit per 32-slot atlas row (bit r = slots r*32..r*32+31).
 * Returns GEAC_FULL when this atlas has no slot left. */
static inline int ge_atlas_cache_tile(ge_atlas_cache *c, int is8,
   unsigned off, uint32_t eff_gen, unsigned *slot, uint32_t *dirty_rows)
{
   uint16_t *slots = is8 ? c->slot8 : c->slot4;
   uint32_t *gens  = is8 ? c->gen8  : c->gen4;
   int *n          = is8 ? &c->n8   : &c->n4;
   int cap         = is8 ? c->cap8  : c->cap4;
   unsigned idx    = is8 ? ((off & 0xFFFFu) >> 6) : ((off & 0xFFFFu) >> 5);
   unsigned lim    = is8 ? GEAC_T8_PHYS : GEAC_T4_PHYS;

   if (idx >= lim)
      return GEAC_FULL;
   if (slots[idx] != 0xFFFFu)
   {
      if (gens[idx] == eff_gen)
         return GEAC_HIT;
      *slot = slots[idx];
      gens[idx] = eff_gen;
      *dirty_rows |= 1u << (*slot >> 5);
      return GEAC_STALE;
   }
   if (*n >= cap)
      return GEAC_FULL;
   *slot = (unsigned)(*n)++;
   slots[idx] = (uint16_t)*slot;
   gens[idx] = eff_gen;
   *dirty_rows |= 1u << (*slot >> 5);
   return GEAC_NEW;
}

/* Stable counting sort of tile indices by palette bank, in one linear pass:
 * bank b's tiles are order[boff[b] .. boff[b]+bcnt[b]), in their original
 * relative order (the same sequence the old 16-pass scan emitted). */
static inline void ge_bucket_banks(const uint8_t *bank, unsigned n,
   uint16_t bcnt[GEAC_BANKS], uint16_t boff[GEAC_BANKS], uint16_t *order)
{
   uint16_t next[GEAC_BANKS];
   unsigned i, b;

   for (b = 0; b < GEAC_BANKS; b++)
      bcnt[b] = 0;
   for (i = 0; i < n; i++)
      bcnt[bank[i] & 15u]++;
   boff[0] = 0;
   for (b = 1; b < GEAC_BANKS; b++)
      boff[b] = (uint16_t)(boff[b - 1] + bcnt[b - 1]);
   for (b = 0; b < GEAC_BANKS; b++)
      next[b] = boff[b];
   for (i = 0; i < n; i++)
   {
      b = bank[i] & 15u;
      order[next[b]++] = (uint16_t)i;
   }
}

#endif /* GE_ATLAS_CACHE_H */
