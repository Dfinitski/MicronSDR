/*  esdr_fftwlock.h  (MicronSDR)

The FFTW planner is not thread-safe, and WDSP plans (FFTW_PATIENT) whenever a filter changes:
the receivers (their post threads) and the transmitter channel (the GUI thread) may plan at the
same moment. All the WDSP planner calls go through one lock (esdr_glue.c).
fftw_execute is thread-safe and is not locked.
*/
#ifndef ESDR_FFTWLOCK_H
#define ESDR_FFTWLOCK_H

fftw_plan esdr_plan_dft_1d(int n, fftw_complex *in, fftw_complex *out, int sign, unsigned flags);
fftw_plan esdr_plan_dft_r2c_1d(int n, double *in, fftw_complex *out, unsigned flags);
fftw_plan esdr_plan_dft_c2r_1d(int n, fftw_complex *in, double *out, unsigned flags);
void esdr_destroy_plan(fftw_plan p);
int esdr_import_wisdom_from_filename(const char *f);
int esdr_export_wisdom_to_filename(const char *f);

#ifndef ESDR_FFTWLOCK_IMPL
#define fftw_plan_dft_1d                 esdr_plan_dft_1d
#define fftw_plan_dft_r2c_1d             esdr_plan_dft_r2c_1d
#define fftw_plan_dft_c2r_1d             esdr_plan_dft_c2r_1d
#define fftw_destroy_plan                esdr_destroy_plan
#define fftw_import_wisdom_from_filename esdr_import_wisdom_from_filename
#define fftw_export_wisdom_to_filename   esdr_export_wisdom_to_filename
#endif

#endif
