/**
 * @file directory.h
 * @brief Directory operations
 *
 * @details Provides static methods for creating and deleting directories
 * across platforms. All operations return Result<VOID, Error> for uniform
 * error handling via the PIR Result type.
 */
#pragma once

#include "core/types/primitives.h"
#include "core/types/error.h"
#include "core/types/result.h"
class Directory
{
public:
	/**
	 * @brief Creates a directory at the given path.
	 * @details On Windows, uses NtCreateFile with FILE_DIRECTORY_FILE. On POSIX,
	 * uses the mkdir() syscall. On UEFI, uses EFI_FILE_PROTOCOL::Open with
	 * EFI_FILE_MODE_CREATE and the directory attribute.
	 * @param path Null-terminated wide string directory path.
	 * @return Void on success, or an Error on failure.
	 */
	[[nodiscard]] static Result<VOID, Error> Create(PCWCHAR path);

	/**
	 * @brief Deletes a directory at the given path.
	 * @details On Windows, uses NtSetInformationFile with FileDispositionInformation.
	 * On POSIX, uses the rmdir() syscall. On UEFI, opens the directory and calls
	 * EFI_FILE_PROTOCOL::Delete. The directory must be empty.
	 * @param path Null-terminated wide string directory path.
	 * @return Void on success, or an Error on failure.
	 */
	[[nodiscard]] static Result<VOID, Error> Delete(PCWCHAR path);

	/**
	 * @brief Whether the path itself is a link — a symbolic link on POSIX, a
	 *        reparse point (symlink or junction) on Windows.
	 * @details Stats without following the final component (lstat semantics), so
	 *          a link to a directory answers TRUE. A tree delete starts with this:
	 *          a link is removed as the link itself and its target is never
	 *          walked. UEFI has no links and always answers FALSE.
	 * @param path Null-terminated wide string path.
	 * @return TRUE for a link, FALSE for an ordinary file or directory, or an
	 *         Error when the path cannot be stat'ed.
	 */
	[[nodiscard]] static Result<BOOL, Error> IsLink(PCWCHAR path);

	/**
	 * @brief Whether the path itself is a directory.
	 * @details Asked without following the final component, so a link to a directory
	 *          answers FALSE (IsLink says what it is). A path that is not there answers
	 *          FALSE rather than an error — a caller that goes on to act on it gets the
	 *          real failure from the call it makes. This is the check a file delete
	 *          makes before touching anything: EFI's delete removes a non-empty
	 *          directory and reports success, so no platform's plain file delete is
	 *          trusted with a directory path. Only "not there" is an answer: an open
	 *          that fails for any other reason (UEFI reports the status) leaves the
	 *          type unknown and is an Error, so that delete stops.
	 * @param path Null-terminated wide string path.
	 * @return TRUE for a directory, FALSE for a file, a link or a missing path, or an
	 *         Error when the path cannot be examined.
	 */
	[[nodiscard]] static Result<BOOL, Error> Exists(PCWCHAR path);

	/**
	 * @brief Removes a path that is known to be a link (see IsLink) as the link itself.
	 * @details The call depends on the link's shape: POSIX unlink removes any
	 *          symlink; Windows needs the directory delete for a junction or
	 *          directory symlink and the file delete for a file symlink — the
	 *          attribute query decides. UEFI has no links and defers to File::Delete.
	 * @param path Null-terminated wide string path of the link.
	 * @return Void on success, or an Error if the link could not be removed.
	 */
	[[nodiscard]] static Result<VOID, Error> DeleteLink(PCWCHAR path);
};
