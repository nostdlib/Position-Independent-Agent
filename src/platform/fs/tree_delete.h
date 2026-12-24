/**
 * @file tree_delete.h
 * @brief Directory deletion behind the DeleteDirectory command — empty-only, or the whole tree.
 *
 * @details Lives in the platform layer, not the beacon, for the same reason
 *          wire_listing.h and paged_listing.h do: the test binary swaps
 *          src/beacon out, and this is the part worth testing.
 *
 *          Invariants, in order:
 *            1. A root that is itself a link is removed as the link; its target
 *               is never walked, whatever the mode. A trailing separator is
 *               dropped from the root first: POSIX resolves `link/` as the
 *               target whatever no-follow flag the stat carries — but on Windows
 *               a drive root keeps its separator (`C:` is drive-relative,
 *               whatever the current directory on that drive is). A bare
 *               filesystem root and a root holding a `.` or `..` component are
 *               refused outright (IsFilesystemRoot, HasDotComponent): `/` would
 *               lose every writable descendant before the root's own removal
 *               fails, and `/a/b/..` is /a, whose contents the walk would
 *               delete before its own removal fails.
 *            1b. A POSIX entry whose name holds a literal backslash, or a Windows
 *               entry whose name ends in a period or space, is left in place and
 *               counted failed — the platform layer normalizes the one into a
 *               separator and strips the other, so acting on the name would reach
 *               a different entry.
 *            2. Non-recursive is the empty-directory delete — emptiness is
 *               verified by listing first (DeleteEmpty): EFI's delete removes a
 *               non-empty directory and reports success, where rmdir and
 *               RemoveDirectory refuse, so no platform's plain delete is trusted.
 *            3. The recursive walk skips "." and ".." (the iterator yields them
 *               both — descending into ".." would delete the parent tree) and
 *               never descends into a link. The entry's own flags are not
 *               trusted alone: on a filesystem that reports d_type unknown, an
 *               entry whose no-follow stat failed is reported as a plain
 *               directory even when it is a link, so every directory gets a
 *               fresh Directory::IsLink check on its path before the walk goes
 *               in, and one nobody could vouch for is removed as a leaf (a link
 *               then fails that removal and is counted — its target is safe).
 *               A link is removed through Directory::DeleteLink, which picks
 *               the call the link's shape needs. The walk stops at MaxDepth
 *               levels: a deeper directory goes through DeleteEmpty, so it stays
 *               with its contents and is counted failed, never skipped.
 *            4. A child that cannot be removed is counted and the walk goes on;
 *               the root's own removal — empty-only like every directory delete
 *               here — is what decides success.
 */

#pragma once

#include "platform/fs/directory.h"
#include "platform/fs/directory_iterator.h"
#include "platform/fs/file.h"
#include "platform/fs/paged_listing.h"
#include "platform/fs/path.h"
#include "core/memory/memory.h"
#include "core/string/string.h"
#include "core/types/result.h"

/// What one TreeDelete::Delete call removed.
struct TreeDeleteStats
{
	UINT32 EntriesDeleted; ///< Files, links and subdirectories removed under the root (0 for an empty-only delete)
	UINT32 Failed;         ///< Entries that could not be removed and are still there
};

class TreeDelete
{
public:
	/// Levels the recursive walk descends below the root. One path buffer serves
	/// the whole walk; a level's stack is its DirectoryIterator (~2 KiB), so the
	/// cap bounds the walk at a few tens of KiB.
	static constexpr USIZE MaxDepth = 16;
	/// Widest path the walk builds — the wire path limit.
	static constexpr USIZE PathUnits = 2048;

	static constexpr BOOL IsSeparator(WCHAR unit)
	{
		return unit == (WCHAR)'/' || unit == (WCHAR)'\\';
	}

	/// `C:\` (either separator): without its separator the path is drive-relative
	/// and names whatever the process's current directory on that drive is.
	/// Drive syntax exists on Windows alone — elsewhere `x:` is an ordinary name,
	/// and a link so named must lose its trailing separator like any other root.
	static constexpr BOOL IsDriveRoot(PCWCHAR path, USIZE length)
	{
#if defined(PLATFORM_WINDOWS)
		return length == 3 && path[1] == (WCHAR)':';
#else
		(void)path;
		(void)length;
		return false;
#endif
	}

