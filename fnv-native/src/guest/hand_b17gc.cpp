// Guest-layout hand-port batch 17 set GC. Ground truth = lifted f_XXXXXXXX + symx87 in guest_hand_batch17.md.
// SSE single-precision; x87 float copies are bit-exact u32 moves; -ffp-contract=off.
#include "fnvg/guest.h"
#include <string.h>

namespace fnvg::hand {

// prelude: 16-byte movaps block + shared track-fill impl (the two samplers are byte-identical).
struct V16gc { uint32_t w[4]; };

// Both animation samplers zero/const-fill numTracks transform blocks of 0x30 bytes each. numTracks is an unsigned
// register counter (loaded once, decremented — not re-read from memory). xmm0(one)=broadcast f32@0x1012068 and
// xmm1(zero) are set ONCE before the loop; DAT_010c71b0 (xmm2) is RE-READ via movaps every iteration (so we reload it).
static inline void gc_sampleTracks(fnvg::Mem m, uint32_t numTracks, fnvg::gaddr out) {
    if (numTracks == 0u) return;                        // test ecx,ecx; jbe (unsigned; 0 -> skip)
    const uint32_t ob = m.u32(0x01012068u);             // movss [0x1012068] then shufps 0 -> broadcast
    V16gc one; one.w[0] = one.w[1] = one.w[2] = one.w[3] = ob;
    V16gc zero; zero.w[0] = zero.w[1] = zero.w[2] = zero.w[3] = 0u;   // xorps xmm1,xmm1
    fnvg::gaddr p = out + 0x20u;                         // eax = out + 0x20
    for (uint32_t t = 0; t < numTracks; ++t) {
        m.st<V16gc>(p - 0x20u, zero);                   // movaps [eax-0x20], xmm1
        const V16gc dat = m.ld<V16gc>(0x010c71b0u);     // movaps xmm2,[0x10c71b0] — re-read each iteration
        m.st<V16gc>(p - 0x10u, dat);                    // movaps [eax-0x10], xmm2
        m.st<V16gc>(p, one);                            // movaps [eax], xmm0
        p += 0x30u;                                     // add eax, 0x30
    }
}

// @fnv 0x00e2fbc0 args=i,i,i,r0x90:f  hkaWaveletCompressedAnimation_sampleIndividualTransformTracks(time, tracks,
// numTracks, out) -> void. __stdcall. SSE. Per track t: out[t*0x30+0]=0, +0x10=DAT_010c71b0, +0x20=bcast(f32@0x1012068).
// time/tracks unused. FLAG: out is numTracks*0x30 bytes (count-dependent) — bound numTracks so the region fits.
void hkaWaveletCompressedAnimation_sampleIndividualTransformTracks(fnvg::Mem m, uint32_t time, uint32_t tracks,
        uint32_t numTracks, fnvg::gaddr out) {
    (void)time; (void)tracks;
    gc_sampleTracks(m, numTracks, out);
}

// @fnv 0x00e34d30 args=i,i,i,r0x90:f  hkaDeltaCompressedAnimation_sampleIndividualTransformTracks(time, tracks,
// numTracks, out) -> void. __stdcall. SSE. Byte-identical lifted to 0xe2fbc0 (shared impl). Same count-dependent FLAG.
void hkaDeltaCompressedAnimation_sampleIndividualTransformTracks(fnvg::Mem m, uint32_t time, uint32_t tracks,
        uint32_t numTracks, fnvg::gaddr out) {
    (void)time; (void)tracks;
    gc_sampleTracks(m, numTracks, out);
}

// @fnv 0x00c50330 args=r0x10:f  MultiBoundSphereVector::CopyTo(Vec4* pOut) -> void. __thiscall. x87 (one float copy).
// Reads Radius@self+0x18 first (fld/fstp temp), copies Center (NiPoint3@self+0xc: x@0xc,y@0x10,z@0x14) to pOut+0/4/8
// (read-then-store per component, matching exe order), then pOut->w@0xc = Radius. All bit-exact u32 copies (no arithmetic).
void MultiBoundSphereVector_CopyTo(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pOut) {
    const uint32_t radius = m.u32(self + 0x18u);        // fld [eax+0x18]; fstp [ebp-4] (float round-trip, bit-exact)
    m.st<uint32_t>(pOut + 0x0u, m.u32(self + 0xcu));    // Center.x
    m.st<uint32_t>(pOut + 0x4u, m.u32(self + 0x10u));   // Center.y
    m.st<uint32_t>(pOut + 0x8u, m.u32(self + 0x14u));   // Center.z
    m.st<uint32_t>(pOut + 0xcu, radius);                // pOut->w = Radius (fld [ebp-4]; fstp [edx+0xc])
}

}  // namespace fnvg::hand
