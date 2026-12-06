/* rnnr.c - stub for ExpertSDR: RNNoise (NR3) is not linked; the module stays off */
#include "comm.h"
RNNR create_rnnr(int run, int position, int size, double *in, double *out, int rate)
{ RNNR a = (RNNR)malloc0(sizeof(rnnr)); a->run = 0; a->position = position; a->in = in; a->out = out;
  a->buffer_size = size; a->rate = rate; (void)run; return a; }
void setSize_rnnr(RNNR a, int size) { a->buffer_size = size; }
void setBuffers_rnnr(RNNR a, double *in, double *out) { a->in = in; a->out = out; }
void destroy_rnnr(RNNR a) { _aligned_free(a); }
void xrnnr(RNNR a, int pos) { (void)a; (void)pos; }
void setSamplerate_rnnr(RNNR a, int rate) { a->rate = rate; }
PORT void SetRXARNNRRun(int channel, int run) { (void)channel; (void)run; }
PORT void SetRXARNNRPosition(int channel, int position) { (void)channel; (void)position; }
PORT void RNNRloadModel(const char *file_path) { (void)file_path; }
