# Shell line editing

The [text console](text-console.md) starts `pvsh.xqtb` at boot. The Shell edits
the command line and the console host draws the resulting text and caret.

## One owner of the edit line

pvsh owns a bounded 1023-byte UTF-8 line and a byte cursor at codepoint boundaries.
At the prompt it uses raw input without backend echo. Left/Right/Home/End,
Delete and Backspace edit codepoints; Up/Down recall the 16-entry history and
restore the unfinished draft when returning below the newest entry. Enter
commits the rendered command before parsing/executing it. Ctrl+C clears the
unfinished input and retains canceled status without killing the Shell.
Ctrl+D executes an unfinished valid line, then requests exit. Active jobs require a second exit or Ctrl+D. A new editable prompt clears EOF. Workers continue to use their own canonical/raw mode; foreground
restore is followed by a new raw editor frame. There is no duplicate editing
by the frontend or kernel canonical buffer.

Tab combines built-in commands with matching .xqtb names in PATH, within
the process root. It lists at most 128 distinct commands across up to 32
nonempty directories. On truncation it displays a notice and leaves input
untouched. A command containing a slash uses file completion. A unique
directory gets a slash, a unique regular file or command gets a space.
Multiple matches extend the common prefix or list candidates. File names
are escaped for the shell when replacing the word at the cursor.

`clear` erases the current frontend's scrollback and redraws a fresh prompt.
Ctrl+L does the same while preserving the unfinished line/cursor. Shell command
history remains available. Application output supports [bounded CSI controls](text-console.md#屏幕控制和颜色).
Shell data and edit previews cannot issue these controls. Other sessions are unaffected.

## Bounded repaint protocol

SYS_TERMINAL uses EDIT=17, EDIT_VIEW=18, EDIT_STATUS=19 and EDIT_ACK=20.
The 1436-byte TerminalEditV3 contains six u32 fields (size, version, bytes, cursor, action and
serial) followed by 1152 text bytes, a u32 run count and 64 four-byte runs.
Each run stores an exclusive u16 byte end followed by u8 foreground (0–15) and background (0–7).
Runs begin at zero, advance strictly on character boundaries and cover exactly the text.
Zero runs use terminal defaults. The kernel rejects invalid frames before assigning a serial.
Completion and command highlighting use the active alias table. Reloading aliases preserves the original words in history.

The [Shell palette](config-files.md) drives an editing-only lexer pass. Overflow falls back to one
plain text run. Conhost uses the same ranges on asynchronous redraw and restores stream attributes. bytes<=1152, cursor<=bytes, action0 redraw/1 commit
line/2 clear history and redraw. Client sends serial0; the backend assigns a
nonzero sequence. Embedded controls/NUL and cursors inside UTF-8 continuations
are rejected. Only the foreground interactive root's primary client can submit
or query status. Only that session's controller can peek/ack. Stream-role handles
cannot submit frames, and background clients cannot clear the display.

One outstanding frame gives S_AGAIN backpressure. The controller drains earlier
stdout before accepting a frame, applies it, then acknowledges its sequence;
the Shell waits for the acknowledgment before writing command output or
starting a worker. Stale acknowledgments are rejected. Foreground changes and
cleanup reset pending edits. The frame fits in the session metadata page. `FEATURE_LINE_EDIT=1024`
advertises these operations.

The console host uses an edit anchor and a 128-row text ring.
The edit adapter restores the anchor row and streaming decoder once before
draining a batch of output. It then applies the incoming frame or redraws
the saved preview without replaying a clear or sending another ACK. Only
a newly received frame is acknowledged after presentation. The display
takes a read-only model and a cursor, with no dependency on Shell state. It redraws the
current preview at the current session width and positions the caret on the wrapped
row. The VGA display renders printable ASCII and substitutes `?` for other
characters.

## Input and verification

Accepted text and editing keys share an eight-event session queue. The console
host holds the pending key when the session reports `S_AGAIN` and retries it
before reading another key. Foreground transitions reset pending edit input.

The host tests `test-line-edit.cpp`, `test-line-model.cpp` and
`test-terminal-model.cpp` exercise the editor and display models. The
[text console checks](text-console.md#验证) cover real PS/2 input, history,
automatic session restart and scrollback.

## Current editor protocol

All builds use a 1023-byte line and TerminalEditV3 (version 3, 1436 bytes). The old short request is rejected. The prompt abbreviates long cwd display while preserving the complete operation path. History uses session-owned anonymous memory. No candidate build switch remains.
