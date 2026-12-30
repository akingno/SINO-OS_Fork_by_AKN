#pragma once
#include "../../../src32/task/xqtb.h"

// Diagnostic only. Never load a section into the program or trust a name
// beyond its linked string table. Keep memory and disk work bounded.
namespace symbols {
struct Section {
  u32 name,type,flags,address,offset,bytes,link,info,alignment,stride;
};
struct Symbol {
  u32 name,value,bytes;
  u8 info,other;
  u16 section;
};
static_assert(sizeof(Section)==40 && sizeof(Symbol)==16);
struct Reader {
  int file;
  u64 size;
  bool read(u64 offset,void* out,u32 bytes) const {
    if (offset+bytes>size) return false;
    while (bytes) {
      int n=FileReadAtV2(file,offset,out,bytes);
      if (n<=0 || (u32)n>bytes) return false;
      out=(u8*)out+n; offset+=n; bytes-=n;
    }
    return true;
  }
  bool lookup(u32 pc,char (&name)[128]) const {
    using namespace xqtb::detail;
    static u8 first[4096];
    static Section sections[128];
    xqtb::Image image{};
    u32 bytes=size<4096?(u32)size:4096;
    if (!read(0,first,bytes) || !xqtb::validate(first,bytes,size,image) ||
        pc<image.code.address || pc-image.code.address>=image.code.fileBytes) return false;
    u32 table=word(first+32),count=half(first+48);
    u64 end=u64(image.code.offset)+image.code.fileBytes;
    if (image.data.fileBytes) end=u64(image.data.offset)+image.data.fileBytes;
    const u32 names=half(first+50);
    if (names>=count || half(first+46)!=40 || !count || count>128 || table<end || table%4 ||
        !read(table,sections,count*40) || sections[0].type) return false;
    const Section* sym=nullptr;
    for (u32 i=1;i<count;++i) {
      auto& s=sections[i];
      if (s.type!=8 && u64(s.offset)+s.bytes>size) return false;
      if (s.type!=2) continue;
      if (sym || s.stride!=16 || s.bytes%16 || s.bytes>1024*1024 ||
          s.link>=count || s.offset<end || s.offset%4) return false;
      sym=&s;
    }
    if (!sym || sym->link==names) return false;
    const auto& strings=sections[sym->link];
    if (strings.type!=3 || strings.offset<end || !strings.bytes) return false;
    auto overlaps=[](u32 a,u32 as,u32 b,u32 bs) {
      return a<u64(b)+bs && b<u64(a)+as;
    };
    if (overlaps(strings.offset,strings.bytes,sym->offset,sym->bytes) ||
        overlaps(table,count*40,sym->offset,sym->bytes) ||
        overlaps(table,count*40,strings.offset,strings.bytes)) return false;
    char nul;
    if (!read(strings.offset,&nul,1) || nul ||
        !read(u64(strings.offset)+strings.bytes-1,&nul,1) || nul) return false;
    static Symbol batch[128];
    u32 match=0;
    for (u32 pos=0;pos<sym->bytes;) {
      u32 part=sym->bytes-pos;
      if (part>sizeof(batch)) part=sizeof(batch);
      if (!read(u64(sym->offset)+pos,batch,part)) return false;
      pos+=part;
      for (u32 i=0;i<part/16;++i) {
        const auto& f=batch[i];
        if ((f.info&15)!=2 || !f.bytes || pc<f.value || pc-f.value>=f.bytes) continue;
        if (match || !f.name || f.name>=strings.bytes || !f.section || f.section>=count) return false;
        const auto& code=sections[f.section];
        if (code.type!=1 || (code.flags&7)!=6 || code.address<image.code.address ||
            code.offset!=image.code.offset+(code.address-image.code.address) ||
            u64(code.address)+code.bytes>u64(image.code.address)+image.code.fileBytes ||
            f.value<code.address || u64(f.value)+f.bytes>u64(code.address)+code.bytes) return false;
        match=f.name;
      }
    }
    if (!match) return false;
    u32 n=strings.bytes-match;
    if (n>sizeof(name)) n=sizeof(name);
    if (!read(u64(strings.offset)+match,name,n)) return false;
    for (u32 i=0;i<n;++i) {
      if (!name[i]) return i!=0;
      if (name[i]<'!' || name[i]>'~') return false;
    }
    return false;
  }
};
inline bool resolve(const char* path,u32 pc,char (&name)[128]) {
  if (!*path) return false;
  int file=Open(path,FS_READ);
  if (file<0) return false;
  FileStatV2 stat{};
  bool ok=FileGetStatV2(file,&stat)==S_OK && stat.readonly && Reader{file,stat.length}.lookup(pc,name);
  Close(file);
  return ok;
}
}
