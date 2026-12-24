#include "platform/fs/directory.h"
#include "platform/fs/file.h"
#include "platform/console/logger.h"
#include "core/types/primitives.h"
#include "core/memory/memory.h"
#include "platform/kernel/windows/windows_types.h"
#include "platform/kernel/windows/ntdll.h"

Result<VOID, Error> Directory::Create(PCWCHAR path)
{
	PVOID hDir;
	UNICODE_STRING uniName;
	OBJECT_ATTRIBUTES objAttr;
	IO_STATUS_BLOCK ioStatusBlock;

	auto pathResult = NTDLL::RtlDosPathNameToNtPathName_U(path, &uniName, nullptr, nullptr);
	if (!pathResult)
		return Result<VOID, Error>::Err(pathResult, Error::Fs_CreateDirFailed);

	InitializeObjectAttributes(&objAttr, &uniName, 0, nullptr, nullptr);

	auto createResult = NTDLL::ZwCreateFile(
		&hDir,
		FILE_LIST_DIRECTORY | SYNCHRONIZE,
		&objAttr,
		&ioStatusBlock,
		nullptr,
		FILE_ATTRIBUTE_DIRECTORY,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		FILE_OPEN_IF,
		FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT,
		nullptr,
		0);

	NTDLL::RtlFreeUnicodeString(&uniName);

	if (createResult)
	{
		(VOID)NTDLL::ZwClose(hDir);
		return Result<VOID, Error>::Ok();
	}
	LOG_ERROR("Directory::Create failed: errors=%e path=%ls", createResult.Error(), path);
	return Result<VOID, Error>::Err(createResult, Error::Fs_CreateDirFailed);
}

Result<VOID, Error> Directory::Delete(PCWCHAR path)
{
	PVOID hDir;
	FILE_DISPOSITION_INFORMATION disp;
	UNICODE_STRING uniName;
	OBJECT_ATTRIBUTES objAttr;
	IO_STATUS_BLOCK ioStatusBlock;
	Memory::Zero(&disp, sizeof(FILE_DISPOSITION_INFORMATION));
	disp.DeleteFile = true;

	auto pathResult = NTDLL::RtlDosPathNameToNtPathName_U(path, &uniName, nullptr, nullptr);
	if (!pathResult)
		return Result<VOID, Error>::Err(pathResult, Error::Fs_DeleteDirFailed);

	InitializeObjectAttributes(&objAttr, &uniName, 0, nullptr, nullptr);

	// FILE_OPEN_REPARSE_POINT: a junction or directory symlink is removed as itself.
	// Without it the open follows the link and sets delete-on-close on the TARGET
	// directory. A no-op for an ordinary directory.
	auto openResult = NTDLL::ZwOpenFile(&hDir, DELETE | SYNCHRONIZE, &objAttr, &ioStatusBlock, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT | FILE_OPEN_REPARSE_POINT);
	if (!openResult)
	{
		NTDLL::RtlFreeUnicodeString(&uniName);
		return Result<VOID, Error>::Err(openResult, Error::Fs_DeleteDirFailed);
	}

	auto setResult = NTDLL::ZwSetInformationFile(
		hDir,
		&ioStatusBlock,
		&disp,
		sizeof(disp),
		FileDispositionInformation);

	(VOID)NTDLL::ZwClose(hDir);
	NTDLL::RtlFreeUnicodeString(&uniName);

	if (!setResult)
		return Result<VOID, Error>::Err(setResult, Error::Fs_DeleteDirFailed);

	return Result<VOID, Error>::Ok();
}

