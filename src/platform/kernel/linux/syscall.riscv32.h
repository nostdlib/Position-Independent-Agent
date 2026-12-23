/**
 * @file syscall.riscv32.h
 * @brief RISC-V 32-bit Linux syscall number definitions.
 *
 * @details Defines the syscall number constants for the RISC-V 32-bit (RV32)
 * Linux kernel ABI. Like RV64, RV32 uses the generic (asm-generic) syscall
 * table with *at-style syscalls (openat, unlinkat, mkdirat) and modern
 * equivalents (clone, dup3, pipe2). On 32-bit, mmap is provided as SYS_MMAP2
 * with a page-shifted offset parameter.
 */
#pragma once

#include "core/types/primitives.h"

// riscv32 uses *at syscalls; AT_FDCWD (-100) is defined in the common linux/syscall.h
constexpr INT32 AT_REMOVEDIR = 0x200;

// File I/O
constexpr USIZE SYS_READ = 63;
constexpr USIZE SYS_WRITE = 64;
constexpr USIZE SYS_OPENAT = 56;
constexpr USIZE SYS_CLOSE = 57;
constexpr USIZE SYS_LSEEK = 62;
constexpr USIZE SYS_LSEEK64 = 62;

// Device I/O
constexpr USIZE SYS_IOCTL = 29;

// File operations
constexpr USIZE SYS_FSTATAT = 79;
constexpr USIZE SYS_FSTAT = 80;
constexpr USIZE SYS_UNLINKAT = 35;
constexpr USIZE SYS_STATX = 291; // riscv32 answers fstatat with ENOSYS under QEMU — statx is the stat that works
constexpr UINT32 STATX_BASIC_STATS = 0x7FF; // the mask asking for mode, size, blocks and times
constexpr UINT32 STATX_MODE_OFFSET = 28;    // struct statx: stx_mode (u16) follows stx_gid

// Directory operations
constexpr USIZE SYS_MKDIRAT = 34;
constexpr USIZE SYS_GETDENTS64 = 61;

// Memory operations
constexpr USIZE SYS_MMAP2 = 222;  // 32-bit uses mmap2 (page-shifted offset)
constexpr USIZE SYS_MUNMAP = 215;

// Socket operations
constexpr USIZE SYS_SOCKET = 198;
constexpr USIZE SYS_BIND = 200;
constexpr USIZE SYS_CONNECT = 203;
constexpr USIZE SYS_SENDTO = 206;
constexpr USIZE SYS_RECVFROM = 207;
constexpr USIZE SYS_SHUTDOWN = 210;
constexpr USIZE SYS_SETSOCKOPT = 208;
constexpr USIZE SYS_GETSOCKOPT = 209;
constexpr USIZE SYS_PPOLL = 414;   // ppoll_time64 (riscv32 has no time32 syscalls)
constexpr USIZE SYS_FCNTL = 25;

// Time operations — riscv32 does not define __ARCH_WANT_TIME32_SYSCALLS,
// so the kernel only provides clock_gettime64 (403), not clock_gettime (113).
constexpr USIZE SYS_CLOCK_GETTIME = 403;

// Random operations
constexpr USIZE SYS_GETRANDOM = 278;

// System information
constexpr USIZE SYS_UNAME = 160;

// Process operations
constexpr USIZE SYS_EXIT = 93;
constexpr USIZE SYS_EXIT_GROUP = 94;
constexpr USIZE SYS_CLONE = 220;  // riscv32 uses clone instead of fork
constexpr USIZE SYS_EXECVE = 221;
constexpr USIZE SYS_DUP3 = 24;    // riscv32 uses dup3 instead of dup2
constexpr USIZE SYS_WAIT4 = 260;   // Not implemented on riscv32 (ENOSYS)
constexpr USIZE SYS_WAITID = 95;
constexpr USIZE SYS_KILL = 129;
constexpr USIZE SYS_SETSID = 157;
constexpr USIZE SYS_PIPE2 = 59;   // riscv32 uses pipe2 instead of pipe
