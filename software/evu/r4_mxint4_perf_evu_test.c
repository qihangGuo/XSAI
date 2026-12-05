#include <klib.h>
#include "evu_mxint4.h"
#define ALIGN __attribute__((aligned(64)))
#include "mxint4_samples.h"

/* Use one tensor in every window. Warm each program schedule once, then
 * rotate the first schedule between samples. Only the kernel is timed. */
__attribute__((used,noinline)) static int run_perf(void) {
  static float f[4] ALIGN;
  static uint16_t y[4] ALIGN;
  const enum xv_mxi4_path paths[] = {XV_MXI4_MEMORY, XV_MXI4_VRF, XV_MXI4_VRF_CARRY};
  for (unsigned round=0; round<4; round++) {
    for (unsigned i=0; i<3; i++) {
      enum xv_mxi4_path path = paths[(round+i)%3];
      XV_CSR_WRITE(XV_EFFLAGS,0);
      uint64_t start=xv_mxi4_cycles();
      int selected=xv_mxi4_project(ref_a_bf16[1],1024,ref_w_packed[0],ref_w_scale[0],4,
                                   f,y,path,NULL);
      unsigned dt=xv_mxi4_cycles()-start;
      if (selected!=path || XV_CSR_READ(XV_EFFLAGS)!=1 || XV_CSR_READ(XV_EVXSAT)) return 1;
      for (unsigned c=0;c<4;c++) {
        xv_mxi4_word value={.value=f[c]};
        if (value.bits!=ref_prefix[1][31][c] || y[c]!=ref_bf16[1][c]) return 2;
      }
      printf("[MXI4-PERF] round=%d path=%d cycles=%d\n",round,path,dt);
    }
  }
  printf("[MXI4-PERF] PASS decode K=1024 N=4\n");
  return 0;
}

__attribute__((naked)) int main(void) {
  __asm__ volatile ("li t0,0x2002200\ncsrs mstatus,t0\nli t0,9\ncsrw 0xbc8,t0\ntail run_perf");
}
