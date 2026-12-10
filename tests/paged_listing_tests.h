/**
 * @file paged_listing_tests.h
 * @brief Tests for the paged listing writer, its request parser and the cursor table
 *
 * @details A directory is created on disk and read both ways — one whole frame
 * through WireListing::Encode, and page by page through PagedListing — and the
 * entry bytes must be identical, so a listing the C2 reassembles from pages is
 * exactly the listing it would have received in one frame. The request parser,
 * the entry clamp and the cursor table are pure logic and run on every host.
 */

#pragma once

#include "lib/runtime.h"
#include "tests.h"
#include "core/containers/vector.h"
#include "platform/fs/directory.h"
#include "platform/fs/file.h"
#include "platform/fs/listing_cursors.h"
#include "platform/fs/paged_listing.h"

class PagedListingTests
{
public:
	static BOOL RunAll()
	{
		BOOL allPassed = true;

		LOG_INFO("Running Paged Listing Tests...");

		RunTest(allPassed, &TestRequestParsing, "Request block parsing");
		RunTest(allPassed, &TestEntryClamp, "Entry count clamp");
		RunTest(allPassed, &TestCompactToWholeListing, "Complete page compacts to the whole frame");
		RunTest(allPassed, &TestCursorTable, "Listing cursor table");
		RunTest(allPassed, &TestSmallDirectoryIsOneWholeFrame, "Small directory answers the whole frame");
		RunTest(allPassed, &TestPagesReassembleToTheWholeFrame, "Pages reassemble to the whole frame");
		RunTest(allPassed, &TestPageLimits, "Page limits: bytes, time, one-entry floor");

		if (allPassed)
			LOG_INFO("All Paged Listing tests passed!");
		else
			LOG_ERROR("Some Paged Listing tests failed!");

		return allPassed;
	}

private:
	/// The fixture: FixtureFiles files (f0..) and one subdirectory under one root.
	static constexpr USIZE RootNameUnits = 15; ///< "test_paged_root" without the terminator
	static constexpr UINT32 FixtureFiles = 5;
	static constexpr UINT32 FixtureEntries = FixtureFiles + 1; // + the subdirectory
	static constexpr UINT32 MaxPages = 16;					 // enough for one entry per page
	static constexpr ListingTimeEncoding TimeKind = ListingTimeEncoding::ListingTime_UnixSeconds;

	/// The root's path, its subdirectory's, or one of its file paths (@p file below
	/// FixtureFiles; at or above it the root alone) — built with the host's own
	/// separator, one unit at a time.
	static USIZE BuildPath(UINT32 file, bool isDirectory, Span<WCHAR> out)
	{
		const WCHAR root[] = L"test_paged_root";
		const WCHAR sub[] = L"sub";
		const WCHAR filePrefix = L'f';
		USIZE length = 0;
		for (USIZE i = 0; i < RootNameUnits; i++)
			out[length++] = root[i];
		if (isDirectory)
		{
			out[length++] = (WCHAR)PATH_SEPARATOR;
			for (USIZE i = 0; i < 3; i++)
				out[length++] = sub[i];
		}
		else if (file < FixtureFiles)
		{
			out[length++] = (WCHAR)PATH_SEPARATOR;
			out[length++] = filePrefix;
			WCHAR digits[12];
			USIZE count = 0;
			UINT32 value = file;
			if (value == 0)
				digits[count++] = L'0';
			while (value > 0)
			{
				digits[count++] = (WCHAR)(L'0' + value % 10);
				value /= 10;
			}
			for (USIZE i = 0; i < count; i++)
				out[length++] = digits[count - 1 - i];
		}
		out[length] = 0;
		return length;
	}

	/// The fixture's root directory alone.
	static USIZE RootPath(Span<WCHAR> out)
	{
		return BuildPath(FixtureFiles, false, out);
	}

