#ifndef R4_CLOSE_MEASURE_H
#define R4_CLOSE_MEASURE_H
/* Compact release-calibration logs keep UART output between whole shapes.
 * Within a shape, every sample checks and retains its own cycle count. */
static uint32_t close_cycles[8];
static unsigned close_hash, close_flags, close_sat, close_errors;

static int close_sample(unsigned n, unsigned sample, unsigned samples, uint64_t cycles,
                        unsigned signature, unsigned flags, unsigned sat, unsigned errors) {
  if (!sample) {
    close_hash = signature;
    close_flags = flags;
    close_sat = sat;
    close_errors = 0;
  }
  unsigned changed =
      signature != close_hash || flags != close_flags || sat != close_sat || cycles > UINT32_MAX;
  close_errors += errors + changed;
  close_cycles[sample] = (uint32_t)cycles;
  if (sample + 1 == samples) {
    printf("[CW] %x,%x,%x,%x,%x", n, flags, sat, signature, close_errors);
    for (unsigned i = 0; i < samples; ++i)
      printf(",%x", close_cycles[i]);
    printf("\n");
  }
  return changed;
}
#endif
