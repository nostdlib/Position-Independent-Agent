/**
 * @file paged_listing.h
 * @brief Paged directory-listing writer and ListDirectory request parser
 *
 * @details A directory too big for one reply is listed PAGE by PAGE. The
 * request carries a one-byte block after its path — OPEN a listing and answer
 * its first page, NEXT continue a listing by its cursor, CLOSE release one —
 * and a page is
 * [status:u32 = 0][entryCount:u32][formatWord:u32 = 4][cursor:u64]
 * [flags:u32][entry...]: the cursor names the listing on the next request and
 * flags bit 0 says more entries follow. A page stops at the entry count the
 * panel asked for, its byte ceiling, or a time budget — whichever comes first
 * after at least one entry, so a slow phone (one COM round trip per object)
 * never outruns the reply and a listing always advances. A page cut at its
 * entry limit cannot know whether the directory ended: a listing that fills
 * its last page exactly is ended by one more, empty, page. A directory that
 * ENDS inside the OPEN's own page answers as the whole listing instead
 * (format word 3, byte-identical to WireListing::Encode's frame), so nothing
 * streams for an ordinary folder.
 *
 * Lives in the platform layer (not src/beacon) because the test binary swaps
 * the app layer out under BUILD_TESTS — here the writer compiles into both and
 * its tests run on every host.
 *
 * @see C2 Features/Operations/FileSystem/DirEntry.cs (ParseListingPage) — the
 * parsing half; the two must stay byte-compatible.
 */

#pragma once

#include "core/containers/buffer.h"
#include "core/string/string.h"
#include "core/types/error.h"
#include "core/types/result.h"
#include "core/types/span.h"
#include "platform/fs/directory_iterator.h"
#include "platform/fs/wire_listing.h"
#include "platform/system/date_time.h"

/// The in-band format word of one PAGE of a larger listing (wire_listing.h holds the whole-directory word).
constexpr UINT32 LISTING_PAGE_FORMAT_WORD = 4;

/// flags bit 0 of a page: the directory did NOT end inside it.
constexpr UINT32 LISTING_PAGE_HAS_MORE = 1;

/// [status:u32][entryCount:u32][formatWord:u32][cursor:u64][flags:u32]
constexpr USIZE LISTING_PAGE_HEADER_SIZE = 24;

/// The request's block, after the path's terminator.
enum class ListingBlock : UINT8
{
	Open = 1,  ///< start a listing: [1][maxEntries:u32 LE]
	Next = 2,  ///< continue a listing: [2][cursor:u64 LE]
	Close = 3, ///< release a listing: [3][cursor:u64 LE]
};

/// One parsed ListDirectory request.
struct ListingRequest
{
	ListingBlock Block;	 ///< what the request asks for
	UINT32 MaxEntries;	 ///< Open: the page size the panel asks for (0 for the others)
	UINT64 Cursor;		 ///< Next / Close: the listing's id (0 for Open)
};

/// Where one page stops growing.
struct ListingLimits
{
	UINT32 MaxEntries = 16384;					 ///< entries one page holds at most
	USIZE MaxPageBytes = 1024 * 1024;			 ///< entry bytes one page holds at most (the header excluded)
	UINT64 TimeBudgetNs = 5ull * 1000000000ull; ///< how long one page may keep reading the directory
};

/// What WritePage produced.
struct ListingPage
{
	UINT32 Count;  ///< entries written into the page
	BOOL HasMore;  ///< the directory did NOT end inside the page
};

/// @brief Static paged-listing helpers
class PagedListing
{
public:
	/// An OPEN's entry count is clamped into 1..this, so a page always advances
	/// and a hostile request cannot demand an unbounded page.
	static constexpr UINT32 MaxEntriesCeiling = 65536;

