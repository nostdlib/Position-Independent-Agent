/**
 * @file posix_stat.h
 * @brief The no-follow stat the POSIX fs layer uses, and the struct stat layout it reads.
 *
 * @details Shared by the directory iterator (per-entry metadata) and
 *          Directory::IsLink (is this path itself a symbolic link). The stat
 *          never follows a final symbolic link (lstat semantics): a link to a
 *          directory reads as a link, so a tree walk removes it as a leaf
 *          instead of descending into its target — and a broken link still
 *          stats, so its entry survives a listing. Flag values are per-OS
 *          fcntl.h; they are not declared in the kernel headers.
 */

#pragma once

#include "core/types/primitives.h"
#if defined(PLATFORM_LINUX)
#include "platform/kernel/linux/syscall.h"
#include "platform/kernel/linux/system.h"
#elif defined(PLATFORM_ANDROID)
#include "platform/kernel/android/syscall.h"
#include "platform/kernel/android/system.h"
#elif defined(PLATFORM_MACOS)
#include "platform/kernel/macos/syscall.h"
#include "platform/kernel/macos/system.h"
#elif defined(PLATFORM_IOS)
#include "platform/kernel/ios/syscall.h"
#include "platform/kernel/ios/system.h"
#elif defined(PLATFORM_SOLARIS)
#include "platform/kernel/solaris/syscall.h"
#include "platform/kernel/solaris/system.h"
#elif defined(PLATFORM_FREEBSD)
#include "platform/kernel/freebsd/syscall.h"
#include "platform/kernel/freebsd/system.h"
#endif

/// fstatat flag: stat the link itself, never its target.
#if defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID)
constexpr UINT32 FSTATAT_NOFOLLOW = 0x100;
#elif defined(PLATFORM_SOLARIS)
constexpr UINT32 FSTATAT_NOFOLLOW = 0x1000;
#elif defined(PLATFORM_MACOS) || defined(PLATFORM_IOS)
constexpr UINT32 FSTATAT_NOFOLLOW = 0x20;
#elif defined(PLATFORM_FREEBSD)
// AT_SYMLINK_NOFOLLOW is 0x200 on FreeBSD (0x400 is AT_SYMLINK_FOLLOW, which
// fstatat rejects with EINVAL — EINVAL fails the listing).
constexpr UINT32 FSTATAT_NOFOLLOW = 0x200;
#endif

/// st_mode file-type bits and the two the fs layer distinguishes.
constexpr UINT32 STAT_S_IFMT = 0xF000;
constexpr UINT32 STAT_S_IFDIR = 0x4000;
constexpr UINT32 STAT_S_IFLNK = 0xA000;

/**
 * @brief Stats a path without following a final symbolic link (lstat semantics).
 * @param dirFd The directory to resolve a relative path against, as the syscall
 *        takes it: (USIZE)handle of an open directory, or (USIZE)AT_FDCWD for a
 *        path that stands on its own.
 * @param path UTF-8 path, absolute or relative to dirFd.
 * @param statBuffer Receives struct stat (the caller's 144+ byte buffer).
 * @return The raw syscall result: 0 on success, -errno on failure.
 */
inline SSIZE FstatatNoFollow(USIZE dirFd, PCCHAR path, UINT8 *statBuffer)
{
#if defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_SOLARIS)
#if defined(ARCHITECTURE_X86_64) && !defined(PLATFORM_SOLARIS)
	return System::Call(SYS_NEWFSTATAT, dirFd, (USIZE)path, (USIZE)statBuffer, FSTATAT_NOFOLLOW);
#elif (defined(ARCHITECTURE_I386) || defined(ARCHITECTURE_ARMV7A)) && !defined(PLATFORM_SOLARIS)
	return System::Call(SYS_FSTATAT64, dirFd, (USIZE)path, (USIZE)statBuffer, FSTATAT_NOFOLLOW);
#else // aarch64, riscv64, riscv32, mips64, Solaris
	return System::Call(SYS_FSTATAT, dirFd, (USIZE)path, (USIZE)statBuffer, FSTATAT_NOFOLLOW);
#endif
#elif defined(PLATFORM_MACOS) || defined(PLATFORM_IOS)
	return System::Call(SYS_FSTATAT64, dirFd, (USIZE)path, (USIZE)statBuffer, FSTATAT_NOFOLLOW);
#elif defined(PLATFORM_FREEBSD)
	return System::Call(SYS_FSTATAT, dirFd, (USIZE)path, (USIZE)statBuffer, FSTATAT_NOFOLLOW);
#endif
}

