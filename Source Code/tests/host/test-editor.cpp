#include <cassert>
#include <cstring>
#include <vector>
#include <random>
#include <string>
static bool denied;
static void* testAlloc(size_t n) { return denied?nullptr:malloc(n); }
#define malloc testAlloc
#include "../../user/editor/editor_history.h"
#undef malloc
using namespace editor;
static u8 buffer[Limit];
static Document d;
static void load(const char* s) {
  memcpy(buffer,s,strlen(s)); d.load(buffer,strlen(s));
}
int main(int argc,char** argv) {
  assert(argc==2);
  assert(d.layout(80,25));
  auto test=[&](const char* s){ return !strcmp(argv[1],s); };
  History h;
  auto insert=[&](const char* s){ return h.change(d,d.pos,0,(const u8*)s,strlen(s),Action::Type); };
  auto paste=[&](){ return h.change(d,d.pos,0,h.clip,h.clipped,Action::Single); };
  if (test("units")) {
    memcpy(buffer,"\r\n\r\0\177",5); d.load(buffer,5);
    assert(d.lines==2 && d.crlf && d.glyph(0).bytes==2 && d.previous(2)==0);
    assert(d.glyph(2).second=='M' && d.glyph(3).second=='@' && d.glyph(4).second=='?');
  } else if (test("utf8")) {
    load("中🙂\xed\xa0\x80\xc0\x80\xe0\x80\x80\xe2\x82");
    assert(d.glyph(0).bytes==3 && d.glyph(0).width==2 && d.previous(7)==3);
    d.move(7);
    assert(!d.layout(1,1) && d.columns==80 && d.layout(160,50) && d.bodyRows==49 && d.pos==7);
    for (u32 p=7;p<d.size;++p) { assert(d.glyph(p).bytes==1); }
  } else if (test("exact")) {
    memset(buffer,'x',81); d.load(buffer,80);
    assert(d.next(0)==80 && d.next(80)==81 && d.back(80,1)==0);
    d.load(buffer,81); assert(d.back(81,0)==80);
    buffer[80]='\n'; d.load(buffer,81); assert(d.back(81,1)==80);
    // At the final column a tab fits, but the two-cell NUL moves to the next row.
    for (u8 last : {9,0}) {
      buffer[79]=last;
      d.load(buffer,80);
      assert(d.next(0)==(last?80u:79u) && d.back(80,1)==0);
    }
  } else if (test("wrap")) {
    std::mt19937 random(77);
    for (u32 i=0;i<30000;++i) { buffer[i]=(u8)random(); }
    d.load(buffer,30000);
    std::vector<u32> rows;
    for (u32 p=0;p<=d.size;p=d.next(p)) {
      rows.push_back(p);
      for (u32 n=0;n<=24;n++) { assert(d.back(p,n)==rows[rows.size()>n?rows.size()-n-1:0]); }
    }
  } else if (test("column")) {
    load("abcdef\nx\nabcdef"); d.move(5); d.step(1); assert(d.pos==8);
    d.step(1); assert(d.pos==14); d.step(-1); d.step(-1); assert(d.pos==5);
  } else if (test("page")) {
    memset(buffer,'\n',100); d.load(buffer,100); d.move(7); d.step(22);
    assert(d.pos==29 && d.row()==7); d.step(-22); assert(d.row()==7 && d.pos==7);
  } else if (test("jump")) {
    load("x\r\ny\n"); d.jump(-1); assert(d.line==3); d.jump(-2); assert(d.pos==3);
    d.jump(0); assert(!d.pos); d.jump(100); assert(d.pos==5);
  } else if (test("search")) {
    load("aAaX"); assert(d.find("aa",2,false)==Match::Found && d.pos==1);
    assert(d.find("aa",2,false)==Match::Wrapped && !d.pos);
    assert(d.find("x",1,true)==Match::Wrapped && d.pos==3);
    assert(d.find("X",1,true)==Match::Only && d.find("xx",2,false)==Match::Missing && d.pos==3);
  } else if (test("random")) {
    load("");
    std::vector<std::string> states{""};
    std::mt19937 rng(17);
    u32 index=0;
    for (int i=0;i<5000;i++) {
      auto s=states[index];
      u32 p=rng()%(s.size()+1),op=rng()%6;
      if (op==0 && index) { assert(h.undo(d,false)); --index; }
      else if (op==1 && index+1<states.size()) { assert(h.undo(d,true)); ++index; }
      else {
        u32 n=p<s.size() && op==2?1:0;
        const u8 b=rng()%9?'x':'\n';
        assert(h.change(d,p,n,&b,1-n,Action::Single)==Result::Ok);
        s.replace(p,n,1-n,b); states.resize(++index); states.push_back(s);
      }
      assert(d.size==states[index].size());
      u32 lines=1,line=1;
      for (u32 k=0;k<d.size;k++) {
        assert(d.at(k)==(u8)states[index][k]);
        if (d.at(k)=='\n') { ++lines; if (k<d.pos) { ++line; } }
      }
      assert(line==d.line && lines==d.lines);
    }
  } else if (test("merge")) {
    load("");
    for (int i=0;i<100;i++) { insert("a"); }
    assert(h.undo(d,false) && !d.size && !h.dirty()); h.undo(d,true);
    for (int i=0;i<60;i++) { h.change(d,d.pos-1,1,nullptr,0,Action::Backspace); }
    h.undo(d,false); assert(d.size==100);
    for (int i=0;i<5;i++) { h.change(d,0,1,nullptr,0,Action::Delete); }
    h.undo(d,false); assert(d.size==100);
  } else if (test("saved")) {
    load(""); insert("a"); h.mark(); insert("b"); h.undo(d,false);
    assert(!h.dirty()); h.undo(d,false); insert("c"); assert(h.dirty() && !h.undo(d,true));
  } else if (test("clip")) {
    load("a\nb\nc"); h.grab(d,true); h.grab(d,true);
    assert(d.size==1 && h.clipped==4); paste(); paste();
    assert(d.size==9 && d.lines==5); h.undo(d,false);h.undo(d,false);h.undo(d,false);
    assert(!h.dirty() && d.size==5);
  } else if (test("last")) {
    load("a\nlast"); d.jump(2); h.grab(d,true); assert(d.size==2 && h.clipped==4);
    h.undo(d,false); h.grab(d,false); assert(d.size==6 && d.pos==6); paste(); assert(d.size==10);
  } else if (test("crlf")) {
    load("a\r\nb"); d.move(1); insert("\r\n"); assert(d.lines==3 && d.pos==3);
    h.change(d,1,2,nullptr,0,Action::Backspace); assert(d.size==4 && d.lines==2);
  } else if (test("full")) {
    memset(buffer,'z',Limit); d.load(buffer,Limit);
    assert(insert("a")==Result::Full && d.at(0)=='z' && !h.dirty());
  } else if (test("oom")) {
    load("still"); denied=true;
    assert(insert("fail")==Result::Memory && h.grab(d,true)==Result::Memory);
    assert(!h.dirty() && d.size==5 && d.at(0)=='s');
  } else { return 1; }
  h.clear();
}