Result<BOOL, Error> Directory::IsLink(PCWCHAR path)
{
	OBJECT_ATTRIBUTES objAttr;
	UNICODE_STRING uniName;
	FILE_BASIC_INFORMATION fileBasicInfo;

	auto pathResult = NTDLL::RtlDosPathNameToNtPathName_U(path, &uniName, nullptr, nullptr);
	if (!pathResult)
		return Result<BOOL, Error>::Err(pathResult, Error::Fs_PathResolveFailed);

	// The attribute query does not traverse a final reparse point (it is what
	// GetFileAttributes rests on), so a symlink or junction reports its own
	// attributes — REPARSE_POINT set. Case-insensitive like every other path
	// resolution here.
	InitializeObjectAttributes(&objAttr, &uniName, OBJ_CASE_INSENSITIVE, nullptr, nullptr);
	auto queryResult = NTDLL::ZwQueryAttributesFile(&objAttr, &fileBasicInfo);

	NTDLL::RtlFreeUnicodeString(&uniName);

	if (!queryResult)
		return Result<BOOL, Error>::Err(queryResult, Error::Fs_PathResolveFailed);
	if (fileBasicInfo.FileAttributes == 0xFFFFFFFF)
		return Result<BOOL, Error>::Err(Error::Fs_PathResolveFailed);

	return Result<BOOL, Error>::Ok((fileBasicInfo.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
}

Result<BOOL, Error> Directory::Exists(PCWCHAR path)
{
	OBJECT_ATTRIBUTES objAttr;
	UNICODE_STRING uniName;
	FILE_BASIC_INFORMATION fileBasicInfo;

	auto pathResult = NTDLL::RtlDosPathNameToNtPathName_U(path, &uniName, nullptr, nullptr);
	if (!pathResult)
		return Result<BOOL, Error>::Err(pathResult, Error::Fs_PathResolveFailed);

	// The same attribute query IsLink rests on: the final reparse point is not
	// traversed, so a junction or directory symlink reports its own attributes.
	InitializeObjectAttributes(&objAttr, &uniName, OBJ_CASE_INSENSITIVE, nullptr, nullptr);
	auto queryResult = NTDLL::ZwQueryAttributesFile(&objAttr, &fileBasicInfo);

	NTDLL::RtlFreeUnicodeString(&uniName);

	if (!queryResult)
	{
		// Not there is an answer, not a failure (STATUS_OBJECT_NAME_NOT_FOUND,
		// STATUS_OBJECT_PATH_NOT_FOUND); the caller's own call reports anything else.
		const UINT32 status = (UINT32)queryResult.Error().Code;
		if (status == 0xC0000034u || status == 0xC000003Au)
			return Result<BOOL, Error>::Ok(false);
		return Result<BOOL, Error>::Err(queryResult, Error::Fs_PathResolveFailed);
	}
	if (fileBasicInfo.FileAttributes == 0xFFFFFFFF)
		return Result<BOOL, Error>::Ok(false);

	return Result<BOOL, Error>::Ok((fileBasicInfo.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

Result<VOID, Error> Directory::DeleteLink(PCWCHAR path)
{
	OBJECT_ATTRIBUTES objAttr;
	UNICODE_STRING uniName;
	FILE_BASIC_INFORMATION fileBasicInfo;

	auto pathResult = NTDLL::RtlDosPathNameToNtPathName_U(path, &uniName, nullptr, nullptr);
	if (!pathResult)
		return Result<VOID, Error>::Err(pathResult, Error::Fs_DeleteFailed);

	InitializeObjectAttributes(&objAttr, &uniName, OBJ_CASE_INSENSITIVE, nullptr, nullptr);
	auto queryResult = NTDLL::ZwQueryAttributesFile(&objAttr, &fileBasicInfo);
	NTDLL::RtlFreeUnicodeString(&uniName);
	if (!queryResult)
		return Result<VOID, Error>::Err(queryResult, Error::Fs_DeleteFailed);
	if (fileBasicInfo.FileAttributes == 0xFFFFFFFF)
		return Result<VOID, Error>::Err(Error::Fs_DeleteFailed); // a dangling link: nothing to shape the call on

	// Both deletes open the reparse point itself (FILE_OPEN_REPARSE_POINT); the
	// directory one needs FILE_DIRECTORY_FILE, the file one refuses a directory.
	if ((fileBasicInfo.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
		return Delete(path);
	return File::Delete(path);
}
