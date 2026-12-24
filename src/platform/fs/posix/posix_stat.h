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
#include "core/memory/memory.h"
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

/// st_mode file-type bits and the three the fs layer distinguishes.
constexpr UINT32 STAT_S_IFMT = 0xF000;
constexpr UINT32 STAT_S_IFDIR = 0x4000;
constexpr UINT32 STAT_S_IFREG = 0x8000;
constexpr UINT32 STAT_S_IFLNK = 0xA000;

/// ENOENT — 2 on every POSIX target (unlike ENOTEMPTY, which the kernel headers
/// own per OS): the stat of a path that is not there, the one failure the fs
/// layer answers with a value instead of an error.
constexpr UINT32 STAT_ENOENT = 2;

/// EINVAL — 22 on every POSIX target: the refusal of an open target that is not
/// a regular file (a FIFO would block the open itself).
constexpr UINT32 STAT_EINVAL = 22;

/// ENOTDIR — 20 on Linux, Android and FreeBSD alike: what a directory open
/// carrying O_DIRECTORY answers for a plain file, and what the handle check
/// answers where that flag cannot be requested (FdIsDirectory).
constexpr UINT32 STAT_ENOTDIR = 20;

// The targets whose directory open cannot carry O_DIRECTORY (QEMU user-mode
// mis-reads the asm-generic flag on RISC-V, see DirectoryIterator::Create):
// the open takes a file as readily as a directory, so the handle's type is
// verified right after it (FdIsDirectory).
#if (defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_FREEBSD)) && (defined(ARCHITECTURE_RISCV64) || defined(ARCHITECTURE_RISCV32))
#define FS_OPEN_WITHOUT_O_DIRECTORY 1
// statx/fstatat flag: an empty path stats the descriptor itself.
constexpr UINT32 STAT_AT_EMPTY_PATH = 0x1000;
#endif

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

#if (defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID)) && defined(ARCHITECTURE_RISCV32)
// riscv32's statx behind a struct stat the callers can read (defined below).
inline SSIZE StatxAsStat(USIZE dirFd, PCCHAR path, UINT32 flags, UINT8 *statBuffer);
#endif

/**
 * @brief Stats a path with the fstatat flags the caller names (the one dispatch
 *        every stat in the POSIX fs layer goes through).
 * @param dirFd The directory to resolve a relative path against, as the syscall
 *        takes it: (USIZE)handle of an open directory, or (USIZE)AT_FDCWD for a
 *        path that stands on its own.
 * @param path UTF-8 path, absolute or relative to dirFd.
 * @param flags The fstatat AT_* flags (FSTATAT_NOFOLLOW for lstat semantics, 0
 *        to follow a final link).
 * @param statBuffer Receives struct stat (the caller's 144+ byte buffer).
 * @return The raw syscall result: 0 on success, -errno on failure.
 */
inline SSIZE Fstatat(USIZE dirFd, PCCHAR path, UINT32 flags, UINT8 *statBuffer)
{
#if (defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID)) && defined(ARCHITECTURE_RISCV32)
	return StatxAsStat(dirFd, path, flags, statBuffer); // riscv32 has no working fstatat
#elif defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_SOLARIS)
#if defined(ARCHITECTURE_X86_64) && !defined(PLATFORM_SOLARIS)
	return System::Call(SYS_NEWFSTATAT, dirFd, (USIZE)path, (USIZE)statBuffer, (USIZE)flags);
#elif (defined(ARCHITECTURE_I386) || defined(ARCHITECTURE_ARMV7A)) && !defined(PLATFORM_SOLARIS)
	return System::Call(SYS_FSTATAT64, dirFd, (USIZE)path, (USIZE)statBuffer, (USIZE)flags);
#else // aarch64, riscv64, riscv32, mips64, Solaris
	return System::Call(SYS_FSTATAT, dirFd, (USIZE)path, (USIZE)statBuffer, (USIZE)flags);
#endif
#elif defined(PLATFORM_MACOS) || defined(PLATFORM_IOS)
	return System::Call(SYS_FSTATAT64, dirFd, (USIZE)path, (USIZE)statBuffer, (USIZE)flags);
#elif defined(PLATFORM_FREEBSD)
	return System::Call(SYS_FSTATAT, dirFd, (USIZE)path, (USIZE)statBuffer, (USIZE)flags);
#endif
}

