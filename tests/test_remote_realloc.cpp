/**
 * @file   test_remote_realloc.cpp
 * @brief  Checks the size and contents of objects used by other threads.
 *
 * Uses more threads than DieHard has thread IDs (MAX_THREADS), as IDs are reused.
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#if defined(__APPLE__)
#include <malloc/malloc.h>
#define usable_size malloc_size
#elif defined(_WIN32)
#include <malloc.h>
#define usable_size _msize
#else
#include <malloc.h>
#define usable_size malloc_usable_size
#endif

static const size_t sizes[] = { 1, 16, 100, 1000, 5000, 40000, 300000, 1048576, 3000000 };

static bool check (char * p, size_t sz, unsigned char value) {
  if (usable_size (p) < sz) {
    printf ("FAIL: usable size of a %zu-byte object is %zu\n", sz, (size_t) usable_size (p));
    return false;
  }
  // Grow (always a copy), then shrink.
  for (size_t newSize : { sz * 3, sz }) {
    p = (char *) realloc (p, newSize);
    if (p == nullptr) {
      printf ("FAIL: realloc from %zu to %zu bytes returned null\n", sz, newSize);
      return false;
    }
    for (size_t i = 0; i < sz; i++) {
      if ((unsigned char) p[i] != value) {
        printf ("FAIL: realloc of a %zu-byte object to %zu lost byte %zu\n", sz, newSize, i);
        return false;
      }
    }
  }
  free (p);
  return true;
}

int main () {
  struct Object { char * p; size_t sz; unsigned char value; };
  std::vector<Object> objects;
  for (int t = 0; t < 80; t++) {
    std::thread ([&] {
      for (size_t sz : sizes) {
        // The largest objects only from some threads, to limit memory use.
        if (sz > 40000 && t % 16 != 0) {
          continue;
        }
        Object o { (char *) malloc (sz), sz, (unsigned char) (t + 1) };
        if (o.p == nullptr) {
          printf ("FAIL: malloc(%zu) returned null\n", sz);
          exit (1);
        }
        memset (o.p, o.value, sz);
        objects.push_back (o);
      }
    }).join ();
  }
  bool ok = true;
  for (auto & o : objects) {
    ok = check (o.p, o.sz, o.value) && ok;
  }
  printf ("%s\n", ok ? "All remote realloc tests passed." : "Remote realloc tests FAILED.");
  return ok ? 0 : 1;
}
