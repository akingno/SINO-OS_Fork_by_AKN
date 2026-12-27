#include "../../../src32/task/xqtb.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>
#include <sys/mman.h>

using Bytes = std::vector<u8>;
static Bytes readFile(const char* path) {
    std::ifstream file(path, std::ios::binary);
    assert(file);
    return Bytes(std::istreambuf_iterator<char>(file), {});
}
static bool valid(const Bytes& b) {
    xqtb::Image out;
    return xqtb::validate(b.data(), b.size()<4096 ? b.size() : 4096, b.size(), out);
}
static void set(Bytes& b, u32 pos, u32 value) {
    for (unsigned i=0;i<4;i++) b.at(pos+i) = value >> (i*8);
}
static void pass(const char* name) { std::puts(name); std::fflush(stdout); }

int main() {
    const auto good = readFile("out/hello.xqtb");
    constexpr u32 note=52, rx=84, rw=116, payload=148;
    auto bad = [&](u32 pos, u32 value) {
        Bytes b = good; set(b,pos,value); assert(!valid(b));
    };
    for (auto name : {"conhost","gsh","gcmd","hello"}) {
        auto s = std::string("out/")+name+".xqtb";
        assert(valid(readFile(s.c_str())));
    }
    assert(valid(readFile("minimal.elf")));
    const auto huge = readFile("pure-bss.elf");
    assert(valid(huge));
    pass("accept");
    assert(!valid({}) && !valid({'t','x','t'}));
    Bytes pe(512); pe[0]='M'; pe[1]='Z'; set(pe,60,128); set(pe,128,0x4550);
    assert(!valid(pe));
    pass("non-elf");
    bad(4,0x10102); bad(4,0x10201); bad(16,0x3e0002); bad(16,0x30003);
    bad(20,2); bad(40,0x200040); bad(8,1);
    pass("identity");
    assert(!valid(readFile("linux.elf")));
    bad(payload+12,0x44434241); bad(payload+8,2);
    pass("foreign");
    bad(payload+20,0); bad(payload+20,2);
    pass("abi");
    bad(rw,2); bad(rw,3); bad(rw,7);
    pass("dynamic");
    bad(44,0); bad(44,17); bad(44,65535); bad(28,4092); bad(28,0xfffffffc);
    pass("table");
    bad(payload,0xffffffff); bad(payload+4,0xfffffffc); bad(payload,7);
    bad(note+16,23); bad(note+4,4080);
    auto b=good;
    b[payload+12]='p'; assert(!valid(b));
    b=good; b[payload+19]=1; assert(!valid(b));
    b=good; set(b,payload,5); std::memcpy(&b[payload+12],"SINO\0\0\0",8); assert(!valid(b));
    b=good; set(b,note+16,48); set(b,note+20,48);
    std::memcpy(&b[payload+24],&b[payload],24); assert(!valid(b));
    b[payload+36]='X'; assert(valid(b));
    pass("note");
    bad(rx+4,0); bad(rx+4,0x1001); bad(rx+28,512); bad(rw+8,0x40000001);
    bad(rw+4,0xfffff000); bad(rw+8,0x80000000); bad(rw+20,0xfffffffe);
    bad(rw+20,1); bad(rw+8,0x40000000); bad(rw+4,4096); bad(rx+8,0x3ffff000);
    pass("ranges");
    bad(rx+24,7); bad(rw+24,7); bad(24,0x3fffffff);
    bad(24,0x40000000+xqtb::detail::word(good.data()+rx+16));
    pass("permissions");
    // Put the last readable byte immediately before an inaccessible page.
    auto area = static_cast<u8*>(mmap(nullptr,8192,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0));
    assert(area!=MAP_FAILED && !mprotect(area+4096,4096,PROT_NONE));
    xqtb::Image out{};
    const auto last = xqtb::detail::word(good.data()+rw+4)+xqtb::detail::word(good.data()+rw+16);
    for (u32 n=0;n<=good.size();++n) {
        u32 len=n<4096?n:4096;
        u8* start=area+4096-len;
        if (n<=4096 && len) std::memcpy(start,good.data(),len);
        assert(xqtb::validate(start,len,n,out)==(n>=last));
    }
    for (u32 pos=0;pos<payload+24;++pos) {
        for (unsigned v=0;v<256;++v) {
            area[pos]=v;
            if (xqtb::validate(area,4096,good.size(),out)) assert(out.abi==1 && out.code.fileBytes);
            else assert(!out.entry && !out.abi);
        }
        area[pos]=good[pos];
    }
    munmap(area,8192);
    pass("bounds");
    assert(xqtb::validate(huge.data(),4096,huge.size(),out));
    assert(!out.data.fileBytes && out.data.memoryBytes==0x18000000);
    b=good; set(b,rw+20,0x20000000); assert(valid(b));
    pass("large");
}
