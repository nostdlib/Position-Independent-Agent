/**
 * @file wire_file_commands_tests.h
 * @brief Tests for the write-side command request parsers (wire_file_commands.h).
 *
 * @details Pure logic — no syscalls, runs on every arch. Every frame is built
 *          through one helper with an optional leading pad byte so the payload
 *          under test starts at an ODD address, exactly as it does on the wire
 *          after [opcode][corrId].
 */

#pragma once

#include "lib/runtime.h"
#include "tests.h"
#include "platform/fs/wire_file_commands.h"

class WireFileCommandTests
{
public:
	static BOOL RunAll()
	{
		BOOL allPassed = true;

		LOG_INFO("Running Wire File Command Tests...");

		RunTest(allPassed, &TestWriteRequestLayout, "Write request: fields and data offset");
		RunTest(allPassed, &TestWriteRequestOddAddress, "Write request: odd payload address");
		RunTest(allPassed, &TestWriteRequestRejections, "Write request: malformed frames rejected");
		RunTest(allPassed, &TestWriteRequestModeMask, "Write request: mode masking");
		RunTest(allPassed, &TestWriteRequestCeiling, "Write request: data ceiling");
		RunTest(allPassed, &TestDeleteDirectoryRequest, "Delete directory request: flags and rejections");
		RunTest(allPassed, &TestPathRequest, "Bare path request: exactly one terminated path");

		if (allPassed)
			LOG_INFO("All Wire File Command tests passed!");
		else
			LOG_ERROR("Some Wire File Command tests failed!");

		return allPassed;
	}

private:
	/// Lays out `[size][offset][mode][CHAR16 path, NUL][data]` at buffer + pad.
	static USIZE BuildWrite(UINT8 *buffer, USIZE pad, UINT64 size, UINT64 offset, UINT8 mode, PCCHAR path, Span<const UINT8> data)
	{
		UINT8 *p = buffer + pad;
		for (USIZE i = 0; i < sizeof(UINT64); i++) p[i] = (UINT8)(size >> (8 * i));
		for (USIZE i = 0; i < sizeof(UINT64); i++) p[8 + i] = (UINT8)(offset >> (8 * i));
		p[16] = mode;
		USIZE at = FileWriteRequest::HeaderSize;
		for (USIZE i = 0; path[i]; i++)
		{
			p[at++] = (UINT8)path[i];
			p[at++] = 0;
		}
		p[at++] = 0;
		p[at++] = 0;
		for (USIZE i = 0; i < data.Size(); i++) p[at++] = data[i];
		return at;
	}

	static BOOL TestWriteRequestLayout()
	{
		UINT8 buffer[128];
		const UINT8 data[4] = {0x10, 0x20, 0x30, 0x40};
		// A later chunk of an upload: create|write at a running offset, no truncate.
		const USIZE length = BuildWrite(buffer, 0, 4, 0x1000, (UINT8)(File::ModeCreate | File::ModeWrite), "a.txt", Span<const UINT8>(data, 4));

		auto parsed = FileWriteRequest::Parse(buffer, length);
		if (!parsed) { LOG_ERROR("valid frame rejected: %e", parsed.Error()); return false; }
		const FileWriteRequest r = parsed.Value();
		if (r.Size != 4 || r.Offset != 0x1000) { LOG_ERROR("size/offset mismatch: %llu %llu", r.Size, r.Offset); return false; }
		if (r.Mode != (File::ModeCreate | File::ModeWrite)) { LOG_ERROR("mode mismatch: %d", r.Mode); return false; }
		if (r.PathOffset != 17) { LOG_ERROR("path offset %u", (UINT32)r.PathOffset); return false; }
		// "a.txt" is 5 units + terminator = 12 bytes, so the data starts at 29.
		if (r.DataOffset != 29 || r.DataLength != 4) { LOG_ERROR("data offset %u length %u", (UINT32)r.DataOffset, (UINT32)r.DataLength); return false; }
		for (USIZE i = 0; i < 4; i++)
			if (buffer[r.DataOffset + i] != data[i]) { LOG_ERROR("data byte %u differs", (UINT32)i); return false; }

		// The first chunk: create|write|truncate at offset 0 — the only place a truncate is valid.
		const USIZE first = BuildWrite(buffer, 0, 4, 0, (UINT8)(File::ModeCreate | File::ModeWrite | File::ModeTruncate), "a.txt", Span<const UINT8>(data, 4));
		auto firstParsed = FileWriteRequest::Parse(buffer, first);
		if (!firstParsed || firstParsed.Value().Mode != (File::ModeCreate | File::ModeWrite | File::ModeTruncate))
		{
			LOG_ERROR("the truncating first chunk rejected: %e", firstParsed.Error());
			return false;
		}

		// A zero-length chunk is the empty-file creation and must parse.
		const USIZE empty = BuildWrite(buffer, 0, 0, 0, (UINT8)(File::ModeCreate | File::ModeWrite), "empty.bin", Span<const UINT8>());
		auto emptyParsed = FileWriteRequest::Parse(buffer, empty);
		if (!emptyParsed || emptyParsed.Value().DataLength != 0 || emptyParsed.Value().DataOffset != empty)
		{
			LOG_ERROR("zero-length write rejected or mis-split");
			return false;
		}
		return true;
	}

