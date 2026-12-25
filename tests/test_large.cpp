/**
 * @file   test_large.cpp
 * @brief  Stresses large objects, which are mapped individually.
 *
 * The number of live objects rises and falls, and objects are freed by other
 * threads; every object must keep its contents throughout.
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <thread>
#include <vector>

enum { Rounds = 6, Peak = 400, Threads = 4 };

struct Object { unsigned char * p; size_t sz; unsigned char value; };

static Object make (int i) {
  Object o { nullptr, (size_t) 1048577 + (size_t) (i % 7) * 300001, (unsigned char) (i % 251 + 1) };
  o.p = (unsigned char *) malloc (o.sz);
  if (o.p == nullptr) {
    printf ("FAIL: malloc(%zu) returned null\n", o.sz);
    exit (1);
  }
  o.p[0] = o.p[o.sz / 2] = o.p[o.sz - 1] = o.value;
  return o;
}

static void destroy (const Object & o) {
  if (o.p[0] != o.value || o.p[o.sz / 2] != o.value || o.p[o.sz - 1] != o.value) {
    printf ("FAIL: contents of a %zu-byte object changed\n", o.sz);
    exit (1);
  }
  free (o.p);
}

static void run (std::vector<Object> & handoff, int seed) {
  // Objects that the previous round's threads allocated.
  for (auto & o : handoff) {
    destroy (o);
  }
  handoff.clear ();
  std::vector<Object> live;
  for (int round = 1; round <= Rounds; round++) {
    for (int i = 0; i < Peak * round / Rounds; i++) {
      live.push_back (make (seed + i));
    }
    while (live.size () > 10) {
      destroy (live.back ());
      live.pop_back ();
    }
  }
  handoff = live;
}

int main () {
  std::vector<Object> handoff[Threads];
  for (int pass = 0; pass < 3; pass++) {
    std::vector<std::thread> threads;
    for (int t = 0; t < Threads; t++) {
      threads.emplace_back (run, std::ref (handoff[(t + pass) % Threads]), t * 1000);
    }
    for (auto & t : threads) {
      t.join ();
    }
  }
  puts ("Large object tests passed.");
}
