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
#define GOV_DOWN_PCT         80u       /* a switch costs 150-250 ms: be sure */
#define GOV_HIGH_PCT         94u       /* overload threshold */
#define GOV_TARGET_PCT       88u       /* proportional scale-up target */
#define GOV_DOWN_WINDOWS     20u       /* 5.0 s of calm before a step down */
#define GOV_DEEP_DOWN_PCT    65u       /* below 133 MHz: only very light */
#define GOV_DEEP_DOWN_WINDOWS 32u      /* 8.0 s before 100/75 MHz */
#define GOV_CONFIRM_US       2000000u  /* 2.0 s probe after a step down */
#define GOV_BACKOFF_BASE_US  8000000u  /* failed probe: 8 s, 16 s, 32 s */
#define GOV_ME_GAP_MAX_US    750u      /* ME uncertainty gap threshold */
#define GOV_FPS_DROP_US      18200u    /* ~54.9 FPS: above 250 ms/14 jitter */
#define GOV_FPS_SEVERE_US    20000u    /* ~50.0 FPS: up in one window */
#define GOV_STEADY_US        17500u    /* ~57.1 FPS: blocks scale-down */
#define GOV_UP_HOLD_US       10000000u /* 10 s before calm counting resumes */

/* Why the governor last moved (logged in perf_log_v2.csv). */
enum
{
   GOV_RSN_HOLD = 0,
   GOV_RSN_DOWN,
   GOV_RSN_UP_LOAD,
   GOV_RSN_UP_WAIT,
   GOV_RSN_UP_FPS,
   GOV_RSN_UP_MISS,
   GOV_RSN_UP_AUDIO,
   GOV_RSN_UP_SPIKE,
   GOV_RSN_OVERRIDE
};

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
   unsigned calm_crit_max_us;   /* worst obs_crit in the calm streak */
   unsigned calm_peak_max_us;   /* worst peak frame in the calm streak */
   unsigned fps_drop_windows;   /* consecutive mildly-late windows */
   int      last_reason;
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
   unsigned me_wait_us;      /* avg per-frame main wait for the ME */
   unsigned max_frame_us;    /* peak wall frametime in this window */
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
   /* Every input here is a frame or window time (< 1 s) times a clock
    * (<= 333), far below 2^32, so the 64-bit path is never needed. */
   return (us * cur + next - 1u) / next;
}

static inline void gov_calm_reset(clock_gov_t *g)
{
   g->good_windows = 0;
   g->calm_crit_max_us = 0;
   g->calm_peak_max_us = 0;
}

static inline void clock_gov_reset(clock_gov_t *g)
{
   g->idx = CLOCK_GOV_INIT_IDX;
   g->safe_idx = CLOCK_GOV_INIT_IDX;
   g->held = 0;
   g->refuse_count = 0;
   g->overload_windows = 0;
   g->probe_until_us = 0;
   g->retry_after_us = 0;
   g->failed_probes = 0;
   g->fps_drop_windows = 0;
   g->last_reason = GOV_RSN_HOLD;
   gov_calm_reset(g);
}

