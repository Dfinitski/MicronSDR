// Types of the program's DSP interface (from the former DttSP interface: the same values, so
// settings and the code that uses them stay as they were)
#ifndef DSPTYPES_H
#define DSPTYPES_H

typedef enum _agcmode
{ agcOFF, agcLONG, agcSLOW, agcMED, agcFAST } AGCMODE;

typedef enum _windowtype
{
  RECTANGULAR_WINDOW, HANNING_WINDOW, WELCH_WINDOW, PARZEN_WINDOW, BARTLETT_WINDOW,
  HAMMING_WINDOW, BLACKMAN2_WINDOW, BLACKMAN3_WINDOW, BLACKMAN4_WINDOW, EXPONENTIAL_WINDOW,
  RIEMANN_WINDOW, BLACKMANHARRIS_WINDOW, NUTTALL_WINDOW
} Windowtype;

typedef enum
{
  SIGNAL_STRENGTH, AVG_SIGNAL_STRENGTH, ADC_REAL, ADC_IMAG, AGC_GAIN,
  MIC, PWR, ALC, EQtap, LEVELER, COMP, CPDR, ALC_G, LVL_G
} METERTYPE;

typedef struct _COMPLEX
{
  float re, im;
} COMPLEX;

#endif // DSPTYPES_H
