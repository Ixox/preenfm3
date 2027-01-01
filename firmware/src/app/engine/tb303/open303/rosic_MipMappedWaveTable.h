#ifndef rosic_MipMappedWaveTable_h
#define rosic_MipMappedWaveTable_h

// rosic-includes:
#include "GlobalDefinitions.h"
#include "rosic_FunctionTemplates.h"
#ifndef TB303_STATIC_TABLES
#include "rosic_FourierTransformerRadix2.h"
#endif

namespace rosic {

/**

This is a class for generating and storing a single-cycle-waveform in a lookup-table and
retrieving values form it at arbitrary positions by means of interpolation.

preenFM3 note: when TB303_STATIC_TABLES is defined the class no longer generates or owns the
tables. It instead points at shared, band-limited `const float` tables stored in flash (one
copy for all engine instances). The FFT/mipmap generator code is then compiled out; only the
host-side table generator (built without this macro) runs it.

*/

class MipMappedWaveTable {

    // Oscillator and SuperOscillator classes need access to certain protected member-variables
    // (namely the tableLength and related quantities), so we declare them as friend-classes:
    friend class Oscillator;
    friend class BlendOscillator;
    friend class SuperOscillator;

public:
    static const int tableLength = 2048;
    // Length of the lookup-table. The actual length of the allocated memory is 4 samples longer,
    // to store additional samples for the interpolator (which are the same values as at the
    // beginning of the buffer) */

    static const int numTables = 12;
    // The Oscillator class uses a one table-per-octave multisampling to avoid aliasing. Each
    // successive table contains one half of the spectrum of the previous one.

    // preenFM3: tables in flash. Table 0 is only for notes that table 1 can play, 10 and 11 are
    // empty. From table 4, the length is halved with the spectrum.
    static const int firstStaticTable = 1;
    static const int lastStaticTable = 9;
    static int staticTableShift(int tableIndex) {
        return tableIndex > 3 ? tableIndex - 3 : 0;
    }

    enum waveforms { SILENCE = 0, SINE, TRIANGLE, SQUARE, SAW, SQUARE303, SAW303 };

    //---------------------------------------------------------------------------------------------
    // construction/destruction:

#ifdef TB303_STATIC_TABLES
    MipMappedWaveTable()
        : tableSet(nullptr), symmetry(0.5), waveform(0), sampleRate(44100.0), tanhShaperFactor(dB2amp(36.9)), tanhShaperOffset(4.37),
          squarePhaseShift(180.0) {
    }
    ~MipMappedWaveTable() {
    }
#else
    MipMappedWaveTable();
    ~MipMappedWaveTable();
#endif

    //---------------------------------------------------------------------------------------------
    // parameter settings:

#ifdef TB303_STATIC_TABLES
    /** Points this table at a shared, const, band-limited table set living in flash. */
    void setTableSet(const float* t) {
        tableSet = t;
    }

    // Generation and re-shaping are no-ops with static tables.
    void setWaveform(int /*newWaveform*/) {
    }
    void setWaveform(double* /*newWaveform*/, int /*lengthInSamples*/) {
    }
    void setSymmetry(double /*newSymmetry*/) {
    }
    void setTanhShaperDriveFor303Square(double /*newDrive*/) {
    }
    void setTanhShaperOffsetFor303Square(double /*newOffset*/) {
    }
    void set303SquarePhaseShift(double /*newShift*/) {
    }
#else
    /** Selects a waveform from the set of built-in wavforms. The object generates the
    prototype-waveform by some algorithmic rules and renders various bandlimited version of it via
    FFT/iFFT. */
    void setWaveform(int newWaveform);

    /** Overloaded function to set the waveform form outside this class. */
    void setWaveform(double* newWaveform, int lengthInSamples);

    /** Sets the time symmetry between the first and second half-wave (as value between 0...1). */
    void setSymmetry(double newSymmetry);

