# dismasmOS v1.4 — Release Notes

- **Version**: `1.4`
- **Build ID**: `VF001.04.0.2026`
- **Target Architecture**: `x86_64` Long Mode (64-Bit, Freestanding Ring 0 Microkernel)
- **Boot Artifact**: `dismasmOS.iso` (Hybrid GRUB2 Multiboot 1 ISO) / `dismasmOS.bin` (ELF64 Kernel)

---

## Release Highlights

### 1. `compasm` — Automatic Optimizing x86_64 Assembler, Linker & Program Runner
Traditional assembly toolchains require manually running an assembler (`.asm -> .o`) and a linker (`.o -> executable`). **`compasm`** automates the entire pipeline in a single command while optimizing generated x86_64 machine code as aggressively as possible:

- **End-to-End Automated Pipeline**: Parses Intel/NASM-style x86_64 assembly (`section .text/.data`, `global`, `equ`, `%define`, `db/dw/dd/dq`, `resb`, `times`, `$` expressions, labels, SIB & RIP-relative addressing), generates a structured in-memory **`DASO` (`.o`)** object (optionally saved to disk via `-k`), resolves all relocations into a 100% **Position-Independent Code (PIC) `DASX`** executable with an FNV-1a integrity checksum, and executes it cleanly via a dedicated stack-safe trampoline.
- **Multi-Pass Peephole & Branch Optimizer (`-O2` default, `-O0` to disable)**:
  - **Zero-idiom lowering**: `mov r64/r32, 0` -> `xor r32, r32` (flag-safe, saves up to 8 bytes)
  - **Immediate narrowing**: `mov r64, u32` -> 5-byte `mov r32, u32`; compact ALU `0x83 imm8`; short accumulator encodings
  - **Compare optimization**: `cmp r, 0` -> `test r, r` (100% flag-equivalent, shorter)
  - **Strength reduction**: `imul r, 2^k` -> `shl r, k`; `imul r, 1` removed; `imul r, 0` -> `xor r32, r32`
  - **Peephole & dead-code passes**: dead-store removal, `push r; pop r` elimination, `push rA; pop rB` -> `mov rB, rA`, consecutive `add`/`sub` immediate folding, redundant fallthrough `jmp` removal, unreachable code elimination after `jmp`/`ret`, `nop` stripping
  - **Fixed-point branch relaxation**: iteratively shrinks `jmp` / `jcc` from `rel32` (5–6 B) to `rel8` (2 B) until convergence
  - Verified up to **47%–65% code size reduction** on real x86_64 programs.
- **Native `int 0x80` / `syscall` Runtime ABI**:
  - `rax=1` (`SYS_WRITE`), `rax=2` (`SYS_PRINT_INT`), `rax=3` (`SYS_PRINT_HEX`), `rax=4` (`SYS_PUTCHAR`), `rax=5` (`SYS_SETCOLOR`), `rax=6` (`SYS_CLEAR`), `rax=7` (`SYS_GETCHAR`), `rax=8` (`SYS_RDTSC`), `rax=9` (`SYS_SLEEP`), `rax=60` (`SYS_EXIT`).
- **Direct Execution**: Run compiled programs immediately via `compasm <file.asm> -r`, `run <prog>`, or `./<prog>`. Executables are highlighted in bright green (`-rwxr-xr-x`) in `lsf -p`.

### 2. Overhauled `em` — Ultra-Lightweight Syntax & Error-Highlighting Editor
`em` has been rebuilt for daily assembly, scripting, and system administration while keeping zero heap overhead during rendering:

