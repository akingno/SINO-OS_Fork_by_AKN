/* Independent headless text sessions. Frontends hold control, programs hold
   client handles. No ambient keyboard, screen or command-evaluator authority.
 */
#include "terminal.h"
#include "mm/uaccess.h"
#include "task/task.h"
#include "task/wait.h"
#include "sync/irq.h"
#include "lib/kstring.h"
#include "mm/kmalloc.h"
#include "mm/page.h"
#include "panic.h"
#include "mm/maintenance.h"
struct ClientIdentity {
  u32 index; /* Object index + 1, or zero when detached. */
  u32 generation;
};
struct Client;
struct Terminal {
  Client* clients;
  u32 jobGroup, jobMembers;
  bool leaderDone, reservingJob;
  u32 jobRecord, jobClient; // Object indices + 1. Only direct jobs retain a record.
  ProcessCompletion jobResult;
  u32 refs, width, height, mode, foreground;
  u32 foreground_object, control_object; /* Object index + 1. */
  u32 input_size, output_size, line_size, events;
  u8 *input, *output;
  u8 line[TERMINAL_LINE_BYTES];
  TerminalEvent event[8];
  u32 shell, task, root, rights, request_id, phase, manager, identity;
  ClientIdentity shell_client;
  InteractiveSpec* request;
  InteractiveResult result;
  TerminalEdit edit;
  bool closed, eof, edit_pending, editing;
};
struct Client {
  Terminal* terminal;
  u32 pid, group, object;
  Client *previous, *next;
};
static Terminal* sessions[2];
static constexpr u32 BufferBytes = 4096;
static u32 nextIdentity;
static u32 count;
static task::WaitKey keyboard_wait;

