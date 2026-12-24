/**
 * directory.cc - UEFI Directory Implementation
 *
 * Implements Directory static methods using EFI_FILE_PROTOCOL.
 */

#include "platform/fs/directory.h"
#include "platform/fs/file.h"
#include "platform/fs/uefi/uefi_fs_helpers.h"
#include "platform/fs/path.h"
#include "core/memory/memory.h"

// =============================================================================
// Directory Implementation
// =============================================================================

Result<VOID, Error> Directory::Create(PCWCHAR path)
{
	EFI_FILE_PROTOCOL *root = GetRootDirectory();
	if (root == nullptr)
		return Result<VOID, Error>::Err(Error::Fs_CreateDirFailed);

	// Normalize path separators (convert '/' to '\' for UEFI)
	WCHAR normalizedBuf[512];
	if (!Path::NormalizePath(path, Span<WCHAR>(normalizedBuf)))
	{
		root->Close(root);
		return Result<VOID, Error>::Err(Error::Fs_PathResolveFailed, Error::Fs_CreateDirFailed);
	}

	EFI_FILE_PROTOCOL *dirHandle = nullptr;
	EFI_STATUS status = root->Open(root, &dirHandle, (CHAR16 *)normalizedBuf,
								   EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
								   EFI_FILE_DIRECTORY);
	root->Close(root);

	if (EFI_ERROR_CHECK(status) || dirHandle == nullptr)
		return Result<VOID, Error>::Err(Error::Uefi((UINT32)status), Error::Fs_CreateDirFailed);

	dirHandle->Close(dirHandle);
	return Result<VOID, Error>::Ok();
}

Result<VOID, Error> Directory::Delete(PCWCHAR path)
{
	EFI_FILE_PROTOCOL *root = GetRootDirectory();
	if (root == nullptr)
		return Result<VOID, Error>::Err(Error::Fs_DeleteDirFailed);

	EFI_FILE_PROTOCOL *dirHandle = OpenFileFromRoot(root, path, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
	root->Close(root);

	if (dirHandle == nullptr)
		return Result<VOID, Error>::Err(Error::Fs_DeleteDirFailed);

	// EFI_FILE_PROTOCOL.Delete works for both files and directories. Only
	// EFI_SUCCESS is a deletion — EFI_WARN_DELETE_FAILURE closed the handle but
	// left the entry, and must never read as success.
	EFI_STATUS status = dirHandle->Delete(dirHandle);
	if (status != EFI_SUCCESS)
		return Result<VOID, Error>::Err(Error::Uefi((UINT32)status), Error::Fs_DeleteDirFailed);
	return Result<VOID, Error>::Ok();
}

Result<BOOL, Error> Directory::IsLink(PCWCHAR path)
{
	(void)path;
	// The Simple File System Protocol has no links: a directory entry is what it is.
	return Result<BOOL, Error>::Ok(false);
}

Result<BOOL, Error> Directory::Exists(PCWCHAR path)
{
	EFI_FILE_PROTOCOL *root = GetRootDirectory();
	if (root == nullptr)
		return Result<BOOL, Error>::Err(Error::Fs_PathResolveFailed);

	// Open takes a file path as readily as a directory's, so the open decides
	// nothing — the attribute does. Nothing there is an answer, not a failure: a
	// caller that goes on to act on the path hears the real error. Any OTHER open
	// failure is not "not a directory" — the path's type is unknown, and a caller
	// about to delete must not go on (a destructive open can succeed where this
	// one failed, and EFI's delete removes a directory as readily as a file).
	EFI_STATUS openStatus = EFI_SUCCESS;
	EFI_FILE_PROTOCOL *handle = OpenFileFromRoot(root, path, EFI_FILE_MODE_READ, 0, &openStatus);
	root->Close(root);
	if (handle == nullptr)
	{
		if (openStatus == EFI_NOT_FOUND)
			return Result<BOOL, Error>::Ok(false);
		return Result<BOOL, Error>::Err(Error::Uefi((UINT32)openStatus), Error::Fs_PathResolveFailed);
	}

	BOOL isDirectory = false;
	EFI_STATUS status = QueryIsDirectory(handle, &isDirectory);
	handle->Close(handle);
	if (EFI_ERROR_CHECK(status))
		return Result<BOOL, Error>::Err(Error::Uefi((UINT32)status), Error::Fs_PathResolveFailed);
	return Result<BOOL, Error>::Ok(isDirectory);
}

Result<VOID, Error> Directory::DeleteLink(PCWCHAR path)
{
	// Unreachable while IsLink is always FALSE here; EFI_FILE_PROTOCOL.Delete
	// works for files and directories alike, so the file call is the safe answer.
	return File::Delete(path);
}
