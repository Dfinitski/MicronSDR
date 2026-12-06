/* sbnr.c - stub for ExpertSDR: libspecbleach (NR4) is not linked; the module stays off */
#include "comm.h"
SBNR create_sbnr(int run, int position, int size, double *in, double *out, int rate)
{ SBNR a = (SBNR)malloc0(sizeof(sbnr)); a->run = 0; a->position = position; a->in = in; a->out = out;
  a->buffer_size = size; a->rate = rate; (void)run; return a; }
void destroy_sbnr(SBNR a) { _aligned_free(a); }
void setSize_sbnr(SBNR a, int size) { a->buffer_size = size; }
void setBuffers_sbnr(SBNR a, double *in, double *out) { a->in = in; a->out = out; }
void xsbnr(SBNR a, int pos) { (void)a; (void)pos; }
void setSamplerate_sbnr(SBNR a, int rate) { a->rate = rate; }
PORT void SetRXASBNRRun(int channel, int run) { (void)channel; (void)run; }
PORT void SetRXASBNRreductionAmount(int channel, float amount) { (void)channel; (void)amount; }
PORT void SetRXASBNRsmoothingFactor(int channel, float factor) { (void)channel; (void)factor; }
PORT void SetRXASBNRwhiteningFactor(int channel, float factor) { (void)channel; (void)factor; }
PORT void SetRXASBNRnoiseRescale(int channel, float factor) { (void)channel; (void)factor; }
PORT void SetRXASBNRpostFilterThreshold(int channel, float threshold) { (void)channel; (void)threshold; }
PORT void SetRXASBNRnoiseScalingType(int channel, int t) { (void)channel; (void)t; }
PORT void SetRXASBNRPosition(int channel, int position) { (void)channel; (void)position; }
