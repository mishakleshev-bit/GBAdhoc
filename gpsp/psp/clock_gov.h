/* clock_gov.h — pure-C predictive probe PSP clock governor (Stage 5.3).
 *
 * Shared by Performance (PCFG_CLOCK_AUTO, 60 FPS / 16,683 us LCD budget) and
 * Eco (PCFG_CLOCK_ECO, steady 1-of-2 30 FPS / 33,366 us pair budget).
 * Scales across the full safe discrete PSP ladder (CPU/ME/bus = mhz/mhz/mhz/2,
 * pll in [19..333], cpu <= pll, bus*2 <= pll). */
#ifndef CLOCK_GOV_H
#define CLOCK_GOV_H

#ifdef __cplusplus
extern "C" {
#endif

#define CLOCK_GOV_STEPS      8
#define CLOCK_GOV_INIT_IDX   4         /* 222 MHz */
#define CLOCK_GOV_MAX_IDX    7         /* 333 MHz */

#define GOV_VB_US            16683u    /* Performance LCD deadline */
#define GOV_PAIR_US          33366u    /* Eco 1-of-2 pair deadline */
#define GOV_WINDOW_US        250000u   /* 250 ms governor window */
#define GOV_DOWN_PCT         84u       /* 14,014 us / 28,027 us */
#define GOV_HIGH_PCT         94u       /* overload threshold */
#define GOV_TARGET_PCT       88u       /* proportional scale-up target */
#define GOV_DOWN_WINDOWS     3u        /* 3 * 250 ms = 750 ms */
#define GOV_PROBE_US         1000000u  /* 1000 ms probe window */
#define GOV_ME_GAP_MAX_US    750u      /* ME uncertainty gap threshold */

#define ME_IDLE_SPIN_MIN     384u
#define ME_IDLE_SPIN_MAX     1184u
#define ME_IDLE_SPIN_DEF     512u

static const int clock_gov_steps[CLOCK_GOV_STEPS] = {
   75, 100, 133, 166, 222, 266, 300, 333
};

typedef struct clock_gov_t
{
   int      idx;
   int      safe_idx;
   int      held;
   unsigned refuse_count;
   unsigned good_windows;
   unsigned overload_windows;
   unsigned probe_until_us;
   unsigned retry_after_us;
   unsigned failed_probes;
   unsigned light_windows;
} clock_gov_t;

typedef struct clock_gov_input_t
{
   unsigned now_us;
   unsigned elapsed_us;
   unsigned frames;
   unsigned drawn;
   unsigned main_us;         /* avg per-frame core_exclusive + gu_host */
   unsigned me_lo_us;        /* avg per-frame me_lower_us */
   unsigned me_hi_us;        /* avg per-frame me_upper_us */
   unsigned deadline_misses; /* real missed deadlines in window */
   unsigned audio_underruns; /* new audio underruns in window */
   int      audio_safe;      /* 1 = ring healthy or startup grace */
   int      eco_mode;
   int      ff_active;
   int      link_active;
} clock_gov_input_t;

static inline int psp_clock_near(int a, int b)
{
   int d = a - b;
   return d >= -3 && d <= 3;
}

static inline int psp_clock_is_low_for_dfr(int actual)
{
   return actual > 0 && actual < 300 && !psp_clock_near(actual, 300);
}

static inline unsigned me_idle_spin_for_mhz(unsigned mhz)
{
   unsigned n;
   if (!mhz)
      return ME_IDLE_SPIN_DEF;
   n = (mhz * 100u) / 14u;
   if (n > ME_IDLE_SPIN_MAX)
      n = ME_IDLE_SPIN_MAX;
   if (n < ME_IDLE_SPIN_MIN)
      n = ME_IDLE_SPIN_MIN;
   return n;
}

/* Monotonic deadline-miss accounting.  The pacing counters are reset by
 * lat_census() every 600 frames; a plain subtraction across that reset
 * underflows to ~4 billion and the governor reads it as an emergency.
 * This keeps one running total and treats a counter that went backwards as
 * reset (everything it now holds is new). */
typedef struct clock_gov_miss_t
{
   unsigned prev_me;
   unsigned prev_ge;
   unsigned prev_dfr;
   unsigned prev_drops;
   unsigned total;
} clock_gov_miss_t;

static inline unsigned clock_gov_count_delta(unsigned cur, unsigned *prev)
{
   unsigned d;
   if (cur >= *prev)
      d = cur - *prev;
   else
      d = cur;            /* the source was reset, not wrapped */
   *prev = cur;
   return d;
}

static inline void clock_gov_miss_sample(clock_gov_miss_t *m,
   unsigned me, unsigned ge, unsigned dfr, unsigned drops,
   int eco, int ff, int bench)
{
   m->total += clock_gov_count_delta(me, &m->prev_me);
   m->total += clock_gov_count_delta(ge, &m->prev_ge);
   if (eco)
      m->prev_dfr = dfr;      /* a skipped Eco frame is not a late present */
   else
      m->total += clock_gov_count_delta(dfr, &m->prev_dfr);
   if (eco || ff || bench)
      m->prev_drops = drops;  /* not a real drop in these modes */
   else
      m->total += clock_gov_count_delta(drops, &m->prev_drops);
}

/* ME renders once per presented frame in Eco (1-of-2) and once per emulated
 * frame otherwise: the per-render average divides by the matching count. */
static inline unsigned clock_gov_me_divisor(unsigned frames, unsigned drawn,
                                            int eco)
{
   if (eco)
      return drawn ? drawn : 1u;
   return frames ? frames : 1u;
}

static inline int clock_gov_idx_for_mhz(int mhz)
{
   int i;
   for (i = 0; i < CLOCK_GOV_STEPS; i++)
      if (psp_clock_near(mhz, clock_gov_steps[i]))
         return i;
   return -1;
}

static inline int gov_time_reached(unsigned now, unsigned target)
{
   return (int)(now - target) >= 0;
}

static inline unsigned gov_predict_us(unsigned us, unsigned cur, unsigned next)
{
   if (!next)
      return us;
   if (us > 10000000u)
      return (unsigned)(((unsigned long long)us * cur + next - 1u) / next);
   return (us * cur + next - 1u) / next;
}

static inline void clock_gov_reset(clock_gov_t *g)
{
   g->idx = CLOCK_GOV_INIT_IDX;
   g->safe_idx = CLOCK_GOV_INIT_IDX;
   g->held = 0;
   g->refuse_count = 0;
   g->good_windows = 0;
   g->overload_windows = 0;
   g->probe_until_us = 0;
   g->retry_after_us = 0;
   g->failed_probes = 0;
   g->light_windows = 0;
}

static inline int clock_gov_decide(clock_gov_t *g,
                                   const clock_gov_input_t *in)
{
   unsigned budget, obs_main, me_gap, obs_me, obs_crit;
   unsigned down_limit, high_limit, target_limit;
   int in_probe, me_reliable, real_miss, high_load;

   if (in->ff_active || in->link_active)
   {
      g->idx = CLOCK_GOV_MAX_IDX;
      g->safe_idx = CLOCK_GOV_MAX_IDX;
      g->good_windows = 0;
      g->overload_windows = 0;
      g->probe_until_us = 0;
      g->light_windows = 0;
      return clock_gov_steps[CLOCK_GOV_MAX_IDX];
   }

   if (g->idx < 0)
      g->idx = 0;
   else if (g->idx > CLOCK_GOV_MAX_IDX)
      g->idx = CLOCK_GOV_MAX_IDX;
   if (g->safe_idx < g->idx)
      g->safe_idx = g->idx;
   else if (g->safe_idx > CLOCK_GOV_MAX_IDX)
      g->safe_idx = CLOCK_GOV_MAX_IDX;

   if (!in->frames || !in->elapsed_us)
      return clock_gov_steps[g->idx];

   budget       = in->eco_mode ? GOV_PAIR_US : GOV_VB_US;
   obs_main     = in->eco_mode ? (in->main_us * 2u) : in->main_us;
   me_gap       = in->me_hi_us > in->me_lo_us ? (in->me_hi_us - in->me_lo_us) : 0u;
   me_reliable  = (me_gap <= GOV_ME_GAP_MAX_US);
   obs_me       = me_reliable ? in->me_hi_us : in->me_lo_us;
   obs_crit     = obs_main > obs_me ? obs_main : obs_me;
   down_limit   = (budget * GOV_DOWN_PCT) / 100u;
   high_limit   = (budget * GOV_HIGH_PCT) / 100u;
   target_limit = (budget * GOV_TARGET_PCT) / 100u;

   in_probe = (g->probe_until_us != 0u);
   real_miss = (in->deadline_misses > 0u) || (in->audio_underruns > 0u);
   high_load = (obs_main > high_limit) || (me_reliable && in->me_hi_us > high_limit);

   if (high_load)
      g->overload_windows++;
   else
      g->overload_windows = 0;

   if (in_probe && gov_time_reached(in->now_us, g->probe_until_us) &&
       !real_miss && !high_load)
   {
      g->safe_idx = g->idx;
      g->failed_probes = 0;
      g->probe_until_us = 0;
      in_probe = 0;
   }

   if (real_miss || g->overload_windows >= 2u)
   {
      g->good_windows = 0;
      g->light_windows = 0;
      g->overload_windows = 0;
      if (in_probe)
      {
         unsigned shift;
         g->probe_until_us = 0;
         g->failed_probes++;
         shift = g->failed_probes > 4u ? 3u : (g->failed_probes - 1u);
         g->retry_after_us = in->now_us + (GOV_PROBE_US << shift);
         if (!g->retry_after_us)
            g->retry_after_us = 1u;
         if (in->audio_underruns > 0u || in->deadline_misses >= 2u)
            g->idx = CLOCK_GOV_MAX_IDX;
         else if (g->safe_idx > g->idx)
            g->idx = g->safe_idx;
         else if (g->idx < CLOCK_GOV_MAX_IDX)
            g->idx++;
      }
      else if (in->audio_underruns > 0u || in->deadline_misses >= 2u)
      {
         g->idx = CLOCK_GOV_MAX_IDX;
         g->safe_idx = CLOCK_GOV_MAX_IDX;
      }
      else
      {
         unsigned cur_mhz = (unsigned)clock_gov_steps[g->idx];
         unsigned req = gov_predict_us(obs_crit, cur_mhz, target_limit);
         int next = g->idx + 1;
         while (next < CLOCK_GOV_MAX_IDX &&
                (unsigned)clock_gov_steps[next] < req)
            next++;
         g->idx = next > CLOCK_GOV_MAX_IDX ? CLOCK_GOV_MAX_IDX : next;
         g->safe_idx = g->idx;
      }
      return clock_gov_steps[g->idx];
   }

   if (!in_probe && g->idx > 0)
   {
      unsigned cur_mhz  = (unsigned)clock_gov_steps[g->idx];
      unsigned cand_mhz = (unsigned)clock_gov_steps[g->idx - 1];
      unsigned pred_main = gov_predict_us(obs_main, cur_mhz, cand_mhz);
      unsigned pred_me   = gov_predict_us(obs_me,   cur_mhz, cand_mhz);
      unsigned light_lim = (budget * 60u) / 100u;
      int me_ok = !me_reliable || (pred_me <= down_limit);
      int main_ok = (pred_main <= down_limit);
      int very_light = (pred_main <= light_lim) &&
                       (!me_reliable || pred_me <= light_lim);
      int cooldown_ok;

      if (very_light)
      {
         if (++g->light_windows >= 12u)
         {
            g->retry_after_us = 0;
            g->light_windows = 0;
         }
      }
      else
      {
         g->light_windows = 0;
      }
      cooldown_ok = (g->retry_after_us == 0u) ||
                    gov_time_reached(in->now_us, g->retry_after_us);
      if (cooldown_ok && g->retry_after_us != 0u)
         g->retry_after_us = 0;

      if (main_ok && me_ok && in->audio_safe && cooldown_ok)
      {
         if (++g->good_windows >= GOV_DOWN_WINDOWS)
         {
            g->safe_idx = g->idx;
            g->idx--;
            g->good_windows = 0;
            g->probe_until_us = in->now_us + GOV_PROBE_US;
            if (!g->probe_until_us)
               g->probe_until_us = 1u;
         }
      }
      else
      {
         g->good_windows = 0;
      }
   }
   else
   {
      g->good_windows = 0;
   }

   return clock_gov_steps[g->idx];
}

#ifdef __cplusplus
}
#endif

#endif /* CLOCK_GOV_H */