	/// A bare filesystem root — `/` on POSIX and the UEFI volume root (either
	/// separator spelling: the platform layer normalizes both), and on Windows a
	/// drive root (`C:\`), a bare designator (`C:`, drive-relative), the current
	/// drive's root (`\`) or a share root (`\\server\share`), in their NT
	/// spellings too (`\\?\C:\`, `\\.\C:`, `\\?\UNC\server\share`,
	/// `\\?\Volume{...}\` — NT resolves them to the same places) — is never a
	/// delete root: the walk would remove every writable descendant and then
	/// fail on the root itself. A mounted path (`/mnt/data`, `D:\work`) is not a
	/// bare root and deletes as usual.
	static BOOL IsFilesystemRoot(PCWCHAR root)
	{
		// Delete passes a root already trimmed (RootLength); trimming again keeps the
		// answer the same for the untrimmed spelling.
		const USIZE length = RootLength(root);
		if (length == 0)
			return false;
#if defined(PLATFORM_WINDOWS)
		// The NT spellings of the same roots — `\\?\C:\`, `\\.\C:\`, `\\?\UNC\server\share`,
		// `\\?\Volume{...}\` — resolve where their DOS forms do, so the prefix is
		// skipped and the rest judged alike.
		USIZE start = 0;
		if (length > 4 && IsSeparator(root[0]) && IsSeparator(root[1]) && (root[2] == (WCHAR)'?' || root[2] == (WCHAR)'.') && IsSeparator(root[3]))
			start = 4;
		const PCWCHAR path = root + start;
		const USIZE size = length - start;
		if (size == 1 && IsSeparator(path[0]))
			return true;
		// A designator with or without its separator: `C:` is drive-relative.
		if (size == 2 && path[1] == (WCHAR)':')
			return true;
		if (IsDriveRoot(path, size))
			return true;
		// A volume named by GUID: `Volume{...}` and nothing after it.
		if (size > 8 && path[0] == (WCHAR)'V' && path[1] == (WCHAR)'o' && path[2] == (WCHAR)'l' && path[3] == (WCHAR)'u' &&
		    path[4] == (WCHAR)'m' && path[5] == (WCHAR)'e' && path[6] == (WCHAR)'{' && path[size - 1] == (WCHAR)'}')
			return true;
		// A share root: `\\server\share`, or `UNC\server\share` behind the NT
		// prefix — nothing after the share name. Anything under it
		// (`\\server\share\dir`) is a directory on the share, not its root.
		USIZE i = 0;
		if (IsSeparator(path[0]) && IsSeparator(path[1]))
			i = 2;
		else if (size > 4 && path[0] == (WCHAR)'U' && path[1] == (WCHAR)'N' && path[2] == (WCHAR)'C' && IsSeparator(path[3]))
			i = 4;
		if (i != 0)
		{
			const USIZE serverStart = i;
			while (i < size && !IsSeparator(path[i]))
				i++;
			if (i == size || i == serverStart)
				return false;
			i++;
			const USIZE shareStart = i;
			while (i < size && !IsSeparator(path[i]))
				i++;
			return i > shareStart && i == size;
		}
		return false;
#else
		// `/` — or either separator alone: the platform layer normalizes both into
		// the platform's own, so `\` reaches the walk as the root just the same.
		return length == 1 && IsSeparator(root[0]);
#endif
	}

	/**
	 * @brief The length of a delete root once its trailing separators are dropped.
	 * @details Both separators are dropped — the platform layer normalizes either
	 *          into the platform's own — so `link/` never reaches the link check
	 *          as the link's target. A bare `/` and a drive root keep their one.
	 */
	static constexpr USIZE RootLength(PCWCHAR path)
	{
		USIZE length = StringUtils::Length(path);
		while (length > 1 && IsSeparator(path[length - 1]) && !IsDriveRoot(path, length))
			length--;
		return length;
	}

	/// Windows alone: `C:dir` is relative to the current directory on that drive,
	/// and its first component hides a dot (`C:..`). The panel sends absolute
	/// paths; a drive-relative root is refused like a dot-component one.
	static constexpr BOOL IsDriveRelative(PCWCHAR root)
	{
#if defined(PLATFORM_WINDOWS)
		return root[0] != 0 && root[1] == (WCHAR)':' && root[2] != 0 && !IsSeparator(root[2]);
#else
		(void)root;
		return false;
#endif
	}

	/// True when any component of the path is `.` or `..`: such a root resolves
	/// to a directory other than the one it spells, and `/a/b/..` would have its
	/// contents — /a's — deleted before the walk's own final removal fails.
	static BOOL HasDotComponent(PCWCHAR path)
	{
		USIZE i = 0;
		while (path[i] != 0)
		{
			if (IsSeparator(path[i]))
			{
				i++;
				continue;
			}
			const USIZE start = i;
			while (path[i] != 0 && !IsSeparator(path[i]))
				i++;
			const USIZE dots = i - start;
			if (dots <= 2 && path[start] == (WCHAR)'.' && (dots == 1 || path[start + 1] == (WCHAR)'.'))
				return true;
		}
		return false;
	}

