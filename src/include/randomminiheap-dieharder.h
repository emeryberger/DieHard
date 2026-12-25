// -*- C++ -*-

#ifndef DH_RANDOMMINIHEAP_DIEHARDER
#define DH_RANDOMMINIHEAP_DIEHARDER

#include "checkedarray.h"
#include "pagemap.h"
#include "staticlog.h"

#include "randomminiheap-core.h"
#include "dieharder-pagetable.h"

template <int Numerator,
	  int Denominator,
	  unsigned long ObjectSize,
	  unsigned long NObjects,
	  class Allocator,
	  bool DieFastOn,
	  template <class> class BitMapType = BitMap>
class RandomMiniHeapDieHarderBase :
  public RandomMiniHeapCore<Numerator, Denominator, ObjectSize, NObjects, Allocator, DieFastOn, true, BitMapType>
{
protected:

  /// Rounded-up number of pages required to hold the requested number
  /// of objects (NObjects) of the requested size (ObjectSize).
  enum { NumPages =
	 (NObjects * ObjectSize + CPUInfo::PageSize - 1)
	 / CPUInfo::PageSize };

  /// The number of objects on a page (or 1 if it is a large object).
  enum { ObjectsPerPage = 
	 (ObjectSize <= CPUInfo::PageSize) ?
	 CPUInfo::PageSize / ObjectSize :
	 1 };

  /// The number of pages per object (or 1 if it is a small object).
  enum { PagesPerObject = 
	 (ObjectSize <= CPUInfo::PageSize) ?
	 1 :
	 ObjectSize / CPUInfo::PageSize };


public:

  RandomMiniHeapDieHarderBase()
  {
    // Must have a power of two objects in a page.
    CheckPowerOfTwo<ObjectsPerPage> powerOfTwoObjectsPerPage;

    // Object size must be a multiple of page size (if bigger than a
    // page).
    static_assert((ObjectSize <= CPUInfo::PageSize
		   || CPUInfo::PageSize * (ObjectSize / CPUInfo::PageSize) == ObjectSize), "Object size must be a multiple of page size if it is bigger than a page.");
  }

  typedef RandomMiniHeapCore<Numerator, Denominator, ObjectSize, NObjects, Allocator, DieFastOn, true, BitMapType> SuperHeap;

  bool free (void * ptr) {
    bool didFree = SuperHeap::free (ptr);
    if (didFree) {
      // Trash the object: REQUIRED for DieHarder.
      memset (ptr, 0, ObjectSize);
    }
    return didFree;
  }

  void activate() {
    if (!SuperHeap::_isHeapActivated) {
      internalActivate();
    }
  }


private:

  /// @return true iff the index is valid for this heap.
  bool inBounds (void * ptr) const {
    if (!SuperHeap::_isHeapActivated) {
      return false;
    }
    return (DieHarder::pageTable.getInstance().getHeap (ptr) == this);
  }

  void internalActivate() {
    assert (!SuperHeap::_isHeapActivated);

    // First, set up the bitmap with one entry per object.
    SuperHeap::_miniHeapBitmap.reserve (NObjects);
    
    // Now map the pages. Small objects that fit on a page will live
    // in separately-mapped individual pages. Large objects are
    // allocated one at a time (individual mmap calls).
    
    for (unsigned int objectIndex = 0;
	 objectIndex < NObjects;
	 objectIndex += ObjectsPerPage) {
      
      void * pagesAddr;
      const unsigned long bytesToAllocate = PagesPerObject * CPUInfo::PageSize;

      // Note that this assumes that we have "full" ASLR so we can just
      // use mmap.  That is, ASLR means that every map is randomly
      // distributed through the address space. As of Dec 2016,
      // this seems to be the case on Linux. (EDB)
      pagesAddr = MmapWrapper::map (bytesToAllocate);
      DieHardPageMap::setMiniHeap (pagesAddr, bytesToAllocate, this);
      
      // Add an entry in the heap map that points to the start of this object.
      setPageFromIndex (objectIndex, pagesAddr);
      
      // Fill with a known value for DieFast. FIX ME
      
      // Initialize bookkeeping information:
      // one entry in the page table for every page.
      
      for (int p = 0; p < PagesPerObject; p++) {
	
	void * pageAddr = (void *) ((char *) pagesAddr + p * CPUInfo::PageSize);
	
	// Now add a reverse entry for this page to point to this object index.
	// pageTable:: maps page number to (heap, page index).
	uintptr_t pageNumber = DieHarder::computePageNumber (pageAddr);
	DieHarder::pageTable.getInstance().insert (pageNumber,
						   this,
						   objectIndex);
      }
    }
    SuperHeap::_isHeapActivated = true;
  }

protected:

  /// @return the index in the bitmap corresponding to the given object.
  unsigned int computeIndex (void * ptr) const {
    // Look up the stored index for this page.
    unsigned int pageIdx = getObjectIndex (ptr);
    
    // If this was a big object, just return the index (since there is
    // only one index entry for that object).
    if (ObjectsPerPage == 1) {
      return pageIdx;
    }

    // ptr belongs to a small object.
    // First, find out where it is on the page.
    unsigned long offset = ((unsigned long) ptr) & (CPUInfo::PageSize-1);
    
    // Now compute its index: the number of objects in PRECEDING pages
    // PLUS the object index WITHIN the page.
#if __cplusplus > 199711L
    unsigned int ret =
      pageIdx + (offset >> staticlog(ObjectSize));
#else
    unsigned int ret =
      pageIdx + (offset >> StaticLog<ObjectSize>::VALUE);
#endif
    
    assert (ret < NObjects);
    return ret;
  }


  void * getObject (unsigned int index) {
    assert ((unsigned long) index < NObjects);

    if (!SuperHeap::_isHeapActivated) {
      return NULL;
    }

    if (ObjectSize > CPUInfo::PageSize) {
      return getPageFromIndex (index);
    } else {
      unsigned int whichObject = index & (ObjectsPerPage-1);
      return (void *)
	&((typename SuperHeap::ObjectStruct *) getPageFromIndex (index))[whichObject];
    }
  }


  // DieHarder maintains bookkeeping info for each page:
  // - given an address, find the corresponding object start
  //   (using pageTable, for free() and getSize())
  // - given the index of an object in the bitmap, find the object start
  //   (using _mapEntryToPage, for malloc()).

  // Return the object index corresponding to this pointer.
  inline unsigned int getObjectIndex (void * ptr) const {
    return DieHarder::pageTable.getInstance().getObjectIndex (ptr);
  }

  //@brief Add an entry in the heap map that points to this page.
  void setPageFromIndex (unsigned int index, void * pageAddr) {
    assert (((uintptr_t) pageAddr & (CPUInfo::PageSize - 1)) == 0);
    assert (modulo<ObjectsPerPage>(index) == 0);
#if __cplusplus > 199711L
    _mapEntryToPage(index >> staticlog(ObjectsPerPage)) = pageAddr;
#else
    _mapEntryToPage(index >> StaticLog<ObjectsPerPage>::VALUE) = pageAddr;
#endif
  }

  //@brief Get the page corresponding to this object index.
  void * getPageFromIndex (unsigned int index) {
    // Pick the index that is at the start of a page.
    index -= modulo<ObjectsPerPage>(index);
#if __cplusplus > 199711L
    void * pageAddr = _mapEntryToPage(index >> staticlog(ObjectsPerPage));
#else
    void * pageAddr = _mapEntryToPage(index >> StaticLog<ObjectsPerPage>::VALUE);
#endif
    assert (((uintptr_t) pageAddr & (CPUInfo::PageSize - 1)) == 0);
    return pageAddr;
  }

  // There is one bitmap entry per page for small objects,
  // and one bitmap entry per object for large objects.
  enum { NumEntries =
	 (ObjectSize <= CPUInfo::PageSize) ?
	 (NumPages * 1) :
	 NObjects };

  // Sparse page pointer structure:
  // maps entries (the one at the start of a page, for small objects;
  // or the index of individual large objects) to their start address.
  CheckedArray<NumEntries, void *, Allocator> _mapEntryToPage;

};


