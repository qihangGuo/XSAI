#include <klib.h>
#include "r4_close_projection.h"
#define ALIGN __attribute__((aligned(64)))
#include "raw_fixture.h"
#ifdef R4_CLOSE_COMPACT
#include "r4_close_measure.h"
#endif

static volatile const uint32_t parameters[10] ALIGN = {0xc50a7126, 0xe811d33a, 1, 1, 0,
                                                       0,          1,          1, 2, 0x4c5ec17e};
static xv_qwen_activation_row rows[8];
static struct {
  uint32_t before[16];
  float tile[8 * 128];
  uint32_t after[16];
} output ALIGN;

static inline uint64_t ticks(void) {
  uint64_t c;
  __asm__ volatile("rdcycle %0" : "=r"(c)::"memory");
  return c;
}
static uint32_t bits(float value) {
  union {
    float f;
    uint32_t u;
  } word = {.f = value};
  return word.u;
}

__attribute__((used, noinline)) static int run(void) {
  const unsigned m = parameters[2], groups = parameters[3], path = parameters[4], add = parameters[5];
  const unsigned first = parameters[6], last = parameters[7], samples = parameters[8];
#ifdef R4_CLOSE_MAX_M
  if (m > R4_CLOSE_MAX_M) return 1;
#endif
  if (!xv_qwen_fp8_supported() ||
      (path == XV_PACKED && !(XV_CSR_READ(XV_EVCAP) & XV_CAP_PACKED_E4M3_MUL)) ||
      !(m == 1 || m == 2 || m == 4 || m == 8) || groups != 1 || path > 2 || add || first < 1 ||
      first > last || last > 128 || samples < 1)
    return 1;
  unsigned errors = 0;
#ifdef R4_CLOSE_COMPACT
  if (samples > 8) return 1;
  printf("[CONFIG] %u,%u,%u,%u,%u,%u,%u\n", m, groups, path, add, first, last, samples);
#endif
  for (unsigned n = first; n <= last; ++n) {
    for (unsigned sample = 0; sample < samples; ++sample) {
      for (unsigned r = 0; r < m; ++r) {
        for (unsigned c = 0; c < n + (n < 128); ++c)
          output.tile[r * 128 + c] = 1234567.f;
        rows[r].block.scale = -1.f;
      }
      if (m < 8) output.tile[m * 128] = 1234567.f;
      output.before[15] = output.after[0] = 0x5afe8765;
      XV_CSR_WRITE(XV_EFFLAGS, 0);
      XV_CSR_WRITE(XV_EVXSAT, 0);
      xv_projection_sync();
      uint64_t begin = ticks();
      xv_project_fp8_raw_g128(path, m, n, &raw_input[0][0], 128, &raw_weight[0][0], rows, output.tile);
      uint64_t cycles = ticks() - begin;
      unsigned flags = XV_CSR_READ(XV_EFFLAGS), sat = XV_CSR_READ(XV_EVXSAT);
      unsigned bad = 0, hash = 2166136261u;
      for (unsigned r = 0; r < m; ++r) {
        bad += bits(rows[r].block.scale) != raw_scale[r];
        for (unsigned c = 0; c < n; ++c) {
          uint32_t actual = bits(output.tile[r * 128 + c]);
          bad += actual != raw_gold[path == XV_CUTE][r][c];
          hash = (hash ^ actual) * 16777619u;
        }
        if (n < 128)
          bad +=
              bits(output.tile[r * 128 + n]) != (path == XV_CUTE ? raw_gold[1][r][n] : bits(1234567.f));
      }
      if (m < 8) bad += output.tile[m * 128] != (path == XV_CUTE ? 0.f : 1234567.f);
      bad += output.before[15] != 0x5afe8765 || output.after[0] != 0x5afe8765 || sat || (flags & ~3u);
#ifdef R4_CLOSE_COMPACT
      bad += close_sample(n, sample, samples, cycles, hash, flags, sat, bad);
#else
      printf("[CLOSE] m=%u n=%u groups=1 path=%u add=0 sample=%u cycles=%lu checked=%u "
             "flags=%u sat=%u hash=%x errors=%u\n",
             m, n, path, sample, cycles, m * n, flags, sat, hash, bad);
#endif
      errors += bad;
    }
  }
  printf("[CLOSE] %s\n", errors ? "FAIL" : "PASS");
  return errors != 0;
}
__attribute__((naked)) int main(void) {
  __asm__ volatile("li t0,0x2002200\n csrs mstatus,t0\n li t0,9\n csrw 0xbc8,t0\n tail run");
}
