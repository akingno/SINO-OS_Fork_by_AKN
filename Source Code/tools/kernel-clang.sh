#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
tar -xf -
mkdir out
cp flags.txt sources.txt out/
clang++ --version >out/version.txt
find src32 -type f -print0 | sort -z | xargs -0 sha256sum >out/inputs.sha256
for h in *.h; do
    if test -f "$h"; then sha256sum "$h" >>out/inputs.sha256; fi
done
mapfile -t args <flags.txt
while read -r src; do
    obj="out/${src//\//-}"
    clang++ "${args[@]}" -c "src32/$src.cpp" -o "$obj.o"
    # Some conditionally compiled units contain no code in this variant.
    # The stack checker must validate coverage against emitted functions.
    if ! test -s "$obj.su"; then
        # The COFF reader rejects any code section without a frame.
        echo "$src" >>out/no-code.txt
    fi
done <sources.txt
tar -C out -cf - .
