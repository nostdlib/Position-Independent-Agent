/**
 * @file wire_file_commands.h
 * @brief Request layouts of the write-side file commands — PutFileContent (0x0D),
 *        CreateDirectory (0x0E), DeleteDirectory (0x0F) and DeleteFile (0x10).
 *
 * @details The payload of a command starts at an odd address (it follows
 *          [opcode][corrId:u32le]), so every multi-byte field is read byte by
 *          byte into an aligned copy, never loaded in place. Lives in the
 *          platform layer — like wire_listing.h and paged_listing.h — so the
 *          test binary (which swaps src/beacon out) can cover the parsing.
 */

#pragma once

#include "core/memory/memory.h"
#include "core/types/error.h"
#include "core/types/result.h"
#include "platform/fs/file.h"

/// Largest data span one file command carries or reads — a ceiling, not a
/// chunking protocol. For a write it REJECTS the command (never clamps: a
/// clamped write would silently store partial data); for a read it clamps.
constexpr UINT64 FILE_COMMAND_MAX_CHUNK_SIZE = 16 * 1024 * 1024;

/**
 * @brief One PutFileContent request:
 *        `[size:u64 LE][offset:u64 LE][mode:u8][CHAR16 path, NUL-terminated][data: size bytes]`.
 *
 * @details `mode` carries the File::Open flags the agent already defines
 *          (ModeWrite | ModeAppend | ModeCreate | ModeTruncate), so the C2 says
 *          whether a missing file is created and whether an existing one is
 *          truncated. `size` must equal the data bytes actually present.
 */
struct FileWriteRequest
{
	UINT64 Size;      ///< Declared data byte count
	UINT64 Offset;    ///< Absolute write offset (ignored by ModeAppend)
	INT32 Mode;       ///< File::Open flags, masked to ModeMask
	USIZE PathOffset; ///< Payload offset of the NUL-terminated CHAR16 path
	USIZE DataOffset; ///< Payload offset of the data
	USIZE DataLength; ///< Data bytes present

	/// `[size][offset][mode]` — everything before the path.
	static constexpr USIZE HeaderSize = sizeof(UINT64) + sizeof(UINT64) + sizeof(UINT8);
	/// The open-mode flags a write may carry.
	static constexpr INT32 ModeMask = File::ModeWrite | File::ModeAppend | File::ModeCreate | File::ModeTruncate;

	/**
	 * @brief Validates and splits a PutFileContent payload.
	 * @param payload The command payload (after [opcode][corrId]).
	 * @param length Payload bytes.
	 * @return The request fields, or Error::Command_Invalid when the frame is
	 *         truncated, carries an empty path or no terminator, names a mode
	 *         without Write or Append, or names a truncate the request could not
	 *         follow through: without Write (the file would be emptied by a
	 *         request that then fails to write), together with Append (the
	 *         truncate lands before an append positioning that can still fail),
	 *         or at a non-zero offset (the truncate would land before a seek that
	 *         can still fail — chunk 0 truncates at offset 0); also when it
	 *         declares a size that differs from the data present, or exceeds
	 *         FILE_COMMAND_MAX_CHUNK_SIZE.
	 */
	[[nodiscard]] static Result<FileWriteRequest, Error> Parse(const UINT8 *payload, USIZE length)
	{
		if (length < HeaderSize + sizeof(CHAR16))
			return Result<FileWriteRequest, Error>::Err(Error(Error::Command_Invalid));

		FileWriteRequest request = {};
		Memory::Copy(&request.Size, payload, sizeof(UINT64));
		Memory::Copy(&request.Offset, payload + sizeof(UINT64), sizeof(UINT64));
		const UINT8 modeByte = payload[2 * sizeof(UINT64)];
		request.Mode = static_cast<INT32>(modeByte) & ModeMask;
		if ((request.Mode & (File::ModeWrite | File::ModeAppend)) == 0)
			return Result<FileWriteRequest, Error>::Err(Error(Error::Command_Invalid));
		if ((request.Mode & File::ModeTruncate) != 0 &&
		    ((request.Mode & File::ModeWrite) == 0 || (request.Mode & File::ModeAppend) != 0 || request.Offset != 0))
		{
			return Result<FileWriteRequest, Error>::Err(Error(Error::Command_Invalid));
		}

		// The path ends at the first all-zero CHAR16 unit; the data follows it.
		request.PathOffset = HeaderSize;
		const USIZE maxUnits = (length - HeaderSize) / sizeof(CHAR16);
		USIZE units = 0;
		while (units < maxUnits && (payload[HeaderSize + units * 2] | payload[HeaderSize + units * 2 + 1]) != 0)
			units++;
		if (units == 0 || units >= maxUnits)
			return Result<FileWriteRequest, Error>::Err(Error(Error::Command_Invalid)); // empty path or no terminator

		request.DataOffset = HeaderSize + (units + 1) * sizeof(CHAR16);
		request.DataLength = length - request.DataOffset;
		if (request.DataLength != request.Size || request.Size > FILE_COMMAND_MAX_CHUNK_SIZE)
			return Result<FileWriteRequest, Error>::Err(Error(Error::Command_Invalid));
		return Result<FileWriteRequest, Error>::Ok(request);
	}
};

