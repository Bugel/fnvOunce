// Guest-layout hand-port batch 17 set GA — two ctors + a matrix-element subtract. Ground truth = lifted f_XXXXXXXX
// + symx87 in guest_hand_batch17.md. x87 double via rf() at float stores; SSE single-precision; -ffp-contract=off.
#include "fnvg/guest.h"
#include <math.h>

namespace fnvg::hand {

using fnvg::rf;

#include <string.h>
// x87 x86-exact (lifted_x86nan.h X87_*): two NaNs -> larger significand quieted (tie -> left/dest); one NaN -> it quieted;
// invalid op -> default -qNaN 0xfff8... (rf -> 0xffc00000). For strict NaN on the x87 subtract.
static inline bool   g17_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double g17_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = g17_dnan(a), nb = g17_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba) : (na ? ba : bv);
    w |= 0x0008000000000000ull;
    double r; memcpy(&r,&w,8); return r;
}
static inline double g17_x87sub(double a, double b){
    if (g17_dnan(a) || g17_dnan(b)) return g17_x87pick(a, b);
    double r = a - b;
    if (g17_dnan(r)) { uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; }
    return r;
}

struct V16ga { uint32_t w[4]; };   // 16-byte movaps-footprint block

// @fnv 0x00d54de0 size=0x24  FUN_00d54de0::ctor() -> void. __thiscall. float bit-copies + one movaps vector + 5 bools.
// this[0x18]=DAT_01017870(0.3); this[0x10]=DAT_010231a8(0.4); this[0x14]=DAT_0101e2bc(0.1); m_vector[0..0xf] =
// {DAT_010181bc, DAT_010181bc, DAT_010181bc, DAT_01011d78} (movaps store). bytes [0x1c]=[0x1d]=[0x1f]=1, [0x20]=[0x1e]=0.
// Store order per lifted: 0x18, 0x10, 0x14, vector(movaps), 0x1c/0x1d/0x1f, then 0x20/0x1e. Floats bit-copied (fld/fstp lossless).
void FUN_00d54de0_ctor(fnvg::Mem m, fnvg::gaddr self) {
    m.st<uint32_t>(self + 0x18u, m.u32(0x01017870u));
    m.st<uint32_t>(self + 0x10u, m.u32(0x010231a8u));
    m.st<uint32_t>(self + 0x14u, m.u32(0x0101e2bcu));
    const uint32_t a = m.u32(0x010181bcu), d = m.u32(0x01011d78u);
    V16ga vec; vec.w[0] = a; vec.w[1] = a; vec.w[2] = a; vec.w[3] = d;
    m.st<V16ga>(self + 0x0u, vec);                 // movaps [eax] — m_vector (one 16-byte store)
    m.st<uint8_t>(self + 0x1cu, 1u);
    m.st<uint8_t>(self + 0x1du, 1u);
    m.st<uint8_t>(self + 0x1fu, 1u);
    m.st<uint8_t>(self + 0x20u, 0u);
    m.st<uint8_t>(self + 0x1eu, 0u);
}

// @fnv 0x00dd50f0 args=i  hkpMoppSplitParams::ctor(int mode) -> this. __thiscall. x87 (float m_00 bit-copy).
// defaults: m_00@0=DAT_0101e2bc(0.1), m_10@0x10=5, m_0c@0xc=5, m_04@0x4=1000, m_08@0x8=10, m_14@0x14=1(u8). Then
// mode==0: m_00=DAT_0101df44(0.05). mode==1: m_08=30 THEN m_00=DAT_010181bc(0.2). else: keep defaults. return this.
fnvg::gaddr hkpMoppSplitParams_ctor_00dd50f0(fnvg::Mem m, fnvg::gaddr self, int32_t mode) {
    m.st<uint32_t>(self + 0x0u, m.u32(0x0101e2bcu));   // m_00 default
    m.st<uint32_t>(self + 0x10u, 5u);
    m.st<uint32_t>(self + 0xcu, 5u);
    m.st<uint32_t>(self + 0x4u, 1000u);
    m.st<uint32_t>(self + 0x8u, 10u);
    m.st<uint8_t>(self + 0x14u, 1u);
    if (mode == 0) {
        m.st<uint32_t>(self + 0x0u, m.u32(0x0101df44u));
    } else if (mode == 1) {
        m.st<uint32_t>(self + 0x8u, 30u);              // m_08=30 written before m_00 in the lifted
        m.st<uint32_t>(self + 0x0u, m.u32(0x010181bcu));
    }
    return self;
}

// @fnv 0x00e587e0 ptrs=0x0 args=r0x14:p  SubtractMatrixElements(kOther) -> this. __thiscall. x87.
// count = m_iRows@0xc * m_iColumns@0x10 (SIGNED imul; jle skip for <=0), RE-READ every iteration (imul in the loop).
// data = this.m_pfData@0x0 RE-READ every iteration. kOther.m_pfData (kOther@0x0) read ONCE before the loop.
// per i: data[i] = rf(data[i] - other[i]). FLAG: both m_pfData leaves (this@0x0 and kOther@0x0) are nested pointers to
// count*4-byte float pools — need harness resolution to in-bounds, non-overlapping arrays.
fnvg::gaddr SubtractMatrixElements_00e587e0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr kOther) {
    const fnvg::gaddr other = m.u32(kOther + 0x0u);    // esi = [ecx] = kOther.m_pfData (read once)
    for (int32_t i = 0; i < (int32_t)(m.u32(self + 0xcu) * m.u32(self + 0x10u)); ++i) {  // rows*cols RE-READ (signed jl)
        const fnvg::gaddr data = m.u32(self + 0x0u);   // this.m_pfData RE-READ each iter (mov ecx,[eax])
        // x87 larger-significand on two-NaN (fld data[i]; fsub other[i]; dest = data[i] on tie).
        const float r = rf(g17_x87sub((double)m.f32(data + (uint32_t)i * 4u), (double)m.f32(other + (uint32_t)i * 4u)));
        m.st<float>(data + (uint32_t)i * 4u, r);
    }
    return self;
}

}  // namespace fnvg::hand
