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
   unsigned char have_present_vc;
   unsigned      last_present_vc; /* the VBlank a new image was submitted at */
} eco_state_t;

static inline void eco_reset(eco_state_t *e)
{
   if (!e)
      return;
   e->phase = 0;
   e->skip_this = 0;
   e->fresh_required = 0;
   e->have_present_vc = 0;
}

/* Eco presents one image every two VBlanks: a submit less than two after the
 * last one is held for the next, so fast (1-vblank) and slow (2-vblank) ME
 * completions both settle to an exact 2,2,2,2 cadence. */
static inline int eco_defer_present(const eco_state_t *e, unsigned vc)
{
   return e && e->active && !e->fresh_required &&
          e->have_present_vc && (int)(vc - e->last_present_vc) < 2;
}

static inline void eco_note_present(eco_state_t *e, unsigned vc)
{
   if (e && e->active)
   {
      e->last_present_vc = vc;
      e->have_present_vc = 1;
   }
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
