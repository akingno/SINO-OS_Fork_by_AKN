#!/usr/bin/env bash
set -euo pipefail
mkdir out/fixtures
fixture() {
    nasm -f elf32 "-D$2" tests/host/xqtb/minimal.asm -o fixture.o
    ld.lld -m elf_i386 -T user/platform/runtime/elf/linker.ld fixture.o -o "out/fixtures/elf-$1.xqtb"
}
fixture independent MINIMAL
fixture huge BSS
fixture linux LINUX
fixture data DATA=13
fixture large DATA=8388609
fixture text PROTECT=user_start
fixture ro PROTECT=constant
fixture crash TRAP
