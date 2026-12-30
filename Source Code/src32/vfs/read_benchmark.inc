// ShellBridge, isolated ext2 fixture. Each command covers 2 MiB to bound
// channel latency. Only the read_at calls are timed, including device waits.
namespace {
u64 readClock() {
  u32 low, high;
  __asm__ volatile("xorl %%eax,%%eax; cpuid; rdtsc" : "=a"(low), "=d"(high) :: "ebx", "ecx", "memory");
  return ((u64)high << 32) | low;
}
}
// 0 and 1 retain the original sequential measurement and wire format.
enum class Scan : u32 { Sequential, Direct, Prefix, Scatter, Hotspot };
u32 measure_read(u32 chunk, u32 pattern, u32* report) {
  const Scan mode=static_cast<Scan>(pattern);
  const bool hot=mode==Scan::Hotspot;
  const char* name=hot ? "/home/user/hot.bin" : "/home/user/scan.bin";
  constexpr u32 span = 2 * 1024 * 1024;
  PathRef file;
  NodeStat st{};
  if (chunk >= 8 || resolve(ResolveMode::KernelAbsolute, nullptr, {name,(u32)strlen(name)}, file) != Status::Ok) {
    return __LINE__;
  }
  u8* buf = static_cast<u8*>(kmalloc(IoMax));
  if (!buf || stat(file.node, st) != Status::Ok || st.size != (hot ? PAGE_SIZE : 8 * span) || !task_cycles_per_tick || task_cycles_per_tick>~0u) {
    kfree(buf); release(file); return __LINE__;
  }
  if (mode==Scan::Direct) { benchmarkBypass = st.identity; }
  // The scan fixture occupies IDE slot 1. Exclude system-volume traffic.
  const auto startDisk = disk_reads[1];
  const auto before = snapshot();
  u64 elapsed = 0;
  u32 checksum = 2166136261u;
  u32 error = 0;
  const u32 request=hot ? PAGE_SIZE : mode==Scan::Prefix || mode==Scan::Scatter ? 512 : IoMax;
  const u32 count=hot || mode==Scan::Prefix ? 1 : mode==Scan::Scatter ? 64 : span/IoMax;
  for (u32 i=0;i<count;++i) {
    // An odd stride permutes 4096 pages without duplicates.
    const u32 offset=mode==Scan::Scatter ? ((i*1597+17)%4096)*PAGE_SIZE : chunk*span+i*request;
    const u64 start = readClock();
    const auto r = read_at(file.node,offset,buf,request);
    const u64 finish=readClock();
    if (finish<=start) { error=__LINE__; break; }
    elapsed+=finish-start;
    if (!transferred(r, request)) { error = __LINE__; break; }
    for (u32 i = 0; i < request; ++i) { checksum = (checksum ^ buf[i]) * 16777619u; }
  }
  benchmarkBypass = {};
  const auto after = snapshot();
  const auto pages = mm::cache::stats();
  report[0] = (u32)elapsed;
  report[1] = (u32)(elapsed >> 32);
  report[2] = (u32)task_cycles_per_tick;
  const auto endDisk = disk_reads[1];
  report[3] = endDisk.commands - startDisk.commands;
  report[4] = after.bytes - before.bytes;
  report[5] = after.hits - before.hits;
  report[6] = pages.low.resident + pages.high.resident;
  report[7] = pages.metadataPages;
  report[8] = checksum;
  report[9] = data_read_counts[0];
  report[10] = endDisk.sectors - startDisk.sectors;
  report[11] = endDisk.ready - startDisk.ready;
  report[12] = endDisk.sleeps - startDisk.sleeps;
  report[13] = endDisk.content - startDisk.content;
  report[14] = endDisk.volumes - startDisk.volumes - report[13];
  report[15] = after.blocks - before.blocks;
  for (u32 i = 0; i < 4; ++i) report[16+i] = endDisk.lengths[i] - startDisk.lengths[i];
  kfree(buf);
  release(file);
  return error;
}
