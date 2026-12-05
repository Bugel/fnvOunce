// NiTArray<T, TAlloc> from include/NiTArray.h and nimain/nitarray.inl. In the decomp each instantiation is a separate
// explicit specialisation bound to its own address (0x004afc50, 0x004b02d0, 0x00a1e680, 0x0096ad30, ...); a native
// build needs just this one template.
//
// 32-bit layout: vptr@0, m_pBase@4, four unsigned shorts @8..0xe (16 bytes). LP64: 24 bytes. Nothing in the engine
// serialises an NiTArray as raw bytes, so only code that used raw offsets into it needs fixing.
#pragma once

#include <cstddef>
#include <new>

#include "Memory.h"

namespace fnv {

// NiTMallocInterface: raw storage for POD / pointer elements.
template <class T> struct NiTMallocInterface
{
    static T* Allocate(unsigned int n) { return static_cast<T*>(NiMalloc(sizeof(T) * n)); }
    static void Deallocate(T* p) { NiFree(p); }
};

// NiTNewInterface: elements are constructed (e.g. NiPointer<T> smart pointers).
template <class T> struct NiTNewInterface
{
    static T* Allocate(unsigned int n) { return new T[n](); }
    static void Deallocate(T* p) { delete[] p; }
};

template <class T, class TAlloc = NiTMallocInterface<T>> class NiTArray
{
public:
    explicit NiTArray(unsigned int uiMaxSize = 0, unsigned int uiGrowBy = 1)
        : m_pBase(nullptr), m_usMaxSize(static_cast<unsigned short>(uiMaxSize)), m_usSize(0), m_usESize(0),
          m_usGrowBy(static_cast<unsigned short>(uiGrowBy))
    {
        if (m_usMaxSize > 0)
            m_pBase = TAlloc::Allocate(m_usMaxSize);
    }
    virtual ~NiTArray() { TAlloc::Deallocate(m_pBase); }  // 0x009e9c60 for the pointer instantiations
    NiTArray(const NiTArray&) = delete;
    NiTArray& operator=(const NiTArray&) = delete;

    unsigned int GetSize() const { return m_usSize; }
    unsigned int GetEffectiveSize() const { return m_usESize; }
    unsigned int GetAllocatedSize() const { return m_usMaxSize; }
    unsigned int GetGrowBy() const { return m_usGrowBy; }
    void SetGrowBy(unsigned int uiGrowBy) { m_usGrowBy = static_cast<unsigned short>(uiGrowBy); }
    T* GetBase() { return m_pBase; }
    T& GetAt(unsigned int i) { return m_pBase[i]; }
    const T& GetAt(unsigned int i) const { return m_pBase[i]; }

    // 0x0096ae90 / 0x00a1e680: keeps m_usESize = number of non-null slots.
    void SetAt(unsigned int i, const T& kElem)
    {
        if (i >= m_usSize)
        {
            m_usSize = static_cast<unsigned short>(i + 1);
            if (kElem != T(0))
                m_usESize++;
        }
        else if (kElem != T(0))
        {
            if (m_pBase[i] == T(0))
                m_usESize++;
        }
        else if (m_pBase[i] != T(0))
        {
            m_usESize--;
        }
        m_pBase[i] = kElem;
    }

    // 0x00470000 / 0x004b02d0
    unsigned int SetAtGrow(unsigned int i, const T& kElem)
    {
        if (i >= m_usMaxSize)
            SetSize(i + m_usGrowBy);
        SetAt(i, kElem);
        return i;
    }

    // 0x004afc50
    unsigned int Add(const T& kElem) { return SetAtGrow(m_usSize, kElem); }

    // 0x00869260
    T RemoveAt(unsigned int i)
    {
        if (i >= m_usSize)
            return T(0);
        T kElem = m_pBase[i];
        m_pBase[i] = T(0);
        if (kElem != T(0))
            m_usESize--;
        if (i == static_cast<unsigned short>(m_usSize - 1))
            m_usSize--;
        return kElem;
    }

    // 0x004dffa0
    void RemoveAll()
    {
        for (unsigned short us = 0; us < m_usSize; us++)
            m_pBase[us] = T(0);
        m_usSize = 0;
        m_usESize = 0;
    }

    // 0x0096ad30
    void SetSize(unsigned int uiNewSize)
    {
        if (uiNewSize == m_usMaxSize)
            return;
        if (uiNewSize < m_usSize)
        {
            for (unsigned short us = static_cast<unsigned short>(uiNewSize); us < m_usSize; us++)
            {
                if (m_pBase[us] != T(0))
                {
                    m_pBase[us] = T(0);
                    m_usESize--;
                }
            }
            m_usSize = static_cast<unsigned short>(uiNewSize);
        }
        T* pOld = m_pBase;
        m_usMaxSize = static_cast<unsigned short>(uiNewSize);
        if (uiNewSize > 0)
        {
            m_pBase = TAlloc::Allocate(m_usMaxSize);
            for (unsigned short us = 0; us < m_usSize; us++)
                m_pBase[us] = pOld[us];
            for (unsigned short us = m_usSize; us < m_usMaxSize; us++)
                m_pBase[us] = T(0);
        }
        else
        {
            m_pBase = nullptr;
        }
        TAlloc::Deallocate(pOld);
    }

    // nistream.cpp inline copy: returns 0 when absent (as the matched code does - ambiguous with index 0).
    unsigned int Find(const T& kElem) const
    {
        for (unsigned int i = 0; i < m_usSize; i++)
            if (m_pBase[i] == kElem)
                return i;
        return 0;
    }

protected:
    T* m_pBase;
    unsigned short m_usMaxSize;
    unsigned short m_usSize;
    unsigned short m_usESize;
    unsigned short m_usGrowBy;

    friend struct NiTArrayLayout;
};

}  // namespace fnv
