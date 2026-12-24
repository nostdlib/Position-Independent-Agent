/**
 * @file uefi_fs_helpers.h
 * @brief UEFI filesystem helper functions
 *
 * @details Provides utilities for locating and opening files through
 * the EFI_SIMPLE_FILE_SYSTEM_PROTOCOL. All GUID construction is done
 * on the stack to avoid .rdata dependencies.
 */
#pragma once

#include "platform/kernel/uefi/efi_context.h"
#include "platform/kernel/uefi/efi_file_protocol.h"
#include "core/types/primitives.h"
#include "core/types/span.h"

/**
 * @brief Build EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID on the stack (no .rdata)
 * @return EFI_GUID {964E5B22-6459-11D2-8E39-00A0C969723B}
 */
NOINLINE EFI_GUID MakeFsProtocolGuid();

/**
 * @brief Build EFI_FILE_INFO_ID on the stack (no .rdata)
 * @return EFI_GUID {09576E92-6D3F-11D2-8E39-00A0C969723B}
 */
NOINLINE EFI_GUID MakeFileInfoGuid();

/**
 * @brief Get the root directory handle from the first working filesystem
 * @return Root directory file protocol handle, or nullptr on failure
 */
EFI_FILE_PROTOCOL *GetRootDirectory();

/**
 * @brief Open a file by path from a root directory handle
 * @param root Root directory protocol handle
 * @param path Wide-character file path (normalized to backslashes for UEFI)
 * @param mode EFI file mode flags (EFI_FILE_MODE_READ, etc.)
 * @param attributes EFI file attributes
 * @param openStatus When not null, receives the Open's EFI status — EFI_SUCCESS
 *        on success, the failure otherwise (a caller that must tell "nothing
 *        there" from any other failure reads it; it stays EFI_SUCCESS when the
 *        call failed before the Open, which is itself not EFI_NOT_FOUND).
 * @return File protocol handle, or nullptr on failure
 */
EFI_FILE_PROTOCOL *OpenFileFromRoot(EFI_FILE_PROTOCOL *root, PCWCHAR path, UINT64 mode, UINT64 attributes, EFI_STATUS *openStatus = nullptr);

/**
 * @brief Whether an open handle is a directory, read off its EFI_FILE_INFO attributes
 * @details Open takes a file path as readily as a directory's, so the open itself
 *          decides nothing — the attribute does (a zero-byte file handed to Read
 *          even answers a clean end, which an unwary caller would read as an empty
 *          directory).
 * @param handle An open file protocol handle.
 * @param isDirectory Receives TRUE for a directory, FALSE for anything else.
 * @return EFI_SUCCESS, or the query's own failure — a failed query decides nothing.
 */
EFI_STATUS QueryIsDirectory(EFI_FILE_PROTOCOL *handle, BOOL *isDirectory);