	/**
	 * @brief True when acting on an entry through its name would reach a different
	 *        entry than the one listed.
	 * @details On POSIX the platform layer turns a literal backslash into a
	 *          separator; on Windows path normalization strips a trailing period
	 *          or space, so `foo.` and `foo ` are unreachable by path and the open
	 *          would land on `foo`. Such an entry is left in place and counted,
	 *          never acted on. UEFI names hold neither. A Windows root spelled
	 *          the NT way (`\\?\C:\work`) is not normalized, so there the check is
	 *          merely conservative: such an entry stays and the root with it.
	 */
	static constexpr BOOL NameEscapesNormalization(PCWCHAR name)
	{
#if defined(PLATFORM_WINDOWS)
		const USIZE length = StringUtils::Length(name);
		return length > 0 && (name[length - 1] == (WCHAR)'.' || name[length - 1] == (WCHAR)' ');
#elif defined(PLATFORM_UEFI)
		(void)name;
		return false;
#else
		for (USIZE i = 0; name[i] != 0; i++)
			if (name[i] == (WCHAR)'\\')
				return true;
		return false;
#endif
	}

	/// What the walk does with one entry.
	enum class TreeEntryAction
	{
		DeleteFile,      ///< A plain file.
		DeleteLink,      ///< Removed through Directory::DeleteLink, never walked.
		Recurse,         ///< A directory the link check cleared, inside the depth cap.
		DeleteDirectory, ///< Removed as a leaf: an empty one goes; a full, deep or unverified one is counted failed.
	};

	/// The walk's decision for one entry. The entry's own flags decide first; a
	/// reported directory is walked only when the fresh no-follow check on its
	/// path cleared it (`linkCheckOk` with `isLink` false) and the depth cap
	/// allows. `isLink` means nothing unless `linkCheckOk` is set.
	static constexpr TreeEntryAction ActionFor(const DirectoryEntry &entry, BOOL linkCheckOk, BOOL isLink, USIZE depth)
	{
		if (entry.IsLink || isLink)
			return TreeEntryAction::DeleteLink;
		if (!entry.IsDirectory)
			return TreeEntryAction::DeleteFile;
		if (linkCheckOk && depth < MaxDepth)
			return TreeEntryAction::Recurse;
		return TreeEntryAction::DeleteDirectory;
	}

	/**
	 * @brief Deletes a directory: empty-only, or with everything under it.
	 * @param path Null-terminated wide path of the directory. A trailing separator
	 *        is dropped first (RootLength): POSIX resolves `link/` as the link's
	 *        TARGET whatever no-follow flag the stat carries, so the untrimmed path
	 *        would pass the link check and walk into the target's tree.
	 * @param recursive TRUE removes the whole tree; FALSE is the plain empty-directory delete.
	 * @param stats Receives what was removed — on failure too, so the caller can
	 *        report partial progress.
	 * @return Void when the root is gone; an Error when it is still there (its
	 *         removal failed, or it could not be examined), and Error::Command_Invalid
	 *         for a bare filesystem root or one holding a `.` or `..` component —
	 *         nothing is touched then.
	 */
	[[nodiscard]] static Result<VOID, Error> Delete(PCWCHAR path, BOOL recursive, TreeDeleteStats &stats)
	{
		stats.EntriesDeleted = 0;
		stats.Failed = 0;

		// One buffer serves the whole call: the trimmed root here, every child path below.
		WCHAR root[PathUnits];
		const USIZE rootLength = RootLength(path);
		if (rootLength == 0 || rootLength >= PathUnits)
			return Result<VOID, Error>::Err(Error::Fs_DeleteDirFailed);
		Memory::Copy(root, path, rootLength * sizeof(WCHAR));
		root[rootLength] = (WCHAR)0;
		if (IsFilesystemRoot(root) || IsDriveRelative(root) || HasDotComponent(root))
			return Result<VOID, Error>::Err(Error(Error::Command_Invalid));

		Result<BOOL, Error> link = Directory::IsLink(root);
		if (!link)
			return Result<VOID, Error>::Err(link.Error(), Error::Fs_DeleteDirFailed);
		if (link.Value())
		{
			Result<VOID, Error> removed = Directory::DeleteLink(root);
			if (!removed)
				return Result<VOID, Error>::Err(removed.Error(), Error::Fs_DeleteDirFailed);
			stats.EntriesDeleted = 1;
			return Result<VOID, Error>::Ok();
		}

		if (!recursive)
			return DeleteEmpty(root);

		// The walk builds every child path in this one buffer: a level appends
		// its entry's name in place and restores the parent's terminator on return.
		return DeleteTree(root, rootLength, 0, stats);
	}

private:
	/// The iterator's clean end: a runtime sentinel, not a failure.
	static constexpr BOOL IsEndOfListing(const Error &error)
	{
		return error.Platform == Error::PlatformKind::Runtime && error.Code == Error::Fs_NoMoreEntries;
	}

