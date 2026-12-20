/* test_clock_gov.c — host unit tests for predictive probe governor (Stage 5.3),
 * pcfg_clock_*, DFR 299 MHz fix, me_idle_spin_for_mhz, and eco_policy.h. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "clock_gov.h"
#include "config_psp.h"
#include "eco_policy.h"
#include "perf_store.h"

static clock_gov_input_t make_in(unsigned now_us, unsigned main_us,
                                 unsigned me_lo, unsigned me_hi)
{
   clock_gov_input_t in;
   memset(&in, 0, sizeof(in));
   in.now_us = now_us;
   in.elapsed_us = GOV_WINDOW_US;
   in.frames = 15u;
   in.drawn = 15u;
   in.main_us = main_us;
   in.me_lo_us = me_lo;
   in.me_hi_us = me_hi;
   in.audio_safe = 1;
   return in;
}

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
   assert(pcfg_clock_clamp(PCFG_CLOCK_SYSTEM) == PCFG_CLOCK_SYSTEM);
   assert(pcfg_clock_clamp(PCFG_CLOCK_AUTO)   == PCFG_CLOCK_AUTO);
   assert(pcfg_clock_clamp(PCFG_CLOCK_ECO)    == PCFG_CLOCK_ECO);
   assert(pcfg_clock_clamp(PCFG_CLOCK_222)    == PCFG_CLOCK_222);
   assert(pcfg_clock_clamp(PCFG_CLOCK_333)    == PCFG_CLOCK_333);
   assert(pcfg_clock_clamp(999)               == PCFG_CLOCK_333);
   assert(pcfg_clock_clamp(-5)                == PCFG_CLOCK_333);
   assert(pcfg_clock_clamp(166)               == PCFG_CLOCK_333);
   assert(PCFG_CLOCK_DEFAULT                  == PCFG_CLOCK_333);

   assert(strcmp(pcfg_clock_name(PCFG_CLOCK_SYSTEM), "System") == 0);
   assert(strcmp(pcfg_clock_name(PCFG_CLOCK_AUTO),   "Performance") == 0);
   assert(strcmp(pcfg_clock_name(PCFG_CLOCK_ECO),    "Eco") == 0);
   assert(strcmp(pcfg_clock_name(PCFG_CLOCK_222),    "222 MHz") == 0);
   assert(strcmp(pcfg_clock_name(PCFG_CLOCK_333),    "333 MHz") == 0);
   assert(strcmp(pcfg_clock_name(12345),             "333 MHz") == 0);

   assert(pcfg_clock_step(PCFG_CLOCK_SYSTEM, 1) == PCFG_CLOCK_AUTO);
   assert(pcfg_clock_step(PCFG_CLOCK_AUTO,   1) == PCFG_CLOCK_ECO);
   assert(pcfg_clock_step(PCFG_CLOCK_ECO,    1) == PCFG_CLOCK_222);
   assert(pcfg_clock_step(PCFG_CLOCK_222,    1) == PCFG_CLOCK_333);
   assert(pcfg_clock_step(PCFG_CLOCK_333,    1) == PCFG_CLOCK_SYSTEM);

   assert(pcfg_clock_step(PCFG_CLOCK_SYSTEM, -1) == PCFG_CLOCK_333);
   assert(pcfg_clock_step(PCFG_CLOCK_333,    -1) == PCFG_CLOCK_222);
   assert(pcfg_clock_step(PCFG_CLOCK_222,    -1) == PCFG_CLOCK_ECO);
   assert(pcfg_clock_step(PCFG_CLOCK_ECO,    -1) == PCFG_CLOCK_AUTO);
   assert(pcfg_clock_step(PCFG_CLOCK_AUTO,   -1) == PCFG_CLOCK_SYSTEM);
}

static void test_dfr_and_idle_spin(void)
{
   assert(psp_clock_near(299, 300));
   assert(psp_clock_near(300, 299));
   assert(psp_clock_near(303, 300));
   assert(!psp_clock_near(296, 300));

   assert(!psp_clock_is_low_for_dfr(333));
   assert(!psp_clock_is_low_for_dfr(300));
   assert(!psp_clock_is_low_for_dfr(299));
   assert(!psp_clock_is_low_for_dfr(297));
   assert(psp_clock_is_low_for_dfr(296));
   assert(psp_clock_is_low_for_dfr(266));
   assert(psp_clock_is_low_for_dfr(222));
   assert(!psp_clock_is_low_for_dfr(0));

   assert(me_idle_spin_for_mhz(333) == 1184u);
   assert(me_idle_spin_for_mhz(222) == 1184u);
   assert(me_idle_spin_for_mhz(166) == 1184u);
   assert(me_idle_spin_for_mhz(133) == 950u);
   assert(me_idle_spin_for_mhz(100) == 714u);
   assert(me_idle_spin_for_mhz(75)  == 535u);
   assert(me_idle_spin_for_mhz(0)   == 512u);
   assert(me_idle_spin_for_mhz(10)  == 384u);
}

static void test_probe_scale_down_commit(void)
{
   clock_gov_t g;
   clock_gov_input_t in;
   unsigned t = 1000000u;
   unsigned i;

   clock_gov_reset(&g);
   assert(g.idx == 4 && g.safe_idx == 4);

   /* 20 good windows (5 s) -> ONE jump to the lowest safe step (133 MHz)
    * and a 2 s PROBE. */
   in = make_in(t, 4000u, 3000u, 3200u);
   for (i = 0; i < GOV_DOWN_WINDOWS; i++)
   {
      t += GOV_WINDOW_US; in.now_us = t;
      clock_gov_decide(&g, &in);
   }
   assert(g.idx == 2 && g.safe_idx == 4 && g.probe_until_us != 0u);

   /* During probe, no further drop even under light load. */
   for (i = 0; i < 8; i++)
   {
      t += GOV_WINDOW_US; in.now_us = t;
      assert(clock_gov_decide(&g, &in) == 133);
   }

   /* After the 2 s confirmation, probe commits: safe_idx = idx. */
   t = g.probe_until_us;
   in.now_us = t;
   assert(clock_gov_decide(&g, &in) == 133);
   assert(g.safe_idx == 2 && g.failed_probes == 0 && g.probe_until_us == 0u);
}

