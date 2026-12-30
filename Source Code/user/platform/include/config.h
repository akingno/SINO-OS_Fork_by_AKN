#pragma once
#include "../../../src32/types.h"

namespace pavonis::config {
constexpr u32 limit=4096;
struct Result {
  u32 row;
  const char* error;
};
struct Field {
  const char* p;
  u32 size;
  bool equals(const char* s) const {
    for (u32 i=0;i<size;i++) {
      if (!s[i] || p[i]!=s[i]) { return false; }
    }
    return !s[size];
  }
};
inline Field trim(const char* data,u32 begin,u32 end) {
  while (begin<end && (data[begin]==' ' || data[begin]=='\t')) { ++begin; }
  while (end>begin && (data[end-1]==' ' || data[end-1]=='\t')) { --end; }
  return {data+begin,end-begin};
}
// Slices borrow the input. Consumers validate a temporary object before applying it.
template<class Accept>
Result parse(const char* data,u32 size,Accept accept) {
  if (size>limit) { return {0,"file exceeds 4096 bytes"}; }
  u32 pos=0;
  for (u32 row=1;pos<size;++row) {
    const u32 start=pos;
    while (pos<size && data[pos]!='\n') { ++pos; }
    u32 end=pos;
    if (pos<size) {
      ++pos;
      if (end>start && data[end-1]=='\r') { --end; }
    }
    u32 sep=size;
    for (u32 i=start;i<end;++i) {
      if (data[i]=='#') { end=i; break; }
      if (data[i]=='=') {
        if (sep!=size) { return {row,"multiple '='"}; }
        sep=i;
      }
    }
    if (!trim(data,start,end).size) { continue; }
    if (sep==size) { return {row,"expected key=value"}; }
    const Field key=trim(data,start,sep),value=trim(data,sep+1,end);
    if (!key.size || !value.size) { return {row,"empty key or value"}; }
    if (const char* reason=accept(key,value,row)) { return {row,reason}; }
  }
  return {};
}
}
