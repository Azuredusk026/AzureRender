// C++ includes these functions in an immutable view of the wind spectrum.
// GLSL reads the same parameters directly from the FFT push constants.
#ifdef __cplusplus
#define SEA_REAL double
#define SEA_CONSTANT static constexpr
#define SEA_CONST const
#else
#define SEA_REAL float
#define SEA_CONSTANT const
#define SEA_CONST
#define directionalFloor p.transport.w
#define windSpeed p.wind.x
#define windFetch p.wind.z
#define peakEnhancement p.wind.w
#endif

SEA_CONSTANT SEA_REAL peakFactor = 22.;
SEA_CONSTANT SEA_REAL swellPeakRatio = .78;
#undef SEA_CONSTANT

SEA_REAL directional(SEA_REAL angle, SEA_REAL ratio, SEA_REAL speed,
                     SEA_REAL peak, SEA_REAL swell) SEA_CONST {
    SEA_REAL s = ratio < 1. ? 6.97 * pow(ratio, 4.06)
        : 9.77 * pow(ratio, -2.33 - 1.45 * (speed * peak / g - 1.17));
    s = clamp(max(s, directionalFloor) + 12. * swell, 1., 80.);
    SEA_REAL cosine = abs(cos(angle * .5));
    return .5 * sqrt((s + .25) / pi) * pow(cosine, 2. * s);
}

SEA_REAL density(SEA_REAL omega, SEA_REAL peak, SEA_REAL heading,
                 SEA_REAL theta, SEA_REAL swell) SEA_CONST {
    SEA_REAL ratio = omega / peak, sigma = ratio < 1. ? .07 : .09;
    SEA_REAL peakWeight = exp(-.5 * pow((ratio - 1.) / sigma, 2.));
    SEA_REAL alpha = .076 * pow(g * windFetch / (windSpeed * windSpeed), -.22);
    SEA_REAL j = alpha * g * g * pow(omega, -5.)
        * exp(-1.25 * pow(1. / ratio, 4.)) * pow(peakEnhancement, peakWeight);
    return j * directional(theta - heading, ratio, windSpeed, peak, swell);
}

#ifndef __cplusplus
#undef peakEnhancement
#undef windFetch
#undef windSpeed
#undef directionalFloor
#endif
#undef SEA_CONST
#undef SEA_REAL
