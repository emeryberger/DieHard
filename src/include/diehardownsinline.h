// -*- C++ -*-

/**
 * @file   diehardownsinline.h
 * @brief  Tells alloc8 which pointers are DieHard's.
 *
 * alloc8 compiles this into its macOS wrapper (ALLOC8_XXOWNS_INLINE_HEADER,
 * set in CMakeLists.txt). Without it, alloc8 records every live object in a
 * table, which slows down every malloc and free.
 */

#ifndef DH_DIEHARDOWNSINLINE_H
#define DH_DIEHARDOWNSINLINE_H

#include "pagemap.h"

static inline bool alloc8_xxowns_inline (const void * ptr) {
  return DieHardPageMap::get (ptr) != 0;
}

#endif