static void wake_console(const Terminal& terminal) {
  task::notify(terminal.control_object, task::WaitReason::CONSOLE);
}
terminal::ControlIdentity terminal::controlIdentity(void* session) {
  const auto& terminal = *static_cast<const Terminal*>(session);
  const u32 index = terminal.control_object;
  return index ? ControlIdentity{index, objects[index - 1].generation} : ControlIdentity{};
}
static const Object* live_control(u32 index, u32 generation) {
  if (!index || index > OBJECTS) {
    return nullptr;
  }
  const Object& object = objects[index - 1];
  return object.refs && object.type == ObjType::TERM_CONTROL && object.generation == generation
    ? &object : nullptr;
}
void terminal::completionPublished(ControlIdentity identity, u32 pid) {
  const Object* control = live_control(identity.index, identity.generation);
  if (control) {
    const auto& terminal = *reinterpret_cast<const Terminal*>(control->value);
    if (terminal.shell == pid || terminal.task == pid) {
      wake_console(terminal);
    }
  }
}
bool terminal::armConsoleKeyboard(task::WaitKey key) {
  sync::IrqGuard guard;
  if (keyboard_wait.object) {
    return false;
  }
  keyboard_wait = key;
  return true;
}
void terminal::disarmConsoleKeyboard(task::WaitKey key) {
  sync::IrqGuard guard;
  if (keyboard_wait.object == key.object && keyboard_wait.generation == key.generation) {
    keyboard_wait = {};
  }
}
void terminal::keyboardQueued() {
  if (live_control(keyboard_wait.object, keyboard_wait.generation)) {
    task::notify(keyboard_wait.object, task::WaitReason::CONSOLE);
  }
}
static bool input_ready(const Terminal& t, bool events) {
  return t.input_size || (!t.closed && t.eof) || (events && t.events);
}
void terminal::wakeWaiter(u32 object, task::WaitReason reason) {
  if (!object || object > OBJECTS || !objects[object - 1].refs ||
      objects[object - 1].type != ObjType::TERM_CLIENT) {
    return;
  }
  const Client* c = (const Client*)objects[object - 1].value;
  const Terminal* t = c->terminal;
  const bool writing = reason == task::WaitReason::TERM_WRITE;
  if (t->closed || t->foreground != c->group || (!writing && t->eof)) {
    task::notify(object, reason, true);
    return;
  }
  const bool ready = writing ? t->output_size < BufferBytes
                             : input_ready(*t, reason == task::WaitReason::TERM_INPUT);
  if (ready) {
    task::notify(object, reason, true);
  }
}
static void wake_group(Terminal* t, task::WaitReason reason) {
  for (Client* c = t->clients; c; c = c->next) {
    if (c->group == t->foreground) { task::notify(c->object, reason, true); }
  }
}
static void wake_readers(Terminal* t) { wake_group(t, task::WaitReason::TERM_READ); wake_group(t, task::WaitReason::TERM_INPUT); }
static void wake_events(Terminal* t) { wake_group(t, task::WaitReason::TERM_INPUT); }
static void wake_writers(Terminal* t) { wake_group(t, task::WaitReason::TERM_WRITE); }
static void link_client(Client* c, u32 object) {
  c->object = object; c->next = c->terminal->clients;
  if (c->next) { c->next->previous = c; }
  c->terminal->clients = c;
}
static void unlink_client(Client* c) {
  if (!c->object) { return; }
  if (c->previous) { c->previous->next = c->next; } else { c->terminal->clients = c->next; }
  if (c->next) { c->next->previous = c->previous; }
  c->object = 0;
}
bool terminal::isForeground(void* session, u32 group) {
  const auto* t = static_cast<const Terminal*>(session);
  return t && !t->closed && t->foreground == group;
}
bool terminal::protectsShell(u32 session, u32 pid) {
  for (const auto* t : sessions) {
    if (t && !t->closed && t->identity == session && t->shell == pid && t->jobGroup && t->jobMembers) { return true; }
  }
  return false;
}
void terminal::processStarted(u32 session, u32 group) {
  for (auto* t : sessions) {
    if (t && t->identity == session && t->jobGroup == group) { ++t->jobMembers; }
  }
}
static void unref(Terminal*);
static void reset(Terminal*);
static void set_foreground(Terminal*, u32, u32);
u32 terminal::processFinished(u32 session, u32 group, const ProcessCompletion& result) {
  for (auto* t : sessions) {
    if (!t || t->identity != session || t->jobGroup != group) { continue; }
    if (!t->jobMembers) { panic("Job member accounting", group, result.pid); }
    if (result.pid == group) { t->jobResult = result; t->leaderDone = true; }
    if (--t->jobMembers) {
      if (t->leaderDone && t->foreground == group) { t->mode |= TERM_PROCESSED; }
      continue;
    }
    if (!t->jobRecord) { wake_console(*t); continue; }
    const u32 record = t->jobRecord;
    if (t->foreground == group) {
      if (!t->closed && t->shell_client.index && process_alive(t->shell)) {
        set_foreground(t, t->shell, t->shell_client.index);
      } else { reset(t); }
    }
    t->jobGroup = t->jobRecord = t->jobClient = 0;
    t->leaderDone = false;
    unref(t); // Release the reservation even after hangup and final client close.
    return record;
  }
  return 0;
}
int terminal::reserveJob(u32 session, u32 shell, void*& binding) {
  for (auto* t : sessions) {
    if (!t || !session || t->identity != session || t->shell != shell) { continue; }
    if (t->closed || !t->shell_client.index) { return S_CLOSED; }
    if (t->phase || t->jobGroup || t->reservingJob || t->foreground != shell) { return S_BUSY; }
    t->reservingJob = true;
    ++t->refs;
    binding = t;
    return S_OK;
  }
  return S_DENIED;
}
int terminal::startJob(u32 session, u32 shell, u32 group) {
  for (auto* t : sessions) {
    if (!t || !session || t->identity != session || t->shell != shell) { continue; }
    if (t->closed || !t->shell_client.index || !t->jobRecord || t->jobGroup != group) { return S_CLOSED; }
    if (t->foreground != shell) { return S_BUSY; }
    set_foreground(t, group, t->jobClient);
    return S_OK;
  }
  return S_DENIED;
}
void terminal::abortJob(void* binding) {
  auto* t = static_cast<Terminal*>(binding);
  t->reservingJob = false;
  unref(t);
}
void terminal::commitJob(void* binding, u32 group, u32 record) {
  auto* t = static_cast<Terminal*>(binding);
  t->reservingJob = false;
  t->jobGroup = group;
  t->jobRecord = record;
  ++objects[record - 1].refs;
  t->leaderDone = false;
  t->jobResult = {};
}
int terminal::prepareChild(Handle* owner, const ProcessCreateSpec& spec, u32 session, u32 group,
    void*& binding, u32& roles) {
  const u32 handles[] = {spec.in, spec.out, spec.err};
  for (u32 i = 0; i < 3; ++i) {
    Object* object = handle_get(owner, handles[i], ObjType::TERM_CLIENT, 0);
    if (!object) { continue; }
    auto* c = reinterpret_cast<Client*>(object->value);
    if (!handle_get(owner, handles[i], ObjType::TERM_CLIENT, i ? 12 : 10) ||
        c->group != group || c->terminal->identity != session || c->terminal->closed) { return S_BADHANDLE; }
    if (spec.job && c->object != c->terminal->shell_client.index) { return S_DENIED; }
    if (binding && binding != c->terminal) { return S_DENIED; }
    binding = c->terminal; roles |= 1u << i;
  }
  return S_OK;
}
static void wake_shell(Terminal* t, task::WaitReason reason) {
  const ClientIdentity identity = t->shell_client;
  if (!t->shell || !identity.index || identity.index > OBJECTS) {
    return;
  }
  const Object& object = objects[identity.index - 1];
  if (!object.refs || object.type != ObjType::TERM_CLIENT ||
      object.generation != identity.generation) {
    return;
  }
  const Client* client = (const Client*)object.value;
  if (client->terminal == t && client->pid == t->shell) {
    task::notify(identity.index, reason, true);
  }
}
static void remember_shell_client(Terminal* t, u32 object) {
  t->shell_client = {object, objects[object - 1].generation};
}
static void publish_result(Terminal* t) {
  t->phase = 3;
  wake_shell(t, task::WaitReason::IX_RESULT);
}
static void reset(Terminal* t) {
  if (t->foreground) {
    task::terminalForeground(t->foreground, false);
    wake_readers(t); wake_writers(t); wake_group(t, task::WaitReason::TERM_EDIT_ACK);
  }
  t->edit_pending=t->editing=0;
  t->mode = TERM_LINE | TERM_ECHO | TERM_PROCESSED;
  t->foreground = t->foreground_object = 0;
  t->input_size = t->line_size = t->events = t->eof = 0;
  wake_console(*t);
}
static void set_foreground(Terminal* t, u32 pid, u32 object) {
  reset(t);
  t->foreground = pid;
  t->foreground_object = object;
  if (pid == t->shell) {
    remember_shell_client(t, object);
    t->mode = 0;
  }
  task::terminalForeground(pid, true);
}
static void unref(Terminal* t) {
  if (!--t->refs) {
    if (t->root)
      object_unref(t->root - 1);
    object_cleanup_charge(mm::MaintenanceWork::Unmap);
    if (t->input) { object_cleanup_charge(mm::MaintenanceWork::Unmap); kpage_free(t->input); }
    if (t->output) { object_cleanup_charge(mm::MaintenanceWork::Unmap); kpage_free(t->output); }
    if (t->request) { object_cleanup_charge(mm::MaintenanceWork::Unmap); kfree(t->request); }
    for (auto& session : sessions) { if (session == t) { session = nullptr; } }
    kfree(t);
    count--;
  }
}
void terminal::close(const Object& object) {
  if (object.type == ObjType::TERM_CLIENT) {
    Client* c = (Client*)object.value;
    Terminal* t = c->terminal;
    if (t->shell_client.index == (u32)(&object - objects) + 1 &&
        t->shell_client.generation == object.generation) {
      t->shell_client = {};
    }
    if (t->foreground == c->pid && t->jobGroup != c->group) { reset(t); }
    unlink_client(c);
  } else {
    Terminal* t = (Terminal*)object.value;
    t->closed = 1;
    wake_readers(t);
    wake_writers(t);
    wake_shell(t, task::WaitReason::IX_RESULT);
    wake_shell(t, task::WaitReason::TERM_EDIT_ACK);
    disarmConsoleKeyboard({t->control_object, object.generation, task::WaitReason::CONSOLE});
    t->control_object = 0; // objectClosed already notified the console wait.
    t->shell_client = {};
    task::endSession(t->identity);
    reset(t);
    kfree(t->request); t->request = nullptr;
  }
}
void terminal::release(const Object& object) {
  if (object.type == ObjType::TERM_CLIENT) {
    Client* c = (Client*)object.value;
    Terminal* t = c->terminal;
    object_cleanup_charge(mm::MaintenanceWork::Unmap);
    kfree(c); unref(t);
  } else { unref((Terminal*)object.value); }
}
static int dimensions(u32 w, u32 h) {
  return w && w <= 240 && h && h <= 100;
}
static int create(Handle* owner, u32 pid, u32 w, u32 h) {
  if (!dimensions(w, h))
    return S_INVALID;
  if (count >= 2)
    return S_LIMIT;
  if (nextIdentity == 0xffffffffu) { return S_LIMIT; }
  Terminal* t = static_cast<Terminal*>(kzalloc(sizeof(Terminal)));
  if (!t)
    return S_NOMEM;
  t->input = static_cast<u8*>(kpage_alloc());
  t->output = static_cast<u8*>(kpage_alloc());
  if (!t->input || !t->output) {
    if (t->input) { kpage_free(t->input); }
    if (t->output) { kpage_free(t->output); }
    kfree(t); return S_NOMEM;
  }
  t->manager = pid; t->identity = ++nextIdentity;
  t->refs = 1;
  t->width = w;
  t->height = h;
  reset(t);
  count++;
  for (auto& session : sessions) { if (!session) { session = t; break; } }
  int o = object_new(ObjType::TERM_CONTROL, (int)t);
  if (o < 0) {
    unref(t);
    return o;
  }
  t->control_object = (u32)o + 1;
  int handle = handle_open(owner, o, 1);
  if (handle < 0)
    object_unref(o);
  return handle;
}
static Client* client(Handle* owner, u32 h, u32 pid) {
  Object* o = handle_get(owner, h, ObjType::TERM_CLIENT, 0);
  if (!o || (!handle_get(owner, h, ObjType::TERM_CLIENT, 1) &&
             !handle_get(owner, h, ObjType::TERM_CLIENT, 8)))
    return 0;
  Client* c = (Client*)o->value;
  return c->pid == pid ? c : 0;
}
static int attach(Terminal* t, Handle* target, u32 pid) {
  if (t->closed)
    return S_CLOSED;
  int handle = 0;
  u32 object = 0;
  for (u32 i = 0; i < HANDLES; i++)
    if (target[i].generation) {
      Object* o = &objects[target[i].object];
      if (o->type != ObjType::TERM_CLIENT)
        continue;
      Client* c = (Client*)o->value;
      if (c->terminal != t)
        return S_BUSY;
      handle = (int)((target[i].cookie << 8) | (i + 1));
      object = target[i].object + 1;
      break;
    }
  if (!handle) {
    auto* c = static_cast<Client*>(kzalloc(sizeof(Client)));
    if (!c)
      return S_NOMEM;
    c->terminal = t;
    c->pid = pid; c->group = pid;
    int o = object_new(ObjType::TERM_CLIENT, (int)c);
    if (o < 0) {
      kfree(c);
      return o;
    }
    t->refs++; link_client(c, (u32)o + 1);
    handle = handle_open(target, o, 1);
    if (handle < 0) {
      object_unref(o);
      return handle;
    }
    object = (u32)o + 1;
  }
  set_foreground(t, pid, object);
  return handle;
}
static int pop(u8* from, u32* size, void* out, u32 bytes) {
  if (bytes > *size)
    bytes = *size;
  memcpy(out, from, bytes);
  *size -= bytes;
  for (u32 i = 0; i < *size; i++)
    from[i] = from[i + bytes];
  return (int)bytes;
}
static int event(Terminal* t, u32 type, u32 value, u32 w, u32 h) {
  if (t->events == 8)
    return S_AGAIN;
  t->event[t->events++] = (TerminalEvent){type, value, w, h};
  return 0;
}
static bool editing_input(const Terminal& t) {
  return t.editing && t.foreground == t.shell && !t.mode;
}
static int feed_status(const Terminal& t, u32 type, u32 bytes, u32 value = 0) {
  if (t.closed) {
    return S_CLOSED;
  }
  if (type == TERM_CANCEL || (type == TERM_KEY && value == 3)) {
    if (!t.foreground) { return S_AGAIN; }
    return (t.mode & TERM_PROCESSED) || t.editing || t.events < 8 ? S_OK : S_AGAIN;
  }
  if (type == TERM_HANGUP || type == TERM_RESIZE) {
    return S_OK;
  }
  if (!t.foreground) {
    return S_AGAIN;
  }
  if (type == TERM_KEY) {
    return (t.mode & TERM_LINE) ? S_INVALID : t.events == 8 ? S_AGAIN : S_OK;
  }
  if (type == TERM_EOF) {
    return !t.eof && (t.events == 8 || t.line_size > BufferBytes - t.input_size)
      ? S_AGAIN : S_OK;
  }
  if (t.eof) {
    return S_CLOSED;
  }
  return editing_input(t) && bytes > 8 - t.events ? S_AGAIN : S_OK;
}
struct TextInput {
  // Pending text follows the committed prefix in the same bounded buffer.
  u8 text[TERMINAL_LINE_BYTES+256], echo[256];
  u32 line_size, committed_size, echo_size;
  u8* line() { return text + committed_size; }
};
static int prepare_text(const Terminal& t, const u8* text, u32 bytes, TextInput& input) {
  input.line_size = t.line_size;
  input.committed_size = input.echo_size = 0;
  if (t.mode & TERM_LINE) {
    memcpy(input.line(), t.line, input.line_size);
    for (u32 i = 0; i < bytes; i++) {
      u8 ch = text[i];
      if (ch == 8 || ch == 127) {
        if (input.line_size) {
          input.line_size--;
          while (input.line_size && (input.line()[input.line_size] & 0xc0) == 0x80) {
            input.line_size--;
          }
          input.echo[input.echo_size++] = 8;
        }
        continue;
      }
      // Reserve the final byte for Enter, even after excess input.
      if (input.line_size >= sizeof(t.line) - 1 && ch != '\n') {
        return S_LIMIT;
      }
      input.line()[input.line_size++] = ch;
      input.echo[input.echo_size++] = ch;
      if (ch == '\n') {
        input.committed_size += input.line_size;
        input.line_size = 0;
      }
    }
  } else {
    memcpy(input.text, text, bytes);
    memcpy(input.echo, text, bytes);
    input.committed_size = input.echo_size = bytes;
    memcpy(input.line(), t.line, input.line_size);
  }
  if (input.committed_size > BufferBytes - t.input_size ||
      ((t.mode & TERM_ECHO) && input.echo_size > BufferBytes - t.output_size)) {
    return S_AGAIN;
  }
  return S_OK;
}
int terminal::consoleReady(const Object& control, const ConsoleWaitRequest& request,
                           u32 shellPid, u32 childPid, u32 completed) {
  const auto& t = *reinterpret_cast<const Terminal*>(control.value);
  if (t.closed) {
    return S_CLOSED;
  }
  if (!shellPid || t.shell != shellPid || (request.child && (!childPid || t.task != childPid))) {
    return S_DENIED;
  }
  const u32 interests = request.interests;
  completed &= ~CONSOLE_CHILD_DONE;
  if (t.task && t.leaderDone && !t.jobMembers) { completed |= CONSOLE_CHILD_DONE; }
  if ((interests & completed) ||
      ((interests & CONSOLE_KEY) && key_pending()) ||
      ((interests & CONSOLE_OUTPUT) && (t.output_size || t.edit_pending)) ||
      ((interests & CONSOLE_REQUEST) && t.phase == 1)) {
    return S_OK;
  }
  if (interests & CONSOLE_INPUT_RETRY) {
    const bool text = request.input_type == TERM_TEXT;
    int status = feed_status(t, request.input_type, text ? 1u : 0u, request.input_value);
    if (status == S_OK && text && !editing_input(t)) {
      const u8 byte = (u8)request.input_value;
      const bool backspace=byte==8||byte==127;
      const u32 committed=(t.mode&TERM_LINE)?(byte=='\n'?t.line_size+1:0):1;
      const u32 echoed=(t.mode&TERM_LINE)&&backspace&&!t.line_size?0:1;
      if((t.mode&TERM_LINE)&&!backspace&&byte!='\n'&&t.line_size>=sizeof(t.line)-1){status=S_LIMIT;}
      else if(committed>BufferBytes-t.input_size||((t.mode&TERM_ECHO)&&echoed>BufferBytes-t.output_size)){status=S_AGAIN;}
    }
    if (status != S_AGAIN) {
      return S_OK;
    }
  }
  return S_AGAIN;
}
#ifdef SINO_SHELL_BRIDGE
void terminal::consoleSelfTest() {
  auto* t = static_cast<Terminal*>(kzalloc(sizeof(Terminal)));
  if (!t) {
    panic("Console wait test allocation", 0, 0);
  }
  constexpr u32 shell = 1;
  t->shell = t->foreground = shell;
  const Object control{1, 1, ObjType::TERM_CONTROL, (int)t};
  ConsoleWaitRequest request{0, CONSOLE_INPUT_RETRY, 0, 0, TERM_EOF, 0};
  t->events = 8;
  t->input_size = BufferBytes;
  t->line_size = 1;
  const int full = consoleReady(control, request, shell, 0, 0);
  t->events--;
  const int eventSpace = consoleReady(control, request, shell, 0, 0);
  t->input_size--;
  const int bothSpaces = consoleReady(control, request, shell, 0, 0);
  t->mode = TERM_LINE | TERM_ECHO | TERM_PROCESSED;
  t->output_size = BufferBytes;
  request.input_type = TERM_TEXT;
  request.input_value = 'x';
  const int fullEcho = consoleReady(control, request, shell, 0, 0);
  t->output_size--;
  const int echoSpace = consoleReady(control, request, shell, 0, 0);
  t->task = t->jobGroup = 2; t->jobMembers = 1; t->leaderDone = true;
  request = {0, CONSOLE_CHILD_DONE, 0, 1, 0, 0};
  const int leaderOnly = consoleReady(control, request, shell, 2, CONSOLE_CHILD_DONE);
  t->jobMembers = 0;
  const int wholeJob = consoleReady(control, request, shell, 2, 0);
  const int foreignJob = consoleReady(control, request, shell, 3, CONSOLE_CHILD_DONE);
  t->closed = true;
  const int closed = consoleReady(control, request, shell, 0, 0);
  kfree(t);
  if (full != S_AGAIN || eventSpace != S_AGAIN || bothSpaces != S_OK ||
      fullEcho != S_AGAIN || echoSpace != S_OK || closed != S_CLOSED ||
      leaderOnly != S_AGAIN || wholeJob != S_OK || foreignJob != S_DENIED) {
    panic("Console input wait predicate", full, closed);
  }
}
#endif
static int feed(Terminal* t, const TerminalRequest* r) {
  if (r->value < TERM_TEXT || r->value > TERM_RESIZE) {
    return S_INVALID;
  }
  const int status = feed_status(*t, r->value, r->bytes, r->extra);
  if (status) {
    return status;
  }
  if (r->value == TERM_CANCEL || (r->value == TERM_KEY && r->extra == 3)) {
    if (t->mode & TERM_PROCESSED) { return task::cancelGroup(t->identity, t->foreground); }
    if (t->editing) { t->events = 0; t->input_size = t->line_size = t->eof = 0; }
    event(t, TERM_KEY, 3, 0, 0); wake_events(t); wake_console(*t); return S_OK;
  }
  if (r->value == TERM_HANGUP) {
    t->closed = 1;
    event(t, TERM_HANGUP, 0, 0, 0);
    wake_readers(t);
    wake_writers(t);
    wake_shell(t, task::WaitReason::IX_RESULT);
    wake_shell(t, task::WaitReason::TERM_EDIT_ACK);
    wake_console(*t);
    t->shell_client = {};
    task::endSession(t->identity);
    reset(t);
    kfree(t->request); t->request = nullptr;
    return S_OK;
  }
  if (r->value == TERM_RESIZE) {
    u32 w = r->extra >> 16, h = r->extra & 65535;
    if (!dimensions(w, h)) {
      return S_INVALID;
    }
    const int queued = event(t, TERM_RESIZE, 0, w, h);
    if (queued == S_OK) {
      t->width = w;
      t->height = h;
      wake_events(t);
    }
    return queued;
  }
  if (r->value == TERM_KEY) {
    event(t, TERM_KEY, r->extra, 0, 0);
    wake_events(t);
    return S_OK;
  }
  if (r->value == TERM_EOF) {
    if (!t->eof) {
      memcpy(t->input + t->input_size, t->line, t->line_size);
      t->input_size += t->line_size;
      t->line_size = 0;
      t->eof = 1;
      event(t, TERM_EOF, 0, 0, 0);
      wake_readers(t);
    }
    return S_OK;
  }
  const auto* text = reinterpret_cast<const u8*>(r->buffer);
  if (editing_input(*t)) {
    for (u32 i = 0; i < r->bytes; i++) {
      event(t, TERM_TEXT, text[i], 0, 0);
    }
    if (r->bytes) {
      wake_events(t);
    }
    return S_OK;
  }
  struct PendingText { TextInput* value=static_cast<TextInput*>(kmalloc(sizeof(TextInput))); ~PendingText(){kfree(value);} } pending;
  if(!pending.value){return S_NOMEM;}
  TextInput& input=*pending.value;
  const int prepared = prepare_text(*t, text, r->bytes, input);
  if (prepared) {
    return prepared;
  }
  memcpy(t->input + t->input_size, input.text, input.committed_size);
  t->input_size += input.committed_size;
  memcpy(t->line, input.line(), input.line_size);
  t->line_size = input.line_size;
  if ((t->mode & TERM_ECHO) && input.echo_size) {
    memcpy(t->output + t->output_size, input.echo, input.echo_size);
    t->output_size += input.echo_size;
    wake_console(*t);
  }
  if (input.committed_size) {
    wake_readers(t);
  }
  return S_OK;
}
int terminal_bind_interactive(void* session, Handle* handles, u32 pid, u32 group,
                              CliInfo* cli, bool foreground, u32 roles, bool direct) {
  Terminal* t = (Terminal*)session;
  if (t->closed)
    return S_CLOSED;
  if (direct && (!t->reservingJob || !t->shell_client.index || !process_alive(t->shell) ||
                 t->foreground != t->shell || t->phase || t->jobGroup)) { return S_CLOSED; }
  auto* c = static_cast<Client*>(kzalloc(sizeof(Client)));
  if (!c)
    return S_NOMEM;
  c->terminal = t;
  c->pid = pid; c->group = group;
  int object = object_new(ObjType::TERM_CLIENT, (int)c);
  if (object < 0) {
    kfree(c);
    return object;
  }
  t->refs++; link_client(c, (u32)object + 1);
  int h[4]{}; u32 opened = 0;
  u32 rights[4] = {1, 10, 12, 12};
  for (int i = 0; i < 4; i++) {
    if ((!i && !foreground && !direct) || (i && !(roles & (1u << (i - 1))))) { continue; }
    if (opened) { objects[object].refs++; }
    h[i] = handle_open(handles, object, rights[i]);
    if (h[i] < 0) {
      object_unref(object);
      for (int j = i - 1; j >= 0; j--)
        if (h[j]) { handle_close(handles, h[j]); }
      return h[i];
    }
    ++opened;
  }
  if (h[1]) { cli->in = h[1]; }
  if (h[2]) { cli->out = h[2]; }
  if (h[3]) { cli->err = h[3]; }
  if (direct) { t->jobClient = (u32)object + 1; }
  if (foreground) {
    if (t->phase == 1) { t->jobGroup = group; t->jobMembers = 0; t->leaderDone = false; t->jobResult = {}; }
    set_foreground(t, group, (u32)object + 1);
  }
  return 0;
}
static int interactive_call(Terminal* t, Client* c, Object* control,
                            Handle* owner, u32 pid, u32 policy,
                            const TerminalRequest* r, u32* user_pd) {
  if (t->closed)
    return S_CLOSED;
  if (r->op == IX_SUBMIT) {
    if (!c || pid != t->shell || t->foreground != pid)
      return S_DENIED;
    if (t->phase || t->reservingJob || t->jobRecord)
      return S_BUSY;
    if (r->value || r->extra || r->bytes != sizeof(InteractiveSpec)) return S_INVALID;
    UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, sizeof(InteractiveSpec), UserAccess::READ));
    const InteractiveSpec* q = (const InteractiveSpec*)r->buffer;
    if (q->size != sizeof(*q) || q->version != 1 || !q->id ||
        t->request_id == 0xffffffffu || q->id != t->request_id + 1 ||
        (q->program != 2 && q->program != IX_COMMAND) ||
        q->argc > RUN_ARGC ||
        q->bytes > RUN_ARGS || (q->rights & ~t->rights))
      return S_INVALID;
    u32 n = 0;
    for (u32 i = 0; i < q->argc; i++) {
      if (q->offsets[i] != n || n >= q->bytes)
        return S_INVALID;
      while (n < q->bytes && q->argv[n])
        n++;
      if (n == q->bytes)
        return S_INVALID;
      n++;
    }
    if (n != q->bytes)
      return S_INVALID;
    const u32 allocated = __builtin_offsetof(InteractiveSpec, argv) + q->bytes;
    auto* saved = static_cast<InteractiveSpec*>(kmalloc(allocated));
    if (!saved) { return S_NOMEM; }
    memcpy(saved, q, allocated);
    t->request = saved;
    t->request_id = q->id;
    t->phase = 1;
    wake_console(*t);
    return 0;
  }
  if (r->op == IX_RESULT) {
    if (!c || pid != t->shell)
      return S_DENIED;
    if (r->extra || r->bytes < sizeof(InteractiveResult)) return S_INVALID;
    UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, sizeof(InteractiveResult), UserAccess::WRITE));
    if (r->value != t->request_id || !t->phase)
      return S_NOTFOUND;
    if (t->phase != 3)
      return S_AGAIN;
    memcpy((void*)r->buffer, &t->result, sizeof(t->result));
    t->phase = 0;
    return 0;
  }
  if (!control || policy == PROCESS_STRICT)
    return S_DENIED;
  if (r->op == IX_REQUEST) {
    if (r->value || r->extra || r->bytes != sizeof(InteractiveRequestInfo)) return S_INVALID;
    UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, sizeof(InteractiveRequestInfo), UserAccess::WRITE));
    if (t->phase != 1)
      return S_AGAIN;
    const InteractiveRequestInfo info{sizeof(InteractiveRequestInfo), 1, t->request->program, t->request_id, t->request->rights};
    memcpy((void*)r->buffer, &info, sizeof(info));
    return 0;
  }
  if (r->op == IX_FINISH) {
    if (r->buffer || r->bytes || r->extra || t->phase != 2)
      return S_INVALID;
    ProcessCompletion result;
    int status = process_interactive_result(owner, r->value, &result);
    if (status)
      return status;
    if (result.pid != t->task)
      return S_DENIED;
    if (t->jobMembers || !t->leaderDone) { return S_AGAIN; }
    result = t->jobResult;
    Handle* shell = 0;
    /* Resolve the session-owned shell by its primary client, without PID
     * authority from the caller. */
    shell = process_interactive_handles(t->shell);
    if (!shell)
      return S_CLOSED;
    status = attach(t, shell, t->shell);
    if (status < 0)
      return status;
    t->task = t->jobGroup = 0;
    t->result = (InteractiveResult){sizeof(InteractiveResult), 1, t->request_id,
                                    0, result};
    publish_result(t);
    return 0;
  }
  return S_INVALID;
}
int terminal::prepareCreate(Handle* owner, u32 caller, const ProcessCreateSpec& spec,
    CliInfo& cli, void*& session, u32& parent, u32& id, u32& manager) {
  Object* control = handle_get(owner, spec.control, ObjType::TERM_CONTROL, 1);
  if (!control) { return S_BADHANDLE; }
  auto* t = reinterpret_cast<Terminal*>(control->value);
  if (t->closed) { return S_CLOSED; }
  if (t->manager != caller) { return S_DENIED; }
  if (spec.request_id) {
    if (spec.request_id != t->request_id) { return S_NOTFOUND; }
    if (t->phase != 1 || !t->request) { return S_BUSY; }
    session = t;
    if (!process_alive(t->shell)) { return S_CLOSED; }
    if (spec.argc || spec.argv_bytes || spec.argv || spec.offsets) { return S_INVALID; }
    if ((spec.directory && !spec.directory_rights) || (spec.directory_rights & ~t->request->rights)) { return S_DENIED; }
    cli.argc = t->request->argc; cli.argv_bytes = t->request->bytes;
    memcpy(cli.offsets, t->request->offsets, sizeof(cli.offsets));
    memcpy(cli.bytes, t->request->argv, cli.argv_bytes);
    parent = t->shell;
  } else {
    if (t->shell || t->foreground) { return S_BUSY; }
    cli.argc = spec.argc; cli.argv_bytes = spec.argv_bytes;
    if (spec.argc) { memcpy(cli.offsets, (const void*)spec.offsets, spec.argc * 4); }
    if (spec.argv_bytes) { memcpy(cli.bytes, (const void*)spec.argv, spec.argv_bytes); }
    parent = caller;
  }
  session = t; id = t->identity; manager = t->manager;
  return S_OK;
}
void terminal::created(void* session, Handle* owner, const ProcessCreateSpec& spec, u32 pid, int status) {
  auto* t = static_cast<Terminal*>(session);
  if (status >= 0) {
    if (spec.request_id) { t->task = pid; t->phase = 2; }
    else {
      t->shell = pid; remember_shell_client(t, t->foreground_object);
      t->rights = spec.directory_rights;
      Object* root = spec.directory ? handle_get(owner, spec.directory, ObjType::DIRECTORY, 0) : nullptr;
      if (root) { ++root->refs; t->root = (u32)(root - objects) + 1; }
    }
  } else if (spec.request_id) {
    if (!t->closed && t->shell_client.index && process_alive(t->shell)) { set_foreground(t, t->shell, t->shell_client.index); }
    t->result = {}; t->result.size = sizeof(t->result); t->result.version = 1;
    t->result.id = t->request_id; t->result.status = status; publish_result(t);
  }
  kfree(t->request); t->request = nullptr;
}

