#include "../../src32/task/xqtb.h"
#include <cstdio>
#include <fstream>

int main(int argc, char** argv) {
  if (argc != 2) return 2;
  std::ifstream in(argv[1], std::ios::binary | std::ios::ate);
  const auto size = in.tellg();
  if (size < 0) return 2;
  u8 prefix[xqtb::Page];
  in.seekg(0);
  in.read(reinterpret_cast<char*>(prefix), sizeof(prefix));
  xqtb::Image image;
  if (!xqtb::validate(prefix,in.gcount(),size,image)) {
    std::fprintf(stderr,"Invalid Pavonis ELF: %s\n",argv[1]);
    return 1;
  }
  std::printf("entry=%08x abi=%u rx=%u rw=%u bss=%u\n", image.entry,image.abi,
              image.code.fileBytes,image.data.fileBytes,image.data.memoryBytes-image.data.fileBytes);
}
