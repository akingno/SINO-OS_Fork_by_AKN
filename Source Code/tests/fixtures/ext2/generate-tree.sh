# Sourced by generate.sh. Paths and names remain raw bytes (LC_ALL=C).
mount_image() { mount -t "$1" -o "${2:-loop}" "$file" "$work/mnt"; mounted=1; }
unmount_image() { umount "$work/mnt"; mounted=0; }
tree() {
  local root="$work/mnt" name deep target
  printf 'PAVO real ext2\n' > "$root/hello"
  ln "$root/hello" "$root/alias"; ln -s hello "$root/link"
  mkfifo "$root/fifo"; mknod "$root/device" c 1 3; mknod "$root/block-device" b 7 0
  chown 70000:80000 "$root/hello"; chmod 6751 "$root/hello"
  touch -m -d @1234567890 "$root/hello"
  mkdir "$root/indexed" "$root/empty-dir" "$root/compress-dir"
  : > "$root/empty"
  printf requested > "$root/compress-file"; chattr +c "$root/compress-file" "$root/compress-dir"
  printf -v name '%0255d' 1; printf long-name > "$root/$name"
  for i in 1 2 3; do printf -v name '%031d-%s' 0 "$i"; printf '%s' "$i" > "$root/$name"; done
  printf spaces > "$root/two  spaces"; printf utf8 > "$root/中文"; printf raw > "$root/"$'raw-\xff'
  deep="$root"
  for i in $(seq 1 40); do deep="$deep/d$i"; mkdir "$deep"; done
  printf deep > "$deep/leaf"
  printf -v target '%060d' 0; ln -s "$target" "$root/link60"
  printf -v target '%0900d' 0; ln -s "$target" "$root/link900"
  for i in $(seq 0 799); do printf -v name 'entry-%04d-abcdefghijklmnopqrstuvwxyz' "$i"; touch "$root/indexed/$name"; done
  perl -e 'print substr(join("", map {pack("V",$_)."Z"x508} 0..781),0,400000)' > "$root/continuous"
}
gap_directory() {
  local name
  mkdir "$work/mnt/gaps"
  for i in $(seq 0 1999); do printf -v name 'gap-%04d-abcdefghijklmnopqrstuvwxyz-abcdefghijklmnopqrstuvwxyz' "$i"; touch "$work/mnt/gaps/$name"; done
  find "$work/mnt/gaps" -type f ! -name 'gap-1998-*' ! -name 'gap-1999-*' -delete
}
manifest() {
  local name="$1" driver="${2:-ext2}"
  e2fsck -fn "$file" >> "$dest/$name-fsck.txt" 2>&1
  dumpe2fs -h "$file" > "$dest/$name-super.txt" 2>&1
  mount_image "$driver" loop,ro
  (cd "$work/mnt" && find . -printf '%y\0%i\0%n\0%U\0%G\0%m\0%s\0%b\0%T@\0%C@\0%P\0%l\0') > "$dest/$name-tree.nul"
  (cd "$work/mnt" && find . -type f ! -path './sparse' -exec sha256sum -z -- {} +) > "$dest/$name-hashes.nul"
  unmount_image
}
