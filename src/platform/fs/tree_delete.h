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
 *               target whatever no-follow flag the stat carries.
 *            1b. A POSIX entry whose name holds a literal backslash is left in
 *               place and counted failed — the platform layer normalizes that
 *               character into a separator, so acting on the name would reach a
 *               different entry.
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
	 *        is dropped first: POSIX resolves `link/` as the link's TARGET whatever
	 *        no-follow flag the stat carries, so the untrimmed path would pass the
	 *        link check and walk into the target's tree.
	 * @param recursive TRUE removes the whole tree; FALSE is the plain empty-directory delete.
	 * @param stats Receives what was removed — on failure too, so the caller can
	 *        report partial progress.
	 * @return Void when the root is gone; an Error when it is still there (its
	 *         removal failed, or it could not be examined).
	 */
	[[nodiscard]] static Result<VOID, Error> Delete(PCWCHAR path, BOOL recursive, TreeDeleteStats &stats)
	{
		stats.EntriesDeleted = 0;
		stats.Failed = 0;

		// One buffer serves the whole call: the trimmed root here, every child path below.
		WCHAR root[PathUnits];
		USIZE rootLength = StringUtils::Length(path);
		// Both separators: the platform layer normalizes either into the platform's
		// own, so a trailing one of either kind would reach the stat as "link/".
		// A bare "/" (or a drive root) keeps its one separator.
		while (rootLength > 1 && (path[rootLength - 1] == (WCHAR)'/' || path[rootLength - 1] == (WCHAR)'\\'))
			rootLength--;
		if (rootLength == 0 || rootLength >= PathUnits)
			return Result<VOID, Error>::Err(Error::Fs_DeleteDirFailed);
		Memory::Copy(root, path, rootLength * sizeof(WCHAR));
		root[rootLength] = (WCHAR)0;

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

	/// A POSIX name may hold a literal backslash — a legal filename character there —
	/// and every platform call the walk makes normalizes it into a separator, so the
	/// child path would name a different entry. Such an entry is left in place and
	/// counted. Windows and UEFI names cannot hold one.
	static constexpr BOOL NameEscapesNormalization(PCWCHAR name)
	{
#if defined(PLATFORM_WINDOWS) || defined(PLATFORM_UEFI)
		(void)name;
		return false;
#else
		for (USIZE i = 0; name[i] != 0; i++)
			if (name[i] == (WCHAR)'\\')
				return true;
		return false;
#endif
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
