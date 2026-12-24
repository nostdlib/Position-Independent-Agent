#include "platform/fs/directory_iterator.h"
#include "platform/fs/posix/posix_path.h"
#include "core/memory/memory.h"
#if defined(PLATFORM_LINUX)
#include "platform/fs/posix/portable_roots.h"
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
#include "core/string/string.h"
#include "platform/fs/posix/posix_stat.h"

// fstatat errno of an entry unlinked between getdents and the stat. EACCES is a
// directory without search permission (the names are still data); ENOSYS, where
// it can happen (Linux family, see below), a kernel with no fstatat at all.
// Every other errno (EIO, ENOTCONN, ESTALE… — the device was yanked or its
// filesystem died) fails the listing instead of shipping the entry with zeroed
// metadata.
constexpr UINT32 STAT_EACCES = 13;

#if defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_SOLARIS)
// Linux riscv32 is the one target whose kernel implements no stat-family
// syscall (its ABI kept only statx): fstatat answers ENOSYS for every entry
// there, which must keep the names as before instead of failing every listing.
constexpr UINT32 STAT_ENOSYS = 38;
#if defined(ARCHITECTURE_RISCV32) && (defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID))
constexpr BOOL KERNEL_HAS_FSTATAT = false;
#else
constexpr BOOL KERNEL_HAS_FSTATAT = true;
#endif
#endif

// =============================================================================
// DirectoryIterator Implementation
// =============================================================================

DirectoryIterator::DirectoryIterator()
	: handle((PVOID)INVALID_FD), currentEntry{}, isFirst(false), bytesRead(0), bufferPosition(0)
{
	Memory::Zero(buffer, sizeof(buffer));
}

Result<DirectoryIterator, Error> DirectoryIterator::Create(PCWCHAR path)
{
	DirectoryIterator iter;
	CHAR utf8Path[8192];

	if (path && path[0] != L'\0')
	{
		NormalizePathToUtf8(path, Span<CHAR>(utf8Path));
	}
	else
	{
		utf8Path[0] = '/';
		utf8Path[1] = '\0';
	}

	SSIZE fd;
#if (defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_FREEBSD)) && (defined(ARCHITECTURE_AARCH64) || defined(ARCHITECTURE_RISCV64) || defined(ARCHITECTURE_RISCV32))
	// RISC-V: omit O_DIRECTORY — QEMU user-mode does not translate the
	// asm-generic O_DIRECTORY (0x4000) to the host value, so the flag is
	// mis-interpreted as O_DIRECT on x86_64 hosts. The handle's type is
	// verified after the open instead (FS_OPEN_WITHOUT_O_DIRECTORY below).
	INT32 openFlags = O_RDONLY;
#if defined(ARCHITECTURE_AARCH64)
	openFlags |= O_DIRECTORY;
#endif
	fd = System::Call(SYS_OPENAT, AT_FDCWD, (USIZE)utf8Path, openFlags, 0);
#elif defined(PLATFORM_SOLARIS)
	fd = System::Call(SYS_OPENAT, AT_FDCWD, (USIZE)utf8Path, (USIZE)(O_RDONLY | O_DIRECTORY), (USIZE)0);
#else
	fd = System::Call(SYS_OPEN, (USIZE)utf8Path, O_RDONLY | O_DIRECTORY);
#endif

	if (fd < 0)
	{
		return Result<DirectoryIterator, Error>::Err(Error::Posix((UINT32)(-fd)), Error::Fs_OpenFailed);
	}

#ifdef FS_OPEN_WITHOUT_O_DIRECTORY
	// This open could not ask for O_DIRECTORY, so it takes a file as readily as
	// a directory. The handle is verified before it is trusted, so a file is
	// refused here with the ENOTDIR the flag would have answered — instead of
	// surfacing later as a read error from getdents. A check that itself failed
	// (a kernel with no fd stat) is no evidence either way: the handle is kept,
	// as it was before this check, and getdents still refuses a file.
	UINT8 statbuf[256];
	Memory::Zero(statbuf, sizeof(statbuf));
	if (FdIsDirectory((USIZE)fd, statbuf) == 0)
	{
		System::Call(SYS_CLOSE, (USIZE)fd);
		return Result<DirectoryIterator, Error>::Err(Error::Posix(STAT_ENOTDIR), Error::Fs_OpenFailed);
	}
#endif

	iter.handle = (PVOID)fd;
	iter.isFirst = true;
#if defined(PLATFORM_LINUX)
	// The root listing gains portable-device mounts (udisks/GVFS) after the
	// real / entries; the vector must be Init()'ed before Add. Best-effort:
	// Init/alloc failure just adds nothing.
	if (!path || path[0] == L'\0')
	{
		if (iter.portableRoots.Init())
			PortableRoots::CollectPortableRoots(iter.portableRoots);
	}
#endif
	return Result<DirectoryIterator, Error>::Ok(static_cast<DirectoryIterator &&>(iter));
}

