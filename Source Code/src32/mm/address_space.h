#ifndef SINO_MM_ADDRESS_SPACE_H
#define SINO_MM_ADDRESS_SPACE_H
#include "../api.h"
#include "paging.h"
#include "vma.h"
namespace mm {
enum class UserPageStatus : u8 {
  Ok, Invalid, DataNoMemory, TableNoMemory, AddressLimit, QuotaLimit, MetadataNoMemory, Admission,
  Blocked, WriteProtected
};
enum class PageAction : u8 { Ready, ZeroAnonymous, PermissionDenied, MissingMapping, WriteProtected, Blocked };
struct PageResolution { PageAction action; VmaNode* region; };
struct PageReservation { phys_t data; u32* table; };
struct UserPageAllocation { phys_t page; UserPageStatus status; };
enum class TransactionPhase : u8 { None, Prepare, Commit, Complete };
struct AddressTransaction {
  TransactionPhase phase;
  u32 base, end, validate, expected, seen;
  u64 identity, revision;
  PagingReleaseCursor pages;
  u32 lowBefore, highBefore;
  u32 releasedLow, releasedHigh;
};
struct AddressLayout {
  u32 begin, end, preferred, reservedBegin, reservedEnd;
  static constexpr AddressLayout native() { return {USER_BASE, USER_END, USER_STACK_END, USER_ARGUMENTS, USER_STACK_END}; }
  bool anonymousRange(u32 base, u32 bytes) const;
  u32 anonymousPages() const { return (reservedBegin - begin + end - reservedEnd) / PAGE_SIZE; }
};
struct AddressSpace {
  u32* pd;
  VmaNode* vma_root;
  AddressLayout layout;
  u64 identity;
  bool closing;
  AddressTransaction transaction;
  u32 pages_used, lowUserPages, lowAnonPages;
  VmaNode* purgeFirst;
  VmaNode* purgeLast;
  u32 purgeCount;
  u16 anonFragments;
  u32 anonIds[ANON_MAX_REGIONS / 32];
  bool initialize();
  bool insert(VmaNode* node);
  bool remove(VmaNode* node);
  bool closed() const { return closing || transaction.phase != TransactionPhase::None; }
  bool findAnonymous(u32 pages, u32& basePage, u32 alignment = 1) const;
  struct Capacity { u32 totalPages, largestPages; };
  Capacity capacity() const;
  PageResolution inspect(u32 page, bool write, u32* visits = nullptr) const;
  UserPageAllocation allocate(u32 va, bool write, bool anonymous = false, PageReservation* reservation = nullptr);
  UserPageStatus prepare(u32 page, bool write, bool populate, PageReservation* reservation = nullptr);
};
static_assert(__is_trivially_copyable(AddressSpace), "address spaces require explicit initialization and destruction");
void address_space_selftest();
}
#endif
