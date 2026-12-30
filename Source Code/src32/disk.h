#ifndef PAVONIS_DISK_H
#define PAVONIS_DISK_H
#include "kernel.h"
#include "disk_limits.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  int present;
  u64 sectors;
  bool extended, unsupported_sector;
  u8 readGroup; // Zero selects ordinary READ SECTORS.
  char model[41];
} Disk;
extern Disk disks[4];
void disk_init(void);
#if PAVONIS_HP
enum class HpIssue : u8 { Missing, Layout, Io, Identity, Label, Dirty, Memory };
HpIssue disk_hp_issue();
void disk_hp_init();
bool disk_hp_ready();
bool disk_hp_safe();
#endif
#if PAVONIS_PROBE
void disk_probe(void);
#endif
void disk_irq(u32 irq);
#ifdef PAVONIS_SHELL_BRIDGE
struct DiskReadStats { u32 commands, sectors, ready, sleeps, volumes, content, lengths[4]; };
extern DiskReadStats disk_reads[4];
bool disk_sample(u32 offset, u32 bytes, u32 mode, u32* report);
int disk_test(u32 mode, u32 duration);
#endif
u32 disk_read(int, u64, u32, u8 *);
u32 disk_write(int, u64, u32, const u8 *);
int disk_flush(int);
#ifdef __cplusplus
}
#endif
#endif