	// Everything this function creates is removed again when a step fails:
	// a root left behind makes every later test refuse it as pre-existing.
	static BOOL MakeFixture()
	{
		WCHAR path[64];
		RootPath(Span<WCHAR>(path));
		// The fixture owns its root: one left by an earlier run is not reused —
		// this run's teardown would delete files it did not create.
		{
			auto existing = DirectoryIterator::Create(path);
			if (existing)
			{
				LOG_ERROR("fixture: the root directory already exists");
				return false;
			}
		}
		if (!Directory::Create(path))
		{
			LOG_ERROR("fixture: cannot create the root directory");
			return false;
		}
		BuildPath(0, true, Span<WCHAR>(path));
		if (!Directory::Create(path))
		{
			LOG_ERROR("fixture: cannot create the subdirectory");
			RemoveFixture();
			return false;
		}
		for (UINT32 i = 0; i < FixtureFiles; i++)
		{
			BuildPath(i, false, Span<WCHAR>(path));
			auto created = File::Open(path, File::ModeCreate | File::ModeWrite);
			if (!created)
			{
				LOG_ERROR("fixture: cannot create file %u: %e", i, created.Error());
				RemoveFixture();
				return false;
			}
			created.Value().Close();
		}
		return true;
	}

	static BOOL RemoveFixture()
	{
		BOOL ok = true;
		WCHAR path[64];
		for (UINT32 i = 0; i < FixtureFiles; i++)
		{
			BuildPath(i, false, Span<WCHAR>(path));
			if (!File::Delete(path))
				ok = false;
		}
		BuildPath(0, true, Span<WCHAR>(path));
		if (!Directory::Delete(path))
			ok = false;
		RootPath(Span<WCHAR>(path));
		if (!Directory::Delete(path))
			ok = false;
		return ok;
	}

	/// The directory read in ONE pass, as WireListing encodes it: the reference frame.
	static BOOL WholeFrame(Buffer<CHAR> &out)
	{
		WCHAR path[64];
		RootPath(Span<WCHAR>(path));
		auto created = DirectoryIterator::Create(path);
		if (!created)
		{
			LOG_ERROR("reference: cannot open the directory: %e", created.Error());
			return false;
		}
		DirectoryIterator &iter = created.Value();
		Vector<DirectoryEntry> entries;
		if (!entries.Init())
			return false;
		while (iter.Next())
		{
			if (PagedListing::IsDotEntry(iter.Get()))
				continue;
			if (!entries.Add(iter.Get()))
				return false;
		}
		if ((UINT32)entries.Count != FixtureEntries)
		{
			LOG_ERROR("reference: expected %u entries, found %d", FixtureEntries, entries.Count);
			return false;
		}
		Result<VOID, Error> encoded = WireListing::Encode(
			Span<const DirectoryEntry>(entries.Data, (USIZE)entries.Count), TimeKind, out);
		if (!encoded)
		{
			LOG_ERROR("reference: encode failed: %e", encoded.Error());
			return false;
		}
		return true;
	}

	static BOOL SameBytes(const CHAR *a, USIZE aLength, const CHAR *b, USIZE bLength, PCCHAR what)
	{
		if (aLength != bLength)
		{
			LOG_ERROR("%s: %zu bytes against %zu", what, aLength, bLength);
			return false;
		}
		for (USIZE i = 0; i < aLength; i++)
		{
			if ((UINT8)a[i] != (UINT8)b[i])
			{
				LOG_ERROR("%s: byte %zu is %02X, expected %02X", what, i, (UINT8)a[i], (UINT8)b[i]);
				return false;
			}
		}
		return true;
	}

	static UINT32 ReadU32(const CHAR *p)
	{
		return (UINT8)p[0] | ((UINT8)p[1] << 8) | ((UINT8)p[2] << 16) | ((UINT32)(UINT8)p[3] << 24);
	}

	/// What one read of the fixture produced.
	struct ReadBack
	{
		UINT32 Pages;			  ///< pages it took
		UINT32 Counts[MaxPages];  ///< entries per page
		Buffer<CHAR> Assembled;	  ///< every page's entry bytes, in order
	};

