#pragma once
#include "boot-layout.h"
#include "terminal_cells.h"

namespace fb {
constexpr u32 Width=8, Height=16, Window=0xffc00000u;
static_assert(BOOT_VIDEO_COLUMNS==TerminalMaxColumns && BOOT_VIDEO_ROWS==TerminalMaxRows);
static_assert((u64)Window+BOOT_VIDEO_WINDOW==(1ull<<32));
struct Channel { u8 bits,shift; };
struct Mode {
  u16 size,version,id;
  u8 depth,forced;
  u16 width,height,pitch;
  Channel red,green,blue;
  u32 physical,span,mapped;
  u32 columns() const { return width/Width; }
  u32 rows() const { return height/Height; }
};
static_assert(sizeof(Mode)==BOOT_VIDEO_BYTES && __builtin_offsetof(Mode,physical)==20);

inline bool valid(const Mode& m) {
  if (m.size!=sizeof(m) || m.version!=BOOT_VIDEO_VERSION || !m.id || m.id>511 ||
      m.depth!=32 || m.forced || m.width<640 || m.height<400 ||
      !terminal_dimensions(m.columns(),m.rows()) || m.pitch<m.width*4 ||
      m.physical<0x40000000u) { return false; }
  u32 mask=0;
  const Channel channels[]={m.red,m.green,m.blue};
  for (auto ch:channels) {
    if (ch.bits!=8 || ch.shift>24 || (mask&(255u<<ch.shift))) { return false; }
    mask|=255u<<ch.shift;
  }
  const u64 span=(u64)m.pitch*m.height;
  const u64 bytes=(span+(m.physical&4095)+4095)&~4095ull;
  return m.span==span && m.mapped==bytes && bytes<=BOOT_VIDEO_WINDOW &&
         (u64)(m.physical&~4095u)+bytes<=1ull<<32;
}

// Reject even partial usable-RAM aliases. Saturate firmware lengths at 4 GiB.
template<class Entry>
inline bool isolated(const Mode& m,const Entry* map,u32 count) {
  if (!count || count>32) { return false; }
  const u64 lo=m.physical&~4095u,hi=lo+m.mapped;
  for (u32 i=0;i<count;++i) {
    const auto& e=map[i];
    if (e.type==1 && (e.attributes&1) && !e.base_hi && e.base<hi &&
        (e.length_hi || (e.length && (u64)e.base+e.length>lo))) { return false; }
  }
  return true;
}

struct PACKED Pixel { u32 value; };
struct Raster {
  Mode mode;
  volatile u8* memory;
  const u8* font;
  u32 palette[16];
  u32 cursor;
  // Rendered ASCII and the two palette indices. Tail ownership is tracked separately.
  // A printable glyph is never zero, so zero denotes an invalid shadow.
  u16 shadow[TerminalMaxColumns*TerminalMaxRows];

  void init(const Mode& m,volatile u8* base,const u8* glyphs) {
    mode=m;
    memory=base;
    font=glyphs;
    cursor=~0u;
    constexpr u32 rgb[]={0,0x0000aa,0x00aa00,0x00aaaa,0xaa0000,0xaa00aa,0xaa5500,0xaaaaaa,
                        0x555555,0x5555ff,0x55ff55,0x55ffff,0xff5555,0xff55ff,0xffff55,0xffffff};
    for (u32 i=0;i<16;++i) {
      palette[i]=((rgb[i]>>16)<<m.red.shift) | (((rgb[i]>>8)&255)<<m.green.shift) |
                 ((rgb[i]&255)<<m.blue.shift);
    }
    invalidate();
    // Clear only the fractional right/bottom margins, never pitch padding.
    for (u32 y=0;y<m.height;++y) {
      for (u32 x=y<m.rows()*Height ? m.columns()*Width : 0;x<m.width;++x) {
        pixel(x,y,0);
      }
    }
  }
  void invalidate() {
    for (u32 i=0;i<mode.columns()*mode.rows();++i) { shadow[i]=0; }
    cursor=~0u;
  }
  void pixel(u32 x,u32 y,u32 color) {
    reinterpret_cast<volatile Pixel*>(memory+y*mode.pitch+4*x)->value=color;
  }
  u32 paint(u32 pos) {
    const u32 glyph=shadow[pos];
    const u32 left=(pos%mode.columns())*Width,top=(pos/mode.columns())*Height;
    const u32 fg=palette[(glyph>>8)&15],bg=palette[(glyph>>12)&15];
    for (u32 y=0;y<Height;++y) {
      u8 bits=font[(glyph&127)*Height+y];
      if (cursor==pos && y>=Height-2) { bits=255; }
      for (u32 x=0;x<Width;++x) { pixel(left+x,top+y,(bits&(128>>x)) ? fg : bg); }
    }
    return Width*Height*4;
  }
  u32 put(u32 pos,u16 glyph) {
    if (shadow[pos]==glyph) { return 0; }
    shadow[pos]=glyph;
    return paint(pos);
  }
  u32 move(u32 next) {
    if (cursor==next) { return 0; }
    const u32 old=cursor;
    cursor=next;
    u32 bytes=0;
    if (old!=~0u && shadow[old]) { bytes+=paint(old); }
    if (next!=~0u && shadow[next]) { bytes+=paint(next); }
    return bytes;
  }
};
}
