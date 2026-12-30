#include "../../../src32/api.h"
#include "../../support/retired-file-wire.h"
#include "../../../user/platform/include/directory_v2.h"
static_assert(sizeof(void*) == 4, "layout probe must compile for i386");
static_assert(sizeof(DirPage) == 24 && sizeof(DirEntry) == 44, "legacy ABI unchanged");
static_assert(sizeof(DirPageV2) == 40 && sizeof(DirEntryV2) == 24, "v2 ABI on i386");
static_assert(pavonis::directory_v2::record_bytes(255) == 280, "maximum record on i386");
// Compile the actual SDK parser and retry helper as freestanding i386 too.
int directory_layout_probe(DirPageV2& page, void* data) {
  pavonis::directory_v2::Iterator iterator;
  int status = iterator.reset(page, data, page.capacity, 0);
  if (status) { return status; }
  return pavonis::directory_v2::read_page([](DirPageV2&) { return S_AGAIN; }, page, data, page.capacity);
}