// struct stat field offsets for the stat above: st_mode, st_size, st_mtime.
#if defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_SOLARIS)
#if defined(PLATFORM_SOLARIS) && defined(ARCHITECTURE_I386)
constexpr USIZE STAT_OFF_MODE = 20;
constexpr USIZE STAT_OFF_SIZE = 44;
constexpr USIZE STAT_OFF_MTIME = 72;
constexpr BOOL STAT_MTIME_64 = false;
#elif defined(PLATFORM_SOLARIS)
constexpr USIZE STAT_OFF_MODE = 16;
constexpr USIZE STAT_OFF_SIZE = 48;
constexpr USIZE STAT_OFF_MTIME = 88;
constexpr BOOL STAT_MTIME_64 = true;
#elif defined(ARCHITECTURE_X86_64)
// x86_64 struct stat: st_nlink is 8 bytes, pushing st_mode to 24
constexpr USIZE STAT_OFF_MODE = 24;
constexpr USIZE STAT_OFF_SIZE = 48;
constexpr USIZE STAT_OFF_MTIME = 88;
constexpr BOOL STAT_MTIME_64 = true;
#elif defined(ARCHITECTURE_I386) || defined(ARCHITECTURE_ARMV7A)
// i386/armv7a struct stat64
constexpr USIZE STAT_OFF_MODE = 16;
constexpr USIZE STAT_OFF_SIZE = 44;
constexpr USIZE STAT_OFF_MTIME = 72;
constexpr BOOL STAT_MTIME_64 = false;
#elif defined(ARCHITECTURE_MIPS64)
// MIPS64 n64 struct stat
constexpr USIZE STAT_OFF_MODE = 24;
constexpr USIZE STAT_OFF_SIZE = 56;
constexpr USIZE STAT_OFF_MTIME = 72;
constexpr BOOL STAT_MTIME_64 = false;
#else // aarch64, riscv64, riscv32 — generic Linux stat
constexpr USIZE STAT_OFF_MODE = 16;
constexpr USIZE STAT_OFF_SIZE = 48;
constexpr USIZE STAT_OFF_MTIME = 88;
constexpr BOOL STAT_MTIME_64 = true;
#endif
#else // macOS, iOS, FreeBSD
#if defined(PLATFORM_MACOS) || defined(PLATFORM_IOS)
// macOS/iOS stat64: dev(4) mode(2) nlink(2) ino(8) uid(4) gid(4) rdev(4) pad(4) atim(16) mtim(16) ctim(16) birthtim(16) size(8)
constexpr USIZE STAT_OFF_MODE = 4;
constexpr USIZE STAT_OFF_SIZE = 96;
constexpr USIZE STAT_OFF_MTIME = 48;
constexpr BOOL STAT_MTIME_64 = true;
#elif defined(PLATFORM_FREEBSD) && defined(ARCHITECTURE_I386)
// FreeBSD 12+ i386 stat: dev(8) ino(8) nlink(8) mode(2) pad(2) uid(4) gid(4) pad(4) rdev(8) atim(12) mtim(12) ctim(12) birthtim(12) size(8)
// timespec is 12 bytes on i386 (int64_t tv_sec + int32_t tv_nsec)
constexpr USIZE STAT_OFF_MODE = 24;
constexpr USIZE STAT_OFF_SIZE = 96;
constexpr USIZE STAT_OFF_MTIME = 60;
constexpr BOOL STAT_MTIME_64 = true;
#else
// FreeBSD 12+ LP64 stat: dev(8) ino(8) nlink(8) mode(2) pad(2) uid(4) gid(4) pad(4) rdev(8) atim(16) mtim(16) ctim(16) birthtim(16) size(8)
constexpr USIZE STAT_OFF_MODE = 24;
constexpr USIZE STAT_OFF_SIZE = 112;
constexpr USIZE STAT_OFF_MTIME = 64;
constexpr BOOL STAT_MTIME_64 = true;
#endif
#endif
