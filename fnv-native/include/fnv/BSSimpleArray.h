// BSSimpleArray<T, RESIZE_SIZE> from include/BSSimpleArray.h, src/unmapped/bssimplearray.cpp and the per-type copies
// scattered across ~700 decomp functions (one explicit specialisation or stand-in struct per instantiation, each
// with its element size written as a constant: count * 0x18, + uiIndex * 0x28, ...).
//
// The growth/shrink policy helpers were folded by the linker into one copy per policy, which the decomp writes with
// raw offsets (blk_00420000_od.cpp 0x00438b90: *(int*)((char*)this + 8) == *(int*)((char*)this + 12)). Under LP64
// those offsets point into pBuffer, so they are member accesses here.
//
// Virtual slots match the exe order (dtor, _Allocate, _Deallocate, _Reallocate) so BSScrapArray-style subclasses that
// allocate from another heap still override the same hooks.
#pragma once

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <new>
#include <type_traits>
#include <utility>

#include "Memory.h"

namespace fnv {

template <class T, unsigned int RESIZE_SIZE = 1024> class BSSimpleArray
{
public:
    static constexpr unsigned int NOT_FOUND = 0xFFFFFFFFu;
    using CompareFn = int (*)(const void*, const void*);

    BSSimpleArray() { _InitialSetup(0, 0); }
    BSSimpleArray(unsigned int uiReserve, unsigned int uiInitialSize = 0) { _InitialSetup(uiReserve, uiInitialSize); }
    virtual ~BSSimpleArray() { Clear(true); }
    BSSimpleArray(const BSSimpleArray&) = delete;
    BSSimpleArray& operator=(const BSSimpleArray&) = delete;

    unsigned int GetSize() const { return iSize; }
    unsigned int GetAllocSize() const { return iAllocSize; }
    bool IsEmpty() const { return iSize == 0; }
    T* GetBuffer() { return pBuffer; }
    T& GetAt(unsigned int i) { return pBuffer[i]; }
    const T& GetAt(unsigned int i) const { return pBuffer[i]; }
    T& operator[](unsigned int i) { return pBuffer[i]; }
    const T& operator[](unsigned int i) const { return pBuffer[i]; }
    T& GetFirst() { return pBuffer[0]; }
    T& GetLast() { return pBuffer[iSize - 1]; }

    // Add: AddUninitialized, construct, assign (0x006cf4c0 and siblings).
    unsigned int Add(const T& kValue)
    {
        unsigned int i = AddUninitialized();
        _ConstructItems(pBuffer + i, 1);
        pBuffer[i] = kValue;
        return i;
    }

    // pathfind.cpp S5460 / teswater.cpp: first allocation is 4 elements.
    unsigned int AddUninitialized()
    {
        if (ShouldGrow())
        {
            if (iAllocSize == 0)
            {
                pBuffer = _Allocate(4);
                iAllocSize = 4;
            }
            else
            {
                unsigned int uiNew = GetNewSizeForGrow();
                _ReallocateBuffer(uiNew, iSize);
                iAllocSize = uiNew;
            }
        }
        return iSize++;
    }

    // blk_00480000_od.cpp 1957 / blk_006c0000_od.cpp Array6daf::InsertArrayElement
    void Insert(unsigned int uiIndex, const T& kValue)
    {
        if (uiIndex == iSize)
        {
            Add(kValue);
            return;
        }
        if (ShouldGrow())
        {
            unsigned int uiNew = GetNewSizeForGrow();
            T* pNew = _Allocate(uiNew);
            _MoveItems(pNew, pBuffer, uiIndex);
            _ConstructItems(pNew + uiIndex, 1);
            _MoveItems(pNew + uiIndex + 1, pBuffer + uiIndex, iSize - uiIndex);
            _DeallocateBuffer();
            pBuffer = pNew;
            iAllocSize = uiNew;
        }
        else
        {
            _MoveItems(pBuffer + uiIndex + 1, pBuffer + uiIndex, iSize - uiIndex);
            _ConstructItems(pBuffer + uiIndex, 1);
        }
        iSize++;
        pBuffer[uiIndex] = kValue;
    }

    // RemoveAt(index, shrink), bssimplearray.cpp 1023. Deviation: the exe's shrink path moves iSize - 1 trailing
    // items instead of iSize - uiIndex - 1 (it copies dead slots past the end and can overrun the smaller buffer);
    // the elements that stay live are the same, so the port moves only those.
    void Remove(unsigned int uiIndex, bool bShrink = true) { RemoveRange(uiIndex, 1, bShrink); }

    // RemoveRange, blk_00480000_od.cpp FUN_0049f3c0 (same off-by-uiStart deviation as Remove).
    void RemoveRange(unsigned int uiStart, unsigned int uiCount, bool bShrink)
    {
        if (uiCount >= iSize)
        {
            Clear(bShrink);
            return;
        }
        unsigned int uiTail = iSize - uiStart - uiCount;
        if (bShrink && ShouldShrink())
        {
            unsigned int uiNew = GetNewSizeForShrink();
            T* pNew = _Allocate(uiNew);
            _MoveItems(pNew, pBuffer, uiStart);
            _DestructItems(pBuffer + uiStart, uiCount);
            _MoveItems(pNew + uiStart, pBuffer + uiStart + uiCount, uiTail);
            _DeallocateBuffer();
            pBuffer = pNew;
            iAllocSize = uiNew;
        }
        else
        {
            _DestructItems(pBuffer + uiStart, uiCount);
            _MoveItems(pBuffer + uiStart, pBuffer + uiStart + uiCount, uiTail);
        }
        iSize -= uiCount;
    }

    // RemoveFast (0x009a4320 for Actor*): fills the hole from the end, order not kept.
    void RemoveFast(unsigned int uiIndex, unsigned int uiCount = 1)
    {
        unsigned int uiTail = iSize - uiIndex - uiCount;
        unsigned int uiMove = uiTail < uiCount ? uiTail : uiCount;  // FUN_0042f5a0 = min
        _DestructItems(pBuffer + uiIndex, uiCount);
        _MoveItems(pBuffer + uiIndex, pBuffer + iSize - uiMove, uiMove);
        iSize -= uiCount;
    }

    // bssimplearray.cpp 266
    void Clear(bool bFreeMemory)
    {
        if (pBuffer)
        {
            _DestructItems(pBuffer, iSize);
            if (bFreeMemory)
            {
                _DeallocateBuffer();
                pBuffer = nullptr;
                iAllocSize = 0;
            }
            iSize = 0;
        }
    }

    // spectatorpackage_od_variant.cpp ThreatArray SetSize
    void SetSize(unsigned int uiNewSize, bool bFreeMemory)
    {
        if (uiNewSize == 0)
        {
            Clear(bFreeMemory);
        }
        else if (uiNewSize > iAllocSize)
        {
            if (iAllocSize == 0)
                pBuffer = _Allocate(uiNewSize);
            else
                _ReallocateBuffer(uiNewSize, iSize);
            iAllocSize = uiNewSize;
            _ConstructItems(pBuffer + iSize, uiNewSize - iSize);
            iSize = uiNewSize;
        }
        else if (uiNewSize < iSize)
        {
            _DestructItems(pBuffer + uiNewSize, iSize - uiNewSize);
            iSize = uiNewSize;
            if (bFreeMemory && uiNewSize <= iAllocSize / 4)
            {
                _ReallocateBuffer(uiNewSize, uiNewSize);
                iAllocSize = uiNewSize;
            }
        }
        else
        {
            _ConstructItems(pBuffer + iSize, uiNewSize - iSize);
            iSize = uiNewSize;
        }
    }

    // bssimplearray.cpp FUN_006f9790 SetAllocSize
    void SetReservedSize(unsigned int uiReserve)
    {
        if (uiReserve == iAllocSize)
            return;
        if (uiReserve < iSize)
        {
            _DestructItems(pBuffer + uiReserve, iSize - uiReserve);
            iSize = uiReserve;
        }
        _ReallocateBuffer(uiReserve, iSize);
        iAllocSize = uiReserve;
    }

    // FindIndexIf (0x006cf700 and siblings)
    template <class U> unsigned int Find(const U& kValue, unsigned int uiStart, bool (*pfnEqual)(const T&, const U&)) const
    {
        for (unsigned int i = uiStart; i < iSize; i++)
            if (pBuffer && pfnEqual(pBuffer[i], kValue))
                return i;
        return NOT_FOUND;
    }
    bool IsInArray(const T& kValue) const
    {
        return Find<T>(kValue, 0, [](const T& a, const T& b) { return a == b; }) != NOT_FOUND;
    }

    // BSSimpleArray<Tile::Value*,8>::BinarySearch (bsearch)
    unsigned int SortedFind(const T& kValue, CompareFn pfnCompare) const
    {
        const void* p = std::bsearch(&kValue, pBuffer, iSize, sizeof(T), pfnCompare);
        return p ? static_cast<unsigned int>(static_cast<const T*>(p) - pBuffer) : NOT_FOUND;
    }

    // InsertInSortedOrder. Deviation: the exe switches on exactly -1/0/1 and loops forever on other comparator
    // results; the port uses the sign.
    void SortedInsert(const T& kValue, CompareFn pfnCompare)
    {
        int iLower = 0, iUpper = static_cast<int>(iSize) - 1;
        while (iLower <= iUpper)
        {
            int iMiddle = iLower + ((iUpper - iLower) >> 1);
            int iCmp = pfnCompare(&kValue, pBuffer + iMiddle);
            if (iCmp > 0)
                iLower = iMiddle + 1;
            else if (iCmp < 0)
                iUpper = iMiddle - 1;
            else
            {
                iLower = iMiddle;
                break;
            }
        }
        Insert(static_cast<unsigned int>(iLower), kValue);
    }

    // CopyTo<1024> (bssimplearray.cpp 1661)
    template <unsigned int M> void CopyTo(BSSimpleArray<T, M>& kDest) const
    {
        kDest.SetSize(iSize, true);
        for (unsigned int i = 0; i < iSize; i++)
            kDest.GetAt(i) = pBuffer[i];
    }

    // blk_00c40000_od.cpp S_00c4e900_Arr::ReverseElements
    void Reverse()
    {
        for (int i = 0, j = static_cast<int>(iSize) - 1; i < j; i++, j--)
            std::swap(pBuffer[i], pBuffer[j]);
    }

    // Growth policy (one folded copy each in the exe, written with raw offsets in the decomp).
    bool ShouldGrow() const { return iSize == iAllocSize; }  // 0x00438b90
    unsigned int GetNewSizeForGrow() const                  // 0x009a3910
    {
        return iAllocSize > RESIZE_SIZE ? iAllocSize + RESIZE_SIZE : iAllocSize << 1;
    }
    // 0x006f3170 (decomp: HasSufficientCapacity). Deviation: for RESIZE_SIZE < iAllocSize < 2 * RESIZE_SIZE the exe's
    // unsigned iAllocSize - 0x800 wraps and the test is always true, then GetNewSizeForShrink halves the buffer even
    // when iSize does not fit (heap overrun). Growth alone never produces such a capacity (1024 -> 2048), only
    // SetSize/SetReservedSize do; the port refuses to shrink there.
    bool ShouldShrink() const
    {
        if (iAllocSize > RESIZE_SIZE)
            return iAllocSize >= 2 * RESIZE_SIZE && iSize <= iAllocSize - 2 * RESIZE_SIZE;
        return iSize <= iAllocSize >> 2;
    }
    unsigned int GetNewSizeForShrink() const  // 0x00869600 (decomp: GetOptimalCapacity)
    {
        return iAllocSize > 2 * RESIZE_SIZE ? iAllocSize - RESIZE_SIZE : iAllocSize >> 1;
    }

protected:
    // vtable slots 1..3
    virtual T* _Allocate(unsigned int uiCount) { return static_cast<T*>(NiMalloc(sizeof(T) * size_t(uiCount))); }
    virtual void _Deallocate(T* p) { NiFree(p); }
    virtual T* _Reallocate(T* p, unsigned int uiCount)
    {
        return static_cast<T*>(NiRealloc(p, sizeof(T) * size_t(uiCount)));
    }

    // 0x006b3f40-style _InitialSetup (navmesh.cpp NavMeshPtr)
    void _InitialSetup(unsigned int uiReserve, unsigned int uiInitial)
    {
        pBuffer = nullptr;
        iSize = 0;
        iAllocSize = 0;
        if (uiInitial > uiReserve)
            uiReserve = uiInitial;
        if (uiReserve > 0)
        {
            pBuffer = _Allocate(uiReserve);
            iAllocSize = uiReserve;
        }
        if (uiInitial > 0)
        {
            _ConstructItems(pBuffer, uiInitial);
            iSize = uiInitial;
        }
    }

    // _ReallocateBuffer (0x006dc590): realloc in place when full, else allocate + move + free.
    void _ReallocateBuffer(unsigned int uiNewSize, unsigned int uiCopyCount)
    {
        if (pBuffer)
        {
            if (uiCopyCount == iAllocSize && kRelocatable)
            {
                pBuffer = _Reallocate(pBuffer, uiNewSize);
            }
            else
            {
                T* pNew = _Allocate(uiNewSize);
                _MoveItems(pNew, pBuffer, uiCopyCount);
                _DeallocateBuffer();
                pBuffer = pNew;
            }
        }
        else
        {
            pBuffer = _Allocate(uiNewSize);
            iAllocSize = uiNewSize;
        }
    }

    void _DeallocateBuffer() { _Deallocate(pBuffer); }  // 0x006a8500

    static void _ConstructItems(T* p, unsigned int n)
    {
        for (unsigned int i = 0; i < n; i++)
            ::new (static_cast<void*>(p + i)) T();
    }
    static void _DestructItems(T* p, unsigned int n)
    {
        for (unsigned int i = 0; i < n; i++)
            p[i].~T();
    }

    // _MoveItems (0x006dc6e0): the exe memcpy's each element in the direction that is safe for the overlap, i.e. it
    // treats every element type as trivially relocatable. Kept for such types; others are move-constructed so a
    // port can hold std:: types without UB.
    static constexpr bool kRelocatable = std::is_trivially_copyable_v<T>;
    static void _MoveItems(T* pDst, T* pSrc, unsigned int n)
    {
        if (n == 0 || pDst == pSrc)
            return;
        if constexpr (kRelocatable)
        {
            std::memmove(static_cast<void*>(pDst), static_cast<const void*>(pSrc), sizeof(T) * size_t(n));
        }
        else if (pDst < pSrc)
        {
            for (unsigned int i = 0; i < n; ++i)
            {
                ::new (static_cast<void*>(pDst + i)) T(std::move(pSrc[i]));
                pSrc[i].~T();
            }
        }
        else
        {
            for (unsigned int i = n; i-- > 0;)
            {
                ::new (static_cast<void*>(pDst + i)) T(std::move(pSrc[i]));
                pSrc[i].~T();
            }
        }
    }

    T* pBuffer;
    unsigned int iSize;
    unsigned int iAllocSize;  // decomp: SimpleArrayStorage
};

}  // namespace fnv
