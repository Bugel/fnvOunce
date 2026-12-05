#include "fnv/NiMath.h"

namespace fnv {

// 0x00a811f0 (GAMEBRYO_LIB): polynomial atan2, max error about 1e-5 rad.
float NiFastATan2(float fY, float fX)
{
    if (fX == 0.0f && fY == 0.0f)
        return 0.0f;

    float k = 0.0f;
    float fRatio;
    if (NiAbsF(fY) > NiAbsF(fX))
    {
        fRatio = (float)((double)(fX) / (double)(fY));
        if (fRatio > 0.0f)
            k = NI_HALF_PI;
        else if (fRatio < 0.0f)
            k = (float)(-(double)(NI_HALF_PI));
        else
            return fY > 0.0f ? NI_HALF_PI : (float)(-(double)(NI_HALF_PI));
    }
    else
    {
        fRatio = (float)((double)(fY) / (double)(fX));
        if (fRatio == 0.0f)
            return fX > 0.0f ? 0.0f : NI_PI;
    }

    float s = (float)((double)(fRatio) * (double)(fRatio));
    float r = (float)((double)(0.0208351f) * (double)(s));
    r = (float)((double)(r) - (double)(0.085133f));
    r = (float)((double)(r) * (double)(s));
    r = (float)((double)(r) + (double)(0.180141f));
    r = (float)((double)(r) * (double)(s));
    r = (float)((double)(r) - (double)(0.3302995f));
    r = (float)((double)(r) * (double)(s));
    r = (float)((double)(r) + (double)(0.999866f));
    r = (float)((double)(r) * (double)(fRatio));

    if (k != 0.0f)
        r = (float)((double)(k) - (double)(r));
    if (fY < 0.0f && fX < 0.0f)
        r = (float)((double)(r) - (double)(3.1415927f));
    if (fY > 0.0f && fX < 0.0f)
        r = (float)((double)(r) + (double)(3.1415927f));
    return r;
}

}  // namespace fnv
