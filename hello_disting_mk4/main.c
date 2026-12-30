
#include <stdio.h>
#include <stdlib.h>
#include <xc.h>
#include <plib.h>
#include <math.h>

#include "constants.h"
#include "settings.h"
#include "presets.h"

#include "pragma_configs.h"


// The bootloader only jumps to the application (at 0xBD008000) if this word is present.
const int magic __attribute__((address(0xBD008370))) = 0xbadabeef;

// Header required by bootloader b2 (firmware 4.15+), which installs 'disting4.bin'.
// The .bin is a flat flash image starting at the address in word 1; the first two words
// of the file must be { 0xBADABEEF, <start address> }. 0x9D007000 is the start of
// exception_mem in the _for_bootloader linker script (unused below EBASE+0x180), and is
// the same start address used by Expert Sleepers' own b2 bootloader upgrader.
// See tools/hex2disting4bin.py and README.md.
const unsigned int b2Header[2] __attribute__((address(0x9D007000))) = { 0xbadabeef, 0x9D007000 };

int dummy;

volatile unsigned int time = 0;
volatile unsigned int slowTime = 0;
volatile int inL = 0, inR = 0;
volatile int outL = 0, outR = 0;

int A[2] = { 0 }, D[2] = { 0 };
int64_t Br[2] = { 0 }, Er[2] = { 0 };

BYTE currentParameter = 0;
BYTE numParameters = 0;
char parameters[kMaxParameters] = { 0 };
char const* parameterRanges = NULL;
int pot = 0;
int showPot = 0;

BYTE selector = 0;
BYTE actuallyRunningSelector = 0;

BYTE lastEncA = 1;
BYTE preventAutoSave = 0;
BYTE retIsFromSave = 0;
char pendingSave = 0;

BYTE potMIDIOverride = 0;


void handleEncoderTurn( int encB )
{
    if ( numParameters == 0 )
        return;
    
    int p = parameters[currentParameter];
    if ( !encB )
    {
        p -= 1;
        if ( p < parameterMin( currentParameter ) )
            p = parameterMin( currentParameter );
    }
    else
    {
        p += 1;
        if ( p > parameterMax( currentParameter ) )
            p = parameterMax( currentParameter );
    }
    if ( p != parameters[currentParameter] )
    {
        parameters[currentParameter] = p;
        showPot = kTimeToShowPot;
        if ( p >= 0 )
            showValue( p, 0 );
        else
            showValue( -p, 1 );
    }
}

void setParameterRanges( int num, char const* ranges )
{
    if ( retIsFromSave )
    {
        retIsFromSave = 0;
        return;
    }
    
    showPot = 0;
    currentParameter = 0;

    numParameters = num;
    parameterRanges = ranges;

    int i;
    for ( i=0; i<num; ++i )
    {
        parameters[i] = ranges[ 3*i + 2 ];
    }
    for ( ; i<kMaxParameters; ++i )
    {
        parameters[i] = 0;
    }
    
    if ( pendingParameterLoad >= 0 )
    {
        loadParametersFromPreset( pendingParameterLoad );
        pendingParameterLoad = -1;
    }

    if ( !preventAutoSave )
        savePreset( 0 );
    preventAutoSave = 0;
}

void enableRecallAccordingToSetting()
{
    if ( settings.m_enableRecall )
    {
        PORTSetPinsDigitalIn( IOPORT_B, BIT_1 );
        UARTEnable( UART2, UART_ENABLE_FLAGS( UART_PERIPHERAL | UART_RX ) );
    }
    else
    {
        UARTEnable( UART2, UART_DISABLE_FLAGS( UART_PERIPHERAL | UART_RX ) );
        PORTSetPinsDigitalOut( IOPORT_B, BIT_1 );
    }
}

int ProcessMIDIIn( BYTE b )
{
    return 0;
}

int Recall_ProcessMIDI( BYTE b )
{
    return 0;
}

/*
 *
 */
/*
 * The b2 bootloader owns the configuration bits, so the clock settings in
 * pragma_configs.h never reach the chip when this firmware is installed from
 * the SD card: it runs at whatever the bootloader set up (measured ~41.7 MHz,
 * which made everything about 13% slow). So switch to SYS_FREQ (48 MHz)
 * ourselves: the 8 MHz crystal through the PLL if the configuration allows it,
 * else the internal 8 MHz RC oscillator through the PLL.
 *
 * clockReport says what happened; it scrolls after the version at startup.
 */
