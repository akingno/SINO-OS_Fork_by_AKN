PAVONIS CLI 0.14.12

Boot starts the text console and PavoShell automatically.
Type help for commands. Use pavofetch for system details. Input uses the US keyboard layout.
Arrow keys move the caret or recall history. Tab completes commands and paths.
Ctrl+C cancels the foreground command. Ctrl+Z suspends it. Ctrl+D ends input.
Use jobs, fg and bg to manage jobs. End a command with & to run it in the
background. Use | to connect up to eight commands. With active jobs, repeat
exit or Ctrl+D to confirm ending the session.
Exiting the Shell starts a fresh Shell session.

Start in /home/user (~). / is the root. /boot and /apps are read-only.
Successful Shell file changes save automatically
before the next prompt. A save failure means persistence is unconfirmed.
BIOS loads the system volume from PAVONIS.img.
The host launcher stores personal data in Data/data-ext2.img.
The VGA text display supports ASCII; UTF-8 file data remains supported.

This custom C++/assembly OS is not compatible with Windows, Linux or DOS programs.
Tools include NASM, Clang/LLD, LLVM-MinGW, Node.js and QEMU; firmware is SeaBIOS/VGA BIOS.
See /boot/license.txt and /boot/sources.txt for licensing and source information.
