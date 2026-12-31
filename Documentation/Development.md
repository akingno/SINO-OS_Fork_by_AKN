# Build and run the development version

Install Node.js, tar, LLVM-MinGW (x86_64 UCRT) and QEMU for Windows. NASM 3.02 is included. In WSL Debian install clang, lld, llvm-19, nasm, tar and libc++-19-dev, libc++abi-19-dev, libclang-rt-19-dev, libunwind-19-dev. Both targets use freestanding Clang. Native Windows models use LLVM-MinGW clang++, libc++ and LLD.

From the repository root, open the development launcher or run:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1
```

This builds a boot disk image and opens a QEMU window at PavoShell. Save any pending guest changes and close the previous development VM before starting another run.

For [interactive Shell settings](../Source%20Code/docs/config-files.md), run `colors init` or `aliases init` in the guest, edit the matching file under `~/config/`, then run `colors reload` or `aliases reload`. Remote and automated sessions start with the built-in aliases.

| Command | Purpose |
| --- | --- |
| `.\dev.ps1 -BuildOnly` | Build an ordinary boot disk image without starting a VM |
| `.\dev.ps1 -VerifyOnly` | Run the eight process checks in a headless VM with a private disk |
| `.\test.ps1 -Command 'uptime'` | Send one command to a private ShellBridge VM |

The [product version](../Source%20Code/src32/product-version.h) appears in both build.json and boot-manifest.json. The ordinary build includes Getting Started.txt, Release Notes.md and LICENSE alongside the launcher. Keep the build ID and image SHA-256 when identifying a specific build. Several builds can share a product version.

## HP 6730b builds

Run these commands at the repository root in Windows PowerShell. Use the exact directory printed by the build.

~~~powershell
# Ordinary QEMU build, no COM1 diagnostics or remote service
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly
# Auto storage with diagnostic serial output
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -SerialLog -DebugLog
# USB recovery, BIOS memory root and no SSD driver
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -RamOnly -SerialLog -DebugLog
# HP development build, writable P2 and direct serial commands
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -HpWorkspace -SerialLog -DebugLog -Remote
~~~

See [acceptance evidence](HP-Acceptance.md) for image names, hashes and coverage. Use [the serial guide](Serial-Remote.md) to match the running build, open COM3, check the handshake and stop capture. Keep each build's symbols with its logs. Use the clean RamOnly image for recovery. Never write the entire USB image to the installed SSD. Follow the [preserve-data procedure](HP-SSD-Install.md).

## Build Output

The repository entry points keep shared intermediates in `Source Code/build32/` under the existing build lock. Use the directory printed by the command. Do not select the latest directory by timestamp. To initialize the layout or restore a missing cleanup guide, run `node "Source Code/tools/output.js" init` from the repository root. The [guide](../Source%20Code/tools/output-guide.md) is copied only when absent.

| Path under Build Output | Contents and retention |
| --- | --- |
| `dev/runs/<id>/` | Build, tests, logs, private disks, reports, and standalone app outputs. Remove an individual run only when inactive, unreferenced, and archived if needed. |
| `temp/<task>-<unique>/` | Disposable experiments, IDE exports and logs unrelated to a build. Remove finished tasks after saving evidence. |
| `dev/data-ext2.img`, `dev/backups/` | Persistent VM data and backups. Keep. |
| `dev/build.lock`, `dev/current-run.json` | Managed by the launcher. A stale record alone cannot establish whether a VM is active. |
| `hardware/<session>/` | Serial captures, installation evidence and recovery records. Keep separately from disposable runs. |
| `archive/<build-id>/` | Verified deployment artifacts and selected reports. Retain for diagnosis and recovery. |
| `release/<version>/` | Reserved for explicitly assembled releases and checksums. A local package build is still a run. |

Use `$work = node "Source Code/tools/output.js" temp audit` for a fresh task directory. Copy only the required source files, excluding the output tree. Leave legacy scripts, patches, IDE settings, backups and marked files in place until individually reviewed. No automatic deletion. Check running build/test processes, QEMU, capture sessions and references before removing anything.

### Preserve a hardware build

Use a completed `-BuildOnly -SerialLog` run with recorded checksums. Provide any required reports as paths relative to that run at the first save. The tool checks their build IDs and retains them under their original relative paths. Existing archives are verified and never replaced. Missing, conflicting or damaged files stop the operation. Keep the original run on failure.

```powershell
$id = 'hp-20261229-214256-896f3126'
node "Source Code/tools/archive-build.js" save "Build Output/dev/runs/$id" disk-boot-pApnDV/boot-rehearsal-report.json disk-boot-pMLyXI/boot-remote-report.json
if ($LASTEXITCODE) { throw 'Keep the original run' }
$build = node "Source Code/tools/archive-build.js" verify $id
if ($LASTEXITCODE) { throw 'Archive verification failed' }
```

Use the returned directory for `serial.ps1 -BuildDirectory` or `tools/decode-crash.js`. The saved build.json retains the original bootDisk path as provenance. Capture and update preparation use the image and symbols inside the archive. Archives exclude private VM disks, user data and unrelated reports. They do not replace disk backups or a new regression build.

## Tools and storage

Before starting an existing workspace, migrate any old SINO_EXT2_READONLY and SINO_EXT2_UUID settings to PAVONIS_EXT2_READONLY and PAVONIS_EXT2_UUID. The old variables no longer restrict writes or select a volume. Use PAVONIS_QEMU_DIR for a custom QEMU installation. See the [offline volume checklist](Stage-14.12-C.md).

- `PAVONIS_LLVM` selects the LLVM-MinGW bin directory. The default is `%USERPROFILE%\lib\llvm-mingw-20261215-ucrt-x86_64\bin`. Keep the full distribution together. Only host C++ tests invoke the Windows compiler.
- `PAVONIS_QEMU_DIR` points to the QEMU directory. The launcher also searches PATH and the standard Windows installation directory.
- `Build Output/dev/runs/<build-id>/` contains PAVONIS.img, source fingerprints, build metadata and any logs produced for that run.
- `Build Output/dev/data-ext2.img` is the persistent development disk. The release launcher uses its own `Data/data-ext2.img`.
- `Source Code/build32/` contains shared build intermediates. Use the root entry points to serialize builds in the checkout.

See [testing](<../Source Code/docs/testing.md>) for targeted checks and [Shell testing](Shell-Testing.md) for command results and timeouts. The boot image includes the project MIT license at `/boot/license.txt`. See [fork provenance](Licenses/Fork-Provenance.md) for the source license and NASM notice.
