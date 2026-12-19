/* test_ge_atlas.c -- the GE text atlas cache and bank bucketing (Stage 6.1).
 *
 * The cache is pure C (psp/ge_atlas_cache.h): a tile is keyed by physical BG
 * VRAM offset and the VRAM page generation it was copied at.  These tests
 * drive it with a model of vram_clean[] / g_vram_page_gen[] exactly as the
 * PSP does, and check that a steady frame copies nothing, a dirty page only
 * re-copies its own tiles, the me_vram_map_consumed() handoff hits, shared
 * char_bases deduplicate, overflow resets once, and the bucketed bank order
 * is the old multi-pass order.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "ge_atlas_cache.h"

static ge_atlas_cache g_cache;

static uint32_t g_page_gen[64];
static uint8_t  g_clean[64];
static unsigned g_copies;
static uint32_t g_dirty;

static uint32_t eff_gen(unsigned off)
{
   unsigned p = (off >> 10) & 63u;
   return g_page_gen[p] + (g_clean[p] == 0u ? 1u : 0u);
}

/* me_vram_map_consumed(): every dirty page becomes clean and advances. */
static void consume(unsigned p)
{
   if (!g_clean[p])
   {
      g_page_gen[p]++;
      g_clean[p] = 1;
   }
}

static int put(int is8, unsigned off, unsigned *slot)
{
   int r = ge_atlas_cache_tile(&g_cache, is8, off, eff_gen(off), slot, &g_dirty);
   if (r == GEAC_NEW || r == GEAC_STALE)
      g_copies++;
   return r;
}

static void reset_counts(void)
{
   g_copies = 0;
   g_dirty = 0;
}

static void test_steady_frame(void)
{
   unsigned s;

   memset(g_page_gen, 0, sizeof(g_page_gen));
   memset(g_clean, 1, sizeof(g_clean));
   ge_atlas_cache_init(&g_cache);
   ge_atlas_cache_set_pool(&g_cache, (void *)1, (void *)2, 64, 32);

   reset_counts();
   assert(put(0, 0x0000u, &s) == GEAC_NEW);
   assert(put(0, 0x0020u, &s) == GEAC_NEW);
   assert(put(0, 0x0400u, &s) == GEAC_NEW);
   assert(g_copies == 3u);
   assert(g_dirty == 1u);              /* slots 0..2 are row 0 */

   reset_counts();
   assert(put(0, 0x0000u, &s) == GEAC_HIT);
   assert(put(0, 0x0020u, &s) == GEAC_HIT);
   assert(put(0, 0x0400u, &s) == GEAC_HIT);
   assert(g_copies == 0u);
   assert(g_dirty == 0u);
}

static void test_dirty_page(void)
{
   unsigned s0, s1, s2;

   memset(g_page_gen, 0, sizeof(g_page_gen));
   memset(g_clean, 1, sizeof(g_clean));
   ge_atlas_cache_init(&g_cache);
   ge_atlas_cache_set_pool(&g_cache, (void *)1, (void *)2, 64, 32);
   put(0, 0x0000u, &s0);               /* page 0 */
   put(0, 0x0400u, &s1);               /* page 1 */
   put(0, 0x0420u, &s2);               /* page 1 */

   g_clean[1] = 0;                     /* a CPU/DMA write this frame */
   reset_counts();
   assert(put(0, 0x0000u, &s1) == GEAC_HIT);    /* page 0 untouched */
   assert(put(0, 0x0400u, &s1) == GEAC_STALE);
   assert(put(0, 0x0420u, &s2) == GEAC_STALE);
   assert(g_copies == 2u);
   assert(s1 == 1u && s2 == 2u);       /* slots reused, not reallocated */
   assert(g_dirty == (1u << (s1 >> 5))); /* both are row 0 */

   /* The handoff: consume the page, next frame hits. */
   consume(1);
   reset_counts();
   assert(put(0, 0x0400u, &s1) == GEAC_HIT);
   assert(put(0, 0x0420u, &s2) == GEAC_HIT);
   assert(g_copies == 0u);
   assert(g_dirty == 0u);
}

