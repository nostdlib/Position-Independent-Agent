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

	// EFI_FILE_PROTOCOL.Delete works for both files and directories
	EFI_STATUS status = dirHandle->Delete(dirHandle);
	if (EFI_ERROR_CHECK(status))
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
	// nothing — the attribute query below does. Nothing to open is an answer, not
	// a failure: a caller that goes on to act on the path hears the real error.
	EFI_FILE_PROTOCOL *handle = OpenFileFromRoot(root, path, EFI_FILE_MODE_READ, 0);
	root->Close(root);
	if (handle == nullptr)
		return Result<BOOL, Error>::Ok(false);

	// The sizing call answers EFI_BUFFER_TOO_SMALL by design and names the size
	// (the QueryFileSize idiom); a size of 0 means the query itself is broken.
	EFI_GUID fileInfoId = MakeFileInfoGuid();
	USIZE infoSize = 0;
	handle->GetInfo(handle, &fileInfoId, &infoSize, nullptr);
	if (infoSize == 0)
	{
		handle->Close(handle);
		return Result<BOOL, Error>::Err(Error::Fs_PathResolveFailed);
	}

	EFI_CONTEXT *ctx = GetEfiContext();
	EFI_BOOT_SERVICES *bs = ctx->SystemTable->BootServices;
	EFI_FILE_INFO *fileInfo = nullptr;
	if (EFI_ERROR_CHECK(bs->AllocatePool(EfiLoaderData, infoSize, (PVOID *)&fileInfo)))
	{
		handle->Close(handle);
		return Result<BOOL, Error>::Err(Error::Fs_PathResolveFailed);
	}

	BOOL isDirectory = false;
	if (!EFI_ERROR_CHECK(handle->GetInfo(handle, &fileInfoId, &infoSize, fileInfo)))
		isDirectory = (fileInfo->Attribute & EFI_FILE_DIRECTORY) != 0;
	bs->FreePool(fileInfo);
	handle->Close(handle);
	return Result<BOOL, Error>::Ok(isDirectory);
}

Result<VOID, Error> Directory::DeleteLink(PCWCHAR path)
{
	// Unreachable while IsLink is always FALSE here; EFI_FILE_PROTOCOL.Delete
	// works for files and directories alike, so the file call is the safe answer.
	return File::Delete(path);
}