static inline __attribute__((always_inline))
int clock_gov_decide(clock_gov_t *g, const clock_gov_input_t *in)
{
   unsigned budget, obs_main, me_gap, obs_me, obs_wait, obs_total, obs_crit;
   unsigned down_limit, high_limit, target_limit, wall_frame_us;
   int in_probe, me_reliable, real_miss, high_load, me_stall;
   int fps_mild, fps_severe, fps_drop;

   if (in->ff_active || in->link_active)
   {
      g->idx = CLOCK_GOV_MAX_IDX;
      g->safe_idx = CLOCK_GOV_MAX_IDX;
      g->overload_windows = 0;
      g->probe_until_us = 0;
      g->fps_drop_windows = 0;
      g->last_reason = GOV_RSN_OVERRIDE;
      gov_calm_reset(g);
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

   g->last_reason = GOV_RSN_HOLD;
   if (!in->frames || !in->elapsed_us)
      return clock_gov_steps[g->idx];

   /* Real wall frametime: the average alone misses a game running at 49 FPS
    * while the ME wait hides inside it.  Nominal is 16,683 us in both modes. */
   wall_frame_us = in->elapsed_us / in->frames;

   budget       = in->eco_mode ? GOV_PAIR_US : GOV_VB_US;
   obs_main     = in->eco_mode ? (in->main_us * 2u) : in->main_us;
   me_gap       = in->me_hi_us > in->me_lo_us ? (in->me_hi_us - in->me_lo_us) : 0u;
   me_reliable  = (me_gap <= GOV_ME_GAP_MAX_US);
   obs_me       = me_reliable ? in->me_hi_us : in->me_lo_us;
   obs_wait     = in->eco_mode ? (in->me_wait_us * 2u) : in->me_wait_us;
   obs_total    = obs_main + obs_wait;
   obs_crit     = obs_total > obs_me ? obs_total : obs_me;
   down_limit   = (budget * GOV_DOWN_PCT) / 100u;
   high_limit   = (budget * GOV_HIGH_PCT) / 100u;
   target_limit = (budget * GOV_TARGET_PCT) / 100u;

   in_probe = (g->probe_until_us != 0u);
   real_miss = (in->deadline_misses > 0u) || (in->audio_underruns > 0u);
   me_stall = (!in->eco_mode && in->me_wait_us >= 1500u) ||
              (in->eco_mode && in->me_wait_us >= 2500u);
   /* A single 250 ms window can hold an extra half Eco pair: a mild dip
    * needs two consecutive windows, a severe one is immediate. */
   fps_mild = wall_frame_us > GOV_FPS_DROP_US;
   fps_severe = wall_frame_us > GOV_FPS_SEVERE_US;
   if (fps_mild)
      g->fps_drop_windows++;
   else
      g->fps_drop_windows = 0;
   fps_drop = fps_severe || (g->fps_drop_windows >= 2u);
   high_load = (obs_total > high_limit) ||
               (me_reliable && in->me_hi_us > high_limit) || me_stall;

   if (high_load)
      g->overload_windows++;
   else
      g->overload_windows = 0;

   if (in_probe && gov_time_reached(in->now_us, g->probe_until_us) &&
       !real_miss && !high_load && !fps_mild)
   {
      g->safe_idx = g->idx;
      g->failed_probes = 0;
      g->probe_until_us = 0;
      in_probe = 0;
   }

   if (real_miss || g->overload_windows >= 2u || fps_drop ||
       in->me_wait_us >= 2500u || obs_total > budget)
   {
      g->overload_windows = 0;
      gov_calm_reset(g);
      if (in->audio_underruns > 0u)
         g->last_reason = GOV_RSN_UP_AUDIO;
      else if (in->deadline_misses >= 2u)
         g->last_reason = GOV_RSN_UP_MISS;
      else if (fps_drop)
         g->last_reason = GOV_RSN_UP_FPS;
      else if (in->me_wait_us >= 2500u || obs_total > budget || me_stall)
         g->last_reason = GOV_RSN_UP_WAIT;
      else
         g->last_reason = GOV_RSN_UP_LOAD;

      if (in_probe)
      {
         unsigned shift;
         g->probe_until_us = 0;
         g->failed_probes++;
         shift = g->failed_probes > 2u ? 2u : (g->failed_probes - 1u);
         g->retry_after_us = in->now_us + (GOV_BACKOFF_BASE_US << shift);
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
         if (wall_frame_us > GOV_VB_US)
         {
            /* The wall time is the truth the average hides: aim it at the
             * target share of one LCD frame too. */
            unsigned req_wall =
               gov_predict_us(wall_frame_us, cur_mhz,
                              (GOV_VB_US * GOV_TARGET_PCT) / 100u);
            if (req_wall > req)
               req = req_wall;
         }
         {
            int next = g->idx + 1;
            while (next < CLOCK_GOV_MAX_IDX &&
                   (unsigned)clock_gov_steps[next] < req)
               next++;
            g->idx = next > CLOCK_GOV_MAX_IDX ? CLOCK_GOV_MAX_IDX : next;
            g->safe_idx = g->idx;
         }
         if (g->last_reason == GOV_RSN_UP_LOAD &&
             in->max_frame_us > (in->eco_mode ? 34000u : 19500u))
            g->last_reason = GOV_RSN_UP_SPIKE;
      }
      g->fps_drop_windows = 0;
      if (!in_probe)
      {
         /* One switch costs 150-250 ms; do not let a calm window 5 s later
          * pull it straight back down. */
         g->retry_after_us = in->now_us + GOV_UP_HOLD_US;
         if (!g->retry_after_us)
            g->retry_after_us = 1u;
      }
      return clock_gov_steps[g->idx];
   }

   if (!in_probe && g->idx > 0)
   {
      unsigned cur_mhz  = (unsigned)clock_gov_steps[g->idx];
      unsigned cand_mhz = (unsigned)clock_gov_steps[g->idx - 1];
      unsigned pred_me   = gov_predict_us(obs_me, cur_mhz, cand_mhz);
      int deep_low = (cand_mhz < 133u);
      unsigned step_down_limit = deep_low
         ? (budget * GOV_DEEP_DOWN_PCT) / 100u : down_limit;
      unsigned peak_limit = deep_low
         ? (in->eco_mode ? 20000u : 17500u)
         : (in->eco_mode ? 24000u : 19500u);
      unsigned pred_total = gov_predict_us(obs_crit, cur_mhz, cand_mhz);
      unsigned pred_peak = gov_predict_us(in->max_frame_us, cur_mhz, cand_mhz);
      int me_ok = !me_reliable || (pred_me <= step_down_limit);
      int total_ok = (pred_total <= step_down_limit);
      int peak_ok = (in->max_frame_us == 0u) || (pred_peak <= peak_limit);
      int cooldown_ok;

      /* A ME wait or a frame that is not solidly at 60 FPS blocks every
       * step: something is already late. */
      if (in->me_wait_us >= 800u || wall_frame_us > GOV_STEADY_US)
         total_ok = 0;

      cooldown_ok = (g->retry_after_us == 0u) ||
                    gov_time_reached(in->now_us, g->retry_after_us);
      if (cooldown_ok && g->retry_after_us != 0u)
         g->retry_after_us = 0;

      if (total_ok && me_ok && peak_ok && in->audio_safe && cooldown_ok)
      {
         if (obs_crit > g->calm_crit_max_us)
            g->calm_crit_max_us = obs_crit;
         if (in->max_frame_us > g->calm_peak_max_us)
            g->calm_peak_max_us = in->max_frame_us;
         g->good_windows++;
      }
      else
      {
         gov_calm_reset(g);
      }

      /* One switch, not one per step: each scePowerSetClockFrequency() costs
       * 150-250 ms on the Street.  After enough calm windows, take the lowest
       * step the whole calm streak supports. */
      if (g->good_windows >= GOV_DOWN_WINDOWS)
      {
         int best_idx = -1;
         int cand_idx;
         for (cand_idx = g->idx - 1; cand_idx >= 0; cand_idx--)
         {
            unsigned cm = (unsigned)clock_gov_steps[cand_idx];
            int cm_deep = (cm < 133u);
            unsigned lim, plim;

            if (cm_deep && g->good_windows < GOV_DEEP_DOWN_WINDOWS)
               continue;
            lim = cm_deep ? (budget * GOV_DEEP_DOWN_PCT) / 100u : down_limit;
            plim = cm_deep ? (in->eco_mode ? 20000u : 17500u)
                           : (in->eco_mode ? 24000u : 19500u);
            if (gov_predict_us(g->calm_crit_max_us, cur_mhz, cm) > lim)
               continue;
            if (g->calm_peak_max_us != 0u &&
                gov_predict_us(g->calm_peak_max_us, cur_mhz, cm) > plim)
               continue;
            if (me_reliable &&
                gov_predict_us(obs_me, cur_mhz, cm) > lim)
               continue;
            best_idx = cand_idx;   /* keep going: the lowest wins */
         }
         if (best_idx >= 0)
         {
            g->safe_idx = g->idx;
            g->idx = best_idx;
            gov_calm_reset(g);
            g->probe_until_us = in->now_us + GOV_CONFIRM_US;
            if (!g->probe_until_us)
               g->probe_until_us = 1u;
            g->last_reason = GOV_RSN_DOWN;
         }
      }
   }
   else
   {
      gov_calm_reset(g);
   }

   return clock_gov_steps[g->idx];
}

#ifdef __cplusplus
}
#endif

#endif /* CLOCK_GOV_H */