static void test_shared_char_base(void)
{
   unsigned s;

   memset(g_page_gen, 0, sizeof(g_page_gen));
   memset(g_clean, 1, sizeof(g_clean));
   ge_atlas_cache_init(&g_cache);
   ge_atlas_cache_set_pool(&g_cache, (void *)1, (void *)2, 64, 32);

   assert(put(0, 0x1000u, &s) == GEAC_NEW);   /* BG0 references it ... */
   assert(put(0, 0x1000u, &s) == GEAC_HIT);   /* ... and BG1 the same tile */
   assert(g_cache.n4 == 1);
}

static void test_overflow_reset(void)
{
   unsigned s;

   memset(g_page_gen, 0, sizeof(g_page_gen));
   memset(g_clean, 1, sizeof(g_clean));
   ge_atlas_cache_init(&g_cache);
   ge_atlas_cache_set_pool(&g_cache, (void *)1, (void *)2, 2, 1);

   assert(put(0, 0x0000u, &s) == GEAC_NEW);
   assert(put(0, 0x0020u, &s) == GEAC_NEW);
   assert(put(0, 0x0040u, &s) == GEAC_FULL);
   /* One clean reset, then it still does not fit: full again. */
   ge_atlas_cache_invalidate4(&g_cache);
   assert(put(0, 0x0000u, &s) == GEAC_NEW);
   assert(put(0, 0x0020u, &s) == GEAC_NEW);
   assert(put(0, 0x0040u, &s) == GEAC_FULL);

   /* A larger pool (layout change) invalidates and fits. */
   assert(ge_atlas_cache_set_pool(&g_cache, (void *)1, (void *)2, 3, 1) == 1);
   assert(g_cache.n4 == 0);
   assert(put(0, 0x0000u, &s) == GEAC_NEW);
   assert(put(0, 0x0020u, &s) == GEAC_NEW);
   assert(put(0, 0x0040u, &s) == GEAC_NEW);
   assert(g_cache.n4 == 3);
}

static void test_invalidate(void)
{
   unsigned s;

   memset(g_page_gen, 0, sizeof(g_page_gen));
   memset(g_clean, 1, sizeof(g_clean));
   ge_atlas_cache_init(&g_cache);
   ge_atlas_cache_set_pool(&g_cache, (void *)1, (void *)2, 64, 32);
   assert(put(1, 0x8000u, &s) == GEAC_NEW);

   ge_atlas_cache_invalidate(&g_cache);
   assert(g_cache.n4 == 0 && g_cache.n8 == 0);
   assert(put(1, 0x8000u, &s) == GEAC_NEW);
}

static void test_bank_bucketing(void)
{
   static const uint8_t bank[] = { 2, 0, 2, 1, 0, 2, 15, 1 };
   uint16_t bcnt[GEAC_BANKS], boff[GEAC_BANKS], order[8];
   uint16_t ref[8], got[8];
   unsigned n = sizeof(bank) / sizeof(bank[0]), b, i, k, rn = 0, gn = 0;

   for (b = 0; b < GEAC_BANKS; b++)
      for (i = 0; i < n; i++)
         if (bank[i] == b)
            ref[rn++] = (uint16_t)i;

   ge_bucket_banks(bank, n, bcnt, boff, order);
   assert(rn == n);
   for (b = 0; b < GEAC_BANKS; b++)
   {
      assert(boff[b] == gn);
      for (k = 0; k < bcnt[b]; k++)
      {
         assert(bank[order[boff[b] + k]] == b);
         got[gn++] = order[boff[b] + k];
      }
   }
   assert(gn == n);
   assert(memcmp(ref, got, n * sizeof(ref[0])) == 0);
}

int main(void)
{
   test_steady_frame();
   test_dirty_page();
   test_shared_char_base();
   test_overflow_reset();
   test_invalidate();
   test_bank_bucketing();
   printf("test_ge_atlas: ok (steady, dirty page, handoff, dedup, overflow, invalidate, buckets)\n");
   return 0;
}