	/// Removes a directory only when it is empty — verified by listing it first:
	/// EFI's delete (FAT under OVMF) removes a non-empty directory and reports
	/// success, where rmdir and RemoveDirectory refuse. A directory holding
	/// anything is Fs_DirectoryNotEmpty on every platform. Every directory delete
	/// that must be empty-only goes through here, never through Directory::Delete.
	[[nodiscard]] static Result<VOID, Error> DeleteEmpty(PCWCHAR path)
	{
		Result<DirectoryIterator, Error> created = DirectoryIterator::Create(path);
		if (!created)
			return Result<VOID, Error>::Err(created.Error(), Error::Fs_DeleteDirFailed);
		DirectoryIterator &iterator = created.Value();

		BOOL empty = true;
		while (empty)
		{
			Result<VOID, Error> next = iterator.Next();
			if (!next)
			{
				if (!IsEndOfListing(next.Error()))
				{
					const Error &error = next.Error();
					iterator.Close();
					return Result<VOID, Error>::Err(error, Error::Fs_DeleteDirFailed);
				}
				break;
			}
			empty = PagedListing::IsDotEntry(iterator.Get());
		}
		iterator.Close();

		if (!empty)
			return Result<VOID, Error>::Err(Error(Error::Fs_DirectoryNotEmpty));
		return Directory::Delete(path);
	}

	/// Removes everything under the directory held in `path` (`length` units,
	/// NUL-terminated), then the directory itself.
	static Result<VOID, Error> DeleteTree(WCHAR *path, USIZE length, USIZE depth, TreeDeleteStats &stats)
	{
		Result<DirectoryIterator, Error> created = DirectoryIterator::Create(path);
		if (!created)
			return Result<VOID, Error>::Err(created.Error(), Error::Fs_DeleteDirFailed);
		DirectoryIterator &iterator = created.Value();

		while (true)
		{
			Result<VOID, Error> next = iterator.Next();
			if (!next)
			{
				// The clean end is a sentinel, not a failure. Anything else
				// (volume removed, access revoked mid-read) is a REAL error.
				if (!IsEndOfListing(next.Error()))
				{
					const Error &error = next.Error();
					iterator.Close();
					return Result<VOID, Error>::Err(error, Error::Fs_DeleteDirFailed);
				}
				break;
			}
			const DirectoryEntry &entry = iterator.Get();
			if (PagedListing::IsDotEntry(entry))
				continue;

			// A name the platform layer would rewrite names another entry: left in place and counted.
			if (NameEscapesNormalization(entry.Name))
			{
				stats.Failed++;
				continue;
			}

			// A name that does not fit is left in place and counted.
			if (Path::Combine(Span<const WCHAR>(path, length),
			                  Span<const WCHAR>(entry.Name, StringUtils::Length(entry.Name)),
			                  Span<WCHAR>(path, PathUnits)) == 0)
			{
				stats.Failed++;
				continue;
			}

			Result<BOOL, Error> linkCheck = entry.IsDirectory && !entry.IsLink
				? Directory::IsLink(path)
				: Result<BOOL, Error>::Ok(false);
			switch (ActionFor(entry, linkCheck.IsOk(), linkCheck.IsOk() ? linkCheck.Value() : false, depth))
			{
				case TreeEntryAction::DeleteLink:
					Counted(Directory::DeleteLink(path), stats);
					break;
				case TreeEntryAction::Recurse:
					if (DeleteTree(path, StringUtils::Length(path), depth + 1, stats))
						stats.EntriesDeleted++; // the subdirectory itself; its contents are already counted
					else
						stats.Failed++;
					break;
				case TreeEntryAction::DeleteDirectory:
					Counted(DeleteEmpty(path), stats); // a full one (deep, unverified) stays and is counted
					break;
				default:
					Counted(File::Delete(path), stats);
					break;
			}
			path[length] = (WCHAR)0; // back to this level's directory
		}
		iterator.Close();

		// Whatever the walk could not remove is still here: the root stays with it,
		// whatever a platform's plain delete would have done to the rest.
		return DeleteEmpty(path);
	}

	static VOID Counted(Result<VOID, Error> result, TreeDeleteStats &stats)
	{
		if (result)
			stats.EntriesDeleted++;
		else
			stats.Failed++;
	}
};
