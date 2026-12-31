# PAVONIS code and third-party sources

Pavonis OS is a downstream fork of [SkysoftStudio-Felix/SINO-OS](https://github.com/SkysoftStudio-Felix/SINO-OS) at commit `bf0cad19002adf8f8f6d8be3efce1c044b05e252`. The bootloader, kernel, drivers and user programs use the project [MIT license](LICENSE). The boot image includes it at `/boot/license.txt`.

| Area | Source |
| --- | --- |
| BIOS boot and image layout | `src32/boot.asm`, `src32/loader.asm`, `src32/boot-layout.h` |
| Kernel and memory management | `src32/kernel.cpp`, `src32/mm/`, `src32/task/` |
| Files and ext2 storage | `src32/fs/ext2/`, `src32/filesys.cpp`, `src32/vfs/` |
| Backend-independent VFS core | `src32/vfs/vfs.h`, `backend.h`, `authority.h`, `mount.cpp`, `node.cpp`, `path.cpp`, `observation.cpp`, `io.cpp`, `authority.cpp` |
| Text console and Shell | `src32/console.cpp`, `user/platform/services/conhost/console_host.cpp`, `user/shell/pvsh.cpp` |

## Contributions

Open issues and pull requests in the [AKN fork](https://github.com/akingno/SINO-OS_Fork_by_AKN).
Include the affected module, the commands you ran and the results. Follow the
[development guide](../AGENTS.md) for targeted tests. Upstream contributors are
welcome to use, modify and merge these changes under the MIT license.

## Third-party components

| Component | Role |
| --- | --- |
| NASM 3.02 | Bundled assembler under BSD-2-Clause. See its [license](tools/nasm-3.02/LICENSE). |
| QEMU and its SeaBIOS/VGA firmware | External emulator and firmware installed by the user. [QEMU](https://www.qemu.org/) |
| Clang/LLD, LLVM-MinGW, Node.js | External tools for compilation, image building, testing. |

## Protocol and architecture references

- [Intel architecture manuals](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html) cover protected mode, paging, interrupts and exceptions.
- [QEMU QMP documentation](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html) covers host control and VM inspection.

See [fork provenance](<../Documentation/Licenses/Fork-Provenance.md>) for copyright and distribution notices.
