#include "AllocationCounter.h"

#include <atomic>

#if defined(_WIN32)
#include <crtdbg.h>
#include <xmemory>
#else
#include <cstdlib>
#include <new>
#endif

namespace
{
    std::atomic<std::size_t> gAllocations{ 0 };
}

std::size_t AllocationCount()
{
    return gAllocations.load(std::memory_order_relaxed);
}

#if defined(_WIN32)

// A Windows DLL calls its own operator new, so replacing the program's would
// miss the engine. The debug C runtime is one per process and reports them all.
namespace
{
    // A debug container allocates one of these to check its iterators. Release
    // containers do not, so a block of this size is not counted.
    constexpr std::size_t kIteratorRecordSize = sizeof(std::_Container_proxy);

    int CountAllocation(int operation, void*, std::size_t size, int blockType, long,
                        const unsigned char*, int)
    {
        if (operation != _HOOK_FREE && _BLOCK_TYPE(blockType) != _CRT_BLOCK
            && size != kIteratorRecordSize)
            gAllocations.fetch_add(1, std::memory_order_relaxed);
        return 1;
    }

    [[maybe_unused]] const _CRT_ALLOC_HOOK gPreviousHook = _CrtSetAllocHook(CountAllocation);
}

#else

namespace
{
    void* Allocate(std::size_t size)
    {
        gAllocations.fetch_add(1, std::memory_order_relaxed);
        return std::malloc(size == 0 ? 1 : size);
    }

    void* AllocateAligned(std::size_t size, std::align_val_t alignment)
    {
        gAllocations.fetch_add(1, std::memory_order_relaxed);
        const std::size_t align = static_cast<std::size_t>(alignment);
        const std::size_t rounded = ((size == 0 ? 1 : size) + align - 1) / align * align;
        return std::aligned_alloc(align, rounded);
    }

    template <typename Result>
    Result Checked(Result memory)
    {
        if (memory == nullptr)
            throw std::bad_alloc();
        return memory;
    }
}

void* operator new(std::size_t size) { return Checked(Allocate(size)); }
void* operator new[](std::size_t size) { return Checked(Allocate(size)); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return Allocate(size); }
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return Allocate(size); }
void* operator new(std::size_t size, std::align_val_t alignment) { return Checked(AllocateAligned(size, alignment)); }
void* operator new[](std::size_t size, std::align_val_t alignment) { return Checked(AllocateAligned(size, alignment)); }
void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return AllocateAligned(size, alignment);
}
void* operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return AllocateAligned(size, alignment);
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete(void* memory, const std::nothrow_t&) noexcept { std::free(memory); }
void operator delete[](void* memory, const std::nothrow_t&) noexcept { std::free(memory); }
void operator delete(void* memory, std::align_val_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::align_val_t) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t, std::align_val_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t, std::align_val_t) noexcept { std::free(memory); }
void operator delete(void* memory, std::align_val_t, const std::nothrow_t&) noexcept { std::free(memory); }
void operator delete[](void* memory, std::align_val_t, const std::nothrow_t&) noexcept { std::free(memory); }

#endif
