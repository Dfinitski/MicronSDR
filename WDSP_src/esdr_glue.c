/*  esdr_glue.c

MicronSDR (Micron-TRX): stand-alone use of WDSP modules, without RXA channels and their threads.
The receiver of MicronSDR (QRxChain, after QUISK) demodulates itself; WDSP is used only where
QUISK uses it - on the demodulated audio - plus the noise blankers on the IQ:

  audio block (48 kHz, I = audio, Q = 0):  EQ -> ANF -> ANR -> EMNR (NR2) -> NNR (neural NR)
  IQ, sample by sample:                    the EXT noise blankers of WDSP (anbEXT = NB, nobEXT = NB2)

Every module is created with run = 0 and is skipped then: off means untouched. The caller also
bypasses the whole block when nothing is on.

This file is part of MicronSDR / WDSP (GPL v2 or later).
*/

#define ESDR_FFTWLOCK_IMPL
#include "comm.h"

// ---- the FFTW planner lock (see esdr_fftwlock.h) ----
#ifdef _WIN32
static SRWLOCK fftwLock = SRWLOCK_INIT;
#define FL_ON()  AcquireSRWLockExclusive(&fftwLock)
#define FL_OFF() ReleaseSRWLockExclusive(&fftwLock)
#else
static pthread_mutex_t fftwLock = PTHREAD_MUTEX_INITIALIZER;
#define FL_ON()  pthread_mutex_lock(&fftwLock)
#define FL_OFF() pthread_mutex_unlock(&fftwLock)
#endif

#ifdef ESDR_FFTW_TRACE
#include <time.h>
static double tnow(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+1e-9*t.tv_nsec; }
#define TR(kind,n,fl,code) { double t0=tnow(); code; fprintf(stderr,"plan %s n=%d flags=%u %.3f s\n",kind,n,fl,tnow()-t0); }
#else
#define TR(kind,n,fl,code) { code; }
#endif

// The planner effort. WDSP asks FFTW_PATIENT everywhere: the first TX channel open took
// 1.5 minutes (sizes up to 65536). The large sizes are the one-time filter designs (impulse
// responses, executed once per change): FFTW_ESTIMATE. The rest (the running convolutions,
// 2 x dsp_size): FFTW_MEASURE - plans in milliseconds, wisdom of PATIENT plans is still used.
static unsigned esdr_flags(int n, unsigned flags) {
  if (flags & (FFTW_PATIENT | FFTW_EXHAUSTIVE)) {
    flags &= ~(FFTW_PATIENT | FFTW_EXHAUSTIVE);
    flags |= (n >= 16384) ? FFTW_ESTIMATE : FFTW_MEASURE;
  }
  return flags;
}

fftw_plan esdr_plan_dft_1d(int n, fftw_complex *in, fftw_complex *out, int sign, unsigned flags) {
  fftw_plan p;
  flags = esdr_flags(n, flags);
  FL_ON(); TR("c2c", n, flags, p = fftw_plan_dft_1d(n, in, out, sign, flags)); FL_OFF();
  return p;
}

fftw_plan esdr_plan_dft_r2c_1d(int n, double *in, fftw_complex *out, unsigned flags) {
  fftw_plan p;
  flags = esdr_flags(n, flags);
  FL_ON(); TR("r2c", n, flags, p = fftw_plan_dft_r2c_1d(n, in, out, flags)); FL_OFF();
  return p;
}

fftw_plan esdr_plan_dft_c2r_1d(int n, fftw_complex *in, double *out, unsigned flags) {
  fftw_plan p;
  flags = esdr_flags(n, flags);
  FL_ON(); TR("c2r", n, flags, p = fftw_plan_dft_c2r_1d(n, in, out, flags)); FL_OFF();
  return p;
}

void esdr_destroy_plan(fftw_plan p) {
  FL_ON(); fftw_destroy_plan(p); FL_OFF();
}

int esdr_import_wisdom_from_filename(const char *f) {
  int r;
  FL_ON(); r = fftw_import_wisdom_from_filename(f); FL_OFF();
  return r;
}

int esdr_export_wisdom_to_filename(const char *f) {
  int r;
  FL_ON(); r = fftw_export_wisdom_to_filename(f); FL_OFF();
  return r;
}