static void test_probe_rollback_and_backoff(void)
{
   clock_gov_t g;
   clock_gov_input_t in;
   unsigned t = 2000000u;
   /* Anti-chatter: 8 s, then 16 s, then 32 s (capped). */
   unsigned expected_ms[4] = { 8000u, 16000u, 32000u, 32000u };
   int p, i;

   clock_gov_reset(&g);

   for (p = 0; p < 4; p++)
   {
      /* Wait out any backoff, then 20 good windows -> probe down. */
      if (g.retry_after_us)
         t = g.retry_after_us;
      in = make_in(t, 5000u, 4000u, 4200u);
      for (i = 0; i < (int)GOV_DOWN_WINDOWS; i++)
      {
         t += GOV_WINDOW_US;
         in.now_us = t;
         clock_gov_decide(&g, &in);
      }
      assert(g.idx < 4 && g.safe_idx == 4 && g.probe_until_us != 0u);

      /* Real miss during probe -> instant rollback to safe_idx=4 + backoff. */
      t += GOV_WINDOW_US;
      in.now_us = t;
      in.deadline_misses = 1u;
      assert(clock_gov_decide(&g, &in) == 222);
      assert(g.idx == 4 && g.probe_until_us == 0u);
      assert(g.failed_probes == (unsigned)(p + 1));
      assert(g.retry_after_us == t + expected_ms[p] * 1000u);

      /* Stay blocked until backoff expires. */
      in.deadline_misses = 0u;
      t = g.retry_after_us - 1000u;
      in.now_us = t;
      assert(clock_gov_decide(&g, &in) == 222);
      t = g.retry_after_us;
   }
}

