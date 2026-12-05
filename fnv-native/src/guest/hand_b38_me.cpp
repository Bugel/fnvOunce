// Guest-layout hand-port batch 38 (Claude's set) — x86-EXACT (option B): SSE dest-first NaN + 0xffc00000 default; x87
// larger-significand NaN (tie->dest) + 0xfff8...; minps/maxps keep the SOURCE on any NaN; fld/fstp passthrough quiets sNaN
// via rf(); dead/masked lanes zero-init; never-cache (re-read reloaded fields AND fields reloaded mid-sequence when a store
// could alias them; full-width movaps via m.touch); regs= only when the lifted TAKES a register; a dereferenced pointer ARG
// is a REGION r0xNN:kind + chain (never bare p); ptrs= shapes self only; `d`=double arg, `l`=lane-index(0..3), `y`=packed byte word;
// CRT transcendentals -> host libm; rcpps/rsqrt modeled EXACT (reference does too). Ground truth = guest_hand_batch38.md. g++ 14.2 x86-64 -O2.
#include "fnvg/guest.h"
#include <math.h>
#include <string.h>

namespace fnvg::hand {

using fnvg::rf;

static inline bool   b38_dnan(double d){ uint64_t u; memcpy(&u,&d,8); return (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
static inline double b38_x87pick(double a, double b){
    uint64_t ba, bv; memcpy(&ba,&a,8); memcpy(&bv,&b,8);
    const bool na = b38_dnan(a), nb = b38_dnan(b);
    uint64_t w = (na && nb) ? (((bv & 0x000fffffffffffffull) > (ba & 0x000fffffffffffffull)) ? bv : ba) : (na ? ba : bv);
    w |= 0x0008000000000000ull; double r; memcpy(&r,&w,8); return r;
}
static inline double b38_x87fix(double r){ if (b38_dnan(r)){ uint64_t w=0xfff8000000000000ull; double d; memcpy(&d,&w,8); return d; } return r; }
static inline double b38_x87mul(double a, double b){ return (b38_dnan(a)||b38_dnan(b)) ? b38_x87pick(a,b) : b38_x87fix(a*b); }
static inline double b38_x87add(double a, double b){ return (b38_dnan(a)||b38_dnan(b)) ? b38_x87pick(a,b) : b38_x87fix(a+b); }
static inline double b38_x87sub(double a, double b){ return (b38_dnan(a)||b38_dnan(b)) ? b38_x87pick(a,b) : b38_x87fix(a-b); }
static inline double b38_x87div(double a, double b){ return (b38_dnan(a)||b38_dnan(b)) ? b38_x87pick(a,b) : b38_x87fix(a/b); }

static inline bool     b38_fnan(float f){ uint32_t u; memcpy(&u,&f,4); return (u & 0x7fffffffu) > 0x7f800000u; }
static inline uint32_t b38_sse(uint32_t da, uint32_t sb, int op){
    float a, b; memcpy(&a,&da,4); memcpy(&b,&sb,4);
    if (b38_fnan(a)) return da | 0x00400000u;
    if (b38_fnan(b)) return sb | 0x00400000u;
    const float r = (op == 0) ? (a + b) : (op == 1) ? (a - b) : (op == 2) ? (a * b) : (a / b);
    if (b38_fnan(r)) return 0xffc00000u;
    uint32_t rb; memcpy(&rb,&r,4); return rb;
}
static inline uint32_t b38_sse_add(uint32_t a, uint32_t b){ return b38_sse(a,b,0); }
static inline uint32_t b38_sse_sub(uint32_t a, uint32_t b){ return b38_sse(a,b,1); }
static inline uint32_t b38_sse_mul(uint32_t a, uint32_t b){ return b38_sse(a,b,2); }
static inline uint32_t b38_sse_div(uint32_t a, uint32_t b){ return b38_sse(a,b,3); }
static inline uint32_t b38_minps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a < b) ? dst : src; }
static inline uint32_t b38_maxps(uint32_t dst, uint32_t src){ float a,b; memcpy(&a,&dst,4); memcpy(&b,&src,4); return (a > b) ? dst : src; }
static inline uint32_t b38_rsqrt(uint32_t xb){ float x; memcpy(&x,&xb,4); if (b38_fnan(x)) return xb | 0x00400000u; const float r = 1.0f / sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b38_rcp(uint32_t sb){ float s; memcpy(&s,&sb,4); if (b38_fnan(s)) return sb | 0x00400000u; const float r = 1.0f / s; uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline uint32_t b38_sqrtss(uint32_t xb){ float x; memcpy(&x,&xb,4); if (b38_fnan(x)) return xb | 0x00400000u; if (x < 0.0f) return 0xffc00000u; const float r = sqrtf(x); uint32_t rb; memcpy(&rb,&r,4); return rb; }
static inline double   b38_pf(uint32_t bits){ float f; memcpy(&f,&bits,4); return (double)f; }
// bitwise lane select: (mask & value) | (~mask & old)  — andps/andnps/orps, no NaN quieting (pure bits).
static inline uint32_t b38_bsel(uint32_t mask, uint32_t value, uint32_t old){ return (mask & value) | (~mask & old); }

// @fnv 0x00c5b5d0 size=0x4a ret=int  BSPortalGraph_GetAlwaysRenderArrayCount() -> *(u16*)(this+0x48). __thiscall.
int32_t GetAlwaysRenderArrayCount_00c5b5d0(fnvg::Mem m, fnvg::gaddr self) {
    return (int32_t)(uint32_t)m.u16(self + 0x48u);                                     // movzx (zero-extended)
}

// @fnv 0x0043c530 args=i ret=int  BSEntryMap_KeyToHashIndex(uiValue) -> (uiValue >> 4) % 1001. __cdecl.
int32_t KeyToHashIndex_0043c530(fnvg::Mem m, uint32_t uiValue) {
    (void)m;
    return (int32_t)(((uiValue >> 4) % 1001u));                                        // div by 0x3e9 (const, no trap)
}

// @fnv 0x008d7dc0 args=i ret=void  LowProcess::SetCurrentBoundObject(apBoundObject). __thiscall. *(this+0x34) = apBoundObject.
void SetCurrentBoundObject_008d7dc0(fnvg::Mem m, fnvg::gaddr self, int32_t apBoundObject) {
    m.st<uint32_t>(self + 0x34u, (uint32_t)apBoundObject);
}

// @fnv 0x008d7f00 args=f size=0xa8 ret=void  LowProcess_SetEssentialDownTimer(afvalue). __thiscall. *(float*)(this+0xa4) = afvalue (fld/fstp).
void SetEssentialDownTimer_008d7f00(fnvg::Mem m, fnvg::gaddr self, float afvalue) {
    float f = fnvg::rf((double)afvalue); uint32_t b; memcpy(&b,&f,4);                   // x87 passthrough (quiet sNaN)
    m.st<uint32_t>(self + 0xa4u, b);
}

// @fnv 0x00dee840 args=r0x1:i ret=int  hkpPointToPathConstraintData_isValid() const -> (m_18!=0 && m_20!=0). __thiscall + sret.
int32_t isValid_00dee840(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr sret) {
    const uint8_t r = (m.u32(self + 0x18u) != 0u && m.u8(self + 0x20u) != 0u) ? 1u : 0u;  // && short-circuits m_20 read
    m.st<uint8_t>(sret, r);
    return (int32_t)sret;
}

// @fnv 0x00629e20 args=r0x10:i,i,i ret=void  UpdateFields(pObject, iValue, sValue). __thiscall (self unused). *(pObject+4)=iValue; *(short*)(pObject+8)=sValue.
void UpdateFields_00629e20(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pObject, int32_t iValue, int32_t sValue) {
    (void)self;
    m.st<uint32_t>(pObject + 0x4u, (uint32_t)iValue);
    m.st<uint16_t>(pObject + 0x8u, (uint16_t)sValue);
}

// @fnv 0x008d54e0 args=i ret=u16  GetSaveSizeFive(unused) -> (u16)(0+1+4)=5. __thiscall (self/arg unused).
uint16_t GetSaveSizeFive_008d54e0(fnvg::Mem m, fnvg::gaddr self, int32_t arg) {
    (void)m; (void)self; (void)arg;
    return (uint16_t)5u;
}

// @fnv 0x00cb3f90 args=r0x1:i,r0x1a0:iiiiiiiiiiiiiiiiiip,r0x1a0:iiiiiiiiiiiiiiiiiip chain ret=int  worldOperationUtil_less(a, b) -> bool. __cdecl + sret.
// if (!b) false; else if (!a) true; else *(a->entities.data[0]->m_uid) < *(b->...->m_uid) (unsigned, setb). Chain: self+0x48 → data ptr → [0] entity ptr → +0xd4 uid.
int32_t less_00cb3f90(fnvg::Mem m, fnvg::gaddr sret, fnvg::gaddr pObjA, fnvg::gaddr b) {
    if (b == 0u)     { m.st<uint8_t>(sret, 0u); return (int32_t)sret; }                 // !b → false
    if (pObjA == 0u) { m.st<uint8_t>(sret, 1u); return (int32_t)sret; }                 // !a → true
    const uint32_t aUid = m.u32(m.u32(m.u32(pObjA + 0x48u)) + 0xd4u);                   // a->entities.data[0]->m_uid
    const uint32_t bUid = m.u32(m.u32(m.u32(b     + 0x48u)) + 0xd4u);
    m.st<uint8_t>(sret, (aUid < bUid) ? 1u : 0u);                                       // unsigned < (setb)
    return (int32_t)sret;
}

// @fnv 0x00cb18f0 args=i ptrs=0x0 chain probe ret=int  FindSlot(key). __thiscall. hkMap linear probe. m_uiStandInValue@0 = table, m_iPairCount@8 = mod (mask).
// mod=*(this+8); if (mod>0) { table=*(this+0); index = ((uint)key>>4)*0x9e3779b1 & mod; value=table[index*2]; while(value!=-1){ if(value==key) return index; index=(index+1)&mod; value=table[index*2]; } } return mod+1.
//   table & mod are cached in-register by the exe (no reload inside the loop), so I cache them too. value re-read each iter. mask wraps index.
int32_t FindSlot_00cb18f0(fnvg::Mem m, fnvg::gaddr self, int32_t key) {
    const int32_t mod = (int32_t)m.u32(self + 0x8u);                                    // m_iPairCount (cached)
    if (mod > 0) {
        const fnvg::gaddr table = m.u32(self + 0x0u);                                   // m_uiStandInValue (cached)
        uint32_t index = (((uint32_t)key >> 4) * 0x9e3779b1u) & (uint32_t)mod;
        uint32_t value = m.u32(table + index*8u);                                       // table[index*2]
        if (value != 0xffffffffu) {
            for (;;) {
                if ((int32_t)value == key) return (int32_t)index;                       // found
                index = (index + 1u) & (uint32_t)mod;                                   // wrapping mask
                value = m.u32(table + index*8u);
                if (value == 0xffffffffu) break;
            }
        }
    }
    return mod + 1;
}

// @fnv 0x00cb1c60 args=i,i ptrs=0x0 chain probe ret=int  hkMapBase<u64>::findKey(key). __thiscall. u64 key = (key_lo, key_hi).
// count=*(this+8); if (count>0){ table=*(this+0); i = ((key_lo>>4)*0x9e3779b1) & count; loop: klo=table[i*16], khi=table[i*16+4];
//   if ((klo&khi)==-1) break (empty → not found); if (klo==key_lo && khi==key_hi) return i; i=(i+1)&count; } return count+1.
//   16-byte elements (u64 key @+0, u64 value @+8); hash uses key_lo only; table & count cached in-register (no reload), key per-slot re-read.
int32_t findKey_00cb1c60(fnvg::Mem m, fnvg::gaddr self, uint32_t key_lo, uint32_t key_hi) {
    const int32_t count = (int32_t)m.u32(self + 0x8u);                                  // m_iPairCount (cached)
    if (count > 0) {
        const fnvg::gaddr table = m.u32(self + 0x0u);                                   // m_kPrimitiveElement (cached)
        uint32_t i = (((key_lo >> 4) * 0x9e3779b1u)) & (uint32_t)count;
        for (;;) {
            const uint32_t klo = m.u32(table + i*16u);                                  // table[i].key low
            const uint32_t khi = m.u32(table + i*16u + 4u);                             // table[i].key high
            if ((klo & khi) == 0xffffffffu) break;                                      // !isValid (empty slot)
            if (klo == key_lo && khi == key_hi) return (int32_t)i;                      // equal
            i = (i + 1u) & (uint32_t)count;                                             // wrapping mask
        }
    }
    return count + 1;
}

// @fnv 0x00629f10 args=r0x40:i,i,i ptrs=0x0 chain ret=int  ProcessEntries(pValue, start, count). __thiscall. Linear search of m_vtbl[] for *pValue.
// if (count<0) count = m_uiItemCount(this+4); for (i=start; i<count; ++i) if (((int*)m_vtbl)[i] == *pValue) return i; return -1.
//   m_vtbl (this+0) AND *pValue are RE-READ each iteration (exe reloads them), count cached.
int32_t ProcessEntries_00629f10(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr pValue, int32_t start, int32_t count) {
    if (count < 0) count = (int32_t)m.u32(self + 0x4u);                                 // m_uiItemCount
    for (int32_t i = start; i < count; ++i) {
        const fnvg::gaddr table = m.u32(self + 0x0u);                                   // m_vtbl (re-read each iter)
        if ((int32_t)m.u32(table + (uint32_t)i*4u) == (int32_t)m.u32(pValue)) return i; // *pValue re-read
    }
    return -1;
}

// @fnv 0x00cb1cb0 args=i,i,i,i ptrs=0x0 chain probe ret=i64  hkMapBase<u64>::getWithDefault(key, def). __thiscall. Returns u64 (edx:eax).
// Same probe as findKey; on match return table[i].val (u64 @ i*16+8); on empty-slot/no-count return def. key=(key_lo,key_hi), def=(def_lo,def_hi).
uint64_t getWithDefault_00cb1cb0(fnvg::Mem m, fnvg::gaddr self, uint32_t key_lo, uint32_t key_hi, uint32_t def_lo, uint32_t def_hi) {
    const int32_t count = (int32_t)m.u32(self + 0x8u);
    if (count > 0) {
        const fnvg::gaddr table = m.u32(self + 0x0u);
        uint32_t i = (((key_lo >> 4) * 0x9e3779b1u)) & (uint32_t)count;
        for (;;) {
            const uint32_t klo = m.u32(table + i*16u);
            const uint32_t khi = m.u32(table + i*16u + 4u);
            if ((klo & khi) == 0xffffffffu) break;                                      // empty slot
            if (klo == key_lo && khi == key_hi) {                                       // match → return val
                const uint32_t vlo = m.u32(table + i*16u + 0x8u);
                const uint32_t vhi = m.u32(table + i*16u + 0xcu);
                return ((uint64_t)vhi << 32) | vlo;
            }
            i = (i + 1u) & (uint32_t)count;
        }
    }
    return ((uint64_t)def_hi << 32) | def_lo;
}

// @fnv 0x00cb74d0 args=r0xd0:iiiiiiiiiiiip,r0x40:i chain ret=void  Stats::AccumulateStats(apHolder, aiStats). __thiscall.
// if (apHolder->box(+0x30)) { maxv=max(maxv, aiStats[0]); maxv=max(maxv, aiStats[1]) [signed]; sum0+=aiStats[1]; sum1+=aiStats[2]; sum2+=aiStats[3];
//   box: nc=(u16)box.c(+0x18)+aiStats[3]; na=(u16)box.a(+0x14)+aiStats[1]; box.b(+0x16) += (u16)aiStats[2]; box.c=(u16)nc; box.a=(u16)na; maxv=max(maxv, (u16)box.a). } (self: maxv@8,sum0@0xc,sum1@0x10,sum2@0x14; u16 box fields)
void AccumulateStats_00cb74d0(fnvg::Mem m, fnvg::gaddr self, fnvg::gaddr apHolder, fnvg::gaddr aiStats) {
    if (m.u32(apHolder + 0x30u) != 0u) {
        int32_t maxv = (int32_t)m.u32(self + 0x8u);
        const int32_t s0 = (int32_t)m.u32(aiStats + 0x0u);
        maxv = (maxv > s0) ? maxv : s0; m.st<uint32_t>(self + 0x8u, (uint32_t)maxv);    // max(maxv, aiStats[0])
        const int32_t s1 = (int32_t)m.u32(aiStats + 0x4u);
        maxv = (maxv > s1) ? maxv : s1; m.st<uint32_t>(self + 0x8u, (uint32_t)maxv);    // max(maxv, aiStats[1])
        m.st<uint32_t>(self + 0xcu, m.u32(self + 0xcu) + m.u32(aiStats + 0x4u));        // sum0 += aiStats[1]
        m.st<uint32_t>(self + 0x10u, m.u32(self + 0x10u) + m.u32(aiStats + 0x8u));      // sum1 += aiStats[2]
        m.st<uint32_t>(self + 0x14u, m.u32(self + 0x14u) + m.u32(aiStats + 0xcu));      // sum2 += aiStats[3]
        const fnvg::gaddr box = m.u32(apHolder + 0x30u);
        const uint32_t nc = (uint32_t)m.u16(box + 0x18u) + m.u32(aiStats + 0xcu);       // box.c + aiStats[3]
        const uint32_t na = (uint32_t)m.u16(box + 0x14u) + m.u32(aiStats + 0x4u);       // box.a + aiStats[1]
        m.st<uint16_t>(box + 0x16u, (uint16_t)((uint32_t)m.u16(box + 0x16u) + (uint32_t)m.u16(aiStats + 0x8u)));  // box.b += (u16)aiStats[2]
        m.st<uint16_t>(box + 0x18u, (uint16_t)nc);                                      // box.c = nc
        m.st<uint16_t>(box + 0x14u, (uint16_t)na);                                      // box.a = na
        const int32_t a = (int32_t)(uint32_t)m.u16(m.u32(apHolder + 0x30u) + 0x14u);    // (u16)box.a (updated), re-read box
        const int32_t cur = (int32_t)m.u32(self + 0x8u);                                // RE-READ self+8 (box store may alias it)
        maxv = (cur > a) ? cur : a; m.st<uint32_t>(self + 0x8u, (uint32_t)maxv);        // max(cur, box.a) — tie→a (jle)
    }
}

// @fnv 0x00cb19b0 args=i ptrs=0x0 chain probe ret=void  hkMapBase::RemoveEntry(it). __thiscall. Open-addressing remove + backward-shift rehash. u32 key/val, 8-byte elements.
// i=it; --m_iCapacityFlags(this+4); table[i].key=-1 (invalidate). lo=(i+mod)&mod; while(isValid(table[lo].key)) lo=(lo+mod)&mod; lo=(lo+1)&mod. empty=i; i=(i+1)&mod;
// while(isValid(table[i].key)) { hash=((table[i].key>>4)*0x9e3779b1)&mod; skip if (i>=lo && hash>empty) || (i<empty && (hash>empty||hash<=i)) || (hash>empty && hash<lo) [UNSIGNED];
//   else { table[empty]=table[i]; table[i].key=-1; empty=i; } i=(i+1)&mod; }  mod(this+8) & table(this+0) constant but re-read like the exe. `it` is the index (not a region).
void RemoveEntry_00cb19b0(fnvg::Mem m, fnvg::gaddr self, int32_t it) {
    const uint32_t mod = m.u32(self + 0x8u);                                            // m_iPairCount (mask, constant)
    m.st<uint32_t>(self + 0x4u, m.u32(self + 0x4u) - 1u);                               // --m_iCapacityFlags
    { const fnvg::gaddr t0 = m.u32(self + 0x0u); m.st<uint32_t>(t0 + (uint32_t)it*8u, 0xffffffffu); }  // table[it].key = -1
    const fnvg::gaddr table = m.u32(self + 0x0u);                                       // re-read (ebx)
    uint32_t lo = ((uint32_t)it + mod) & mod;
    if (m.u32(table + lo*8u) != 0xffffffffu) {                                          // while isValid(table[lo].key)
        for (;;) { lo = (lo + mod) & mod; if (m.u32(table + lo*8u) == 0xffffffffu) break; }
    }
    lo = (lo + 1u) & mod;
    uint32_t empty = (uint32_t)it;                                                      // the invalidated slot
    uint32_t i = ((uint32_t)it + 1u) & mod;
    if (m.u32(table + i*8u) != 0xffffffffu) {                                           // while isValid(table[i].key)
        for (;;) {
            const fnvg::gaddr tbl = m.u32(self + 0x0u);                                 // re-read table (ebx)
            const uint32_t keyI = m.u32(tbl + i*8u);                                    // table[i].key (ebp)
            const uint32_t hash = ((keyI >> 4) * 0x9e3779b1u) & mod;
            bool skip = false;                                                          // the three UNSIGNED skip conditions
            if (i >= lo && hash > empty) skip = true;
            else if (i < empty && (hash > empty || hash <= i)) skip = true;
            else if (hash > empty && hash < lo) skip = true;
            if (!skip) {                                                                // relocate table[i] → table[empty]
                m.st<uint32_t>(tbl + empty*8u, keyI);                                   // table[empty].key = table[i].key
                const fnvg::gaddr t2 = m.u32(self + 0x0u);
                m.st<uint32_t>(t2 + empty*8u + 4u, m.u32(t2 + i*8u + 4u));              // table[empty].val = table[i].val
                const fnvg::gaddr t3 = m.u32(self + 0x0u);
                m.st<uint32_t>(t3 + i*8u, 0xffffffffu);                                 // table[i].key = -1
                empty = i;
            }
            const uint32_t modT = m.u32(self + 0x8u);                                   // re-read mod (esi)
            const fnvg::gaddr t4 = m.u32(self + 0x0u);                                  // re-read table (eax)
            i = (i + 1u) & modT;
            if (m.u32(t4 + i*8u) == 0xffffffffu) break;
        }
    }
}

// @fnv 0x00cb1d20 args=i ptrs=0x0 chain probe ret=void  hkMapBaseU64::remove(aiIndex). __thiscall. u64 remove + backward-shift rehash. 16-byte elements (u64 key @0, u64 val @8).
// Same logic as RemoveEntry but u64: key=(lo@0,hi@4), isValid=(lo&hi)!=-1, invalidate sets both to -1, hash on key_lo; val=(lo@8,hi@0xc) also moved. --m_iCapacityFlags via += -1.
void remove_00cb1d20(fnvg::Mem m, fnvg::gaddr self, int32_t aiIndex) {
    const fnvg::gaddr t0 = m.u32(self + 0x0u);
    m.st<uint32_t>(self + 0x4u, m.u32(self + 0x4u) - 1u);                               // --m_iCapacityFlags (+= -1)
    m.st<uint32_t>(t0 + (uint32_t)aiIndex*16u + 0u, 0xffffffffu);                       // table[i].key_lo = -1
    m.st<uint32_t>(t0 + (uint32_t)aiIndex*16u + 4u, 0xffffffffu);                       // table[i].key_hi = -1
    uint32_t mod = m.u32(self + 0x8u);
    const fnvg::gaddr t1 = m.u32(self + 0x0u);                                          // re-read (edi)
    uint32_t lo = ((uint32_t)aiIndex + mod) & mod;
    for (;;) {                                                                          // while isValid(table[lo].key): lo=(lo+mod)&mod
        if ((m.u32(t1 + lo*16u) & m.u32(t1 + lo*16u + 4u)) == 0xffffffffu) break;
        lo = (lo + mod) & mod;
    }
    lo = (lo + 1u) & mod;
    uint32_t empty = (uint32_t)aiIndex;
    uint32_t i = (uint32_t)aiIndex;
    for (;;) {
        const fnvg::gaddr tbl = m.u32(self + 0x0u);                                     // re-read table (edi, L_1d67)
        i = (i + 1u) & mod;
        const uint32_t klo = m.u32(tbl + i*16u);
        const uint32_t khi = m.u32(tbl + i*16u + 4u);
        if ((klo & khi) == 0xffffffffu) break;                                          // isValid false → exit
        const uint32_t hash = ((m.u32(tbl + i*16u) >> 4) * 0x9e3779b1u) & mod;          // key_lo re-read for hash
        bool skip = false;
        if (i >= lo && hash > empty) skip = true;
        else if (i < empty && (hash > empty || hash <= i)) skip = true;
        else if (hash > empty && hash < lo) skip = true;
        if (!skip) {                                                                    // relocate table[i] → table[empty]
            m.st<uint32_t>(tbl + empty*16u + 0u, m.u32(tbl + i*16u));                   // key_lo
            m.st<uint32_t>(tbl + empty*16u + 4u, khi);                                  // key_hi (ebp)
            const fnvg::gaddr t2 = m.u32(self + 0x0u);
            m.st<uint32_t>(t2 + empty*16u + 8u, m.u32(t2 + i*16u + 8u));                // val_lo
            m.st<uint32_t>(t2 + empty*16u + 0xcu, m.u32(t2 + i*16u + 0xcu));            // val_hi
            const fnvg::gaddr t3 = m.u32(self + 0x0u);
            m.st<uint32_t>(t3 + i*16u + 0u, 0xffffffffu);                               // table[i].key_lo = -1
            m.st<uint32_t>(t3 + i*16u + 4u, 0xffffffffu);                               // table[i].key_hi = -1
            empty = i;
        }
        mod = m.u32(self + 0x8u);                                                       // re-read mod (L_1de5)
    }
}

// @fnv 0x00cb4080 regs=ecx,esi,edi,stack,stack args=i,r0x20:pi,r0x40:p,r0x10:p,r0xd40:i chain ret=void  MarkIndexedValues(count, list, out, chain, ctx). __cdecl (count=ecx, list=esi, out=edi, chain/ctx on stack).
// for i<count: (*out)[i]=0. for j<list->m_uiItemCount(+4): item=list->m_data(+0)[j]; a=Dec(item.f_ec, ctx[0x306]); c=Dec(item.f_ea, ctx[0x305]); a&=0x7f; c&=0x7f; if(c>a)a=c; if(a<=5) (*out)[(**chain)[j]]=1.
//   Dec(field_u16, ctxB) = ((field>>14)==ctxB) ? (field>>7) : field. *out, list->m_data, m_uiItemCount re-read each iter. idx chain = chain→*→*→int[].
void MarkIndexedValues_00cb4080(fnvg::Mem m, int32_t count, fnvg::gaddr list, fnvg::gaddr out, fnvg::gaddr chain, fnvg::gaddr ctx) {
    for (int32_t i = 0; i < count; ++i) {
        const fnvg::gaddr outArr = m.u32(out);                                          // *out (re-read each iter)
        m.st<uint32_t>(outArr + (uint32_t)i*4u, 0u);
    }
    for (int32_t j = 0; j < (int32_t)m.u32(list + 0x4u); ++j) {                          // m_uiItemCount re-read each iter
        const fnvg::gaddr item = m.u32(m.u32(list + 0x0u) + (uint32_t)j*4u);             // list->m_data[j] (m_data re-read)
        const uint32_t f_ec = m.u16(item + 0xecu), ctxA = m.u8(ctx + 0x306u);
        uint32_t a = ((f_ec >> 14) == ctxA) ? (f_ec >> 7) : f_ec; a &= 0x7fu;           // Dec(f_ec, ctx[0x306])
        const uint32_t f_ea = m.u16(item + 0xeau), ctxC = m.u8(ctx + 0x305u);
        uint32_t c = ((f_ea >> 14) == ctxC) ? (f_ea >> 7) : f_ea; c &= 0x7fu;           // Dec(f_ea, ctx[0x305])
        if ((int32_t)c > (int32_t)a) a = c;
        if ((int32_t)a <= 5) {
            const uint32_t idx = m.u32(m.u32(m.u32(chain)) + (uint32_t)j*4u);            // (*(*chain))[j]
            const fnvg::gaddr outArr = m.u32(out);                                       // *out (re-read)
            m.st<uint32_t>(outArr + idx*4u, 1u);
        }
    }
}

// @fnv 0x00cb3d10 regs=eax,ecx,stack,stack args=r0xd40:i,r0x20:pi,i,r0x1a0:i chain ret=int  findSmallSparseActiveIsland(owner, islands, islandSizeAddon, islandToIgnore). __cdecl (owner=eax, islands=ecx, addon/ignore on stack).
// limit=owner->+0xb4; if (addon>=limit) return 0; if (!owner->+0xc8 byte) return 0. i=islands->m_iElementCount(+4); lo=max(i-20,0); for(--i; i>=lo; --i){ item=islands->m_data(+0)[i];
//   if (ignore!=item){ v=item->+0x4c; u=item->+0x1c; if(v<=u)v=u; if(item->+0x26 & 0xc){ if(v+addon<limit){ item->+0x25=(item->+0x25 & 0xf7)|4; return item; } } } } return 0.  (m_data read once, only when the loop runs — matches the exe)
int32_t findSmallSparseActiveIsland_00cb3d10(fnvg::Mem m, fnvg::gaddr owner, fnvg::gaddr islands, int32_t islandSizeAddon, fnvg::gaddr islandToIgnore) {
    const int32_t limit = (int32_t)m.u32(owner + 0xb4u);
    if (islandSizeAddon >= limit) return 0;                                             // addon >= limit
    if (m.u8(owner + 0xc8u) == 0u) return 0;                                            // !m_wantSimulationIslands
    int32_t i = (int32_t)m.u32(islands + 0x4u);                                         // m_iElementCount
    const int32_t t = (int32_t)((uint32_t)i - 20u);                                     // lea [ecx-0x14] wraps (32-bit), then signed test
    const int32_t lo = (t < 0) ? 0 : t;
    i = (int32_t)((uint32_t)i - 1u);                                                    // --i (dec, wrapping)
    if (i >= lo) {
        const fnvg::gaddr data = m.u32(islands + 0x0u);                                 // m_data (read once, only if loop runs)
        for (; i >= lo; i = (int32_t)((uint32_t)i - 1u)) {                              // --i wrapping
            const fnvg::gaddr item = m.u32(data + (uint32_t)i*4u);
            if (islandToIgnore != item) {
                m.touch(item + 0x4cu, 4);                                               // exe reads [+0x4c] UNCONDITIONALLY before the flags test (0xcb3d58)
                m.touch(item + 0x1cu, 4);                                               // and [+0x1c] (0xcb3d5b) — keep observable so -O2 can't sink into the flags&0xc branch
                int32_t v = (int32_t)m.u32(item + 0x4cu);                               // entities.count
                const int32_t u = (int32_t)m.u32(item + 0x1cu);                         // unk1C
                if (v <= u) v = u;                                                      // v = max(v, unk1C)
                if (m.u8(item + 0x26u) & 0xcu) {                                        // flags26 & 0xc
                    if ((int32_t)((uint32_t)v + (uint32_t)islandSizeAddon) < limit) {   // wrapping add, then signed < (found)
                        m.st<uint8_t>(item + 0x25u, (uint8_t)((m.u8(item + 0x25u) & 0xf7u) | 0x4u));  // flags25 = (flags25&0xf7)|4
                        return (int32_t)item;
                    }
                }
            }
        }
    }
    return 0;
}

// @fnv 0x00cb4120 args=r0x10:0,r0x20:4i,r0x10:2,r0x10:3,r0x10:y aux=r0x10:1,r0x400:i,r0x400:i,r0x400:i,r0x40:5,r0x100:y chain ret=void  UpdateGroupActivity(map, entries, active, sizes, flags). __cdecl, all 5 on stack.
// aux pool (engine-port fixture): map→aux0→aux1(int groups[]); entries={data→aux4,count}, aux4 words→aux5(entity, byte fields); active→aux2 & sizes→aux3 (0x400B int arrays so gen_int group indices ≤255 are mapped); flags=aux5 bytes. A DIGIT in a kindstring = "this word points to aux object N".
// for i<entries->count(+4): entity=entries->data(+0)[i]; group=(*(*map))[i]; a=Dec(entity.f_ec,flags[1]); c=Dec(entity.f_ea,flags[0]); frames=max(c,a) signed;
//   if(frames<=5) (*active)[group]=1; cnt=max(1,(int)entity.f_b0 u16) signed; (*sizes)[group]+=cnt.  Dec(field_u16,flagByte)=((field>>14)==flagByte)?(field>>7):field, &0x7f.
//   entries->data, *(*map), *active, *sizes, flags[0..1] all re-read each iter. group index from map drives the active/sizes write addresses (engine-port: size those arrays to cover groups[0..count-1]).
void UpdateGroupActivity_00cb4120(fnvg::Mem m, fnvg::gaddr map, fnvg::gaddr entries, fnvg::gaddr active, fnvg::gaddr sizes, fnvg::gaddr flags) {
    if ((int32_t)m.u32(entries + 0x4u) <= 0) return;                                    // cmp [entries+4],0; jle skip
    for (int32_t i = 0; i < (int32_t)m.u32(entries + 0x4u); ++i) {                       // count re-read each iter (cmp edx,[eax+4])
        const fnvg::gaddr entity = m.u32(m.u32(entries + 0x0u) + (uint32_t)i*4u);       // entries->data[i] (data re-read via mov eax,[eax])
        const fnvg::gaddr groupsArr = m.u32(m.u32(map));                                // *(*map) = groups array (both derefs re-read)
        const uint32_t f_ec = m.u16(entity + 0xecu), fl1 = m.u8(flags + 1u);
        uint32_t a = ((f_ec >> 14) == fl1) ? (f_ec >> 7) : f_ec; a &= 0x7fu;            // Dec(f_ec, flags[1])
        const int32_t group = (int32_t)m.u32(groupsArr + (uint32_t)i*4u);              // groups[i]
        const uint32_t f_ea = m.u16(entity + 0xeau), fl0 = m.u8(flags + 0u);
        uint32_t c = ((f_ea >> 14) == fl0) ? (f_ea >> 7) : f_ea; c &= 0x7fu;            // Dec(f_ea, flags[0])
        if ((int32_t)c > (int32_t)a) a = c;                                             // frames = max(c,a) signed (cmp ecx,eax; jle)
        if ((int32_t)a <= 5) {                                                          // cmp eax,5; jg skip
            const fnvg::gaddr activeArr = m.u32(active);                                // *active (re-read)
            m.st<uint32_t>(activeArr + (uint32_t)group*4u, 1u);                         // active[group] = 1
        }
        uint32_t cnt = m.u16(entity + 0xb0u);                                           // field_b0 u16
        if ((int32_t)cnt < 1) cnt = 1u;                                                 // cmp ecx,1; jge → max(1,cnt) signed
        const fnvg::gaddr sizesArr = m.u32(sizes);                                      // *sizes (re-read)
        m.st<uint32_t>(sizesArr + (uint32_t)group*4u, m.u32(sizesArr + (uint32_t)group*4u) + cnt);  // sizes[group] += cnt
    }
}

// @fnv 0x00cb41e0 regs=stack,stack,esi,edi args=r0x10:0,r0x10:2,r0x20:3i,r0x10:4 aux=r0x10:1,r0x400:i,r0x400:i,r0x40:5,r0x400:i,r0x100:y chain ret=void  estimateSolverSize(indexMap, counts, list, flags). mixed conv: list=esi, flags=edi (reg); indexMap,counts on stack.
// for i<list->m_uiItemCount(+4): shape=list->m_items(+0)[i]; idx=(**indexMap)[i]; (*flags)[idx]=1; n=max(1,(int)shape->u16@0xb0) signed; (*counts)[idx]+=n.
//   list->m_items & count re-read each iter; the (*flags)[idx] write happens BEFORE the shape+0xb0 read (exe order; g++ can't prove no-alias so it's preserved).
//   PROPOSED aux graph (engine-port please tune): indexMap→aux0→aux1(idx int[]); counts→aux2(int[]); list={items→aux3,count}, aux3 words→aux5(Shape, u16@0xb0); flags→aux4(int[]). idx indexes flags/counts so those arrays are 0x400B.
void estimateSolverSize_00cb41e0(fnvg::Mem m, fnvg::gaddr indexMap, fnvg::gaddr counts, fnvg::gaddr list, fnvg::gaddr flags) {
    if ((int32_t)m.u32(list + 0x4u) <= 0) return;                                       // cmp [list+4],0; jle skip
    for (int32_t i = 0; i < (int32_t)m.u32(list + 0x4u); ++i) {                          // m_uiItemCount re-read each iter (cmp eax,[esi+4])
        const fnvg::gaddr shape = m.u32(m.u32(list + 0x0u) + (uint32_t)i*4u);           // list->m_items[i] (m_items re-read via mov ecx,[esi])
        const uint32_t idx = m.u32(m.u32(m.u32(indexMap)) + (uint32_t)i*4u);            // (**indexMap)[i] = indexMap->*->*->[i]
        const fnvg::gaddr flagsArr = m.u32(flags);                                      // *flags
        m.st<uint32_t>(flagsArr + idx*4u, 1u);                                          // (*flags)[idx] = 1  (before shape+0xb0, exe order)
        uint32_t n = m.u16(shape + 0xb0u);                                             // shape->m_numShapeKeys u16
        if ((int32_t)n < 1) n = 1u;                                                    // cmp edx,1; jge → max(1,n) signed
        const fnvg::gaddr countsArr = m.u32(counts);                                    // *counts
        m.st<uint32_t>(countsArr + idx*4u, m.u32(countsArr + idx*4u) + n);              // (*counts)[idx] += n
    }
}

}  // namespace fnvg::hand