    void setTanhShaperDriveFor303Square(double newDrive) {
        tanhShaperFactor = dB2amp(newDrive);
        fillWithSquare303();
    }
    void setTanhShaperOffsetFor303Square(double newOffset) {
        tanhShaperOffset = newOffset;
        fillWithSquare303();
    }
    void set303SquarePhaseShift(double newShift) {
        squarePhaseShift = newShift;
        fillWithSquare303();
    }

    /** Returns a pointer to the first table (generator access, double precision). */
    const double* rawTableSet() const {
        return &tableSet[0][0];
    }
#endif

    //---------------------------------------------------------------------------------------------
    // inquiry:

    double getTanhShaperDriveFor303Square() const {
        return amp2dB(tanhShaperFactor);
    }
    double getTanhShaperOffsetFor303Square() const {
        return tanhShaperOffset;
    }
    double get303SquarePhaseShift() const {
        return squarePhaseShift;
    }

    //---------------------------------------------------------------------------------------------
    // audio processing:

#ifdef TB303_STATIC_TABLES
    /** Returns the value at position 'phaseIndex' (0 to tableLength) of table 'tableIndex' with
    linear interpolation. */
    INLINE float getValueLinear(float phaseIndex, int tableIndex) {
        // Start of the tables 1 to 9: each one has one more sample, for the interpolation.
        static const unsigned short starts[] = {0, 2049, 4098, 6147, 7172, 7685, 7942, 8071, 8136};
        static const float scales[] = {1.0f, 1.0f, 1.0f, 0.5f, 0.25f, 0.125f, 0.0625f, 0.03125f, 0.015625f};
        int n = tableIndex - firstStaticTable;
        if (n < 0) {
            n = 0;
        } else if (n > lastStaticTable - firstStaticTable) {
            n = lastStaticTable - firstStaticTable;
        }
        const float position = phaseIndex * scales[n];
        const int integerPart = (int)position;
        const float fractionalPart = position - (float)integerPart;
        const float* samples = tableSet + starts[n] + integerPart;
        return (1.0f - fractionalPart) * samples[0] + fractionalPart * samples[1];
    }
#else
    /** Returns the value at position 'integerPart+fractionalPart' of table 'tableIndex' with
    linear interpolation. */
    INLINE float getValueLinear(int integerPart, float fractionalPart, int tableIndex) {
        // ensure, that the table index is in the valid range:
        if (tableIndex <= 0)
            tableIndex = 0;
        else if (tableIndex > numTables)
            tableIndex = 11;

        return (1.0f - fractionalPart) * (float)tableSet[tableIndex][integerPart]
             +          fractionalPart  * (float)tableSet[tableIndex][integerPart + 1];
    }

    /** Returns the value at position 'phaseIndex' of table 'tableIndex' with linear
    interpolation. */
    INLINE float getValueLinear(float phaseIndex, int tableIndex) {
        // calculate integer and fractional part of the phaseIndex:
        int   intIndex = floorInt(phaseIndex);
        float frac     = phaseIndex - (float)intIndex;
        return getValueLinear(intIndex, frac, tableIndex);
    }
#endif

protected:
#ifndef TB303_STATIC_TABLES
    // functions to fill table with the built-in waveforms:
    void fillWithSine();
    void fillWithTriangle();
    void fillWithSquare();
    void fillWithSaw();
    void fillWithSquare303();
    void fillWithSaw303();
    void fillWithPeak();
    void fillWithMoogSaw();

    void initPrototypeTable();
    void initTableSet();
    void removeDC();
    void normalize();
    void reverseTime();
    void renderWaveform();
    void generateMipMap();

    double prototypeTable[tableLength];
    double tableSet[numTables][tableLength + 4];
    // embedded objects:
    FourierTransformerRadix2 fourierTransformer;
#else
    const float* tableSet; // one table after the other
#endif

    double symmetry;   // symmetry between 1st and 2nd half-wave
    int waveform;      // index of the currently chosen native waveform
    double sampleRate; // the sampleRate

    // internal parameters:
    double tanhShaperFactor, tanhShaperOffset, squarePhaseShift;
};

} // end namespace rosic

#endif // rosic_MipMappedWaveTable_h
