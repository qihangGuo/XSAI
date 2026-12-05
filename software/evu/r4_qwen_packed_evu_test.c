#include <klib.h>
#include "evu_qwen_fp8.h"

#define ALIGN __attribute__((aligned(64)))
#include "packed_q_fixture.h"

enum { G = 128, GROUPS = 8, N = 4 };
static const uint32_t zero;
static xv_qwen_fp8_block encoded[GROUPS] ALIGN;
static struct { uint32_t guard0, row[GROUPS][N], guard1; } partial ALIGN;
static struct { uint16_t guard0, value[N], guard1; } bf ALIGN;

static inline void sync_evu(void) {
  EVU_SYNC();
  __asm__ volatile ("fence rw,rw" ::: "memory");
}

/* v24..v27 keep the FP32 seed for the four columns; v5/v8 hold the
 * scale and packed data shared by all columns consuming one G128. */
#define UPDATE(vd) do { \
  XV_FADD_E0(vd,23,vd); \
  XV_STORE_E0(vd,&partial.row[g][c]); \
} while (0)

static int project(unsigned row, unsigned packed) {
  partial.guard0 = partial.guard1 = 0xface0123;
  bf.guard0 = bf.guard1 = 0x5aa5;
  XV_CSR_WRITE(XV_EFFLAGS,0);
  XV_CSR_WRITE(XV_EVXSAT,0);
  xv_setvli(G,0x10);
  XV_LOAD_E0(24,&zero); XV_LOAD_E0(25,&zero); XV_LOAD_E0(26,&zero); XV_LOAD_E0(27,&zero);
  for (unsigned g = 0; g < GROUPS; ++g) {
    xv_qwen_fp8_quantize_g128(activations[row][g]);
    xv_qwen_fp8_enqueue_store_g128(&encoded[g]);
    xv_setvli(G,0x10);
    if (!packed) XV_CVT_F32_E4M3(18,8);
    for (unsigned c = 0; c < N; ++c) {
      xv_setvli(G,0);
      XV_LOAD(16,weights[c][g],0);
      xv_setvli(G,0x10);
      XV_LOAD_E0(17,&w_scales[c][g]);
      if (packed) {
        XV_MUL_F32_E4M3(20,8,16);
      } else {
        XV_CVT_F32_E4M3(19,16);
        XV_FMUL(20,18,19,2);
      }
      XV_FREDUCE_SUM(21,30,20,2);
      XV_FMUL_E0(22,5,21);
      XV_FMUL_E0(23,17,22);
      switch (c) {
      case 0: UPDATE(24); break;
      case 1: UPDATE(25); break;
      case 2: UPDATE(26); break;
      default: UPDATE(27); break;
      }
    }
  }
  sync_evu();
  xv_setvli(N,0x10);
  XV_LOAD(28,partial.row[GROUPS-1],2);
  XV_CVT_BF16_F32(29,28);
  xv_setvli(N,8);
  XV_STORE(29,bf.value,1);
  sync_evu();
  unsigned errors = 0, differences = 0;
  for (unsigned g = 0; g < GROUPS; ++g) {
    union { float f; uint32_t bits; } s = { .f = encoded[g].scale };
    errors += s.bits != a_scales[row][g];
    for (unsigned i = 0; i < G; ++i) errors += encoded[g].codes[i] != a_codes[row][g][i];
    for (unsigned c = 0; c < N; ++c) {
      errors += partial.row[g][c] != tree_prefix[row][g][c];
      differences += partial.row[g][c] != exact_prefix[row][g][c];
    }
  }
  for (unsigned c = 0; c < N; ++c) errors += bf.value[c] != tree_bf[row][c];
  errors += bf.guard0 != 0x5aa5 || bf.guard1 != 0x5aa5;
  errors += partial.guard0 != 0xface0123 || partial.guard1 != 0xface0123;
  unsigned flags = XV_CSR_READ(XV_EFFLAGS);
  errors += flags != 1 || XV_CSR_READ(XV_EVXSAT) != 0;
  const uint32_t *f = partial.row[GROUPS-1];
  printf("[QPACK] row=%u packed=%u flags=%u prefixdiff=%u fp32=%x,%x,%x,%x bf16=%x,%x,%x,%x errors=%u\n",
         row,packed,flags,differences,f[0],f[1],f[2],f[3],
         bf.value[0],bf.value[1],bf.value[2],bf.value[3],errors);
  return errors != 0;
}

__attribute__((used,noinline)) static int run(void) {
  if (!xv_qwen_fp8_supported()) return 1;
  unsigned has_packed = !!(XV_CSR_READ(XV_EVCAP) & XV_CAP_PACKED_E4M3_MUL);
  unsigned errors = 0;
  for (unsigned r = 0; r < 2; ++r) {
    errors += project(r,0);
    if (has_packed) errors += project(r,1);
  }
  printf("[QPACK] native=%u K=1024 N=4 %s\n",has_packed,errors ? "FAIL" : "PASS");
  return errors != 0;
}

__attribute__((naked)) int main(void) {
  __asm__ volatile ("li t0,0x2002200\n csrs mstatus,t0\n li t0,9\n csrw 0xbc8,t0\n tail run");
}
