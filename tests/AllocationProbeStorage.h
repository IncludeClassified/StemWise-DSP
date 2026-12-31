#pragma once

#include "AllocationProbeAttributes.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>

namespace stemwise::test {

struct alignas(std::max_align_t) ProbeAllocation {
    void *base;
    std::size_t size;
    bool tracked;
};

inline void *allocateForProbe(std::size_t size, std::size_t alignment, bool tracked) {
    alignment = std::max(alignment, alignof(ProbeAllocation));
    const auto overhead = sizeof(ProbeAllocation) + alignment - 1U;
    const auto bytes = std::max(size, std::size_t{1U});
    if (bytes > std::numeric_limits<std::size_t>::max() - overhead) throw std::bad_alloc();
    void *const base = std::malloc(bytes + overhead);
    if (!base) throw std::bad_alloc();
    void *memory = static_cast<std::byte *>(base) + sizeof(ProbeAllocation);
    auto space = bytes + alignment - 1U;
    if (!std::align(alignment, bytes, memory, space)) {
        std::free(base);
        throw std::bad_alloc();
    }
    std::construct_at(reinterpret_cast<ProbeAllocation *>(
        static_cast<std::byte *>(memory) - sizeof(ProbeAllocation)), ProbeAllocation{base, size, tracked});
    return memory;
}

inline const ProbeAllocation &allocationForProbe(void *memory) noexcept {
    return *reinterpret_cast<ProbeAllocation *>(static_cast<std::byte *>(memory) - sizeof(ProbeAllocation));
}

} // namespace stemwise::test

// Sanitizers can supply their own nothrow new. Every pointer reaching our delete must have a probe header.
#define STEMWISE_ALIGNED_ALLOCATION_HOOKS(allocate, release) \
    STEMWISE_ALLOCATION_HOOK void *operator new(std::size_t size, std::align_val_t alignment) { \
        return allocate(size, static_cast<std::size_t>(alignment)); \
    } \
    STEMWISE_ALLOCATION_HOOK void *operator new[](std::size_t size, std::align_val_t alignment) { \
        return allocate(size, static_cast<std::size_t>(alignment)); \
    } \
    STEMWISE_ALLOCATION_HOOK void *operator new(std::size_t size, const std::nothrow_t &) noexcept { \
        try { return ::operator new(size); } catch (...) { return nullptr; } \
    } \
    STEMWISE_ALLOCATION_HOOK void *operator new[](std::size_t size, const std::nothrow_t &) noexcept { \
        try { return ::operator new[](size); } catch (...) { return nullptr; } \
    } \
    STEMWISE_ALLOCATION_HOOK void *operator new( \
        std::size_t size, std::align_val_t alignment, const std::nothrow_t &) noexcept { \
        try { return ::operator new(size, alignment); } catch (...) { return nullptr; } \
    } \
    STEMWISE_ALLOCATION_HOOK void *operator new[]( \
        std::size_t size, std::align_val_t alignment, const std::nothrow_t &) noexcept { \
        try { return ::operator new[](size, alignment); } catch (...) { return nullptr; } \
    } \
    STEMWISE_ALLOCATION_HOOK void operator delete(void *memory, const std::nothrow_t &) noexcept { release(memory); } \
    STEMWISE_ALLOCATION_HOOK void operator delete[](void *memory, const std::nothrow_t &) noexcept { release(memory); } \
    STEMWISE_ALLOCATION_HOOK void operator delete( \
        void *memory, std::align_val_t, const std::nothrow_t &) noexcept { release(memory); } \
    STEMWISE_ALLOCATION_HOOK void operator delete[]( \
        void *memory, std::align_val_t, const std::nothrow_t &) noexcept { release(memory); } \
    STEMWISE_ALLOCATION_HOOK void operator delete(void *memory, std::align_val_t) noexcept { release(memory); } \
    STEMWISE_ALLOCATION_HOOK void operator delete[](void *memory, std::align_val_t) noexcept { release(memory); } \
    STEMWISE_ALLOCATION_HOOK void operator delete(void *memory, std::size_t, std::align_val_t) noexcept { release(memory); } \
    STEMWISE_ALLOCATION_HOOK void operator delete[](void *memory, std::size_t, std::align_val_t) noexcept { release(memory); }
