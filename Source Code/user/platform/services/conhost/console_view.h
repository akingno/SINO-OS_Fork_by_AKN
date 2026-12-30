#pragma once
#include "terminal_model.h"
#include "../../../../src32/api.h"

// Stripes always include both halves of each glyph. A retry starts at y=0.
template<class Submit>
int console_view_draw(const TerminalModel& m,TerminalCursor caret,const ConsoleView& view,
                      TerminalCell (&cells)[ConsoleCellBudget],Submit submit) {
  if (m.columns!=view.columns || m.rows!=view.rows || !terminal_dimensions(m.columns,m.rows)) {
    return S_CHANGED;
  }
  u32 cursor=ConsoleHidden;
  for (u32 y=0;y<m.rows;) {
    const u32 capacity=ConsoleCellBudget/m.columns;
    const u32 count=m.rows-y<capacity ? m.rows-y : capacity;
    for (u32 i=0;i<count;++i) {
      auto row=terminal_model_visible(&m,caret,y+i);
      if (row.cursor<m.columns) { cursor=(y+i)*m.columns+row.cursor; }
      for (u32 x=0;x<m.columns;++x) {
        cells[i*m.columns+x]=row.cells ? row.cells[x] : TerminalCell{' ',7,m.editBackground,0};
      }
    }
    const bool last=y+count==m.rows;
    ConsoleRegion region{sizeof(ConsoleRegion),ConsoleVersion,view.control,view.binding,view.layout,
                         0,y,m.columns,count,m.columns,(u32)(__UINTPTR_TYPE__)cells,
                         (u32)(count*m.columns*sizeof(TerminalCell)),last,last?cursor:ConsoleHidden};
    int rc=submit(region);
    if (rc<0) { return rc; }
    y+=count;
  }
  return S_OK;
}
