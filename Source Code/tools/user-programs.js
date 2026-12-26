'use strict';

// One registry for compiler outputs and /boot. Fixtures are built for private boot image substitutions only.
const system = [
 ['conhost', 'user/console_host.cpp', 0],
 ['gsh', 'user/gsh.cpp', 0],
 ['gcmd', 'user/gcmd.cpp', 0],
];
const fixtures = [
 ['rootqa', 'tests/guest/root_qa.cpp', 0],
 ['shlaudit', 'tests/guest/shell_audit.cpp', 0],
 ['conaudit', 'tests/guest/console_audit.cpp', 0],
 ['outaudit', 'tests/guest/console_output.cpp', 0],
 ['schedload', 'tests/guest/scheduler_console.cpp', 0],
];
const bridge = [
 ['brokerqa', 'tests/guest/interactive_tests.cpp', 0],
 ['termtest', 'tests/guest/terminal_tests.cpp', 0],
 ['pipetest', 'tests/guest/pipe_tests.cpp', 0],
 ['fstest', 'tests/guest/file_tests.cpp', 0],
 ['heaptest', 'tests/guest/heap_probe.cpp', 0],
 ['reclaim', 'tests/guest/reclaim_probe.cpp', 0],
 ['clitest', 'tests/guest/cli_tests.cpp', 0],
 ['comptest', 'tests/guest/completion_tests.cpp', 0],
 ['poltest', 'tests/guest/policy_tests.cpp', 0],
 ['probe', 'tests/guest/probe.cpp', 0],
 ['fault', 'tests/guest/probe.cpp', 1],
 ['iofault', 'tests/guest/probe.cpp', 2],
 ['spin', 'tests/guest/probe.cpp', 3],
 ['udfault', 'tests/guest/probe.cpp', 4],
 ['nettest', 'tests/guest/nettest.cpp', 0],
 ['memv2', 'tests/guest/memory_v2_test.cpp', 0]
];
// Additional development programs: [basename, source relative to Source Code/, MODE].
const hello = ['hello', 'tests/guest/hello.cpp', 0];
const development = [hello];

function programs(shellBridge, extras = development) {
  const names = new Set(['entry', 'runtime', 'file-io-probe', 'nettest-netlib',
    'probe-scheduler', 'probe-event', 'probe-thread', 'probe-pid']);
  for (const [name] of [...system, ...fixtures, ...bridge, ...extras]) {
    // Bound the full filename to Process::name[32], including ".snx" and NUL.
    if (typeof name !== 'string' || !/^[a-z][a-z0-9_-]{0,26}$/.test(name) ||
        /^(con|prn|aux|nul|com[1-9]|lpt[1-9])$/.test(name) || names.has(name))
      throw Error('Invalid or duplicate SNX name: ' + name);
    names.add(name);
  }
  const images = shellBridge ? [...system, ...bridge, ...extras] : system;
  return {images, compile: [...system, ...fixtures, ...bridge, ...(shellBridge ? extras : [hello])]};
}
module.exports = {programs};
