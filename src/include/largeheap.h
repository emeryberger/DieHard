#ifndef DH_LARGEHEAP_H
#define DH_LARGEHEAP_H

#include <assert.h>
#include <stdint.h>
#include <mutex>

#include "heaplayers.h"

#include <unordered_map>

using namespace HL;

/**
 * LargeHeap manages large allocations via mmap, tracking sizes in a hash map.
 *
 * Thread-safety: All public methods are protected by a mutex because the
 * internal std::unordered_map is not thread-safe for concurrent access.
 */
template <class Mapper>
class LargeHeap {
public:

  enum { Alignment = Mapper::Alignment };

  void * malloc (size_t sz) {
    void * ptr = Mapper::map (sz);
    if (!ptr) {
      return nullptr;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    set (ptr, sz);
    return ptr;
  }

  /// Allocate with an alignment (a power of two) that may exceed Mapper's.
  void * memalign (size_t alignment, size_t sz) {
    if (alignment <= (size_t) Mapper::Alignment) {
      return malloc (sz);
    }
#if defined(_WIN32)
    // Part of a mapping cannot be released on Windows.
    return nullptr;
#else
    constexpr size_t PageSize = Mapper::Size;
    if (sz > SIZE_MAX / 4 || alignment > SIZE_MAX / 4) {
      return nullptr;
    }
    // Map enough to be sure of finding an aligned range, then unmap the rest.
    const size_t length = (sz + PageSize - 1) & ~(PageSize - 1);
    const size_t mapped = length + alignment - Mapper::Alignment;
    char * base = (char *) Mapper::map (mapped);
    if (!base) {
      return nullptr;
    }
    char * ptr = (char *) (((uintptr_t) base + alignment - 1) & ~(uintptr_t) (alignment - 1));
    const size_t before = ptr - base;
    const size_t after = mapped - before - length;
    if (before > 0) {
      Mapper::unmap (base, before);
    }
    if (after > 0) {
      Mapper::unmap (ptr + length, after);
    }
    std::lock_guard<std::mutex> lock(_mutex);
    set (ptr, sz);
    return ptr;
#endif
  }

  bool free (void * ptr) {
    std::lock_guard<std::mutex> lock(_mutex);
    // If we allocated this object, free it.
    size_t sz = get(ptr);
    if (sz > 0) {
      Mapper::unmap (ptr, sz);
      clear (ptr);
      return true;
    } else {
      return false;
    }
  }

  size_t getSize (void * ptr) {
    std::lock_guard<std::mutex> lock(_mutex);
    size_t s = get(ptr);
    return s;
  }

private:
  std::mutex _mutex;

  template <class TheMapper>
  class MapAlloc {
  public:
    enum { Alignment = TheMapper::Alignment };

    void * malloc (size_t sz) {
      void * ptr = TheMapper::map (sz);
      return ptr;
    }
  };

  // The heap from which memory comes for the Map's purposes.
  // Objects come from chunks via mmap, and we manage these with a free list.
  class SourceHeap :
  public HL::FreelistHeap<BumpAlloc<65536, MapAlloc<Mapper> > > { };

  /// The map type, with all the pieces in place.
  typedef std::unordered_map<void *, size_t, std::hash<void *>, std::equal_to<void *>, HL::STLAllocator<std::pair<void * const, size_t>, SourceHeap>>  mapType;

  mapType _objectSize;

  inline size_t get (void * ptr) {
    // Use find() rather than operator[] — the latter default-inserts an
    // entry for `ptr` whenever the key isn't present, which silently grows
    // _objectSize on every free of a non-LargeHeap pointer (i.e., every
    // call to free() that misses the small heap and falls through here).
    // Repeated phantom inserts can push the map past its rehash threshold
    // and trigger an mmap+bzero of a fresh bucket array; if that bzero
    // races with pthread TSD cleanup (see libobjc's
    // AutoreleasePoolPage::HotPageDealloc), the parent process aborts.
    auto it = _objectSize.find(ptr);
    return it == _objectSize.end() ? 0 : it->second;
  }
  
  inline void set (void * ptr, size_t sz) {
    // Initialize a range with the actual size.
    size_t currSize = sz;
    int iterations = (sz + CPUInfo::PageSize - 1) / CPUInfo::PageSize;
    for (int i = 0; i < iterations; i++) {
      _objectSize[((char *) ptr + i * CPUInfo::PageSize)] = currSize;
      currSize -= CPUInfo::PageSize;
    }
  }
  
  inline void clear (void * ptr) {
    size_t sz = get (ptr);
    int iterations = (sz + CPUInfo::PageSize - 1) / CPUInfo::PageSize;
    for (int i = 0; i < iterations; i++) {
      _objectSize.erase ((void *) ((char *) ptr + i * CPUInfo::PageSize));
    }
  }

};


#endif
