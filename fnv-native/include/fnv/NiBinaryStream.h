// Minimal portable stand-in for NiStream / NiBinaryStream. The decomp reaches the stream's reader by casting NiStream
// to a 0x250-byte fake struct and loading the pointer at +0x24c (S_00a59a30_Stream) or +0x250 (S_00a59a90_Bin), then
// calling a function pointer stored at +0xc of that object. Here it is an interface with typed Read/Write; the .nif
// byte order (little-endian, 4-byte floats) is what the endian helpers below enforce.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace fnv {

class NiBinaryStream
{
public:
    virtual ~NiBinaryStream() = default;
    virtual size_t ReadBytes(void* p, size_t n) = 0;
    virtual size_t WriteBytes(const void* p, size_t n) = 0;

    // Little-endian on disk; the host is little-endian on x86_64 and aarch64 (Switch), so this is a memcpy.
    void Read(float* f) { m_uiAbsoluteCurrentPos += static_cast<uint32_t>(ReadBytes(f, sizeof(float))); }
    void Write(const float* f) { m_uiAbsoluteCurrentPos += static_cast<uint32_t>(WriteBytes(f, sizeof(float))); }

    uint32_t m_uiAbsoluteCurrentPos = 0;
};

// In-memory stream for tests and for loading from an already-read file buffer.
class NiMemStream final : public NiBinaryStream
{
public:
    std::vector<unsigned char> m_kData;
    size_t m_uiReadPos = 0;

    size_t ReadBytes(void* p, size_t n) override
    {
        if (m_uiReadPos + n > m_kData.size())
            n = m_kData.size() - m_uiReadPos;
        std::memcpy(p, m_kData.data() + m_uiReadPos, n);
        m_uiReadPos += n;
        return n;
    }
    size_t WriteBytes(const void* p, size_t n) override
    {
        const unsigned char* b = static_cast<const unsigned char*>(p);
        m_kData.insert(m_kData.end(), b, b + n);
        return n;
    }
};

static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "file formats are little-endian; add byte swaps for BE hosts");

}  // namespace fnv