	static BOOL TestWriteRequestOddAddress()
	{
		UINT8 buffer[129];
		const UINT8 data[3] = {1, 2, 3};
		const USIZE length = BuildWrite(buffer, 1, 3, 7, (UINT8)(File::ModeCreate | File::ModeWrite), "odd.dat", Span<const UINT8>(data, 3));

		auto parsed = FileWriteRequest::Parse(buffer + 1, length);
		if (!parsed) { LOG_ERROR("odd-address frame rejected: %e", parsed.Error()); return false; }
		const FileWriteRequest r = parsed.Value();
		if (r.Size != 3 || r.Offset != 7 || r.DataLength != 3) { LOG_ERROR("odd-address fields wrong"); return false; }
		for (USIZE i = 0; i < 3; i++)
			if ((buffer + 1)[r.DataOffset + i] != data[i]) { LOG_ERROR("odd-address data byte %u differs", (UINT32)i); return false; }
		return true;
	}

	static BOOL TestWriteRequestRejections()
	{
		UINT8 buffer[128];
		const UINT8 data[4] = {1, 2, 3, 4};
		const UINT8 good = (UINT8)(File::ModeCreate | File::ModeWrite);

		// Truncated prefix: shorter than [size][offset][mode] + one CHAR16.
		if (FileWriteRequest::Parse(buffer, FileWriteRequest::HeaderSize + 1))
		{
			LOG_ERROR("truncated prefix accepted");
			return false;
		}

		// size says 4, only 2 bytes of data follow.
		USIZE length = BuildWrite(buffer, 0, 4, 0, good, "f.txt", Span<const UINT8>(data, 2));
		if (FileWriteRequest::Parse(buffer, length)) { LOG_ERROR("size/data mismatch accepted"); return false; }

		// No terminator: the path runs to the end of the frame as "f.txtx".
		length = BuildWrite(buffer, 0, 0, 0, good, "f.txt", Span<const UINT8>());
		buffer[length - 2] = 'x';
		buffer[length - 1] = 0;
		if (FileWriteRequest::Parse(buffer, length)) { LOG_ERROR("unterminated path accepted"); return false; }

		// A terminator alone is not a path.
		length = BuildWrite(buffer, 0, 0, 0, good, "", Span<const UINT8>());
		if (FileWriteRequest::Parse(buffer, length)) { LOG_ERROR("empty path accepted"); return false; }

		// A mode with neither Write nor Append is not a write.
		length = BuildWrite(buffer, 0, 4, 0, (UINT8)File::ModeCreate, "f.txt", Span<const UINT8>(data, 4));
		if (FileWriteRequest::Parse(buffer, length)) { LOG_ERROR("create-only mode accepted"); return false; }
		length = BuildWrite(buffer, 0, 4, 0, 0, "f.txt", Span<const UINT8>(data, 4));
		if (FileWriteRequest::Parse(buffer, length)) { LOG_ERROR("zero mode accepted"); return false; }
		length = BuildWrite(buffer, 0, 4, 0, (UINT8)File::ModeRead, "f.txt", Span<const UINT8>(data, 4));
		if (FileWriteRequest::Parse(buffer, length)) { LOG_ERROR("read-only mode accepted"); return false; }

		// A truncate at a non-zero offset would empty the file before a seek that
		// can still fail: malformed, whatever else the mode carries.
		length = BuildWrite(buffer, 0, 4, 0x1000, (UINT8)(File::ModeCreate | File::ModeWrite | File::ModeTruncate), "f.txt", Span<const UINT8>(data, 4));
		if (FileWriteRequest::Parse(buffer, length)) { LOG_ERROR("truncate at a non-zero offset accepted"); return false; }
		length = BuildWrite(buffer, 0, 4, 1, (UINT8)(File::ModeWrite | File::ModeAppend | File::ModeTruncate), "f.txt", Span<const UINT8>(data, 4));
		if (FileWriteRequest::Parse(buffer, length)) { LOG_ERROR("append+truncate at a non-zero offset accepted"); return false; }

		// A truncate the request cannot follow through: with Append (the truncate
		// lands before an append positioning that can still fail, leaving an
		// emptied file) — which is also the only truncate without Write that gets
		// past the write-mode check above.
		length = BuildWrite(buffer, 0, 4, 0, (UINT8)(File::ModeAppend | File::ModeTruncate), "f.txt", Span<const UINT8>(data, 4));
		if (FileWriteRequest::Parse(buffer, length)) { LOG_ERROR("append+truncate at offset 0 accepted"); return false; }
		return true;
	}