static void test_me_uncertainty_and_eco_pair(void)
{
   clock_gov_t g;
   clock_gov_input_t in;
   unsigned t = 5000000u;
   int i;

   /* ME uncertainty gap > 750 us (e.g. long Main run): inflated me_hi must
    * NOT block downscaling or trigger overload when Main has headroom. */
   clock_gov_reset(&g);
   in = make_in(t, 4000u, 3000u, 15000u); /* gap = 12,000 us > 750 us */
   for (i = 0; i < (int)GOV_DOWN_WINDOWS; i++)
   {
      t += GOV_WINDOW_US;
      in.now_us = t;
      clock_gov_decide(&g, &in);
   }
   assert(g.idx < 4); /* scaled down despite the ME gap */

   /* Eco pair budget (33,366 us): 15 ms avg = 30 ms pair (~90% of budget).
    * Must NOT scale up on a single window and must NOT drop below 222. */
   clock_gov_reset(&g);
   in = make_in(t, 15000u, 10000u, 10500u);
   in.eco_mode = 1;
   in.drawn = 7u; /* 1-of-2 Eco draw count is expected, never a miss! */
   assert(clock_gov_decide(&g, &in) == 222);
   assert(g.idx == 4 && g.good_windows == 0);
}

static void test_scale_up_and_overrides(void)
{
   clock_gov_t g;
   clock_gov_input_t in;

   /* Proportional jump up from 75 MHz on single miss with obs_main=22,000 us. */
   clock_gov_reset(&g);
   g.idx = 0; g.safe_idx = 0;
   in = make_in(1000000u, 22000u, 0u, 0u);
   in.deadline_misses = 1u;
   assert(clock_gov_decide(&g, &in) >= 133);

   /* Emergency jump straight to 333 MHz on audio underrun. */
   g.idx = 1; g.safe_idx = 1;
   in.deadline_misses = 0u;
   in.audio_underruns = 1u;
   assert(clock_gov_decide(&g, &in) == 333);

   /* Emergency jump straight to 333 MHz on repeated misses. */
   g.idx = 2; g.safe_idx = 2;
   in.audio_underruns = 0u;
   in.deadline_misses = 2u;
   assert(clock_gov_decide(&g, &in) == 333);

   /* FF / link override always returns 333 MHz. */
   g.idx = 0;
   in.deadline_misses = 0u;
   in.ff_active = 1;
   assert(clock_gov_decide(&g, &in) == 333);
   g.idx = 0;
   in.ff_active = 0;
   in.link_active = 1;
   assert(clock_gov_decide(&g, &in) == 333);
}

static void test_miss_counter_is_monotonic(void)
{
   clock_gov_miss_t m;

   memset(&m, 0, sizeof(m));
   clock_gov_miss_sample(&m, 5, 3, 2, 4, 0, 0, 0);
   assert(m.total == 14u);

   /* lat_census() zeroes ll_miss_me/ll_miss_ge/dfr_late every 600 frames:
    * the accumulator must read that as a reset, never as an underflow. */
   clock_gov_miss_sample(&m, 0, 0, 0, 4, 0, 0, 0);
   assert(m.total == 14u);
   clock_gov_miss_sample(&m, 1, 0, 1, 4, 0, 0, 0);
   assert(m.total == 16u);

   /* Eco: skipped-frame late presents and drops are not real misses, but
    * their anchors still move so leaving Eco does not count them. */
   clock_gov_miss_sample(&m, 1, 0, 9, 9, 1, 0, 0);
   assert(m.total == 16u);
   clock_gov_miss_sample(&m, 1, 0, 0, 0, 0, 0, 0);
   assert(m.total == 16u);

   /* FF and bench mode gate merend drops only. */
   clock_gov_miss_sample(&m, 1, 0, 0, 5, 0, 1, 0);
   assert(m.total == 16u);
   clock_gov_miss_sample(&m, 1, 0, 0, 0, 0, 0, 1);
   assert(m.total == 16u);

   /* The ME average divides by presented frames in Eco, emulated otherwise. */
   assert(clock_gov_me_divisor(60, 30, 1) == 30u);
   assert(clock_gov_me_divisor(60, 60, 0) == 60u);
   assert(clock_gov_me_divisor(60, 0, 1) == 1u);
   assert(clock_gov_me_divisor(0, 0, 0) == 1u);
}