/// lstat semantics: a final symbolic link is read as the link itself, never as
/// its target — the check the tree walk and the per-entry metadata make.
inline SSIZE FstatatNoFollow(USIZE dirFd, PCCHAR path, UINT8 *statBuffer)
{
	return Fstatat(dirFd, path, FSTATAT_NOFOLLOW, statBuffer);
}

/// stat semantics: a final symbolic link is followed — the type that answers is
/// the target's, which is what an open would reach.
inline SSIZE FstatFollow(USIZE dirFd, PCCHAR path, UINT8 *statBuffer)
{
	return Fstatat(dirFd, path, 0, statBuffer);
}

#if (defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID)) && defined(ARCHITECTURE_RISCV32)
/**
 * @brief riscv32's stat: statx, laid out where the callers read struct stat.
 * @details The riscv32 kernel surface answers fstatat with ENOSYS — statx is its
 *          only stat. <paramref name="flags"/> are statx's AT_* flags (0 follows a
 *          final link, FSTATAT_NOFOLLOW does not); only the three fields the fs
 *          layer reads are filled, at the generic struct stat offsets: stx_mode
 *          (u16 at 28), stx_size (at 40), stx_mtime.tv_sec (at 112).
 */
inline SSIZE StatxAsStat(USIZE dirFd, PCCHAR path, UINT32 flags, UINT8 *statBuffer)
{
	UINT8 statx[256];
	Memory::Zero(statx, sizeof(statx));
	SSIZE result = System::Call(SYS_STATX, dirFd, (USIZE)path, (USIZE)flags, (USIZE)STATX_BASIC_STATS, (USIZE)statx);
	if (result != 0)
		return result;
	UINT32 mode = 0;
	Memory::Copy(&mode, statx + STATX_MODE_OFFSET, sizeof(UINT16));
	Memory::Copy(statBuffer + STAT_OFF_MODE, &mode, sizeof(UINT32));
	Memory::Copy(statBuffer + STAT_OFF_SIZE, statx + 40, sizeof(UINT64));
	Memory::Copy(statBuffer + STAT_OFF_MTIME, statx + 112, sizeof(UINT64));
	return 0;
}
#endif

#ifdef FS_OPEN_WITHOUT_O_DIRECTORY
/**
 * @brief Is an open handle a directory — the check made where a directory open
 *        cannot carry O_DIRECTORY, so a file opens as readily as a directory.
 * @param fd The open handle, as the syscalls take it.
 * @param statBuffer Scratch for struct stat (the caller's 256-byte buffer).
 * @return 1 for a directory, 0 for anything else, -errno when the handle could
 *         not be stat'ed.
 */
inline SSIZE FdIsDirectory(USIZE fd, UINT8 *statBuffer)
{
#if (defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID)) && defined(ARCHITECTURE_RISCV32)
	SSIZE result = StatxAsStat(fd, "", STAT_AT_EMPTY_PATH, statBuffer); // riscv32 has no working fstatat
#elif (defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID)) && defined(ARCHITECTURE_RISCV64)
	SSIZE result = System::Call(SYS_FSTATAT, fd, (USIZE)"", (USIZE)statBuffer, (USIZE)STAT_AT_EMPTY_PATH);
#elif defined(PLATFORM_FREEBSD) && defined(ARCHITECTURE_RISCV64)
	SSIZE result = System::Call(SYS_FSTAT, fd, (USIZE)statBuffer); // fstat is its own syscall there
#else
#error "FdIsDirectory: no fd stat for this target — add a branch before widening FS_OPEN_WITHOUT_O_DIRECTORY"
#endif
	if (result != 0)
		return result;
	UINT32 mode = *(UINT32 *)(statBuffer + STAT_OFF_MODE);
	return ((mode & STAT_S_IFMT) == STAT_S_IFDIR) ? 1 : 0;
}
#endif
