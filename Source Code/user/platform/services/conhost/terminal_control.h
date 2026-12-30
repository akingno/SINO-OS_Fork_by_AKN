#pragma once
// Included by terminal_model.h. Positions always refer to the live viewport.
static u32 terminal_clamp(u32 n,u32 limit) { return n<limit ? n : limit-1; }
static void terminal_position(TerminalModel* m,u32 y,u32 x) {
  y=terminal_clamp(y,m->rows);
  const u32 height=m->used<m->rows ? m->used : m->rows;
  const u32 top=m->line+TERMINAL_HISTORY+m->below+1-height;
  for (u32 i=height;i<=y;i++) {
    const u32 row=(top+i)%TERMINAL_HISTORY;
    terminal_model_blank(m,row);
    m->wrapped[row]=0;
    ++m->used;
  }
  m->line=(top+y)%TERMINAL_HISTORY;
  m->below=y<height ? height-1-y : 0;
  m->column=terminal_clamp(x,m->columns);
}
static void terminal_sgr(TerminalModel* m) {
  static constexpr u8 vga[]={0,4,2,6,1,5,3,7};
  auto next=m->colors;
  for (u32 i=0;i<m->csi.count;i++) {
    const u32 n=m->csi.args[i];
    if (!n) next=terminal_default;
    else if (n==39) next.foreground=terminal_default.foreground;
    else if (n==49) next.background=terminal_default.background;
    else if (n>=30 && n<=37) next.foreground=vga[n-30];
    else if (n>=90 && n<=97) next.foreground=8+vga[n-90];
    else if (n>=40 && n<=47) next.background=vga[n-40];
    else if (n>=100 && n<=107) { next.background=8+vga[n-100]; }
    else return; // Reject the whole sequence, including unsupported extended colors.
  }
  m->colors=next;
}
static void terminal_control(TerminalModel* m,u8 final) {
  const auto& c=m->csi;
  const u32 a=c.args[0], b=c.args[1], n=a ? a : 1;
  if (c.privateMode) {
    if (c.count==1 && a==25 && (final=='h' || final=='l')) m->hidden=final=='l';
    return;
  }
  if (final=='m') { terminal_sgr(m); return; }
  if (final=='H' && c.count<=2) {
    terminal_position(m,n-1,b ? b-1 : 0);
    return;
  }
  if (c.count!=1) return;
  const u32 height=m->used<m->rows ? m->used : m->rows;
  const u32 y=height-1-m->below, x=terminal_clamp(m->column,m->columns);
  switch (final) {
    case 'A': terminal_position(m,n>y ? 0 : y-n,x); break;
    case 'B': terminal_position(m,y+n,x); break;
    case 'C': terminal_position(m,y,x+n); break;
    case 'D': terminal_position(m,y,n>x ? 0 : x-n); break;
    case 'J':
      if (a==2) {
        if (height<m->rows) {
          m->below+=m->rows-height;
          m->used=m->rows;
        }
        for (u32 i=0;i<m->rows;i++) {
          const u32 row=(m->line+TERMINAL_HISTORY+m->below-i)%TERMINAL_HISTORY;
          terminal_model_blank(m,row);
          m->wrapped[row]=0;
        }
      }
      break;
    case 'K':
      if (a==2) terminal_model_blank(m,m->line);
      else if (!a) for (u32 i=x;i<m->columns;i++) terminal_model_erase(m,i);
      break;
  }
}
// No sequence buffer. Invalid CSI consumes through its final byte. ESC
// restarts parsing, while controls and non-ASCII resume the text decoder.
static void terminal_model_write(TerminalModel* m,const u8* bytes,u32 count) {
  enum { Text, Escape, Parameters, Discard };
  auto& c=m->csi;
  for (u32 i=0;i<count;i++) {
    const u8 ch=bytes[i];
    if (ch==27) {
      terminal_model_finish(m);
      c={}; c.state=Escape;
    } else if (c.state==Text) {
      terminal_model_byte(m,ch);
    } else if (ch<32 || ch>=127) {
      c={};
      terminal_model_byte(m,ch);
    } else if (c.state==Escape) {
      if (ch=='[') { c.state=Parameters; c.count=1; c.length=2; }
      else { c={}; terminal_model_byte(m,'?'); terminal_model_byte(m,ch); }
    } else if (ch>=0x40) {
      if (c.state==Parameters && c.length<32) terminal_control(m,ch);
      c={};
    } else if (c.state!=Discard) {
      auto& value=c.args[c.count-1];
      if (++c.length>=32) c.state=Discard;
      else if (ch=='?' && c.length==3) c.privateMode=true;
      else if (ch==';' && c.count<8) ++c.count;
      else if (ch>='0' && ch<='9' && value<=999) value=(u16)(value*10+ch-'0');
      else c.state=Discard;
    }
  }
}
