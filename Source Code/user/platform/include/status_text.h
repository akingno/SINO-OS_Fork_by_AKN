#pragma once
#include "../../../src32/api.h"
static inline const char* StatusText(int rc) {
  switch (rc) {
    case S_OK: return "success";
    case S_INVALID: return "invalid argument";
    case S_NOMEM: return "out of memory";
    case S_DENIED: return "permission denied";
    case S_NOTFOUND: return "not found";
    case S_BUSY: return "busy";
    case S_AGAIN: return "would block";
    case S_IO: return "I/O error";
    case S_LIMIT: return "limit reached";
    case S_BADHANDLE: return "bad handle";
    case S_EXISTS: return "already exists";
    case S_CHANGED: return "object changed";
    case S_CLOSED: return "closed";
    case S_TIMEOUT: return "timed out";
    case S_NOSPC: return "no space left";
    case S_NOTSUPPORTED: return "not supported";
    case S_CROSSDEV: return "cross-device operation";
    case S_READONLY: return "read-only filesystem";
    case S_NOTDIR: return "not a directory";
    case S_ISDIR: return "is a directory";
    case S_NOTEMPTY: return "directory not empty";
    case S_NAMETOOLONG: return "name too long";
    case S_CORRUPT: return "corrupt data";
    case S_FILETOOLARGE: return "file too large";
    case S_LOOP: return "loop";
    case S_UNSUPPORTED_SECTOR: return "unsupported sector size";
    case S_BADLABEL: return "bad volume label";
    case S_INTERRUPTED: return "interrupted";
    default: return "unknown error";
  }
}
