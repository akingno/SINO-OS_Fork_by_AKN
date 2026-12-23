#include "../api.h"
#include "../task/task.h"
#include "paging.h"
#include "uaccess.h"
#include "address_space.h"
#include "../lib/kstring.h"

int uaccess_resident(u32* pd, u32 address, u32 bytes, UserAccess access) {
  auto* space = task::userAddressSpace(pd);
  if (!space || !paging_is_active(pd) || (access != UserAccess::READ && access != UserAccess::WRITE) ||
      address < space->layout.begin || address >= space->layout.end || bytes > space->layout.end - address) { return S_INVALID; }
  if (space->closed()) { return S_AGAIN; }
  if (!bytes) { return S_OK; }
  for (u32 page = page_floor(address);; page += PAGE_SIZE) {
    if (space->prepare(page, access == UserAccess::WRITE, false) != mm::UserPageStatus::Ok) { return S_INVALID; }
    if (!(paging_user_flags(pd, page) & PAGE_PRESENT)) { return S_AGAIN; }
    if (page == page_floor(address + bytes - 1)) { return S_OK; }
  }
}

int uaccess_prepare(u32* pd, u32 address, u32 bytes, UserAccess access) {
  auto* space = task::userAddressSpace(pd);
  if (!space || !paging_is_active(pd)) { return S_INVALID; }
  UACCESS_TRY(task::awaitUserAccess());
  const bool write = access == UserAccess::WRITE;
  if ((!write && access != UserAccess::READ) || address < space->layout.begin || address >= space->layout.end ||
      bytes > space->layout.end - address) { return S_INVALID; }
  if (!bytes) { return S_OK; }
  const u32 first = page_floor(address), last = page_floor(address + bytes - 1);
  for (;;) {
    UACCESS_TRY(task::awaitUserAccess());
    const u32 epoch = task::userAccessEpoch();
    bool missing = false;
    for (u32 page = first;; page += PAGE_SIZE) {
      const auto status = space->prepare(page, write, false);
      if (status != mm::UserPageStatus::Ok) { return status == mm::UserPageStatus::Blocked ? S_AGAIN : S_INVALID; }
      missing |= !(paging_user_flags(pd, page) & PAGE_PRESENT);
      if (page == last) { break; }
    }
    // Validate the complete span before acquiring backing or touching external objects.
    if (missing) {
      for (u32 page = first;; page += PAGE_SIZE) {
        if (!(paging_user_flags(pd, page) & PAGE_PRESENT)) { UACCESS_TRY(task::prepareUserPage(pd, page, write)); }
        if (page == last) { break; }
      }
    }
    if (epoch == task::userAccessEpoch()) { return S_OK; }
  }
}

int copy_from_user(u32* pd, void* out, u32 address, u32 bytes) {
  UACCESS_TRY(uaccess_prepare(pd, address, bytes, UserAccess::READ));
  if (bytes) memcpy(out, reinterpret_cast<const void*>(address), bytes);
  return S_OK;
}
int copy_to_user(u32* pd, u32 address, const void* source, u32 bytes) {
  UACCESS_TRY(uaccess_prepare(pd, address, bytes, UserAccess::WRITE));
  if (bytes) memcpy(reinterpret_cast<void*>(address), source, bytes);
  return S_OK;
}
/* Strings may update a prefix of out on failure. Only bytes up to the NUL
 * need to be accessible; the next page is never touched after termination. */
int copy_string_from_user(u32* pd, char* out, u32 address, u32 capacity) {
  while (capacity) {
    u32 span = PAGE_SIZE - page_offset(address);
    if (span > capacity) span = capacity;
    UACCESS_TRY(uaccess_prepare(pd, address, span, UserAccess::READ));
    const char* source = reinterpret_cast<const char*>(address);
    for (u32 i = 0; i < span; i++) {
      if (!(*out++ = source[i])) return S_OK;
    }
    capacity -= span;
    if (!capacity || address > 0xffffffffu - span) return S_INVALID;
    address += span;
  }
  return S_INVALID;
}
