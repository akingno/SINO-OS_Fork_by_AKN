# ext2 system integration

Stable entry points use the default ext2 build. Pass an exact current ShellBridge build directory; preview each entry with --list. No candidate build flag or ext2qa image is used.

vm.js: 2 real pvsh/gcmd cases (also registered as shell-commands). linux.js: 1 offline fsck/full-byte check of that stopped VM. matrix.js: 8 admission cases; matrix.js readonly: 2 with an explicit read-only-policy build. faults.js memory/cleanup: 2 each; io.js: 2 actual device-prefix cases. recovery.js: 2 crash/recovery cases. host-check.js: 7 host preflight cases. lifecycle.js cold/performance: 2/3; performance is the optional 1280 MiB baseline, not a routine regression. review.js: 6; commit-failure.js: 1; test.js: 4 host startup cases.

Source/build identity, private disk mapping and exact reports are mandatory. Normal fsck checks reject both nonzero exit and '? no' output. Failure and repair cases preserve the original disk before repair. See tests/TESTING.md and docs/ext2-c-implementation.md.

The duplicate editor runner is retired; infrastructure owns the three editor/terminal models. The files suite owns fstest suite and its cold reboot checks; vm.js keeps wide-offset/root and real Shell coverage.
