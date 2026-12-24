# Position-Independent Agent

[![Language](https://img.shields.io/badge/language-C%2B%2B23-blue.svg)](https://isocpp.org/)
[![License](https://img.shields.io/badge/license-AGPL--3.0-green.svg)](LICENSE)
[![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20%7C%20macOS%20%7C%20FreeBSD%20%7C%20Solaris%20%7C%20UEFI%20%7C%20Android%20%7C%20iOS-lightgrey.svg)](#platform-implementations)
[![Architectures](https://img.shields.io/badge/architectures-x86__64%20%7C%20i386%20%7C%20aarch64%20%7C%20armv7a%20%7C%20riscv64%20%7C%20riscv32%20%7C%20mips64-orange.svg)](#available-presets)
[![Build System](https://img.shields.io/badge/build-CMake%203.20%2B-064F8C.svg)](https://cmake.org/)
[![Toolchain](https://img.shields.io/badge/toolchain-LLVM%2FClang%2022%2B-262D3A.svg)](https://llvm.org/)

### A Cross-Platform Remote Agent with Zero-Dependency, Position-Independent Code Generation

Compiles to fully position-independent, zero-dependency binaries that communicate over WebSocket. No libc, no standard library, no dynamic linking — every syscall, crypto primitive, and protocol is implemented from scratch.

---

## Table of Contents

- [Introduction](#introduction)
- [Features](#features)
- [Architecture](#architecture)
- [Documentation](#documentation)
- [Common Problems and Solutions](#common-problems-and-solutions)
- [Build System](#build-system)
- [Building](#building)
- [Platform Implementations](#platform-implementations)
- [Supported Commands](#supported-commands)
- [Use Cases](#use-cases)
- [Roadmap](#roadmap)
- [Disclaimer](#disclaimer)
- [Contributing](#contributing)
- [License](#license)

---

## Introduction

Shellcode is a self-contained sequence of machine instructions that executes from an arbitrary memory location without relying on DLLs, runtime initialization, or fixed stack layouts. These constraints traditionally restrict shellcode to hand-written assembly — precise but impractical at scale.

C and C++ offer better expressiveness, but standard compilation models depend on runtime libraries, import tables, relocation entries, and read-only data sections. These dependencies violate the core requirement — execution independent of any fixed memory layout or external support — and no universally effective workaround exists in conventional toolchains.

This project solves that: a full C++23 codebase that compiles to position-independent, zero-dependency shellcode through a custom LLVM pass and direct syscall interfaces across 8 platforms and 7 architectures.

---

## Features

- **Zero Dependencies** - No libc, no C++ standard library, no external libraries. Crypto (SHA-256, ChaCha20-Poly1305, ECC P-256), TLS 1.3, WebSocket, HTTP, DNS, and JPEG encoding are all implemented from scratch
- **Position-Independent** - A custom LLVM pass ([pic-transform](tools/pic-transform/)) eliminates `.data`/`.rodata`/`.bss` sections at compile time, producing binaries with only a `.text` section — fully relocatable as raw shellcode, executable in RX-only memory with no writable pages required
- **Cross-Platform** - 8 platforms (Windows, Linux, macOS, FreeBSD, Solaris, UEFI, Android, iOS) across 7 architectures (i386, x86_64, armv7a, aarch64, riscv32, riscv64, mips64) via direct syscalls
- **TLS 1.3 + WebSocket** - Encrypted command-and-control over `wss://` using ChaCha20-Poly1305 AEAD (RFC 8446, RFC 6455)
- **Binary Command Protocol** - 14 command types over WebSocket (identity rides the upgrade request as HTTP headers, there is no handshake command):
  - `GetDirectoryContent` - Directory listing with metadata, sent page by page when the directory is too big for one frame
  - `GetFileContent` - File read at offset (download, chunked)
  - `GetFileChunkHash` - SHA-256 hash of file chunk
  - `PutFileContent` - File write at offset (upload, chunked)
  - `CreateDirectory` / `DeleteDirectory` - Folder create; folder delete, empty-only or recursive
  - `DeleteFile` - File delete (a link as itself; a folder is refused)
  - `OpenShell` / `CloseShell` - Interactive shell session lifecycle (PTY on POSIX, `cmd.exe` on Windows)
  - `WriteShell` / `ReadShell` - Shell input/output by server-assigned `shellId`
  - `GetDisplays` - Display enumeration with geometry
  - `GetScreenshot` - JPEG-encoded screenshot capture with dirty-rectangle diffing
  - `Exit` - Graceful termination

### Tested Features

| Feature | Windows | macOS | Linux | Solaris | FreeBSD | UEFI | Android | iOS |
|---------|:-------:|:-----:|:-----:|:-------:|:-------:|:----:|:-------:|:---:|
| Desktop | :white_check_mark: | | :white_check_mark: | :white_check_mark: | | | | |
| File Manager | :white_check_mark: | :white_check_mark: | :white_check_mark: | :white_check_mark: | :white_check_mark: | | :white_check_mark: | |
| Shell | :white_check_mark: | :white_check_mark: | :white_check_mark: | | :white_check_mark: | | :white_check_mark: | |

## Building

### Prerequisites

- [Clang/LLVM](https://llvm.org/) 22+ (compiler, linker, and pic-transform pass)
- [CMake](https://cmake.org/) 3.20+
- [Ninja](https://ninja-build.org/) 1.10+

> **Windows users:** Build under WSL. See [CONTRIBUTING.md](CONTRIBUTING.md#toolchain-installation) for detailed setup instructions.



```bash
git clone https://github.com/nostdlib/Position-Independent-Agent.git
cd Position-Independent-Agent

# Build beacon (default): the deployed image, which logs nothing
cmake --preset windows-x86_64-release
cmake --build --preset windows-x86_64-release

# Build and run tests
cmake --preset linux-x86_64-debug -DBUILD_TESTS=ON
cmake --build --preset linux-x86_64-debug
./build/debug/linux/x86_64/cmake/output
```

### Logging and the Two Image Flavors

A release build carries no logging: nothing is written to the console of the process that hosts the image, and no log text is part of it. `ENABLE_LOGGING` is off by default, and a release build with `-DENABLE_LOGGING=ON` is refused at configure time unless `-DALLOW_RELEASE_LOGGING=ON` says the build wants exactly that. After the link, the map file is checked: it must name no `Logger` symbol (and must name one when the build is a logging build, which keeps the check honest). Debug build types log at every level; test images log their results.

| Flavor | Built with | Logs |
|---|---|---|
| release | `cmake --preset <target>-release` | nothing |
| debug | `-DENABLE_LOGGING=ON -DENABLE_DEBUG_LOGGING=ON -DALLOW_RELEASE_LOGGING=ON` on a release preset | every level, to the host's console — hand debugging only |

The log text is inlined into instructions by pic-transform, so it is not visible to a strings scan of the image either way.

### Releases

Two rolling pre-releases are published from `main` on every merge, with the same asset names — the tag is the flavor: **`release`** (the deployed image) and **`debug`** (the logging image). Tagged versions (`v*`) are stable releases of the deployed image. The Python loader downloads `release` by default (`--tag debug` for the logging image).

### Available Presets

| Platform | Architectures                                  | Build Types      |
|----------|------------------------------------------------|------------------|
| Windows  | i386, x86_64, armv7a, aarch64                  | debug, release   |
| Linux    | i386, x86_64, armv7a, aarch64, riscv32, riscv64, mips64 | debug, release |
| macOS    | x86_64, aarch64                                | debug, release   |
| UEFI     | x86_64, aarch64                                | debug, release   |
| Solaris  | i386, x86_64, aarch64                          | debug, release   |
| FreeBSD  | i386, x86_64, aarch64, riscv64                 | debug, release   |
| Android  | x86_64, armv7a, aarch64                        | debug, release   |
| iOS      | aarch64                                        | debug, release   |

Preset format: `<platform>-<arch>-<build_type>` (e.g., `linux-aarch64-debug`)

## Architecture

The project is built on a clean layered abstraction that separates concerns and enables multi-platform support:

```
+-------------------------------------------------------------+
|  BEACON (Agent Layer)                                       |
|  Command dispatcher, 14 command handlers, screen capture    |
+-------------------------------------------------------------+
|  LIB (Runtime Abstraction Layer)                            |
|  Cryptography, TLS 1.3, HTTP, DNS, WebSocket, JPEG encoder  |
+-------------------------------------------------------------+
|  PLATFORM (Platform Abstraction Layer)                      |
|  OS-specific: Windows PEB/NTAPI, Linux/macOS/BSD syscalls   |
+-------------------------------------------------------------+
|  CORE (Core Abstraction Layer)                              |
|  Platform-independent: Types, Memory, Strings, Algorithms   |
+-------------------------------------------------------------+
```

**CORE** provides platform-independent primitives: numeric types (`UINT64`, `INT64`, `double`), `Result<T,E>`, `Span<T>`, memory operations, string utilities, formatting, algorithms (DJB2 hashing, Base64, random number generation), and binary I/O.

**PLATFORM** handles OS and hardware specifics: Windows PEB walking, PE parsing, NTAPI-based operations; Linux/Android direct syscall interface without libc; macOS/iOS BSD syscall interface without libc (shared XNU kernel); FreeBSD BSD syscall interface; Solaris direct syscalls; UEFI boot/runtime services. Covers console I/O, file system, networking, memory allocation, screen capture, and process management.

**LIB** provides high-level libraries: cryptography (SHA-256/384/512, HMAC, ChaCha20-Poly1305, ECC P-256), TLS 1.3, HTTP client, DNS resolution, WebSocket, JPEG encoder, and the interactive shell wrapper.

**BEACON** is the agent layer: command dispatcher, 11 command handlers, and screen capture context. (The interactive shell itself lives in `lib/shell/`; the beacon wires it into the Open/Read/Write/Close shell commands.)

Upper layers depend on lower layers, never the reverse.

```
src/
├── core/        Layer 1 — Primitive types, Result<T,E>, Span<T>, strings, memory ops, math, base64, binary I/O
├── platform/    Layer 2 — OS abstraction: syscalls, allocator, console, file system, sockets, screen capture, processes
├── lib/         Layer 3 — Crypto (SHA-256, ChaCha20-Poly1305, ECC P-256), TLS 1.3, HTTP, DNS, WebSocket, JPEG encoder, interactive shell
└── beacon/      Layer 4 — Agent: command dispatcher, 11 command handlers, screen capture context
```

All system interaction is through direct syscalls (NT Native API on Windows, inline assembly on POSIX, Boot Services on UEFI). A custom LLVM pass ([pic-transform](tools/pic-transform/)) eliminates data sections at compile time, ensuring only a `.text` section in the final binary.

See [CONTRIBUTING.md](CONTRIBUTING.md) for the full project structure and source tree layout.

## Project Structure

```
├── CMakeLists.txt          # Build configuration (beacon + test modes)
├── CMakePresets.json        # Build presets for all platform/arch combinations
├── cmake/                   # Build system (toolchain, cross-compilation, PIC verification)
├── src/
│   ├── core/               # Platform-independent primitives
│   ├── platform/            # OS abstraction: syscalls, allocator, console, file system, sockets, screen, processes
│   ├── lib/                 # Crypto (SHA-2, ChaCha20, ECC), TLS 1.3, HTTP, DNS, WebSocket, JPEG encoder, interactive shell
│   ├── beacon/              # Agent: command dispatcher, screen capture
│   └── entry_point.cc       # Platform entry point
├── tests/                   # Test suite (30 test suites across all layers)
├── tools/
│   └── pic-transform/       # Custom LLVM pass for PIC enforcement
└── loaders/
    └── python/              # Cross-platform shellcode loader (Python)
```

---

## Documentation

Each document below explains the techniques and internals — how PEB walking traverses loader data structures, how indirect syscalls find gadgets in ntdll, how the LLVM pass eliminates data sections, and so on.

> **[Source Architecture Overview](src/README.md)** — Layer diagram, full documentation index, how position independence is achieved

### Core (Layer 1) — [src/core/](src/core/README.md)

Zero-dependency foundations. The [core documentation](src/core/README.md) covers build-unique DJB2 seeding via FNV-1a hashing of `__DATE__`, lookup-table-free Base64 encoding, UTF-8/UTF-16 conversion with surrogate pair handling, word-at-a-time optimized `memset`/`memcpy` implementations, the xorshift64 PRNG with hardware seed sources (`RDTSC`, `CNTVCT_EL0`, `RDTIME`), and the zero-cost `Result<T,E>` tagged union.

### Platform (Layer 2) — [src/platform/](src/platform/README.md)

OS abstraction layer with [full platform support matrix](src/platform/README.md). Each module has its own documentation:

- **[Console I/O](src/platform/console/README.md)** — Streaming UTF-16 to UTF-8 codepoint-by-codepoint conversion with 256-byte buffer amortization; Windows dual-path output (`ZwWriteFile` for narrow, `WriteConsoleW` for wide); UEFI `EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL`; ANSI-colored structured logging with compile-time elimination
- **[Filesystem](src/platform/fs/README.md)** — The 14-variant `struct stat` offset problem across platforms and architectures; Solaris's missing `d_type` field requiring per-entry `fstatat`; Windows drive enumeration via process device map bitmask; UEFI `NOINLINE` GUID construction to prevent `.rdata` constant folding; RISC-V QEMU `O_DIRECTORY` translation bug workaround
- **[Memory Allocation](src/platform/memory/README.md)** — The size-header trick (prepending `USIZE` to `mmap` allocations so `munmap` works without caller-supplied size); `mmap2` page-shift on 32-bit Linux; FreeBSD i386 inline assembly hack for 64-bit `off_t` stack parameter
- **[Screen Capture](src/platform/screen/README.md)** — Linux three-tier fallback chain (X11 protocol → DRM dumb buffers → fbdev); GPU-composited scanout detection via all-black buffer check; macOS `fork()`-based crash isolation for CoreGraphics on headless systems; Retina display scaling; Solaris `/dev/fb` framebuffer
- **[TCP Sockets](src/platform/socket/README.md)** — Windows AFD driver networking (bypassing Winsock via `\\Device\\Afd\\Endpoint` with IOCTL encoding `(DeviceType << 12) | (FunctionCode << 2) | Method`); Linux i386 `socketcall` multiplexer packing arguments into arrays; UEFI busy-poll pseudo-async with `Stall(1ms)` loops; BSD `sin_len` sockaddr divergence; per-platform `AF_INET6` values (10/23/26/28/30)
- **[System Utilities](src/platform/system/README.md)** — Four different PTY creation flows across POSIX platforms (Linux `TIOCSPTLCK`/`TIOCGPTN`, macOS `TIOCPTYGRANT`/`TIOCPTYGNAME`, FreeBSD `FIODGNAME`, Solaris STREAMS `I_STR` ioctls with device minor extraction); Windows PEB environment block walking with manual case-insensitive comparison; SMBIOS Type 1 UUID extraction via `NtQuerySystemInformation`

### Kernel Interfaces (Layer 2) — [src/platform/kernel/](src/platform/README.md)

Direct syscall dispatch for each operating system kernel:

- **[Windows NT](src/platform/kernel/windows/README.md)** — PEB-based module resolution, PE export parsing, indirect syscall dispatch. Five deep-dive documents:
  - [PEB Walking](src/platform/kernel/windows/PEB_WALKING.md) — TEB register access per architecture (`GS:[0x60]`, `FS:[0x30]`, `X18+0x60`, `R9+0x30`), `InMemoryOrderModuleList` traversal, `CONTAINING_RECORD` macro, DJB2 hash matching, fast/slow path resolution with `LdrLoadDll` fallback
  - [PE Parsing](src/platform/kernel/windows/PE_PARSING.md) — DOS header → NT headers → export directory three-array system, name-to-ordinal-to-RVA resolution, forwarded export handling with recursive module resolution
  - [Indirect Syscalls](src/platform/kernel/windows/INDIRECT_SYSCALLS.md) — SSN resolution by counting `Zw*` exports with lower RVA, ntdll stub scanning for `syscall;ret` gadget (`0F 05 C3`), i386 old/new stub format handling (Win11 WoW64), ARM64 `SVC+RET` pair discovery, ARM32 Thumb-2 `SVC #1` with interworking bit
  - [NTDLL Wrappers](src/platform/kernel/windows/NTDLL_WRAPPERS.md) — 23 `Zw*` syscall wrappers with dual-path dispatch (indirect syscall primary, direct call fallback), 5 `Rtl*` runtime library functions, NTSTATUS error conversion
  - [Win32 Wrappers](src/platform/kernel/windows/WIN32_WRAPPERS.md) — Kernel32 process creation with pipe plumbing, User32 display enumeration, GDI32 screen capture pipeline, dynamic resolution via `ResolveExportAddress`
- **[Linux](src/platform/kernel/linux/README.md)** — 7 architectures with per-architecture syscall tables; MIPS64 `$a3` error flag with mandatory branch delay slot `nop`; i386 EBP frame pointer save/restore for 6-argument syscalls; `"rm"` constraint workaround at `-O0`; `NOINLINE` for LTO miscompilation prevention
- **[FreeBSD](src/platform/kernel/freebsd/README.md)** — BSD carry-flag error handling (`jnc/neg` pattern); RDX clobbering by `rval[1]` requiring `"+r"` output constraint; RISC-V T0 dual-purpose register (syscall number AND error indicator) with early-clobber `&` constraints; i386 stack-based argument passing with dummy return address
- **[macOS/XNU](src/platform/kernel/macos/README.md)** — `svc #0x80` (not `#0`) with syscall number in `X16` (not `X8`); class 2 prefix (`0x2000000`); Mach traps with negative syscall numbers; custom 7-argument `mach_msg` assembly; dyld framework resolution via Mach IPC `TASK_DYLD_INFO` → Mach-O symbol table parsing → ASLR slide calculation
- **[Solaris](src/platform/kernel/solaris/README.md)** — `int $0x91` SVR4 trap gate; multiplexed `forksys`/`pgrpsys` syscalls; `SOCK_STREAM`/`SOCK_DGRAM` swapped values; `AT_FDCWD = 0xffd19553`; `getdents` SIGSYS on 64-bit (must use 32-bit variant); legacy syscall removal in Solaris 11.4
- **[UEFI](src/platform/kernel/uefi/README.md)** — Protocol function tables instead of syscalls; `WRMSR` to `IA32_GS_BASE` MSR for context storage (can't use `WRGSBASE` — firmware may not set `CR4.FSGSBASE`); `NOINLINE` GUID construction; Microsoft x64 ABI on x86_64; busy-poll pseudo-async networking; 11-step network initialization sequence
- **[iOS](src/platform/kernel/ios/README.md)** — Same XNU kernel as macOS, re-exports all definitions
- **[Android](src/platform/kernel/android/README.md)** — Same Linux kernel, documents SELinux/Seccomp-BPF behavioral differences
- **[NetBSD](src/platform/kernel/netbsd/README.md)** — Not yet implemented, requirements documented

### Libraries (Layer 3) — [src/lib/](src/lib/README.md)

The [library documentation](src/lib/README.md) covers traits-based SHA-2 template design (single `SHABase<Traits>` for SHA-256 and SHA-384); fully branchless ChaCha20-Poly1305 with 26-bit limb Poly1305 accumulator; constant-time ECC Montgomery ladder with Jacobian coordinates and curve-specific fast reduction for NIST primes; complete TLS 1.3 handshake with HKDF key schedule; DNS-over-HTTPS over the TLS client; WebSocket RFC 6455 with client masking and continuation frame reassembly; and Arai-Agui-Nakajima fast DCT for JPEG encoding with streaming callback output.

### Beacon (Layer 4) — [src/beacon/](src/beacon/README.md)

The [beacon documentation](src/beacon/README.md) covers the full connection pipeline (baked edge addresses, then the resolver → TCP → TLS 1.3 → HTTP upgrade → WebSocket), command dispatch via function pointer table, per-platform entry point initialization (`force_align_arg_pointer` on x86_64 POSIX, UEFI watchdog disable, context register storage), and streaming JPEG screenshots over WebSocket.

### Tools

- **[PIC Transform](tools/pic-transform/README.md)** — Custom LLVM Module pass that converts string literals into stack `alloca` + word-packed immediate stores with register barriers (`asm("": "+r"(val))`) to defeat optimizer re-coalescing; floating-point constants into integer bitcasts; function pointers into PC-relative assembly
- **[Python Loader](loaders/python/README.md)** — Cross-platform shellcode loader for testing

---

## Common Problems and Solutions

Fundamental challenges when compiling C/C++ to position-independent shellcode, and how this project solves each one.

### Problem 1: String Literals in .rdata and Relocation Dependencies

String literals land in `.rdata` with loader-handled relocations that don't exist in a loaderless execution environment.

<details>
<summary>Traditional approaches and why they fail</summary>

**Option 1: Custom shellcode loader.** Requires saving the `.reloc` section in shellcode and implementing relocation logic - not straightforward.

**Option 2: Stack-based strings.** Represent strings as character arrays on the stack:

```cpp
char path[] = {'e', 'x', 'a', 'm', 'p', 'l', 'e', '.', 'e', 'x', 'e', '\0'};
```

**Option 3: Manual runtime relocation.** Merge `.rdata` into `.text` via `/MERGE:.rdata=.text`, then fix up absolute addresses at runtime using pattern scanning:

```cpp
PCHAR currentAddress = GetInstructionAddress();
PCHAR startAddress = ReversePatternSearch(currentAddress, (PCHAR)&functionPrologue, sizeof(functionPrologue));
CHAR *relocatedString = string + (SSIZE)startAddress;
```

**Why they fail:** Modern compilers recognize stack string patterns and consolidate character assignments into a `memcpy` from `.rdata`, reintroducing the dependency. Manual relocation is fragile, inflates binary size, and depends on compiler-specific behavior.
</details>

**Solution: Automatic Data Section Elimination via LLVM Pass**

The [pic-transform](tools/pic-transform) LLVM pass automatically eliminates all `.rdata`/`.rodata`/`.data`/`.bss` sections during compilation, converting global constants into stack-local immediate stores.

Standard C++:

```cpp
const char *msg = "Hello, World!"; // Normal string literal - no special syntax needed
```

Becomes packed 64-bit immediate stores in `.text`:
```asm
movabsq $0x57202C6F6C6C6548, (%rsp)   ; "Hello, W" packed into a single immediate
movabsq $0x00000021646C726F, 8(%rsp)   ; "orld!\0"
```

The same applies to constant arrays and floating-point constants - no special macros or suffixes required.

### Problem 2: Floating-Point Constants

Floating-point constants are emitted into `.rdata` constant pools, inaccessible without a loader. Manual IEEE-754 hex casting works but inflates code size.

**Solution:** The pic-transform pass converts float/double literals into integer immediates automatically:

```cpp
double pi = 3.14159; // Normal literal - transformed automatically
```

```asm
movabsq $0x400921f9f01b866e, %rax ; Pi as 64-bit immediate
```

### Problem 3: Function Pointers

Function pointer addresses are resolved by the loader. Without it, indirect calls reference invalid addresses.

**Solution:** The pic-transform pass detects function pointer values (callbacks, stored function references) and replaces them with PC-relative inline assembly, eliminating relocation dependencies.

### Problem 4: CRT and Runtime Dependencies

Standard programs depend on the CRT for initialization, memory management, and helper functions.

**Solution:** Custom implementations of `memset`/`memcpy`/`memmove`, string operations, formatted output, and `operator new`/`delete`. A custom entry point eliminates loader-managed startup. On Windows, the PEB is traversed to locate modules and PE export tables are parsed via DJB2 hash-based lookup — no import tables, no `GetProcAddress`.

---

## Build System

### Build Pipeline

A multi-stage pipeline guarantees position-independence:

**1. LLVM Pass (pic-transform):** The [pic-transform](tools/pic-transform) tool transforms LLVM bitcode to eliminate all data sections — global constants, string literals, and floating-point values become stack-local immediate stores. Built from in-tree source if LLVM dev files are available, or downloaded from GitHub releases as a fallback.

**2. Critical Compiler Flags:**

```bash
-fno-jump-tables      # Prevents switch statement jump tables in .rdata
-fno-exceptions       # No exception handling tables
-fno-rtti             # No runtime type information
-nostdlib             # No standard C/C++ libraries
-fno-builtin          # Disable compiler built-in functions
-ffunction-sections   # Each function in own section (dead code elimination)
-fdata-sections       # Each data item in own section (garbage collection)
```

`-fno-jump-tables` is critical — without it, `switch` statements generate jump tables in `.rdata`, breaking position-independence.

**3. Post-Build Verification:** The build system verifies the final binary contains no data sections (`.rdata`, `.rodata`, `.data`, `.bss`, `.got`, `.plt`) via `cmake/scripts/VerifyPICMode.cmake`.

> **Debug builds:** `-O0`/`-Og` do not pass PIC verification — the compiler preserves data sections that higher optimization levels eliminate. Debug presets work for local development with standard tooling but produce non-PIC binaries. Verification is automatically skipped for debug builds.

### Prerequisites

- [Clang/LLVM](https://llvm.org/) 22+ (compiler, linker, and pic-transform pass)
- [CMake](https://cmake.org/) 3.20+
- [Ninja](https://ninja-build.org/) 1.10+

> **Windows users:** Build under WSL. See [CONTRIBUTING.md](CONTRIBUTING.md#toolchain-installation) for detailed setup instructions.

---

## Platform Implementations

### Runtime Architecture

All OS interaction is through **direct system calls or native kernel APIs** — no libc, glibc, MSVCRT, or other runtime layers. System interfaces are resolved at runtime via **DJB2 hash-based symbol resolution**, avoiding static import tables entirely.

### Capabilities
- **File system:** File creation, reading, writing, deletion; directory operations; path management
- **Console output:** Printf-style output implemented natively within the runtime
- **Cryptography:** SHA-256/384/512, HMAC, ChaCha20-Poly1305, ECC P-256, Base64
- **Networking:** DNS resolution, HTTP client, WebSocket, TLS 1.3 with certificate verification
- **Screen capture:** Display enumeration, JPEG-encoded screenshot capture with dirty-rectangle diffing
- **Shell:** Interactive shell sessions (PTY on POSIX, `cmd.exe` on Windows)

### Platform-Specific Kernel Interfaces

| Platform | Interface | Notes |
|----------|-----------|-------|
| **Windows** | NT Native API (indirect syscalls) | PEB walking, PE export parsing |
| **Linux** | Direct syscalls (7 architectures) | Per-arch syscall tables, no libc |
| **macOS/iOS** | BSD syscalls (XNU kernel) | Class 2 prefix, Mach traps |
| **FreeBSD** | Direct BSD syscalls | Carry-flag error model |
| **Solaris** | Direct SVR4 syscalls | `int $0x91`, multiplexed calls |
| **Android** | Linux kernel syscalls | No Bionic, SELinux constraints |
| **UEFI** | Boot/Runtime Services | Protocol function tables, ring 0 |

---

## Supported Commands

All commands use a binary protocol over WebSocket. Each message starts with a `UINT8` command type byte, then a `UINT32` correlation id (little-endian), then the command-specific payload. Every response begins with a `UINT32` status code (`0` = success, non-zero = error) followed by the echoed correlation id.

### Identity (no command — WebSocket upgrade headers)

There is no handshake command. Build metadata and system identification travel on the upgrade request as `X-Agent-*` headers (built in `main.cc BuildIdentityHeaders`), ending in the 64-bit capability mask so the C2 can determine which feature categories this beacon supports.

`SystemInfo` layout (packed):

`SystemInfo` layout (packed):

| Field           | Type         | Description                                                         |
|-----------------|--------------|---------------------------------------------------------------------|
| `MachineUUID`   | `UUID` (16B) | Hardware/OS-level unique identifier                                 |
| `Hostname`      | `CHAR[256]`  | Machine hostname (from env or `/etc/hostname`)                      |
| `Username`      | `CHAR[256]`  | Current user name (env, `getuid()`+`/etc/passwd`, or numeric uid)    |
| `Architecture`  | `CHAR[32]`   | Host CPU architecture, OS-provided name verbatim (`x86_64`, `arm64`, `amd64`, ...) — runtime-detected (compile-time fallback); reports the real host under WOW64/emulation; iOS/UEFI and detection failures use the compile-time target |
| `AgentPlatform` | `CHAR[32]`   | OS target (`windows`, `linux`, `macos`, etc.) — compile-time        |
| `OSVersion`     | `CHAR[128]`  | Runtime OS version (`Windows 10.0 Build 19045`, `Linux 6.1.0`)     |


`AgentBuildInfo` is **gone** — build metadata (ApiVersion, AgentNameId, CommitHash, BuildNumber) now travels on the WebSocket upgrade as identity HTTP headers (built in `main.cc BuildIdentityHeaders`; there is no bitness header — the process arch carries the full width, `x86_64`/`aarch64` both being 64-bit). The `SystemInfo` fields above feed those headers too.

`CapabilityMask` layout (packed, 8 bytes = 64 bits, LSB-first per byte):

| Field  | Type        | Description                                                                                                                       |
|--------|-------------|-----------------------------------------------------------------------------------------------------------------------------------|
| `Bits` | `UINT8[8]` | Bit `i` set ⟺ feature category `i` is supported. Read bit `i` as `(Bits[i/8] >> (i%8)) & 1`. Bits `CapabilityBitCount`–63 are reserved (0). |

Category bit assignments:

| Bit   | Category          | Commands owned                                                  |
|-------|-------------------|-----------------------------------------------------------------|
| 0     | Shell             | `OpenShell`, `CloseShell`, `ReadShell`, `WriteShell`            |
| 1     | FileSystem        | `GetDirectoryContent`, `GetFileContent`, `GetFileChunkHash`, `PutFileContent`, `CreateDirectory`, `DeleteDirectory`, `DeleteFile` |
| 2     | Display           | `GetDisplays`, `GetScreenshot`                                  |
| 3, 4  | other breeds      | `UpgradeNetFramework`, `UpgradeNative` — not this agent's; the codes are reserved in the shared table and stay 0 here |
| —     | (core)            | `Exit` — mandatory, always available, not advertised            |
| 5–63  | reserved          | 0                                                               |

Which feature categories are supported is fixed at **compile time** by the `SUPPORT_<CATEGORY>` macros (default `1`; override to `0` per build/platform to compile a whole category out — its commands are then neither registered in the dispatch table nor advertised in this mask).

### `GetDirectoryContent` (0x05)

Lists all entries in a directory (excluding `.` and `..`). An empty path enumerates drive roots on Windows (plus portable-device pseudo-roots, below); POSIX platforms list `/` (plus GVFS/udisks portable mounts on Linux), and UEFI lists the EFI volume root. A directory too big for one frame is sent **page by page** (below).

- **Request**: `CHAR16[] directoryPath` (null-terminated UTF-16LE string; paths longer than 2047 UTF-16 units are rejected with `Fs_PathTooLong`) + `UINT8 block` + its values, little-endian:

  | Block | Then | Meaning |
  |--------|------|---------|
  | `1`    | `UINT32 maxEntries` | **OPEN** — start a listing; the reply is its first page, or the whole directory when it ended inside that page |
  | `2`    | `UINT64 cursor`    | **NEXT** — the next page of an open listing |
  | `3`    | `UINT64 cursor`    | **CLOSE** — release a listing before its end; the reply is `UINT32 status` alone |

  A request without a block, with too few bytes for the one it names, or with a tag nothing knows, is malformed and answers `66` (`Command_Invalid`).

- **Response**, the whole directory (it ended inside the OPEN's own page): `UINT32 status` + `UINT32 entryCount` + `UINT32 formatWord (= 3)` + `entry[entryCount]` — compact variable-length entries (~26 bytes typical; the old fixed 553-byte layout is gone, and the C2 refuses it). The format word rides the frame IN-BAND (`X-Api-Version` stays 1): the C2 reads the u32 at offset 8 of the listing body (offset 12 of the raw reply — the [status][corrId] envelope prefix precedes it) and accepts `3` (the whole directory) or `4` (one page) — emit it verbatim.
- **Response**, one page: `UINT32 status` + `UINT32 entryCount` + `UINT32 formatWord (= 4)` + `UINT64 cursor` + `UINT32 flags` + `entry[entryCount]`. `flags` bit 0 says more entries follow; `cursor` names the listing on the NEXT.

**Paging.** `maxEntries` is clamped to 1..65536 (the C2 asks for 16384). A page stops at that entry count, at 1 MiB of entries, or after 5 seconds of reading — whichever comes first *after at least one entry*, so a slow phone (one COM round trip per object) never outruns the reply and a listing always advances. The agent keeps at most **4 listings open** — a directory handle left open would keep a removable volume from ejecting — and closes one when it ends, on CLOSE, on any read error, when a fifth listing needs its slot (the one read longest ago goes), and whenever the WebSocket session ends. There is no idle timer: the C2 sends CLOSE for every listing it stops reading. A NEXT for a cursor the agent no longer holds answers `66`. A page cut exactly at its entry limit cannot know the directory ended: a listing that fills its last page is ended by one more, empty, page. `paged_listing.h` writes the pages and `listing_cursors.h` holds the open listings (`src/platform/fs/`).

**Error responses carry a detail tail.** Any filesystem command that fails responds with `UINT32 status (=1)` + `UINT32 errorCode` (8 bytes), where `errorCode` is a **platform-independent `ErrorCodes` value** — the beacon classifies its own OS error (errno / NTSTATUS / EFI status) at the failure site into a stable cause code, so consumers never need per-OS code tables: `67` = access denied (`Fs_AccessDenied`), `68` = path not found (`Fs_PathNotFound`), `69` = device/volume removed (`Fs_DeviceGone`), `88` = directory not empty (`Fs_DirectoryNotEmpty`), `89` = the path is a directory (`Fs_IsDirectory`, a file delete aimed at a folder), plus the existing failure-site codes (e.g. `59` = path too long, `66` = malformed command, `50` = open failed) when no more specific cause applies. Success responses are unchanged; older C2 parsers stop at the status word and ignore the tail. A listing that fails mid-iteration (volume removed, access revoked) is returned as an error, never as a truncated success.

`entry` layout (variable length, no padding — built by `WireListing` in `src/platform/fs/wire_listing.h`):

| Field        | Size     | Encoding                                                                  |
|--------------|----------|---------------------------------------------------------------------------|
| `attrs`      | 1        | bit0 `IsDirectory` · bit1 `IsDrive` · bit2 `IsHidden` · bit3 `IsSystem` · bit4 `IsReadOnly` · bit5 `IsLink` (non-drive entries: a symlink / junction / reparse point) · bits5-7 drive `Type` (drive entries only) |
| `size`       | 1..10    | LEB128 varint `UINT64` — all entries (directories too)                    |
| `ctime`      | 4        | `UINT32 LE` unix-epoch seconds (0 = unknown)                              |
| `mtime`      | 4        | `UINT32 LE` unix-epoch seconds (0 = unknown)                              |
| `volumeSerial` | 4      | `UINT32 LE` — present ONLY when `IsDrive`; `0` = unavailable              |
| `nameLen`    | 2        | `UINT16 LE` — byte length of the name bytes below (the variable-length tail; every fixed-shape field precedes it) |
| `name`       | 0..1020  | WTF-8: UTF-8 plus 3-byte sequences for lone surrogates (see below). Platform-dependent ceiling: ≤765 B on 16-bit-WCHAR platforms (Windows/UEFI), ≤1020 B on 32-bit-WCHAR platforms (POSIX — astral single units) |

Names carry the same semantics as before: drive roots are `"X:\"` (Windows) or a portable-device pseudo-root/absolute mount path (see below); when `IsDrive`, the type bits carry the Win32 drive type (2=Removable, 3=Fixed, 4=Remote, 5=CD-ROM, 6=RAM disk); on any other entry bit 5 says the entry is a symbolic link or junction (a link to a directory still sets `IsDirectory` — the C2 must not follow it into a folder delete). Timestamps are unix-epoch seconds — Windows/WPD convert their FILETIMEs, POSIX passes `st_mtime` through (the old format shipped raw FILETIMEs, which mis-scaled POSIX dates C2-side), UEFI sends 0. Post-2106 timestamps saturate at `0xFFFFFFFF`, pre-1970 clamps to 0. `IsReadOnly` is functional in the C2: read-only files are never transferred (fill it from `FILE_ATTRIBUTE_READONLY` / `(st_mode & 0222) == 0` / `EFI_FILE_READ_ONLY`).

The volume serial is the value `vol X:` reports (`FileFsVolumeInformation.VolumeSerialNumber` on Windows). It is stable across drive-letter changes when a removable drive is replugged, so the C2 can recognize a previously scanned drive by comparing serials. `0` means unknown — the drive is still listed. Remote drives (`DRIVE_REMOTE`) skip the query so an unreachable share cannot stall the listing; unknown-type and local drives are still queried.

**Names are WTF-8** (`UTF16::ToWTF8` in `src/core/encoding/utf16.h`): standard UTF-8, except any UNPAIRED surrogate (U+D800..U+DFFF) is encoded as its own 3-byte sequence instead of being dropped — so arbitrary NTFS UTF-16 names round-trip byte-exactly, and **filenames that are not valid UTF-8** (POSIX agents) survive too: each undecodable byte (0x80–0xFF) is mapped by `StringUtils::Utf8ToWideLossless` to the lone low surrogate `U+DC00 + byte` (U+DC80..U+DCFF), which the wire then carries as its 3-byte sequence; the C2 decodes it back to the lone surrogate, and the mapping is reversed exactly when the path is handed back to the OS. C# strings hold lone surrogates, so the C2 round-trips such names transparently.

**Portable devices (MTP phones/cameras)** appear in the root listing as additional drive-shaped entries, browsable/readable through `GetDirectoryContent`/`GetFileContent`/`GetFileChunkHash` with no protocol change:

- **Windows** — `Name` is the pseudo-root `::mtp-<16 lowercase hex>[-<friendly name>]`. The hex token is a hash of the device's PnP id and is the only parsed part (the friendly name is display-only); `VolumeSerial` carries the same token and `Type` is `2` (removable). Subpaths are addressed as `::mtp-<token>\<object path>`. These paths are served by the WPD COM layer (`src/platform/fs/windows/wpd.cc`) and are **read-only**: write-mode opens fail (`0x80070005` → `Fs_AccessDenied`), a vanished/disconnected device classifies as `Fs_DeviceGone` (`0x80070651`/`0x8007048F`/`0x80070037`), and a missing object as `Fs_PathNotFound`. Names containing `\` or `/` render but are not addressable; duplicate names resolve to the first match.
- **Linux** — GVFS device mounts (`/run/user/<uid>/gvfs/mtp:*, gphoto2:*`) and udisks media mounts (`/media/<user>/<label>/`) are appended after the real `/` entries as drive-shaped entries whose `Name` is the real absolute path with a trailing `/` (e.g. `/run/user/1000/gvfs/mtp:host=.../`), so they browse like any other directory.
- **Other platforms** — unchanged (no portable-device roots are collected).

When no portable device is present, the root listing is byte-for-byte what it was before (the WPD device phase degrades to a log line, never an error).

### `GetFileContent` (0x06)

Reads file content at a specified offset.

- **Request**: `UINT64 readCount` + `UINT64 offset` + `CHAR16[] filePath` (readCount is clamped to 16 MiB — a heap guard; reads may always return fewer bytes than requested)
- **Response**: `UINT32 status` + `UINT64 bytesRead` + `UINT8[bytesRead]` (file data — the frame carries exactly the bytes read; a read failure is an error response, never a short success)

### `GetFileChunkHash` (0x07)

Computes a SHA-256 hash of a file chunk.

- **Request**: `UINT64 chunkSize` + `UINT64 offset` + `CHAR16[] filePath`
- **Response**: `UINT32 status` + `UINT8[32]` (SHA-256 digest)

### `PutFileContent` (0x0D)

Writes one chunk to a file — the upload counterpart of `GetFileContent`. A large file is uploaded as repeated requests at growing offsets.

- **Request**: `UINT64 size` + `UINT64 offset` + `UINT8 mode` + `CHAR16[] filePath` (NUL-terminated) + `UINT8[size]` data (raw bytes, not base64). `mode` carries the agent's own `File::Open` flags: `0x02` write, `0x04` append, `0x08` create if missing, `0x10` truncate — so the C2 decides whether a missing file is created and an existing one is truncated (an upload sends create|write|truncate for its first chunk and create|write + offset for the rest). `size` must equal the data bytes present and is at most 16 MiB; a mismatch is rejected, never clamped. A mode without write or append is malformed, and so is a truncate the request could not follow through — without write (the file would be emptied by a request that then fails to write), together with append (the truncate lands before an append positioning that can still fail), or at a non-zero offset (before a seek that can still fail). In every such case the file would be left emptied — chunk 0 truncates at offset 0 with write. On POSIX an existing target that is not a regular file is refused before the open: a FIFO with no reader would block the open itself, and the command loop with it.
- **Response**: `UINT32 status` + `UINT64 bytesWritten`. A short write answers with the real count; the C2 treats anything but the full chunk as a failure. `offset` is honored unless the mode is append.

### `CreateDirectory` (0x0E)

Creates one directory — a single level, a missing parent fails with `Fs_PathNotFound`.

- **Request**: `CHAR16[] directoryPath` (NUL-terminated) — exactly that: a frame with no terminator, or with bytes after it, is `Command_Invalid` (the prefix would name a shorter path than the frame carries).
- **Response**: `UINT32 status`. A directory that already exists succeeds on every platform.

### `DeleteDirectory` (0x0F)

Deletes a directory — empty-only by default, or everything under it.

- **Request**: `CHAR16[] directoryPath` (NUL-terminated) + `UINT8 flags`, bit 0 (`0x01`) = recursive
- **Response**: `UINT32 status` + `UINT32 entriesDeleted` + `UINT32 failedEntries`. When the root itself could not be removed the status is `1` and the `UINT32 errorCode` sits between status and counts, so a partial sweep is still visible.
- Non-recursive on a non-empty directory answers `Fs_DirectoryNotEmpty` (`88`). The recursive walk (`src/platform/fs/tree_delete.h`) never follows a link: a symlink or junction inside the tree is removed as the link itself and its target is left alone, a root that is itself a link is removed the same way, and the walk stops 16 levels down (a deeper directory is counted failed, never skipped silently). A child that cannot be removed is counted and the walk continues. A trailing separator on the root is dropped first (POSIX resolves `link/` as the link's target whatever no-follow flag the stat carries; on Windows a drive root keeps its separator — `C:` is drive-relative). A bare filesystem root (`/` or `\` — the platform layer normalizes either spelling — the UEFI volume root, `C:\` or `\\server\share`, in their `\\?\` NT spellings too) and a root holding a `.` or `..` component are refused with `Command_Invalid` before anything is touched — `/` would lose every writable descendant before its own removal fails, and `/a/b/..` is `/a`, whose contents the walk would otherwise delete. An entry the platform layer's path normalization would rewrite is left in place and counted — on POSIX a name holding a literal backslash (it becomes a separator), on Windows a name ending in a period or a space (Win32 normalization strips them, so `file.` is unreachable by path and the walk would act on `file`).

### `DeleteFile` (0x10)

Deletes one file. A symbolic link or junction is removed as the link itself, never as what it points at. A directory is refused with `Fs_IsDirectory` (`89`) before anything is touched — on every platform, by the agent's own check (`src/platform/fs/file_delete.h`): EFI's delete would otherwise remove a non-empty directory and report success. A missing path answers `Fs_PathNotFound`.

- **Request**: `CHAR16[] filePath` (NUL-terminated) — exactly that, as with `CreateDirectory`.
- **Response**: `UINT32 status`. A failure is `UINT32 status = 1` + `UINT32 errorCode`.

### `WriteShell` (0x02)

Sends input to an interactive shell session. The shell must be opened first with `OpenShell`. On POSIX platforms, the shell runs in a PTY (pseudo-terminal) for interactive behavior.

- **Request**: `UINT64 shellId` + `UINT8[] input` (raw UTF-8 bytes, trailing null bytes are stripped)
- **Response**: `UINT32 status`

### `ReadShell` (0x03)

Reads available output from an interactive shell session. On POSIX platforms, stdout and stderr are merged through the PTY.

- **Request**: `UINT64 shellId`
- **Response**: `UINT32 status` + `UINT8[] data` (null-terminated shell output)

### `GetDisplays` (0x08)

Enumerates all connected display devices with their geometry.

- **Request**: No payload (command type byte only)
- **Response**: `UINT32 status` + `UINT32 displayCount` + `ScreenDevice[displayCount]`

`ScreenDevice` layout (packed):

| Field     | Type     | Description                                  |
|-----------|----------|----------------------------------------------|
| `Left`    | `INT32`  | X position on the virtual desktop            |
| `Top`     | `INT32`  | Y position on the virtual desktop            |
| `Width`   | `UINT32` | Horizontal resolution in pixels              |
| `Height`  | `UINT32` | Vertical resolution in pixels                |
| `Primary` | `BOOL`   | Whether this is the primary display          |

### `GetScreenshot` (0x09)

Captures a JPEG-encoded screenshot of a specified display.

- **Request**: `UINT32 displayIndex` + `UINT32 quality` (JPEG quality 1-100) + `UINT32 isFullScreen`
- **Response**: `UINT32 status` + `UINT32 countOfSegments` + `Segments[countOfSegments]`

| Field         | Type               | Description                        |
|---------------|--------------------|------------------------------------|
| `X`           | `UINT32`           | X position on the virtual desktop  |
| `Y`           | `UINT32`           | Y position on the virtual desktop  |
| `sizeOfData`  | `UINT32`           | Size of image                      |
| `imageAsJpeg` | `CHAR[sizeOfData]` | Image                              |


### `CloseShell` (0x04)

Closes a shell session, freeing its slot for reuse. Idempotent — safe to call on an id that was never opened or already closed.

- **Request**: `UINT64 shellId`
- **Response**: `UINT32 status`

### `Exit` (0x0A)

Gracefully terminates the agent. The handler sets `Context::shouldExit`; the main loop sends the ACK, exits its loops, and tears down through the platform `ExitProcess()` abstraction (on UEFI this maps to `EfiResetShutdown`).

- **Request**: No payload (command type byte only)
- **Response**: `UINT32 status`

### `OpenShell` (0x01)

Opens a new interactive shell session. The beacon owns slot assignment: it picks the first free slot in a 256-slot pool, spawns the shell there, and returns the assigned `shellId`. The client must reuse this id for `WriteShell`/`ReadShell`/`CloseShell` rather than choosing its own. The id is a 64-bit value to match pointer width, leaving room for a future revision to ship an opaque handle instead of a slot index.

- **Request**: No payload (command type byte only)
- **Response**: `UINT32 status` + `UINT64 shellId`

## Configuration

- **Server URL**: Read at startup from the `W_URL` environment variable (accepted schemes: `ws://`, `wss://`, `http://`, `https://`). There is no fallback — the agent gives up at once if `W_URL` is unset.
- **Dialing a name**: An address literal is dialled directly. A hostname is tried first on five baked Cloudflare edge addresses (the request carries the hostname as SNI and `Host:`; each edge serves every hostname Cloudflare fronts), 3 seconds to connect each, and anything but a WebSocket upgrade counts as a refusal. Only after all five refused does the agent resolve the name (DNS over HTTPS) and dial the answer. A listener fronted by Cloudflare therefore needs no resolver; one that is not costs five quick refusals first. An edge that carried a connection is the first address of the next dial, and a name every edge answered without an upgrade is resolved directly from then on — an attempt that merely failed (a timeout, the network not up yet) is not an answer, and the edges are tried again on the next dial.
- **Retries**: A dial that fails runs again after 20 s, then 40 s, then 60 s, under one 2-minute clock that bounds every connect, read and pause. When the clock runs out the agent gives up.
- **`W_RETURN`**: `W_RETURN=1` marks the image as a guest of a host that takes its thread back (an agent that injected it): when the agent gives up, its entry returns to that host instead of ending the process. Without it the process ends, as it does after any session that ran and on an Exit command.

---

## Use Cases

Designed for execution environments where traditional runtime assumptions do not apply:

### Penetration Testing & Red Team Operations

- **Authorized penetration testing** — Deploy as a lightweight implant during engagements with written scope and client approval. The position-independent design allows injection into arbitrary process memory without touching disk
- **Red team exercises** — Simulate advanced adversary tradecraft (reflective loading, direct syscalls, encrypted C2) to test blue team detection capabilities and validate security controls
- **Adversary simulation** — Use as a reference for building custom tooling that mirrors real-world threat actor techniques (PEB walking, indirect syscalls, in-memory execution)
- **Purple team collaboration** — Provides a fully open-source implant with documented internals, enabling defenders to study each technique and build targeted detections

### Security Research & Education

- **Shellcode development research** — Study how a full C++23 application compiles to position-independent shellcode via LLVM transformations
- **OS internals exploration** — Reference implementations of direct syscall interfaces across 8 platforms and 7 architectures
- **Cryptographic protocol implementation** — From-scratch TLS 1.3, ChaCha20-Poly1305, and ECC without external dependencies
- **Security tooling development** — Learn techniques used in modern offensive tooling: API hashing, indirect syscalls, in-memory networking stacks

### Systems Programming

- **Embedded and bare-metal systems** — No runtime dependencies make it suitable for constrained environments
- **UEFI pre-boot environments** — Full networking stack available before any OS loads
- **Cross-architecture C++ without CRT** — Reference for building portable, dependency-free C++ across i386, x86_64, ARM, RISC-V, and MIPS

---

## Inspired By

This project draws inspiration from several pioneering works in position-independent code, offensive security tooling, and C2 frameworks:

### Position-Independent Code & Shellcode

| Project | Description |
|---------|-------------|
| [Stardust](https://github.com/Cracked5pider/Stardust) | Position-independent implant template by 5pider — demonstrated that full-featured PIC agents are viable in C |
| [Donut](https://github.com/TheWover/donut) | Generates position-independent shellcode from .NET assemblies, PE files, and DLLs — pioneered PIC generation tooling |
| [sRDI](https://github.com/monoxgas/sRDI) | Shellcode Reflective DLL Injection — converts DLLs to position-independent shellcode with reflective loading |
| [Shellcode Compiler (ShcMaker)](https://github.com/nickcano/ShellcodeCompiler) | Early exploration of compiling high-level code to shellcode |
| [TitanLdr](https://github.com/realoriginal/TitanLdr) | Position-independent reflective loader with advanced evasion techniques |

### C2 Frameworks & Implant Design

| Project | Description |
|---------|-------------|
| [Sliver](https://github.com/BishopFox/sliver) | Open-source cross-platform C2 framework by BishopFox — set the standard for modern open-source adversary simulation |
| [Havoc](https://github.com/HavocFramework/Havoc) | Modern C2 framework with a clean implant architecture and extensive post-exploitation capabilities |
| [Mythic](https://github.com/its-a-feature/Mythic) | Collaborative, multi-platform C2 framework with pluggable agent support |
| [Metasploit Framework](https://github.com/rapid7/metasploit-framework) | The foundational penetration testing framework — decades of shellcode and payload research |
| [Cobalt Strike](https://www.cobaltstrike.com/) | Commercial adversary simulation platform that defined the modern beacon/C2 architecture |
| [Brute Ratel C4](https://bruteratel.com/) | Advanced C2 framework focused on EDR evasion and detection-resistant operations |

### Techniques & Research

| Project | Description |
|---------|-------------|
| [SysWhispers](https://github.com/jthuraisamy/SysWhispers) | Direct system call generation for evasion — inspired the indirect syscall approach |
| [Hell's Gate](https://github.com/am0nsec/HellsGate) | Runtime SSN resolution technique for dynamic syscall dispatch |
| [LLVM Pass Tutorial](https://llvm.org/docs/WritingAnLLVMPass.html) | Foundation for the custom pic-transform LLVM pass |
| [PE-bear](https://github.com/hasherezade/pe-bear) | PE analysis tool by hasherezade — invaluable for debugging PE parsing and export resolution |

---

## Roadmap

Contributions welcome — see [CONTRIBUTING.md](CONTRIBUTING.md).

| Category | Planned |
|----------|---------|
| **Platforms** | NetBSD, OpenBSD, HaikuOS, QNX |
| **Architectures** | PowerPC64 (ppc64/ppc64le), LoongArch64, s390x |
| **Other** | Additional Windows direct syscall implementations, polymorphic engine |

---

## Disclaimer

This project is intended **exclusively** for authorized security testing, academic research, Capture The Flag (CTF) competitions, and educational purposes. Any unauthorized or malicious use is strictly prohibited and falls outside the scope of the project's design goals.

- Always obtain **explicit written authorization** before deploying in any environment
- Comply with all applicable local, state, federal, and international laws
- The authors and contributors assume **no liability** for misuse of this software

See [RESPONSIBLE_USE.md](RESPONSIBLE_USE.md) for the full responsible use policy.

---

## Contributing

- [Contributing Guide](CONTRIBUTING.md) — build instructions, code style, project structure
- [Code of Conduct](CODE_OF_CONDUCT.md) — community standards
- [Security Policy](SECURITY.md) — reporting vulnerabilities
- [Responsible Use Policy](RESPONSIBLE_USE.md) — acceptable use guidelines

---

## License

**GNU Affero General Public License v3.0** (AGPL-3.0) — see [LICENSE](LICENSE). All derivative works, including network services, must be released under the same license. For proprietary licensing, contact [nostdlib](https://github.com/nostdlib).
