#ifndef PAVONIS_API_H
#define PAVONIS_API_H
/* Values are shared with separately linked Ring 3 programs. */
#include "types.h"
#include "terminal_cells.h"
#ifdef __cplusplus
extern "C" {
#endif
#define MAX_FILE 65536u
enum {
  S_OK = 0,
  S_INVALID = -1,
  S_NOMEM = -2,
  S_DENIED = -3,
  S_NOTFOUND = -4,
  S_BUSY = -5,
  S_AGAIN = -6,
  S_IO = -7,
  S_LIMIT = -8,
  S_BADHANDLE = -9,
  S_EXISTS = -10,
  S_CHANGED = -11,
  S_CLOSED = -12,
  S_TIMEOUT = -13,
  S_NOSPC = -14,
  S_NOTSUPPORTED = -15,
  S_CROSSDEV = -16,
  S_READONLY = -17,
  S_NOTDIR = -18,
  S_ISDIR = -19,
  S_NOTEMPTY = -20,
  S_NAMETOOLONG = -21,
  S_CORRUPT = -22,
  S_FILETOOLARGE = -23,
  S_LOOP = -24,
  S_UNSUPPORTED_SECTOR = -25,
  S_BADLABEL = -26,
  S_INTERRUPTED = -27
};
/* SYS_ANON_MAP reserves the EAX encodings of -32 through -1 for errors. */
#define ANON_MAP_ERROR_BASE 0xffffffe0u
#ifdef __cplusplus
static_assert((u32)S_INVALID >= ANON_MAP_ERROR_BASE && (u32)S_NOMEM >= ANON_MAP_ERROR_BASE &&
  (u32)S_DENIED >= ANON_MAP_ERROR_BASE && (u32)S_NOTFOUND >= ANON_MAP_ERROR_BASE &&
  (u32)S_BUSY >= ANON_MAP_ERROR_BASE && (u32)S_AGAIN >= ANON_MAP_ERROR_BASE &&
  (u32)S_IO >= ANON_MAP_ERROR_BASE && (u32)S_LIMIT >= ANON_MAP_ERROR_BASE &&
  (u32)S_BADHANDLE >= ANON_MAP_ERROR_BASE && (u32)S_EXISTS >= ANON_MAP_ERROR_BASE &&
  (u32)S_CHANGED >= ANON_MAP_ERROR_BASE && (u32)S_CLOSED >= ANON_MAP_ERROR_BASE &&
  (u32)S_TIMEOUT >= ANON_MAP_ERROR_BASE && (u32)S_NOSPC >= ANON_MAP_ERROR_BASE &&
  (u32)S_NOTSUPPORTED >= ANON_MAP_ERROR_BASE && (u32)S_CROSSDEV >= ANON_MAP_ERROR_BASE &&
  (u32)S_READONLY >= ANON_MAP_ERROR_BASE && (u32)S_NOTDIR >= ANON_MAP_ERROR_BASE &&
  (u32)S_ISDIR >= ANON_MAP_ERROR_BASE && (u32)S_NOTEMPTY >= ANON_MAP_ERROR_BASE &&
  (u32)S_NAMETOOLONG >= ANON_MAP_ERROR_BASE && (u32)S_CORRUPT >= ANON_MAP_ERROR_BASE &&
  (u32)S_FILETOOLARGE >= ANON_MAP_ERROR_BASE && (u32)S_LOOP >= ANON_MAP_ERROR_BASE &&
  (u32)S_UNSUPPORTED_SECTOR >= ANON_MAP_ERROR_BASE && (u32)S_BADLABEL >= ANON_MAP_ERROR_BASE &&
  (u32)S_INTERRUPTED >= ANON_MAP_ERROR_BASE,
  "all status codes fit the mapping error range");
#endif
enum {
  SYS_EXIT = 0x100,
  SYS_YIELD,
  SYS_LOG,
  SYS_TICKS,
  SYS_WINDOW, /* Retired GUI calls keep their original numbers. */
  SYS_SCENE,
  SYS_EVENT,
  SYS_CLOSE,
  SYS_READ,
  SYS_WRITE,
  SYS_MKDIR,
  SYS_REMOVE,
  SYS_LIST,
  SYS_SPAWN,
  SYS_KILL,
  SYS_PROCESSES,
  SYS_SYNC,
  /* Retired thread creation/exit at 0x111 and 0x112. */
  SYS_EVENT_CREATE = 0x113,
  SYS_EVENT_SET,
  SYS_EVENT_WAIT,
  SYS_LEASE, /* Retired. */
  /* 0x117..0x122 retired. Never renumber later ABI 1 calls. */
  SYS_MOVE = 0x123,
  SYS_CLIP_GET,
  SYS_CLIP_SET,
  SYS_WINDOW_POLICY,
  SYS_DUP,
  SYS_UI_LANGUAGE,
  SYS_WINDOW_TITLE,
  SYS_TIME,
  SYS_OPEN_PATH,
  SYS_FILE_CLIP,
  SYS_DROP_ZONES,
  SYS_WINDOW_SIZE,
  SYS_SYSTEM_INFO,
  SYS_START_INFO,
  SYS_SPAWN_TRACKED,
  SYS_PROCESS_RESULT,
  SYS_PROCESS_CANCEL,
  SYS_RUN_START,
  SYS_CLI_INFO,
  SYS_STREAM_READ,
  SYS_STREAM_WRITE,
  SYS_RUN_RESULT,
  SYS_RUN_READ,
  SYS_RUN_LIMITS,
  SYS_DIR_GRANT,
  SYS_START_DIRECTORY,
  SYS_OPEN_AT,
  SYS_FILE_READ_AT,
  SYS_FILE_WRITE_AT,
  SYS_FILE_STAT,
  SYS_DIR_READ,
  SYS_REMOVE_AT,
  SYS_RENAME_AT,
  SYS_FILE_STAGE,
  SYS_FILE_PUBLISH,
  SYS_FILE_COMMIT,
  SYS_PIPE_CREATE,
  SYS_STREAM_READY,
  SYS_PIPE_LIMITS,
  SYS_TERMINAL,
  SYS_CALENDAR,
  SYS_WORKSPACE,
  SYS_DIRECTORY_COMMIT,
  SYS_ANON_MAP,
  SYS_ANON_UNMAP,
  SYS_CONSOLE,
  SYS_EVENT_WAIT_BLOCK, /* EBX=owned event, ECX=timeout ticks, EDX=0. */
  SYS_THREAD_CREATE,
  SYS_THREAD_JOIN,
  SYS_THREAD_DETACH,
  SYS_THREAD_EXIT_CODE,
  SYS_RECLAIM_SCORE,
  SYS_PROCESS_GROUP,
  SYS_ANON_PURGEABLE,
  SYS_ANON_LOCK,
  SYS_ANON_UNLOCK,
  SYS_MPROTECT,
  SYS_ANON_UNMAP_RANGE,
  SYS_PROCESS_CREATE,
  SYS_PROCESS_MANAGE,
  SYS_PROCESS_LIST,
  SYS_PROCESS_INFO,
  SYS_GETCWD, SYS_CHDIR,
  SYS_KLOG_READ,
  SYS_FILE_STREAM, SYS_STREAM_INFO,
  SYS_SYSTEM_SNAPSHOT,
  SYS_FILE_CONDITION,
  SYS_CALL_END /* Append future calls before this sentinel. */
};

enum { PROCESS_COMPAT = 0, PROCESS_STRICT = 1 };
enum class ReclaimScoreOp : u32 { Query = 0, Set = 1 };
enum class AnonPurgeableOp : u32 { Clear = 0, Mark = 1, Query = 2 };

constexpr u32 ConsoleVersion=1, ConsoleCellBudget=4096/sizeof(TerminalCell);
constexpr u32 ConsoleHidden=~0u;
struct ConsoleView {
  u32 size,version,columns,rows,binding,control,layout;
};
struct ConsoleRegion {
  u32 size,version,control,binding,layout;
  u32 x,y,width,height,stride,address,bytes;
  u32 final,cursor;
};
static_assert(sizeof(ConsoleView)==28 && sizeof(ConsoleRegion)==56,"console region ABI");
enum class ConsoleOp : u32 { ReadKey = 0, // 1 retired (packed VGA frame)
  View=6, Bind=7, Region=8, Wait = 2, WorkspaceStatus = 3, WorkspaceCandidates = 4, StopOnExit = 5,
  RemoteReceive = 100, RemoteTransmit = 101, RemoteBuildId = 102, RemoteBuildSize = 103,
  InstallCapacity = 104, InstallChange = 105, InstallRecord = 106, InstallInstance = 107 };
struct InstallCapacity { u64 boot, available; };
enum class InstallAction : u32 { Activate=1, Candidate, Select, Uninstall };
struct PACKED InstallManifest {
  u64 boot;
  u8 operation[16];
  u32 bytes, required, version, arch, note, expected;
  char name[28];
  u8 digest[32], build[32], sdk[32];
  InstallAction action;
  u32 target;
};
static_assert(sizeof(InstallManifest)==180);
struct InstallChange { u32 stage; InstallManifest manifest; };
struct InstallRecord { u32 index, active, removed; InstallManifest manifest; };
struct InstallInstance { u32 cursor, pid, index; };
enum ConsoleInterest : u32 {
  CONSOLE_KEY = 1u << 0, CONSOLE_INPUT_RETRY = 1u << 1, CONSOLE_OUTPUT = 1u << 2,
  // Former request and command completion bits (3 and 5) remain invalid.
  CONSOLE_SHELL_DONE = 1u << 4,
  CONSOLE_INTERESTS = CONSOLE_KEY | CONSOLE_INPUT_RETRY | CONSOLE_OUTPUT | CONSOLE_SHELL_DONE
};
struct ConsoleWaitRequest {
  u32 control, interests, shell, reserved, input_type, input_value;
};
static_assert(sizeof(ConsoleWaitRequest) == 24, "console wait ABI");
enum { FEATURE_SYSTEM_INFO = 1, FEATURE_STRICT_POLICY = 2, FEATURE_START_INFO = 4 };
#define FEATURE_COMPLETION 8u
#define FEATURE_BOUNDED_RUN 16u /* Retired user feature; bit is never reused. */
#define FEATURE_PROCESS_CREATE 8388608u
#define FEATURE_FOREGROUND_JOB 16777216u
#define FEATURE_FILE_OBJECTS 32u
#define FEATURE_PIPES 64u
#define FEATURE_TERMINALS 128u
#define FEATURE_CALENDAR 256u
#define FEATURE_WORKSPACE 512u
#define FEATURE_LINE_EDIT 1024u
#define FEATURE_ANON_MEMORY 2048u
#define FEATURE_ANON_LAZY 4096u
#define FEATURE_THREAD_WAIT 16384u
#define FEATURE_EVENT_WAIT 32768u
#define FEATURE_THREAD_JOIN 65536u
#define FEATURE_RECLAIM 131072u
#define FEATURE_PROCESS_GROUP 262144u
#define FEATURE_MPROTECT 1048576u
#define FEATURE_MPROTECT_RANGE 2097152u
#define FEATURE_ANON_UNMAP_RANGE 4194304u
enum class MemoryProtection : u32 { Read = 1, ReadWrite = 3 };
#define FEATURE_PURGEABLE 524288u
enum class ThreadCreateFlags : u32 { Joinable = 0, Detached = 1 };
typedef struct {
  u32 size, version, entry, argument, trampoline, flags, stackBytes;
} ThreadCreateSpec;
typedef struct { u32 size, version, tid; i32 code; } ThreadResult;
#define THREAD_JOIN_BLOCK_FLAG 1u
static_assert(sizeof(ThreadCreateSpec) == 28, "thread create ABI");
static_assert(sizeof(ThreadResult) == 16, "thread result ABI");
#define FEATURE_PROCESS_FS 33554432u
#define FEATURE_STARTUP_VECTOR 67108864u
#define FEATURE_SYSTEM_SNAPSHOT 134217728u
#define SYSTEM_FEATURES (FEATURE_SYSTEM_SNAPSHOT | FEATURE_STARTUP_VECTOR | FEATURE_PROCESS_FS | FEATURE_FOREGROUND_JOB | FEATURE_SYSTEM_INFO | FEATURE_STRICT_POLICY | FEATURE_START_INFO | FEATURE_COMPLETION | FEATURE_PROCESS_CREATE | FEATURE_FILE_OBJECTS | FEATURE_PIPES | FEATURE_TERMINALS | FEATURE_CALENDAR | FEATURE_WORKSPACE | FEATURE_LINE_EDIT | FEATURE_ANON_MEMORY | FEATURE_ANON_LAZY | FEATURE_THREAD_WAIT | FEATURE_EVENT_WAIT | FEATURE_THREAD_JOIN | FEATURE_RECLAIM | FEATURE_PROCESS_GROUP | FEATURE_PURGEABLE | FEATURE_MPROTECT | FEATURE_MPROTECT_RANGE | FEATURE_ANON_UNMAP_RANGE)
enum { TERM_CREATE=1, TERM_CURRENT, TERM_RETIRED_FOREGROUND, TERM_FEED, TERM_INFO,
       TERM_MODE, TERM_READ, TERM_WRITE, TERM_DRAIN, TERM_EVENT, TERM_READY };
enum { TERM_TEXT=1, TERM_KEY, TERM_EOF, TERM_HANGUP, TERM_CANCEL, TERM_RESIZE, TERM_RESUME };
/* TERM_READ uses value=TERM_READ_BLOCK and extra=timeout for blocking reads. */
#define TERM_READ_BLOCK 1u
enum { TERM_LINE=1, TERM_ECHO=2, TERM_PROCESSED=4 };
// Operations 12..16 were retired with the command broker.
enum { TERM_EDIT=17, TERM_EDIT_VIEW, TERM_EDIT_STATUS, TERM_EDIT_ACK };
#define TERM_EDIT_BLOCK 1u /* extra, for TERM_EDIT and TERM_EDIT_STATUS */
#define TERM_WAIT_JOBS 2u
#define TERM_DISPLAY 1u // DRAIN and EDIT_VIEW opt into ordered display boundaries.
enum { TERM_DESKTOP_RUN=21, TERM_WAIT_INPUT=22, TERM_FOREGROUND_INFO=23, TERM_FOREGROUND_MODE=24 };
// Scalar console input: bytes carries the expected epoch, value the type, extra the key.
#define TERM_FEED_INPUT 25u
// Only the epoch-checked mode operation accepts this opt-in with TERM_PROCESSED.
#define TERM_ORDERED 8u
#define TERM_CAPTURE 16u
#define TERM_EVENT_LIMIT 64u
#define TERM_EDIT_RUNS 64u
typedef struct { u16 end; u8 foreground,background; } TerminalEditRun;
typedef struct {
  u32 size,version,bytes,cursor,action,serial;
  char text[1152];
  u32 runs; // Contiguous byte ranges with exclusive ends. Zero selects default text.
  TerminalEditRun styles[TERM_EDIT_RUNS];
} TerminalEditV3;
typedef TerminalEditV3 TerminalEdit;
#ifdef __cplusplus
static inline bool terminal_edit_valid(const TerminalEdit* e) {
  if (e->size!=sizeof(*e) || e->version!=3 || e->runs>TERM_EDIT_RUNS ||
      e->bytes>sizeof(e->text) || e->cursor>e->bytes || e->action>2 || e->serial) { return false; }
  for (u32 i=0;i<e->bytes;++i) {
    if ((u8)e->text[i]<32 || e->text[i]==127) { return false; }
  }
  if (e->cursor<e->bytes && ((u8)e->text[e->cursor]&0xc0)==0x80) { return false; }
  u32 start=0;
  for (u32 i=0;i<e->runs;++i) {
    const auto& r=e->styles[i];
    if (r.end<=start || r.end>e->bytes || r.foreground>15 || r.background>7 ||
        (r.end<e->bytes && ((u8)e->text[r.end]&0xc0)==0x80)) { return false; }
    start=r.end;
  }
  return !e->runs || start==e->bytes;
}
#endif
#define TERMINAL_LINE_BYTES 1024u
#define TERMINAL_IO_MAX 4096u
typedef struct { u32 op, handle, buffer, bytes, value, extra; } TerminalRequest;
typedef struct { u32 size, version, width, height, mode, foreground, closed, input_epoch, layout; } TerminalInfo;
static_assert(sizeof(TerminalInfo)==36,"terminal info v2");
typedef struct { u32 type, value, width, height; } TerminalEvent;
#define RUN_ARGC 16u
#define RUN_ARGS 3072u
#define STREAM_IO_MAX 65536u
#define RUN_IO_MAX 65536u
#define RUN_TIMEOUT_MAX 60000u

#define PIPE_COUNT 64u
#define PIPE_DEFAULT_BYTES 65536u
#define PIPE_MAX_BYTES 65536u
#define PIPE_ATOMIC_BYTES 4096u
#define RUN_PIPE_BYTES 4096u
#define STREAM_WAIT_MAX 60000u
/* Stream calls: set in EDX alongside the byte count; ESI is the timeout. */
#define STREAM_BLOCK_FLAG 0x80000000u
enum { STREAM_READABLE = 1, STREAM_WRITABLE = 2, STREAM_EOF = 4,
       STREAM_HANGUP = 8 /* 16 retired */ };
typedef struct { u32 read, write; } PipePair;
typedef struct {
  u32 size, version, pipes, capacity, io_bytes, timeout_ticks, ready_flags, reserved;
} PipeLimits;

enum {
  FS_READ = 1, FS_WRITE = 2, FS_LOOKUP = 4, FS_ENUM = 8,
  FS_CREATE = 16, FS_REMOVE = 32, FS_COMMIT = 64, FS_DELEGATE = 128, FS_EXECUTE = 256
};
#define FS_RIGHTS 511u
#define FS_WORKSPACE_RIGHTS (FS_RIGHTS & ~FS_EXECUTE)
enum { OPEN_CREATE = 1, OPEN_EXCLUSIVE = 2, OPEN_TRUNCATE = 4,
       OPEN_DIRECTORY = 8 };
enum { FILE_REGULAR = 1, FILE_DIRECTORY = 2, FILE_STAGING = 3 };
struct VolumeStamp { u64 mount, sequence; };
struct ConditionalFileRequest {
  VolumeStamp expected;
  u32 operation, arg, bytes, reserved;
};
static_assert(sizeof(VolumeStamp)==16 && sizeof(ConditionalFileRequest)==32, "conditional file ABI");
typedef struct { u32 path, rights, flags; } OpenRequest;



/* version=0,cursor=0 begins enumeration. A changed version requires restart. */

// Directory ABI.
#define DIRECTORY_V2_VERSION 2u
#define DIRECTORY_V2_NAME_MAX 255u
#define DIRECTORY_V2_IO_MAX 65536u
enum class DirectoryKindV2 : u8 { Unknown = 0, Regular = 1, Directory = 2, Symlink = 3, Other = 4 };
typedef struct {
  u32 size, version, buffer, capacity, used, count, done, reserved;
  u64 cursor;
} DirPageV2;
typedef struct {
  u64 object_key, next_cookie;
  u32 record_bytes;
  u16 name_bytes;
  u8 kind, reserved;
} DirEntryV2;
static_assert(sizeof(DirPageV2) == 40 && sizeof(DirEntryV2) == 24, "directory v2 ABI size");
static_assert(__builtin_offsetof(DirPageV2, size) == 0 && __builtin_offsetof(DirPageV2, version) == 4 &&
  __builtin_offsetof(DirPageV2, buffer) == 8 && __builtin_offsetof(DirPageV2, capacity) == 12 &&
  __builtin_offsetof(DirPageV2, used) == 16 && __builtin_offsetof(DirPageV2, count) == 20 &&
  __builtin_offsetof(DirPageV2, done) == 24 && __builtin_offsetof(DirPageV2, reserved) == 28 &&
  __builtin_offsetof(DirPageV2, cursor) == 32, "directory v2 page offsets");
static_assert(__builtin_offsetof(DirEntryV2, object_key) == 0 && __builtin_offsetof(DirEntryV2, next_cookie) == 8 &&
  __builtin_offsetof(DirEntryV2, record_bytes) == 16 && __builtin_offsetof(DirEntryV2, name_bytes) == 20 &&
  __builtin_offsetof(DirEntryV2, kind) == 22 && __builtin_offsetof(DirEntryV2, reserved) == 23,
  "directory v2 record offsets");
static_assert(((sizeof(DirEntryV2) + DIRECTORY_V2_NAME_MAX + 1 + 7) & ~7u) == 280, "directory v2 maximum record");
typedef struct { u32 source_dir, source_path, target_dir, target_path; } RenameSpec;
/* expected_revision=0 requires an absent target. Staging starts empty. */


// File ABI.
#define FILE_V2_VERSION 2u
#define FILE_V2_NAME_MAX 255u
#define FILE_V2_PATH_BYTES 4096u
#define FILE_V2_IO_MAX 65536u
enum : u32 { STREAM_FILE = 1, STREAM_PIPE, STREAM_TERMINAL };
enum : u32 { STREAM_MODE_READ = 1, STREAM_MODE_WRITE = 2, STREAM_MODE_APPEND = 4 };
struct StreamInfo {
  u32 size, version, type, mode;
  u64 mount_id, object_key, length;
};
static_assert(sizeof(StreamInfo)==40, "StreamInfo v1");
#define FILE_IO_APPEND 1u
#define FILE_STAGE_EXPECT_ABSENT 1u
typedef struct {
  u32 size, version;
  u64 offset;
  u32 buffer, bytes, flags, reserved;
} FileIoV2;
typedef struct {
  u32 size, version, kind, readonly;
  u64 length, allocated_bytes, mount_id, object_key, change;
} FileStatV2;
typedef struct {
  u32 size, version, path, expected_file;
  u64 expected_change;
  u32 flags, reserved;
} StageSpecV2;
typedef struct {
  u32 size, version, published, durable;
  u64 mount_id, object_key, change, commit_sequence;
  i32 status;
  u32 reserved;
} CommitInfoV2;
static_assert(sizeof(FileIoV2) == 32 && sizeof(FileStatV2) == 56 &&
  sizeof(StageSpecV2) == 32 && sizeof(CommitInfoV2) == 56, "file v2 ABI sizes");
#define PAVONIS_FILE_OFFSET(type, field, offset) static_assert(__builtin_offsetof(type, field) == offset, "file v2 offset: " #type "." #field)
PAVONIS_FILE_OFFSET(FileIoV2, size, 0); PAVONIS_FILE_OFFSET(FileIoV2, version, 4);
PAVONIS_FILE_OFFSET(FileIoV2, offset, 8); PAVONIS_FILE_OFFSET(FileIoV2, buffer, 16);
PAVONIS_FILE_OFFSET(FileIoV2, bytes, 20); PAVONIS_FILE_OFFSET(FileIoV2, flags, 24); PAVONIS_FILE_OFFSET(FileIoV2, reserved, 28);
PAVONIS_FILE_OFFSET(FileStatV2, size, 0); PAVONIS_FILE_OFFSET(FileStatV2, version, 4);
PAVONIS_FILE_OFFSET(FileStatV2, kind, 8); PAVONIS_FILE_OFFSET(FileStatV2, readonly, 12);
PAVONIS_FILE_OFFSET(FileStatV2, length, 16); PAVONIS_FILE_OFFSET(FileStatV2, allocated_bytes, 24);
PAVONIS_FILE_OFFSET(FileStatV2, mount_id, 32); PAVONIS_FILE_OFFSET(FileStatV2, object_key, 40); PAVONIS_FILE_OFFSET(FileStatV2, change, 48);
PAVONIS_FILE_OFFSET(StageSpecV2, size, 0); PAVONIS_FILE_OFFSET(StageSpecV2, version, 4);
PAVONIS_FILE_OFFSET(StageSpecV2, path, 8); PAVONIS_FILE_OFFSET(StageSpecV2, expected_file, 12);
PAVONIS_FILE_OFFSET(StageSpecV2, expected_change, 16); PAVONIS_FILE_OFFSET(StageSpecV2, flags, 24); PAVONIS_FILE_OFFSET(StageSpecV2, reserved, 28);
PAVONIS_FILE_OFFSET(CommitInfoV2, size, 0); PAVONIS_FILE_OFFSET(CommitInfoV2, version, 4);
PAVONIS_FILE_OFFSET(CommitInfoV2, published, 8); PAVONIS_FILE_OFFSET(CommitInfoV2, durable, 12);
PAVONIS_FILE_OFFSET(CommitInfoV2, mount_id, 16); PAVONIS_FILE_OFFSET(CommitInfoV2, object_key, 24);
PAVONIS_FILE_OFFSET(CommitInfoV2, change, 32); PAVONIS_FILE_OFFSET(CommitInfoV2, commit_sequence, 40);
PAVONIS_FILE_OFFSET(CommitInfoV2, status, 48); PAVONIS_FILE_OFFSET(CommitInfoV2, reserved, 52);
#undef PAVONIS_FILE_OFFSET
typedef struct {
  u32 size, version, argc, in, out, err, argv_bytes, reserved;
  u32 offsets[RUN_ARGC];
  char bytes[RUN_ARGS];
} CliInfo;
static_assert(sizeof(CliInfo) <= 4096, "startup information fits page");
#define CLI_INFO_VERSION 2u

// All pointers are copied before creation. The result is a wait-only completion handle.
struct ProcessCreateSpec {
  u32 size, version, image_directory, path;
  u32 argc, argv_bytes, argv, offsets;
  u32 in, out, err, directory, directory_rights;
  u32 policy, control, request_id, reserved[2]; // request_id and reserved must be zero.
  u32 job; // zero inherits the group; one creates a parked job; a full leader PID joins it before first start.
  u32 startup_flags;
  u32 envc, env_bytes, env_offsets;
};
static_assert(__builtin_offsetof(ProcessCreateSpec, job) == 72 && __builtin_offsetof(ProcessCreateSpec, startup_flags) == 76 && sizeof(ProcessCreateSpec) == 92, "process create prefix");
#define STARTUP_VECTOR 1u
#define STARTUP_MAX 131072u
#define STARTUP_INFO_OFFSET 384u
struct StartupInfo {
  u32 size, version, argc, envc, argv, envp, in, out, err, bytes;
};
static_assert(sizeof(StartupInfo) == 40, "startup descriptor");
#define INHERIT_FS 2u
#define FS_AT_CWD 0x7fffffffu // default paths and process-relative image lookup
#define PROCESS_NEW_JOB 1u
enum class ProcessManageOp : u32 { Cancel = 0, Continue = 1, CancelJob = 2, TakeInterrupt = 3 };

#define KERNEL_LOG_BYTES 16384u
#define PROCESS_COMPLETIONS 64
/* RESULT calls select blocking with EDX=RESULT_BLOCK_FLAG and ESI=timeout. */
#define RESULT_BLOCK_FLAG 1u
#define RESULT_JOB_FLAG 2u
#define PROCESS_FOREGROUND 1u
#define JOB_INPUT_CANCELED 0x80000000u
#define PROCESS_DETAIL_MASK 0x7fffffffu
enum { PROCESS_EXITED = 1, PROCESS_FAULTED, PROCESS_CANCELED, PROCESS_KILLED,
       /* 5 retired */ PROCESS_TIMEOUT = 6, PROCESS_STOPPED };
enum { STOP_CTRL_Z = 1, STOP_BACKGROUND_INPUT = 2 };
// Each live group owns one completion, including after its leader exits.
#define SESSION_JOB_LIMIT PROCESS_COMPLETIONS
enum { PROCESS_WAIT = 1 };
typedef struct {
  u32 size, version, pid, reason;
  i32 code;
  u32 vector, detail, fault_eip;
  u64 elapsed_us, cpu_us, user_us, system_us, children_us;
} ProcessCompletion;
enum { PROCESS_DETAIL_NONE = 0, PROCESS_DETAIL_OOM = 1, PROCESS_DETAIL_STACK = 2 };
static_assert(sizeof(ProcessCompletion)==72 && __builtin_offsetof(ProcessCompletion,fault_eip)==28 && __builtin_offsetof(ProcessCompletion,detail)==24, "completion v2 detail preserves layout");

typedef struct {
  u32 size, version, features, ticks_hz;
  u32 max_processes, max_threads, max_handles, max_objects;
  u32 max_file, image_bytes, stack_bytes, reserved;
} SystemInfo;
#define SYSTEM_SNAPSHOT_VERSION 1u
typedef struct {
  u32 size, version;
  u64 ticks;
  u32 ticks_hz, page_bytes;
  u32 low_published, low_free, high_published, high_free;
} SystemSnapshot;
static_assert(sizeof(SystemSnapshot)==40 && __builtin_offsetof(SystemSnapshot,ticks)==8 &&
              __builtin_offsetof(SystemSnapshot,ticks_hz)==16 &&
              __builtin_offsetof(SystemSnapshot,low_published)==24 &&
              __builtin_offsetof(SystemSnapshot,high_free)==36,"system snapshot v1");
typedef struct {
  u32 size, version, policy, caps, features, reserved;
} StartInfo;
enum { CAP_HOME = 1, /* 0x02 retired */ CAP_MANAGE = 4 };
typedef struct {
  u32 hour, minute, second;
} TimeOfDay;
typedef struct { u32 size, version, year, month, day, hour, minute, second; } CalendarTime;
enum {
  PROCESS_STATE_EMPTY = 0,
  PROCESS_STATE_ACTIVE = 1,
  PROCESS_STATE_CLEANING = 2,
  PROCESS_STATE_BUILDING = 3,
  PROCESS_STATE_TERMINATING = 4, PROCESS_STATE_WAITING = 5, PROCESS_STATE_STOPPED = 6
};
enum { SCHED_CLASS_USER = 0, SCHED_CLASS_SYSTEM = 1, SCHED_CLASS_KERNEL = 2 };
inline constexpr u32 ProcessInfoV2Prefix = 152;
struct ProcessInfoV2 {
  u32 size, version, pid, parent_pid, session, state, threads, started_tick;
  CalendarTime started;
  u64 cpu_us, user_us, system_us, children_us;
  u32 image_bytes, stack_reserved, anonymous_pages, stack_pages, resident_pages;
  char name[32];
  u32 reserved;
  u32 scheduling_class, scheduling_level, scheduling_levels, scheduling_reserved;
};
static_assert(__builtin_offsetof(ProcessInfoV2, scheduling_class) == ProcessInfoV2Prefix, "preserve old process info prefix");
struct ProcessList { u32 size, version, buffer, capacity, stride, count; };
static_assert(sizeof(ProcessInfoV2) == 168, "process info v2 ABI");

#define USER_BASE 0x40000000u
#define USER_ARGUMENTS 0x80000000u
#define USER_STACK_GUARD_BYTES 0x4000u
#define USER_MAIN_STACK_BASE (USER_ARGUMENTS + 0x1000u + USER_STACK_GUARD_BYTES)
#define USER_MAIN_STACK_BYTES 0x100000u
#define USER_MAIN_STACK_TOP (USER_MAIN_STACK_BASE + USER_MAIN_STACK_BYTES)
#define USER_STACK_END USER_MAIN_STACK_TOP
#define USER_END 0xff800000u
#define USER_DYNAMIC_BASE USER_STACK_END
#define USER_DYNAMIC_END USER_END
#define ANON_PREFERRED_BYTES (USER_DYNAMIC_END - USER_DYNAMIC_BASE)
#define ANON_MAX_BYTES (USER_END - USER_BASE)
#define ANON_MAX_REGIONS 128u
#define ANON_MAX_FRAGMENTS 512u
#ifdef __cplusplus
static_assert(USER_END <= ANON_MAP_ERROR_BASE, "user addresses must not overlap mapping errors");
static_assert(USER_BASE < USER_ARGUMENTS && USER_STACK_END < USER_END,
              "user image, stacks, and anonymous window must fit");
#endif
#ifdef __cplusplus
}
#endif
#endif
