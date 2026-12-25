// Aligned allocation, including alignments larger than a page, and
// interposition of every aligned allocation function.
//
// Run with DieHard preloaded.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include <dlfcn.h>

#if defined(__APPLE__)
#include <malloc/malloc.h>
#define USABLE_SIZE malloc_size
#else
#include <malloc.h>
#define USABLE_SIZE malloc_usable_size
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED, line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static void check(void * ptr, size_t alignment, size_t size) {
  if (!ptr || (uintptr_t) ptr % alignment != 0) {
    fprintf(stderr, "FAILED: alignment %zu, size %zu: %p\n", alignment, size, ptr);
    exit(1);
  }
  CHECK(USABLE_SIZE(ptr) >= size);
  memset(ptr, 0xa5, size);
}

int main() {
#if defined(__linux__)
  // Everything must come from the same library as malloc, and not from libc.
  Dl_info libc, info;
  CHECK(dladdr(dlsym(RTLD_DEFAULT, "printf"), &libc));
  for (const char * name : {"malloc", "free", "memalign", "posix_memalign", "aligned_alloc", "valloc"}) {
    void * symbol = dlsym(RTLD_DEFAULT, name);
    CHECK(symbol && dladdr(symbol, &info));
    if (info.dli_fbase == libc.dli_fbase) {
      fprintf(stderr, "FAILED: %s is not interposed\n", name);
      return 1;
    }
  }
#endif

  const size_t sizes[] = {1, 24, 100, 4096, 10000, 200000, 1048576, 3000001};
  for (size_t alignment = sizeof(void *); alignment <= (size_t) 4 << 20; alignment *= 2) {
    // Hold several at once, so that they cannot all reuse one lucky address.
    enum { Held = 4 };
    void * held[8][Held][2];
    for (int s = 0; s < 8; s++) {
      for (int i = 0; i < Held; i++) {
        void * ptr = nullptr;
        CHECK(posix_memalign(&ptr, alignment, sizes[s]) == 0);
        check(ptr, alignment, sizes[s]);
        held[s][i][0] = ptr;
        size_t rounded = (sizes[s] + alignment - 1) & ~(alignment - 1);
        ptr = aligned_alloc(alignment, rounded);
        check(ptr, alignment, rounded);
        held[s][i][1] = ptr;
      }
    }
    for (int s = 0; s < 8; s++) {
      for (int i = 0; i < Held; i++) {
        // Nothing may have been overwritten by its neighbors.
        const unsigned char * p = (const unsigned char *) held[s][i][0];
        for (size_t j = 0; j < sizes[s]; j++) {
          CHECK(p[j] == 0xa5);
        }
        free(held[s][i][0]);
        // realloc must preserve the contents of an aligned object.
        unsigned char * q = (unsigned char *) realloc(held[s][i][1], sizes[s] + 5000);
        CHECK(q);
        for (size_t j = 0; j < sizes[s]; j++) {
          CHECK(q[j] == 0xa5);
        }
        free(q);
      }
    }
  }

  // Memory must really be returned: this maps 64GB in all, 32MB at a time.
  for (int i = 0; i < 2000; i++) {
    void * ptr = nullptr;
    CHECK(posix_memalign(&ptr, 1 << 20, (size_t) 32 << 20) == 0);
    free(ptr);
  }

  volatile size_t huge = SIZE_MAX / 2;
  void * ptr = nullptr;
  CHECK(posix_memalign(&ptr, 1 << 20, huge) != 0);

  puts("aligned allocation: ok");
}
