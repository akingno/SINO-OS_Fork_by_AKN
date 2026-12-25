/* Trusted text device owner. Shell commands still run as strict Ring 3 jobs. */
#include "interactive.h"
#include "console_view.h"
#include "../src32/keyboard.h"
static TerminalModel model;
static TerminalEditView view;
static TerminalEdit edit;
static ConsoleFrame frame;
static InteractiveRequestInfo intent;
static int control, directory, shell, child, images;
static const char* image(u32 program) {
  switch (program) {
    case IX_SHELL: return "gsh.snx";
    case IX_COMMAND: return "gcmd.snx";
#ifdef SINO_EXT2_CANDIDATE
    case IX_READTOOLS: case IX_BOOTTOOLS: case IX_WRITETOOLS: case IX_BOOTCOPY: return "gcmd.snx";
#else
    case IX_READTOOLS: case IX_BOOTTOOLS: return "tview.snx";
    case IX_WRITETOOLS: case IX_BOOTCOPY: return "writer.snx";
#endif
    default: return nullptr;
  }
}
static int startProcess(u32 program, u32 id, int grant, u32 rights) {
  const char* path = image(program);
  if (!path) { return S_DENIED; }
  const char arguments[] = "shell-write"; const u32 offset = 0; u32 pid = 0;
  ProcessCreateSpec spec{}; spec.size = sizeof(spec); spec.version = 1; spec.policy = PROCESS_STRICT;
  spec.image_directory = images; spec.path = (u32)path; spec.control = control; spec.request_id = id;
  spec.directory = grant; spec.directory_rights = rights;
  if (!id) { spec.argc = 1; spec.argv_bytes = sizeof(arguments); spec.argv = (u32)arguments; spec.offsets = (u32)&offset; }
  #ifdef SINO_EXT2_CANDIDATE
  if(program==IX_SHELL){spec.boot_directory=images;spec.boot_rights=FS_READ|FS_LOOKUP|FS_ENUM;}
#endif
  if (program == IX_BOOTCOPY) { spec.boot_directory = images; spec.boot_rights = FS_READ | FS_LOOKUP; }
  return CreateProcess(&spec, &pid);
}

static int present(void) {
  console_view_frame(&model, &view, &frame);
  return ConsolePresent(&frame);
}
static void cleanup(void) {
  if (control > 0) Close(control); /* Session close cancels every member, including descendants. */
  if (child > 0) Close(child);
  if (shell > 0) Close(shell);
  if (directory > 0) Close(directory);
  control = directory = shell = child = 0;
}
static int start(void) {
  memset(&view, 0, sizeof(view));
  terminal_model_init(&model, CONSOLE_COLUMNS, CONSOLE_ROWS);
  control = TerminalCreate(CONSOLE_COLUMNS, CONSOLE_ROWS);
  directory = WorkspaceDirectory();
  if (control < 0 || directory < 0) return 1;
  images = StartBootDirectory();
  if (images < 0) { return 1; }
#ifdef SINO_EXT2_CANDIDATE
  int diskStatus=api(SYS_CONSOLE,(u32)ConsoleOp::WorkspaceStatus,0,0);
  if(diskStatus<0){
    const char* why=diskStatus==S_NOTFOUND?"Data disk missing":diskStatus==S_CORRUPT?"Data disk damaged or unclean":diskStatus==S_NOTSUPPORTED?"Data disk format unsupported":diskStatus==S_IO?"Data disk I/O failed":"Data disk unavailable";
    terminal_model_write(&model,(const u8*)why,strlen(why));
    const char* note="; readonly fallback. Files were not erased.\nSee host disk-check report / kernel.log before recovery.\n";
    terminal_model_write(&model,(const u8*)note,strlen(note));
  }
#endif
  shell = startProcess(IX_SHELL, 0, directory, FS_WORKSPACE_RIGHTS & ~FS_DELEGATE);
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
    int pending = 0, dirty = 0;
    u32 presentedAt = (u32)api(SYS_TICKS, 0, 0, 0) - 1;
    for (;;) {
      ProcessCompletion done;
      const bool shell_done = GetProcessResult(shell, &done) == S_OK;
      bool inputChanged = false;
      if (!shell_done && child > 0) {
        int status = InteractiveFinish(control, child);
        if (!status) { Close(child); child = 0; pending = 0; }
        else if (status == S_CLOSED) { break; }
        else if (status != S_AGAIN) { cleanup(); return 1; }
      }
      if (!shell_done && !child && InteractiveRequest(control, &intent) == S_OK) {
        int boot = intent.program == IX_BOOTTOOLS;
        int grant = intent.rights ? directory : 0;
        if (boot) grant = GrantDirectory("/boot", intent.rights | FS_DELEGATE);
        child = startProcess(intent.program, intent.id, grant > 0 ? grant : 0, intent.rights);
        if (boot && grant > 0) Close(grant);
        if (child < 0) child = 0; /* The broker publishes the launch error. */
        pending = 0;
      }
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
        if (status == S_AGAIN) break;
        if (status == S_CLOSED) { pending = 0; break; }
        if (status == S_NOMEM) { Log("CONSOLE input rejected: not enough memory\n"); pending = 0; continue; }
        if (status == S_INVALID || status == S_LIMIT) { pending = 0; continue; }
        if (status < 0) { cleanup(); return 1; }
        pending = 0;
      }
      u8 bytes[256];
      for (int i = 0; i < 16; i++) {
        int n = TerminalDrain(control, bytes, sizeof(bytes));
        if (n <= 0) break;
        terminal_model_write(&model, bytes, (u32)n); dirty = 1;
      }
      const bool edited = TerminalCall(TERM_EDIT_VIEW, control, &edit, sizeof(edit), 0, 0) == S_OK;
      if (edited) {
        terminal_edit_apply(&model, &view, &edit); dirty = 1;
      }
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
      interests |= child ? CONSOLE_CHILD_DONE : CONSOLE_REQUEST;
      const ConsoleWaitRequest wait{(u32)control, interests, (u32)shell, (u32)child,
                                    retry.type, retry.value};
      const int waited = ConsoleWait(&wait);
      if (waited == S_CLOSED) { break; }
      if (waited < 0) { cleanup(); return 1; }
    }
    cleanup();
    Log("CONSOLE SHELL restarting\n");
    Yield(2);
  }
}