char clockReport[48];

static void hex8( char* p, unsigned int v )
{
    int i;
    for ( i=0; i<8; ++i )
        p[i] = "0123456789ABCDEF"[ ( v >> ( 28 - 4*i ) ) & 15 ];
    p[8] = 0;
}

static int oscSwitch( int nosc )
{
    int n;
    OSCCONbits.NOSC = nosc;
    OSCCONbits.OSWEN = 1;
    for ( n=0; n<1000000 && OSCCONbits.OSWEN; ++n )
        ;
    return !OSCCONbits.OSWEN;
}

static void setSystemClock( void )
{
    static const unsigned char kIDiv[8] = { 1, 2, 3, 4, 5, 6, 10, 12 };
    static const unsigned char kMul[8] = { 15, 16, 17, 18, 19, 20, 21, 24 };
    static const unsigned short kODiv[8] = { 1, 2, 4, 8, 16, 32, 64, 256 };
    unsigned int devcfg1 = *(volatile unsigned int*)0xBFC00BF8;
    unsigned int devcfg2 = *(volatile unsigned int*)0xBFC00BF4;
    int idiv = kIDiv[ devcfg2 & 7 ];        // fixed by the configuration bits
    int haveCrystal = ( ( devcfg1 >> 8 ) & 3 ) != 3;   // POSCMOD 3 = primary oscillator off
    int m, o, mul = -1, odiv = -1, ok = 0, nosc = 0;
    const char* what;

    // both sources are 8 MHz: 8 MHz / idiv * mul / odiv = 48 MHz  <=>  mul = 6 * idiv * odiv
    for ( m=0; m<8 && mul < 0; ++m )
        for ( o=0; o<8; ++o )
            if ( kMul[m] == 6 * idiv * kODiv[o] ) { mul = m; odiv = o; break; }

    if ( mul >= 0 )
    {
        unsigned int status = __builtin_disable_interrupts();
        SYSKEY = 0;
        SYSKEY = 0xAA996655;
        SYSKEY = 0x556699AA;
        // the PLL can only be changed while not running from it: go to plain RC first
        oscSwitch( 0 );
        OSCCONbits.PLLMULT = mul;
        OSCCONbits.PLLODIV = odiv;
        OSCCONbits.PBDIV = 0;               // peripheral clock = system clock
        nosc = haveCrystal ? 3 : 1;         // 3 = crystal + PLL, 1 = RC + PLL
        ok = oscSwitch( nosc );
        if ( !ok && nosc == 3 )
            ok = oscSwitch( nosc = 1 );     // crystal didn't start: use the RC
        while ( ok && !OSCCONbits.SLOCK )
            ;
        SYSKEY = 0x33333333;
        if ( status & 1 )
            __builtin_enable_interrupts();
        what = !ok ? "clock switch failed" : nosc == 3 ? "crystal 48MHz" : "RC 48MHz - pitch may be off";
    }
    else
        what = "clock unchanged";

    // "<what> C1 xxxxxxxx C2 xxxxxxxx": the bootloader's configuration words
    {
        char* p = clockReport;
        const char* q = what;
        while ( *q ) *p++ = *q++;
        *p++ = ' '; *p++ = 'C'; *p++ = '1'; *p++ = ' '; hex8( p, devcfg1 ); p += 8;
        *p++ = ' '; *p++ = 'C'; *p++ = '2'; *p++ = ' '; hex8( p, devcfg2 ); p += 8;
        *p = 0;
    }
}

