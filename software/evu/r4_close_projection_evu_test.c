#include <klib.h>
#include "r4_close_projection.h"
#define ALIGN __attribute__((aligned(64)))
#include "fixture.h"
#ifdef R4_CLOSE_COMPACT
#include "r4_close_measure.h"
#endif

/* The runner writes these data words before reset, identically for RTL and
 * project NEMU. A shared instruction image keeps all route bodies identical. */
static volatile const uint32_t parameters[10] ALIGN = {0xc50a7126, 0xe811d33a, 1, 1, 0,
                                                       0,          1,          1, 2, 0x4c5ec17e};
static xv_projection_scratch scratch;
static uint16_t output[9][128] ALIGN;

static inline uint64_t ticks(void) {
  uint64_t c;
  __asm__ volatile("rdcycle %0" : "=r"(c)::"memory");
  return c;
}

__attribute__((used, noinline)) static int run(void) {
  const unsigned m = parameters[2], groups = parameters[3], path = parameters[4], add = parameters[5];
  const unsigned first = parameters[6], last = parameters[7], samples = parameters[8];
#ifdef R4_CLOSE_MAX_M
  if (m > R4_CLOSE_MAX_M) return 1;
#endif
  const uint64_t caps = XV_CSR_READ(XV_EVCAP);
  if (!xv_qwen_fp8_supported() || !(caps & XV_CAP_BF16_ARITH) ||
      (path == XV_PACKED && !(caps & XV_CAP_PACKED_E4M3_MUL)) ||
      !(m == 1 || m == 2 || m == 4 || m == 8) || groups < 1 || groups > 24 || path > 2 || add > 1 ||
      first < 1 || first > last || last > 128 || samples < 1)
    return 1;
  unsigned errors = 0;
#ifdef R4_CLOSE_COMPACT
  if (samples > 8) return 1;
  printf("[CONFIG] %u,%u,%u,%u,%u,%u,%u\n", m, groups, path, add, first, last, samples);
#endif
  for (unsigned n = first; n <= last; ++n) {
    for (unsigned sample = 0; sample < samples; ++sample) {
      for (unsigned r = 0; r < m; ++r)
        for (unsigned c = 0; c < n + (n < 128); ++c)
          output[r][c] = 0xdead;
      output[m][0] = 0xdeaf;
      XV_CSR_WRITE(XV_EFFLAGS, 0);
      XV_CSR_WRITE(XV_EVXSAT, 0);
      xv_projection_sync();
      uint64_t begin = ticks();
      xv_project_fp8_tile(path, m, n, groups, &input[0][0][0], 3072, &weight[0][0][0], scales,
                          add ? &residual[0][0] : 0, &output[0][0], 128, &scratch);
      uint64_t cycles = ticks() - begin;
      unsigned flags = XV_CSR_READ(XV_EFFLAGS), sat = XV_CSR_READ(XV_EVXSAT);
      unsigned bad = 0, hash = 2166136261u;
      for (unsigned r = 0; r < m; ++r) {
        for (unsigned c = 0; c < n; ++c) {
          uint16_t want = gold[path == XV_CUTE][add][r][groups - 1][c], got = output[r][c];
          if (got != want && !bad)
            printf("[CLOSE-MISMATCH] r=%u c=%u got=%x want=%x\n", r, c, (unsigned)got, (unsigned)want);
          bad += got != want;
          hash = (hash ^ got) * 16777619u;
        }
        if (n < 128) bad += output[r][n] != 0xdead;
      }
      bad += output[m][0] != 0xdeaf || sat || (flags & ~3u);
#ifdef R4_CLOSE_COMPACT
      bad += close_sample(n, sample, samples, cycles, hash, flags, sat, bad);
#else
      printf("[CLOSE] m=%u n=%u groups=%u path=%u add=%u sample=%u cycles=%lu checked=%u "
             "flags=%u sat=%u hash=%x errors=%u\n",
             m, n, groups, path, add, sample, cycles, m * n, flags, sat, hash, bad);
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