- **Token-Based Multi-Language Syntax Highlighting**:
  - **Assembly (`.asm`, `.s`, `.inc`)**: Mnemonics, registers, directives, labels, numbers, strings, comments.
  - **Python (`.py`, `.pyw`, shebang)**: Keywords, builtins, constants (`True`/`False`/`None`/`self`), decorators, strings, numbers, comments.
  - **Plain Text (`.txt`, `.log`, generic)**: Headings, bullets, quoted strings, paths, numbers, and status tags (`OK`/`NOTE`/`TIP`, `TODO`/`FIXME`, `ERROR`/`WARN`/`BUG`).
  - **System & Config Files (`.cfg`, `.conf`, `.ini`, `.sys`, `.map`, `.ld`, `fstab`, `os-release`, `hostname`, `aliases`, `/boot`, `/krnl`, `/etc`, `/shell`)**: Sections, keys, flags/booleans, paths, hex addresses, comments.
  - **Bash (`.sh`) & Markdown (`.md`)** token highlighting.
- **Colored Error-Line Highlighting**:
  - Real-time diagnostics via `compasm_check_buffer()` for ASM files and built-in syntax checkers for Python, system configs, and Bash.
  - Broken lines are highlighted across the full width with a **red background**, a yellow **`!`** marker in the line-number gutter, an `ERR:N` status badge, and an inline red diagnostic bar on row 24 showing the exact error message.
  - Opening a failed `.asm` file in `em` automatically jumps straight to the first error line.
- **User-Friendly Lightweight UX**:
  - Line-number gutter, smooth vertical & horizontal scrolling (`Arrows`, `Home`/`End`, `PgUp`/`PgDn`, PS/2 Mouse Scroll Wheel), smart auto-indentation on `Enter` (`+4` spaces after `:` in ASM/Python), `*` modified indicator with unsaved-changes quit guard (`;q` / `;q!`).
  - Integrated Left-Alt commands: `;s` (save), `;wsc`/`:wq` (save & exit), `;c`/`:build` (compile ASM in-place), `;r`/`:run` (compile & run ASM), `;e`/`-m` (next error), `;g <N>` (go to line), `;f <text>` (find), `;dd` (delete line), `;ft <mode>` (override syntax mode), `;h` (quick help modal).

### 3. `| wrk` — Real-Time Background Activity & Pipeline Tracer
Appending **`| wrk`** to any shell command activates live, step-numbered kernel instrumentation with per-step CPU cycle deltas (`rdtsc`):

- **`compasm <file.asm> [-r] | wrk`**: Streams every internal compiler phase in real time — VFS source read, heap allocation, IR parsing, symbol validation, `-O0` baseline measurement, every `-O2` optimization rule firing with source line number, fixed-point branch relaxation passes, `DASO` (`.o`) code emission, per-relocation linker patching (`REL8`/`REL32`/`RIP32`), FNV-1a checksum packaging, VFS write, and PIC execution.
- **Works Globally**: Compatible with every native command (`lsf`, `cat`, `calc`, `heap`, `echo > file`, `./prog`, `em`, etc.) as well as `&&` command chaining (`compasm hello.asm | wrk && ./hello | wrk`).

### 4. Storage, Persistent NTFS 3.1 & System Tooling
- **First-Boot NTFS 3.1 Auto-Formatting & Linux-Style UUID Persistence**: Automatically probes all 4 IDE/ATA slots, classifies drives as `VHD001..999`, `HD001..999`, or `SD001..999`, formats blank primary disks to NTFS 3.1 on first boot, and persistently mounts the UUID-bound volume at `/ntfs` across reboots and slot swaps (`blkid`, `ntfsinfo`, `ntfsformat`, `ntfsls`, `ntfscat`, `ntfswrite`, `ntfstouch`).
- **Interactive Manual Pager (`wdid`)**: Full-screen `man`-style documentation for all commands (including `wdid compasm`, `wdid em`, `wdid wrk`) with PS/2 IntelliMouse scroll wheel and keyboard navigation.
- **Live Bare-Metal Monitor (`pr`)**: Flicker-free direct VGA hardware telemetry displaying live CPU registers, CMOS RTC, `rdtsc`/PIT timing, ATA status, and raw PS/2 scancodes.
- **Expanded RAMFS Capacity**: Per-file payload limit doubled from `2048` to `4096` bytes (`FS_MAX_FILESIZE = 4096`), preloaded with starter workspace demos (`/home/hello.asm`, `/home/demo.py`, `/home/notes.txt`).

