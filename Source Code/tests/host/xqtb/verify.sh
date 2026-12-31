#!/usr/bin/env bash
set -euo pipefail
trap 'echo "ELF verification failed at line $LINENO: $BASH_COMMAND" >&2' ERR
# Link these fixtures without the SDK, compiler driver or project entry.
for fixture in minimal pure-bss linux; do
    case "$fixture" in
        minimal) define=-DMINIMAL ;;
        pure-bss) define=-DBSS ;;
        linux) define=-DLINUX ;;
    esac
    nasm -f elf32 "$define" tests/host/xqtb/minimal.asm -o fixture.o
    ld.lld -m elf_i386 -T user/platform/runtime/elf/linker.ld fixture.o -o "$fixture.elf"
done
"${host[@]}" tests/host/xqtb/format.cpp -o format
./format | tee out/verified.txt
cp minimal.elf out/independent.xqtb
cp pure-bss.elf out/pure-bss.xqtb
for file in out/*.xqtb; do
    llvm-readelf -W -l -n "$file" > segments
    awk '$1=="Pavonis" && $2=="0x00000004" { getline; if (/description data: 01 00 00 00 *$/) ok=1 } END{exit !ok}' segments
    awk '$1=="LOAD" {if ($NF!="0x1000") exit 1; ++n} END {if (!n) exit 1}' segments
done
llvm-objdump -d --print-imm-hex out/probe.xqtb > disassembly
awk '/subl.*\$0x1000, *%esp/{getline; if (/movl.*\$0x0, *\(%esp\)/) n++} END{exit(!n)}' disassembly
grep -q 'calll.*<pavonis_startup>' disassembly
grep -q 'jmp.*<pavonis_thread_start>' disassembly
echo segments >> out/verified.txt
for file in out/*.debug; do
    base=$(basename "$file" .debug)
    for ext in debug xqtb; do
        llvm-readelf -Ws "out/$base.$ext" | awk '$4=="FUNC" {print $2,$3,$8}' | sort > "$ext.functions"
    done
    grep -q ' user_start$' xqtb.functions
    grep -q ' pavonis_startup$' xqtb.functions
    cmp debug.functions xqtb.functions
    grep -Eq '^40000000 +40000000 +[[:xdigit:]]+ +1 +user_start$' "out/$base.map"
done
gdb -nx -batch -ex 'file out/hello.xqtb' -ex 'disassemble main' > out/gdb.txt
grep -q 'Dump of assembler code for function main' out/gdb.txt
for file in out/*.xqtb; do
    # Section offsets must lie past all file-backed load ranges.
    end=0
    while read -r offset size; do
        if ((offset+size>end)); then end=$((offset+size)); fi
    done < <(llvm-readelf -Wl "$file" | awk '$1=="LOAD"{print $2,$5}')
    for section in .symtab .strtab .shstrtab; do
        offset=$(llvm-readelf -WS "$file" | awk -v name="$section" '{for(i=1;i<=NF;i++) if($i==name)print $(i+3)}')
        [[ -n $offset ]] && ((16#$offset>=end)) || exit 1
    done
done
echo symbols >> out/verified.txt
