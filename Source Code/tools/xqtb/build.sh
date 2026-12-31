#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
export PATH=/usr/lib/llvm-19/bin:$PATH
mkdir out
find . -path ./out -prune -o -type f -print0 | sort -z | xargs -0 sha256sum > out/inputs.sha256
for command in clang++ ld.lld nasm llvm-nm llvm-readelf llvm-objdump; do
    command -v "$command" || { echo "Missing XQTB tool $command on $PATH" >&2; exit 1; }
    "$command" --version | sed -n '1,3p'
done > out/versions.txt
flags=(--target=i386-unknown-none-elf -march=i386 -std=c++17 -Os -g -ffreestanding
       -nostdinc -Iuser/platform/runtime/elf -Iuser/platform/include -fno-builtin -fno-pic -fno-pie -fno-exceptions
       -fno-rtti -fno-threadsafe-statics -fno-stack-protector -fno-omit-frame-pointer
       -Xclang -fstack-clash-protection -mno-sse -mno-mmx -mstack-alignment=4
       -fdebug-compilation-dir=. -Werror -Wno-unknown-attributes)
printf '%s\n' "${flags[@]}" > out/flags.txt
host=(clang++ -std=c++17 -O2 -fuse-ld=lld -stdlib=libc++ -rtlib=compiler-rt -unwindlib=libunwind)
printf '%s\n' "${host[@]}" > out/host-flags.txt
"${host[@]}" tools/xqtb/check.cpp -o check
clang++ "${flags[@]}" -c user/platform/runtime/runtime.cpp -o runtime.o
if [[ $1 == remote ]]; then cp runtime.o out/; fi
link=(-m elf_i386 -T user/platform/runtime/elf/linker.ld --fatal-warnings)
while IFS=$'\t' read -ra row; do
    name=${row[0]}
    defines=()
    if [[ $1 == remote ]]; then defines+=(-DPAVONIS_REMOTE=1); fi
    if [[ $name == pvsh-bridge || ( ( $name == gcmd || $name == edit ) && $1 == bridge ) ]]; then defines+=(-DPAVONIS_SHELL_BRIDGE); fi
    objects=()
    for src in "${row[@]:1}"; do
        obj="$name.${#objects[@]}.o"
        clang++ "${flags[@]}" "${defines[@]}" -c "$src" -o "$obj"
        objects+=("$obj")
    done
    # Clang freestanding C++ uses the Itanium ABI even for main.
    main=$(llvm-nm -g --defined-only "${objects[@]}" | awk '$2=="T" && $3~/^(main|_Z4main(v|iPPc|iPPcS0_))$/ {print $3}')
    if [[ -z $main || $main == *$'\n'* ]]; then echo "$name: expected one main" >&2; exit 1; fi
    nasm -f elf32 -DAPP_MAIN="$main" user/platform/runtime/elf/entry.asm -o entry.o
    ld.lld "${link[@]}" entry.o runtime.o "${objects[@]}" -o "out/$name.debug"
    ld.lld "${link[@]}" --strip-debug -Map="out/$name.map" entry.o runtime.o "${objects[@]}" -o "out/$name.xqtb"
    ./check "out/$name.xqtb" > "out/$name.layout"
    llvm-readelf -W -h -l -S -n -s -r "out/$name.xqtb" > "out/$name.elf.txt"
    if grep -Eq ' (INIT_ARRAY|FINI_ARRAY|PREINIT_ARRAY|REL|RELA|DYNAMIC) | [.]([ct]tors|dtors|tdata|tbss) ' "out/$name.elf.txt"; then
        echo "$name: unsupported runtime initialization or relocation" >&2
        exit 1
    fi
    echo "ELF $name" >&2
done < plan.tsv
if [[ $1 == test ]]; then (source tests/host/xqtb/verify.sh); fi
if [[ $1 == bridge ]]; then bash tests/host/xqtb/fixtures.sh; fi