---

## Command Reference Summary

| Command / Operator | Usage | Description |
| :--- | :--- | :--- |
| `compasm` | `compasm <f.asm> [-r] [-o out] [-O0\|-O2] [-k] [-d] [-c]` | Automatic optimizing x86_64 assembler, linker & runner |
| `run` / `./<prog>` | `./hello` or `run hello` | Execute compiled PIC `DASX` binary |
| `em` | `em <file>` | Lightweight syntax- & error-highlighting full-screen editor |
| `\| wrk` | `<command> \| wrk` | Live background pipeline & kernel activity tracer |
| `&&` | `<cmd1> && <cmd2>` | Fail-fast sequential command chaining |
| `wdid` / `man` | `wdid [command]` | Full-screen interactive manual viewer |
| `asm` | `asm <hex\|mnemonic>` | Direct raw bytecode / instruction execution |
| `reg` / `dump` / `calc` | `reg`, `dump <addr> [len]`, `calc <expr>` | CPU register dump, hex/ASCII memory dump, calculator |
| `lsf` / `cd` / `makedir` | `lsf [-s] [-p] [dir]` | RAMFS/NTFS directory navigation & colored listings |
| `cat` / `echo` / `touch` / `rm` / `grep` / `changes` | Standard file utilities | File inspection, creation, redirection, search & audit log |
| `blkid` / `ntfs*` / `toc` | `blkid`, `ntfsinfo`, `ntfsformat`, `ntfsls` | Storage inspection, NTFS 3.1 formatting & persistent I/O |
| `pr` / `heap` / `MemRep` | `pr [live\|start\|kill]`, `heap [test]` | Hardware monitor, process control & memory diagnostics |
| `colr` / `lang` / `uname` / `clear` / `reboot` / `shutdown` | System & console utilities | 16-color VGA, DE/EN keymaps, power management |

---

## Quick Start in QEMU

### Build from Source (Linux / WSL)
```bash
make clean
make
make iso
```

### Boot in QEMU
```bash
# Standard RAMFS boot
qemu-system-x86_64 -cdrom dismasmOS.iso -m 256M

# With persistent NTFS virtual hard drive
qemu-system-x86_64 -cdrom dismasmOS.iso -m 256M -boot d \
  -drive file=ntfs_disk.img,format=raw,if=ide,index=0,media=disk
```

### Try the New Features Immediately After Boot
```text
# 1. Compile, optimize, link, and execute the bundled x86_64 ASM demo
compasm hello.asm -r

# 2. Watch every background optimization, relocation, and execution step live
compasm hello.asm -r | wrk

# 3. Run the compiled binary directly or inspect the generated .o & machine code
./hello
compasm hello.asm -k -d

# 4. Open ASM, Python, Plain Text, and System files in the upgraded 'em' editor
em hello.asm
em demo.py
em notes.txt
em /etc/fstab

# 5. Read the built-in manuals
wdid compasm
wdid em
wdid wrk
```

---

## Verification Summary
- Built cleanly with `gcc -m64 -ffreestanding -O2 -Wall -Wextra -nostdlib`, `as --64`, `nasm -f elf64`, `ld`, and `grub-mkrescue` (**0 warnings, 0 errors**).
- End-to-end verified in headless `qemu-system-x86_64` via VGA framebuffer memory inspection (`0xB8000`):
  - `compasm hello.asm -r` optimized `147 B -> 77 B` (`-47%`), executed `int 0x80` console output, and returned `RAX=55 (0x37)`.
  - `compasm opt.asm -r` exercised dead-store, constant-fold, `imul -> shl`, `push/pop`, `xor`, `test`, and short-branch passes (`69 B -> 24 B`, `-65%`) with exact result `RAX=68 (0x44)`.
  - `em` verified for ASM, Python, `.txt`, and system-file syntax highlighting plus red error-line highlighting, `!` gutter markers, and inline diagnostic banners.
  - `| wrk` verified live across `compasm`, `./hello`, `lsf`, `cat`, `calc`, and `&&` pipelines.