int main(int argc, char** argv) {
    UINT spi_con1 = 0, spi_con2 = 0;

    setSystemClock();
    SYSTEMConfig( SYS_FREQ, SYS_CFG_WAIT_STATES | SYS_CFG_PCACHE );
    INTEnableSystemMultiVectoredInt();

    // LED outputs all high
    PORTA = BIT_0 | BIT_1 | BIT_4 | BIT_7 | BIT_8 | BIT_9 | BIT_10;
    // LED outputs all high, SD CS high, PGED1 low
    PORTB = BIT_2 | BIT_3 | BIT_4 | BIT_10 | BIT_13 | BIT_7;
    // test output high
    PORTC = BIT_9;

    // outputs
    PORTSetPinsDigitalOut( IOPORT_A, BIT_0 | BIT_1 | BIT_4 | BIT_7 | BIT_8 | BIT_9 | BIT_10 );
    PORTSetPinsDigitalOut( IOPORT_B, BIT_0 | BIT_1 | BIT_2 | BIT_3 | BIT_4 | BIT_10 | BIT_13 | BIT_7 );
    PORTSetPinsDigitalOut( IOPORT_C, BIT_9 );
    // inputs
    PORTSetPinsDigitalIn( IOPORT_A, BIT_2 | BIT_3 );
    PORTSetPinsDigitalIn( IOPORT_B, BIT_11 | BIT_6 | BIT_5 | BIT_8 | BIT_9 | BIT_14 | BIT_15 );
    PORTSetPinsDigitalIn( IOPORT_C, BIT_0 | BIT_1 | BIT_2 | BIT_4 | BIT_7 | BIT_8 | BIT_6 | BIT_3 | BIT_5 );
    // pot
    ANSELA = 0;
    TRISBSET = BIT_12;
    ANSELB = BIT_12;
    ANSELC = 0;

    // enable the pullups on the encoder & switches
    CNPUC = CNC0_PULLUP_ENABLE | CNC1_PULLUP_ENABLE | CNC2_PULLUP_ENABLE | CNC4_PULLUP_ENABLE;

    // setup PPS for SPI2 lines
    PPSInput( 3, SDI2, RPB6 );
    PPSOutput( 2, RPB5, SDO2 );

    // UART1
    PPSInput( 3, U1RX, RPC3 );
    PPSOutput( 1, RPC5, U1TX );
    UARTConfigure( UART1, 0 );
    UARTSetDataRate( UART1, SYS_FREQ, 31250 );
    UARTEnable( UART1, UART_ENABLE_FLAGS( UART_PERIPHERAL | UART_RX | UART_TX ) );
    ODCCSET = BIT_5;
    
    // UART2
    PPSInput( 2, U2RX, RPB1 );
    UARTConfigure( UART2, UART_INVERT_RECEIVE_POLARITY );
    UARTSetDataRate( UART2, SYS_FREQ, 31250 );
    
    // disable the watchdog timer
    WDTCONCLR = BIT_15;

    // timer 1 for timebase when SPI not running
    INTSetVectorPriority( INT_TIMER_1_VECTOR, INT_PRIORITY_LEVEL_1 );
    INTSetVectorSubPriority( INT_TIMER_1_VECTOR, INT_SUB_PRIORITY_LEVEL_0 );

    PPSOutput(3, RPC6, REFCLKO); //REFCLK0: RPC6 - Out
    PPSInput(2, SDI1, RPB11); //SDI: RPB11 - In
    PPSOutput(2, RPC8, SDO1); //SDO: RPC8 - Out
    PPSOutput(1, RPC7, SS1); //SS: RPC7 - Out

    //Configure Reference Clock Output to 12.288MHz.
    mOSCREFOTRIMSet(REFTRIM);
    OSCREFConfig(OSC_REFOCON_SYSCLK, //SYSCLK clock output used as REFCLKO source
            OSC_REFOCON_OE | OSC_REFOCON_ON, //Enable and turn on the REFCLKO
            REFDIV);

    //Configure SPI in I2S mode with 24-bit stereo audio.
    spi_con1 = SPI_OPEN_MSTEN | //Master mode enable
            SPI_OPEN_SSEN | //Enable slave select function
            SPI_OPEN_CKP_HIGH | //Clock polarity Idle High Active Low
            SPI_OPEN_MODE16 | //Data mode: 24b
            SPI_OPEN_MODE32 | //Data mode: 24b
            SPI_OPEN_MCLKSEL | //Clock selected is reference clock
            SPI_OPEN_FSP_HIGH; //Frame Sync Pulse is active high

    spi_con2 = SPI_OPEN2_IGNROV |
            SPI_OPEN2_IGNTUR |
            SPI_OPEN2_AUDEN | //Enable Audio mode
            SPI_OPEN2_AUDMOD_I2S; //Enable I2S mode

    //Configure and turn on the SPI1 module.
    SpiChnOpenEx(SPI_CHANNEL1, spi_con1, spi_con2, SPI_SRC_DIV);

    startupSequence();

    ConfigureCodec();

    // reconfigure I2C ports
    PORTSetPinsDigitalIn( IOPORT_B, BIT_8 | BIT_9 );
    
    // read the calibration data
    readCalibration();
    
    // read the favourites
    ReadFavouritesFromFlash();
    enableRecallAccordingToSetting();

    // read the stored last selector value
    selector = selectorFromPreset( 0 );

    CloseADC10();   // Ensure the ADC is off before setting the configuration
    SetChanADC10( ADC_CH0_NEG_SAMPLEA_NVREF | ADC_CH0_POS_SAMPLEA_AN12 );
    // OpenADC10() but without the ANA setup
    AD1CSSL = ~(SKIP_SCAN_ALL);
    AD1CON3 = ADC_CONV_CLK_PB | 2; // last number is ADCS
    AD1CON2 = ADC_VREF_AVDD_AVSS | ADC_OFFSET_CAL_DISABLE | ADC_SCAN_OFF | ADC_SAMPLES_PER_INT_1 | ADC_ALT_BUF_OFF | ADC_ALT_INPUT_OFF;
    AD1CON1 = ADC_MODULE_ON | ADC_FORMAT_INTG | ADC_CLK_MANUAL | ADC_AUTO_SAMPLING_ON;
    EnableADC10(); // Enable the ADC

    // set the SAMP bit to start acquisition
    // from here on, this will be done automatically (ADC_AUTO_SAMPLING_ON)
    AcquireADC10();

    // timer 2 for encoder read
    CloseTimer2();
    INTSetVectorPriority( INT_TIMER_2_VECTOR, INT_PRIORITY_LEVEL_1 );
    INTSetVectorSubPriority( INT_TIMER_2_VECTOR, INT_SUB_PRIORITY_LEVEL_0 );

    SpiChnPutC(SPI_CHANNEL1, 0); //Dummy write to start the SPI
    SpiChnPutC(SPI_CHANNEL1, 0); //Dummy write to start the SPI

    //Enable SPI1 interrupt.
    IPC7bits.SPI1IP = 3;
    IPC7bits.SPI1IS = 1;
    IEC1bits.SPI1TXIE = 1;

    for ( ;; )
    {
        showSelectorFirstTime();
        
        // clear any UART overrun error just in case
        U1STACLR = BIT_1;
        U2STACLR = BIT_1;

        potMIDIOverride = 0;
        
        // only A1 exists: anything else stored in a preset or favourite maps to it
        if ( selector >= kNumAlgorithms && selector < 112 )
            selector = 0;
        int sel = selector;
        if ( sel >= 112 )
            sel = settings.m_favourites[ sel - 112 ];
        if ( sel >= kNumAlgorithms )
            sel = 0;
        actuallyRunningSelector = sel;
        
        static algorithm* const algorithms[kNumAlgorithms] = {
/*  0 A1 */         subBass,      // Sub voice
        };
        if ( sel >= sizeof algorithms/sizeof algorithms[0] )
            sel = 0;
        algorithms[sel]();
        
        if ( pendingSave )
            handlePendingSave();
    }

    return (EXIT_SUCCESS);
}

/* SPI1 ISR */
void __ISR(_SPI_1_VECTOR, ipl3soft) SPI1InterruptHandler(void)
{
    int toggleData = !PORTCbits.RC7;
    if ( IFS1bits.SPI1TXIF )
    {
        time += toggleData;

        SPI1BUF = toggleData ? outR : outL;
        IFS1bits.SPI1TXIF = 0;
    }
    if ( IFS1bits.SPI1RXIF )
    {
        int raw = SPI1BUF;
        raw = ( raw << 8 ) >> 8;
        if ( toggleData )
            inR = raw;
        else
            inL = raw;
        IFS1bits.SPI1RXIF = 0;
    }
}

// Timer 2 interrupt handler
void __ISR(_TIMER_2_VECTOR, IPL1SOFT) Timer2Handler(void)
{
    slowTime++;

    // Clear the interrupt flag
    INTClearFlag( INT_T2 );
}
