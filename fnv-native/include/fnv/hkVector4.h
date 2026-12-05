// hkVector4 ported from include/hkVector4.h. pdb: class hkVector4, size 0x10, 1 member.
// A 128-bit SSE register (__m128) aliased as four floats {x,y,z,w} at 0x0/0x4/0x8/0xc.
// 16 bytes, 16-byte aligned. No pointers -> identical layout under ILP32 and LP64.
//
// ARITHMETIC SEMANTICS (critical, NOT part of the layout decision):
//   The exe operates on hkVector4 with SSE packed-single ops (_mm_add_ps / _mm_mul_ps / ...),
//   per-lane single precision, NO cross-lane contraction. On aarch64 implement arithmetic as
//   scalar float per lane with -ffp-contract=off (NEON float32x4 is fine too, contraction off).
//   OPEN BLOCKER: Havok usually runs with MXCSR FTZ+DAZ set (denormals flush to zero); aarch64
//   scalar FP does NOT flush by default. Before porting ANY hkVector4 arithmetic, confirm the
//   exe's FTZ/DAZ state and match it (FPCR FZ bit on aarch64), or denormal inputs mismatch.
//   Until confirmed, only non-arithmetic hkVector4 functions (stubs/accessors) are gradeable.
#ifndef FNV_HKVECTOR4_H
#define FNV_HKVECTOR4_H

namespace fnv {

class alignas(16) hkVector4
{
public:
    union
    {
        float elements[4];
        struct { float x, y, z, w; };
    };

    hkVector4() = default;
    hkVector4(float fx, float fy, float fz, float fw) : x(fx), y(fy), z(fz), w(fw) {}

    float  operator()(int i) const { return elements[i]; }
    float& operator()(int i)       { return elements[i]; }

    void  set(float fx, float fy, float fz, float fw = 0.0f) { x = fx; y = fy; z = fz; w = fw; }
    float getW() const { return w; }
};

static_assert(sizeof(hkVector4) == 0x10, "hkVector4 is a 16-byte SSE quad");
static_assert(alignof(hkVector4) == 16, "hkVector4 is 16-byte aligned");

}  // namespace fnv

#endif  // FNV_HKVECTOR4_H