	/// Read the fixture the way Handle_GetDirectoryContentCommand does: an OPEN with
	/// @p maxEntries, then page after page found by its cursor (a NEXT), a listing that
	/// ended is closed, and every page's header is checked against what it says.
	static BOOL ReadLikeTheHandler(ListingCursors &cursors, UINT32 maxEntries, const ListingLimits &limits,
								   ReadBack &read)
	{
		WCHAR path[64];
		RootPath(Span<WCHAR>(path));
		Result<ListingCursors::OpenListing, Error> opened = cursors.Open(path, maxEntries);
		if (!opened)
		{
			LOG_ERROR("handler read: open failed: %e", opened.Error());
			return false;
		}
		ListingCursors::OpenListing listing;
		listing.Iterator = opened.Value().Iterator;
		listing.Cursor = opened.Value().Cursor;
		listing.MaxEntries = opened.Value().MaxEntries;
		if (listing.Cursor == 0 || listing.MaxEntries != maxEntries)
		{
			LOG_ERROR("handler read: the OPEN returned cursor %016lx for a page size of %u",
					  listing.Cursor, listing.MaxEntries);
			return false;
		}
		read.Pages = 0;
		while (true)
		{
			Buffer<CHAR> page;
			Result<ListingPage, Error> result = PagedListing::WritePage(*listing.Iterator, listing.MaxEntries,
																		listing.Cursor, TimeKind, limits, page);
			if (!result)
			{
				LOG_ERROR("handler read: page %u failed: %e", read.Pages, result.Error());
				return false;
			}
			ListingPage written = result.Value();
			// The page header: status 0, the count, format word 4, the cursor LE, the flags.
			UINT64 headerCursor = 0;
			for (USIZE i = 0; i < 8; i++)
				headerCursor |= (UINT64)(UINT8)page.Data[12 + i] << (8 * i);
			if (ReadU32(page.Data) != 0 || ReadU32(page.Data + 4) != written.Count ||
				ReadU32(page.Data + 8) != LISTING_PAGE_FORMAT_WORD || headerCursor != listing.Cursor ||
				ReadU32(page.Data + 20) != (written.HasMore ? LISTING_PAGE_HAS_MORE : 0u) ||
				page.Size < LISTING_PAGE_HEADER_SIZE)
			{
				LOG_ERROR("handler read: page %u header is wrong (count %u, format %u, flags %u)",
						  read.Pages, ReadU32(page.Data + 4), ReadU32(page.Data + 8), ReadU32(page.Data + 20));
				return false;
			}
			if (read.Pages >= MaxPages)
			{
				LOG_ERROR("handler read: more than %u pages", MaxPages);
				return false;
			}
			read.Counts[read.Pages++] = written.Count;
			if (!read.Assembled.Append(Span<const CHAR>(page.Data + LISTING_PAGE_HEADER_SIZE,
														page.Size - LISTING_PAGE_HEADER_SIZE)))
				return false;
			if (!written.HasMore)
			{
				cursors.Close(listing.Cursor); // the directory ended: the listing is done
				break;
			}
			// A page always advances: a page without entries could spin forever.
			if (written.Count == 0)
			{
				LOG_ERROR("handler read: page %u is empty but says more follow", read.Pages - 1);
				return false;
			}
			Result<ListingCursors::OpenListing, Error> next = cursors.Find(listing.Cursor);
			if (!next)
			{
				LOG_ERROR("handler read: the NEXT cannot find its listing: %e", next.Error());
				return false;
			}
			listing = next.Value();
		}
		return true;
	}

