// -*- C++ -*-

/**
 * @file   pagemap.h
 * @brief  Maps each page of the address space to the DieHard heap that owns it.
 *
 * Answers "is this DieHard's?" and "which miniheap is it in?" for any address,
 * from any thread, with two loads. alloc8 uses the first on macOS, in place of
 * a table with an entry for every live object (see diehardownsinline.h).
 *
 * This header is also compiled into alloc8's sources, so it depends only on
 * Heap-Layers' mmap wrapper.
 */

#ifndef DH_PAGEMAP_H
#define DH_PAGEMAP_H

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "wrappers/mmapwrapper.h"

class RandomMiniHeapBase;

namespace DieHardPageMap {

  constexpr size_t PageSize = HL::MmapWrapper::Size;

  // A two-level table: each leaf covers 1GB, and is mapped when first needed.
  constexpr uint64_t AddressSpace = (sizeof(void *) == 8) ? (1ULL << 48) : (1ULL << 32);
  constexpr uint64_t LeafSpan = 1ULL << 30;
  constexpr size_t LeafEntries = LeafSpan / PageSize;
  constexpr size_t RootEntries = AddressSpace / LeafSpan;

  // The entry for a page is one of:
  //  - 0, if it is not DieHard's;
  //  - the address of the RandomMiniHeapBase that owns it;
  //  - for a large object, the bytes from the start of the page to the end of
  //    the object, shifted left by 2, plus LargeFlag, plus FirstFlag if it is
  //    the object's first page.
  typedef uint64_t Entry;
  constexpr Entry LargeFlag = 1;
  constexpr Entry FirstFlag = 2;

  // Defined in libdieharder.cpp, as a plain array rather than one of
  // std::atomic: that could be given a constructor, which would wipe entries
  // made by allocations that precede it.
#if !defined(_WIN32)
  __attribute__((visibility("hidden")))
#endif
  extern Entry * root[RootEntries];

  /// @return the entry for the page holding ptr, which can be any address.
  inline Entry get (const void * ptr) {
    const uint64_t addr = reinterpret_cast<uintptr_t>(ptr);
    if (addr >= AddressSpace) {
      return 0;
    }
    Entry * leaf = std::atomic_ref<Entry *>(root[addr / LeafSpan]).load (std::memory_order_acquire);
    if (leaf == nullptr) {
      return 0;
    }
    return std::atomic_ref<Entry>(leaf[(addr % LeafSpan) / PageSize]).load (std::memory_order_acquire);
  }

  /// @return the slot for the page holding addr, or nullptr if there was no
  /// memory for the map.
  inline Entry * getSlot (uint64_t addr) {
    if (addr >= AddressSpace) {
      return nullptr;
    }
    std::atomic_ref<Entry *> rootSlot (root[addr / LeafSpan]);
    Entry * leaf = rootSlot.load (std::memory_order_acquire);
    if (leaf == nullptr) {
      constexpr size_t bytes = LeafEntries * sizeof(Entry);
      auto * fresh = static_cast<Entry *>(HL::MmapWrapper::map (bytes));
      if (fresh == nullptr) {
        return nullptr;
      }
      if (rootSlot.compare_exchange_strong (leaf, fresh, std::memory_order_acq_rel)) {
        leaf = fresh;
      } else {
        // Another thread installed a leaf first; it is now in "leaf".
        HL::MmapWrapper::unmap (fresh, bytes);
      }
    }
    return &leaf[(addr % LeafSpan) / PageSize];
  }

  /// Set the entry for each page of [ptr, ptr + sz) to entryAt (its offset).
  template <class F>
  inline bool setRange (void * ptr, size_t sz, F entryAt) {
    const uint64_t start = reinterpret_cast<uintptr_t>(ptr);
    for (size_t offset = 0; offset < sz; offset += PageSize) {
      Entry * slot = getSlot (start + offset);
      if (slot == nullptr) {
        return false;
      }
      std::atomic_ref<Entry>(*slot).store (entryAt (offset), std::memory_order_release);
    }
    return true;
  }

  inline bool setMiniHeap (void * ptr, size_t sz, RandomMiniHeapBase * heap) {
    return setRange (ptr, sz, [=] (size_t) -> Entry {
      return reinterpret_cast<uintptr_t>(heap);
    });
  }

  inline void clear (void * ptr, size_t sz) {
    setRange (ptr, sz, [] (size_t) -> Entry { return 0; });
  }

  inline bool setLarge (void * ptr, size_t sz) {
    if (setRange (ptr, sz, [=] (size_t offset) -> Entry {
          return ((Entry) (sz - offset) << 2) | LargeFlag | (offset == 0 ? FirstFlag : 0);
        })) {
      return true;
    }
    clear (ptr, sz);
    return false;
  }

  /// @return the bytes from ptr to the end of the large object holding it, or
  /// 0 if it is not in one.
  inline size_t getLargeSize (const void * ptr) {
    const Entry entry = get (ptr);
    const size_t offset = reinterpret_cast<uintptr_t>(ptr) % PageSize;
    const size_t size = (size_t) (entry >> 2);
    return ((entry & LargeFlag) && size > offset) ? size - offset : 0;
  }

  /// Remove a large object from the map. Only one caller can succeed.
  /// @return its size, or 0 if ptr is not the start of a large object.
  inline size_t removeLarge (void * ptr) {
    const Entry entry = get (ptr);
    if (!(entry & LargeFlag) || !(entry & FirstFlag) ||
        reinterpret_cast<uintptr_t>(ptr) % PageSize != 0) {
      return 0;
    }
    Entry expected = entry;
    if (!std::atomic_ref<Entry>(*getSlot (reinterpret_cast<uintptr_t>(ptr)))
         .compare_exchange_strong (expected, 0, std::memory_order_acq_rel)) {
      return 0;
    }
    const size_t sz = (size_t) (entry >> 2);
    clear (ptr, sz);
    return sz;
  }

}

#endif
