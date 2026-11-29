#ifndef rosic_EllipticQuarterBandFilter_h
#define rosic_EllipticQuarterBandFilter_h

#include <string.h> // for memmove

// rosic-indcludes:
#include "GlobalDefinitions.h"

namespace rosic {

/**

This is an elliptic subband filter of 12th order using a Direct Form II implementation structure.

preenFM3 note: it ships with two coefficient sets, selected via setBand():
  - QUARTER : 0.226 x Nyquist, designed for the 4x oversampled path.
  - HALF    : 0.452 x Nyquist, designed for the 2x oversampled path so its
              absolute cutoff matches QUARTER (~21.8 kHz at 47.9 kHz base rate).
At 1x (no oversampling) the filter is bypassed by Open303::getSample().

*/

class EllipticQuarterBandFilter {

public:
    enum Band {
        QUARTER = 0, // for 4x oversampling
        HALF         // for 2x oversampling
    };

    //---------------------------------------------------------------------------------------------
    // construction/destruction:

    /** Constructor. */
    EllipticQuarterBandFilter();

    //---------------------------------------------------------------------------------------------
    // parameter settings:

    /** Resets the filter state. */
    void reset();

    /** Selects the coefficient set (QUARTER for 4x, HALF for 2x). Resets the state. */
    void setBand(Band newBand);

    //---------------------------------------------------------------------------------------------
    // audio processing:

    /** Calculates a single filtered output-sample. */
    INLINE double getSample(double in);

    //=============================================================================================

protected:
    // state buffer:
    double w[12];

    // active coefficient set (a01..a12 in a[0..11], b00..b12 in b[0..12]):
    const double* a;
    const double* b;
};

//-----------------------------------------------------------------------------------------------
// inlined functions:

INLINE double EllipticQuarterBandFilter::getSample(double in) {
    const double a01 = a[0], a02 = a[1], a03 = a[2], a04 = a[3];
    const double a05 = a[4], a06 = a[5], a07 = a[6], a08 = a[7];
    const double a09 = a[8], a10 = a[9], a11 = a[10], a12 = a[11];

    const double b00 = b[0], b01 = b[1], b02 = b[2], b03 = b[3];
    const double b04 = b[4], b05 = b[5], b06 = b[6], b07 = b[7];
    const double b08 = b[8], b09 = b[9], b10 = b[10], b11 = b[11];
    const double b12 = b[12];

    // calculate intermediate and output sample via direct form II - the parentheses facilitate
    // out-of-order execution of the independent additions (for performance optimization):
    double tmp = (in + TINY) - ((a01 * w[0] + a02 * w[1]) + (a03 * w[2] + a04 * w[3])) -
                 ((a05 * w[4] + a06 * w[5]) + (a07 * w[6] + a08 * w[7])) - ((a09 * w[8] + a10 * w[9]) + (a11 * w[10] + a12 * w[11]));

    double y = b00 * tmp + ((b01 * w[0] + b02 * w[1]) + (b03 * w[2] + b04 * w[3])) +
               ((b05 * w[4] + b06 * w[5]) + (b07 * w[6] + b08 * w[7])) + ((b09 * w[8] + b10 * w[9]) + (b11 * w[10] + b12 * w[11]));

    // update state variables:
    memmove(&w[1], &w[0], 11 * sizeof(double));
    w[0] = tmp;

    return y;
}

} // end namespace rosic

#endif // rosic_EllipticQuarterBandFilter_h