static void test_eco_smooth_descent(void)
{
   clock_gov_t g;
   clock_gov_input_t in;
   unsigned t = 1000000u;
   int guard, saw133 = 0;

   clock_gov_reset(&g);
   in = make_in(t, 4000u, 3500u, 3700u);
   in.eco_mode = 1;
   in.drawn = 7u;             /* 1-of-2 presentation, not a miss */

   /* Light load in Eco must walk down to 133 MHz, never spike to 333 MHz
    * (the old reset underflow did).  One switch takes it straight there. */
   for (guard = 0; guard < 60 && g.idx > 2; guard++)
   {
      t += GOV_WINDOW_US;
      in.now_us = t;
      assert(clock_gov_decide(&g, &in) != 333);
      if (g.idx == 2)
         saw133 = 1;
   }
   assert(saw133);
   assert(g.idx == 2);
}

static void test_me_wait_and_fps_scale_up(void)
{
   clock_gov_t g;
   clock_gov_input_t in;
   unsigned t = 8000000u;

   /* Mario Kart Performance: the ME gap makes me_hi "unreliable", but the
    * main side is blocked 4.5 ms waiting for it and the wall frame is 20 ms
    * (49 FPS).  The governor must go up, not stay at 222 or scale down. */
   clock_gov_reset(&g);
   in = make_in(t, 14400u, 150u, 19800u);
   in.me_wait_us = 4500u;
   in.elapsed_us = 20000u * in.frames;
   assert(clock_gov_decide(&g, &in) >= 300);
   assert(g.last_reason == GOV_RSN_UP_FPS ||
          g.last_reason == GOV_RSN_UP_WAIT);

   /* A ME stall alone (no FPS drop yet) is urgent too. */
   clock_gov_reset(&g);
   in = make_in(t, 8000u, 100u, 200u);
   in.me_wait_us = 3000u;
   assert(clock_gov_decide(&g, &in) > 222);
   assert(g.last_reason == GOV_RSN_UP_WAIT);
}

static void test_deep_low_entry_and_guard(void)
{
   clock_gov_t g;
   clock_gov_input_t in;
   unsigned t = 9000000u;
   int guard, saw_deep = 0;

   /* Ultra-light, calm Eco: the full ladder stays reachable down to 75 MHz,
    * but only after 8 s of calm for each step below 133 MHz. */
   clock_gov_reset(&g);
   in = make_in(t, 2500u, 100u, 200u);
   in.eco_mode = 1;
   in.max_frame_us = 8000u;
   in.drawn = 30u;
   for (guard = 0; guard < 220 && g.idx > 0; guard++)
   {
      t += GOV_WINDOW_US;
      in.now_us = t;
      assert(clock_gov_decide(&g, &in) != 333);
      if (g.idx <= 1)
         saw_deep = 1;
   }
   assert(saw_deep);
   assert(g.idx == 0);            /* 75 MHz */

   /* Spiky Eco at 133 MHz (18 ms peak, or a 70%-of-budget average): it must
    * hold at 133 and not dive into 100/75 MHz. */
   clock_gov_reset(&g);
   g.idx = 2; g.safe_idx = 2;
   in = make_in(t, 11678u, 100u, 200u);
   in.eco_mode = 1;
   in.max_frame_us = 18000u;
   in.drawn = 30u;
   for (guard = 0; guard < 20; guard++)
   {
      t += GOV_WINDOW_US;
      in.now_us = t;
      clock_gov_decide(&g, &in);
      assert(g.idx == 2);        /* 133 MHz */
   }

   /* The row budget still holds with the new fields. */
   assert(sizeof(perf_row_t) <= 128u);
}

static void run_calm_windows(clock_gov_t *g, clock_gov_input_t *in,
                             unsigned *t, int n)
{
   int i;
   for (i = 0; i < n; i++)
   {
      *t += GOV_WINDOW_US;
      in->now_us = *t;
      clock_gov_decide(g, in);
   }
}

