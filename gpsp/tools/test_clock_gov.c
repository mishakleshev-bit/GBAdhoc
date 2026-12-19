/* test_clock_gov.c — host unit tests for psp/clock_gov.h and pcfg_clock_*. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "clock_gov.h"
#include "config_psp.h"

static void test_ladder_safety(void)
{
   int i;
   for (i = 0; i < CLOCK_GOV_STEPS; i++)
   {
      int mhz = clock_gov_steps[i];
      int bus = mhz / 2;
      assert(mhz >= 19 && mhz <= 333);
      assert(bus * 2 <= mhz);
      if (i > 0)
         assert(clock_gov_steps[i] > clock_gov_steps[i - 1]);
   }
   assert(clock_gov_steps[0] == 75);
   assert(clock_gov_steps[4] == 222);
   assert(clock_gov_steps[7] == 333);
}

static void test_config_modes(void)
{
   /* Clamp / snap */
   assert(pcfg_clock_clamp(PCFG_CLOCK_SYSTEM) == PCFG_CLOCK_SYSTEM);
   assert(pcfg_clock_clamp(PCFG_CLOCK_AUTO)   == PCFG_CLOCK_AUTO);
   assert(pcfg_clock_clamp(PCFG_CLOCK_ECO)    == PCFG_CLOCK_ECO);
   assert(pcfg_clock_clamp(PCFG_CLOCK_222)    == PCFG_CLOCK_222);
   assert(pcfg_clock_clamp(PCFG_CLOCK_333)    == PCFG_CLOCK_333);
   assert(pcfg_clock_clamp(999)               == PCFG_CLOCK_333);
   assert(pcfg_clock_clamp(-5)                == PCFG_CLOCK_333);
   assert(pcfg_clock_clamp(166)               == PCFG_CLOCK_333);
   assert(PCFG_CLOCK_DEFAULT                  == PCFG_CLOCK_333);

   /* Display names */
   assert(strcmp(pcfg_clock_name(PCFG_CLOCK_SYSTEM), "System") == 0);
   assert(strcmp(pcfg_clock_name(PCFG_CLOCK_AUTO),   "Performance") == 0);
   assert(strcmp(pcfg_clock_name(PCFG_CLOCK_ECO),    "Eco") == 0);
   assert(strcmp(pcfg_clock_name(PCFG_CLOCK_222),    "222 MHz") == 0);
   assert(strcmp(pcfg_clock_name(PCFG_CLOCK_333),    "333 MHz") == 0);
   assert(strcmp(pcfg_clock_name(12345),             "333 MHz") == 0);

   /* Forward cycle: System -> Performance -> Eco -> 222 -> 333 -> System */
   assert(pcfg_clock_step(PCFG_CLOCK_SYSTEM, 1) == PCFG_CLOCK_AUTO);
   assert(pcfg_clock_step(PCFG_CLOCK_AUTO,   1) == PCFG_CLOCK_ECO);
   assert(pcfg_clock_step(PCFG_CLOCK_ECO,    1) == PCFG_CLOCK_222);
   assert(pcfg_clock_step(PCFG_CLOCK_222,    1) == PCFG_CLOCK_333);
   assert(pcfg_clock_step(PCFG_CLOCK_333,    1) == PCFG_CLOCK_SYSTEM);

   /* Reverse cycle */
   assert(pcfg_clock_step(PCFG_CLOCK_SYSTEM, -1) == PCFG_CLOCK_333);
   assert(pcfg_clock_step(PCFG_CLOCK_333,    -1) == PCFG_CLOCK_222);
   assert(pcfg_clock_step(PCFG_CLOCK_222,    -1) == PCFG_CLOCK_ECO);
   assert(pcfg_clock_step(PCFG_CLOCK_ECO,    -1) == PCFG_CLOCK_AUTO);
   assert(pcfg_clock_step(PCFG_CLOCK_AUTO,   -1) == PCFG_CLOCK_SYSTEM);
}

static void test_perf_scale_down_and_jump_up(void)
{
   clock_gov_t g;
   int i, mhz;

   clock_gov_reset(&g);
   assert(g.idx == 4);
   assert(g.cool_windows == 0);
   assert(g.held == 0);

   /* Steady light load (3000 us): must take exactly 12 windows per step down. */
   for (i = 0; i < 11; i++)
   {
      mhz = clock_gov_decide(&g, 0, 3000u, 15u, 15u, 250000u, 0, 0);
      assert(mhz == 222);
      assert(g.cool_windows == i + 1);
   }
   mhz = clock_gov_decide(&g, 0, 3000u, 15u, 15u, 250000u, 0, 0);
   assert(mhz == 166);
   assert(g.idx == 3);
   assert(g.cool_windows == 0);

   /* Continue dropping cleanly all the way down to 75 MHz floor. */
   while (g.idx > 0)
   {
      int prev_idx = g.idx;
      for (i = 0; i < 12; i++)
         mhz = clock_gov_decide(&g, 0, 2000u, 15u, 15u, 250000u, 0, 0);
      assert(g.idx == prev_idx - 1);
   }
   assert(mhz == 75);
   assert(g.idx == 0);

   /* Stay clamped at 75 MHz even under more idle windows. */
   for (i = 0; i < 20; i++)
      assert(clock_gov_decide(&g, 0, 1000u, 15u, 15u, 250000u, 0, 0) == 75);

   /* Heavy spike waking from 75 MHz must jump proportionally in one window. */
   /* need = 75 * 30000 / 13000 = 173 MHz -> step 222 MHz (idx 4). */
   mhz = clock_gov_decide(&g, 0, 30000u, 15u, 12u, 250000u, 0, 0);
   assert(mhz == 222);
   assert(g.idx == 4);
   assert(g.cool_windows == 0);

   /* Huge spike from 75 MHz jumps straight to 333 MHz. */
   g.idx = 0;
   mhz = clock_gov_decide(&g, 0, 60000u, 15u, 8u, 250000u, 0, 0);
   assert(mhz == 333);
   assert(g.idx == 7);
}

