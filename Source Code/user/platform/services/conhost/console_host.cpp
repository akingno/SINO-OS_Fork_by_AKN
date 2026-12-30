/* Trusted text device owner. Shell commands still run as strict Ring 3 jobs. */
#include "device.h"
#include "console_view.h"
#include "terminal_edit_model.h"
#include "../../../../src32/keyboard.h"
static TerminalModel model;
static TerminalEditView view;
static TerminalEdit edit;
static ConsoleFrame frame;
static int control, directory, shell;
#if PAVONIS_REMOTE
#include "remote.h"
#endif
static int startShell() {
  const char arguments[] = "shell-write-color"; const u32 offset = 0; u32 pid = 0;
  ProcessCreateSpec spec{}; spec.size = sizeof(spec); spec.version = 1; spec.policy = PROCESS_STRICT;
  spec.image_directory = directory; spec.path = (u32)"boot/pvsh.xqtb"; spec.control = control;
  spec.directory = directory; spec.directory_rights = FS_RIGHTS;
  spec.argc = 1; spec.argv_bytes = sizeof(arguments); spec.argv = (u32)arguments; spec.offsets = (u32)&offset;
  return CreateProcess(&spec, &pid);
}

static int present(void) {
  console_view_frame(&model, terminal_edit_cursor(&model,&view), &frame);
  return ConsolePresent(&frame);
}
static void cleanup(void) {
  if (control > 0) Close(control); /* Session close cancels every member, including descendants. */
  if (shell > 0) Close(shell);
  if (directory > 0) Close(directory);
  control = directory = shell = 0;
}
static int start(void) {
  memset(&view, 0, sizeof(view));
  terminal_model_init(&model, CONSOLE_COLUMNS, CONSOLE_ROWS);
  control = TerminalCreate(CONSOLE_COLUMNS, CONSOLE_ROWS);
  directory = WorkspaceDirectory();
  if (control < 0 || directory < 0) return 1;
  int diskStatus=api(SYS_CONSOLE,(u32)ConsoleOp::WorkspaceStatus,0,0);
  if(diskStatus==S_READONLY){
    const char* note="Data disk discovery disabled. Read-only workspace.\n";
    terminal_model_write(&model,(const u8*)note,strlen(note));
  } else if(diskStatus<0){
    const bool hp=api(SYS_CONSOLE,(u32)ConsoleOp::StopOnExit,0,0)==1;
    const char* why=hp && diskStatus==S_NOTSUPPORTED?"Data disk identity, layout or format rejected":
                    hp && diskStatus==S_BADLABEL?"P2 data label rejected":
                    diskStatus==S_BADLABEL?"No PAVO data label. Offline: e2label <ext2-device> PAVO":
                    diskStatus==S_EXISTS?"Multiple PAVONIS data volumes":diskStatus==S_UNSUPPORTED_SECTOR?"Data disk requires 512-byte logical sectors":diskStatus==S_NOTFOUND?"Data disk missing":diskStatus==S_CORRUPT?"Data disk damaged or unclean":diskStatus==S_NOTSUPPORTED?"Data disk format unsupported":diskStatus==S_IO?"Data disk I/O failed":"Data disk unavailable";
    terminal_model_write(&model,(const u8*)why,strlen(why));
    if (diskStatus == S_EXISTS) {
      int mask = api(SYS_CONSOLE,(u32)ConsoleOp::WorkspaceCandidates,0,0);
      for (int i=0; mask>0 && i<20; ++i) {
        if (!(mask & (1<<i))) continue;
        char slot[] = " IDE0p0";
        slot[4] += i/5;
        if (i%5) slot[6] += i%5; else slot[5] = 0;
        terminal_model_write(&model,(const u8*)slot,strlen(slot));
      }
    }
    const char* note="; readonly fallback. Files were not erased.\nSee host disk-check report / kernel.log before recovery.\n";
    terminal_model_write(&model,(const u8*)note,strlen(note));
  }
  shell = startShell();
  return shell < 0;
}
struct PendingInput {
  u32 type, value;
};
static PendingInput classify_input(int key) {
  if (key == 4) { return {TERM_EOF, 0}; }
  if (key == 13 || key == 8 || key == 9 || (key >= 32 && key < 127)) {
    return {TERM_TEXT, key == 13 ? (u32)'\n' : (u32)key};
  }
  return {TERM_KEY, (u32)key};
}
static int input(PendingInput pending) {
  if (pending.type == TERM_TEXT) {
    const char c = (char)pending.value;
    return TerminalFeed(control, TERM_TEXT, &c, 1, 0);
  }
  return TerminalFeed(control, pending.type, 0, 0, pending.value);
}
int main(void) {
  int announced = 0;
  for (;;) {
    if (start()) { cleanup(); Log("CONSOLE SHELL start failed\n"); return 1; }
    #if PAVONIS_REMOTE
    if(pavonis::thread::create(remote::worker)<0) { cleanup(); return 1; }
    #endif
    int pending = 0, dirty = 0;
    u32 pendingEpoch = 0;
    u32 presentedAt = (u32)api(SYS_TICKS, 0, 0, 0) - 1;
    for (;;) {
      ProcessCompletion done;
      const bool shell_done = GetProcessResult(shell, &done) == S_OK;
      bool inputChanged = false;
      TerminalInfo state{};
      if (!shell_done && TerminalGetInfo(control, &state) != S_OK) break;
      if (pending && pendingEpoch != state.input_epoch) pending = 0;
      for (int i = 0; !shell_done && i < 8; i++) {
        if (!pending) pending = ConsoleReadKey();
        if (pending < 0) { cleanup(); return 1; }
        if (!pending) break;
        inputChanged = true;
        if (pending == KEY_SHIFT_PAGE_UP || pending == KEY_SHIFT_PAGE_DOWN) {
          int page = (int)model.rows - 2;
          terminal_model_scroll(&model, pending == KEY_SHIFT_PAGE_UP ? page : -page);
          dirty = 1; pending = 0; continue;
        }
        if (model.scroll) { model.scroll = 0; dirty = 1; }
        int status = input(classify_input(pending));
        if (status==S_AGAIN && (state.mode&TERM_ORDERED)) {
          pending=0;
          continue;
        }
        if (status == S_AGAIN) { pendingEpoch = state.input_epoch; break; }
        if (status == S_CLOSED) { pending = 0; break; }
        if (status == S_NOMEM) { Log("CONSOLE input rejected: not enough memory\n"); pending = 0; continue; }
        if (status == S_NOTFOUND || status == S_INVALID || status == S_LIMIT) { pending = 0; continue; }
        if (status < 0) { cleanup(); return 1; }
        pending = 0;
      }
      u8 bytes[256];
      for (int i = 0; i < 16; i++) {
        int n = TerminalCall(TERM_DRAIN,control,bytes,sizeof(bytes),TERM_DISPLAY,0);
        if (n==S_CHANGED) {
          terminal_edit_handoff(&model,&view);
          dirty=1;
          continue;
        }
        if (n <= 0) break;
        terminal_edit_write(&model,&view,bytes,(u32)n);
        dirty = 1;
      }
      const bool edited = TerminalCall(TERM_EDIT_VIEW, control, &edit, sizeof(edit), TERM_DISPLAY, 0) == S_OK;
      if (terminal_edit_flush(&model,&view,&edit,edited)) dirty = 1;
      if (dirty && !edited && !inputChanged &&
          presentedAt == (u32)api(SYS_TICKS, 0, 0, 0)) {
        Yield(1); continue;
      }
      if (dirty) {
        if (present() < 0) { cleanup(); return 1; }
        dirty = 0; presentedAt = (u32)api(SYS_TICKS, 0, 0, 0);
        if (!announced && view.active) { Log("CONSOLE SHELL ready\n"); announced = 1; }
      }
      if (edited && TerminalCall(TERM_EDIT_ACK, control, 0, 0, edit.serial, 0) < 0) {
        cleanup(); return 1;
      }
      if (shell_done) { break; }
      const PendingInput retry = pending ? classify_input(pending) : PendingInput{};
      u32 interests = CONSOLE_OUTPUT | CONSOLE_SHELL_DONE |
                      (pending ? CONSOLE_INPUT_RETRY : CONSOLE_KEY);
      const ConsoleWaitRequest wait{(u32)control, interests, (u32)shell, 0,
                                    retry.type, retry.value};
      const int waited = ConsoleWait(&wait);
      if (waited == S_CLOSED) { break; }
      if (waited < 0) { cleanup(); return 1; }
    }
    cleanup();
    if (api(SYS_CONSOLE,(u32)ConsoleOp::StopOnExit,0,0)==1) return 0;
    Log("CONSOLE SHELL restarting\n");
    Yield(2);
  }
}