	static BOOL TestRequestParsing()
	{
		BOOL allPassed = true;
		UINT8 bytes[64];
		ListingRequest request;

		// OPEN: [1][maxEntries:u32 LE] — 16384 is what the C2 asks for (0x00 0x40 0x00 0x00).
		{
			const UINT8 block[5] = {1, 0x00, 0x40, 0x00, 0x00};
			USIZE length = BuildRequest("C:\\wide\\", block, sizeof(block), Span<UINT8>(bytes));
			if (!PagedListing::ParseRequest(bytes, length, request) || request.Block != ListingBlock::Open ||
				request.MaxEntries != 16384 || request.Cursor != 0)
			{
				LOG_ERROR("OPEN request parsed wrong (block %u, max %u, cursor %016lx)",
						  (UINT32)request.Block, request.MaxEntries, request.Cursor);
				allPassed = false;
			}
		}
		// NEXT: [2][cursor:u64 LE] — the root's empty path carries it too.
		{
			const UINT8 block[9] = {2, 0x78, 0x56, 0x34, 0x12, 0xEF, 0xCD, 0xAB, 0x90};
			USIZE length = BuildRequest("", block, sizeof(block), Span<UINT8>(bytes));
			if (!PagedListing::ParseRequest(bytes, length, request) || request.Block != ListingBlock::Next ||
				request.Cursor != 0x90ABCDEF12345678ull || request.MaxEntries != 0)
			{
				LOG_ERROR("NEXT request parsed wrong (block %u, cursor %016lx)",
						  (UINT32)request.Block, request.Cursor);
				allPassed = false;
			}
		}
		// CLOSE: [3][cursor:u64 LE]
		{
			const UINT8 block[9] = {3, 1, 0, 0, 0, 0, 0, 0, 0xFF};
			USIZE length = BuildRequest("C:\\wide\\", block, sizeof(block), Span<UINT8>(bytes));
			if (!PagedListing::ParseRequest(bytes, length, request) || request.Block != ListingBlock::Close ||
				request.Cursor != 0xFF00000000000001ull)
			{
				LOG_ERROR("CLOSE request parsed wrong (block %u, cursor %016lx)",
						  (UINT32)request.Block, request.Cursor);
				allPassed = false;
			}
		}
		// Malformed: no block at all (a request from before the block existed).
		{
			USIZE length = BuildRequest("C:\\wide\\", nullptr, 0, Span<UINT8>(bytes));
			// The tag of a malformed request reads as 0 (none), never as the
			// block parsed before it.
			if (PagedListing::ParseRequest(bytes, length, request) || (UINT32)request.Block != 0)
			{
				LOG_ERROR("a request without a block must be malformed");
				allPassed = false;
			}
		}
		// Malformed: an empty request.
		if (PagedListing::ParseRequest(bytes, 0, request))
		{
			LOG_ERROR("an empty request must be malformed");
			allPassed = false;
		}
		// Malformed: a block too short for what it names.
		{
			const UINT8 openOnly[1] = {1};
			if (PagedListing::ParseRequest(bytes, BuildRequest("", openOnly, sizeof(openOnly), Span<UINT8>(bytes)), request))
			{
				LOG_ERROR("an OPEN without its count must be malformed");
				allPassed = false;
			}
			const UINT8 shortNext[5] = {2, 1, 2, 3, 4};
			if (PagedListing::ParseRequest(bytes, BuildRequest("", shortNext, sizeof(shortNext), Span<UINT8>(bytes)), request))
			{
				LOG_ERROR("a NEXT without its whole cursor must be malformed");
				allPassed = false;
			}
		}
		// Malformed: a block tag nothing knows.
		{
			const UINT8 unknown[9] = {7, 0, 0, 0, 0, 0, 0, 0, 0};
			if (PagedListing::ParseRequest(bytes, BuildRequest("", unknown, sizeof(unknown), Span<UINT8>(bytes)), request))
			{
				LOG_ERROR("an unknown block must be malformed");
				allPassed = false;
			}
		}
		return allPassed;
	}

	static BOOL TestEntryClamp()
	{
		BOOL allPassed = true;
		// The page the C2 asks for is honored as is; 0 and anything above the ceiling
		// become the ceiling, so a page is never empty and never unbounded.
		if (PagedListing::ClampMaxEntries(16384) != 16384 || PagedListing::ClampMaxEntries(1) != 1 ||
			PagedListing::ClampMaxEntries(0) != PagedListing::MaxEntriesCeiling ||
			PagedListing::ClampMaxEntries(0xFFFFFFFFu) != PagedListing::MaxEntriesCeiling ||
			PagedListing::ClampMaxEntries(PagedListing::MaxEntriesCeiling) != PagedListing::MaxEntriesCeiling)
		{
			LOG_ERROR("entry clamp is wrong");
			allPassed = false;
		}
		return allPassed;
	}

	static BOOL TestCompactToWholeListing()
	{
		// A complete OPEN page is the whole directory: [status][count][format 4][cursor]
		// [flags 0][entries] becomes [status][count][format 3][entries] — WireListing's frame.
		static const CHAR page[26] = {0, 0, 0, 0, 2, 0, 0, 0, 4, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 0, 0, 0, 0, 'a', 'b'};
		static const CHAR expected[14] = {0, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 'a', 'b'};
		Buffer<CHAR> out;
		if (!out.Init(sizeof(page)))
			return false;
		Memory::Copy(out.Data, page, sizeof(page));
		out.Size = sizeof(page);
		PagedListing::CompactToWholeListing(out);
		return out.Size == sizeof(expected) && SameBytes(out.Data, out.Size, expected, sizeof(expected), "compacted page");
	}