/**
 * @brief One DeleteDirectory request: `[CHAR16 path, NUL-terminated][flags:u8]`.
 *
 * @details The flags byte is always present: bit 0 (Recursive) removes the whole
 *          tree, its absence (zero) is the empty-directory delete.
 */
struct DeleteDirectoryRequest
{
	UINT8 Flags;   ///< Bit 0 = Recursive
	USIZE PathEnd; ///< Payload offset just past the path's terminator

	/// Flags bit: remove everything under the directory, not only an empty one.
	static constexpr UINT8 Recursive = 0x01;

	/**
	 * @brief Validates a DeleteDirectory payload and locates its flags byte.
	 * @return The request, or Error::Command_Invalid when the path is empty, carries
	 *         no terminator, or the trailing bytes are not exactly one flags byte.
	 */
	[[nodiscard]] static Result<DeleteDirectoryRequest, Error> Parse(const UINT8 *payload, USIZE length)
	{
		if (length < sizeof(CHAR16) + sizeof(UINT8))
			return Result<DeleteDirectoryRequest, Error>::Err(Error(Error::Command_Invalid));

		const USIZE maxUnits = (length - sizeof(UINT8)) / sizeof(CHAR16);
		USIZE units = 0;
		while (units < maxUnits && (payload[units * 2] | payload[units * 2 + 1]) != 0)
			units++;
		const USIZE pathEnd = (units + 1) * sizeof(CHAR16);
		if (units == 0 || units >= maxUnits || length - pathEnd != sizeof(UINT8))
			return Result<DeleteDirectoryRequest, Error>::Err(Error(Error::Command_Invalid));

		DeleteDirectoryRequest request = {};
		request.PathEnd = pathEnd;
		request.Flags = payload[pathEnd];
		return Result<DeleteDirectoryRequest, Error>::Ok(request);
	}
};

/**
 * @brief One bare-path request (CreateDirectory 0x0E, DeleteFile 0x10):
 *        `[CHAR16 path, NUL-terminated]` — exactly that.
 *
 * @details A frame with no terminator, or with bytes after it, is malformed
 *          rather than a shorter path: acting on the prefix would delete or
 *          create whatever the first NUL happens to name.
 */
struct PathRequest
{
	USIZE PathEnd; ///< Payload offset just past the path's terminator

	/**
	 * @brief Validates a bare-path payload.
	 * @return The request, or Error::Command_Invalid when the path is empty,
	 *         carries no terminator, or anything follows the terminator.
	 */
	[[nodiscard]] static Result<PathRequest, Error> Parse(const UINT8 *payload, USIZE length)
	{
		if (length < 2 * sizeof(CHAR16))
			return Result<PathRequest, Error>::Err(Error(Error::Command_Invalid));

		const USIZE maxUnits = length / sizeof(CHAR16);
		USIZE units = 0;
		while (units < maxUnits && (payload[units * 2] | payload[units * 2 + 1]) != 0)
			units++;
		const USIZE pathEnd = (units + 1) * sizeof(CHAR16);
		if (units == 0 || units >= maxUnits || length != pathEnd)
			return Result<PathRequest, Error>::Err(Error(Error::Command_Invalid)); // empty, unterminated, or trailing bytes

		PathRequest request = {};
		request.PathEnd = pathEnd;
		return Result<PathRequest, Error>::Ok(request);
	}
};