static void test_perf_hysteresis_and_miss_jump(void)
{
   clock_gov_t g;
   int i, mhz;

   /* Boundary load: at 222 MHz, busy = 11000 us.
    * pred_us at 166 MHz = 11000 * 222 / 166 = 14710 us >= 13000 us.
    * Must NOT scale down and must NOT oscillate. */
   clock_gov_reset(&g);
   for (i = 0; i < 50; i++)
   {
      mhz = clock_gov_decide(&g, 0, 11000u, 15u, 15u, 250000u, 0, 0);
      assert(mhz == 222);
      assert(g.cool_windows == 0);
   }

   /* Busy slightly above 14200 us scales up by at least +1. */
   mhz = clock_gov_decide(&g, 0, 14500u, 15u, 15u, 250000u, 0, 0);
   assert(mhz == 300); /* need = 222 * 16500 / 13000 = 281 -> 300 */

   /* Missing >= 2 frames with low busy_us jumps at least +2 steps. */
   g.idx = 2; /* 133 MHz */
   g.cool_windows = 5;
   mhz = clock_gov_decide(&g, 0, 10000u, 15u, 13u, 250000u, 0, 0);
   assert(g.idx >= 4);
   assert(mhz >= 222);
   assert(g.cool_windows == 0);
}

static void test_eco_mode(void)
{
   clock_gov_t g;
   int i, mhz;

   clock_gov_reset(&g);

   /* 1-of-2 drawn frames (15 emulated, 7 drawn) at 60 FPS with light load:
    * must NOT trigger false scale-up, and must drop down to 75 MHz. */
   for (i = 0; i < 12 * 4; i++)
      mhz = clock_gov_decide(&g, 1, 2500u, 15u, 7u, 250000u, 0, 0);
   assert(mhz == 75);
   assert(g.idx == 0);

   /* 1-frame jitter below frames/2 (15 emulated, 6 drawn: 6 + 1 == 7) is OK. */
   mhz = clock_gov_decide(&g, 1, 2500u, 15u, 6u, 250000u, 0, 0);
   assert(mhz == 75);

   /* Dropped draw count beyond jitter (15 emulated, 5 drawn: 5 + 1 < 7) scales up >= +2. */
   mhz = clock_gov_decide(&g, 1, 10000u, 15u, 5u, 250000u, 0, 0);
   assert(g.idx >= 2);
   assert(mhz >= 133);

   /* Dropped emulation pace (< 57 FPS: 14 frames in 250 ms = 56 FPS) scales up even if drawn == frames/2. */
   g.idx = 4; /* 222 MHz */
   g.cool_windows = 8;
   mhz = clock_gov_decide(&g, 1, 10000u, 14u, 7u, 250000u, 0, 0);
   assert(g.idx >= 5);
   assert(mhz >= 266);
   assert(g.cool_windows == 0);

   /* High busy_us > 14200 scales up in Eco even when pace and drawn look good. */
   g.idx = 1; /* 100 MHz */
   mhz = clock_gov_decide(&g, 1, 15000u, 15u, 8u, 250000u, 0, 0);
   assert(g.idx >= 2);
   assert(mhz >= 133);

   /* Eco can also scale up all the way to 333 MHz on heavy load. */
   g.idx = 0;
   mhz = clock_gov_decide(&g, 1, 60000u, 15u, 7u, 250000u, 0, 0);
   assert(mhz == 333);
   assert(g.idx == 7);
}

static void test_overrides_and_guards(void)
{
   clock_gov_t g;

   /* ff_active -> instant 333 MHz. */
   g.idx = 0;
   g.cool_windows = 9;
   g.held = 0;
   assert(clock_gov_decide(&g, 0, 1000u, 15u, 15u, 250000u, 1, 0) == 333);
   assert(g.idx == 7 && g.cool_windows == 0);

   /* link_active -> instant 333 MHz (also in Eco mode). */
   g.idx = 1;
   g.cool_windows = 5;
   assert(clock_gov_decide(&g, 1, 1000u, 15u, 7u, 250000u, 0, 1) == 333);
   assert(g.idx == 7 && g.cool_windows == 0);

   /* Zero frames / zero elapsed_us -> no crash, no clock change. */
   g.idx = 3;
   assert(clock_gov_decide(&g, 0, 5000u, 0u, 0u, 250000u, 0, 0) == 166);
   assert(clock_gov_decide(&g, 1, 5000u, 15u, 7u, 0u, 0, 0) == 166);

   /* Out-of-bounds idx clamped safely. */
   g.idx = -3;
   assert(clock_gov_decide(&g, 0, 1000u, 0u, 0u, 250000u, 0, 0) == 75);
   g.idx = 99;
   assert(clock_gov_decide(&g, 0, 1000u, 0u, 0u, 250000u, 0, 0) == 333);
}

int main(void)
{
   test_ladder_safety();
   test_config_modes();
   test_perf_scale_down_and_jump_up();
   test_perf_hysteresis_and_miss_jump();
   test_eco_mode();
   test_overrides_and_guards();
   puts("PASS: test_clock_gov");
   return 0;
}