	static BOOL TestWriteRequestModeMask()
	{
		UINT8 buffer[128];
		const UINT8 data[2] = {1, 2};

		// ModeRead | ModeBinary are not write flags: dropped, the write stays.
		USIZE length = BuildWrite(buffer, 0, 2, 0, (UINT8)(File::ModeRead | File::ModeWrite | File::ModeBinary), "m.bin", Span<const UINT8>(data, 2));
		auto parsed = FileWriteRequest::Parse(buffer, length);
		if (!parsed || parsed.Value().Mode != File::ModeWrite) { LOG_ERROR("mode not masked to the write flags"); return false; }

		// Append is a write mode of its own.
		length = BuildWrite(buffer, 0, 2, 99, (UINT8)(File::ModeAppend | File::ModeCreate), "m.bin", Span<const UINT8>(data, 2));
		parsed = FileWriteRequest::Parse(buffer, length);
		if (!parsed || parsed.Value().Mode != (File::ModeAppend | File::ModeCreate)) { LOG_ERROR("append mode lost"); return false; }
		if (parsed.Value().Offset != 99) { LOG_ERROR("offset lost on append"); return false; }
		return true;
	}

	static BOOL TestWriteRequestCeiling()
	{
		// Exactly the ceiling passes; one byte more is rejected.
		constexpr UINT64 ceiling = FILE_COMMAND_MAX_CHUNK_SIZE;
		UINT8 *frame = new UINT8[(USIZE)ceiling + 128];
		if (frame == nullptr) { LOG_ERROR("ceiling buffer allocation failed"); return false; }
		BOOL ok = true;
		for (UINT64 pass = 0; pass < 2 && ok; pass++)
		{
			const UINT64 size = ceiling + pass;
			UINT8 header[64];
			const USIZE headerLength = BuildWrite(header, 0, size, 0, (UINT8)(File::ModeCreate | File::ModeWrite), "big.bin", Span<const UINT8>());
			Memory::Copy(frame, header, headerLength);
			for (UINT64 i = 0; i < size; i++) frame[headerLength + i] = 0xAA;
			auto parsed = FileWriteRequest::Parse(frame, headerLength + (USIZE)size);
			if (pass == 0 && !parsed) { LOG_ERROR("ceiling-sized write rejected: %e", parsed.Error()); ok = false; }
			if (pass == 1 && parsed) { LOG_ERROR("oversized write accepted"); ok = false; }
		}
		delete[] frame;
		return ok;
	}

