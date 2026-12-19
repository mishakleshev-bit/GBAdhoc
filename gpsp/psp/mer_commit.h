/* mer_commit.h — pure-C ME stage commit verification (Stage 5.2, Mailbox v4).
 *
 * Shared by production frontend retirement paths (me_rend_retire_if_idle and
 * me_rend_frame) and the extracted host tests (test_ff_pipeline.c,
 * test_lowlat_policy.c). */
#ifndef MER_COMMIT_H
#define MER_COMMIT_H

typedef struct mer_pending_info
{
   unsigned      command_seq;
   unsigned      work_gen;
   unsigned char stage;
   unsigned char expect_1x;
   unsigned char expect_2x;
   unsigned char active;
} mer_pending_info_t;

static inline int mer_commit_check(const mer_pending_info_t *p,
                                   int pending_stage,
                                   unsigned cur_work_gen,
                                   int render_ok,
                                   int render_refused)
{
   if (!p || !p->active || pending_stage < 0)
      return 0;
   if (p->stage != (unsigned char)pending_stage)
      return 0;
   if (p->work_gen != cur_work_gen)
      return 0;
   if (!p->command_seq || render_refused || !render_ok)
      return 0;
   return 1;
}

#endif /* MER_COMMIT_H */