	static BOOL TestCursorTable()
	{
		BOOL allPassed = true;
		if (!MakeFixture())
			return false;
		ListingCursors cursors;
		WCHAR path[64];
		RootPath(Span<WCHAR>(path));

		// Every slot holds a listing; the cursors are non-zero and distinct.
		UINT64 cursor[5];
		for (USIZE i = 0; i < ListingCursors::Capacity; i++)
		{
			Result<ListingCursors::OpenListing, Error> opened = cursors.Open(path, 16384);
			if (!opened)
			{
				// Nothing below may run: the cursors of the slots not filled yet are unset.
				LOG_ERROR("cursor table: open %zu failed: %e", i, opened.Error());
				return RemoveFixture() && false;
			}
			cursor[i] = opened.Value().Cursor;
			if (cursor[i] == 0 || opened.Value().MaxEntries != 16384 || opened.Value().Iterator == nullptr)
			{
				LOG_ERROR("cursor table: open %zu returned an empty listing", i);
				allPassed = false;
			}
			for (USIZE k = 0; k < i; k++)
			{
				if (cursor[k] == cursor[i])
				{
					LOG_ERROR("cursor table: two listings share a cursor");
					allPassed = false;
				}
			}
		}
		if (cursors.OpenCount() != ListingCursors::Capacity)
		{
			LOG_ERROR("cursor table: expected %zu open, found %zu", (USIZE)ListingCursors::Capacity, cursors.OpenCount());
			allPassed = false;
		}
		// Asking for a page keeps a listing alive: the first one is read again, so the
		// SECOND is now the one read longest ago — it is what the fifth OPEN evicts.
		if (!cursors.Find(cursor[0]))
		{
			LOG_ERROR("cursor table: find of an open listing failed");
			allPassed = false;
		}
		UINT64 fifthCursor = 0;
		Result<ListingCursors::OpenListing, Error> fifth = cursors.Open(path, 8);
		if (!fifth)
		{
			LOG_ERROR("cursor table: the fifth open failed: %e", fifth.Error());
			allPassed = false;
		}
		else
		{
			fifthCursor = fifth.Value().Cursor;
			if (fifth.Value().MaxEntries != 8)
			{
				LOG_ERROR("cursor table: a listing lost the page size its OPEN asked for");
				allPassed = false;
			}
		}
		if (cursors.Find(cursor[1]))
		{
			LOG_ERROR("cursor table: the listing read longest ago was not evicted");
			allPassed = false;
		}
		if (!cursors.Find(cursor[0]) || !cursors.Find(cursor[3]))
		{
			LOG_ERROR("cursor table: a listing that was read recently was evicted");
			allPassed = false;
		}
		// A cursor nothing issued is refused as a malformed command.
		Result<ListingCursors::OpenListing, Error> stranger = cursors.Find(0x123456789ABCDEF0ull);
		if (stranger || stranger.Error().Code != Error::Command_Invalid)
		{
			LOG_ERROR("cursor table: an unknown cursor must be Command_Invalid");
			allPassed = false;
		}
		// CLOSE frees its listing; an unknown cursor is ignored.
		cursors.Close(fifthCursor);
		cursors.Close(0x123456789ABCDEF0ull);
		// There is no idle timer: a listing nobody asks about stays open — the
		// panel closes it — until the session ends.
		if (cursors.OpenCount() != 3)
		{
			LOG_ERROR("cursor table: expected 3 open before the session end, found %zu", cursors.OpenCount());
			allPassed = false;
		}
		cursors.CloseAll();
		if (cursors.OpenCount() != 0)
		{
			LOG_ERROR("cursor table: CloseAll left %zu open", cursors.OpenCount());
			allPassed = false;
		}
		// The table is reusable after the session end drained it.
		Result<ListingCursors::OpenListing, Error> again = cursors.Open(path, 4);
		if (!again)
		{
			LOG_ERROR("cursor table: open after the table drained failed: %e", again.Error());
			allPassed = false;
		}
		cursors.CloseAll();
		if (cursors.OpenCount() != 0)
		{
			LOG_ERROR("cursor table: CloseAll left %zu open", cursors.OpenCount());
			allPassed = false;
		}
		return RemoveFixture() && allPassed;
	}

	static BOOL TestSmallDirectoryIsOneWholeFrame()
	{
		if (!MakeFixture())
			return false;
		ListingCursors cursors;
		ReadBack read;
		ListingLimits limits;
		Buffer<CHAR> reference;
		BOOL ok = WholeFrame(reference) && ReadLikeTheHandler(cursors, 16384, limits, read);
		if (ok)
		{
			if (read.Pages != 1 || read.Counts[0] != FixtureEntries || cursors.OpenCount() != 0)
			{
				LOG_ERROR("small directory: expected ONE complete page of %u entries, read %u pages (%u in the first); %zu listings open",
						  FixtureEntries, read.Pages, read.Counts[0], cursors.OpenCount());
				ok = false;
			}
			// Byte-identical to the one-frame listing's entries: nothing streams for an
			// ordinary folder, and the handler answers it as the ordinary frame.
			ok &= SameBytes(read.Assembled.Data, read.Assembled.Size,
							reference.Data + WireListing::HeaderSize, reference.Size - WireListing::HeaderSize,
							"small directory against the whole frame's entries");
		}
		cursors.CloseAll();
		return RemoveFixture() && ok;
	}

