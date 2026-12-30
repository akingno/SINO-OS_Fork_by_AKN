#pragma once
#include "../platform/lib/cpu_name.h"
#include "shell_banner.h"

namespace pavonis::fetch {
struct Display {
  u32 width=0;
  u8 bg=0,fg=7;
  bool shell=false;
  void configure(const char* context,u32 columns) {
    if (!context || !context[0] || context[1]<'0' || context[1]>'7' ||
        !context[2] || context[3]) { return; }
    for (u8 i=0;i<16;++i) {
      if ("0123456789abcdef"[i]==context[2]) {
        shell=true;
        width=context[0]=='1' ? columns : 0;
        bg=context[1]-'0';
        fg=i==bg ? (bg==7 ? 0 : 7) : i;
        return;
      }
    }
  }
};
struct Field { const char* label; const char* value; };

// A row contains at most ten colored glyphs, two field styles and 96
// printable bytes, or eight background changes. Reset before every newline.
struct Row {
  char bytes[256];
  u32 used=0;
  void add(char c) { bytes[used++]=c; }
  void append(const char* s) { while (*s) { add(*s++); } }
  void color(u8 fg,u8 bg) {
    append("\033[");
    add(fg<8 ? '3' : '9');
    add('0'+branding::ansi[fg%8]);
    add(';');
    if (bg>=8) { append("10"); } else { add('4'); }
    add('0'+branding::ansi[bg%8]);
    add('m');
  }
  void eye(u32 y,u8 bg) {
    const char* marks=y<branding::eyeHeight ? branding::eye(y) : "          ";
    u8 last=16;
    for (u32 x=0;x<branding::eyeWidth;++x) {
      const u8 ink=branding::ink(marks[x],bg);
      if (ink!=last) { color(ink,bg); last=ink; }
      add(marks[x]==' ' ? ' ' : '#');
    }
  }
  void value(const char* text,u32 limit) {
    u32 n=0;
    while (text[n]) { ++n; }
    if (n<=limit) { append(text); return; }
    while (limit>3) { add(*text++); --limit; }
    while (limit) { add('.'); --limit; }
  }
};
template<class Write>
int render(Display d,const Field* fields,u32 count,Write write) {
  const u32 indent=d.width>=56 ? branding::eyeWidth+3 : 0;
  Row row{};
  auto send=[&]() {
    if (d.width) { row.append("\033[0m"); }
    row.add('\n');
    const int rc=write(row.bytes,row.used);
    row.used=0;
    return rc;
  };
  if (!indent && d.width>branding::eyeWidth) {
    for (u32 y=0;y<branding::eyeHeight;++y) {
      row.eye(y,d.bg);
      if (send()<0) { return 1; }
    }
  }
  for (u32 i=0;i<count;++i) {
    if (indent) { row.eye(i,d.bg); row.append("   "); }
    if (d.width) { row.color(11,d.bg); }
    row.append(fields[i].label);
    row.append(": ");
    u32 label=2;
    while (fields[i].label[label-2]) { ++label; }
    if (d.width) {
      while (label<10) { row.add(' '); ++label; }
      row.color(d.fg,d.bg);
    }
    row.value(fields[i].value,d.width>indent+label ? d.width-indent-label-1 : ~0u);
    if (send()<0) { return 1; }
  }
  if (d.width) {
    for (u8 base=0;base<16;base+=8) {
      row.color(d.fg,d.bg);
      for (u32 i=0;i<indent;++i) { row.add(' '); }
      for (u8 i=0;i<8;++i) {
        row.color(d.fg,base+i);
        row.append(d.width>indent+24 ? "   " : d.width>indent+16 ? "  " : " ");
      }
      if (send()<0) { return 1; }
    }
  }
  return 0;
}
}
