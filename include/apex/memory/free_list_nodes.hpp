#pragma once

#include <cstddef>
#include <cstdint>
#include <new>
#include <scoped_allocator>

namespace apex {

// Experiment 006: a non-virtual node pool.
//
// Requests of up to kMaxBlockBytes are rounded up to a multiple of kGranule (16 bytes) and served
// from one intrusive free list per size class. When a free list is empty, a block is carved from
// the current chunk with a bump pointer; when the chunk is full, a new chunk of kChunkBytes is
// requested from operator new. Freed blocks go back on their free list. Memory is returned to
// the system only when the pool is destroyed (the same lifetime rule as std::pmr's pool).
// Larger requests (for example the hash table's bucket array) and over-aligned requests go
// straight to operator new / operator delete.
//
// Not thread-safe. Not copyable or movable (blocks point into its chunks).
class FreeListResource {
public:
    static constexpr std::size_t kGranule = 16;
    static constexpr std::size_t kMaxBlockBytes = 256;
    static constexpr std::size_t kChunkBytes = 256 * 1024;

    FreeListResource() = default;
    FreeListResource(const FreeListResource&) = delete;
    FreeListResource& operator=(const FreeListResource&) = delete;

    ~FreeListResource() {
        while (chunks_ != nullptr) {
            ChunkHeader* next = chunks_->next;
            ::operator delete(static_cast<void*>(chunks_));
            chunks_ = next;
        }
    }

    void* allocate(std::size_t bytes, std::size_t alignment) {
        if (bytes > kMaxBlockBytes || alignment > kGranule) {
            return ::operator new(bytes, std::align_val_t{alignment < alignof(std::max_align_t)
                                                              ? alignof(std::max_align_t)
                                                              : alignment});
        }
        const std::size_t cls = size_class(bytes);
        if (FreeBlock* block = free_[cls]) {
            free_[cls] = block->next;
            return block;
        }
        return carve(cls * kGranule);
    }

    void deallocate(void* pointer, std::size_t bytes, std::size_t alignment) noexcept {
        if (bytes > kMaxBlockBytes || alignment > kGranule) {
            ::operator delete(pointer, std::align_val_t{alignment < alignof(std::max_align_t)
                                                            ? alignof(std::max_align_t)
                                                            : alignment});
            return;
        }
        const std::size_t cls = size_class(bytes);
        free_[cls] = ::new (pointer) FreeBlock{free_[cls]};
    }

private:
    struct FreeBlock {
        FreeBlock* next;
    };
    struct alignas(kGranule) ChunkHeader {
        ChunkHeader* next;
    };

    static constexpr std::size_t kClasses = kMaxBlockBytes / kGranule;  // classes 1..kClasses

    static constexpr std::size_t size_class(std::size_t bytes) {
        return bytes == 0 ? 1 : (bytes + kGranule - 1) / kGranule;
    }

    void* carve(std::size_t block_bytes) {
        if (static_cast<std::size_t>(end_ - cursor_) < block_bytes) {
            auto* raw = static_cast<std::byte*>(::operator new(kChunkBytes));
            chunks_ = ::new (static_cast<void*>(raw)) ChunkHeader{chunks_};
            cursor_ = raw + sizeof(ChunkHeader);
            end_ = raw + kChunkBytes;
        }
        void* block = cursor_;
        cursor_ += block_bytes;
        return block;
    }

    FreeBlock* free_[kClasses + 1] = {};
    ChunkHeader* chunks_ = nullptr;
    std::byte* cursor_ = nullptr;
    std::byte* end_ = nullptr;
};

// Standard-conforming allocator handle that forwards to a FreeListResource. Non-virtual: the
// containers call it directly, so the compiler can inline the free-list push and pop.
template <class T>
class FreeListAllocator {
public:
    using value_type = T;

    explicit FreeListAllocator(FreeListResource* resource) noexcept : resource_(resource) {}

    template <class U>
    FreeListAllocator(const FreeListAllocator<U>& other) noexcept : resource_(other.resource()) {}

    T* allocate(std::size_t n) {
        return static_cast<T*>(resource_->allocate(n * sizeof(T), alignof(T)));
    }

    void deallocate(T* pointer, std::size_t n) noexcept {
        resource_->deallocate(pointer, n * sizeof(T), alignof(T));
    }

    FreeListResource* resource() const noexcept { return resource_; }

    template <class U>
    bool operator==(const FreeListAllocator<U>& other) const noexcept {
        return resource_ == other.resource();
    }

private:
    FreeListResource* resource_;
};

// Allocation policy for BasicOrderBook (see order_book.hpp).
// std::scoped_allocator_adaptor makes the container-in-container case work: a price level
// (std::list) created inside a std::map node receives the map's allocator, so the list's nodes
// come from the same pool instead of from a default-constructed allocator.
struct FreeListNodes {
    using Resource = FreeListResource;
    template <class T>
    using Allocator = std::scoped_allocator_adaptor<FreeListAllocator<T>>;
    template <class T>
    static Allocator<T> allocator(Resource& resource) {
        return Allocator<T>(FreeListAllocator<T>(&resource));
    }
};

}  // namespace apex
