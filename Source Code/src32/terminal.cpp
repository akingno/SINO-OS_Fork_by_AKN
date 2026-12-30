/* Independent headless text sessions. Frontends hold control, programs hold
   client handles. No ambient keyboard, screen or command-evaluator authority.
 */
#include "terminal.h"
#include "console.h"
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
struct Job {
  u32 group, members, record, mode;
  bool leaderDone, stopped, started, broken, inputCanceled;
  Job* next;
};
struct Terminal {
  Client* clients;
  Terminal* next;
  Job *jobs, *pendingJob;
#ifdef PAVONIS_SHELL_BRIDGE
  u32 measuredGroup;
#endif
  bool reservingJob;
  Job* job(u32 group) {
    for (auto* item = jobs; item; item = item->next) {
      if (item->group == group) { return item; }
    }
    return nullptr;
  }
  u32 refs, width, height, mode, foreground, layout;
  bool local;
  u32 foreground_object, control_object; /* Object index + 1. */
  u32 input_size, output_size, line_size, events;
  u8 *input, *output;
  // One bit per gap, including both ends of a completely full queue.
  // Equal positions coalesce. Byte consumers keep the original stream.
  u32 head, boundaries[TERMINAL_IO_MAX/32+1];
  bool boundary(u32 offset=0) const {
    const u32 bit=(head+offset)%(TERMINAL_IO_MAX+1);
    return (boundaries[bit/32] & (1u<<(bit%32)))!=0;
  }
  void markBoundary() {
    const u32 bit=(head+output_size)%(TERMINAL_IO_MAX+1);
    boundaries[bit/32] |= 1u<<(bit%32);
  }
  void clearBoundary() {
    boundaries[head/32] &= ~(1u<<(head%32));
  }
  u32 drainLength(u32 limit,bool display) {
    if (limit>output_size) { limit=output_size; }
    u32 n=0;
    while (n<limit) {
      if (display && boundary()) { break; }
      clearBoundary();
      if (++head>TERMINAL_IO_MAX) { head=0; }
      ++n;
    }
    if (!display) { clearBoundary(); }
    return n;
  }
  u8 line[TERMINAL_LINE_BYTES];
  TerminalEvent event[TERM_EVENT_LIMIT];
  u32 shell, manager, identity, inputEpoch;
  ClientIdentity shell_client;
  u32 beforeEdit; // Undrained bytes already queued when the edit was posted.
  TerminalEdit edit;
  bool closed, eof, edit_pending, editing;
};
struct Client {
  Terminal* terminal;
  u32 pid, group, object;
  Client *previous, *next;
};
static Terminal* sessions;
static constexpr u32 BufferBytes = TERMINAL_IO_MAX;
static u32 nextIdentity;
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
    if (terminal.shell == pid) {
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
  if (t->closed || (!writing && t->foreground == c->group && t->eof)) {
    task::notify(object, reason, true);
    return;
  }
  if (!writing && t->foreground != c->group) return;
  const bool ready = writing ? t->output_size < BufferBytes
                             : input_ready(*t, reason == task::WaitReason::TERM_INPUT);
  if (ready) {
    task::notify(object, reason, true);
  }
}
static void wake_group(Terminal* t, task::WaitReason reason) {
  for (Client* c = t->clients; c; c = c->next) {
    if (t->closed || c->group == t->foreground || reason == task::WaitReason::TERM_WRITE) { task::notify(c->object, reason, true); }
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
  for (const auto* t = sessions; t; t = t->next) {
    if (t && !t->closed && t->identity == session && t->shell == pid) {
      if (t->jobs) { return true; }
    }
  }
  return false;
}
void terminal::processStarted(u32 session, u32 group) {
  for (auto* t = sessions; t; t = t->next) {
    if (t->identity != session || !group) { continue; }
    if (auto* job = t->job(group)) {
      ++job->members;
#ifdef PAVONIS_SHELL_BRIDGE
      if (sessions->next && sessions->next->next && job->members>1) {
        t->measuredGroup=group;
        task::testJobPools("build",t->shell,group,job->members);
      }
#endif
    }
    return;
  }
}
static void unref(Terminal*);
static void reset(Terminal*);
static void set_foreground(Terminal*, u32, u32);
u32 terminal::processFinished(u32 session, u32 group, const ProcessCompletion& result, bool& inputCanceled) {
  for (auto* t = sessions; t; t = t->next) {
    if (!t || t->identity != session || !group) continue;
    Job* job = t->job(group);
    if (!job) continue;
    if (!job->members) { panic("Job member accounting", group, result.pid); }
    if (!job->started) job->broken = true;
    if (result.pid == group) { job->leaderDone = true; }
    --job->members;
#ifdef PAVONIS_SHELL_BRIDGE
    if (t->measuredGroup==group) {
      task::testJobPools("exit",t->shell,group,job->members);
    }
#endif
    if (job->members) {
      if (job->leaderDone && t->foreground == group) { t->mode = (t->mode | TERM_PROCESSED) & ~TERM_CAPTURE; }
      continue;
    }
    const u32 record = job->record;
    inputCanceled = job->inputCanceled;
    if (t->foreground == group) {
      if (!t->closed && t->shell_client.index && process_alive(t->shell)) {
        set_foreground(t, t->shell, t->shell_client.index);
      } else { reset(t); }
    }
    Job** link = &t->jobs;
    while (*link != job) { link = &(*link)->next; }
    *link = job->next;
    kfree(job);
    unref(t); // Release the reservation even after hangup and final client close.
    return record;
  }
  return 0;
}
int terminal::reserveJob(u32 session, u32 shell, u32 join, void*& binding) {
  for (auto* t = sessions; t; t = t->next) {
    if (!t || !session || t->identity != session || t->shell != shell) { continue; }
    if (t->closed || !t->shell_client.index) { return S_CLOSED; }
    if (t->reservingJob || t->foreground != shell) { return S_BUSY; }
    if (join) {
      auto* job=t->job(join);
      if (!job || job->broken) return S_CLOSED;
      if (job->started) return S_BUSY;
    } else {
      // Each published group pins a distinct global completion until its last exit.
      t->pendingJob = static_cast<Job*>(kzalloc(sizeof(Job)));
      if (!t->pendingJob) { return S_NOMEM; }
    }
    t->reservingJob = true;
    ++t->refs;
    binding = t;
    return S_OK;
  }
  return S_DENIED;
}
// The raw Shell's queued Ctrl+C events are the pending line interrupt.
// Consume only those events, under the same serialization as foreground reset.
static int consumeInterrupt(Terminal& t) {
  u32 kept = 0;
  for (u32 i=0; i<t.events; ++i) {
    if (t.event[i].type == TERM_KEY && t.event[i].value == 3) continue;
    t.event[kept++] = t.event[i];
  }
  if (kept == t.events) return S_OK;
  t.events = kept;
  wake_console(t);
  return S_INTERRUPTED;
}
int terminal::takeInterrupt(u32 session, u32 shell) {
  for (auto* t = sessions; t; t = t->next) {
    if (!t || !session || t->identity != session || t->shell != shell) continue;
    if (t->closed || !t->shell_client.index) return S_CLOSED;
    if (t->foreground != shell) return S_BUSY;
    return consumeInterrupt(*t);
  }
  return S_DENIED;
}
int terminal::cancelJob(u32 session, u32 shell, u32 group) {
  if (group == shell) return S_DENIED;
  for (auto* t = sessions; t; t = t->next) {
    if (!t || !session || t->identity != session || t->shell != shell) continue;
    Job* job = t->job(group);
    if (t->closed || !t->shell_client.index || !job || !job->members) return S_CLOSED;
    job->broken = true;
    task::jobResumed(job->record); // discard an unconsumed stop before waiting for cleanup
    task::cancelGroup(session, group, false);
    return S_OK;
  }
  return S_DENIED;
}
int terminal::startJob(u32 session, u32 shell, u32 group, bool foreground) {
  for (auto* t = sessions; t; t = t->next) {
    if (!t || !session || t->identity != session || t->shell != shell) continue;
    Job* job = t->job(group);
    if (t->closed || !t->shell_client.index || !job || !job->members) return S_CLOSED;
    if (job->broken || (!job->started &&
        !task::groupReadyToStart(session,group,job->members))) return S_CLOSED;
    if (t->reservingJob || t->foreground != shell || (!foreground && !job->stopped)) return S_BUSY;
    if (consumeInterrupt(*t) == S_INTERRUPTED) return S_INTERRUPTED;
    if (foreground) {
      // The original client may have disappeared with the leader.
      u32 object = 0;
      for (auto* c=t->clients; c; c=c->next) {
        if (c->group == group) { object = c->object; break; }
      }
      set_foreground(t, group, object);
      if (t->closed) { return S_CLOSED; }
      t->mode = job->mode;
      if (job->started && (t->mode & TERM_ORDERED)) {
        // reset cleared the queue. Publish before notifying sleeping readers.
        t->event[0]={TERM_RESUME,t->inputEpoch,t->width,t->height};
        t->events=1;
      }
    }
    // Wake suspended reads and mode changes even for bg. They must recheck
    // ownership before touching the input or stopping the group again.
    for (auto* c=t->clients; c; c=c->next) if (c->group == group) {
      task::notify(c->object, task::WaitReason::TERM_READ, true);
      task::notify(c->object, task::WaitReason::TERM_INPUT, true);
    }
    // A stop is observable only until this successful continuation.
    task::jobResumed(job->record);
    job->started = true;
    job->stopped = false;
    task::setGroupStopped(session, group, false);
#ifdef PAVONIS_SHELL_BRIDGE
    if (t->measuredGroup==group) { task::testJobPools("run",shell,group,job->members); }
#endif
    return S_OK;
  }
  return S_DENIED;
}
void terminal::abortJob(void* binding) {
  auto* t = static_cast<Terminal*>(binding);
  t->reservingJob = false;
  if (t->pendingJob) { kfree(t->pendingJob); t->pendingJob = nullptr; }
  unref(t);
}
void terminal::commitJob(void* binding, u32 group, u32 record) {
  auto* t = static_cast<Terminal*>(binding);
  t->reservingJob = false;
  auto* job = t->pendingJob;
  t->pendingJob = nullptr;
  if (!job) panic("Missing job reservation", group, record);
  *job = {group, 0, record, TERM_LINE | TERM_ECHO | TERM_PROCESSED, false, true, false, false, false, t->jobs};
  t->jobs = job;
  ++objects[record - 1].refs;
}
int terminal::prepareChild(HandleTable& owner, const ProcessCreateSpec& spec, u32 session, u32 group,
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
void terminal::jobChanged(u32 session, u32 pid) {
  for (auto* t = sessions; t; t = t->next)
    if (t && t->identity == session && t->shell == pid)
      wake_shell(t, task::WaitReason::TERM_INPUT);
}
static void remember_shell_client(Terminal* t, u32 object) {
  t->shell_client = {object, objects[object - 1].generation};
}
static void reset(Terminal* t) {
  if (t->foreground && t->foreground!=t->shell) { t->markBoundary(); }
  // Reserve the last epoch for permanent hangup. Never reissue a feed credential.
  if (t->inputEpoch != 0xffffffffu) { ++t->inputEpoch; }
  if (t->inputEpoch == 0xffffffffu && !t->closed) {
    t->closed = true;
    wake_shell(t, task::WaitReason::TERM_EDIT_ACK);
    t->shell_client = {};
    if (t->identity) { task::endSession(t->identity); }
  }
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
  if (t->closed) { return; }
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
    object_cleanup_charge(mm::MaintenanceWork::Unmap);
    if (t->input) { object_cleanup_charge(mm::MaintenanceWork::Unmap); kpage_free(t->input); }
    if (t->output) { object_cleanup_charge(mm::MaintenanceWork::Unmap); kpage_free(t->output); }
    Terminal** link = &sessions;
    while (*link != t) { link = &(*link)->next; }
    *link = t->next;
    kfree(t);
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
    if (t->foreground == c->pid && !t->job(c->group)) { reset(t); }
    unlink_client(c);
  } else {
    Terminal* t = (Terminal*)object.value;
    t->closed = 1;
    wake_readers(t);
    wake_writers(t);
    wake_shell(t, task::WaitReason::TERM_EDIT_ACK);
    disarmConsoleKeyboard({t->control_object, object.generation, task::WaitReason::CONSOLE});
    t->control_object = 0; // objectClosed already notified the console wait.
    t->shell_client = {};
    task::endSession(t->identity);
    reset(t);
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
  return terminal_dimensions(w,h);
}
static int create(HandleTable& owner, u32 pid, u32 w, u32 h) {
  if (!dimensions(w, h))
    return S_INVALID;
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
  t->layout=1;
  reset(t);
  t->next = sessions;
  sessions = t;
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
// Only SYS_CONSOLE can create a local control. TerminalCreate and remote
// sessions never acquire a physical view, even in a trusted process.
static u32 displayIdentity,displayBinding;
u32 terminal::binding() { return displayBinding; }
int terminal::bindDisplay(HandleTable& owner,u32 pid,const ConsoleView& view) {
  if (view.binding!=displayBinding) { return S_CHANGED; }
  if (displayBinding==~0u) { return S_LIMIT; }
  if (!view.control && view.layout) { return S_INVALID; }
  int h=view.control ? (int)view.control : create(owner,pid,view.columns,view.rows);
  if (h<0) { return h; }
  auto* object=handle_get(owner,h,ObjType::TERM_CONTROL,1);
  if (!object) { return S_BADHANDLE; }
  auto* t=(Terminal*)object->value;
  if (view.control && (!t->local || t->manager!=pid)) { return S_DENIED; }
  if (t->closed) { return S_CLOSED; }
  if (view.control && (t->layout!=view.layout || t->width!=view.columns || t->height!=view.rows)) {
    return S_CHANGED;
  }
  t->local=true;
  console_rebind();
  displayIdentity=t->identity;
  ++displayBinding;
  return h;
}
int terminal::validateDisplay(HandleTable& owner,u32 pid,const ConsoleRegion& region) {
  auto* object=handle_get(owner,region.control,ObjType::TERM_CONTROL,1);
  if (!object) { return S_BADHANDLE; }
  auto* t=(Terminal*)object->value;
  if (!t->local || t->manager!=pid) { return S_DENIED; }
  if (t->closed) { return S_CLOSED; }
  if (t->identity!=displayIdentity || displayBinding!=region.binding || t->layout!=region.layout) {
    return S_CHANGED;
  }
  return region.width<=t->width && region.x<=t->width-region.width &&
         region.height<=t->height && region.y<=t->height-region.height ? S_OK : S_INVALID;
}
static Client* client(HandleTable& owner, u32 h, u32 pid) {
  Object* o = handle_get(owner, h, ObjType::TERM_CLIENT, 0);
  if (!o || (!handle_get(owner, h, ObjType::TERM_CLIENT, 1) &&
             !handle_get(owner, h, ObjType::TERM_CLIENT, 8)))
    return 0;
  Client* c = (Client*)o->value;
  return c->pid == pid ? c : 0;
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
  if (t->events == TERM_EVENT_LIMIT)
    return S_AGAIN;
  t->event[t->events++] = (TerminalEvent){type, value, w, h};
  return 0;
}
static bool event_input(const Terminal& t) {
  return (t.mode & TERM_ORDERED) || (t.editing && t.foreground == t.shell && !t.mode);
}
static int feed_status(const Terminal& t, u32 type, u32 bytes, u32 value = 0) {
  if (t.closed) {
    return S_CLOSED;
  }
  if ((t.mode&TERM_CAPTURE) && (type==TERM_EOF || (type==TERM_KEY && value==3))) {
    return t.events==TERM_EVENT_LIMIT ? S_AGAIN : S_OK;
  }
  if (type == TERM_KEY && value == 26 && t.foreground) {
    return t.foreground == t.shell || (t.mode & TERM_PROCESSED) || t.events < TERM_EVENT_LIMIT ? S_OK : S_AGAIN;
  }
  if (type == TERM_CANCEL || (type == TERM_KEY && value == 3)) {
    if (!t.foreground) { return S_AGAIN; }
    return (t.mode & TERM_PROCESSED) || t.editing || t.events < TERM_EVENT_LIMIT ? S_OK : S_AGAIN;
  }
  if (type==TERM_RESIZE) {
    const u32 w=value>>16,h=value&65535;
    if (!dimensions(w,h)) { return S_INVALID; }
    if (t.width==w && t.height==h) { return S_OK; }
    if (t.layout==~0u) { return S_LIMIT; }
    if (t.local) {
      const auto device=console_viewport(displayBinding);
      if (t.identity!=displayIdentity || w!=device.columns || h!=device.rows) { return S_CHANGED; }
    }
    if (t.local && (t.output_size || t.boundary() || t.edit_pending)) { return S_AGAIN; }
    return t.events==TERM_EVENT_LIMIT ? S_AGAIN : S_OK;
  }
  if (type == TERM_HANGUP) {
    return S_OK;
  }
  if (!t.foreground) {
    return S_AGAIN;
  }
  if (type == TERM_KEY) {
    return (t.mode & TERM_LINE) ? S_INVALID : t.events == TERM_EVENT_LIMIT ? S_AGAIN : S_OK;
  }
  if (type == TERM_EOF) {
    return !t.eof && (t.events == TERM_EVENT_LIMIT || t.line_size > BufferBytes - t.input_size)
      ? S_AGAIN : S_OK;
  }
  if (t.eof) {
    return S_CLOSED;
  }
  if ((t.mode&TERM_ORDERED) && bytes>TERM_EVENT_LIMIT) return S_LIMIT;
  return event_input(t) && bytes > TERM_EVENT_LIMIT - t.events ? S_AGAIN : S_OK;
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
static int blockedJobKey(const Terminal& t,bool consume) {
  if (!t.local || t.identity!=displayIdentity || !(t.mode&TERM_PROCESSED) ||
      !t.foreground || t.foreground==t.shell || t.closed) { return 0; }
  return key_job_control((t.mode&TERM_CAPTURE)!=0,consume);
}
int terminal::consoleReady(const Object& control, const ConsoleWaitRequest& request,
                           u32 shellPid, u32 completed) {
  const auto& t = *reinterpret_cast<const Terminal*>(control.value);
  if (t.closed) {
    return S_CLOSED;
  }
  if (!shellPid || t.shell != shellPid) {
    return S_DENIED;
  }
  const u32 interests = request.interests;
  if ((interests & completed) ||
      ((interests & CONSOLE_KEY) && key_pending()) ||
      ((interests & CONSOLE_OUTPUT) && (t.output_size || t.boundary() || t.edit_pending))) {
    return S_OK;
  }
  if (interests & CONSOLE_INPUT_RETRY) {
    const bool text = request.input_type == TERM_TEXT;
    int status = feed_status(t, request.input_type, text ? 1u : 0u, request.input_value);
    if (status == S_OK && text && !event_input(t)) {
      const u8 byte = (u8)request.input_value;
      const bool backspace=byte==8||byte==127;
      const u32 committed=(t.mode&TERM_LINE)?(byte=='\n'?t.line_size+1:0):1;
      const u32 echoed=(t.mode&TERM_LINE)&&backspace&&!t.line_size?0:1;
      if((t.mode&TERM_LINE)&&!backspace&&byte!='\n'&&t.line_size>=sizeof(t.line)-1){status=S_LIMIT;}
      else if(committed>BufferBytes-t.input_size||((t.mode&TERM_ECHO)&&echoed>BufferBytes-t.output_size)){status=S_AGAIN;}
    }
    if (status!=S_AGAIN || (request.input_type!=TERM_RESIZE && blockedJobKey(t,false))) {
      return S_OK;
    }
  }
  return S_AGAIN;
}
#ifdef PAVONIS_SHELL_BRIDGE
void terminal::consoleSelfTest() {
  auto* t = static_cast<Terminal*>(kzalloc(sizeof(Terminal)));
  if (!t) {
    panic("Console wait test allocation", 0, 0);
  }
  constexpr u32 shell = 1;
  t->shell = t->foreground = shell;
  const Object control{1, 1, ObjType::TERM_CONTROL, (int)t};
  ConsoleWaitRequest request{0, CONSOLE_INPUT_RETRY, 0, 0, TERM_EOF, 0};
  t->events = TERM_EVENT_LIMIT;
  t->input_size = BufferBytes;
  t->line_size = 1;
  const int full = consoleReady(control, request, shell, 0);
  t->events--;
  const int eventSpace = consoleReady(control, request, shell, 0);
  ConsoleWaitRequest resize{0,CONSOLE_INPUT_RETRY,0,0,TERM_RESIZE,(160u<<16)|50};
  if (consoleReady(control,resize,shell,0)!=S_OK) { panic("Resize space",0,0); }
  ++t->events;
  if (consoleReady(control,resize,shell,0)!=S_AGAIN) { panic("Resize backpressure",0,0); }
  --t->events;
  t->input_size--;
  const int bothSpaces = consoleReady(control, request, shell, 0);
  t->mode = TERM_LINE | TERM_ECHO | TERM_PROCESSED;
  t->output_size = BufferBytes;
  request.input_type = TERM_TEXT;
  request.input_value = 'x';
  const int fullEcho = consoleReady(control, request, shell, 0);
  t->output_size--;
  const int echoSpace = consoleReady(control, request, shell, 0);
  request = {0, CONSOLE_SHELL_DONE, 0, 0, 0, 0};
  const int shellDone = consoleReady(control, request, shell, CONSOLE_SHELL_DONE);
  const int wrongShell = consoleReady(control, request, shell + 1, CONSOLE_SHELL_DONE);
  t->foreground = 0;
  t->inputEpoch = 0xfffffffdu;
  reset(t);
  if (t->closed || t->inputEpoch != 0xfffffffeu) { panic("Premature hangup", 0, 0); }
  set_foreground(t, shell, 1);
  reset(t);
  if (!t->closed || t->foreground || t->inputEpoch != 0xffffffffu) { panic("Input epoch reused", 0, 0); }
  const int closed = consoleReady(control, request, shell, 0);
  kfree(t);
  if (full != S_AGAIN || eventSpace != S_AGAIN || bothSpaces != S_OK ||
      fullEcho != S_AGAIN || echoSpace != S_OK || closed != S_CLOSED ||
      wrongShell != S_DENIED || shellDone != S_OK) {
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
  if ((t->mode&TERM_CAPTURE) && (r->value==TERM_EOF || (r->value==TERM_KEY && r->extra==3))) {
    event(t,TERM_KEY,r->value==TERM_EOF ? 4 : 3,0,0);
    wake_events(t);
    return S_OK;
  }
  if (r->value == TERM_KEY && r->extra == 26) {
    if (t->foreground == t->shell) return S_OK;
    if (t->mode & TERM_PROCESSED) {
      auto* job = t->job(t->foreground);
      if (!job || job->broken || !t->shell_client.index) return S_CLOSED;
      job->mode = t->mode;
      job->stopped = true;
      task::setGroupStopped(t->identity, job->group, true);
      set_foreground(t, t->shell, t->shell_client.index);
      if (t->closed) { return S_CLOSED; }
      task::jobStopped(job->record, STOP_CTRL_Z);
      return S_OK;
    }
    event(t, TERM_KEY, 26, 0, 0); wake_events(t); wake_console(*t); return S_OK;
  }
  if (r->value == TERM_CANCEL || (r->value == TERM_KEY && r->extra == 3)) {
    if (t->mode & TERM_PROCESSED) {
      // The job remains foreground until the last member finishes cleanup.
      auto* job=t->job(t->foreground);
      if (job) { job->broken=true; job->inputCanceled=true; }
      const int rc=task::cancelGroup(t->identity,t->foreground,true);
      return job && rc==S_NOTFOUND ? S_OK : rc;
    }
    if (t->editing) { t->events = 0; t->input_size = t->line_size = t->eof = 0; }
    event(t, TERM_KEY, 3, 0, 0); wake_events(t); wake_console(*t); return S_OK;
  }
  if (r->value == TERM_HANGUP) {
    t->closed = 1;
    event(t, TERM_HANGUP, 0, 0, 0);
    wake_readers(t);
    wake_writers(t);
    wake_shell(t, task::WaitReason::TERM_EDIT_ACK);
    wake_console(*t);
    t->shell_client = {};
    task::endSession(t->identity);
    reset(t);
    return S_OK;
  }
  if (r->value == TERM_RESIZE) {
    u32 w = r->extra >> 16, h = r->extra & 65535;
    if (!dimensions(w, h)) {
      return S_INVALID;
    }
    if (w==t->width && h==t->height) { return S_OK; }
    const int queued = event(t, TERM_RESIZE,t->layout+1,w,h);
    if (queued == S_OK) {
      ++t->layout;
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
  if (event_input(*t)) {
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
int terminal_bind_interactive(void* session, HandleTable& handles, u32 pid, u32 group,
                              CliInfo* cli, bool foreground, u32 roles, bool direct) {
  Terminal* t = (Terminal*)session;
  if (t->closed)
    return S_CLOSED;
  if (direct && (!t->reservingJob || !t->shell_client.index || !process_alive(t->shell) ||
                 t->foreground != t->shell)) { return S_CLOSED; }
  // Loading can sleep. A reserved group may have been canceled meanwhile.
  if (direct) {
    Job* job = group == pid ? t->pendingJob : t->job(group);
    if (!job || job->started || job->broken) return S_CLOSED;
  }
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
  if (foreground) {
    set_foreground(t, group, (u32)object + 1);
    if (t->closed) { return S_CLOSED; }
  }
  return 0;
}
int terminal::prepareCreate(HandleTable& owner, u32 caller, const ProcessCreateSpec& spec,
    void*& session, u32& id, u32& manager) {
  Object* control = handle_get(owner, spec.control, ObjType::TERM_CONTROL, 1);
  if (!control) { return S_BADHANDLE; }
  auto* t = reinterpret_cast<Terminal*>(control->value);
  if (t->closed) { return S_CLOSED; }
  if (t->manager != caller) { return S_DENIED; }
  if (t->shell || t->foreground) { return S_BUSY; }
  session = t; id = t->identity; manager = t->manager;
  return S_OK;
}
void terminal::created(void* session, u32 pid) {
  auto* t = static_cast<Terminal*>(session);
  t->shell = pid;
  remember_shell_client(t, t->foreground_object);
}

int terminal_call(HandleTable& owner, u32 pid, u32 policy, const TerminalRequest* r,
                  u32* user_pd, bool blockingRead) {
  if (r->op < TERM_CREATE || r->op > TERM_FEED_INPUT || r->op == TERM_RETIRED_FOREGROUND ||
      (r->op >= 12 && r->op < TERM_EDIT))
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
    for (u32 i = owner.nextSlot(0); i < HANDLES; i = owner.nextSlot(i + 1)) {
      const u32 h = owner.tokenAt(i);
      if (h && handle_get(owner, h, ObjType::TERM_CLIENT, 1) && client(owner, h, pid)) {
        return (int)h;
      }
    }
    return S_NOTFOUND;
  }
  u32 prepareBytes = 0;
  UserAccess prepareAccess = UserAccess::WRITE;
  switch (r->op) {

    case TERM_EDIT: prepareAccess = UserAccess::READ; [[fallthrough]];
    case TERM_EDIT_VIEW: prepareBytes = sizeof(TerminalEdit); break;
    case TERM_FOREGROUND_INFO: case TERM_INFO: prepareBytes = sizeof(TerminalInfo); break;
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
      if (r->value>TERM_DISPLAY || r->extra || r->bytes!=sizeof(TerminalEdit)) { return S_INVALID; }
      UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, sizeof(TerminalEdit), UserAccess::WRITE));
      if (!t->edit_pending || t->beforeEdit || (r->value==TERM_DISPLAY && t->boundary())) { return S_AGAIN; }
      memcpy((void*)r->buffer,&t->edit,sizeof(t->edit));
      return S_OK;
    }
    if (r->op == TERM_EDIT_ACK) {
      if (!control) { return S_DENIED; }
      if (r->buffer || r->bytes || r->extra) { return S_INVALID; }
      if (!t->edit_pending || r->value != t->edit.serial) { return S_NOTFOUND; }
#ifdef PAVONIS_SHELL_BRIDGE
      if (t->measuredGroup && !t->job(t->measuredGroup)) {
        task::testJobPools("prompt",t->shell,t->measuredGroup,0);
        t->measuredGroup=0;
      }
#endif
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
    if (!terminal_edit_valid(e)) { return S_INVALID; }
    const u32 serial = t->edit.serial + 1;
    memcpy(&t->edit, e, sizeof(t->edit));
    t->edit.serial = serial ? serial : 1;
    t->beforeEdit = t->output_size;
    // A new editable prompt starts another input cycle. Plain readers keep EOF.
    if (e->action != 1) t->eof = false;
    t->edit_pending = t->editing = true;
    wake_console(*t);
    return S_OK;
  }
  if (r->op == TERM_FEED_INPUT) {
    if (!control) { return S_BADHANDLE; }
    if (r->value==TERM_RESIZE) {
      if (r->buffer) { return S_INVALID; }
      if (r->bytes!=t->layout) { return S_CHANGED; }
      TerminalRequest input=*r;
      input.bytes=0;
      return feed(t,&input);
    }
    if (r->buffer || (r->value != TERM_TEXT && r->value != TERM_KEY && r->value != TERM_EOF) ||
        (r->value == TERM_TEXT && r->extra > 255) || (r->value == TERM_EOF && r->extra)) {
      return S_INVALID;
    }
    if (t->closed) { return S_CLOSED; }
    if (r->bytes != t->inputEpoch) { return S_CHANGED; }
    TerminalRequest input = *r;
    input.bytes = 0;
    const u8 byte = (u8)r->extra;
    if (r->value == TERM_TEXT) {
      input.buffer = (u32)&byte;
      input.bytes = 1;
      input.extra = 0;
    }
    const int rc=feed(t,&input);
    if (rc!=S_AGAIN) { return rc; }
    const int key=blockedJobKey(*t,true);
    if (!key) { return S_AGAIN; }
    input.buffer=input.bytes=0;
    input.value=TERM_KEY;
    input.extra=(u32)key;
    return feed(t,&input);
  }
  if (r->op == TERM_FEED) {
    if (!control)
      return S_BADHANDLE;
    if (r->bytes > 256 || (r->bytes && r->value != TERM_TEXT))
      return S_INVALID;
    if (r->bytes)
      UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, r->bytes, UserAccess::READ));
    if (r->value != TERM_TEXT && r->buffer)
      return S_INVALID;
    if (r->value==TERM_RESIZE || (r->value!=TERM_KEY && r->extra))
      return S_INVALID;
    return feed(t, r);
  }
  if (r->op==TERM_FOREGROUND_INFO || r->op==TERM_FOREGROUND_MODE) {
    if (!c || c->group!=t->foreground) return S_DENIED;
    if (t->closed) return S_CLOSED;
    if (r->op==TERM_FOREGROUND_MODE) {
      const bool ordered=(r->value&~TERM_CAPTURE)==(TERM_PROCESSED|TERM_ORDERED);
      if (r->buffer || r->bytes || (!ordered && (r->value & ~(TERM_LINE|TERM_ECHO|TERM_PROCESSED)))) {
        return S_INVALID;
      }
      if (r->extra!=t->inputEpoch) { return S_CHANGED; }
      if (ordered && !(t->mode&TERM_ORDERED)) {
        // Canonical bytes precede EOF. Keep the oldest prefix that fits.
        const u32 bytes=t->input_size+t->line_size;
        const u32 prefix=bytes<TERM_EVENT_LIMIT ? bytes : TERM_EVENT_LIMIT;
        u32 kept=t->events;
        if (kept>TERM_EVENT_LIMIT-prefix) { kept=TERM_EVENT_LIMIT-prefix; }
        for (u32 i=kept;i>0;--i) {
          auto e=t->event[i-1];
          if (e.type==TERM_EOF && (r->value&TERM_CAPTURE)) { e={TERM_KEY,4,0,0}; }
          t->event[prefix+i-1]=e;
        }
        for (u32 i=0;i<prefix;i++) {
          const u8 ch=i<t->input_size ? t->input[i] : t->line[i-t->input_size];
          t->event[i]={TERM_TEXT,ch,0,0};
        }
        t->events=prefix+kept;
        t->input_size=t->line_size=t->eof=0;
        wake_events(t);
      } else if (t->line_size) { return S_BUSY; }
      t->mode=r->value;
      wake_console(*t);
      return S_OK;
    }
  }
  if (r->op == TERM_INFO || r->op==TERM_FOREGROUND_INFO) {
    if (r->value || r->extra || r->bytes < sizeof(TerminalInfo)) return S_INVALID;
    UACCESS_TRY(uaccess_prepare(user_pd, r->buffer, sizeof(TerminalInfo), UserAccess::WRITE));
    TerminalInfo info = {sizeof(info),  2,         t->width, t->height, t->mode,
                         t->foreground, t->closed, t->inputEpoch,t->layout};
    memcpy((void*)r->buffer, &info, sizeof(info));
    return 0;
  }
  if (r->op == TERM_DRAIN) {
    if (!control)
      return S_BADHANDLE;
  } else {
    if (!c)
      return S_BADHANDLE;
    if (t->foreground != c->group) {
      Job* job = t->job(c->group);
      if (!job) return S_DENIED; // The supervising Shell is not a background job.
      if (r->op == TERM_EVENT) return t->closed ? S_CLOSED : S_AGAIN;
      if (r->op == TERM_READ || r->op == TERM_WAIT_INPUT || r->op == TERM_MODE) {
        if (t->closed) return S_CLOSED;
        if (r->op == TERM_READ) {
          if (r->bytes>BufferBytes || r->value || r->extra) return S_INVALID;
          if (handle_get(owner,r->handle,ObjType::TERM_CLIENT,8) &&
              !handle_get(owner,r->handle,ObjType::TERM_CLIENT,2)) return S_DENIED;
          if (!r->bytes) return 0;
          if (!blockingRead) return S_AGAIN;
        } else if (r->buffer || r->bytes || r->extra ||
                   (r->op == TERM_MODE ? r->value & ~(TERM_LINE|TERM_ECHO|TERM_PROCESSED) : r->value)) {
          return S_INVALID;
        }
        if (!job->stopped) {
          job->stopped = true;
          task::setGroupStopped(t->identity,job->group,true);
          task::jobStopped(job->record,STOP_BACKGROUND_INPUT);
        }
        return S_AGAIN;
      }
    }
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
  const bool jobs = r->op == TERM_WAIT_INPUT && r->value == TERM_WAIT_JOBS;
  const bool display=r->op==TERM_DRAIN && r->value==TERM_DISPLAY;
  const bool drawing=r->op==TERM_WRITE && r->value && r->extra;
  if (!drawing && ((!jobs && !display && r->value) || r->extra)) { return S_INVALID; }
  if (r->op == TERM_WAIT_INPUT) {
    if (jobs && c->pid != t->shell) return S_DENIED;
    if (r->buffer || r->bytes) {
      return S_INVALID;
    }
    return (input_ready(*t, true) || (jobs && task::jobPending())) ? S_OK : t->closed ? S_CLOSED : S_AGAIN;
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
    if (t->foreground != c->group || (role && !handle_get(owner, r->handle, ObjType::TERM_CLIENT, 2)))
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
    if (drawing && (t->foreground!=c->group || t->inputEpoch!=r->extra || t->layout!=r->value)) {
      return S_CHANGED;
    }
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
    if (t->boundary()) {
      t->clearBoundary();
      if (display) { return S_CHANGED; }
    }
    if (!t->output_size) {
      return t->closed ? 0 : S_AGAIN;
    }
    u32 limit = r->bytes;
    if (t->edit_pending && limit > t->beforeEdit) limit = t->beforeEdit;
    if (!limit) return S_AGAIN;
    limit=t->drainLength(limit,display);
    const int drained = pop(t->output, &t->output_size, (void*)r->buffer, limit);
    if (t->edit_pending) t->beforeEdit -= drained;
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