DirectoryIterator::DirectoryIterator(DirectoryIterator &&other) noexcept
	: handle(other.handle), currentEntry(other.currentEntry), isFirst(other.isFirst), bytesRead(other.bytesRead), bufferPosition(other.bufferPosition)
#if defined(PLATFORM_LINUX)
	, portableRoots(static_cast<Vector<DirectoryEntry> &&>(other.portableRoots)), portableRootsCursor(other.portableRootsCursor)
#endif
{
	Memory::Copy(buffer, other.buffer, sizeof(buffer));
	other.handle = (PVOID)INVALID_FD;
#if defined(PLATFORM_LINUX)
	other.portableRootsCursor = 0;
#endif
}

DirectoryIterator &DirectoryIterator::operator=(DirectoryIterator &&other) noexcept
{
	if (this != &other)
	{
		if (IsValid())
			Close();
		handle = other.handle;
		currentEntry = other.currentEntry;
		isFirst = other.isFirst;
		bytesRead = other.bytesRead;
		bufferPosition = other.bufferPosition;
#if defined(PLATFORM_LINUX)
		portableRoots = static_cast<Vector<DirectoryEntry> &&>(other.portableRoots);
		portableRootsCursor = other.portableRootsCursor;
		other.portableRootsCursor = 0;
#endif
		Memory::Copy(buffer, other.buffer, sizeof(buffer));
		other.handle = (PVOID)INVALID_FD;
	}
	return *this;
}

VOID DirectoryIterator::Close()
{
	if (IsValid())
	{
		System::Call(SYS_CLOSE, (USIZE)handle);
		handle = (PVOID)INVALID_FD;
	}
}