int terminal_call(Handle* owner, u32 pid, u32 policy, const TerminalRequest* r,
                  u32* user_pd) {
  if (r->op < TERM_CREATE || r->op > TERM_WAIT_INPUT || r->op == TERM_RETIRED_FOREGROUND)
    return S_INVALID;
  if (r->op == TERM_CREATE) {
    if (policy == PROCESS_STRICT)
      return S_DENIED;
    if (r->handle || r->buffer || r->bytes)
      return S_INVALID;
    return create(owner, pid, r->value, r->extra);
  }
  if (r->op == TERM_CURRENT) {
    if (r->handle || r->buffer || r->bytes || r->value || r->extra)
      return S_INVALID;
    for (u32 i = 0; i < HANDLES; i++)
      if (owner[i].generation) {
        u32 h = (owner[i].cookie << 8) | (i + 1);
        if (handle_get(owner, h, ObjType::TERM_CLIENT, 1) && client(owner, h, pid))
          return (int)h;
      }
    return S_NOTFOUND;
  }
  u32 prepareBytes = 0;
  UserAccess prepareAccess = UserAccess::WRITE;
  switch (r->op) {

    case TERM_EDIT: prepareAccess = UserAccess::READ; [[fallthrough]];
    case TERM_EDIT_VIEW: prepareBytes = sizeof(TerminalEdit); break;
    case IX_SUBMIT: prepareAccess = UserAccess::READ; prepareBytes = sizeof(InteractiveSpec); break;
    case IX_REQUEST: prepareBytes = sizeof(InteractiveRequestInfo); break;
    case IX_RESULT: prepareBytes = sizeof(InteractiveResult); break;
    case TERM_INFO: prepareBytes = sizeof(TerminalInfo); break;
    case TERM_EVENT: prepareBytes = sizeof(TerminalEvent); break;
    case TERM_FEED: case TERM_WRITE: prepareAccess = UserAccess::READ; [[fallthrough]];
    case TERM_READ: case TERM_DRAIN: prepareBytes = r->bytes <= BufferBytes ? r->bytes : 0; break;
    default: break;
  }
  if (prepareBytes && r->bytes >= prepareBytes) {
    UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, prepareBytes, prepareAccess));
  }
  Object* control = handle_get(owner, r->handle, ObjType::TERM_CONTROL, 1);
  Client* c = client(owner, r->handle, pid);
  Terminal* t = control ? (Terminal*)control->value : c ? c->terminal : 0;
  if (!t)
    return S_BADHANDLE;
  if (c && handle_get(owner, r->handle, ObjType::TERM_CLIENT, 8) &&
      r->op != TERM_INFO && r->op != TERM_READ && r->op != TERM_WRITE &&
      r->op != TERM_READY)
    return S_DENIED;
  if(r->op>=TERM_EDIT && r->op<=TERM_EDIT_ACK){
    if(r->op==TERM_EDIT_VIEW){
      if(!control)return S_DENIED;
      if (r->value || r->extra || r->bytes!=sizeof(TerminalEdit)) return S_INVALID;
      UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, sizeof(TerminalEdit), UserAccess::WRITE));
      if(!t->edit_pending||t->output_size)return S_AGAIN;memcpy((void*)r->buffer,&t->edit,sizeof(t->edit));return 0;
    }
    if (r->op == TERM_EDIT_ACK) {
      if (!control) { return S_DENIED; }
      if (r->buffer || r->bytes || r->extra) { return S_INVALID; }
      if (!t->edit_pending || r->value != t->edit.serial) { return S_NOTFOUND; }
      t->edit_pending = false;
      wake_shell(t, task::WaitReason::TERM_EDIT_ACK);
      return S_OK;
    }
    if (!c || pid != t->shell || pid != t->foreground) { return S_DENIED; }
    if (t->closed) { return S_CLOSED; }
    if(r->op==TERM_EDIT_STATUS){if(r->buffer||r->bytes||r->value||r->extra)return S_INVALID;return t->edit_pending?S_AGAIN:0;}
    if (r->value || r->extra || r->bytes!=sizeof(TerminalEdit)) return S_INVALID;
    UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, sizeof(TerminalEdit), UserAccess::READ));
    if(t->edit_pending)return S_AGAIN;
    const TerminalEdit *e=(const TerminalEdit*)r->buffer;
    if(e->size!=sizeof(TerminalEditV2)||e->version!=2){return S_INVALID;}
    if(e->bytes>sizeof(e->text)||e->cursor>e->bytes||e->action>2||e->serial)return S_INVALID;
    for(u32 i=0;i<e->bytes;i++)if((u8)e->text[i]<32||e->text[i]==127)return S_INVALID;
    if(e->cursor<e->bytes&&((u8)e->text[e->cursor]&0xc0)==0x80)return S_INVALID;
    const u32 serial = t->edit.serial + 1;
    memcpy(&t->edit, e, sizeof(t->edit));
    t->edit.serial = serial ? serial : 1;
    t->edit_pending = t->editing = true;
    wake_console(*t);
    return S_OK;
  }
  if (r->op >= IX_START && r->op <= IX_FINISH)
    return interactive_call(t, c, control, owner, pid, policy, r, user_pd);
  if (r->op == TERM_FEED) {
    if (!control)
      return S_BADHANDLE;
    if (r->bytes > 256 || (r->bytes && r->value != TERM_TEXT))
      return S_INVALID;
    if (r->bytes)
      UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, r->bytes, UserAccess::READ));
    if (r->value != TERM_TEXT && r->buffer)
      return S_INVALID;
    if (r->value != TERM_KEY && r->value != TERM_RESIZE && r->extra)
      return S_INVALID;
    return feed(t, r);
  }
  if (r->op == TERM_INFO) {
    if (r->value || r->extra || r->bytes < sizeof(TerminalInfo)) return S_INVALID;
    UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, sizeof(TerminalInfo), UserAccess::WRITE));
    TerminalInfo info = {sizeof(info),  1,         t->width, t->height, t->mode,
                         t->foreground, t->closed, 0};
    memcpy((void*)r->buffer, &info, sizeof(info));
    return 0;
  }
  if (r->op == TERM_DRAIN) {
    if (!control)
      return S_BADHANDLE;
  } else {
    if (!c)
      return S_BADHANDLE;
    if (t->foreground != c->group)
      return S_DENIED;
  }
  if (r->op == TERM_MODE) {
    if (r->buffer || r->bytes || r->extra || (r->value & ~(TERM_LINE | TERM_ECHO | TERM_PROCESSED)))
      return S_INVALID;
    if (t->closed)
      return S_CLOSED;
    if (t->line_size)
      return S_BUSY; /* Never silently discard a partial line. */
    t->mode = r->value;
    wake_console(*t);
    return 0;
  }
  if (r->value || r->extra)
    return S_INVALID;
  if (r->op == TERM_WAIT_INPUT) {
    if (r->buffer || r->bytes) {
      return S_INVALID;
    }
    return input_ready(*t, true) ? S_OK : t->closed ? S_CLOSED : S_AGAIN;
  }
  int role = handle_get(owner, r->handle, ObjType::TERM_CLIENT, 8) != 0;
  if (role && ((r->op == TERM_READ &&
                !handle_get(owner, r->handle, ObjType::TERM_CLIENT, 2)) ||
               (r->op == TERM_WRITE &&
                !handle_get(owner, r->handle, ObjType::TERM_CLIENT, 4))))
    return S_DENIED;
  if (r->op == TERM_READY) {
    if (r->buffer || r->bytes)
      return S_INVALID;
    u32 ready =
        (t->input_size || (!t->closed && t->eof) ? STREAM_READABLE : 0) |
        (!t->closed && t->output_size < BufferBytes ? STREAM_WRITABLE : 0) |
        (!t->closed && t->eof ? STREAM_EOF : 0) |
        (t->closed ? STREAM_HANGUP : 0);
    if (role && !handle_get(owner, r->handle, ObjType::TERM_CLIENT, 2))
      ready &= ~(STREAM_READABLE | STREAM_EOF);
    if (role && !handle_get(owner, r->handle, ObjType::TERM_CLIENT, 4))
      ready &= ~STREAM_WRITABLE;
    return (int)ready;
  }
  if (r->op == TERM_EVENT) {
    if (r->bytes < sizeof(TerminalEvent)) return S_INVALID;
    UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, sizeof(TerminalEvent), UserAccess::WRITE));
    if (!t->events)
      return t->closed ? S_CLOSED : S_AGAIN;
    memcpy((void*)r->buffer, &t->event[0], sizeof(TerminalEvent));
    t->events--;
    for (u32 i = 0; i < t->events; i++)
      t->event[i] = t->event[i + 1];
    wake_console(*t);
    return 0;
  }
  if (r->op != TERM_READ && r->op != TERM_WRITE && r->op != TERM_DRAIN)
    return S_INVALID;
  if (r->bytes > BufferBytes) return S_INVALID;
  if (r->bytes) UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, r->bytes, (r->op != TERM_WRITE) ? UserAccess::WRITE : UserAccess::READ));
  if (!r->bytes)
    return 0;
  if (r->op == TERM_WRITE) {
    if (t->closed)
      return S_CLOSED;
    u32 n = BufferBytes - t->output_size;
    if (n > r->bytes)
      n = r->bytes;
    if (!n)
      return S_AGAIN;
    memcpy(t->output + t->output_size, (void*)r->buffer, n);
    t->output_size += n;
    wake_console(*t);
    return (int)n;
  }
  if (r->op == TERM_DRAIN) {
    if (!t->output_size) {
      return t->closed ? 0 : S_AGAIN;
    }
    const int drained = pop(t->output, &t->output_size, (void*)r->buffer, r->bytes);
    wake_writers(t);
    wake_console(*t);
    return drained;
  }
  if (t->input_size) {
    int result = pop(t->input, &t->input_size, (void*)r->buffer, r->bytes);
    wake_readers(t);
    wake_console(*t);
    return result;
  }
  return t->closed ? S_CLOSED : t->eof ? 0 : S_AGAIN;
}
