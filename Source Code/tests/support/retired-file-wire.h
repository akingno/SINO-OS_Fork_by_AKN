#pragma once
// Rejection-only snapshots of retired wire layouts; not a compatibility API.
typedef struct { u32 offset, buffer, bytes; } FileIo;
typedef struct {
  u32 size, version, kind, length, generation, revision, readonly, reserved;
} FileStat;
typedef struct { char name[32]; u32 length, dir, revision; } DirEntry;
typedef struct { u32 version, cursor, buffer, capacity, count, done; } DirPage;
typedef struct { u32 path, expected_revision; } StageSpec;
typedef struct {
  u32 size, version, published, revision, durable, generation;
  i32 status;
  u32 reserved;
} CommitInfo;
typedef struct {
  char name[32];
  u32 size, dir;
} FileInfo;
