// hkBool ported from include/hkBool.h. pdb: class hkBool, size 0x1, 1 member.
// A one-byte char wrapper; size/layout identical under ILP32 and LP64.
#ifndef FNV_HKBOOL_H
#define FNV_HKBOOL_H

namespace fnv {

class hkBool
{
public:
    char m_cBooleanValue;   // 0x00

    hkBool() = default;
    hkBool(bool b) : m_cBooleanValue(static_cast<char>(b)) {}
    hkBool(char b) : m_cBooleanValue(b) {}

    operator bool() const { return m_cBooleanValue != 0; }
    hkBool& operator=(bool b) { m_cBooleanValue = static_cast<char>(b); return *this; }
};

static_assert(sizeof(hkBool) == 0x1, "hkBool is a single char");

}  // namespace fnv

#endif  // FNV_HKBOOL_H