static void test_one_shot_scale_down(void)
{
   clock_gov_t g;
   clock_gov_input_t in;
   unsigned t = 10000000u;

   /* Steady light Eco load at 333 MHz: after 5 s take the lowest step one
    * switch can afford (166, not 300). */
   clock_gov_reset(&g);
   g.idx = g.safe_idx = CLOCK_GOV_MAX_IDX;
   in = make_in(t, 6000u, 1000u, 1200u);
   in.eco_mode = 1;
   in.max_frame_us = 10000u;
   in.drawn = 30u;
   run_calm_windows(&g, &in, &t, (int)GOV_DOWN_WINDOWS - 1);
   assert(g.idx == CLOCK_GOV_MAX_IDX);
   run_calm_windows(&g, &in, &t, 1);
   assert(g.idx == 3);           /* 166 MHz in ONE switch */
   assert(g.last_reason == GOV_RSN_DOWN);
   assert(g.probe_until_us != 0u);

   /* The same average with one 14 ms peak in the calm streak only supports
    * 222 MHz. */
   clock_gov_reset(&g);
   g.idx = g.safe_idx = CLOCK_GOV_MAX_IDX;
   in = make_in(t, 6000u, 1000u, 1200u);
   in.eco_mode = 1;
   in.max_frame_us = 10000u;
   in.drawn = 30u;
   run_calm_windows(&g, &in, &t, 10);
   in.max_frame_us = 14000u;
   run_calm_windows(&g, &in, &t, 1);
   in.max_frame_us = 10000u;
   run_calm_windows(&g, &in, &t, (int)GOV_DOWN_WINDOWS - 11);
   assert(g.idx == 4);           /* 222 MHz: the peak is remembered */
}

static void set_wall(clock_gov_input_t *in, unsigned wall_us)
{
   in->elapsed_us = wall_us * in->frames;
}

static void test_fps_boundary_jitter(void)
{
   clock_gov_t g;
   clock_gov_input_t in;
   unsigned t = 12000000u;

   /* 250,100 us / 14 frames (a window with one extra half pair) is not a
    * real FPS drop: 17,857 us must not trigger UP_FPS or scale up. */
   clock_gov_reset(&g);
   in = make_in(t, 6000u, 1000u, 1200u);
   set_wall(&in, 17857u);
   assert(clock_gov_decide(&g, &in) == 222);
   assert(g.last_reason != GOV_RSN_UP_FPS);
   assert(g.idx == 4);

   /* One mild window (18,500) holds; two consecutive ones go up. */
   clock_gov_reset(&g);
   in = make_in(t, 6000u, 1000u, 1200u);
   set_wall(&in, 18500u);
   assert(clock_gov_decide(&g, &in) == 222);
   assert(g.last_reason != GOV_RSN_UP_FPS);
   t += GOV_WINDOW_US; in.now_us = t;
   assert(clock_gov_decide(&g, &in) > 222);
   assert(g.last_reason == GOV_RSN_UP_FPS);

   /* A severe single window (20,500, ~48.8 FPS) is immediate. */
   clock_gov_reset(&g);
   in = make_in(t, 6000u, 1000u, 1200u);
   set_wall(&in, 20500u);
   assert(clock_gov_decide(&g, &in) > 222);
   assert(g.last_reason == GOV_RSN_UP_FPS);
}

static void test_up_hold_before_scale_down(void)
{
   clock_gov_t g;
   clock_gov_input_t in;
   unsigned t = 13000000u;
   unsigned hold_end;
   int up_idx, i;

   clock_gov_reset(&g);
   in = make_in(t, 6000u, 1000u, 1200u);
   set_wall(&in, 20500u);
   clock_gov_decide(&g, &in);          /* severe: one-window scale-up */
   up_idx = g.idx;
   hold_end = g.retry_after_us;
   assert(up_idx > 4);
   assert(hold_end != 0u);

   /* 9.5 s of calm: the 10 s hold keeps good_windows at zero. */
   set_wall(&in, 16683u);
   for (i = 0; i < 38; i++)
   {
      t += GOV_WINDOW_US; in.now_us = t;
      clock_gov_decide(&g, &in);
   }
   assert(g.idx == up_idx);
   assert(g.good_windows == 0u);

   /* Past the hold, calm counting resumes and it steps down again. */
   for (i = 0; i < 30; i++)
   {
      t += GOV_WINDOW_US; in.now_us = t;
      clock_gov_decide(&g, &in);
   }
   assert(g.idx < up_idx);
}