// A templated class that lets us choose whether we are allocating big
// objects (BigObjects = true) or small ones. Big means larger than
// CPUInfo::PageSize.

template <int Numerator,
	  int Denominator,
	  unsigned long ObjectSize,
	  unsigned long NObjects,
	  class Allocator,
	  bool DieFastOn,
	  bool BigObjects,
	  template <class> class BitMapType = BitMap>
class RandomMiniHeapDieHarderChoose;



// SMALL objects (<= page size).

template <int Numerator,
	  int Denominator,
	  unsigned long ObjectSize,
	  unsigned long NObjects,
	  class Allocator,
	  bool DieFastOn,
	  template <class> class BitMapType>
class RandomMiniHeapDieHarderChoose<Numerator, Denominator, ObjectSize, NObjects, Allocator, DieFastOn, false, BitMapType> :
  public RandomMiniHeapDieHarderBase<Numerator, Denominator, ObjectSize, NObjects, Allocator, DieFastOn, BitMapType> {
public:

  RandomMiniHeapDieHarderChoose()
  {
    static_assert(ObjectSize <= CPUInfo::PageSize, "Object must be no larger than a page.");
  }

  inline size_t getSize (void * ptr) {
    size_t remainingSize;
    
    // Return the space remaining in the object from this point.
    // For a small object, we can just do pointer math because
    // allocations are page-aligned.
    remainingSize = ObjectSize - modulo<ObjectSize>(reinterpret_cast<uintptr_t>(ptr));
    return remainingSize;
  }

};



/// Large objects.

template <int Numerator,
	  int Denominator,
	  unsigned long ObjectSize,
	  unsigned long NObjects,
	  class Allocator,
	  bool DieFastOn,
	  template <class> class BitMapType>
class RandomMiniHeapDieHarderChoose<Numerator, Denominator, ObjectSize, NObjects, Allocator, DieFastOn, true, BitMapType>  : public RandomMiniHeapDieHarderBase<Numerator, Denominator, ObjectSize, NObjects, Allocator, DieFastOn, BitMapType> {
public:

  typedef RandomMiniHeapDieHarderBase<Numerator, Denominator, ObjectSize, NObjects, Allocator, DieFastOn, BitMapType> SuperHeap;

  RandomMiniHeapDieHarderChoose() {
    static_assert(ObjectSize >= CPUInfo::PageSize, "Object must be at least a page in size.");
  }

  inline size_t getSize (void * ptr) {
    // For a large object, we need to find out where it begins, then
    // compute the pointer's distance from the end.
    
    // First, find the object index corresponding to this object.
    unsigned int index = SuperHeap::computeIndex (ptr);
    
    // Now look up the object start and then compute the distance to the end.
    void * start = SuperHeap::getObject (index);
    size_t remainingSize = ObjectSize - ((uintptr_t) ptr - (uintptr_t) start);
    
    return remainingSize;
  }

};
  

template <int Numerator,
	  int Denominator,
	  unsigned long ObjectSize,
	  unsigned long NObjects,
	  class Allocator,
	  bool DieFastOn,
	  template <class> class BitMapType = BitMap>
class RandomMiniHeapDieHarder :
  public RandomMiniHeapDieHarderChoose<Numerator, Denominator, ObjectSize, NObjects, Allocator, DieFastOn, (ObjectSize >= CPUInfo::PageSize), BitMapType> {};


#endif


