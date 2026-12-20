// The precise sum and the ordinary expression have different floating-point contracts.
// Keep the input order and the specialization branch at the original call site.
// Pass local variables only. Replacement updates both the sum and the stored contribution.
#if defined(AZURE_COMPUTED_MATERIAL_VIEW) && !defined(AZURE_OPAQUE_SNAPSHOT)
#include "beauty_composition.glsl"
#define AZURE_VIEW_SUM(outputValue, a, b, c, d, e, f, g, h) \
    { \
        if (azureOrdinaryOpaque) { \
            outputValue = azureBeautySum(a, b, c, d, e, f, g, h); \
        } else { \
            outputValue = a + b + c + d + e + f + g + h; \
        } \
    }
#define AZURE_VIEW_REPLACE(total, previous, value) \
    { \
        if (azureOrdinaryOpaque) { \
            total = azureBeautyReplace(total, value, previous); \
            previous = value; \
        } else { \
            total += value - previous; \
            previous = value; \
        } \
    }
#elif defined(AZURE_STATIC_ISOLATION)
#include "beauty_composition.glsl"
#define AZURE_VIEW_SUM(outputValue, a, b, c, d, e, f, g, h) \
    outputValue = azureBeautySum(a, b, c, d, e, f, g, h);
#define AZURE_VIEW_REPLACE(total, previous, value) \
    { total = azureBeautyReplace(total, value, previous); previous = value; }
#else
#define AZURE_VIEW_SUM(outputValue, a, b, c, d, e, f, g, h) \
    outputValue = a + b + c + d + e + f + g + h;
#define AZURE_VIEW_REPLACE(total, previous, value) \
    { total += value - previous; previous = value; }
#endif