	static BOOL TestPagesReassembleToTheWholeFrame()
	{
		if (!MakeFixture())
			return false;
		ListingCursors cursors;
		ReadBack read;
		ListingLimits limits;
		Buffer<CHAR> reference;
		BOOL ok = WholeFrame(reference) && ReadLikeTheHandler(cursors, 2, limits, read);
		if (ok)
		{
			// Two entries a page: the six-entry fixture fills three pages exactly — and a page
			// cut at its limit cannot know the directory ended, so a fourth, empty, page says so.
			if (read.Pages != 4 || read.Counts[0] != 2 || read.Counts[1] != 2 || read.Counts[2] != 2 || read.Counts[3] != 0)
			{
				LOG_ERROR("reassemble: expected three pages of two and an empty last one, read %u pages (%u, %u, %u, %u)",
						  read.Pages, read.Pages > 0 ? read.Counts[0] : 0, read.Pages > 1 ? read.Counts[1] : 0,
						  read.Pages > 2 ? read.Counts[2] : 0, read.Pages > 3 ? read.Counts[3] : 0);
				ok = false;
			}
			if (cursors.OpenCount() != 0)
			{
				LOG_ERROR("reassemble: the listing stayed open after its last page");
				ok = false;
			}
			// What the C2 reassembles from the pages is what one frame would have carried.
			ok &= SameBytes(read.Assembled.Data, read.Assembled.Size,
							reference.Data + WireListing::HeaderSize, reference.Size - WireListing::HeaderSize,
							"reassembled pages against the whole frame's entries");
		}
		cursors.CloseAll();
		return RemoveFixture() && ok;
	}

	static BOOL TestPageLimits()
	{
		if (!MakeFixture())
			return false;
		ListingCursors cursors;
		ReadBack read;
		// Every limit cut to the bone: a one-byte page ceiling and no time budget. A page
		// still holds its first entry — a listing always advances — one entry per page, and
		// one empty page to say the directory ended.
		ListingLimits limits;
		limits.MaxPageBytes = 1;
		limits.TimeBudgetNs = 0;
		Buffer<CHAR> reference;
		BOOL ok = WholeFrame(reference) && ReadLikeTheHandler(cursors, 16384, limits, read);
		if (ok)
		{
			BOOL oneEach = read.Pages == FixtureEntries + 1;
			for (UINT32 i = 0; oneEach && i < FixtureEntries; i++)
				oneEach = read.Counts[i] == 1;
			if (!oneEach || read.Counts[FixtureEntries] != 0)
			{
				LOG_ERROR("limits: expected %u pages of one entry and an empty last one, read %u pages (%u in the first)",
						  FixtureEntries, read.Pages, read.Pages > 0 ? read.Counts[0] : 0);
				ok = false;
			}
			ok &= SameBytes(read.Assembled.Data, read.Assembled.Size,
							reference.Data + WireListing::HeaderSize, reference.Size - WireListing::HeaderSize,
							"one-entry pages against the whole frame's entries");
		}
		cursors.CloseAll();
		return RemoveFixture() && ok;
	}

	/// A wire request: an ASCII path as UTF-16LE (one unit = two little-endian bytes —
	/// never the host's WCHAR, which may be 4 bytes wide), its terminator, then the block.
	static USIZE BuildRequest(const CHAR *path, const UINT8 *block, USIZE blockLength, Span<UINT8> out)
	{
		USIZE length = 0;
		for (USIZE i = 0; path[i] != '\0' && length + 2 <= out.Size(); i++)
		{
			out[length++] = (UINT8)path[i];
			out[length++] = 0;
		}
		if (length + 2 > out.Size())
			return 0;
		out[length++] = 0; // the terminator
		out[length++] = 0;
		for (USIZE i = 0; i < blockLength && length < out.Size(); i++)
			out[length++] = block[i];
		return length;
	}
};
