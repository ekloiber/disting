// A1: Sub voice
//
//   X : V/oct pitch, 0 V = C4 before Octave (factory-calibrated input)
//   Y : envelope CV, 0 V = silent .. 10 V = full (linear)
//   Z : velocity, knob + jack: knob fully CCW = silent, fully CW = full
//   A : sub (Level 99 = 5 V peak at full envelope and velocity)
//   B : the envelope in use, 0..5 V
//
// The sub's level follows the envelope on Y directly; there is no internal
// envelope. Near 0 V the waveform waits at a zero crossing.
//
// The DSP itself is in subBassDSP.c; this file connects it to the framework
// (calibrated I/O, parameters, display, menu).

#include <stdio.h>
#include <stdlib.h>
#include <xc.h>
#include <plib.h>

#include "constants.h"
#include "subBassDSP.h"

#define CONTROL_INTERVAL    16      // samples between control-rate updates (~4.7 kHz)

void subBass()
{
    // Display order is set by the enum in subBassDSP.h; entries here are
    // placed by name, so reordering the enum needs no change below.
    static char const * const paramNames[kSbNumParams] = {
        [kSbShape]   = "Shape",
        [kSbDrive]   = "Drive",
        [kSbLevel]   = "Level",
        [kSbOctave]  = "Octave",
        [kSbFine]    = "Fine",
        [kSbQuant]   = "Quant",
    };

    // min, max, default
    static const char ranges[ 3 * kSbNumParams ] = {
        [3*kSbShape]   =   0, 99,  0,
        [3*kSbDrive]   =   0, 99,  0,
        [3*kSbLevel]   =   0, 99, 50,
        [3*kSbOctave]  =  -4,  0, -2,
        [3*kSbFine]    = -50, 50,  0,
        [3*kSbQuant]   =   0,  1,  1,
    };
    setParameterRanges( kSbNumParams, ranges );

    static SubBassState st;
    sbInit( &st, ( ( inL - A[0] ) * Br[0] ) >> 24, pot );
    sbControl( &st, (const signed char*)parameters );

    int controlCountdown = CONTROL_INTERVAL;

    DECLARATIONS();

    while ( 1 )
    {
        IDLE();

        // calibrated inputs, volts .19: X = pitch, Y = envelope
        int vX = ( ( inL - A[0] ) * Br[0] ) >> 24;
        int vY = ( ( inR - A[1] ) * Br[1] ) >> 24;

        int oA, oB;
        int ticks = (int)( thisTime - lastTime );     // 1 unless the last pass ran late
        sbProcess( &st, vX, vY, pot, ticks, &oA, &oB );

        int cA = ( ( oA - D[0] ) * Er[0] ) >> 24;
        int cB = ( ( oB - D[1] ) * Er[1] ) >> 24;
        CLAMP( cA );
        CLAMP( cB );
        outL = cA;
        outR = cB;

        if ( --controlCountdown == 0 )
        {
            controlCountdown = CONTROL_INTERVAL;
            sbControl( &st, (const signed char*)parameters );
        }

        SHOW_POT_HANDLING_PARAM_NAME()

        LOOP_END();
    }
}
