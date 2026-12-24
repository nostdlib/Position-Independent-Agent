#include "platform/fs/directory.h"
#include "platform/fs/file.h"
#include "platform/fs/posix/posix_path.h"
#include "platform/fs/posix/posix_stat.h"
#include "core/memory/memory.h"
#include "core/string/string.h"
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

// =============================================================================
// Directory Implementation
// =============================================================================

Result<VOID, Error> Directory::Create(PCWCHAR path)
{
	CHAR utf8Path[8192];
	NormalizePathToUtf8(path, Span<CHAR>(utf8Path));

	// Mode 0755 (rwxr-xr-x)
	INT32 mode = S_IRUSR | S_IWUSR | S_IXUSR | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH;

#if (defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_FREEBSD)) && (defined(ARCHITECTURE_AARCH64) || defined(ARCHITECTURE_RISCV64) || defined(ARCHITECTURE_RISCV32)) || defined(PLATFORM_SOLARIS)
	SSIZE result = System::Call(SYS_MKDIRAT, AT_FDCWD, (USIZE)utf8Path, mode);
#else
	SSIZE result = System::Call(SYS_MKDIR, (USIZE)utf8Path, mode);
#endif
	if (result == 0 || result == -EEXIST)
		return Result<VOID, Error>::Ok();
	return Result<VOID, Error>::Err(Error::Posix((UINT32)(-result)), Error::Fs_CreateDirFailed);
}

Result<VOID, Error> Directory::Delete(PCWCHAR path)
{
	CHAR utf8Path[8192];
	NormalizePathToUtf8(path, Span<CHAR>(utf8Path));

#if (defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_FREEBSD)) && (defined(ARCHITECTURE_AARCH64) || defined(ARCHITECTURE_RISCV64) || defined(ARCHITECTURE_RISCV32)) || defined(PLATFORM_SOLARIS)
	SSIZE result = System::Call(SYS_UNLINKAT, AT_FDCWD, (USIZE)utf8Path, AT_REMOVEDIR);
#else
	SSIZE result = System::Call(SYS_RMDIR, (USIZE)utf8Path);
#endif
	if (result == 0)
		return Result<VOID, Error>::Ok();
	// ENOTEMPTY is the one errno whose value differs per POSIX OS (the kernel header
	// knows this OS's), so it is named as the platform-neutral cause here rather than
	// feeding a per-OS table into the beacon's classifier.
	if (result == -ENOTEMPTY)
		return Result<VOID, Error>::Err(Error(Error::Fs_DirectoryNotEmpty));
	return Result<VOID, Error>::Err(Error::Posix((UINT32)(-result)), Error::Fs_DeleteDirFailed);
}

Result<BOOL, Error> Directory::IsLink(PCWCHAR path)
{
	CHAR utf8Path[8192];
	NormalizePathToUtf8(path, Span<CHAR>(utf8Path));

	// Room for struct stat on every target (the iterator's size), not just Linux x86_64's 144.
	UINT8 statbuf[256];
	Memory::Zero(statbuf, sizeof(statbuf));
	SSIZE result = FstatatNoFollow((USIZE)AT_FDCWD, utf8Path, statbuf);
	if (result != 0)
		return Result<BOOL, Error>::Err(Error::Posix((UINT32)(-result)), Error::Fs_PathResolveFailed);

	UINT32 mode = *(UINT32 *)(statbuf + STAT_OFF_MODE);
	return Result<BOOL, Error>::Ok(((mode & STAT_S_IFMT) == STAT_S_IFLNK));
}

Result<BOOL, Error> Directory::Exists(PCWCHAR path)
{
	CHAR utf8Path[8192];
	NormalizePathToUtf8(path, Span<CHAR>(utf8Path));

	UINT8 statbuf[256];
	Memory::Zero(statbuf, sizeof(statbuf));
	SSIZE result = FstatatNoFollow((USIZE)AT_FDCWD, utf8Path, statbuf);
	if (result != 0)
	{
		// Not there is an answer, not a failure; the caller's own call reports
		// anything else.
		if ((UINT32)(-result) == STAT_ENOENT)
			return Result<BOOL, Error>::Ok(false);
		return Result<BOOL, Error>::Err(Error::Posix((UINT32)(-result)), Error::Fs_PathResolveFailed);
	}

	UINT32 mode = *(UINT32 *)(statbuf + STAT_OFF_MODE);
	return Result<BOOL, Error>::Ok(((mode & STAT_S_IFMT) == STAT_S_IFDIR));
}

Result<VOID, Error> Directory::DeleteLink(PCWCHAR path)
{
	// unlink never follows a symlink, whatever it points at — a directory included.
	return File::Delete(path);
}
