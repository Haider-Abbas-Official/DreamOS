![DreamOS · Security-oriented 32-bit x86 operating system](docs/project-banner.svg)

# DreamOS

DreamOS is a small, security-oriented operating system written in NASM assembly and freestanding C. Boot it in a virtual machine to try its command-line shell or see how it handles oversized input and invalid memory operations.

[**Download the bootable ISO**](https://github.com/Haider-Abbas-Official/DreamOS/releases/latest) · [Screenshots](#screenshots) · [Technology and source](#technology-and-source)

## Quick start

1. Download **dream.iso** from the [latest release](https://github.com/Haider-Abbas-Official/DreamOS/releases/latest).
2. In VMware Workstation, create a virtual machine that uses **BIOS** firmware. Attach the ISO as its virtual CD/DVD and power it on.
3. Choose **DreamOS** in GRUB. At the shell prompt, type `help` to see the commands.

To build and boot the kernel in QEMU, install GNU Make, NASM, the `i686-elf` toolchain, and QEMU. From `Source/`, run `make run`. On Windows, run the command from MSYS2 UCRT64.

## How booting works

![A BIOS virtual machine boots dream.iso, GRUB loads the kernel, and the DreamOS shell opens](docs/boot-workflow.svg)

## Features

- **Interactive shell** · Color prompts, keyboard editing, system information, and a RAM-only command log.
- **RAM file system** · Create folders and text files, edit their contents, and browse the directory tree.
- **Account roles** · Guest, user, administrator, and root sessions, with privileged access to the memory demos.
- **M1 Bounded Input** · Compare truncation and rejection using real buffers, byte values, and runtime addresses.
- **M2 Memory Lab** · Allocate, inspect, read, write, and free RAM blocks. The lab rejects double frees, invalid frees, and use-after-free. Run `autotest` to see all three checks.

## Screenshots

### Startup console

![DreamOS startup logo and guest shell prompt](docs/screenshots/startup.png)

### M1 Bounded Input

![DreamOS rejects seven input bytes and shows five zeroed buffer slots with real addresses](docs/screenshots/m1-bounded-input.png)

### M2 Memory Lab

![DreamOS Memory Lab shows three passing security checks](docs/screenshots/m2-memory-lab.png)

## Technology and source

The [Source/ folder](Source/) contains the kernel and its build and run files.

- `src/boot.asm` sets up the stack and starts the kernel. `src/keyboard.asm` reads keyboard bytes from the PS/2 controller.
- `src/kernel.c` implements the VGA console, shell, accounts, RAM file system, and memory labs.
- `linker.ld` lays out the 32-bit ELF kernel. GNU Make builds it with NASM and the `i686-elf` GCC and binutils toolchain. GRUB boots the ISO.

DreamOS is an educational project. Files and accounts reset when the virtual machine restarts. The root credential is compiled into the kernel for the classroom demo.

Created by [Haider Abbas](https://github.com/Haider-Abbas-Official).