Result<VOID, Error> DirectoryIterator::Next()
{
	if (!IsValid())
		return Result<VOID, Error>::Err(Error::Fs_ReadFailed);

	// One entry per Ok return. An entry whose stat says it vanished is skipped in
	// place (the loop moves on to the next dirent) — never shipped as data.
	for (;;)
	{
		if (isFirst || bufferPosition >= bytesRead)
		{
			isFirst = false;
#if defined(PLATFORM_SOLARIS) && (defined(ARCHITECTURE_X86_64) || defined(ARCHITECTURE_AARCH64))
			// LP64 Solaris: getdents64 triggers SIGSYS for 64-bit processes.
			// Use getdents (81) which natively returns 64-bit dirent on LP64.
			bytesRead = (INT32)System::Call(SYS_GETDENTS, (USIZE)handle, (USIZE)buffer, sizeof(buffer));
#elif defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_SOLARIS)
			bytesRead = (INT32)System::Call(SYS_GETDENTS64, (USIZE)handle, (USIZE)buffer, sizeof(buffer));
#elif defined(PLATFORM_MACOS) || defined(PLATFORM_IOS)
			USIZE basep = 0;
			bytesRead = (INT32)System::Call(SYS_GETDIRENTRIES64, (USIZE)handle, (USIZE)buffer, sizeof(buffer), (USIZE)&basep);
#elif defined(PLATFORM_FREEBSD)
			USIZE basep = 0;
			bytesRead = (INT32)System::Call(SYS_GETDIRENTRIES, (USIZE)handle, (USIZE)buffer, sizeof(buffer), (USIZE)&basep);
#endif

			if (bytesRead < 0)
				return Result<VOID, Error>::Err(Error::Posix((UINT32)(-bytesRead)), Error::Fs_ReadFailed);
			if (bytesRead == 0)
			{
#if defined(PLATFORM_LINUX)
				// Real entries done: drain the portable-device mounts one per call.
				if (portableRootsCursor < (USIZE)portableRoots.Count)
				{
					currentEntry = portableRoots.Data[portableRootsCursor++];
					return Result<VOID, Error>::Ok();
				}
#endif
				return Result<VOID, Error>::Err(Error::Fs_NoMoreEntries); // clean end of directory
			}
			bufferPosition = 0;
		}

#if defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID)
		LinuxDirent64 *d = (LinuxDirent64 *)(buffer + bufferPosition);
#elif defined(PLATFORM_SOLARIS)
		SolarisDirent64 *d = (SolarisDirent64 *)(buffer + bufferPosition);
#elif defined(PLATFORM_MACOS) || defined(PLATFORM_IOS)
		BsdDirent64 *d = (BsdDirent64 *)(buffer + bufferPosition);
#elif defined(PLATFORM_FREEBSD)
		FreeBsdDirent *d = (FreeBsdDirent *)(buffer + bufferPosition);
#endif

		// Lossless conversion: undecodable filename bytes become U+DC80+byte
		// escape units instead of being skipped, so no entry name is ever
		// corrupted or collapsed (round-trips via UTF16::ToUTF8Lossless).
		StringUtils::Utf8ToWideLossless(Span<const CHAR>(d->Name, StringUtils::Length(d->Name)), Span<WCHAR>(currentEntry.Name, 256));

		// No write permission for anyone = read-only on the wire (set from st_mode
		// when stat succeeds).
		BOOL readOnly = false;

		// --- Populate metadata via fstatat (Linux/Android/Solaris) ---
		// getdents does not return size/timestamps; fstatat fills them in.
		// Also provides reliable IsDirectory (d_type can be DT_UNKNOWN on some filesystems).
		// AT_SYMLINK_NOFOLLOW (FSTATAT_NOFOLLOW): links are reported as links —
		// lstat needs no target to exist, so a broken link still stats; a failure
		// here is a vanished entry or a filesystem that stopped answering.
#if defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_SOLARIS)
		{
			UINT8 statbuf[256];
			Memory::Zero(statbuf, sizeof(statbuf));

			SSIZE statResult = FstatatNoFollow((USIZE)handle, d->Name, statbuf);

			if (statResult == 0)
			{
				UINT32 mode = *(UINT32 *)(statbuf + STAT_OFF_MODE);
				currentEntry.IsDirectory = ((mode & STAT_S_IFMT) == STAT_S_IFDIR);
				// The stat is no-follow, so a symlink reads as a link, never as the
				// directory it points at: IsLink is the tree walk's "do not descend".
				currentEntry.IsLink = ((mode & STAT_S_IFMT) == STAT_S_IFLNK);
				readOnly = ((mode & 0222) == 0); // S_IWUSR|S_IWGRP|S_IWOTH all clear

				INT64 fileSize = *(INT64 *)(statbuf + STAT_OFF_SIZE);
				currentEntry.Size = (fileSize > 0) ? (UINT64)fileSize : 0;

				INT64 mtime;
				if constexpr (STAT_MTIME_64)
					mtime = *(INT64 *)(statbuf + STAT_OFF_MTIME);
				else
					mtime = (INT64)(*(INT32 *)(statbuf + STAT_OFF_MTIME));
				currentEntry.LastModifiedTime = (UINT64)mtime;
				currentEntry.CreationTime = currentEntry.LastModifiedTime;
			}
			else if ((UINT32)(-statResult) == STAT_ENOENT)
			{
				// Unlinked between getdents and the stat: gone, not data — drop it.
				bufferPosition += d->Reclen;
				continue;
			}
			else if ((UINT32)(-statResult) != STAT_EACCES && (KERNEL_HAS_FSTATAT || (UINT32)(-statResult) != STAT_ENOSYS))
			{
				// The filesystem stopped answering (device yanked, FUSE backend
				// dead): fail the listing — zeroed entries shipped as success
				// would be cached C2-side as files that do not exist.
				return Result<VOID, Error>::Err(Error::Posix((UINT32)(-statResult)), Error::Fs_ReadFailed);
			}
			else
			{
				// No search permission on the directory, or no stat syscall on
				// this kernel (riscv32): the names are still data.
				// Keep the entry with zeroed metadata, classified loss-averse — a
				// directory mislabeled as a file silently skips a whole subtree,
				// while a file mislabeled as a directory only costs one listing
				// that now fails visibly C2-side.
				currentEntry.Size = 0;
				currentEntry.CreationTime = 0;
				currentEntry.LastModifiedTime = 0;
#if defined(PLATFORM_SOLARIS)
				currentEntry.IsDirectory = true; // Solaris getdents carries no d_type
				currentEntry.IsLink = false;
#else
				currentEntry.IsDirectory = (d->Type == DT_DIR || d->Type == 0); // 0 = DT_UNKNOWN
				currentEntry.IsLink = (d->Type == DT_LNK);
#endif
			}
		}
#if defined(PLATFORM_SOLARIS)
		currentEntry.Type = currentEntry.IsDirectory ? 4 : 0;
#else
		currentEntry.Type = (UINT32)d->Type;
#endif
#else // macOS, iOS, FreeBSD — fstatat for size/timestamps, dirent d_type as fallback
		{
			UINT8 statbuf[256];
			Memory::Zero(statbuf, sizeof(statbuf));

			SSIZE statResult = FstatatNoFollow((USIZE)handle, d->Name, statbuf);

			if (statResult == 0)
			{
				UINT32 mode = *(UINT32 *)(statbuf + STAT_OFF_MODE);
				currentEntry.IsDirectory = ((mode & STAT_S_IFMT) == STAT_S_IFDIR);
				currentEntry.IsLink = ((mode & STAT_S_IFMT) == STAT_S_IFLNK); // no-follow stat, see the Linux branch
				readOnly = ((mode & 0222) == 0); // S_IWUSR|S_IWGRP|S_IWOTH all clear

				INT64 fileSize = *(INT64 *)(statbuf + STAT_OFF_SIZE);
				currentEntry.Size = (fileSize > 0) ? (UINT64)fileSize : 0;

				INT64 mtime;
				if constexpr (STAT_MTIME_64)
					mtime = *(INT64 *)(statbuf + STAT_OFF_MTIME);
				else
					mtime = (INT64)(*(INT32 *)(statbuf + STAT_OFF_MTIME));
				currentEntry.LastModifiedTime = (UINT64)mtime;
				currentEntry.CreationTime = currentEntry.LastModifiedTime;
			}
			else if ((UINT32)(-statResult) == STAT_ENOENT)
			{
				bufferPosition += d->Reclen; // unlinked since getdents — drop it
				continue;
			}
			else if ((UINT32)(-statResult) != STAT_EACCES)
			{
				// Device gone — fail the listing, see the Linux branch above.
				return Result<VOID, Error>::Err(Error::Posix((UINT32)(-statResult)), Error::Fs_ReadFailed);
			}
			else
			{
				// No search permission — keep the name with zeroed metadata, see
				// the Linux branch above.
				currentEntry.IsDirectory = (d->Type == DT_DIR || d->Type == 0); // 0 = DT_UNKNOWN
				currentEntry.IsLink = (d->Type == DT_LNK);
				currentEntry.Size = 0;
				currentEntry.CreationTime = 0;
				currentEntry.LastModifiedTime = 0;
			}
		}
		currentEntry.Type = (UINT32)d->Type;
#endif
		currentEntry.IsDrive = false;
		currentEntry.VolumeSerial = 0;
		currentEntry.IsHidden = (d->Name[0] == '.');
		currentEntry.IsSystem = false;
		currentEntry.IsReadOnly = readOnly;

		bufferPosition += d->Reclen;
		break;
	}

	return Result<VOID, Error>::Ok();
}

BOOL DirectoryIterator::IsValid() const
{
	return (SSIZE)handle >= 0;
}
