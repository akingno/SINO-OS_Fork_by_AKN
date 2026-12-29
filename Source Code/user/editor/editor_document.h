#pragma once
#include "../../src32/types.h"

namespace editor {
constexpr u32 Limit=8u<<20, Columns=80, Rows=24;
struct Glyph { u32 bytes,width; char first,second; };
enum class Match : u8 { Found, Wrapped, Only, Missing };

struct Document {
  u8* data=nullptr;
  u32 size=0,gap=0,pos=0,line=1,lines=1,goal=0,top=0;
  bool vertical=false,crlf=false;
  u8 at(u32 p) const { return data[p<gap?p:p+Limit-size]; }
  void load(u8* storage,u32 n) {
    data=storage; size=gap=n; pos=top=0; line=lines=1; vertical=crlf=false;
    for (u32 i=0;i<n;i++) {
      if (data[i]=='\n') {
        if (lines==1) { crlf=i && data[i-1]=='\r'; }
        ++lines;
      }
    }
  }
  Glyph glyph(u32 p,u32 col=0) const {
    if (p>=size) { return {}; }
    u8 b=at(p);
    if (b=='\n') { return {1,0,0,0}; }
    if (b=='\r' && p+1<size && at(p+1)=='\n') { return {2,0,0,0}; }
    if (b=='\t') { return {1,4-col%4,' ',' '}; }
    if (b<32 || b==127) { return {1,2,'^',(char)(b^64)}; }
    if (b<128) { return {1,1,(char)b,0}; }
    const u32 n=b<194?1:b<224?2:b<240?3:b<245?4:1;
    if (n>1 && p+n<=size) {
      u8 c=at(p+1);
      bool valid=!(b==224 && c<160) && !(b==237 && c>=160) &&
                 !(b==240 && c<144) && !(b==244 && c>=144);
      for (u32 i=1;i<n;i++) { valid &= (at(p+i)&192)==128; }
      if (valid) { return {n,1,'?',0}; }
    }
    return {1,1,'?',0};
  }
  u32 previous(u32 p) const {
    if (!p) { return 0; }
    for (u32 d=2;d<=4 && d<=p;d++) {
      if (glyph(p-d).bytes==d) { return p-d; }
    }
    return p-1;
  }
  u32 start(u32 p) const {
    while (p && at(p-1)!='\n') { --p; }
    return p;
  }
  u32 end(u32 p) const {
    while (p<size && at(p)!='\n') { ++p; }
    return p<size && p && at(p-1)=='\r'?p-1:p;
  }
  void move(u32 p) {
    vertical=false;
    while (pos<p) { if (at(pos++)=='\n') { ++line; } }
    while (pos>p) { if (at(--pos)=='\n') { --line; } }
  }
  void jump(int number) {
    if (number<0) { number+=(int)lines+1; }
    u32 target=number<1?1:(u32)number>lines?lines:(u32)number;
    u32 p=0;
    while (target>1 && p<size) { if (at(p++)=='\n') { --target; } }
    move(p);
  }
  // size+1 is past the last row. An exactly full row has a successor
  // even at EOF or immediately before a newline.
  u32 next(u32 p) const {
    u32 x=0;
    while (p<size && x<Columns) {
      const auto g=glyph(p,x);
      if (!g.width) { return p+g.bytes; }
      if (x+g.width>Columns) { return p; }
      x+=g.width; p+=g.bytes;
    }
    return x==Columns?p:size+1;
  }
  u32 back(u32 p,u32 rows) const {
    // Scan each logical line once, remembering the most recent wraps.
    u32 trail[Rows+1];
    while (true) {
      u32 first=start(p),count=0;
      for (u32 i=first;i<=p;i=next(i)) { trail[count++%(Rows+1)]=i; }
      if (count>rows) { return trail[(count-1-rows)%(Rows+1)]; }
      if (!first) { return 0; }
      rows-=count; p=previous(first);
    }
  }
  u32 column(u32 a,u32 p) const {
    u32 col=0;
    while (a<p) { auto g=glyph(a,col); a+=g.bytes; col+=g.width; }
    return col;
  }
  int row() const {
    if (top>pos) { return -1; }
    u32 p=top;
    for (u32 y=0;y<Rows;y++) {
      p=next(p);
      if (pos<p) { return (int)y; }
    }
    return Rows;
  }
  void reveal(bool center=false) {
    int y=row();
    if (y<0 || y>=(int)Rows) { top=back(pos,center?Rows/2:y<0?0:Rows-1); }
  }
  void step(int delta) {
    const int old=row();
    u32 p=back(pos,0);
    if (!vertical) { goal=column(p,pos); }
    if (delta<0) { p=back(p,(u32)-delta); }
    for (int i=0;i<delta;i++) {
      u32 q=next(p);
      if (q>size) { break; }
      p=q;
    }
    if ((delta>1 || delta<-1) && old>=0 && old<(int)Rows) { top=back(p,(u32)old); }
    u32 x=0;
    while (p<size) {
      auto g=glyph(p,x);
      if (!g.width || x+g.width>goal || x+g.width>=Columns) { break; }
      p+=g.bytes; x+=g.width;
    }
    move(p); vertical=true; reveal();
  }
  static u8 lower(u8 c) { return c>='A' && c<='Z'?c+32:c; }
  Match find(const char* term,u32 n,bool reverse) {
    if (!n || n>size) { return Match::Missing; }
    u32 p=pos;
    for (u32 i=0;i<=size;i++) {
      p=reverse?(p?p-1:size):(p==size?0:p+1);
      if (p+n>size || lower(at(p))!=lower(term[0])) { continue; }
      u32 j=1;
      while (j<n && lower(at(p+j))==lower(term[j])) { ++j; }
      if (j<n) { continue; }
      const auto result=p==pos?Match::Only:(reverse?p>pos:p<pos)?Match::Wrapped:Match::Found;
      move(p); reveal(true);
      return result;
    }
    return Match::Missing;
  }
};
}
