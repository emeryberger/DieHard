#ifndef DH_LARGEHEAP_H
#define DH_LARGEHEAP_H

#include <assert.h>
#include <stdint.h>

#include "heaplayers.h"
#include "pagemap.h"

using namespace HL;

/**
 * LargeHeap manages large allocations via mmap, tracking sizes in the page map.
 *
 * Thread-safety: the page map is atomic, and only one thread can remove a given
 * object from it, so no lock is needed.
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
    if (!DieHardPageMap::setLarge (ptr, sz)) {
      Mapper::unmap (ptr, sz);
      return nullptr;
    }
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
    if (!DieHardPageMap::setLarge (ptr, sz)) {
      Mapper::unmap (ptr, sz);
      return nullptr;
    }
    return ptr;
#endif
  }

  bool free (void * ptr) {
    // Remove the object first: once unmapped, its pages can be anyone's.
    const size_t sz = DieHardPageMap::removeLarge (ptr);
    if (sz == 0) {
      return false;
    }
    Mapper::unmap (ptr, sz);
    return true;
  }

  size_t getSize (void * ptr) {
    return DieHardPageMap::getLargeSize (ptr);
  }

};


#endif