	static BOOL TestDeleteDirectoryRequest()
	{
		UINT8 buffer[64];
		// "[p][a][t][h] NUL" as CHAR16, then the flags byte.
		const CHAR *path = "path";
		USIZE at = 0;
		for (USIZE i = 0; path[i]; i++) { buffer[at++] = (UINT8)path[i]; buffer[at++] = 0; }
		buffer[at++] = 0;
		buffer[at++] = 0;
		const USIZE pathEnd = at;
		buffer[at++] = DeleteDirectoryRequest::Recursive;

		auto recursive = DeleteDirectoryRequest::Parse(buffer, at);
		if (!recursive || recursive.Value().Flags != DeleteDirectoryRequest::Recursive || recursive.Value().PathEnd != pathEnd)
		{
			LOG_ERROR("recursive delete request mis-parsed");
			return false;
		}

		buffer[at - 1] = 0;
		auto plain = DeleteDirectoryRequest::Parse(buffer, at);
		if (!plain || plain.Value().Flags != 0) { LOG_ERROR("empty-only delete request mis-parsed"); return false; }

		// The flags byte is mandatory.
		if (DeleteDirectoryRequest::Parse(buffer, at - 1)) { LOG_ERROR("missing flags byte accepted"); return false; }
		// And it is exactly one byte.
		buffer[at++] = 0;
		if (DeleteDirectoryRequest::Parse(buffer, at)) { LOG_ERROR("two trailing bytes accepted"); return false; }
		// An unterminated path.
		buffer[at - 3] = 'x';
		if (DeleteDirectoryRequest::Parse(buffer, at - 1)) { LOG_ERROR("unterminated path accepted"); return false; }
		// Too short to hold a CHAR16 and a flags byte.
		if (DeleteDirectoryRequest::Parse(buffer, 2)) { LOG_ERROR("2-byte frame accepted"); return false; }
		// A terminator alone is not a path.
		UINT8 empty[3] = {0, 0, DeleteDirectoryRequest::Recursive};
		if (DeleteDirectoryRequest::Parse(empty, sizeof(empty))) { LOG_ERROR("empty path accepted"); return false; }
		return true;
	}

	/// Lays out `[CHAR16 path, NUL]` at buffer.
	static USIZE BuildPath(UINT8 *buffer, PCCHAR path)
	{
		USIZE at = 0;
		for (USIZE i = 0; path[i]; i++) { buffer[at++] = (UINT8)path[i]; buffer[at++] = 0; }
		buffer[at++] = 0;
		buffer[at++] = 0;
		return at;
	}

	static BOOL TestPathRequest()
	{
		UINT8 buffer[32];
		USIZE length = BuildPath(buffer, "a.txt");

		// The bare-path frame (CreateDirectory, DeleteFile): exactly one terminated path.
		auto parsed = PathRequest::Parse(buffer, length);
		if (!parsed || parsed.Value().PathEnd != length) { LOG_ERROR("bare path mis-parsed: %e", parsed.Error()); return false; }
		// At an odd address, as it arrives after [opcode][corrId].
		length = BuildPath(buffer + 1, "b.txt");
		parsed = PathRequest::Parse(buffer + 1, length);
		if (!parsed || parsed.Value().PathEnd != length) { LOG_ERROR("odd-address bare path mis-parsed"); return false; }

		// Anything after the terminator names a shorter path than the frame carries.
		length = BuildPath(buffer, "a.txt");
		buffer[length++] = 0;
		if (PathRequest::Parse(buffer, length)) { LOG_ERROR("trailing byte after the path accepted"); return false; }
		buffer[length++] = 0;
		if (PathRequest::Parse(buffer, length)) { LOG_ERROR("trailing CHAR16 after the path accepted"); return false; }

		// No terminator: the path runs into the frame's end.
		length = BuildPath(buffer, "a.txt");
		buffer[length - 2] = 'x';
		if (PathRequest::Parse(buffer, length)) { LOG_ERROR("unterminated bare path accepted"); return false; }

		// A terminator alone, a single byte, and an odd-length frame.
		buffer[0] = 0;
		buffer[1] = 0;
		if (PathRequest::Parse(buffer, 2)) { LOG_ERROR("empty bare path accepted"); return false; }
		if (PathRequest::Parse(buffer, 1)) { LOG_ERROR("one-byte frame accepted"); return false; }
		buffer[0] = 'a';
		buffer[1] = 0;
		buffer[2] = 0;
		if (PathRequest::Parse(buffer, 3)) { LOG_ERROR("odd-length frame accepted"); return false; }
		return true;
	}
};
