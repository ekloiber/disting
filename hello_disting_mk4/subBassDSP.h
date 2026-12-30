// Sub voice DSP core: hardware-independent, fixed point, no libm.
// Compiled into the firmware and into tools/subbass_host_test.c.
//
//   X : V/oct pitch (factory-calibrated 24-bit input), 0 V = C4 before Octave
//   Y : envelope CV, 0 V = silent .. 10 V = full (linear; clamped to that range)
//   Z : velocity (knob + jack): knob fully CCW = silent, fully CW = full;
//       applies continuously, like a VCA
//   A : sub, Level 99 = 5 V peak at full envelope and velocity
//   B : the envelope in use, 0..5 V (Y rescaled; not scaled by velocity or Level)
//
// The level follows Y no faster than a 2 ms full-scale rise and a 5 ms
// full-scale fall (a slew limit), so very fast envelopes don't click.
//
// While the envelope is near zero (below 20 mV) the waveform is held at phase
// 0, so when the envelope rises (past 50 mV) it starts from a zero crossing.
//
// Units
//   voltages : volts with 19 fractional bits (1 V = 0x80000), as used by the framework
//   Z        : raw 10-bit ADC counts (0..1023)
//   params   : the algorithm's parameter values, indexed by the enum below

#ifndef SUBBASS_DSP_H
#define SUBBASS_DSP_H

enum {
    kSbShape = 0,   // 0..99   sine -> triangle -> saw -> square
    kSbDrive,       // 0..99   saturation on the sub
    kSbLevel,       // 0..99   sub level, 99 = 5 V peak
    kSbOctave,      // -4..0   octaves relative to Z
    kSbFine,        // -50..50 cents
    kSbQuant,       // 0..1    snap pitch to semitones
    kSbNumParams
};

typedef struct {
    // per-sample state
    unsigned int phase;
    int pitchSmooth;                // X, volts .19
    int zSmooth;                    // ADC counts, 16 fractional bits
    int envIn;                      // Q30, smoothed Y
    int env;                        // Q30, 1 << 30 = full: envIn after the slew limit
    int running;                    // 0 while the envelope is near zero: phase held at 0
    int velTarget, vel;             // Q15; vel slews to velTarget to avoid clicks

    // control-rate state
    unsigned int phaseInc;
    int curSemi, quantPrimed;
    int shapePos;                   // 0 .. 3<<16
    int driveGain, driveMix;        // Q12 gain, Q15 dry/wet
    int levelVolts;                 // .19 volts at full envelope and velocity
} SubBassState;

// pitchIn: current X (volts .19) and zCounts: current Z, used to start the
// smoothers without a glide
void sbInit( SubBassState* s, int pitchIn, int zCounts );

// Call at control rate (every few samples).
void sbControl( SubBassState* s, const signed char* params );

// Call once per sample. pitchIn, envIn: X and Y in volts .19; zCounts: Z ADC.
// ticks: sample periods since the last call, normally 1; if processing ever
// runs late and a sample is missed, the oscillator still advances the right
// amount, so pitch stays correct.
void sbProcess( SubBassState* s, int pitchIn, int envIn, int zCounts, int ticks, int* outA, int* outB );

#endif // SUBBASS_DSP_H
