/**
 * @file directory_entry.h
 * @brief Directory entry structure for filesystem iteration
 * @details Defines the DirectoryEntry struct used by DirectoryIterator to
 * represent files and directories. Packed layout with no padding.
 * Part of the PLATFORM layer of the Position-Independent Runtime (PIR).
 */

#pragma once

#include "core/types/primitives.h"

#pragma pack(push, 1)
/// Directory entry structure returned by DirectoryIterator.
struct DirectoryEntry
{
	WCHAR Name[256];
	UINT64 CreationTime;
	UINT64 LastModifiedTime;
	UINT64 Size;
	UINT32 Type;
	BOOL IsDirectory;
	BOOL IsDrive;
	BOOL IsHidden;
	BOOL IsSystem;
	BOOL IsReadOnly;
	/// TRUE for a symbolic link / junction (a reparse point on Windows, S_IFLNK
	/// on POSIX) — a link to a directory still reads as IsDirectory. A tree walk
	/// deletes it as a leaf and never descends into its target. On the wire as
	/// the listing attrs byte's bit 5 (non-drive entries — WireListing::EncodeAttrs).
	BOOL IsLink;
	UINT64 VolumeSerial;
};

#pragma pack(pop)
