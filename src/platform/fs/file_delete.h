/**
 * @file file_delete.h
 * @brief The single-file delete behind the DeleteFile command.
 *
 * @details Lives in the platform layer, not the beacon, for the same reason
 *          tree_delete.h does: the test binary swaps src/beacon out, and this
 *          is the part worth testing.
 *
 *          Invariants, in order:
 *            1. A link is removed as the link itself, never as what it points
 *               at (Directory::IsLink, then Directory::DeleteLink).
 *            2. A directory is refused with Fs_IsDirectory before anything is
 *               touched. The beacon asks no OS to answer this: EFI's delete
 *               removes a non-empty directory and reports success, and Windows
 *               and POSIX refuse with a status the wire has no stable cause for.
 *               A directory has its own command (DeleteDirectory).
 *            3. Anything else goes through File::Delete, whose own failure — a
 *               missing path included — is the operation's answer.
 */

#pragma once

#include "platform/fs/directory.h"
#include "platform/fs/file.h"
#include "core/types/result.h"

class FileDelete
{
public:
	/**
	 * @brief Removes one file, or one link as itself.
	 * @param path Null-terminated wide path.
	 * @return Void when the path is gone; an Error when it is still there — a
	 *         directory (Fs_IsDirectory), or the platform's own delete failure.
	 */
	[[nodiscard]] static Result<VOID, Error> Delete(PCWCHAR path)
	{
		Result<BOOL, Error> link = Directory::IsLink(path);
		if (link && link.Value())
			return Directory::DeleteLink(path);
		Result<BOOL, Error> directory = Directory::Exists(path);
		if (!directory)
			return Result<VOID, Error>::Err(directory.Error());
		if (directory.Value())
			return Result<VOID, Error>::Err(Error(Error::Fs_IsDirectory));
		return File::Delete(path);
	}
};