	/**
	 * @brief Parse the block that follows a ListDirectory request's path
	 * @param bytes The request payload: UTF-16LE path, terminator, block
	 * @param byteLength Its byte length
	 * @param out Receives the block tag and its values
	 * @return true when the request names a block it fully carries; false when
	 *         it carries none, too few bytes for the one it names, or an
	 *         unknown tag — the command is malformed
	 * @note @p out is cleared first (Block 0 = no block), so a caller may log
	 *       the tag a malformed request carried without reading an unset value.
	 * @note The path is scanned unit by unit from single bytes: the payload
	 *       starts at an odd address (after [opcode][corrId]), which a wide
	 *       load would fault on strict-alignment targets.
	 */
	[[nodiscard]] static BOOL ParseRequest(const UINT8 *bytes, USIZE byteLength, ListingRequest &out)
	{
		out.Block = (ListingBlock)0;
		out.MaxEntries = 0;
		out.Cursor = 0;
		USIZE units = 0;
		while ((units + 1) * sizeof(CHAR16) <= byteLength && (bytes[units * 2] | bytes[units * 2 + 1]) != 0)
			units++;
		const USIZE pathBytes = (units + 1) * sizeof(CHAR16);
		if (pathBytes > byteLength || byteLength - pathBytes < 1)
			return false;
		const UINT8 *block = bytes + pathBytes;
		const USIZE blockLength = byteLength - pathBytes;
		switch (block[0])
		{
		case (UINT8)ListingBlock::Open:
			if (blockLength < 5)
				return false;
			out.Block = ListingBlock::Open;
			out.MaxEntries = LoadU32(block + 1);
			return true;
		case (UINT8)ListingBlock::Next:
		case (UINT8)ListingBlock::Close:
			if (blockLength < 9)
				return false;
			out.Block = (ListingBlock)block[0];
			out.Cursor = LoadU64(block + 1);
			return true;
		default:
			out.Block = (ListingBlock)block[0];
			return false;
		}
	}

	/// The page size actually honored for an OPEN: never 0, never above the ceiling.
	static constexpr UINT32 ClampMaxEntries(UINT32 requested) noexcept
	{
		return requested == 0 || requested > MaxEntriesCeiling ? MaxEntriesCeiling : requested;
	}

	/// "." and ".." are never listed.
	static BOOL IsDotEntry(const DirectoryEntry &entry)
	{
		return StringUtils::Equals((PWCHAR)entry.Name, (const WCHAR *)L".") ||
			   StringUtils::Equals((PWCHAR)entry.Name, (const WCHAR *)L"..");
	}

	/**
	 * @brief Read the next page of a listing straight from the iterator
	 * @param iter The listing's iterator, positioned after its last sent entry
	 * @param maxEntries Entries this page holds at most (already clamped)
	 * @param cursor The listing's id, written into the page header
	 * @param enc What the entry timestamps hold on this platform
	 * @param limits Where the page stops growing
	 * @param out Receives the page frame (Size = header + entries)
	 * @return The page's entry count and whether more follow; Err carrying the
	 *         iteration or allocation error — nothing is answered from a page
	 *         that failed, a listing is never a truncated success
	 * @note On an error the caller must close the listing: its iterator may sit
	 *       on a volume that is gone.
	 */
	[[nodiscard]] static Result<ListingPage, Error> WritePage(DirectoryIterator &iter, UINT32 maxEntries, UINT64 cursor,
															   ListingTimeEncoding enc, const ListingLimits &limits,
															   Buffer<CHAR> &out)
	{
		// A small start with doubling growth: an ordinary folder answers in one allocation.
		Result<VOID, Error> init = out.Init(LISTING_PAGE_HEADER_SIZE + 4096);
		if (!init)
			return Result<ListingPage, Error>::Err(init.Error());
		out.Size = LISTING_PAGE_HEADER_SIZE; // the header is written once the page's shape is known

		UINT32 count = 0;
		BOOL complete = false;
		UINT64 startedNs = DateTime::GetMonotonicNanoseconds();
		while (true)
		{
			Result<VOID, Error> next = iter.Next();
			if (!next)
			{
				// The clean end is a sentinel, not a failure. Anything else (volume
				// removed, access revoked mid-read) is a REAL error.
				const Error &error = next.Error();
				if (error.Platform != Error::PlatformKind::Runtime || error.Code != Error::Fs_NoMoreEntries)
					return Result<ListingPage, Error>::Err(error);
				complete = true;
				break;
			}
			if (IsDotEntry(iter.Get()))
				continue;
			Result<VOID, Error> appended = Append(out, iter.Get(), enc);
			if (!appended)
				return Result<ListingPage, Error>::Err(appended.Error());
			count++;
			// A page always holds at least one entry, however slow the directory or
			// long the name — only then do the limits cut it.
			if (count >= maxEntries || out.Size - LISTING_PAGE_HEADER_SIZE >= limits.MaxPageBytes ||
				DateTime::GetMonotonicNanoseconds() - startedNs >= limits.TimeBudgetNs)
				break;
		}

		WireListing::StoreU32(out.Data + 0, 0); // status = success (StatusCode lives in the beacon layer)
		WireListing::StoreU32(out.Data + 4, count);
		WireListing::StoreU32(out.Data + 8, LISTING_PAGE_FORMAT_WORD);
		WireListing::StoreU64(out.Data + 12, cursor);
		WireListing::StoreU32(out.Data + 20, complete ? 0 : LISTING_PAGE_HAS_MORE);
		ListingPage page;
		page.Count = count;
		page.HasMore = !complete;
		return Result<ListingPage, Error>::Ok(page);
	}

