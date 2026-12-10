/**
 * @file listing_cursors.h
 * @brief The listings the C2 is reading page by page
 *
 * @details Every page of a directory too big for one reply is one round trip:
 * the panel asks for the next page by the CURSOR the page before it carried.
 * A cursor is this table's random 64-bit id of one open DirectoryIterator. The
 * table is small on purpose — a directory handle left open would keep a
 * removable volume from ejecting — and the PANEL owns every listing's end: it
 * sends CLOSE for a listing it stops reading, the listing ends with its last
 * page, a page fails, it is the one read longest ago when a fifth listing
 * opens, or the WebSocket session ends. There is no idle timer: a listing
 * nobody closes stays open, by contract it is the panel that closes it.
 *
 * Lives in the platform layer (not src/beacon) because the test binary swaps
 * the app layer out under BUILD_TESTS — here the table compiles into both and
 * its tests run on every host.
 */

#pragma once

#include "core/types/error.h"
#include "core/types/result.h"
#include "core/types/span.h"
#include "platform/fs/directory_iterator.h"
#include "platform/system/random.h"

class ListingCursors
{
public:
	/// Listings open at once; a further OPEN evicts the one read longest ago.
	static constexpr USIZE Capacity = 4;

	/// An open listing, as its next page needs it.
	struct OpenListing
	{
		DirectoryIterator *Iterator; ///< positioned after the entry the last page ended with
		UINT64 Cursor;				 ///< its id — every page carries it, the next request names it
		UINT32 MaxEntries;			 ///< the page size its OPEN asked for
	};

	ListingCursors() = default;

	~ListingCursors() { CloseAll(); }

	ListingCursors(const ListingCursors &) = delete;
	ListingCursors &operator=(const ListingCursors &) = delete;

	/**
	 * @brief Start reading a directory
	 * @param path Null-terminated native directory path
	 * @param maxEntries Entries its pages hold at most (already clamped)
	 * @return The new listing (iterator, cursor, page size), or the directory's open error
	 * @note When every slot is busy the listing read longest ago is evicted.
	 */
	[[nodiscard]] Result<OpenListing, Error> Open(PCWCHAR path, UINT32 maxEntries)
	{
		Result<DirectoryIterator, Error> created = DirectoryIterator::Create(path);
		if (!created)
			return Result<OpenListing, Error>::Err(created.Error());
		// Opened before anything is evicted: a failed OPEN costs no other listing.
		Slot &slot = FreeOrOldest();
		Release(slot);
		new ((PVOID)slot.Storage) DirectoryIterator(static_cast<DirectoryIterator &&>(created.Value()));
		slot.Id = MintId();
		slot.MaxEntries = maxEntries;
		slot.LastUsed = ++useSerial;
		slot.InUse = true;
		return Result<OpenListing, Error>::Ok(View(slot));
	}

	/**
	 * @brief An open listing, for its next page
	 * @param cursor The id the listing's last page carried
	 * @return The listing and its iterator; Err with Command_Invalid when no open
	 *         listing has this id (closed, evicted — or never issued by this process)
	 * @note Asking for a page counts as using the listing.
	 */
	[[nodiscard]] Result<OpenListing, Error> Find(UINT64 cursor)
	{
		Slot *slot = At(cursor);
		if (slot == nullptr)
			return Result<OpenListing, Error>::Err(Error(Error::Command_Invalid));
		slot->LastUsed = ++useSerial;
		return Result<OpenListing, Error>::Ok(View(*slot));
	}

	/// Close one listing (the panel's CLOSE, a page that ended or failed it). An unknown id is ignored.
	VOID Close(UINT64 cursor)
	{
		Slot *slot = At(cursor);
		if (slot != nullptr)
			Release(*slot);
	}

	/// Close every listing — the WebSocket session ended; the panel's cursors die with it.
	VOID CloseAll()
	{
		for (USIZE i = 0; i < Capacity; i++)
			Release(slots[i]);
	}

	/// Listings open right now.
	USIZE OpenCount() const
	{
		USIZE count = 0;
		for (USIZE i = 0; i < Capacity; i++)
			count += slots[i].InUse ? 1 : 0;
		return count;
	}

private:
	/// One listing. The iterator is move-only and never heap-allocated, so it
	/// lives in the slot's own aligned storage, constructed and destroyed in place.
	struct Slot
	{
		alignas(DirectoryIterator) UINT8 Storage[sizeof(DirectoryIterator)];
		UINT64 Id = 0;
		UINT32 MaxEntries = 0;
		UINT64 LastUsed = 0; ///< order of last use — decides which listing an eviction takes
		BOOL InUse = false;

		DirectoryIterator &Iter() { return *reinterpret_cast<DirectoryIterator *>(Storage); }
	};

	Slot slots[Capacity];
	Random random;
	UINT64 useSerial = 0;

	static OpenListing View(Slot &slot)
	{
		OpenListing listing;
		listing.Iterator = &slot.Iter();
		listing.Cursor = slot.Id;
		listing.MaxEntries = slot.MaxEntries;
		return listing;
	}

	Slot *At(UINT64 cursor)
	{
		for (USIZE i = 0; i < Capacity; i++)
		{
			if (slots[i].InUse && slots[i].Id == cursor)
				return &slots[i];
		}
		return nullptr;
	}

	/// Close the listing in this slot, if any; the storage is free for the next one.
	VOID Release(Slot &slot)
	{
		if (!slot.InUse)
			return;
		slot.Iter().~DirectoryIterator(); // closes the directory handle
		slot.InUse = false;
		slot.Id = 0;
	}

	Slot &FreeOrOldest()
	{
		Slot *oldest = &slots[0];
		for (USIZE i = 0; i < Capacity; i++)
		{
			if (!slots[i].InUse)
				return slots[i];
			if (slots[i].LastUsed < oldest->LastUsed)
				oldest = &slots[i];
		}
		return *oldest;
	}

	/// A cursor is unguessable and never one an open listing already holds.
	UINT64 MintId()
	{
		UINT64 id = 0;
		do
		{
			random.GetArray(Span<UINT8>((UINT8 *)&id, sizeof(id)));
		} while (id == 0 || At(id) != nullptr);
		return id;
	}
};
