#pragma once
#include "editor_document.h"
namespace editor {

enum class Action : u8 { Single, Type, Backspace, Delete, Cut };
enum class Result : u8 { Ok, Full, Memory, Empty };

struct Record {
  Record *older,*newer;
  u32 offset,removed,added,before,after,capacity;
  Action kind;
  u8* bytes;
  u8* payload() const { return bytes+(kind==Action::Backspace?capacity-removed:0); }
};

struct History {
  Record *current=nullptr,*redo=nullptr,*saved=nullptr;
  bool merging=false,saveValid=true,collecting=false;
  u8* clip=nullptr;
  u32 clipped=0;
  bool dirty() const { return !saveValid || current!=saved; }
  void stop() { merging=collecting=false; }
  void mark() { stop(); saved=current; saveValid=true; }
  void discard() {
    while (redo) {
      auto* r=redo; redo=r->newer;
      if (r==saved) { saveValid=false; saved=nullptr; }
      free(r->bytes); free(r);
    }
    if (current) { current->newer=nullptr; }
  }
  void clear() {
    while (current) { redo=current; current=current->older; }
    discard(); free(clip); *this=History{};
  }
  // The removed bytes become the new gap. Do not move data until both
  // the history record and any replacement clipboard have been allocated.
  static void replace(Document& d,u32 p,u32 erase,const u8* text,u32 n,u32 caret) {
    d.move(p);
    const u32 hole=Limit-d.size;
    if (p<d.gap) {
      for (u32 i=d.gap;i>p;--i) { d.data[i-1+hole]=d.data[i-1]; }
    } else if (hole) {
      for (u32 i=d.gap;i<p;i++) { d.data[i]=d.data[i+hole]; }
    }
    d.gap=p;
    for (u32 i=0;i<erase;i++) { if (d.at(p+i)=='\n') { --d.lines; } }
    for (u32 i=0;i<n;i++) {
      d.data[p+i]=text[i];
      if (text[i]=='\n') { ++d.lines; }
    }
    d.size=d.size-erase+n; d.gap=p+n;
    // A deletion can join a CR and LF or two formerly invalid UTF-8 bytes.
    for (u32 k=1;k<=3 && k<=caret;k++) {
      if (d.glyph(caret-k).bytes>k) { caret-=k; break; }
    }
    d.move(caret);
    if (d.top>=p && d.top) { d.top=d.back(d.pos,0); }
    d.reveal();
  }
  Result change(Document& d,u32 p,u32 erase,const u8* text,u32 n,Action kind) {
    if (!erase && !n) { stop(); return Result::Empty; }
    if (n>Limit-d.size+erase) { return Result::Full; }
    const bool join=merging && current && current->kind==kind && kind!=Action::Single &&
        (kind==Action::Backspace?p+erase==current->offset:p==current->offset+current->added);
    auto* r=join?current:(Record*)calloc(1,sizeof(Record));
    if (!r) { return Result::Memory; }
    const u32 need=r->removed+r->added+n+erase;
    if (need>r->capacity) {
      const u32 cap=need<32?32:need+need/2;
      auto* bytes=(u8*)malloc(cap);
      if (!bytes) { if (!join) { free(r); } return Result::Memory; }
      if (join) {
        memcpy(bytes+(kind==Action::Backspace?cap-r->removed:0),r->payload(),r->removed+r->added);
      }
      free(r->bytes); r->bytes=bytes; r->capacity=cap;
    }
    discard();
    if (!join) {
      r->older=current; r->before=d.pos; r->kind=kind; r->offset=p;
      if (current) { current->newer=r; }
      current=r;
    }
    u8* out=r->bytes+r->removed+r->added;
    if (kind==Action::Backspace) { r->offset=p; out=r->bytes+r->capacity-need; }
    for (u32 i=0;i<erase;i++) { out[i]=d.at(p+i); }
    if (n) { memcpy(out+erase,text,n); }
    r->removed+=erase; r->added+=n;
    replace(d,p,erase,text,n,p+n);
    r->after=d.pos; merging=true; collecting=false;
    return Result::Ok;
  }
  bool undo(Document& d,bool forward) {
    stop();
    Record* r=forward?redo:current;
    if (!r) { return false; }
    if (forward) {
      replace(d,r->offset,r->removed,r->payload()+r->removed,r->added,r->after);
      current=r; redo=r->newer;
    } else {
      replace(d,r->offset,r->added,r->payload(),r->removed,r->before);
      redo=r; current=r->older;
    }
    return true;
  }
  Result grab(Document& d,bool cut) {
    u32 a=d.start(d.pos),b=d.end(a);
    b+=d.glyph(b).bytes;
    if (a==b) { return Result::Empty; }
    const u32 prefix=collecting?clipped:0;
    if (prefix>Limit-(b-a)) { return Result::Full; }
    auto* next=(u8*)malloc(prefix+b-a);
    if (!next) { return Result::Memory; }
    if (prefix) { memcpy(next,clip,prefix); }
    for (u32 i=a;i<b;i++) { next[prefix+i-a]=d.at(i); }
    if (cut) {
      auto rc=change(d,a,b-a,nullptr,0,Action::Cut);
      if (rc!=Result::Ok) { free(next); return rc; }
    } else { d.move(b); d.reveal(); merging=false; }
    free(clip); clip=next; clipped=prefix+b-a; collecting=true;
    return Result::Ok;
  }
};
}