	/**
	 * @brief Turn a page that ended the directory into the whole-directory frame
	 * @param out A complete OPEN page (HasMore false); its cursor and flags drop out
	 * @note [status][count][format 3][entries] — exactly what WireListing::Encode
	 *       emits, so every reader of a complete listing parses it unchanged.
	 */
	static VOID CompactToWholeListing(Buffer<CHAR> &out)
	{
		USIZE entries = out.Size - LISTING_PAGE_HEADER_SIZE;
		// Overlapping move towards the front: a plain forward byte copy.
		for (USIZE i = 0; i < entries; i++)
			out.Data[WireListing::HeaderSize + i] = out.Data[LISTING_PAGE_HEADER_SIZE + i];
		WireListing::StoreU32(out.Data + 8, LISTING_FORMAT_WORD);
		out.Size = WireListing::HeaderSize + entries;
	}

private:
	PagedListing() = delete; // static-only

	/// Little-endian wire reads — byte-wise, alignment- and endian-safe.
	static constexpr UINT32 LoadU32(const UINT8 *p) noexcept
	{
		return (UINT32)p[0] | ((UINT32)p[1] << 8) | ((UINT32)p[2] << 16) | ((UINT32)p[3] << 24);
	}
	static constexpr UINT64 LoadU64(const UINT8 *p) noexcept
	{
		UINT64 value = 0;
		for (USIZE i = 0; i < 8; i++)
			value |= (UINT64)p[i] << (8 * i);
		return value;
	}

	/// Append one entry's wire bytes. AppendEntry writes nothing unless the
	/// WHOLE entry fits, so a full buffer is grown and the same entry written again.
	[[nodiscard]] static Result<VOID, Error> Append(Buffer<CHAR> &out, const DirectoryEntry &entry, ListingTimeEncoding enc)
	{
		USIZE offset = out.Size;
		Result<VOID, Error> written = WireListing::AppendEntry(out.Data, offset, out.Capacity, entry, enc);
		if (!written)
		{
			// Every entry fits this: the largest name plus the fixed-shape fields.
			Result<VOID, Error> reserve = out.Reserve(WireListing::MaxNameBytes + 32);
			if (!reserve)
				return reserve;
			offset = out.Size;
			written = WireListing::AppendEntry(out.Data, offset, out.Capacity, entry, enc);
			if (!written)
				return written;
		}
		out.Size = offset;
		return Result<VOID, Error>::Ok();
	}
};
