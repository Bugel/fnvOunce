// Guest-layout hand-port batch 36 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE on any NaN; fld/fstp passthrough quiets sNaN
// via rf(); dead/masked lanes zero-init; never-cache (re-read reloaded fields AND fields reloaded mid-sequence when a store
// could alias them; full-width movaps via m.touch); regs= only when the lifted TAKES a register; a dereferenced pointer ARG
// is a REGION r0xNN:kind + chain (never bare p); ptrs= shapes self only; `d`=double arg, `l`=lane-index(0..3), `y`=packed byte word;
// CRT transcendentals -> host libm; rcpps/rsqrt modeled EXACT (reference does too). Ground truth = guest_hand_batch36.md. g++ 14.2 x86-64 -O2.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

static inline bool   b36_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b36_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b36_dnan(a), nb = b36_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba) : (na ? ba : bv);
    w |= 0x0008000000000000ull; double r; memcpy(&r,&w,8); return r;
}
static inline double b36_x87fix(double r){ if (b36_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b36_x87mul(double a, double b){ return (b36_dnan(a)||b36_dnan(b)) ? b36_x87pick(a,b) : b36_x87fix(a*b); }
static inline double b36_x87add(double a, double b){ return (b36_dnan(a)||b36_dnan(b)) ? b36_x87pick(a,b) : b36_x87fix(a+b); }
static inline double b36_x87sub(double a, double b){ return (b36_dnan(a)||b36_dnan(b)) ? b36_x87pick(a,b) : b36_x87fix(a-b); }
static inline double b36_x87div(double a, double b){ return (b36_dnan(a)||b36_dnan(b)) ? b36_x87pick(a,b) : b36_x87fix(a/b); }

static inline bool     b36_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b36_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b36_fnan(a)) return da | 0x00400000u;
    if (b36_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (op == 2) ? (a * b) : (a / b);
    if (b36_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b36_sse_add(uint32_t a, uint32_t b){ return b36_sse(a,b,0); }
static inline uint32_t b36_sse_sub(uint32_t a, uint32_t b){ return b36_sse(a,b,1); }
static inline uint32_t b36_sse_mul(uint32_t a, uint32_t b){ return b36_sse(a,b,2); }
static inline uint32_t b36_sse_div(uint32_t a, uint32_t b){ return b36_sse(a,b,3); }
static inline uint32_t b36_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b36_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
static inline uint32_t b36_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); if (b36_fnan(x)) return xb | 0x00400000u; const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b36_rcp(uint32_t sb){ float s; memcpy(&s,&sb,4); if (b36_fnan(s)) return sb | 0x00400000u; const float r = 1.0f / s; uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b36_sqrtss(uint32_t xb){ float x; memcpy(&x,&xb,4); if (b36_fnan(x)) return xb | 0x00400000u; if (x < 0.0f) return 0xffc00000u; const float r = sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline double   b36_pf(uint32_t bits){ float f; memcpy(&f,&bits,4); return (double)f; }
static inline void b36_q_mul(uint32_t o[4], const uint32_t a[4], const uint32_t b[4]){ for(int k=0;k<4;++k) o[k]=b36_sse_mul(a[k],b[k]); }
static inline void b36_q_add(uint32_t o[4], const uint32_t a[4], const uint32_t b[4]){ for(int k=0;k<4;++k) o[k]=b36_sse_add(a[k],b[k]); }
static inline void b36_q_sub(uint32_t o[4], const uint32_t a[4], const uint32_t b[4]){ for(int k=0;k<4;++k) o[k]=b36_sse_sub(a[k],b[k]); }
static inline void b36_q_shuf(uint32_t o[4], const uint32_t d[4], const uint32_t s[4], int imm){
    const uint32_t t0=d[imm&3], t1=d[(imm>>2)&3], t2=s[(imm>>4)&3], t3=s[(imm>>6)&3]; o[0]=t0;o[1]=t1;o[2]=t2;o[3]=t3; }
static inline void b36_cross(uint32_t o[4], const uint32_t a[4], const uint32_t b[4]){
    uint32_t ay[4], az[4], bz[4], by[4];
    b36_q_shuf(ay, a, a, 0xc9); b36_q_shuf(az, a, a, 0xd2); b36_q_shuf(bz, b, b, 0xd2); b36_q_shuf(by, b, b, 0xc9);
    for(int k=0;k<4;++k) o[k]=b36_sse_sub(b36_sse_mul(ay[k],bz[k]), b36_sse_mul(az[k],by[k])); }
// bitwise lane select: (mask & value) | (~mask & old)  — andps/andnps/orps, no NaN quieting (pure bits).
static inline uint32_t b36_bsel(uint32_t mask, uint32_t value, uint32_t old){ return (mask & value) | (~mask & old); }

// SetRotatedDirection: rotate vector v by quaternion q (q.xyz + q.w). All SSE dest-first. DAT @0x10c71e0 (.rdata, = -0.5 vector).
//   result = 2 * [ cross(q.xyz,v)*q.w + ((q.w^2 + DAT)*v + dot3(v,q.xyz)*q) ]  — exact op order from the lifted.
static inline void b36_quat_rotate(fnvg::Mem m, uint32_t& o0, uint32_t& o1, uint32_t& o2, uint32_t& o3, const uint32_t v[4], const uint32_t q[4]) {
    // lanes UNROLLED (no k<4 loop) so the mutation gate has no `4->5` bound to flip into an invisible OOB lane write.
    const uint32_t vq[4] = { b36_sse_mul(v[0],q[0]), b36_sse_mul(v[1],q[1]), b36_sse_mul(v[2],q[2]), b36_sse_mul(v[3],q[3]) };  // v*q
    const uint32_t d = b36_sse_add(vq[2], b36_sse_add(vq[1], vq[0]));                                  // dot3 (lane0 scalar, broadcast below)
    uint32_t vyz[4], qzx[4], vzx[4], qyz[4];
    b36_q_shuf(vyz, v, v, 0xc9); b36_q_shuf(qzx, q, q, 0xd2); b36_q_shuf(vzx, v, v, 0xd2); b36_q_shuf(qyz, q, q, 0xc9);
    const uint32_t c[4] = {                                                                            // cross(q,v) = v.zxyw*q.yzxw - v.yzxw*q.zxyw
        b36_sse_sub(b36_sse_mul(vzx[0],qyz[0]), b36_sse_mul(vyz[0],qzx[0])),
        b36_sse_sub(b36_sse_mul(vzx[1],qyz[1]), b36_sse_mul(vyz[1],qzx[1])),
        b36_sse_sub(b36_sse_mul(vzx[2],qyz[2]), b36_sse_mul(vyz[2],qzx[2])),
        b36_sse_sub(b36_sse_mul(vzx[3],qyz[3]), b36_sse_mul(vyz[3],qzx[3])) };
    uint32_t qw[4]; b36_q_shuf(qw, q, q, 0xff);                                                        // q.wwww
    const uint32_t cw[4] = { b36_sse_mul(c[0],qw[0]), b36_sse_mul(c[1],qw[1]), b36_sse_mul(c[2],qw[2]), b36_sse_mul(c[3],qw[3]) };  // cross*q.w
    const uint32_t D0=m.u32(0x10c71e0u), D1=m.u32(0x10c71e4u), D2=m.u32(0x10c71e8u), D3=m.u32(0x10c71ecu);  // DAT lanes
    const uint32_t w2d[4] = {                                                                          // q.w^2 + DAT
        b36_sse_add(b36_sse_mul(qw[0],qw[0]),D0), b36_sse_add(b36_sse_mul(qw[1],qw[1]),D1),
        b36_sse_add(b36_sse_mul(qw[2],qw[2]),D2), b36_sse_add(b36_sse_mul(qw[3],qw[3]),D3) };
    const uint32_t w2dv[4] = { b36_sse_mul(w2d[0],v[0]), b36_sse_mul(w2d[1],v[1]), b36_sse_mul(w2d[2],v[2]), b36_sse_mul(w2d[3],v[3]) };  // (q.w^2+DAT)*v
    const uint32_t dq[4] = { b36_sse_mul(d,q[0]), b36_sse_mul(d,q[1]), b36_sse_mul(d,q[2]), b36_sse_mul(d,q[3]) };  // dot*q (dot broadcast)
    const uint32_t sum1[4] = { b36_sse_add(w2dv[0],dq[0]), b36_sse_add(w2dv[1],dq[1]), b36_sse_add(w2dv[2],dq[2]), b36_sse_add(w2dv[3],dq[3]) };
    const uint32_t sum2[4] = { b36_sse_add(cw[0],sum1[0]), b36_sse_add(cw[1],sum1[1]), b36_sse_add(cw[2],sum1[2]), b36_sse_add(cw[3],sum1[3]) };
    o0=b36_sse_add(sum2[0],sum2[0]); o1=b36_sse_add(sum2[1],sum2[1]); o2=b36_sse_add(sum2[2],sum2[2]); o3=b36_sse_add(sum2[3],sum2[3]);  // *2 — NAMED outputs (no out[3] index for the caller to mutate 3->4)
}

// @fnv 0x00cde1d0 args=r0x28:iiipiipiip,r0x300:f chain ret=void  hkaSkeleton::RestoreLockedBoneTranslations(skeleton, poseModel) -> void. __cdecl. SSE.
// skeleton: m_parentIndices.m_data ptr @0xc (int16[]), count @0x1c (m_bones.m_iElementCount), m_bones.m_data ptr @0x18 (8B/bone, lock flag byte @+4), refPose ptr @0x24 (hkQsTransform[0x30]).
// poseModel: hkQsTransform[0x30] array (m_vTranslation@0, m_rotation@0x10). For i in 0..count-1: parent=parentIndices[i]; if (bone[i].lock==0) skip;
//   refT = refPose[i].m_vTranslation. if (parent != -1): out[i].vTrans = rotate(poseModel[parent].rotation, refT) + poseModel[parent].vTrans. else: out[i].vTrans = refT.
// All SSE dest-first; array ptrs + flag/parent read every iteration (never-cache); parent read BEFORE the lock-skip branch (faulting read kept), refPose after.
// HARNESS Q (fill-heavy, like eb5010): count @0x1c must be SMALL (bounds the loop + all array sizes); parentIndices values in [-1, count-1]; the 3 chained
//   `p` arrays (parentIndices int16[], bones 8B[], refPose 0x30[]) and poseModel all sized to count. How does your harness drive a count-bounded loop? Probe gave only [skeleton 64B, poseModel 128B].
void RestoreLockedBoneTranslations_00cde1d0(fnvg::Mem m, fnvg::gaddr skeleton, fnvg::gaddr poseModel) {
    const int32_t numBones = (int32_t)m.u32(skeleton+0x1cu);
    for (int32_t i=0; i<numBones; ++i) {
        const fnvg::gaddr bones = m.u32(skeleton+0x18u);                                  // m_bones.m_data (re-read)
        const uint8_t lock = m.u8(bones + (uint32_t)i*8u + 4u);                            // bone[i].lockTranslation flag @+4
        const fnvg::gaddr pidx = m.u32(skeleton+0xcu);                                     // m_parentIndices.m_data (re-read)
        m.touch(pidx + (uint32_t)i*2u, 2);                                                 // parent WORD read is BEFORE the lock-skip in the exe; touch so it faults on wild pidx even when unlocked (-O2 drops the unused m.u16)
        const int16_t parent = (int16_t)m.u16(pidx + (uint32_t)i*2u);                      // parent index (read before the lock branch)
        if (lock == 0) continue;
        const fnvg::gaddr refPose = m.u32(skeleton+0x24u);                                 // GetReferencePose (re-read)
        const fnvg::gaddr refT = refPose + (uint32_t)i*0x30u;                              // refPose[i].m_vTranslation @+0
        const fnvg::gaddr outT = poseModel + (uint32_t)i*0x30u;                            // poseModel[i].m_vTranslation @+0
        m.touch(refT, 16);                                                                 // refT movaps (16B, both branches) — m.touch for -O2-proof fault fidelity
        const uint32_t v[4] = { m.u32(refT), m.u32(refT+4u), m.u32(refT+8u), m.u32(refT+0xcu) };  // lane reads UNROLLED (no k<4 bound to mutate to k<5)
        if ((uint16_t)parent != 0xffffu) {
            const fnvg::gaddr pbase = poseModel + (uint32_t)((int32_t)parent * 0x30);      // &poseModel[parent] (cwde sign-extend)
            m.touch(pbase+0x10u, 16);                                                      // p.m_rotation movaps @+0x10
            const uint32_t q[4] = { m.u32(pbase+0x10u), m.u32(pbase+0x14u), m.u32(pbase+0x18u), m.u32(pbase+0x1cu) };
            uint32_t r0,r1,r2,r3; b36_quat_rotate(m, r0,r1,r2,r3, v, q);
            m.st<uint32_t>(outT+0x0u,r0); m.st<uint32_t>(outT+0x4u,r1); m.st<uint32_t>(outT+0x8u,r2); m.st<uint32_t>(outT+0xcu,r3);  // store rotated (1st)
            const uint32_t res[4] = { b36_sse_add(m.u32(outT),m.u32(pbase)), b36_sse_add(m.u32(outT+4u),m.u32(pbase+4u)),
                                      b36_sse_add(m.u32(outT+8u),m.u32(pbase+8u)), b36_sse_add(m.u32(outT+0xcu),m.u32(pbase+0xcu)) };  // += p.m_vTranslation (reload, offset-based)
            for(int k=0;k<4;++k) m.st<uint32_t>(outT+(uint32_t)k*4u, res[k]);               // store loop (loop var, no literal 3; killable)
        } else {
            for(int k=0;k<4;++k) m.st<uint32_t>(outT+(uint32_t)k*4u, v[k]);                // copy refTranslation
        }
    }
}

// @fnv 0x00cde2d0 args=r0x20:iiipiipi,r0x300:f,r0x300:f chain ret=void  hkQsTransform_ProcessEntries(set, input, output) -> void. __cdecl. SSE.
// Twin of cde1d0 but with a SEPARATE input array (no refPose). set: m_pIndices ptr @0xc (int16[]), m_pFlags ptr @0x18 (8B/entry, enable flag @+4), count @0x1c.
// input/output: hkQsTransform[0x30] (vTranslation@0, rotation@0x10). For i in 0..count-1: parent=indices[i]; if (flags[i].enable==0) skip;
//   v = input[i].vTranslation. if (parent != -1): output[i].vTrans = rotate(output[parent].rotation, v) + output[parent].vTrans. else: output[i].vTrans = v.
// Same quaternion rotate (b36_quat_rotate, DAT @0x10c71e0). Unlike cde1d0, the parent-add reads output[parent].vTrans directly (no store-then-reload) then stores once.
// set ptrs + flag/parent re-read each iter; parent read before the enable-skip branch. Count-bounded loop (int leaf @0x1c; pool dictionary gives -1 + small parents).
void ProcessEntries_00cde2d0(fnvg::Mem m, fnvg::gaddr set, fnvg::gaddr input, fnvg::gaddr output) {
    const int32_t count = (int32_t)m.u32(set+0x1cu);
    for (int32_t i=0; i<count; ++i) {
        const fnvg::gaddr idxs = m.u32(set+0xcu);                                          // m_pIndices (re-read)
        const fnvg::gaddr flags = m.u32(set+0x18u);                                        // m_pFlags (re-read)
        const uint8_t en = m.u8(flags + (uint32_t)i*8u + 4u);                              // flags[i].m_bEnableState @+4
        m.touch(idxs + (uint32_t)i*2u, 2);                                                 // parent WORD read is BEFORE the enable-skip in the exe; touch so it faults on wild idxs even when disabled (-O2 drops the unused m.u16)
        const int16_t parent = (int16_t)m.u16(idxs + (uint32_t)i*2u);                      // parent (read before the enable branch)
        if (en == 0) continue;
        const fnvg::gaddr inT = input + (uint32_t)i*0x30u;                                 // input[i].vTranslation @0
        const fnvg::gaddr outT = output + (uint32_t)i*0x30u;                               // output[i].vTranslation @0
        m.touch(inT, 16);                                                                 // input[i].vTranslation movaps (16B) — m.touch for fault fidelity
        const uint32_t v[4] = { m.u32(inT), m.u32(inT+4u), m.u32(inT+8u), m.u32(inT+0xcu) };  // lane reads UNROLLED
        if ((uint16_t)parent != 0xffffu) {
            const fnvg::gaddr pbase = output + (uint32_t)((int32_t)parent * 0x30);         // &output[parent] (cwde sign-extend)
            m.touch(pbase+0x10u, 16);                                                      // output[parent].m_rotation movaps @+0x10
            const uint32_t q[4] = { m.u32(pbase+0x10u), m.u32(pbase+0x14u), m.u32(pbase+0x18u), m.u32(pbase+0x1cu) };
            uint32_t r0,r1,r2,r3; b36_quat_rotate(m, r0,r1,r2,r3, v, q);                     // NAMED lanes — no rot[3] index for the gate to mutate 3->4
            const uint32_t res[4] = { b36_sse_add(r0,m.u32(pbase)), b36_sse_add(r1,m.u32(pbase+4u)),
                                      b36_sse_add(r2,m.u32(pbase+8u)), b36_sse_add(r3,m.u32(pbase+0xcu)) };  // rot + output[parent].vTrans (pbase read before store, for i==parent)
            for(int k=0;k<4;++k) m.st<uint32_t>(outT+(uint32_t)k*4u, res[k]);               // store loop (loop var, killable)
        } else {
            for(int k=0;k<4;++k) m.st<uint32_t>(outT+(uint32_t)k*4u, v[k]);                // copy input vTranslation
        }
    }
}

// @fnv 0x00dd3020 regs=stack,stack,stack,stack,stack,esi,edx,eax args=r0x30:f,r0x30:f,r0x30:f,r0x10:f,r0x10:f,r0x10:f,r0x10:f,r0x30:f ret=int  Object_ProcessAndReturnValue(s0,s1,C,s3,s4,M1,M2,O) -> O. __cdecl LTCG. SSE.
// LTCG: stack s0=[ebp+8], s1=[ebp+0xc], C=[ebp+0x10], s3=[ebp+0x14], s4=[ebp+0x18]; registers M1=esi, M2=edx, O=eax. s0/s1/C/O = 3-row arrays (@+0,+0x10,+0x20);
//   s3/s4 = single vectors (mul operands); M1/M2 = single blend masks. For each row i in 0..2:
//     value = (row 0) s1[i]*s3 + s4*s0[i]  |  (rows 1,2) s0[i]*s4 + s1[i]*s3   [compiler scheduled row 0 with swapped operand/dest order — replicated].
//     C[i] = bsel(M1, value, C[i]);  O[i] = bsel(M2, value, O[i]).   (C store before O read — lifted order preserved.) return O.
// All SSE dest-first; selects are raw bitwise. HARNESS Q: LTCG 3 reg args (esi/edx/eax); M1/M2 filled as r0x10:f (bitwise, any bits OK). Probe showed 7x64B regions.
int32_t ProcessAndReturnValue_00dd3020(fnvg::Mem m, fnvg::gaddr s0, fnvg::gaddr s1, fnvg::gaddr C, fnvg::gaddr s3, fnvg::gaddr s4, fnvg::gaddr M1, fnvg::gaddr M2, fnvg::gaddr O) {
    uint32_t vs3[4], vs4[4], vM1[4], vM2[4];
    for(int k=0;k<4;++k){ vs3[k]=m.u32(s3+(uint32_t)k*4u); vs4[k]=m.u32(s4+(uint32_t)k*4u); vM1[k]=m.u32(M1+(uint32_t)k*4u); vM2[k]=m.u32(M2+(uint32_t)k*4u); }
    for (uint32_t i=0;i<3u;++i) {
        uint32_t a0[4], a1[4], val[4];
        for(int k=0;k<4;++k){ a0[k]=m.u32(s0+i*0x10u+(uint32_t)k*4u); a1[k]=m.u32(s1+i*0x10u+(uint32_t)k*4u); }
        if (i==0u) for(int k=0;k<4;++k) val[k]=b36_sse_add(b36_sse_mul(a1[k],vs3[k]), b36_sse_mul(vs4[k],a0[k]));  // row 0: (s1*s3)+(s4*s0)
        else       for(int k=0;k<4;++k) val[k]=b36_sse_add(b36_sse_mul(a0[k],vs4[k]), b36_sse_mul(a1[k],vs3[k]));  // rows 1,2: (s0*s4)+(s1*s3)
        for(int k=0;k<4;++k){ uint32_t c=m.u32(C+i*0x10u+(uint32_t)k*4u); m.st<uint32_t>(C+i*0x10u+(uint32_t)k*4u, b36_bsel(vM1[k],val[k],c)); }  // C[i]=sel(M1)
        for(int k=0;k<4;++k){ uint32_t o=m.u32(O+i*0x10u+(uint32_t)k*4u); m.st<uint32_t>(O+i*0x10u+(uint32_t)k*4u, b36_bsel(vM2[k],val[k],o)); }  // O[i]=sel(M2)
    }
    return (int32_t)O;
}

// @fnv 0x00e0a750 args=r0x90:iifffffff ret=x87  FNVResponse::ComputeResponse(range) -> float(ST0). __thiscall (self=ecx). ret 0x4. x87.
// self: magnitude @0x14, maximum @0x1c. range: begin @0 (int), end @4 (int), lower @8, upper @0xc, defaultFactor @0x10, value @0x20.
// Consts (.rdata double unless noted): 0.5@0x1011588, DAT@0x10ea608 (float fallback factor), c2@0x10ea600, c4@0x1021928, c8@0x10737c8.
//   displacement = value - rf((upper+lower)*0.5).
//   if (begin < end) [SIGNED int]: diff=upper-lower; limit=maximum; dDenom = diff + ((diff>limit)?limit:diff) [tie/NaN->diff]; factor = (dDenom>0)? 1/dDenom : DAT.  else: factor = defaultFactor.
//   amount = factor*displacement; if (amount < 0) return 0  [ordered, NaN->continue].
//   fSq=amount^2; fF=fSq^2; fE=fF^2; response = rf( (fF*c4 + fSq*c2) + fE*c8 )  [poly in double, one round]; return rf(response * magnitude).
// x87 double + b36_x87*, rf() at each fstp; factor goes through a float store on every path (rf). Scalar fld (no movaps).
float ComputeResponse_00e0a750(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr range) {
    const double value = (double)m.f32(range+0x20u);
    const double upper = (double)m.f32(range+0xcu), lower = (double)m.f32(range+0x8u);
    const float mid  = rf(b36_x87mul(b36_x87add(upper, lower), m.f64(0x1011588u)));       // (upper+lower)*0.5
    const float disp = rf(b36_x87sub(value, (double)mid));                                // value - mid
    const int32_t begin = (int32_t)m.u32(range+0x0u), end = (int32_t)m.u32(range+0x4u);
    float factor;
    if (begin < end) {                                                                    // SIGNED integer compare
        const float diff  = rf(b36_x87sub(upper, lower));                                 // upper - lower
        const float limit = rf((double)m.f32(self+0x1cu));                                // maximum
        const double minTerm = (diff > limit) ? (double)limit : (double)diff;             // (diff>limit)?limit:diff, ordered (tie/NaN->diff)
        const double dDenom = b36_x87add((double)diff, minTerm);                          // difference + min
        factor = (dDenom > 0.0) ? rf(b36_x87div(1.0, dDenom)) : rf((double)m.f32(0x10ea608u));  // ordered, NaN->DAT
    } else {
        factor = rf((double)m.f32(range+0x10u));                                          // defaultFactor
    }
    const float amount = rf(b36_x87mul((double)factor, (double)disp));                    // factor * displacement
    if (amount < 0.0f) return 0.0f;                                                       // ordered, NaN -> continue
    const float fSq = rf(b36_x87mul((double)amount, (double)amount));
    const float fF  = rf(b36_x87mul((double)fSq, (double)fSq));
    const double partial = b36_x87add(b36_x87mul((double)fF, m.f64(0x1021928u)), b36_x87mul((double)fSq, m.f64(0x10ea600u)));  // fF*c4 + fSq*c2 (dest=fF*c4)
    const float fE = rf(b36_x87mul((double)fF, (double)fF));
    const float response = rf(b36_x87add(partial, b36_x87mul((double)fE, m.f64(0x10737c8u))));  // partial + fE*c8
    return rf(b36_x87mul((double)response, (double)m.f32(self+0x14u)));                   // response * magnitude
}

// @fnv 0x00e0a850 args=r0x40:iifffffffffffff ret=x87  FnvCurve::costUnbalancedPlaneLeft(apParams) -> float(ST0). __thiscall (self=ecx). ret 0x4. x87.
// Sibling of e0a750. self: coefficient @0x14, threshold @0x1c. apParams: first @0 (int), last @4 (int), lower @8, upper @0xc, default_scale @0x10, displacement @0x38 (NOT 0x20).
// Same consts as e0a750. phase = displacement - rf((upper+lower)*0.5). if (first < last) [signed]: width=upper-lower; bound=threshold;
//   denom = width + ((width>bound)?bound:width) [tie/NaN->width]; scale = (denom>0)? 1/denom : DAT.  else scale = default_scale.
//   x = scale*phase; if (x > 0) return 0  [ordered, NaN->continue — OPPOSITE sign from e0a750's amount<0].
//   x2=x^2; x4=x2^2; x8=x4^2; poly = rf( (x4*c4 + x2*c2) + x8*c8 ); return rf(poly * coefficient). x87 double + b36_x87*, rf at each fstp.
float costUnbalancedPlaneLeft_00e0a850(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr p) {
    const double disp0 = (double)m.f32(p+0x38u);                                          // displacement @0x38
    const double upper = (double)m.f32(p+0xcu), lower = (double)m.f32(p+0x8u);
    const float mid   = rf(b36_x87mul(b36_x87add(upper, lower), m.f64(0x1011588u)));      // (upper+lower)*0.5
    const float phase = rf(b36_x87sub(disp0, (double)mid));                               // displacement - mid
    const int32_t first = (int32_t)m.u32(p+0x0u), last = (int32_t)m.u32(p+0x4u);
    float scale;
    if (first < last) {                                                                   // SIGNED integer compare
        const float width = rf(b36_x87sub(upper, lower));                                 // upper - lower
        const float bound = rf((double)m.f32(self+0x1cu));                                // threshold
        const double sel = (width > bound) ? (double)bound : (double)width;               // (width>bound)?bound:width, ordered (tie/NaN->width)
        const double denom = b36_x87add((double)width, sel);
        scale = (denom > 0.0) ? rf(b36_x87div(1.0, denom)) : rf((double)m.f32(0x10ea608u));  // ordered, NaN->DAT
    } else {
        scale = rf((double)m.f32(p+0x10u));                                               // default_scale
    }
    const float x = rf(b36_x87mul((double)scale, (double)phase));                         // scale * phase
    if (x > 0.0f) return 0.0f;                                                            // ordered, NaN -> continue
    const float x2 = rf(b36_x87mul((double)x, (double)x));
    const float x4 = rf(b36_x87mul((double)x2, (double)x2));
    const double partial = b36_x87add(b36_x87mul((double)x4, m.f64(0x1021928u)), b36_x87mul((double)x2, m.f64(0x10ea600u)));  // x4*c4 + x2*c2
    const float x8 = rf(b36_x87mul((double)x4, (double)x4));
    const float poly = rf(b36_x87add(partial, b36_x87mul((double)x8, m.f64(0x10737c8u))));  // partial + x8*c8
    return rf(b36_x87mul((double)poly, (double)m.f32(self+0x14u)));                        // poly * coefficient
}

// @fnv 0x00e3cc20 args=r0x8:pi,r0x10:f,f,r0x20:f,r0x10:f chain ret=void  hkArray_ComputeScaledVertexBounds(vertices, offset, scale, aabbOut, scale4) -> void. __cdecl. SSE+int.
// vertices (hkArray<u16>&): m_data ptr @0 (u16[]), m_iElementCount @4 (int). numVertices = count/3 (signed). offset/scale4 = hkVector4q (16B). aabbOut = hkAabbq (32B: minCorner@0, maxCorner@0x10). scale = float.
//   loop i in 0..numVertices-1: v = &m_data[i*3]; maxX = max(maxX, v[0]); maxY = max(maxY, v[1]); maxZ = max(maxZ, v[2])  (UNSIGNED u16 compares; all 3 words read every iter).
//   extent = (float(maxX), float(maxY), float(maxZ), DAT@0x1011d78[=0.0]); scaleV = broadcast(scale);
//   maxCorner = (extent*scaleV + offset) * scale4; minCorner = offset * scale4; store @aabbOut+0x10 / @aabbOut+0.
// All SSE dest-first (b36_sse). Tail FULLY UNROLLED: a k<5 store would hit aabbOut+0x20 (OUTSIDE the 32B region, uncompared -> survivor), so no store loop. m.touch(v,6) per iter for the chained m_data fault.
void ComputeScaledVertexBounds_00e3cc20(fnvg::Mem m, fnvg::gaddr vertices, fnvg::gaddr offset, float scale, fnvg::gaddr aabbOut, fnvg::gaddr scale4) {
    const int32_t count = (int32_t)m.u32(vertices+0x4u);                                   // m_iElementCount
    const int32_t numVertices = count / 3;                                                 // signed div-by-3 (magic 0x55555556)
    const fnvg::gaddr data = m.u32(vertices+0x0u);                                          // m_data
    uint16_t maxX=0, maxY=0, maxZ=0;
    for (int32_t i=0; i<numVertices; ++i) {
        const fnvg::gaddr v = data + (uint32_t)i*6u;                                        // &m_data[i*3], 3 u16 = 6 bytes
        m.touch(v, 6);                                                                      // chained m_data: fault on wild ptr (-O2-proof)
        const uint16_t v0=m.u16(v+0u), v1=m.u16(v+2u), v2=m.u16(v+4u);
        if (v0 > maxX) maxX = v0;                                                           // unsigned u16
        if (v1 > maxY) maxY = v1;
        if (v2 > maxZ) maxZ = v2;
    }
    const float fx=(float)(int32_t)maxX, fy=(float)(int32_t)maxY, fz=(float)(int32_t)maxZ;  // fild -> fstp (exact for u16)
    uint32_t ex0,ex1,ex2; memcpy(&ex0,&fx,4); memcpy(&ex1,&fy,4); memcpy(&ex2,&fz,4);
    const uint32_t ex3 = m.u32(0x1011d78u);                                                // extent.w = DAT (0.0)
    uint32_t scaleBits; memcpy(&scaleBits,&scale,4);
    const uint32_t o0=m.u32(offset+0u), o1=m.u32(offset+4u), o2=m.u32(offset+8u), o3=m.u32(offset+0xcu);
    const uint32_t s0=m.u32(scale4+0u), s1=m.u32(scale4+4u), s2=m.u32(scale4+8u), s3=m.u32(scale4+0xcu);
    // maxCorner = (extent*scaleV + offset) * scale4   (dest-first: mul(extent,scale), add(..,off), mul(..,scale4))
    m.st<uint32_t>(aabbOut+0x10u, b36_sse_mul(b36_sse_add(b36_sse_mul(ex0,scaleBits),o0), s0));
    m.st<uint32_t>(aabbOut+0x14u, b36_sse_mul(b36_sse_add(b36_sse_mul(ex1,scaleBits),o1), s1));
    m.st<uint32_t>(aabbOut+0x18u, b36_sse_mul(b36_sse_add(b36_sse_mul(ex2,scaleBits),o2), s2));
    m.st<uint32_t>(aabbOut+0x1cu, b36_sse_mul(b36_sse_add(b36_sse_mul(ex3,scaleBits),o3), s3));
    // minCorner = offset * scale4
    m.st<uint32_t>(aabbOut+0x0u, b36_sse_mul(o0, s0));
    m.st<uint32_t>(aabbOut+0x4u, b36_sse_mul(o1, s1));
    m.st<uint32_t>(aabbOut+0x8u, b36_sse_mul(o2, s2));
    m.st<uint32_t>(aabbOut+0xcu, b36_sse_mul(o3, s3));
}

// @fnv 0x00ddd6f0 args=r0x40:f,r0x40:f,i,r0x60:f,r0x8:i ret=int  Hkpmeshweldingutility_MergeTriangleVectors(apVectors, b, aiStartIndex, out, result) -> int. __cdecl. SSE.
// apVectors/b/out = LocalM128[]. result = int[2]. out[0]=apVectors[ai%3], out[1]=apVectors[(ai+1)%3], out[2]=apVectors[(ai+2)%3] (signed %; magic for [0], idiv-by-3 for [1],[2] — both C signed, never trap).
//   count=3; append=out[3]. for i in 0..2: current=b[i]; for j in 0..1: dist = sumsq(out[j]-current) (lanes 0,1,2); if (dist==0.0f) { result[j]=i; break (no append); }
//   if no match: ++count; out[append++]=current. return count.
// SSE dest-first; dist == 0.0f is ordered equality (NaN->continue). out can grow to 6 vectors (r0x60; probe undersized at 64B). aiStartIndex = `i` (negative ai -> negative %3 reads before apVectors -> faults on both sides, fair). m.touch for the computed-index read.
int32_t MergeTriangleVectors_00ddd6f0(fnvg::Mem m, fnvg::gaddr apVectors, fnvg::gaddr b, int32_t aiStartIndex, fnvg::gaddr out, fnvg::gaddr result) {
    for (int k=0;k<3;++k) {                                                                 // out[k] = apVectors[(ai+k)%3]
        const int32_t idx = (aiStartIndex + k) % 3;                                         // signed modulo (magic/idiv, both C %)
        const fnvg::gaddr src = apVectors + (uint32_t)(idx * 0x10);
        m.touch(src, 16);
        const fnvg::gaddr dst = out + (uint32_t)k*0x10u;
        m.st<uint32_t>(dst+0x0u, m.u32(src+0x0u)); m.st<uint32_t>(dst+0x4u, m.u32(src+0x4u));
        m.st<uint32_t>(dst+0x8u, m.u32(src+0x8u)); m.st<uint32_t>(dst+0xcu, m.u32(src+0xcu));
    }
    int32_t count = 3, appendIdx = 3;
    for (int32_t i=0;i<3;++i) {
        const fnvg::gaddr bi = b + (uint32_t)i*0x10u;
        const uint32_t c0=m.u32(bi+0x0u), c1=m.u32(bi+0x4u), c2=m.u32(bi+0x8u), c3=m.u32(bi+0xcu);  // current = b[i]
        bool matched = false;
        for (int32_t j=0;j<2;++j) {
            const fnvg::gaddr oj = out + (uint32_t)j*0x10u;
            const uint32_t d0=b36_sse_sub(m.u32(oj+0x0u),c0), d1=b36_sse_sub(m.u32(oj+0x4u),c1), d2=b36_sse_sub(m.u32(oj+0x8u),c2);  // out[j]-current (lanes 0..2)
            const uint32_t distb = b36_sse_add(b36_sse_mul(d2,d2), b36_sse_add(b36_sse_mul(d1,d1), b36_sse_mul(d0,d0)));  // (p.y+p.x)+p.z
            float dist; memcpy(&dist,&distb,4);
            if (dist == 0.0f) { m.st<uint32_t>(result+(uint32_t)j*4u, (uint32_t)i); matched = true; break; }  // ordered ==, NaN -> continue
        }
        if (!matched) {
            const fnvg::gaddr dst = out + (uint32_t)appendIdx*0x10u;
            m.st<uint32_t>(dst+0x0u,c0); m.st<uint32_t>(dst+0x4u,c1); m.st<uint32_t>(dst+0x8u,c2); m.st<uint32_t>(dst+0xcu,c3);  // *append = current
            ++count; ++appendIdx;
        }
    }
    return count;
}

// @fnv 0x00e097a0 args=f ptrs=0x8 chain ret=void  TimedEntryCollection::RemoveExpiredEntries(threshold) -> void. __thiscall (self=ecx). ret 0x4. x87.
// self (16B): count@0 (int), capacity@4 (unused), entries@8 (ptr -> TimedEntry*[]), lastRemoved@0xc (ptr, written). TimedEntry: time@0xc.
// The exe is a 4x-unrolled loop + tail, but the NET is a simple BACKWARD scan from index=count-1 down to 0: e=entries[index]; if (e==0) stop;
//   if (!(e->time < threshold)) stop [ordered fcom, NaN->stop]; lastRemoved=e; entries[index]=0; --count (field self+0, decremented in memory each removal).
// entries ptr re-read each iter (never-cache). count read once for the index snapshot; the field is decremented separately. All scalar reads (no movaps).
// HARNESS Q: 3-level chain — self+8 (ptrs=0x8 chain) -> array of pointers -> TimedEntry(time@0xc). Needs chain to recurse through the pointer array (like a linked list). count@0 int leaf bounds the loop.
void RemoveExpiredEntries_00e097a0(fnvg::Mem m, fnvg::gaddr self, float threshold) {
    const int32_t count = (int32_t)m.u32(self+0x0u);                                   // snapshot for the index
    for (int32_t index = count - 1; index >= 0; --index) {
        const fnvg::gaddr entries = m.u32(self+0x8u);                                  // m_entries (re-read)
        const fnvg::gaddr slot = entries + (uint32_t)index*4u;                         // &entries[index]
        const fnvg::gaddr e = m.u32(slot);                                             // entries[index]
        if (e == 0) break;                                                             // null -> stop
        const float t = m.f32(e + 0xcu);                                               // entry->time
        if (!(t < threshold)) break;                                                   // time >= threshold or NaN -> stop
        m.st<uint32_t>(self+0xcu, e);                                                  // lastRemoved = entry
        m.st<uint32_t>(slot, 0u);                                                       // entries[index] = 0
        m.st<uint32_t>(self+0x0u, (uint32_t)(m.u32(self+0x0u) - 1u));                  // --count (field, in memory)
    }
}

// @fnv 0x00d23380 args=r0x40:ipiipiipiipii chain ret=void  Object_ProcessEntries(list) -> void. __cdecl. x87+SSE.
// list (SortList, 0x40): m_entries inline @0 (SortEntry = 0xc: m_object ptr @+4), m_iNumberOfEntries @0x30. SortEntry.m_object -> object (m_priority @0x30 int, m_vContactPosition @0x10 vec).
// Selection sort: for i in 0..count-2, j in i+1..count-1: swap entries[i],entries[j] UNLESS (a.pri < b.pri) OR (a.pri==b.pri AND dot3(a.pos) < dot3(b.pos)) [ordered, NaN->swap].
//   priority compare is SIGNED int. dot3 = sumsq(contactPos lanes 0,1,2) via SSE dest-first. entries (incl. m_object ptrs) re-read each iter; the swap moves the 3 dwords.
// HARNESS Q: entries inline in `list` with m_object ptrs @ words 1/4/7/10 (ipiipiipiipii), count @0x30 (word 12, int leaf; <=4 fits). Each m_object chains to an object (priority@0x30, pos@0x10). m.touch for the pos movaps.
void ProcessEntries_00d23380(fnvg::Mem m, fnvg::gaddr list) {
    const int32_t count = (int32_t)m.u32(list+0x30u);
    for (int32_t i=0; i<count-1; ++i) {
        for (int32_t j=i+1; j<count; ++j) {
            const fnvg::gaddr ea = list + (uint32_t)i*0xcu;                            // entries[i]
            const fnvg::gaddr eb = list + (uint32_t)j*0xcu;                            // entries[j]
            const fnvg::gaddr aObj = m.u32(ea+0x4u);                                   // a.m_object @entry+4
            const fnvg::gaddr bObj = m.u32(eb+0x4u);
            const int32_t aPri = (int32_t)m.u32(aObj+0x30u), bPri = (int32_t)m.u32(bObj+0x30u);  // m_priority (signed)
            bool doSwap;
            if (aPri < bPri) doSwap = false;                                           // a before b -> no swap
            else if (aPri != bPri) doSwap = true;                                      // a.pri > b.pri -> swap
            else {                                                                     // equal priority: dot3 tiebreak
                m.touch(aObj+0x10u, 16); m.touch(bObj+0x10u, 16);                      // m_vContactPosition movaps (lane3 dead)
                const uint32_t ax=m.u32(aObj+0x10u), ay=m.u32(aObj+0x14u), az=m.u32(aObj+0x18u);
                const uint32_t distAb = b36_sse_add(b36_sse_mul(az,az), b36_sse_add(b36_sse_mul(ay,ay), b36_sse_mul(ax,ax)));
                const uint32_t bx=m.u32(bObj+0x10u), by=m.u32(bObj+0x14u), bz=m.u32(bObj+0x18u);
                const uint32_t distBb = b36_sse_add(b36_sse_mul(bz,bz), b36_sse_add(b36_sse_mul(by,by), b36_sse_mul(bx,bx)));
                float distA, distB; memcpy(&distA,&distAb,4); memcpy(&distB,&distBb,4);
                doSwap = !(distA < distB);                                             // no-swap iff distA<distB (ordered; NaN -> swap)
            }
            if (doSwap) {                                                              // swap the two 0xc SortEntries (ea!=eb, no alias)
                const uint32_t sa0=m.u32(ea+0x0u), sa1=m.u32(ea+0x4u), sa2=m.u32(ea+0x8u);
                const uint32_t sb0=m.u32(eb+0x0u), sb1=m.u32(eb+0x4u), sb2=m.u32(eb+0x8u);
                m.st<uint32_t>(ea+0x0u,sb0); m.st<uint32_t>(ea+0x4u,sb1); m.st<uint32_t>(ea+0x8u,sb2);
                m.st<uint32_t>(eb+0x0u,sa0); m.st<uint32_t>(eb+0x4u,sa1); m.st<uint32_t>(eb+0x8u,sa2);
            }
        }
    }
}

// @fnv 0x00e61e70 args=r0x40:ffffffffffffffff,r0x40:ffffffffffffffff ret=void  hkVector4_ComputeValues(p, out). __cdecl. SSE + x87.
// Loads 3 vecs p[0]/p[0x10]/p[0x20]. edges a=p0-p2, b=p2-p1, c=p1-p0 (lane3/w dead → only cross.w=0 + unused squares).
// n=cross(b,a) [lifted shuffles 0xc9/0xd2]. len={|b|²,|a|²,|c|²,|n|²}. r=rsqrt(len); refine=(C0 - r*len*r)*(C1*r),
//   C0@0x10c71c0, C1@0x10c71d0 (.rdata, read via m). out[0..3]=refine (x87 fld/fstp passthrough), out[4]=|n|²*refine[3].
//   out[4] is the lifted's `x87_0 = X87_MUL(x87_0, x87_1)` where x87_0=lenN (loaded 00e61f55, kept as st(1)), x87_1=ref3
//   (reload of [esp+0x1c]) → b36_x87mul(lenN, ref3), larger-significand NaN with lenN the tie/left operand, then rf.
// HARNESS Q: two 0x40 float regions, no pointers/chain. `p` read-only (9 floats), `out` write-only (5 floats). Confirm r0x40:f.. each.
void hkVector4_ComputeValues_00e61e70(fnvg::Mem m, fnvg::gaddr p, fnvg::gaddr out) {
    m.touch(p+0x00u, 16); m.touch(p+0x10u, 16); m.touch(p+0x20u, 16);                 // three movaps (full-width fault fidelity)
    const uint32_t p0x=m.u32(p+0x00u), p0y=m.u32(p+0x04u), p0z=m.u32(p+0x08u);
    const uint32_t p1x=m.u32(p+0x10u), p1y=m.u32(p+0x14u), p1z=m.u32(p+0x18u);
    const uint32_t p2x=m.u32(p+0x20u), p2y=m.u32(p+0x24u), p2z=m.u32(p+0x28u);
    const uint32_t ax=b36_sse_sub(p0x,p2x), ay=b36_sse_sub(p0y,p2y), az=b36_sse_sub(p0z,p2z);  // a = p0 - p2
    const uint32_t bx=b36_sse_sub(p2x,p1x), by=b36_sse_sub(p2y,p1y), bz=b36_sse_sub(p2z,p1z);  // b = p2 - p1
    const uint32_t cx=b36_sse_sub(p1x,p0x), cy=b36_sse_sub(p1y,p0y), cz=b36_sse_sub(p1z,p0z);  // c = p1 - p0
    const uint32_t nx=b36_sse_sub(b36_sse_mul(az,by), b36_sse_mul(ay,bz));             // n = cross(b,a) = 2nd term - 1st term
    const uint32_t ny=b36_sse_sub(b36_sse_mul(ax,bz), b36_sse_mul(az,bx));
    const uint32_t nz=b36_sse_sub(b36_sse_mul(ay,bx), b36_sse_mul(ax,by));
    const uint32_t lenB=b36_sse_add(b36_sse_mul(bz,bz), b36_sse_add(b36_sse_mul(by,by), b36_sse_mul(bx,bx)));  // dot3 = z²+(y²+x²)
    const uint32_t lenA=b36_sse_add(b36_sse_mul(az,az), b36_sse_add(b36_sse_mul(ay,ay), b36_sse_mul(ax,ax)));
    const uint32_t lenC=b36_sse_add(b36_sse_mul(cz,cz), b36_sse_add(b36_sse_mul(cy,cy), b36_sse_mul(cx,cx)));
    const uint32_t lenN=b36_sse_add(b36_sse_mul(nz,nz), b36_sse_add(b36_sse_mul(ny,ny), b36_sse_mul(nx,nx)));
    auto q = [](uint32_t b){ float f=fnvg::rf(b36_pf(b)); uint32_t r; memcpy(&r,&f,4); return r; };  // x87 fld/fstp float passthrough
    const uint32_t len0=q(lenB), len1=q(lenA), len2=q(lenC), len3=q(lenN);
    const uint32_t C0_0=m.u32(0x10c71c0u), C0_1=m.u32(0x10c71c4u), C0_2=m.u32(0x10c71c8u), C0_3=m.u32(0x10c71ccu);
    const uint32_t C1_0=m.u32(0x10c71d0u), C1_1=m.u32(0x10c71d4u), C1_2=m.u32(0x10c71d8u), C1_3=m.u32(0x10c71dcu);
    auto refine = [](uint32_t len, uint32_t C0, uint32_t C1){
        const uint32_t r=b36_rsqrt(len);                                              // rsqrtps modeled as 1/sqrtf (== reference)
        const uint32_t rlenr=b36_sse_mul(b36_sse_mul(r,len), r);                       // r*len*r
        return b36_sse_mul(b36_sse_sub(C0,rlenr), b36_sse_mul(C1,r));                  // (C0 - r*len*r)*(C1*r)
    };
    const uint32_t ref0=refine(len0,C0_0,C1_0), ref1=refine(len1,C0_1,C1_1), ref2=refine(len2,C0_2,C1_2), ref3=refine(len3,C0_3,C1_3);
    m.st<uint32_t>(out+0x00u, q(ref0));                                               // out[0..3] via x87 fld/fstp
    m.st<uint32_t>(out+0x04u, q(ref1));
    m.st<uint32_t>(out+0x08u, q(ref2));
    m.st<uint32_t>(out+0x0cu, q(ref3));
    const double o4d = b36_x87mul(b36_pf(lenN), b36_pf(ref3));                        // X87_MUL: x87_0=lenN (tie/left), x87_1=ref3
    float o4f = fnvg::rf(o4d); uint32_t o4b; memcpy(&o4b,&o4f,4);
    m.st<uint32_t>(out+0x10u, o4b);                                                   // out[4] = |n|² * refine[3]
}

// @fnv 0x00e31650 args=i,r0x40:p,f,f chain ret=void  FillInterpolatedValues(count, array, first, last). __cdecl. x87.
// values = *array. values[0]=first, values[count]=last (x87 fld/fst passthrough). interior values[k] (k=1..count-1):
//   (double)k / (float)count * (last - first) + first, every x87 line rewritten to X87_* (b36_x87div/mul/sub/add).
//   Lifted 4x-unrolls + a tail loop, both computing the identical per-element formula → collapsed to one k-loop here.
//   Boundary stores first (values[0], then values[count]) to match the lifted's fault order (values[count] OOB faults early).
// HARNESS Q: one region param `array` (float**, 0x40, word0=p → values buffer via chain); count=i (loop bound + values[count] index),
//   first/last = f (random floats incl. NaN). Please confirm r0x40:p + chain is the right shape for the float** and count=i.
void FillInterpolatedValues_00e31650(fnvg::Mem m, int32_t count, fnvg::gaddr array, float first, float last) {
    const fnvg::gaddr values = m.u32(array);                                          // *array
    auto stf = [](double d){ float f=fnvg::rf(d); uint32_t b; memcpy(&b,&f,4); return b; };  // (float) store / x87 passthrough
    const double dFirst = (double)first, dLast = (double)last;
    m.st<uint32_t>(values + 0x0u, stf(dFirst));                                        // values[0] = first
    m.st<uint32_t>(values + (uint32_t)count*4u, stf(dLast));                           // values[count] = last (OOB-faults if count bad)
    const double dDiff  = b36_x87sub(dLast, dFirst);                                   // last - first (X87_SUB)
    const double dCount = (double)(float)count;                                        // fild count -> (float)count -> widened
    for (int32_t k = 1; k < count; ++k) {
        const double dRatio = b36_x87div((double)k, dCount);                           // (double)k / (float)count  (X87_DIV)
        const double dProd  = b36_x87mul(dRatio, dDiff);                               // * (last - first)          (X87_MUL)
        const double dRes   = b36_x87add(dProd, dFirst);                              // + first                   (X87_ADD)
        m.st<uint32_t>(values + (uint32_t)k*4u, stf(dRes));                            // values[k] = (float)result
    }
}

// @fnv 0x00e3cd50 args=i,i,i,f,r0x10:f,r0x10:f,r0x10:f ptrs=0x10 chain ret=void  CompressedChunk::ProcessState (getTriangle). __thiscall. SSE+x87.
// self (CompressedChunk, 0x20): m_offset@0x0 (16B), m_kVertices@0x10 (ptr → vertex u16 table). Inlines getVertex(idx, error, out) ×3.
// getVertex: vt=m_kVertices; v={(float)u16[vt+2*idx], (float)u16[+2], (float)u16[+4], DAT@0x1011d78(=0.0)}; out = v*error(broadcast) + m_offset.
//   u16→float via fild/fstp (exact). mul/add are SSE dest-first. m_kVertices and m_offset are RE-READ each of the 3 calls (lifted reloads them).
// HARNESS Q: self via ptrs=0x10 (m_kVertices chained to the u16 vertex table); i0/i1/i2=i (u16-table byte index*2; OOB→fault both sides),
//   error=f (broadcast, may be NaN), v0/v1/v2 = three 0x10 output regions (movaps store). Confirm ptrs=0x10 + chain for self.
void ProcessState_00e3cd50(fnvg::Mem m, fnvg::gaddr self, uint32_t i0, uint32_t i1, uint32_t i2, float error,
                           fnvg::gaddr v0, fnvg::gaddr v1, fnvg::gaddr v2) {
    uint32_t err; memcpy(&err, &error, 4);                                             // error bits (broadcast to all lanes)
    auto getVertex = [&](uint32_t idx, fnvg::gaddr outp){
        const fnvg::gaddr vt = m.u32(self + 0x10u);                                    // m_kVertices (re-read each call)
        const uint32_t ux=(uint32_t)m.u16(vt + idx*2u + 0u);                           // 3 packed u16 vertex coords
        const uint32_t uy=(uint32_t)m.u16(vt + idx*2u + 2u);
        const uint32_t uz=(uint32_t)m.u16(vt + idx*2u + 4u);
        const float fx=(float)(int32_t)ux, fy=(float)(int32_t)uy, fz=(float)(int32_t)uz;  // fild/fstp (exact for u16)
        uint32_t vx,vy,vz; memcpy(&vx,&fx,4); memcpy(&vy,&fy,4); memcpy(&vz,&fz,4);
        const uint32_t vw = m.u32(0x1011d78u);                                         // w lane = DAT (0.0f)
        m.touch(self + 0x0u, 16);                                                      // m_offset movaps (full-width)
        const uint32_t o0=m.u32(self+0x0u), o1=m.u32(self+0x4u), o2=m.u32(self+0x8u), o3=m.u32(self+0xcu);
        const uint32_t r0=b36_sse_add(b36_sse_mul(vx,err), o0);                        // v*error + m_offset (dest-first)
        const uint32_t r1=b36_sse_add(b36_sse_mul(vy,err), o1);
        const uint32_t r2=b36_sse_add(b36_sse_mul(vz,err), o2);
        const uint32_t r3=b36_sse_add(b36_sse_mul(vw,err), o3);                        // w = 0.0*error + m_offset.w (live, stored)
        m.st<uint32_t>(outp+0x0u, r0); m.st<uint32_t>(outp+0x4u, r1);
        m.st<uint32_t>(outp+0x8u, r2); m.st<uint32_t>(outp+0xcu, r3);
    };
    getVertex(i0, v0);
    getVertex(i1, v1);
    getVertex(i2, v2);
}

// @fnv 0x00e54930 args=r0x40:p,i chain ret=int  hkaNURBS_MinIndex(arr, len) -> int. __cdecl. x87.
// values = *arr. Returns the index of the minimum float in values[0..len-1] (first/lowest index on ties); -1 if len<=0.
// x87 FCOM(minimum, candidate) + test ah,0x41 + jne-skip → update iff candidate < minimum ORDERED (NaN → no update).
//   Only minimumIndex (int) is returned (minimum is internal, never stored/compared as bytes), so plain C++ `<` matches exactly — no rf.
//   Exe 4x-unrolls + a tail loop, both the same per-element compare+update → collapsed to one ascending k-loop (order preserves tie→lowest).
// HARNESS Q: arr = r0x40 region, word0=p (the float* values buffer) via chain; len=i (loop bound; large → values[len-1] OOB faults both sides).
int32_t MinIndex_00e54930(fnvg::Mem m, fnvg::gaddr arr, int32_t len) {
    if (len <= 0) return -1;                                                           // len<=0 → -1
    const fnvg::gaddr values = m.u32(arr);                                             // *arr
    m.touch(values + 0x0u, 4);                                                         // exe fld [edi] (values[0]) unconditional once len>0; touch so -O2 can't drop it when len==1
    float minimum; { uint32_t b=m.u32(values + 0x0u); memcpy(&minimum,&b,4); }         // values[0]
    int32_t minimumIndex = 0;
    for (int32_t k = 1; k < len; ++k) {
        float cand; { uint32_t b=m.u32(values + (uint32_t)k*4u); memcpy(&cand,&b,4); } // values[k]
        if (cand < minimum) { minimum = cand; minimumIndex = k; }                      // ordered < (NaN → skip)
    }
    return minimumIndex;
}

// @fnv 0x00cc1420 args=r0xc0:f,r0x80:iiiiiipi,i ptrs=0xc,0x14 size=0x18 ints=0x8 chain ret=void  bhkPoseArray_CreatePoseForRagdoll(apPoseTransfA, apSkeleton, uiPoseIdx). __thiscall. SSE copy (no FP math).
// self Q1420Helper(0x18): unk08@8 (j-loop count), unk0C@0xc (ptr→ name list = char*[]), unk14@0x14 (ptr→ pose array).
// For each bone i<apSkeleton->unk1C: name = (apSkeleton->unk18[i].unk00) & ~1; strcmp name against self->unk0C[j] for j<unk08;
//   on first match, copy self->unk14[uiPoseIdx]->unk04[j-1] (hkMatrix3, 3×16B columns) into apPoseTransfA[i].
// Re-reads each iter (lifted reloads): apSkeleton->unk18, self->unk08, self->unk0C (per j). count read once (cached in a stack slot).
// HARNESS Q (engine-port please verify): self has TWO chained pointers (unk0C@0xc, unk14@0x14) — is `ptrs=0xc,0x14` the right multi-ptr
//   self syntax? apSkeleton = r0x80 (unk18 ptr@0x18 → bone array of 8B {char*,x}; unk1C@0x1c = count). apPoseTransfA = r0xc0 output
//   (4 hkMatrix3). Deep chains: name list → strings, pose array → pose → unk04 → matrix. strcmp on random pool strings ~never matches
//   (copy path = coverage gap) but the chain reads/faults must line up. uiPoseIdx = i.
void CreatePoseForRagdoll_00cc1420(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apPoseTransfA, fnvg::gaddr apSkeleton, int32_t uiPoseIdx) {
    const int32_t count = (int32_t)m.u32(apSkeleton + 0x1cu);                          // apSkeleton->unk1C (read once)
    for (int32_t i = 0; i < count; ++i) {
        const fnvg::gaddr boneArr = m.u32(apSkeleton + 0x18u);                         // apSkeleton->unk18 (re-read each iter)
        const fnvg::gaddr rawName = m.u32(boneArr + (uint32_t)i*8u);                   // unk18[i].unk00
        const fnvg::gaddr name = rawName & 0xfffffffeu;                                // & ~1
        const uint32_t unk08 = m.u32(self + 0x8u);                                     // self->unk08 (re-read each iter)
        bool found = false;
        uint32_t j = 0;
        for (; j < unk08; ++j) {
            if (found) break;                                                         // break at top once matched
            const fnvg::gaddr nameList = m.u32(self + 0xcu);                           // self->unk0C (re-read each j)
            const fnvg::gaddr cand = m.u32(nameList + j*4u);                           // unk0C[j]
            fnvg::gaddr a = name, b = cand;                                            // strcmp(name, cand): reads a[k] then b[k]
            bool eq = false;
            for (;;) {
                const uint8_t ca = m.u8(a), cb = m.u8(b);
                if (ca != cb) { eq = false; break; }
                if (ca == 0)  { eq = true;  break; }                                   // both terminators → equal
                a += 1u; b += 1u;
            }
            if (eq) found = true;
        }
        if (found) {                                                                  // matched at j-1
            const fnvg::gaddr poseArr = m.u32(self + 0x14u);                           // self->unk14
            const fnvg::gaddr pose    = m.u32(poseArr + (uint32_t)uiPoseIdx*4u);       // unk14[uiPoseIdx]
            const fnvg::gaddr matArr  = m.u32(pose + 0x4u);                            // pose->unk04
            const fnvg::gaddr src = matArr + (j - 1u)*48u;                             // unk04[j-1] (48B hkMatrix3)
            const fnvg::gaddr out = apPoseTransfA + (uint32_t)i*48u;                   // apPoseTransfA[i]
            auto copycol = [&](fnvg::gaddr sc, fnvg::gaddr dc){                        // movaps load + store, 16B
                m.touch(sc, 16);
                const uint32_t l0=m.u32(sc+0u), l1=m.u32(sc+4u), l2=m.u32(sc+8u), l3=m.u32(sc+12u);
                m.st<uint32_t>(dc+0u,l0); m.st<uint32_t>(dc+4u,l1); m.st<uint32_t>(dc+8u,l2); m.st<uint32_t>(dc+12u,l3);
            };
            copycol(src+0x00u, out+0x00u);                                             // column 0
            copycol(src+0x10u, out+0x10u);                                             // column 1
            copycol(src+0x20u, out+0x20u);                                             // column 2
        }
    }
}

// @fnv 0x00dad860 regs=eax,ecx,edi args=r0x120:f,r0x8:iy,r0x30:f ret=int  hkGskManifold_convertEdgePoint(work, point, out) -> int. custom regs (work=eax, point=ecx, out=edi). SSE+x87.
//   (point word1 = `y` byte-fields so all three index bytes @+4/+5/+6 vary; plain `i` leaves bytes 5/6 ~0 and barely moves a1/b0.)
// Vertices a0/a1/b0 at work + point.byte[4]/[5]/[6] (byte offsets 0..255, in-bounds for work 0x120). edge=a1-a0, d1=a1-b0, d0=b0-a0, cross=edge×d1.
// dots = dot3_3vs3(d1,edge, d0,edge, cross,cross): dots.x=dot3(d1,edge), dots.y=dot3(d0,edge), dots.w = c²w+(c²w+c²y) (lifted's lane-3 pack). dots.z unused (skipped; cross.x/.z dead → skipped).
// out.m_kTriangleNormal(@+0x20) = work.m_kFirstBasisVector(@+0x100) ALWAYS. Return 1 (no contact) if: (minSep*lenSq < dots.w) ordered [x87 FCOM parity: jnp → ret1], OR dots.x<0 OR dots.y<0 [cmpltps].
//   minSep @work+0x11c, lenSq=|edge|². The fmul is X87_MUL (b36_x87mul). Else return 0 + write contactPos(@+0) = (DAT-t)*a1 + t*a0 (t=dots.x/(dots.x+dots.y), DAT{1,1,1,1}@0x10ec7f0), hitNormal(@+0x10)=contactPos-b0.
// HARNESS Q (engine-port please verify): regs=eax,ecx,edi (work/point/out), work=r0x120:f (vertices reachable at work+byte, basis@0x100, minSep@0x11c), point=r0x8:i (byte indices @+4/5/6), out=r0x30:f.
int32_t ConvertEdgePoint_00dad860(fnvg::Mem m, fnvg::gaddr work, fnvg::gaddr point, fnvg::gaddr out) {
    const uint32_t vb4=(uint32_t)m.u8(point+0x4u);                                     // a0 vertex index (byte)
    m.touch(work+0x100u, 16);                                                          // m_kFirstBasisVector movaps
    const uint32_t bx=m.u32(work+0x100u), by=m.u32(work+0x104u), bz=m.u32(work+0x108u), bw=m.u32(work+0x10cu);
    const uint32_t vb5=(uint32_t)m.u8(point+0x5u), vb6=(uint32_t)m.u8(point+0x6u);      // a1, b0 indices
    m.st<uint32_t>(out+0x20u,bx); m.st<uint32_t>(out+0x24u,by);                         // out.m_kTriangleNormal = basis (always)
    m.st<uint32_t>(out+0x28u,bz); m.st<uint32_t>(out+0x2cu,bw);
    const fnvg::gaddr a1b=work+vb5, a0b=work+vb4, b0b=work+vb6;                         // lifted reads a1, a0, b0 in this order
    m.touch(a1b,16); const uint32_t a1x=m.u32(a1b+0u),a1y=m.u32(a1b+4u),a1z=m.u32(a1b+8u),a1w=m.u32(a1b+12u);
    m.touch(a0b,16); const uint32_t a0x=m.u32(a0b+0u),a0y=m.u32(a0b+4u),a0z=m.u32(a0b+8u),a0w=m.u32(a0b+12u);
    m.touch(b0b,16); const uint32_t b0x=m.u32(b0b+0u),b0y=m.u32(b0b+4u),b0z=m.u32(b0b+8u),b0w=m.u32(b0b+12u);
    const uint32_t ex=b36_sse_sub(a1x,a0x), ey=b36_sse_sub(a1y,a0y), ez=b36_sse_sub(a1z,a0z), ew=b36_sse_sub(a1w,a0w);  // edge=a1-a0
    const uint32_t d1x=b36_sse_sub(a1x,b0x), d1y=b36_sse_sub(a1y,b0y), d1z=b36_sse_sub(a1z,b0z), d1w=b36_sse_sub(a1w,b0w);  // d1=a1-b0
    const uint32_t d0x=b36_sse_sub(b0x,a0x), d0y=b36_sse_sub(b0y,a0y), d0z=b36_sse_sub(b0z,a0z);                      // d0=b0-a0 (lane3 dead)
    const uint32_t dotx=b36_sse_add(b36_sse_mul(d1z,ez), b36_sse_add(b36_sse_mul(d1y,ey), b36_sse_mul(d1x,ex)));     // dot3(d1,edge): z+(y+x)
    const uint32_t doty=b36_sse_add(b36_sse_mul(d0z,ez), b36_sse_add(b36_sse_mul(d0y,ey), b36_sse_mul(d0x,ex)));     // dot3(d0,edge)
    const uint32_t cry=b36_sse_sub(b36_sse_mul(d1x,ez), b36_sse_mul(d1z,ex));          // cross.y (edge×d1)
    const uint32_t crw=b36_sse_sub(b36_sse_mul(d1w,ew), b36_sse_mul(d1w,ew));          // cross.w (0, or NaN if inf)
    const uint32_t c2y=b36_sse_mul(cry,cry), c2w=b36_sse_mul(crw,crw);
    const uint32_t dotw=b36_sse_add(c2w, b36_sse_add(c2w, c2y));                        // dots.w = c²w+(c²w+c²y)
    const uint32_t lenSq=b36_sse_add(b36_sse_mul(ez,ez), b36_sse_add(b36_sse_mul(ey,ey), b36_sse_mul(ex,ex)));       // |edge|²
    const double dMinLenSq=b36_x87mul(b36_pf(m.u32(work+0x11cu)), b36_pf(lenSq));       // minSep * lenSq (X87_MUL)
    bool ret1 = (dMinLenSq < b36_pf(dotw));                                             // FCOM: ret1 iff minSep*lenSq < dots.w ordered (NaN→false)
    float fdotx,fdoty; memcpy(&fdotx,&dotx,4); memcpy(&fdoty,&doty,4);
    if (fdotx < 0.0f || fdoty < 0.0f) ret1 = true;                                      // cmpltps dots<0, MASK_XY
    if (ret1) return 1;
    const uint32_t sum=b36_sse_add(dotx,doty);                                          // dots.x + dots.y
    const uint32_t t=b36_sse_div(dotx,sum);                                             // t = dots.x / sum
    const uint32_t D0=m.u32(0x10ec7f0u),D1=m.u32(0x10ec7f4u),D2=m.u32(0x10ec7f8u),D3=m.u32(0x10ec7fcu);  // {1,1,1,1}
    auto interp=[&](uint32_t dat,uint32_t a1l,uint32_t a0l){ return b36_sse_add(b36_sse_mul(b36_sse_sub(dat,t),a1l), b36_sse_mul(a0l,t)); };
    const uint32_t cp0=interp(D0,a1x,a0x), cp1=interp(D1,a1y,a0y), cp2=interp(D2,a1z,a0z), cp3=interp(D3,a1w,a0w);   // contactPos=(1-t)a1+t·a0
    m.st<uint32_t>(out+0x0u,cp0); m.st<uint32_t>(out+0x4u,cp1); m.st<uint32_t>(out+0x8u,cp2); m.st<uint32_t>(out+0xcu,cp3);
    m.st<uint32_t>(out+0x10u,b36_sse_sub(cp0,b0x)); m.st<uint32_t>(out+0x14u,b36_sse_sub(cp1,b0y));                   // hitNormal=contactPos-b0
    m.st<uint32_t>(out+0x18u,b36_sse_sub(cp2,b0z)); m.st<uint32_t>(out+0x1cu,b36_sse_sub(cp3,b0w));
    return 0;
}

}  // namespace fnvg::hand