static void test_calm_eco_metroid(void)
{
   clock_gov_t g;
   clock_gov_input_t in;
   unsigned t = 14000000u;
   int i;

   /* Metroid Fusion Eco, under 50% load, ME bound honest: 5 s of calm
    * takes 222 -> 166 in one switch (133 would need 26,707 us of ME). */
   clock_gov_reset(&g);
   g.idx = g.safe_idx = 4;
   in = make_in(t, 7800u, 15500u, 16000u);
   in.eco_mode = 1;
   in.max_frame_us = 11000u;
   in.drawn = 30u;
   set_wall(&in, 17300u);
   for (i = 0; i < (int)GOV_DOWN_WINDOWS; i++)
   {
      t += GOV_WINDOW_US; in.now_us = t;
      clock_gov_decide(&g, &in);
   }
   assert(g.idx == 3);                /* 166 MHz */
   assert(g.last_reason == GOV_RSN_DOWN);
   assert(g.probe_until_us != 0u);
}

static void test_eco_present_cadence(void)
{
   eco_state_t e;
   unsigned vc, last;
   int dv1 = 0;

   memset(&e, 0, sizeof(e));
   e.active = 1;
   eco_note_present(&e, 10u);
   last = 10u;
   /* A fast ME completion would present at every odd vblank; the gate must
    * hold it one back so every confirmed image is exactly two VBlanks on. */
   for (vc = 11u; vc < 40u; vc++)
   {
      unsigned dv;
      if (eco_defer_present(&e, vc))
         continue;
      dv = vc - last;
      if (dv == 1u)
         dv1++;
      assert(dv == 2u);
      last = vc;
      eco_note_present(&e, vc);
   }
   assert(dv1 == 0);
   assert(last == 38u);

   /* fresh_required and inactive bypass the gate. */
   e.fresh_required = 1;
   assert(eco_defer_present(&e, last + 1u) == 0);
   e.fresh_required = 0;
   e.active = 0;
   assert(eco_defer_present(&e, last + 1u) == 0);
}

static void test_eco_policy_helpers(void)
{
   eco_state_t e;
   memset(&e, 0, sizeof(e));
   e.active = 1;

   /* Phase toggles ONLY when advanced == 1. */
   assert(e.phase == 0 && e.pair_seq == 0);
   eco_advance_after_frame(&e, 0u);
   assert(e.phase == 0 && e.pair_seq == 0);
   eco_advance_after_frame(&e, 2u);
   assert(e.phase == 0 && e.pair_seq == 0);
   eco_advance_after_frame(&e, 1u);
   assert(e.phase == 1 && e.pair_seq == 0);
   eco_advance_after_frame(&e, 1u);
   assert(e.phase == 0 && e.pair_seq == 1);

   /* Skip no-wait & re-blit guards. */
   assert(eco_skip_no_wait(1, 1, 0) == 1);
   assert(eco_skip_no_wait(1, 1, 1) == 0);
   assert(eco_skip_no_wait(1, 0, 0) == 0);
   assert(eco_skip_no_wait(0, 1, 0) == 0);

   assert(eco_skip_reblit(1, 0, 1) == 1);
   assert(eco_skip_reblit(1, 1, 1) == 0);
   assert(eco_skip_reblit(1, 0, 0) == 0);
   assert(eco_skip_reblit(0, 0, 1) == 0);

   assert(eco_cpu_skip_blit(1, 1, 0, 0) == 1);
   assert(eco_cpu_skip_blit(1, 1, 1, 0) == 0);
   assert(eco_cpu_skip_blit(1, 1, 0, 1) == 0);
   assert(eco_cpu_skip_blit(0, 1, 0, 0) == 0);
}

int main(void)
{
   test_ladder_safety();
   test_config_modes();
   test_dfr_and_idle_spin();
   test_probe_scale_down_commit();
   test_probe_rollback_and_backoff();
   test_me_uncertainty_and_eco_pair();
   test_scale_up_and_overrides();
   test_miss_counter_is_monotonic();
   test_eco_smooth_descent();
   test_me_wait_and_fps_scale_up();
   test_deep_low_entry_and_guard();
   test_one_shot_scale_down();
   test_fps_boundary_jitter();
   test_up_hold_before_scale_down();
   test_calm_eco_metroid();
   test_eco_present_cadence();
   test_eco_policy_helpers();
   printf("PASS: test_clock_gov (probe governor, backoff, Eco pair, ME gap, DFR 299 MHz, ME idle spin, eco_policy)\n");
   return 0;
}
