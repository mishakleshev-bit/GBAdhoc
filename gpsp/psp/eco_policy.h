/* eco_policy.h — pure-C Eco 1-of-2 pacing policy (Stage 5.3).
 *
 * Shared by production frontend and host test models (test_ff_pipeline.c,
 * test_lowlat_policy.c).  Host tests default g_eco.active = 0 so existing
 * FF 12/12 and lowlat 8/8 policies remain unchanged. */
#ifndef ECO_POLICY_H
#define ECO_POLICY_H

typedef struct eco_state
{
   unsigned      image_seq;
   unsigned      pair_seq;
   unsigned char active;
   unsigned char phase;          /* 0 = DRAW, 1 = SKIP */
   unsigned char skip_this;
   unsigned char fresh_required;
} eco_state_t;

static inline void eco_reset(eco_state_t *e)
{
   if (!e)
      return;
   e->phase = 0;
   e->skip_this = 0;
   e->fresh_required = 0;
}

static inline void eco_advance_after_frame(eco_state_t *e, unsigned advanced)
{
   if (!e || !e->active || advanced != 1u)
      return;
   if (e->phase)
      e->pair_seq++;
   e->phase ^= 1u;
}

static inline int eco_skip_no_wait(int eco_active, int skip_this, int emulated)
{
   return eco_active && skip_this && !emulated;
}

static inline int eco_skip_reblit(int eco_active, int force_redraw,
                                  int same_image)
{
   return eco_active && !force_redraw && same_image;
}

static inline int eco_cpu_skip_blit(int eco_active, int skip_this,
                                    int has_new_pix, int force_redraw)
{
   return eco_active && skip_this && !has_new_pix && !force_redraw;
}

#endif /* ECO_POLICY_H */
