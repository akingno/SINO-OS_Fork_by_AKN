# Foreground terminal applications

Include `terminal_sdk.h` in a Ring 3 XQTB program. Use one Screen per
foreground session, from a single input reader. The caller owns the standard
streams and must explicitly leave on every normal path after successful entry.

```cpp
#include "terminal_sdk.h"

int main() {
  using namespace pavonis::terminal;
  const auto* args = StartupVector();
  if (!args) { return 2; }
  Screen screen;
  int rc = screen.enter(args->in, args->out);
  if (rc < 0) {
    const char msg[] = "foreground terminal required\n";
    StreamWriteAll(args->err, msg, sizeof(msg)-1);
    return 1;
  }
  u32 column = 0;
  for (;;) {
    if ((rc = screen.clear()) < 0 || (rc = screen.move(0, column)) < 0 ||
        (rc = screen.text("@")) < 0) { break; }
    Event e{};
    rc = screen.next(e);
    if (rc < 0 || e.key == Key::Eof ||
        (e.key == Key::Text && e.value == 'q')) { break; }
    if (e.key == Key::Left && column) { --column; }
    if (e.key == Key::Right && column+1 < screen.width()) { ++column; }
    if (e.key == Key::Resize) { column = 0; }
    // Resume redraws from the retained column on the next loop iteration.
  }
  const int cleanup = screen.leave();
  return rc < 0 || cleanup < 0 ? 1 : 0;
}
```

## Ownership and errors

Use the attached terminal's standard input and output. Entry checks stream
directions, foreground access and dimensions before saving the mode and
requesting processed, ordered input. Redirected streams fail with S_DENIED.
Pending input converts to events on entry, up to 64. Report any failure on
stderr. A failed initial write triggers best-effort cleanup and returns the
original error. A repeated enter on an active object returns S_BUSY.

Leave discards unsubmitted drawing, resets attributes, shows the cursor and
attempts mode restoration even after an output error. It checks ownership
and the input epoch first. A stale session cannot restore its old mode.
Repeated leave succeeds without further output. There is no blocking
destructor or crash cleanup in this library.

## Drawing and input

- `width()` and `height()` count cells. `move(row,column)` is zero based.
  `clear()` and `clearLine()` erase in place. Position the cursor explicitly.
- `cursor(false)` hides the cursor. `colors(fg,bg)` takes palette indices
  0–15 and 0–7 respectively. `reset()` restores default attributes.
  Invalid coordinates and colors return S_INVALID.
- `text(p,n)` replaces C0 bytes and DEL with '?'. Use positioning for
  line breaks. `flush()` submits pending bytes from a 4096-byte buffer,
  continuing after short writes. Check each return value.
- `next(event)` flushes and waits. Text carries one byte. Arrows, Backspace,
  Enter, Resize and Eof have separate keys. Resize updates the dimensions.
  After Eof, another read returns S_CLOSED. Unknown keys produce Other.
  Home, End, PageUp, PageDown and Delete have distinct keys. Ctrl and Alt
  expose the raw value. Alt is 0x400 OR the unshifted ASCII byte.
  By default Ctrl+C cancels the job and Ctrl+D delivers EOF.
  Use `enter(in,out,true)` to receive both as Ctrl events (3 and 4).
  Ctrl+Z remains a system action. `pushScreen()` advances the visible
  screen into scrollback before drawing a new page.
  When fg continues a suspended ordered-input program, next returns
  Key::Resume with updated dimensions before new keystrokes. It validates
  the foreground group and new epoch and discards unsubmitted drawing.
  Redraw from the application's own state, including colors and cursor
  visibility. The console resets display state at handoff even if the
  program exits without leaving. Do not mix event reads with StreamRead.
  See [session operations](terminal-sessions.md).

## Buffered command output

Include `output.h` and call `pavonis::Output out; out.open(handle, storage, sizeof storage);`
with a caller-owned byte array. Check open, write, read and final flush results.
Only files are automatically buffered. Use `out.read(input, data, size)`
to flush before a blocking wait. `bind` enables explicit batching for
screen drawing. The first output error remains until a new bind or open.
Flush confirms writes to the stream. File commit remains the caller's job.
Use `StatusText` from `status_text.h` alongside the numeric error code.
