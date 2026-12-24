#ifndef SINO_VFS_VOLUME_H
#define SINO_VFS_VOLUME_H
#include "../fs/block_device.h"

namespace vfs::volume {
using fs::block::Device;
using fs::block::Volume;
using fs::block::VolumePurpose;
enum class LayoutKind : u32 { Raw, Mbr };
struct Partition { u64 start, sectors; u32 index, type; };
struct Layout { LayoutKind kind = LayoutKind::Raw; u32 count = 0; Partition partitions[4]{}; };
Status discover(const Device&, bool allow_raw, Layout& out);

// Sixteen VFS mounts and one transitional snapshot owner. No device I/O, hidden
// ownership, allocation or reusable slot token; readonly aliases of one purpose
// may overlap, but mixed purposes or any writable overlap are refused.
constexpr u32 ClaimLimit = 17;
class Claims {
  struct Claim { u64 token = 0, device = 0, start = 0, sectors = 0; VolumePurpose purpose{}; bool writable = false; };
  Claim claims_[ClaimLimit]{};
  u64 next_ = 1;
public:
  Status check(const Volume&) const;
  Status acquire(const Volume&, u64& empty_token);
  Status release(u64& token);
};
Claims& runtime_claims();

struct Uuid { u8 bytes[16]{}; };
bool valid_uuid(const Uuid&);
bool equal_uuid(const Uuid&, const Uuid&);
enum class FilesystemKind : u32 { Unknown = 0, Ext2 = 1 };
struct ProbeInfo { FilesystemKind kind = FilesystemKind::Unknown; bool has_uuid = false; Uuid uuid{}; u64 format_bytes = 0; };
// inspect is called with a readonly view even when the final mount is writable.
// NotFound means not this filesystem. Matching by UUID may skip a media error.
struct Probe {
  void* context;
  Status (*inspect)(void*, const Volume&, ProbeInfo&);
  // Optional boot diagnostic, including failures where Selected is not published.
  void (*skipped)(void*, u32 slot, Status) = nullptr;
};
constexpr u32 InventorySlots = 4;
struct Inventory { void* context; Status (*get)(void*, u32 slot, Device&); u32 count; };
Inventory ata_inventory();
enum class SelectionMode : u32 { UniqueValidFilesystem = 1, MatchUuid = 2 };
struct Policy { SelectionMode mode = SelectionMode::UniqueValidFilesystem; Uuid expected{}; bool allow_raw = false, readonly = true; };
struct Selected {
  Volume view;
  ProbeInfo filesystem;
  u64 claim = 0;
  // One bit and the first significant skip reason per inventory slot.
  u32 skipped = 0;
  Status skip_reason[InventorySlots]{};
};
// Policy is boot input, not geometry configuration. Caller owns Selected.claim
// until unmount; failure leaves out unchanged and publishes no candidate claims.
Status select(const Inventory&, const Probe&, const Policy&, Claims&, Selected& empty_out);

constexpr u32 LegacySlot = 0, LegacyMinSectors = 8 + 2 * 8192;
// Transitional admission only: IDE0, legacy/raw layout, known or controlled
// blank header, and no ext-family magic. Removed with storage.cpp in 10.2.
Status legacy_snapshot(Claims&, Volume& out, u64& empty_claim);
}
extern "C" { extern volatile u32 vfs_volume_claims; }
#endif
