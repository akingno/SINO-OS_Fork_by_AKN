#include "thread_stack_probe.h"

namespace thread = sino::thread;
namespace stacks = threadprobe::stacktest;

static constexpr u32 WideImageSampleOffset = 192 * 1024;
static volatile u8 image[SNX_V2_IMAGE_BYTES - 32768];

int main(void) {
  using stacks::require;
  if (stacks::matches(Arguments())) return stacks::run(Arguments());
  SystemInfo info;
  require(QuerySystemInfo(&info) == S_OK && (info.features & FEATURE_SNX_V2) &&
          info.image_bytes == SNX_V2_IMAGE_BYTES, "reported v2 image limit");
  require((u32)Arguments() == USER_ARGUMENTS && streq(Arguments(), "wide") &&
          !*((const char*)(USER_ARGUMENTS+256)), "reserved executable field stays empty");
  require(QueryStartInfo((StartInfo*)USER_ARGUMENTS) == S_INVALID &&
          QueryStartInfo((StartInfo*)(USER_MAIN_STACK_TOP - 4)) == S_INVALID &&
          QueryStartInfo((StartInfo*)(USER_MAIN_STACK_TOP - threadprobe::StackBytes - sizeof(StartInfo))) == S_INVALID,
          "argument page read-only and high stack guard unmapped");

  constexpr u32 imagePdeBoundary = USER_BASE + 4 * 1024 * 1024;
  u32 end = (u32)(image + sizeof(image));
  require((u32)image < imagePdeBoundary && end > imagePdeBoundary &&
          !image[WideImageSampleOffset] && !image[sizeof(image) - 1], "wide BSS is zero-filled");
  image[sizeof(image) - 1] = 0x5a;
  require(QueryStartInfo((StartInfo*)(imagePdeBoundary - 8)) == S_OK,
          "copy crosses a PDE inside the wide image");
  stacks::checkDetached(reinterpret_cast<thread::Entry>(image));

  const u32 size = 13 * 1024 * 1024;
  volatile u8* heap = (volatile u8*)malloc(size);
  require(heap && (u32)heap >= USER_DYNAMIC_BASE && (u32)heap < USER_DYNAMIC_END &&
          malloc_size((const void*)heap) >= size, "heap uses high addresses and reports its capacity");
  for (u32 i = 0; i < size; i++) heap[i] = (u8)(i ^ (i >> 12) ^ 0x3c);
  for (u32 i = 0; i < size; i++)
    if (heap[i] != (u8)(i ^ (i >> 12) ^ 0x3c)) require(0, "large heap byte mismatch");
  require(image[sizeof(image) - 1] == 0x5a, "heap kept the image intact");
  Log("SNX V2 LARGE HEAP READY\n");
  Yield(80);
  free((void*)heap);
  Log("SNX V2 PASS\n");
  return 0;
}
