# Build and run the development version

Install Node.js, GCC/GNU Binutils with i386 output, and QEMU for Windows. NASM 3.02 is included in the source tree.

From the repository root, open the development launcher or run:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1
```

This builds a boot disk image and opens a QEMU window at PavoShell. Save any pending guest changes and close the previous development VM before starting another run.

| Command | Purpose |
| --- | --- |
| `.\dev.ps1 -BuildOnly` | Build an ordinary boot disk image without starting a VM |
| `.\dev.ps1 -VerifyOnly` | Run the eight process checks in a headless VM with a private disk |
| `.\test.ps1 -Command 'uptime'` | Send one command to a private ShellBridge VM |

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

## Tools and storage

- `PAVONIS_TOOLCHAIN` points to the GCC/Binutils bin directory when the tools are outside PATH.
- `PAVONIS_QEMU_DIR` points to the QEMU directory. The launcher also searches PATH and the standard Windows installation directory.
- `Build Output/dev/runs/<build-id>/` contains PAVONIS.img, source fingerprints, build metadata and any logs produced for that run.
- `Build Output/dev/data-ext2.img` is the persistent development disk. The release launcher uses its own `Data/data-ext2.img`.
- `Source Code/build32/` contains shared build intermediates. Use the root entry points to serialize builds in the checkout.

See [testing](<../Source Code/docs/testing.md>) for targeted checks and [Shell testing](Shell-Testing.md) for command results and timeouts. The boot image includes the project MIT license at `/boot/license.txt`. See [fork provenance](Licenses/Fork-Provenance.md) for the source license and NASM notice.
