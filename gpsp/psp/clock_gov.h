/* clock_gov.h — pure-C adaptive PSP clock governor (host-testable).
 *
 * Shared by Performance (PCFG_CLOCK_AUTO, 60 FPS) and Eco (PCFG_CLOCK_ECO,
 * steady 30 FPS 1-of-2 draw gate).  Both modes scale across the full safe
 * discrete PSP ladder (CPU/ME/bus = mhz/mhz/mhz/2, satisfying pll in [19..333],
 * cpu <= pll, bus*2 <= pll). */
#ifndef CLOCK_GOV_H
#define CLOCK_GOV_H

#ifdef __cplusplus
extern "C" {
#endif

#define CLOCK_GOV_STEPS    8
#define CLOCK_GOV_INIT_IDX 4    /* 222 MHz */
#define CLOCK_GOV_MAX_IDX  7    /* 333 MHz */
#define CLOCK_GOV_HIGH_US  14200u   /* >85% of 16,667 us frame budget */
#define CLOCK_GOV_PRED_US  13000u   /* <78% of 16,667 us at lower clock */
#define CLOCK_GOV_COOL_N   12       /* ~3.0 s continuous headroom at 250 ms/win */

static const int clock_gov_steps[CLOCK_GOV_STEPS] = {
   75, 100, 133, 166, 222, 266, 300, 333
};

typedef struct clock_gov_t
{
   int idx;            /* index into clock_gov_steps [0..7], init 4 = 222 MHz */
   int cool_windows;   /* consecutive windows eligible to step down */
   int held;           /* 1 if CFW refused a clock change */
} clock_gov_t;

static inline void clock_gov_reset(clock_gov_t *g)
{
   g->idx = CLOCK_GOV_INIT_IDX;
   g->cool_windows = 0;
   g->held = 0;
}

static inline int clock_gov_decide(clock_gov_t *g,
                                   int eco_mode,
                                   unsigned busy_us,
                                   unsigned frames,
                                   unsigned drawn,
                                   unsigned elapsed_us,
                                   int ff_active,
                                   int link_active)
{
   int missed, target;
   unsigned miss_gap = 0u;

   if (ff_active || link_active)
   {
      g->idx = CLOCK_GOV_MAX_IDX;
      g->cool_windows = 0;
      return clock_gov_steps[CLOCK_GOV_MAX_IDX];
   }

   if (g->idx < 0)
      g->idx = 0;
   else if (g->idx > CLOCK_GOV_MAX_IDX)
      g->idx = CLOCK_GOV_MAX_IDX;

   if (!frames || !elapsed_us)
      return clock_gov_steps[g->idx];

   if (eco_mode)
   {
      unsigned exp_drawn = frames / 2u;
      int drawn_short = (drawn + 1u < exp_drawn);
      int pace_slow = ((unsigned long long)frames * 1000000ULL /
                       (unsigned long long)elapsed_us) < 57ULL;
      missed = drawn_short || pace_slow;
      if (drawn_short)
         miss_gap = exp_drawn - drawn;
   }
   else
   {
      missed = (drawn < frames);
      if (missed)
         miss_gap = frames - drawn;
   }

   if (missed || busy_us > CLOCK_GOV_HIGH_US)
   {
      unsigned eff_us = busy_us > 16500u ? busy_us : 16500u;
      unsigned need_mhz = (unsigned)((unsigned long long)clock_gov_steps[g->idx] *
                                     (unsigned long long)eff_us / 13000ULL);
      g->cool_windows = 0;
      target = g->idx + (miss_gap >= 2u ? 2 : 1);
      while (target < CLOCK_GOV_MAX_IDX &&
             (unsigned)clock_gov_steps[target] < need_mhz)
         target++;
      if (target > CLOCK_GOV_MAX_IDX)
         target = CLOCK_GOV_MAX_IDX;
      g->idx = target;
   }
   else if (g->idx > 0)
   {
      int cur_mhz = clock_gov_steps[g->idx];
      int next_mhz = clock_gov_steps[g->idx - 1];
      unsigned pred_us = (unsigned)((unsigned long long)busy_us *
                                    (unsigned long long)(unsigned)cur_mhz /
                                    (unsigned long long)(unsigned)next_mhz);
      if (pred_us < CLOCK_GOV_PRED_US)
      {
         if (++g->cool_windows >= CLOCK_GOV_COOL_N)
         {
            g->idx--;
            g->cool_windows = 0;
         }
      }
      else
      {
         g->cool_windows = 0;
      }
   }
   else
   {
      g->cool_windows = 0;
   }

   if (g->idx < 0)
      g->idx = 0;
   else if (g->idx > CLOCK_GOV_MAX_IDX)
      g->idx = CLOCK_GOV_MAX_IDX;

   return clock_gov_steps[g->idx];
}

#ifdef __cplusplus
}
#endif

#endif /* CLOCK_GOV_H */
