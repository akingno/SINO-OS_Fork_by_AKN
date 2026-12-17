#ifndef SINO_VFS_TEST_FIXTURE_H
#define SINO_VFS_TEST_FIXTURE_H
// Private test-image layout; removed with the transition fixture in 10.2.
#define VFS_FIXTURE_HEADER_OFFSET 4096
#define VFS_FIXTURE_DATA_OFFSET 8192
#define VFS_FIXTURE_DATA_BYTES 512
#define VFS_FIXTURE_VERSION 1
#ifdef SINO_SHELL_BRIDGE
#include "../mm/maintenance.h"
namespace vfs::fixture {
enum class State : u32 { Disabled, Waiting, Cleaning, Done, Rejected };
struct Stats {
  u32 size, version, state;
  i32 selection;
  u32 scenario, device, pins, buffers, freed, rounds, failed_gets, read_bytes;
  u32 dispatch_start, dispatch_end, cleanup_error, cleanup_finished;
};
static_assert(sizeof(Stats) == 64, "private fixture observation");
void initialize();
bool hasWork(u32 now);
void service(mm::MaintenanceBudget&);
}
extern "C" vfs::fixture::Stats vfs_fixture_stats;
#endif
#endif