typedef struct _esdr_audio {
  int size;
  int rate;
  double *buf;                  // size complex samples, the buffer of all the modules
  ANF anf;
  ANR anr;
  EMNR emnr;
  NNR nnr;
  EQP eqp;
  int eq_run;
  CRITICAL_SECTION cs;
} esdr_audio;

extern int GetWDSPVersion(void);
extern void esdr_nnr_set_floor(NNR a, double floor_db);
extern void esdr_nnr_set_run(NNR a, int run);
extern void esdr_nnr_set_tuning(NNR a, double alpha, double knee_db, double tau, double gmax_db,
                                double att_ms, double rel_ms);
extern void post2_calc_w(EMNR a);
extern void esdr_emnr_set_mask(EMNR a, double q, double gmax, double maskFloor, double smoothTau);

PORT int esdrVersion(void) {
  return GetWDSPVersion();
}

// FFTW wisdom (the NNR plans are FFTW_PATIENT: slow only the first time)
PORT int esdrWisdomLoad(const char *file) {
  return esdr_import_wisdom_from_filename(file);
}

PORT int esdrWisdomSave(const char *file) {
  return esdr_export_wisdom_to_filename(file);
}

PORT void *esdrAudioCreate(int size, int rate) {
  esdr_audio *a = (esdr_audio *) malloc0(sizeof(esdr_audio));
  double F[5] = { 0.0, 150.0, 400.0, 1500.0, 6000.0 };
  double G[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
  a->size = size;
  a->rate = rate;
  // 3 x size: the FIR cores (eqp) write 2 x size complex samples into their output buffer
  // (WDSP: the reverse FFT of the overlap-save goes straight into 'out'; RXA has 3 x dsp_size
  // for its mid buffer for this). With 1 x size the EQ wrote 4 kB past the buffer (heap damage).
  a->buf = (double *) malloc0(3 * size * sizeof(complex));
  InitializeCriticalSectionAndSpinCount(&a->cs, 2500);
  // EQ: 4 points as the 3-band graphic EQ of WDSP (SetRXAGrphEQ), minimum phase (no delay)
  a->eqp = create_eqp(0, size, (size > 2048) ? size : 2048, 1, a->buf, a->buf, 4, F, G, 0, 2, rate);
  a->anf = create_anf(0, 0, size, a->buf, a->buf, ANF_DLINE_SIZE, 64, 16, 0.0001, 0.1,
                      1.0, 0.0, 200.0, 6.25e-12, 6.25e-10, 1.0, 3.0);
  a->anr = create_anr(0, 0, size, a->buf, a->buf, ANR_DLINE_SIZE, 64, 16, 0.0001, 0.1,
                      120.0, 120.0, 200.0, 0.001, 6.25e-10, 1.0, 3.0);
  a->emnr = create_emnr(0, 0, size, a->buf, a->buf, 4096, 4, rate, 0, 1.0, 2, 0, 1);
  a->nnr = create_nnr(0, 0, size, a->buf, a->buf, rate, 16000, 512, 2, 1, -25.0, 1);
  return a;
}

PORT void esdrAudioDestroy(void *p) {
  esdr_audio *a = (esdr_audio *)p;
  if (!a) { return; }
  destroy_nnr(a->nnr);
  destroy_emnr(a->emnr);
  destroy_anr(a->anr);
  destroy_anf(a->anf);
  destroy_eqp(a->eqp);
  DeleteCriticalSection(&a->cs);
  _aligned_free(a->buf);
  _aligned_free(a);
}

// io: size complex samples (I, Q interleaved), processed in place; Q comes back 0
PORT void esdrAudioProcess(void *p, double *io) {
  esdr_audio *a = (esdr_audio *)p;
  int i;
  EnterCriticalSection(&a->cs);
  for (i = 0; i < a->size; i++) {
    a->buf[2 * i + 0] = io[2 * i + 0];
    a->buf[2 * i + 1] = 0.0;
  }
  if (a->eqp->run) { xeqp(a->eqp); }
  xanf(a->anf, 0);
  xanr(a->anr, 0);
  xemnr(a->emnr, 0);
  xnnr(a->nnr, 0);
  for (i = 0; i < a->size; i++) {
    io[2 * i + 0] = a->buf[2 * i + 0];
    io[2 * i + 1] = 0.0;
  }
  LeaveCriticalSection(&a->cs);
}

PORT void esdrAudioFlush(void *p) {
  esdr_audio *a = (esdr_audio *)p;
  EnterCriticalSection(&a->cs);
  flush_eqp(a->eqp);
  flush_anf(a->anf);
  flush_anr(a->anr);
  flush_emnr(a->emnr);
  flush_nnr(a->nnr);
  LeaveCriticalSection(&a->cs);
}

PORT void esdrAudioSetANF(void *p, int run, int taps, int delay, double two_mu, double gamma) {
  esdr_audio *a = (esdr_audio *)p;
  EnterCriticalSection(&a->cs);
  a->anf->n_taps = taps;
  a->anf->delay = delay;
  a->anf->two_mu = two_mu;
  a->anf->gamma = gamma;
  a->anf->run = run;
  flush_anf(a->anf);
  LeaveCriticalSection(&a->cs);
}

PORT void esdrAudioSetANR(void *p, int run, int taps, int delay, double two_mu, double gamma) {
  esdr_audio *a = (esdr_audio *)p;
  EnterCriticalSection(&a->cs);
  a->anr->n_taps = taps;
  a->anr->delay = delay;
  a->anr->two_mu = two_mu;
  a->anr->gamma = gamma;
  a->anr->run = run;
  flush_anr(a->anr);
  LeaveCriticalSection(&a->cs);
}

PORT void esdrAudioSetEMNR(void *p, int run, int gain_method, int npe_method, int ae_run) {
  esdr_audio *a = (esdr_audio *)p;
  EnterCriticalSection(&a->cs);
  a->emnr->g.gain_method = gain_method;
  a->emnr->g.npe_method = npe_method;
  a->emnr->g.ae_run = ae_run;
  if (a->emnr->run != run) {
    a->emnr->run = run;
    flush_emnr(a->emnr);
  }
  LeaveCriticalSection(&a->cs);
}

PORT void esdrAudioSetNNR(void *p, int run, int model, double floor_db) {
  esdr_audio *a = (esdr_audio *)p;
  EnterCriticalSection(&a->cs);
  setModel_nnr(a->nnr, model);
  esdr_nnr_set_floor(a->nnr, floor_db);
  esdr_nnr_set_run(a->nnr, run);
  LeaveCriticalSection(&a->cs);
}

// NNR tuning (as the NNR settings of AetherSDR): alpha 0 .. 4, knee 0 .. 40 dB, tau 0.05 .. 30 s,
// max gain 0 .. 24 dB, gain smoothing attack / release 0 .. 500 ms (WDSP clamps them)
PORT void esdrAudioSetNNRTuning(void *p, double alpha, double knee_db, double tau, double gmax_db,
                                double att_ms, double rel_ms) {
  esdr_audio *a = (esdr_audio *)p;
  EnterCriticalSection(&a->cs);
  esdr_nnr_set_tuning(a->nnr, alpha, knee_db, tau, gmax_db, att_ms, rel_ms);
  LeaveCriticalSection(&a->cs);
}

// EMNR (NR2) noise fill, WDSP post2: factor and nlevel 0 .. 1 (fractions), taper: the highest
// frequency of the fill, Hz (the audio above it is removed while the fill runs), rate_s: the
// decay of the level tracking, s (as SetRXAEMNRpost2Run / Factor / Nlevel / Taper / Rate)
PORT void esdrAudioSetEMNRPost2(void *p, int run, double factor, double nlevel, double taper_hz,
                                double rate_s) {
  esdr_audio *a = (esdr_audio *)p;
  EMNR e = a->emnr;
  double t = taper_hz / (0.5 * (double)a->rate);
  EnterCriticalSection(&a->cs);
  if (t < 0.01) { t = 0.01; }
  if (t > 1.0) { t = 1.0; }
  if (rate_s < 0.1) { rate_s = 0.1; }
  e->post2.factor = factor;
  e->post2.nlevel = nlevel;
  if (e->post2.taper != t) {
    e->post2.taper = t;
    post2_calc_w(e);
  }
  if (e->post2.tc_decay != rate_s) {
    e->post2.tc_decay = rate_s;
    e->post2.rate_decay = exp(-e->fsize / (e->post2.tc_decay * e->rate * e->ovrlp));
    e->post2.olddmag = 0.0;
  }
  if (e->post2.run != run) {
    e->post2.run = run;
    e->post2.olddmag = 0.0;
  }
  LeaveCriticalSection(&a->cs);
}

// v386: the NR2 (EMNR) mask controls of AetherSDR (its WDSP patches 34 / 35): q the voice
// threshold (0 = WDSP's 0.2), gmax the ceiling of the mask, Reduction (0 = WDSP's 10000),
// mask_floor Naturalness (0 .. 1), smooth_tau the mask smoothing, s (0 = off)
PORT void esdrAudioSetEMNRMask(void *p, double q, double gmax, double mask_floor, double smooth_tau) {
  esdr_audio *a = (esdr_audio *)p;
  EnterCriticalSection(&a->cs);
  esdr_emnr_set_mask(a->emnr, q, gmax, mask_floor, smooth_tau);
  LeaveCriticalSection(&a->cs);
}

// 3-band EQ as SetRXAGrphEQ: preamp, 400 Hz (also 150 Hz), 1500 Hz, 6000 Hz, dB
PORT void esdrAudioSetEQ(void *p, int run, int preamp, int low, int mid, int high) {
  esdr_audio *a = (esdr_audio *)p;
  EQP e = a->eqp;
  EnterCriticalSection(&a->cs);
  EnterCriticalSection(&e->csEQ);
  // the bands of the MicronSDR / DttSP 3-band RX EQ (graphiceq, setGrphRXEQ): 0 .. 400 Hz,
  // 400 .. 1500 Hz, 1500 .. 6000 Hz, each flat. (The WDSP points at 150 / 400 / 1500 / 6000 Hz
  // made a slope instead: the 6 kHz slider hardly touched the SSB audio.)
  // WDSP eq_impulse (ctfmode 0) passes F[1] .. F[nfreqs] only and rolls off at 24 dB/octave
  // outside, so the points cover the whole audio band, 0 .. 24 kHz: the parts not used by the
  // three bands are given explicitly as 0 dB (above 6 kHz: the wide AM / SSB filters are not cut;
  // the EQ shapes only the three bands).
  e->nfreqs = 8;
  e->F[1] =     0.0;  e->G[1] = (double)low;
  e->F[2] =   370.0;  e->G[2] = (double)low;
  e->F[3] =   430.0;  e->G[3] = (double)mid;
  e->F[4] =  1450.0;  e->G[4] = (double)mid;
  e->F[5] =  1550.0;  e->G[5] = (double)high;
  e->F[6] =  5900.0;  e->G[6] = (double)high;
  e->F[7] =  6100.0;  e->G[7] = 0.0;           // not used by the EQ: 0 dB
  e->F[8] = 24000.0;  e->G[8] = 0.0;           // up to the Nyquist frequency of 48 kHz: 0 dB
  e->G[0] = (double)preamp;
  e->ctfmode = 0;
  eq_impulse(e->peqimp, e->nc, e->nfreqs, e->F, e->G, e->samplerate,
             1.0 / (2.0 * e->size), e->ctfmode, e->wintype, e->deg, e->impulse);
  setImpulse_fircore(e->p, e->impulse, 1);
  if (e->run != run) {
    e->run = run;
    flush_eqp(e);
  }
  LeaveCriticalSection(&e->csEQ);
  LeaveCriticalSection(&a->cs);
}

// algorithmic delay of the running modules, samples
PORT int esdrAudioDelay(void *p) {
  esdr_audio *a = (esdr_audio *)p;
  int d = 0;
  EnterCriticalSection(&a->cs);
  if (getRun_nnr(a->nnr)) { d += getDelay_nnr(a->nnr); }
  if (a->emnr->run) { d += a->emnr->fsize - a->emnr->incr; }
  LeaveCriticalSection(&a->cs);
  return d;
}
