#!/bin/bash
set -euo pipefail
export LC_ALL=C
scripts=$(cd "$(dirname "$0")" && pwd)
dest=$(realpath "${1:?output directory required}")
work=$(mktemp -d /root/pavonis-ext2-XXXXXX)
mounted=0
cleanup() { if [ "$mounted" = 1 ]; then umount "$work/mnt"; fi; rm -rf -- "$work"; }
trap cleanup EXIT
mkdir "$work/mnt"
source "$scripts/generate-tree.sh"
{ uname -r; mke2fs -V 2>&1; debugfs -V 2>&1; } > "$dest/generator-versions.txt"
for name in ext2-1024 ext2-2048 ext2-4096 rev0 plain; do
  file="$work/$name.img"; truncate -s 33M "$file"
  size=1024
  case "$name" in
    ext2-*) size=${name#ext2-}; mke2fs -q -F -t ext2 -b "$size" -g 1024 -I 256 -U 12345678-1234-5678-9abc-123456789abc "$file";;
    rev0) mke2fs -q -F -t ext2 -b 1024 -I 128 -O none "$file"; debugfs -w -R 'ssv rev_level 0' "$file" >/dev/null 2>&1;;
    plain) mke2fs -q -F -t ext2 -b 1024 -g 2048 -I 128 -O '^sparse_super,^filetype,^resize_inode,^dir_index' "$file";;
  esac
  mount_image ext2; tree
  if [[ "$name" == ext2-* ]]; then
    truncate -s $((5*1024*1024*1024+123)) "$work/mnt/sparse"; n=$((size/4))
    for off in 0 $((12*size-1)) $((12*size)) $(((12+n)*size-1)) $(((12+n)*size)) $(((12+n+n*n)*size-1)) $(((12+n+n*n)*size)) 4294967294 4294967298 5368709120; do
      printf EXT2 | dd of="$work/mnt/sparse" bs=1 seek="$off" conv=notrunc status=none
    done
  fi
  unmount_image
  set +e; e2fsck -fyD "$file" > "$dest/$name-fsck.txt" 2>&1; rc=$?; set -e
  if [ "$rc" -gt 1 ]; then exit "$rc"; fi
  mount_image ext2; gap_directory; unmount_image
  debugfs -R 'stat /indexed' "$file" > "$dest/$name-index.txt" 2>&1
  if [ "$name" = ext2-4096 ]; then
    { printf "continuous\n"; debugfs -R "blocks /continuous" "$file"; printf "indexed\n"; debugfs -R "blocks /indexed" "$file"; } > "$dest/$name-blocks.txt"
  fi
  manifest "$name"
  gzip -n -c "$file" > "$dest/$name.img.gz"
done
# Keep the existing reviewed samples; refresh only Linux manifests.
for name in attrs stride512; do
  file="$work/$name.img"; gzip -dc "$dest/$name.img.gz" > "$file"
  : > "$dest/$name-fsck.txt"
  manifest "$name" ext4
done
for name in ext3 ext4; do
  file="$work/$name.img"; truncate -s 16M "$file"; mke2fs -q -F -t "$name" "$file"
  : > "$dest/$name-fsck.txt"
  manifest "$name" "$name"
  gzip -n -c "$file" > "$dest/$name.img.gz"
done
file="$work/large.img"; truncate -s $((128*1024*1024*1024-4*1024*1024)) "$file"
mke2fs -q -F -t ext2 -b 4096 -N 32768 -U abcdef01-2345-6789-abcd-0123456789ab "$file"
mount_image ext2
for i in $(seq 1 1500); do mkdir "$work/mnt/far-$i"; done
last=$(find "$work/mnt" -mindepth 1 -maxdepth 1 -type d -printf '%i %f\n' | sort -n | tail -1 | cut -d' ' -f2-)
find "$work/mnt" -mindepth 1 -maxdepth 1 -type d ! -name "$last" -exec rmdir {} +
printf 'PAVO at the far end\n' > "$work/mnt/$last/tail"
unmount_image
debugfs -R "stat /$last/tail" "$file" > "$dest/large-tail.txt" 2>&1
 : > "$dest/large-fsck.txt"
manifest large
perl "$scripts/pack-segments.pl" "$file" | gzip -n > "$dest/large.segments.gz"
(cd "$dest" && sha256sum *.gz *-tree.nul *-hashes.nul *-blocks.txt > SHA256SUMS)
