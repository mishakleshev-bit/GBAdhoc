/* test_me_alpha_noop.cc -- me_alpha_proven_noop()'s truth table.
 *
 * tools/tests/test_me_alpha_noop.py extracts the production region
 * (video.cc, me:alpha_noop: the active_layers table and the helper) so this
 * test sees the same text the engine compiles.  Every case is a direct
 * expectation: the helper may only say "no-op" where alpha blending cannot
 * change a pixel, and must say "not proven" for ST OBJ and for every mode
 * the first version does not model.
 */
#include <stdint.h>
#include <stdio.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;

#include "alpha_noop.inc"

static int fails;
#define CHECK(c, msg) \
   do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); } } while (0)

#define MODE(m, layers, win, bldcnt, bldalpha, obj) \
   me_alpha_proven_noop((u32)(m) | ((u32)(layers) << 8), (win), \
                        (bldcnt), (bldalpha), (obj))

static void coefficients(void)
{
   static const u32 evas[] = { 0, 1, 15, 16, 17, 31 };
   static const u32 evbs[] = { 0, 1, 8, 16, 31 };
   unsigned m, a, b;

   for (m = 0; m <= 2; m++)
      for (a = 0; a < sizeof(evas) / sizeof(evas[0]); a++)
         for (b = 0; b < sizeof(evbs) / sizeof(evbs[0]); b++)
         {
            u32 eva = evas[a], evb = evbs[b];
            u32 ba = eva | (evb << 8);
            int want = eva >= 16 && evb == 0;

            /* Every layer on, every target named: only the coefficients can
             * make this a no-op. */
            CHECK(MODE(m, 0x1F, 0x3F, 0x3FFF, ba, false) == want,
                  "coefficient matrix");
            /* The same coefficient must never prove a no-op for ST OBJ. */
            CHECK(MODE(m, 0x1F, 0x3F, 0x3FFF, ba, true) == 0,
                  "ST OBJ is never a no-op");
         }
}

static void bitmap_modes_are_conservative(void)
{
   unsigned m;
   static const u32 alphas[] = { 0x0000, 0x0010, 0x001F, 0x0808, 0x1F1F };

   for (m = 3; m <= 5; m++)
      for (unsigned a = 0; a < sizeof(alphas) / sizeof(alphas[0]); a++)
      {
         CHECK(MODE(m, 0x1F, 0x3F, 0x3FFF, alphas[a], false) == 0,
               "bitmap modes are not modelled yet");
         CHECK(MODE(m, 0x1F, 0x3F, 0x0000, alphas[a], false) == 0,
               "bitmap modes are not modelled yet (empty BLDCNT)");
      }
}

static void mario_kart(void)
{
   /* Mode 2, BLDCNT = 0x2C42: first BG1 (not a Mode 2 layer), second
    * BG2/BG3/backdrop.  BG1 cannot be drawn here, so blending cannot fire. */
   static const u32 alphas[] = { 0x0000, 0x0808, 0x1010, 0x1F1F };

   for (unsigned a = 0; a < sizeof(alphas) / sizeof(alphas[0]); a++)
      CHECK(MODE(2, 0x1F, 0x3F, 0x2C42, alphas[a], false) == 1,
            "Mario Kart 0x2C42 is a proven no-op");
}

static void first_target_availability(void)
{
   /* Mode 1 has no BG3. */
   CHECK(MODE(1, 0x1F, 0x3F, 0x0008 | (0x01 << 8), 0x0808, false) == 1,
         "Mode 1 first=BG3 is a proven no-op");
   /* Mode 0 has BG3, so the same BLDCNT can blend there. */
   CHECK(MODE(0, 0x1F, 0x3F, 0x0008 | (0x01 << 8), 0x0808, false) == 0,
         "Mode 0 first=BG3 is not a no-op");

   /* BG1 is off in DISPCNT. */
   CHECK(MODE(0, 0x01, 0x3F, 0x0002 | (0x01 << 8), 0x0808, false) == 1,
         "layer off in DISPCNT");
   /* BG1 is off by the window (enable_flags low bits). */
   CHECK(MODE(0, 0x1F, 0x00, 0x0002 | (0x01 << 8), 0x0808, false) == 1,
         "layer off by the window");
   /* The effects bit alone does not enable a layer. */
   CHECK(MODE(0, 0x1F, 0x20, 0x0002 | (0x01 << 8), 0x0808, false) == 1,
         "window mask is the low five bits");
}

static void second_target_availability(void)
{
   /* Backdrop as second target, with a visible first target: blending can
    * still happen on top of the backdrop, so this must NOT be a no-op. */
   CHECK(MODE(0, 0x01, 0x3F, 0x0001 | (0x20 << 8), 0x0808, false) == 0,
         "backdrop second target under a visible first");

   /* Backdrop as the only first target: there is no layer under it. */
   CHECK(MODE(0, 0x1F, 0x3F, 0x0020 | (0x20 << 8), 0x0808, false) == 1,
         "backdrop as the sole first target");

   /* Second target names a layer that is not visible. */
   CHECK(MODE(0, 0x01, 0x3F, 0x0001 | (0x08 << 8), 0x0808, false) == 1,
         "second target is an absent layer");
}

static void obj_window(void)
{
   /* OBJ is the only visible layer; the first target is a BG. */
   CHECK(MODE(0, 0x10, 0x3F, 0x0001 | (0x10 << 8), 0x0808, false) == 1,
         "OBJ window, first target absent");
   /* OBJ can be both targets. */
   CHECK(MODE(0, 0x10, 0x3F, 0x0010 | (0x10 << 8), 0x0808, false) == 0,
         "OBJ first and second target");
}

int main(void)
{
   coefficients();
   bitmap_modes_are_conservative();
   mario_kart();
   first_target_availability();
   second_target_availability();
   obj_window();

   if (fails)
   {
      printf("test_me_alpha_noop: %d FAIL\n", fails);
      return 1;
   }
   printf("test_me_alpha_noop: ok (coefficients, modes, targets, ST OBJ)\n");
   return 0;
}
