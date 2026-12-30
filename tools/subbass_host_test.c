/*
 * Host-side test for the Sub voice DSP core (hello_disting_mk4/subBassDSP.c).
 * Build and run from the repository root:
 *
 *   cc -O1 -fsigned-char -Wall -Wextra -fsanitize=undefined -fno-sanitize-recover
 *      -Ihello_disting_mk4 tools/subbass_host_test.c hello_disting_mk4/subBassDSP.c -lm
 *      -o /tmp/subbass_test && /tmp/subbass_test
 *
 * It drives sbProcess/sbControl exactly as the firmware does (75 kHz, control
 * update every 16 samples) with synthetic pitch (X), envelope (Y) and Z signals.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "subBassDSP.h"

#define FS 75000
#define VOLT (1 << 19)
#define CONTROL_INTERVAL 16

// firmware defaults
static const signed char kDefaults[kSbNumParams] = {
    [kSbShape] = 0, [kSbDrive] = 0, [kSbLevel] = 50, [kSbOctave] = -2,
    [kSbFine] = 0, [kSbQuant] = 1,
};

// Z counts for velocity: fully CCW = 0, fully CW = 1023
#define Z_MIN 0
#define Z_MAX 1023

static int failures = 0;

static void check( int ok, const char* what, double got, double lo, double hi )
{
    printf( "%-4s %-56s %10.3f   (expect %.3f .. %.3f)\n", ok ? "ok" : "FAIL", what, got, lo, hi );
    if ( !ok ) failures++;
}
#define CHECK_RANGE( what, got, lo, hi ) check( (got) >= (lo) && (got) <= (hi), what, got, lo, hi )

// a run: pitch on X, and up to 6 points of (ms, envelope V on Y, Z counts).
// Y steps to each point's value at its time, or with ramp set moves linearly
// between points; after the last point it stays put.
typedef struct {
    int n, ramp;
    double atMs[6], envV[6];
    int velZ[6];
    double pitchV;
    signed char p[kSbNumParams];
} Run;

#define MAX_SAMPLES ( FS * 2 )
static int traceA[MAX_SAMPLES], traceB[MAX_SAMPLES], traceEnv[MAX_SAMPLES];
static double traceY[MAX_SAMPLES];
static unsigned int tracePhase[MAX_SAMPLES];        // phase used for sample i

// when > 0, simulate the firmware falling behind: after every lateEvery calls,
// two samples are missed (the output holds) and the next call gets ticks = 3
static int lateEvery = 0;

static int run( const Run* r, double seconds )
{
    int calls = 0, skip = 0, held[2] = { 0, 0 }, ticks = 1;
    SubBassState s;
    int pitch = (int)lrint( r->pitchV * VOLT );
    sbInit( &s, pitch, r->velZ[0] );
    sbControl( &s, r->p );
    int n = (int)( seconds * FS ), countdown = CONTROL_INTERVAL, i, k;
    for ( i=0; i<n; ++i )
    {
        double ms = i * 1000.0 / FS, y = 0;
        int z = 0;
        for ( k=0; k<r->n; ++k )
            if ( ms >= r->atMs[k] )
            {
                y = r->envV[k]; z = r->velZ[k];
                if ( r->ramp && k + 1 < r->n )
                    y += ( r->envV[k+1] - r->envV[k] ) * ( ms - r->atMs[k] ) / ( r->atMs[k+1] - r->atMs[k] );
            }
        int a, b;
        tracePhase[i] = s.phase;
        if ( skip > 0 )
        {
            skip--; a = held[0]; b = held[1];
            traceA[i] = a; traceB[i] = b; traceEnv[i] = s.env; traceY[i] = y;
            continue;
        }
        sbProcess( &s, pitch, (int)lrint( y * VOLT ), z, ticks, &a, &b );
        held[0] = a; held[1] = b; ticks = 1;
        if ( lateEvery && ++calls % lateEvery == 0 ) { skip = 2; ticks = 3; }
        if ( --countdown == 0 ) { countdown = CONTROL_INTERVAL; sbControl( &s, r->p ); }
        traceA[i] = a; traceB[i] = b; traceEnv[i] = s.env; traceY[i] = y;
    }
    return n;
}

static int idx( double ms ) { return (int)( ms * FS / 1000 ); }

// peak |A| in volts over [fromMs, toMs)
static double peakA( double fromMs, double toMs )
{
    int i; double m = 0;
    for ( i=idx( fromMs ); i<idx( toMs ); ++i ) if ( fabs( (double)traceA[i] ) > m ) m = fabs( (double)traceA[i] );
    return m / VOLT;
}

// frequency of A from rising zero crossings over [fromMs, toMs)
static double freqA( double fromMs, double toMs )
{
    int i, c = 0, first = -1, last = -1;
    for ( i=idx( fromMs ) + 1; i<idx( toMs ); ++i )
        if ( traceA[i-1] < 0 && traceA[i] >= 0 ) { c++; if ( first < 0 ) first = i; last = i; }
    return c > 1 ? ( c - 1 ) * (double)FS / ( last - first ) : 0;
}

static double envAt( double ms ) { return traceEnv[idx( ms )] / (double)( 1 << 30 ); }
static double bAt( double ms ) { return traceB[idx( ms )] / (double)VOLT; }

// silent until 10 ms, then the envelope steps to envV
static Run envRun( double envV, int velZ )
{
    Run r;
    memset( &r, 0, sizeof r );
    r.n = 2;
    r.atMs[0] = 0;  r.envV[0] = 0;    r.velZ[0] = velZ;
    r.atMs[1] = 10; r.envV[1] = envV; r.velZ[1] = velZ;
    r.pitchV = 0;
    memcpy( r.p, kDefaults, sizeof r.p );
    r.p[kSbLevel] = 99;
    return r;
}

// first sample index where A (or the phase) starts moving at/after fromMs
static int firstRunning( double fromMs, int n )
{
    int i;
    for ( i=idx( fromMs ); i<n - 1; ++i ) if ( tracePhase[i + 1] != tracePhase[i] ) return i;
    return -1;
}

static double noteHz( double semisFromC4 ) { return 261.6255653 * pow( 2, semisFromC4 / 12 ); }

int main( void )
{
    Run r; int n;

    printf( "-- pitch on X (envelope full, full velocity) --\n" );
    r = envRun( 10, Z_MAX );
    n = run( &r, 1.0 );
    CHECK_RANGE( "0 V, Octave -2 -> C2 (65.41 Hz)", freqA( 200, 1000 ), 65.2, 65.6 );
    r.pitchV = 1.0;
    n = run( &r, 1.0 );
    CHECK_RANGE( "1 V -> C3 (130.81 Hz)", freqA( 200, 1000 ), 130.4, 131.2 );
    r.pitchV = 1.03 / 12; r.p[kSbQuant] = 1;
    n = run( &r, 1.0 );
    CHECK_RANGE( "Quant on: +1.03 st snaps to C#2", freqA( 200, 1000 ), noteHz( -23 ) - 0.2, noteHz( -23 ) + 0.2 );
    r.pitchV = 0.469 / 12; r.p[kSbQuant] = 0;
    n = run( &r, 1.0 );
    CHECK_RANGE( "Quant off: +0.469 st", freqA( 200, 1000 ), noteHz( -23.531 ) - 0.1, noteHz( -23.531 ) + 0.1 );
    r = envRun( 10, Z_MAX ); r.p[kSbFine] = 50;
    n = run( &r, 1.0 );
    CHECK_RANGE( "Fine +50 cents", freqA( 200, 1000 ), noteHz( -23.5 ) - 0.2, noteHz( -23.5 ) + 0.2 );

    // the firmware missing 2 samples in every 16: ticks keeps the pitch right
    r = envRun( 10, Z_MAX ); r.p[kSbOctave] = -1;
    lateEvery = 14;
    n = run( &r, 1.0 );
    lateEvery = 0;
    CHECK_RANGE( "Missing 2 of every 16 samples: 0 V, Octave -1 still C3 (130.81 Hz)", freqA( 200, 1000 ), 130.6, 131.0 );

    printf( "-- envelope on Y (0..10 V, Level 99) --\n" );
    r = envRun( 0, Z_MAX );
    n = run( &r, 0.5 );
    CHECK_RANGE( "Y at 0 V: A silent", peakA( 0, 500 ), 0, 0 );
    CHECK_RANGE( "Y at 0 V: B at 0 V", bAt( 400 ), 0, 0 );
    r = envRun( -5, Z_MAX );
    n = run( &r, 0.5 );
    CHECK_RANGE( "Y at -5 V: A silent", peakA( 0, 500 ), 0, 0 );
    r = envRun( 10, Z_MAX );
    n = run( &r, 0.5 );
    CHECK_RANGE( "Y at 10 V: A peak 5 V", peakA( 200, 500 ), 4.95, 5.05 );
    CHECK_RANGE( "Y at 10 V: B 5 V", bAt( 400 ), 4.99, 5.0 );
    r = envRun( 5, Z_MAX );
    n = run( &r, 0.5 );
    CHECK_RANGE( "Y at 5 V: A peak 2.5 V", peakA( 200, 500 ), 2.45, 2.55 );
    CHECK_RANGE( "Y at 5 V: B 2.5 V", bAt( 400 ), 2.49, 2.51 );
    r = envRun( 2, Z_MAX );
    n = run( &r, 0.5 );
    CHECK_RANGE( "Y at 2 V: A peak 1 V (linear)", peakA( 200, 500 ), 0.98, 1.02 );
    r = envRun( 12, Z_MAX );
    n = run( &r, 0.5 );
    CHECK_RANGE( "Y at 12 V: clamped to full (A 5 V)", peakA( 200, 500 ), 4.95, 5.05 );
    CHECK_RANGE( "Y at 12 V: B 5 V", bAt( 400 ), 4.99, 5.0 );

    // an instant step to 10 V and back: ramped over the minimum 2 ms rise / 5 ms fall
    r = envRun( 10, Z_MAX ); r.n = 3; r.atMs[2] = 200; r.envV[2] = 0; r.velZ[2] = Z_MAX;
    n = run( &r, 0.4 );
    CHECK_RANGE( "Step up: halfway after 1 ms", envAt( 11 ), 0.45, 0.55 );
    CHECK_RANGE( "Step up: full by 2.2 ms", envAt( 12.2 ), 0.999, 1.0 );
    CHECK_RANGE( "Step down: halfway after 2.5 ms", envAt( 202.5 ), 0.45, 0.55 );
    CHECK_RANGE( "Step down: silent by 5.3 ms", envAt( 205.3 ), 0, 0.001 );
    {
        // the sine alone moves up to ~0.03 V per sample at 65 Hz, 5 V; an unlimited
        // step would jump by up to 5 V
        int i, up = 0, down = 0;
        for ( i=idx( 9 ); i<idx( 20 ); ++i ) { int d = abs( traceA[i] - traceA[i-1] ); if ( d > up ) up = d; }
        for ( i=idx( 199 ); i<idx( 210 ); ++i ) { int d = abs( traceA[i] - traceA[i-1] ); if ( d > down ) down = d; }
        CHECK_RANGE( "Instant attack: largest step in A (V)", up / (double)VOLT, 0, 0.07 );
        CHECK_RANGE( "Instant release: largest step in A (V)", down / (double)VOLT, 0, 0.07 );
    }
    // a slower envelope (10 ms rise) is not slowed
    memset( &r, 0, sizeof r ); memcpy( r.p, kDefaults, sizeof r.p ); r.p[kSbLevel] = 99;
    r.ramp = 1; r.n = 3;
    r.atMs[0] = 0;  r.envV[0] = 0;  r.velZ[0] = Z_MAX;
    r.atMs[1] = 10; r.envV[1] = 0;  r.velZ[1] = Z_MAX;
    r.atMs[2] = 20; r.envV[2] = 10; r.velZ[2] = Z_MAX;
    n = run( &r, 0.1 );
    CHECK_RANGE( "10 ms rise: followed as is (level at 5 ms)", envAt( 15 ), 0.48, 0.51 );

    // ramp 0 -> 10 V over 100 ms and back down: level follows Y
    memset( &r, 0, sizeof r ); memcpy( r.p, kDefaults, sizeof r.p ); r.p[kSbLevel] = 99;
    r.ramp = 1; r.n = 4;
    r.atMs[0] = 0;   r.envV[0] = 0;  r.velZ[0] = Z_MAX;
    r.atMs[1] = 10;  r.envV[1] = 0;  r.velZ[1] = Z_MAX;
    r.atMs[2] = 110; r.envV[2] = 10; r.velZ[2] = Z_MAX;
    r.atMs[3] = 210; r.envV[3] = 0;  r.velZ[3] = Z_MAX;
    n = run( &r, 0.3 );
    {
        int i; double worst = 0;
        for ( i=idx( 10 ); i<idx( 220 ); ++i )
        {
            double want = traceY[i] / 10, d = fabs( traceEnv[i] / (double)( 1 << 30 ) - want );
            if ( d > worst ) worst = d;
        }
        CHECK_RANGE( "Ramp up and down: envelope tracks Y (worst error, % of full)", worst * 100, 0, 0.2 );
        CHECK_RANGE( "Ramp: B at the top is 5 V", bAt( 110 ), 4.95, 5.0 );
        CHECK_RANGE( "Ramp: B halfway down is 2.5 V", bAt( 160 ), 2.45, 2.55 );
    }

    printf( "-- velocity from Z (Level 99, envelope full) --\n" );
    r = envRun( 10, Z_MAX );
    n = run( &r, 0.5 );
    CHECK_RANGE( "Z fully CW: A peak 5 V", peakA( 200, 500 ), 4.95, 5.05 );
    r = envRun( 10, Z_MIN );
    n = run( &r, 0.5 );
    CHECK_RANGE( "Z fully CCW: A silent", peakA( 200, 500 ), 0, 0.001 );
    CHECK_RANGE( "Z fully CCW: B still 5 V (envelope only)", bAt( 400 ), 4.99, 5.0 );
    r = envRun( 10, 511 );
    n = run( &r, 0.5 );
    CHECK_RANGE( "Z at mid-scale: A about 2.5 V", peakA( 200, 500 ), 2.4, 2.6 );
    r = envRun( 10, 5 );
    n = run( &r, 0.5 );
    CHECK_RANGE( "Z within the bottom dead zone (5 counts): silent", peakA( 200, 500 ), 0, 0.001 );
    r = envRun( 5, 511 );
    n = run( &r, 0.5 );
    CHECK_RANGE( "Y 5 V and Z mid-scale multiply: A about 1.25 V", peakA( 200, 500 ), 1.2, 1.3 );

    // continuous: turning the knob mid-note changes the level
    r = envRun( 10, 204 ); r.n = 3; r.atMs[2] = 200; r.envV[2] = 10; r.velZ[2] = Z_MAX;
    n = run( &r, 0.5 );
    CHECK_RANGE( "Continuous: before the change (~1 V)", peakA( 100, 190 ), 0.9, 1.1 );
    CHECK_RANGE( "Continuous: after Z goes to full mid-note (5 V)", peakA( 300, 500 ), 4.95, 5.05 );
    {
        int i, worst = 0;
        for ( i=idx( 199 ); i<idx( 220 ); ++i ) { int d = abs( traceA[i] - traceA[i-1] ); if ( d > worst ) worst = d; }
        CHECK_RANGE( "Continuous: change is smoothed (largest step, V)", worst / (double)VOLT, 0, 0.06 );
    }

    printf( "-- zero-crossing start --\n" );
    {
        static int noteA[FS / 20];
        int len = FS / 20, i, maxDiff = 0, g0, g1;
        unsigned int inc;

        r = envRun( 10, Z_MAX );
        n = run( &r, 0.2 );
        CHECK_RANGE( "Before the envelope rises: phase held at 0", (double)tracePhase[idx( 9 )], 0, 0 );
        g0 = firstRunning( 0, n );
        CHECK_RANGE( "Oscillator starts within 0.1 ms of the envelope rising (ms)", g0 * 1000.0 / FS - 10, 0, 0.1 );
        CHECK_RANGE( "First running sample is a zero crossing (V)", traceA[g0] / (double)VOLT, 0, 0 );
        memcpy( noteA, &traceA[g0], sizeof noteA );
        r.atMs[1] = 13.37;
        n = run( &r, 0.2 );
        g1 = firstRunning( 0, n );
        for ( i=0; i<len; ++i ) { int d = abs( traceA[g1 + i] - noteA[i] ); if ( d > maxDiff ) maxDiff = d; }
        CHECK_RANGE( "Notes started at different times are identical (max diff, V)", maxDiff / (double)VOLT, 0, 0 );

        // a second note after the envelope returned to 0: restarts at phase 0
        r = envRun( 10, Z_MAX ); r.n = 4;
        r.atMs[2] = 100; r.envV[2] = 0; r.velZ[2] = Z_MAX;
        r.atMs[3] = 200.37; r.envV[3] = 10; r.velZ[3] = Z_MAX;
        n = run( &r, 0.4 );
        CHECK_RANGE( "Between notes: phase held at 0", (double)tracePhase[idx( 190 )], 0, 0 );
        g1 = firstRunning( 150, n );
        CHECK_RANGE( "Second note's first sample is a zero crossing (V)", traceA[g1] / (double)VOLT, 0, 0 );

        // a dip that stays above 20 mV: keeps running, no restart
        r = envRun( 10, Z_MAX ); r.n = 4;
        r.atMs[2] = 100; r.envV[2] = 0.1; r.velZ[2] = Z_MAX;
        r.atMs[3] = 150; r.envV[3] = 10; r.velZ[3] = Z_MAX;
        n = run( &r, 0.3 );
        inc = tracePhase[idx( 50 ) + 1] - tracePhase[idx( 50 )];
        {
            int resets = 0;
            for ( i=idx( 90 ); i<idx( 200 ); ++i ) if ( tracePhase[i + 1] - tracePhase[i] != inc ) resets++;
            CHECK_RANGE( "Dip to 0.1 V: oscillator keeps running (discontinuities)", resets, 0, 0 );
        }

        // hysteresis: from silence, 30 mV (between 20 and 50 mV) does not start it
        r = envRun( 0.03, Z_MAX );
        n = run( &r, 0.2 );
        CHECK_RANGE( "From silence, 30 mV: phase stays held", (double)tracePhase[idx( 190 )], 0, 0 );
        // ...but once running, falling to 30 mV keeps it running
        r = envRun( 10, Z_MAX ); r.n = 3; r.atMs[2] = 100; r.envV[2] = 0.03; r.velZ[2] = Z_MAX;
        n = run( &r, 0.3 );
        CHECK_RANGE( "Running, then 30 mV: keeps running", (double)( tracePhase[idx( 250 ) + 1] - tracePhase[idx( 250 )] ), inc, inc );
    }

    printf( "-- shape, drive, level --\n" );
    int shapes[4] = { 0, 33, 66, 99 }, k;
    for ( k=0; k<4; ++k )
    {
        char label[64];
        r = envRun( 10, Z_MAX ); r.p[kSbShape] = shapes[k];
        n = run( &r, 1.0 );
        snprintf( label, sizeof label, "Shape %d: pitch unchanged", shapes[k] );
        CHECK_RANGE( label, freqA( 200, 1000 ), 65.0, 65.8 );
    }
    r = envRun( 10, Z_MAX ); r.p[kSbDrive] = 99;
    n = run( &r, 0.5 );
    CHECK_RANGE( "Drive 99: peak stays <= 5 V", peakA( 200, 500 ), 4.5, 5.05 );
    r = envRun( 10, Z_MAX ); r.p[kSbLevel] = 50;
    n = run( &r, 0.5 );
    CHECK_RANGE( "Level 50: about 2.5 V", peakA( 200, 500 ), 2.45, 2.55 );
    r.p[kSbLevel] = 0;
    n = run( &r, 0.5 );
    CHECK_RANGE( "Level 0: silent", peakA( 200, 500 ), 0, 0 );
    (void)n;

    printf( "%s\n", failures ? "SOME CHECKS FAILED" : "all checks passed" );
    return failures ? 1 : 0;
}
