#pragma once

#include "lib/runtime.h"
#include "tests.h"
#include "platform/fs/tree_delete.h"
#include "platform/fs/file_delete.h"
#if defined(PLATFORM_LINUX) && defined(ARCHITECTURE_X86_64)
#include "platform/kernel/linux/syscall.h"
#include "platform/kernel/linux/system.h"
// *at syscalls missing from some per-arch headers; numbers per ABI
#if defined(ARCHITECTURE_X86_64)
constexpr USIZE TEST_SYS_UNLINKAT = 263;
constexpr USIZE TEST_SYS_MKDIRAT = 258;
constexpr USIZE TEST_SYS_SYMLINKAT = 266;
constexpr USIZE TEST_SYS_MKNODAT = 259;
constexpr USIZE TEST_SYS_FCHMODAT = 268;
#define TEST_HAS_DIR_SYSCALLS 1
#elif defined(ARCHITECTURE_AARCH64) || defined(ARCHITECTURE_RISCV64) || defined(ARCHITECTURE_RISCV32)
constexpr USIZE TEST_SYS_SYMLINKAT = 36;
constexpr USIZE TEST_SYS_MKNODAT = 33;
constexpr USIZE TEST_SYS_UNLINKAT = SYS_UNLINKAT; // from the kernel header
constexpr USIZE TEST_SYS_MKDIRAT = SYS_MKDIRAT;
constexpr USIZE TEST_SYS_FCHMODAT = 53;
#define TEST_HAS_DIR_SYSCALLS 1
#endif
#endif


class FileSystemTests
{
public:
	static BOOL RunAll()
	{
		BOOL allPassed = true;

		LOG_INFO("Running FileSystem Tests...");

		// The destructive fixtures (tree delete, file delete) run under a fixed
		// directory in the working directory. One that is already there is not
		// ours to delete through: the suite refuses to run until it is removed.
		if (PathExists(nullptr))
		{
			LOG_ERROR("test_io_root already exists in the working directory - remove it (or run elsewhere) before the file system suite");
			return false;
		}

		RunTest(allPassed, &TestCreateNestedDirectories, "Create nested directories");
		RunTest(allPassed, &TestCreateFilesInDirectories, "Create files in directories");
		RunTest(allPassed, &TestWriteReadContent, "Write and read file content");
		RunTest(allPassed, &TestFileExistence, "File existence checks");
		RunTest(allPassed, &TestCaseInsensitiveOpen, "Case-insensitive open");
		RunTest(allPassed, &TestReadSharesAnOpenWriter, "Read shares an open writer");
		RunTest(allPassed, &TestDirectoryIteration, "Directory iteration");
		RunTest(allPassed, &TestEmptyDirectoryIteration, "Empty directory iteration");
		RunTest(allPassed, &TestVanishedEntriesSkipped, "Vanished entries skipped");
		RunTest(allPassed, &TestUnsearchableDirectoryKeepsNames, "Unsearchable directory keeps names");
		RunTest(allPassed, &TestIterationErrorSeparation, "Iteration error separation");
		RunTest(allPassed, &TestUtf8RoundTripConversion, "UTF-8 lossless conversion round-trip");
		RunTest(allPassed, &TestLosslessFilenames, "Lossless filename round-trip");
		RunTest(allPassed, &TestEnumerationCornerCases, "Enumeration corner cases");
		RunTest(allPassed, &TestLargeDirectory, "Large directory exact count");
		RunTest(allPassed, &TestReadOnlyModeMapping, "Read-only mode mapping");
		RunTest(allPassed, &TestDriveEnumeration, "Drive enumeration");
		RunTest(allPassed, &TestTreeDelete, "Tree delete: empty-only, missing root, recursive counts");
		RunTest(allPassed, &TestTreeDeleteLinks, "Tree delete never follows a link");
		RunTest(allPassed, &TestTreeDeleteDepthCap, "Tree delete stops at the depth cap");
		RunTest(allPassed, &TestTreeDeleteActions, "Tree delete: the per-entry decision (links, unverified directories, the cap)");
		RunTest(allPassed, &TestDirectoryExists, "Directory exists: directory, file, missing path, link");
		RunTest(allPassed, &TestFileDelete, "File delete: file, directory refused, missing path, link");
		RunTest(allPassed, &TestAppendWritesAtEnd, "Append lands at the end of the file");
		RunTest(allPassed, &TestWriteRefusesSpecialFiles, "Write opens refuse a FIFO (never block on the open)");
		RunTest(allPassed, &TestIteratorRefusesAFile, "Directory iterator refuses a file path");
		RunTest(allPassed, &TestTreeDeleteTrailingSeparator, "Tree delete drops a trailing separator before the link check");
		RunTest(allPassed, &TestTreeDeleteBackslashName, "Tree delete leaves a POSIX name holding a backslash in place");
		RunTest(allPassed, &TestTreeDeleteRootForms, "Tree delete: root separators, drive roots and dot components");
		RunTest(allPassed, &TestCleanup, "Cleanup files and directories");

		if (allPassed)
			LOG_INFO("All FileSystem tests passed!");
		else
			LOG_ERROR("Some FileSystem tests failed!");

		return allPassed;
	}

private:
	// ── Path building helpers ──────────────────────────────────────────
	// Embeds "test_io_root" once and combines with suffix at runtime,
	// avoiding ~50 unique full-path string instantiations.

	static NOINLINE USIZE BuildTestPath(PCWCHAR suffix, Span<WCHAR> out)
	{
		const WCHAR root[] = L"test_io_root";
		constexpr USIZE rootLen = sizeof(root) / sizeof(WCHAR) - 1;

		if (suffix == nullptr || suffix[0] == L'\0')
		{
			StringUtils::Copy(out, Span<const WCHAR>(root, rootLen));
			return rootLen;
		}

		USIZE suffixLen = StringUtils::Length(suffix);
		return Path::Combine(
			Span<const WCHAR>(root, rootLen),
			Span<const WCHAR>(suffix, suffixLen),
			out);
	}

	// ── Filesystem operation wrappers ──────────────────────────────────

	static NOINLINE BOOL MkDir(PCWCHAR suffix)
	{
		WCHAR path[128];
		BuildTestPath(suffix, Span<WCHAR>(path));
		return (BOOL)Directory::Create(path);
	}

	static NOINLINE BOOL RmDir(PCWCHAR suffix)
	{
		WCHAR path[128];
		BuildTestPath(suffix, Span<WCHAR>(path));
		return (BOOL)Directory::Delete(path);
	}

	static NOINLINE BOOL RmFile(PCWCHAR suffix)
	{
		WCHAR path[128];
		BuildTestPath(suffix, Span<WCHAR>(path));
		return (BOOL)File::Delete(path);
	}

	static NOINLINE BOOL PathExists(PCWCHAR suffix)
	{
		WCHAR path[128];
		BuildTestPath(suffix, Span<WCHAR>(path));
		return (BOOL)File::Exists(path);
	}

	static NOINLINE BOOL CreateEmptyFile(PCWCHAR suffix)
	{
		WCHAR path[128];
		BuildTestPath(suffix, Span<WCHAR>(path));
		auto r = File::Open(path, File::ModeCreate | File::ModeWrite);
		if (!r)
			return false;
		r.Value().Close();
		return true;
	}

	static NOINLINE Result<File, Error> OpenTestFile(PCWCHAR suffix, UINT32 mode)
	{
		WCHAR path[128];
		BuildTestPath(suffix, Span<WCHAR>(path));
		return File::Open(path, mode);
	}

	// ── Test methods ───────────────────────────────────────────────────

	static BOOL TestCreateNestedDirectories()
	{
		// Create root directory
		if (!MkDir(nullptr))
		{
			LOG_ERROR("Failed to create test_io_root");
			return false;
		}

		// Create first level directories
		if (!MkDir(L"level1_dir1"))
		{
			LOG_ERROR("Failed to create level1_dir1");
			return false;
		}
		if (!MkDir(L"level1_dir2"))
		{
			LOG_ERROR("Failed to create level1_dir2");
			return false;
		}
		if (!MkDir(L"level1_dir3"))
		{
			LOG_ERROR("Failed to create level1_dir3");
			return false;
		}

		// Create second level directories
		if (!MkDir(L"level1_dir1\\level2_dir1"))
		{
			LOG_ERROR("Failed to create level2_dir1");
			return false;
		}
		if (!MkDir(L"level1_dir1\\level2_dir2"))
		{
			LOG_ERROR("Failed to create level2_dir2");
			return false;
		}
		if (!MkDir(L"level1_dir2\\level2_dir3"))
		{
			LOG_ERROR("Failed to create level2_dir3");
			return false;
		}
		if (!MkDir(L"level1_dir2\\level2_dir4"))
		{
			LOG_ERROR("Failed to create level2_dir4");
			return false;
		}
		if (!MkDir(L"level1_dir3\\level2_dir5"))
		{
			LOG_ERROR("Failed to create level2_dir5");
			return false;
		}

		// Verify all directories exist
		if (!PathExists(nullptr))
		{
			LOG_ERROR("test_io_root does not exist after creation");
			return false;
		}
		if (!PathExists(L"level1_dir1"))
		{
			LOG_ERROR("level1_dir1 does not exist after creation");
			return false;
		}
		if (!PathExists(L"level1_dir2"))
		{
			LOG_ERROR("level1_dir2 does not exist after creation");
			return false;
		}
		if (!PathExists(L"level1_dir3"))
		{
			LOG_ERROR("level1_dir3 does not exist after creation");
			return false;
		}
		if (!PathExists(L"level1_dir1\\level2_dir1"))
		{
			LOG_ERROR("level2_dir1 does not exist after creation");
			return false;
		}
		if (!PathExists(L"level1_dir1\\level2_dir2"))
		{
			LOG_ERROR("level2_dir2 does not exist after creation");
			return false;
		}
		if (!PathExists(L"level1_dir2\\level2_dir3"))
		{
			LOG_ERROR("level2_dir3 does not exist after creation");
			return false;
		}
		if (!PathExists(L"level1_dir2\\level2_dir4"))
		{
			LOG_ERROR("level2_dir4 does not exist after creation");
			return false;
		}
		if (!PathExists(L"level1_dir3\\level2_dir5"))
		{
			LOG_ERROR("level2_dir5 does not exist after creation");
			return false;
		}

		return true;
	}

	static BOOL TestCreateFilesInDirectories()
	{
		if (!CreateEmptyFile(L"root_file.txt"))
		{
			LOG_ERROR("Failed to create root_file.txt");
			return false;
		}
		if (!CreateEmptyFile(L"level1_dir1\\file1.txt"))
		{
			LOG_ERROR("Failed to create file1.txt");
			return false;
		}
		if (!CreateEmptyFile(L"level1_dir2\\file2.txt"))
		{
			LOG_ERROR("Failed to create file2.txt");
			return false;
		}
		if (!CreateEmptyFile(L"level1_dir3\\file3.txt"))
		{
			LOG_ERROR("Failed to create file3.txt");
			return false;
		}
		if (!CreateEmptyFile(L"level1_dir1\\level2_dir1\\deep_file1.txt"))
		{
			LOG_ERROR("Failed to create deep_file1.txt");
			return false;
		}
		if (!CreateEmptyFile(L"level1_dir1\\level2_dir2\\deep_file2.txt"))
		{
			LOG_ERROR("Failed to create deep_file2.txt");
			return false;
		}
		if (!CreateEmptyFile(L"level1_dir2\\level2_dir3\\deep_file3.txt"))
		{
			LOG_ERROR("Failed to create deep_file3.txt");
			return false;
		}
		if (!CreateEmptyFile(L"level1_dir2\\level2_dir4\\deep_file4.txt"))
		{
			LOG_ERROR("Failed to create deep_file4.txt");
			return false;
		}
		if (!CreateEmptyFile(L"level1_dir3\\level2_dir5\\deep_file5.txt"))
		{
			LOG_ERROR("Failed to create deep_file5.txt");
			return false;
		}
		if (!CreateEmptyFile(L"level1_dir1\\extra1.txt"))
		{
			LOG_ERROR("Failed to create extra1.txt");
			return false;
		}
		if (!CreateEmptyFile(L"level1_dir1\\extra2.txt"))
		{
			LOG_ERROR("Failed to create extra2.txt");
			return false;
		}

		return true;
	}

	static BOOL TestWriteReadContent()
	{
		// Test 1: Simple text
		{
			auto openResult = OpenTestFile(L"test_write_read.txt",
											File::ModeCreate | File::ModeWrite | File::ModeTruncate);
			if (!openResult)
			{
				LOG_ERROR("Failed to open test_write_read.txt for writing");
				return false;
			}
			File &file = openResult.Value();

			auto testData = "Hello, File System!";
			auto writeResult = file.Write(Span<const UINT8>((const UINT8 *)(const CHAR *)testData, 20));
			if (!writeResult)
			{
				LOG_ERROR("Write to test_write_read.txt failed (error: %e)", writeResult.Error());
				return false;
			}
			if (writeResult.Value() != 20)
			{
				LOG_ERROR("Write to test_write_read.txt: expected 20 bytes, got %u", writeResult.Value());
				return false;
			}

			file.Close();

			// Read it back
			auto readOpenResult = OpenTestFile(L"test_write_read.txt", File::ModeRead);
			if (!readOpenResult)
			{
				LOG_ERROR("Failed to open test_write_read.txt for reading");
				return false;
			}
			File &readFile = readOpenResult.Value();

			CHAR buffer[32];
			Memory::Zero(buffer, 32);
			auto readResult = readFile.Read(Span<UINT8>((UINT8 *)buffer, 20));
			if (!readResult)
			{
				LOG_ERROR("Read from test_write_read.txt failed (error: %e)", readResult.Error());
				return false;
			}
			if (readResult.Value() != 20)
			{
				LOG_ERROR("Read from test_write_read.txt: expected 20 bytes, got %u", readResult.Value());
				return false;
			}

			// Verify content
			for (INT32 i = 0; i < 20; i++)
			{
				if (buffer[i] != ((const CHAR *)testData)[i])
				{
					LOG_ERROR("Content mismatch at index %d", i);
					return false;
				}
			}

			readFile.Close();
		}

		// Test 2: Binary data
		{
			auto openResult = OpenTestFile(L"level1_dir1\\binary_test.dat",
											File::ModeCreate | File::ModeWrite | File::ModeTruncate);
			if (!openResult)
			{
				LOG_ERROR("Failed to open binary_test.dat for writing");
				return false;
			}
			File &file = openResult.Value();

			UINT8 binaryData[256];
			for (INT32 i = 0; i < 256; i++)
			{
				binaryData[i] = (UINT8)i;
			}

			auto writeResult = file.Write(Span<const UINT8>(binaryData));
			if (!writeResult)
			{
				LOG_ERROR("Binary write failed (error: %e)", writeResult.Error());
				return false;
			}
			if (writeResult.Value() != 256)
			{
				LOG_ERROR("Binary write: expected 256 bytes, got %u", writeResult.Value());
				return false;
			}

			file.Close();

			// Read it back
			auto readOpenResult = OpenTestFile(L"level1_dir1\\binary_test.dat", File::ModeRead);
			if (!readOpenResult)
			{
				LOG_ERROR("Failed to open binary_test.dat for reading");
				return false;
			}
			File &readFile = readOpenResult.Value();

			UINT8 readBuffer[256];
			Memory::Zero(readBuffer, 256);
			auto readResult = readFile.Read(Span<UINT8>(readBuffer));
			if (!readResult)
			{
				LOG_ERROR("Binary read failed (error: %e)", readResult.Error());
				return false;
			}
			if (readResult.Value() != 256)
			{
				LOG_ERROR("Binary read: expected 256 bytes, got %u", readResult.Value());
				return false;
			}

			// Verify content
			for (INT32 i = 0; i < 256; i++)
			{
				if (readBuffer[i] != (UINT8)i)
				{
					LOG_ERROR("Binary content mismatch at index %d: got %u", i, (UINT32)readBuffer[i]);
					return false;
				}
			}

			readFile.Close();
		}

		// Test 3: File offset operations
		{
			auto openResult = OpenTestFile(L"level1_dir2\\offset_test.dat",
											File::ModeCreate | File::ModeWrite | File::ModeTruncate);
			if (!openResult)
			{
				LOG_ERROR("Failed to open offset_test.dat for writing");
				return false;
			}
			File &file = openResult.Value();

			auto data = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
			auto writeResult = file.Write(Span<const UINT8>((const UINT8 *)(const CHAR *)data, 26));
			if (!writeResult)
			{
				LOG_ERROR("Offset test write failed (error: %e)", writeResult.Error());
				return false;
			}

			// Test SetOffset
			auto setResult = file.SetOffset(10);
			if (!setResult)
			{
				LOG_ERROR("SetOffset(10) failed (error: %e)", setResult.Error());
				return false;
			}
			auto getResult = file.GetOffset();
			if (!getResult || getResult.Value() != 10)
			{
				LOG_ERROR("SetOffset(10): GetOffset() returned %u", getResult ? (UINT32)getResult.Value() : 0);
				return false;
			}

			// Test MoveOffset from current position
			auto moveResult = file.MoveOffset(5, OffsetOrigin::Current);
			if (!moveResult)
			{
				LOG_ERROR("MoveOffset(5, Current) failed (error: %e)", moveResult.Error());
				return false;
			}
			getResult = file.GetOffset();
			if (!getResult || getResult.Value() != 15)
			{
				LOG_ERROR("MoveOffset(5, Current): GetOffset() returned %u", getResult ? (UINT32)getResult.Value() : 0);
				return false;
			}

			// Test MoveOffset from start
			moveResult = file.MoveOffset(0, OffsetOrigin::Start);
			if (!moveResult)
			{
				LOG_ERROR("MoveOffset(0, Start) failed (error: %e)", moveResult.Error());
				return false;
			}
			getResult = file.GetOffset();
			if (!getResult || getResult.Value() != 0)
			{
				LOG_ERROR("MoveOffset(0, Start): GetOffset() returned %u", getResult ? (UINT32)getResult.Value() : 0);
				return false;
			}

			file.Close();
		}

		// Test 4: offsets past 4 GiB (32-bit regression). File offsets are
		// 64-bit end to end; when they passed through USIZE (32 bits on
		// i386/armv7a/mips) a seek past 4 GiB wrapped to a low offset and
		// large-file downloads never terminated. The single write far past
		// EOF leaves a sparse hole, so this costs one filesystem block, not
		// 4 GiB of disk. Runs only where the platform's seek ABI is verified
		// 64-bit: every 64-bit target plus the 32-bit Linux/Android arches
		// (SYS_LSEEK64 — runtime-validated by CI's QEMU riscv32 job). Off on
		// UEFI (FAT cannot hold >4 GiB files), and on 32-bit FreeBSD/macOS/
		// Solaris, whose seek ABIs cannot reach past 4 GiB (or are
		// unverified there) — see the lseek wrapper in platform/fs/posix.
#if !defined(PLATFORM_UEFI) && ((__POINTER_WIDTH__ == 64) || defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID))
		{
			constexpr UINT64 FarOffset = 0x100001000ull; // 4 GiB + 4 KiB
			// Read+write: the marker is read back through the SAME handle
			// (write-only mode would make the read-back an EBADF).
			auto openResult = OpenTestFile(L"level1_dir2\\sparse_4gb_test.dat",
											File::ModeCreate | File::ModeWrite | File::ModeRead | File::ModeTruncate);
			if (!openResult)
			{
				LOG_ERROR("Failed to open sparse_4gb_test.dat for writing");
				return false;
			}
			File &file = openResult.Value();

			auto setResult = file.SetOffset(FarOffset);
			if (!setResult)
			{
				LOG_ERROR("SetOffset(4 GiB + 4 KiB) failed (error: %e)", setResult.Error());
				return false;
			}
			auto getResult = file.GetOffset();
			if (!getResult || getResult.Value() != FarOffset)
			{
				LOG_ERROR("SetOffset(4 GiB + 4 KiB): GetOffset() returned %llu",
						  getResult ? getResult.Value() : 0ull);
				return false;
			}

			// Write a marker at the far offset and read it back through a
			// fresh absolute seek — exactly the GetFileContent/GetFileChunkHash
			// handler pattern the download loop drives.
			auto data = "PIR64";
			auto writeResult = file.Write(Span<const UINT8>((const UINT8 *)(const CHAR *)data, 5));
			if (!writeResult)
			{
				LOG_ERROR("Write at 4 GiB + 4 KiB failed (error: %e)", writeResult.Error());
				return false;
			}
			if (writeResult.Value() != 5)
			{
				LOG_ERROR("Write at 4 GiB + 4 KiB: wrote %llu bytes", (UINT64)writeResult.Value());
				return false;
			}

			auto seekResult = file.SetOffset(FarOffset);
			if (!seekResult)
			{
				LOG_ERROR("Re-SetOffset(4 GiB + 4 KiB) failed (error: %e)", seekResult.Error());
				return false;
			}
			UINT8 farBuffer[5];
			Memory::Zero(farBuffer, 5);
			auto farRead = file.Read(Span<UINT8>(farBuffer));
			if (!farRead || farRead.Value() != 5 || farBuffer[0] != 'P' || farBuffer[4] != '4')
			{
				LOG_ERROR("Read-back at 4 GiB + 4 KiB failed (%llu bytes)",
						  farRead ? (UINT64)farRead.Value() : 0ull);
				return false;
			}
			getResult = file.GetOffset();
			if (!getResult || getResult.Value() != FarOffset + 5)
			{
				LOG_ERROR("GetOffset() after far read returned %llu",
						  getResult ? getResult.Value() : 0ull);
				return false;
			}

			file.Close();

			// Reopen and verify the OPEN-TIME size query: the cached size is
			// FarOffset + 5, which wraps to 5 if any step of the probe chain
			// (SEEK_END through the seek wrapper into the UINT64 member) still
			// narrows through a 32-bit type.
			auto reopenResult = OpenTestFile(L"level1_dir2\\sparse_4gb_test.dat", File::ModeRead);
			if (!reopenResult)
			{
				LOG_ERROR("Failed to reopen sparse_4gb_test.dat for size check");
				return false;
			}
			File &reopened = reopenResult.Value();
			if (reopened.GetSize() != FarOffset + 5)
			{
				LOG_ERROR("Reopened >4 GiB file reports size %llu (expected %llu)",
						  reopened.GetSize(), FarOffset + 5);
				reopened.Close();
				return false;
			}
			reopened.Close();
		}
#endif // !PLATFORM_UEFI

		return true;
	}

	// --- Drive enumeration (Windows only) ---
	// On POSIX an empty path coerces to "/" and IsDrive is always false,
	// so this test has no meaning there.
	static BOOL TestDriveEnumeration()
	{
#if defined(PLATFORM_WINDOWS)
		auto rootResult = DirectoryIterator::Create(L"");
		if (!rootResult)
		{
			LOG_ERROR("Failed to create DirectoryIterator for root");
			return false;
		}
		DirectoryIterator &rootIter = rootResult.Value();

		INT32 driveCount = 0;
		BOOL anySerial = false;

		while (rootIter.Next())
		{
			const DirectoryEntry &entry = rootIter.Get();

			if (!entry.IsDrive)
				continue;

			// ::mtp- pseudo-roots share the root listing with IsDrive set;
			// their grammar is validated by PortableDeviceTests::TestRootListingShapes.
			if (StringUtils::StartsWith<WCHAR>(entry.Name, L"::mtp-"))
				continue;

			driveCount++;

			// Every drive entry must be formatted "X:\"
			if (entry.Name[1] != L':' || entry.Name[2] != L'\\' || entry.Name[3] != L'\0' ||
				entry.Name[0] < L'A' || entry.Name[0] > L'Z')
			{
				LOG_ERROR("Drive entry malformed: %ws", entry.Name);
				return false;
			}
			if (!entry.IsDirectory)
			{
				LOG_ERROR("Drive entry %ws is not flagged IsDirectory", entry.Name);
				return false;
			}

			if (entry.VolumeSerial != 0)
				anySerial = true;

			LOG_INFO("  Drive %ws type=%u serial=0x%llX", entry.Name, entry.Type,
				(unsigned long long)entry.VolumeSerial);
		}
		rootIter.Close();

		// Any machine running this test has at least one mounted, readable volume.
		if (driveCount == 0)
		{
			LOG_ERROR("Drive enumeration returned no drives");
			return false;
		}
		// Best-effort field: tolerate 0 for empty card readers / locked volumes,
		// but at least one enumerated (non-remote) drive must report a serial.
		if (!anySerial)
		{
			LOG_INFO("  Drive enumeration: %d drives, no serial reported (best-effort field)", driveCount);
		}
		else
		{
			LOG_INFO("  Drive enumeration: %d drives, at least one serial reported", driveCount);
		}
#else
		LOG_INFO("Drive enumeration skipped (POSIX: no drive roots)");
#endif
		return true;
	}

	static BOOL TestFileExistence()
	{
		// Test existing files
		if (!PathExists(L"root_file.txt"))
		{
			LOG_ERROR("root_file.txt should exist");
			return false;
		}
		if (!PathExists(L"level1_dir1\\file1.txt"))
		{
			LOG_ERROR("file1.txt should exist");
			return false;
		}
		if (!PathExists(L"level1_dir1\\level2_dir1\\deep_file1.txt"))
		{
			LOG_ERROR("deep_file1.txt should exist");
			return false;
		}

		// Test non-existing files
		if (PathExists(L"nonexistent.txt"))
		{
			LOG_ERROR("nonexistent.txt should not exist");
			return false;
		}
		if (PathExists(L"level1_dir1\\missing.txt"))
		{
			LOG_ERROR("missing.txt should not exist");
			return false;
		}

		return true;
	}

	static BOOL TestDirectoryIteration()
	{
		auto rootResult = DirectoryIterator::Create(L"");
		if (!rootResult)
		{
			LOG_ERROR("Failed to create DirectoryIterator for root");
			return false;
		}

		// Test iterating through a directory with multiple files
		WCHAR iterPath[128];
		BuildTestPath(L"level1_dir1", Span<WCHAR>(iterPath));
		auto iterResult = DirectoryIterator::Create(iterPath);
		if (!iterResult)
		{
			LOG_ERROR("Failed to create DirectoryIterator for level1_dir1");
			return false;
		}
		DirectoryIterator &iter = iterResult.Value();

		INT32 fileCount = 0;
		INT32 dirCount = 0;

		while (iter.Next())
		{
			const DirectoryEntry &entry = iter.Get();

			// Skip "." and ".." entries
			if (entry.Name[0] == L'.' &&
				(entry.Name[1] == L'\0' ||
				 (entry.Name[1] == L'.' && entry.Name[2] == L'\0')))
			{
				continue;
			}

			if (entry.IsDirectory)
			{
				dirCount++;
			}
			else
			{
				fileCount++;
			}
		}

		// We created 2 subdirectories and 3 files in level1_dir1
		// (file1.txt, extra1.txt, extra2.txt, binary_test.dat = 4 files)
		// (level2_dir1, level2_dir2 = 2 directories)
		if (fileCount != 4)
		{
			LOG_ERROR("Directory iteration: expected 4 files, got %d", fileCount);
			return false;
		}
		if (dirCount != 2)
		{
			LOG_ERROR("Directory iteration: expected 2 dirs, got %d", dirCount);
			return false;
		}

		return true;
	}

	// An empty directory must yield a VALID iterator whose first Next() is
	// the clean-end sentinel — not a Create() failure (the caller would
	// report "access denied" for a directory that simply has no entries).
	static BOOL TestEmptyDirectoryIteration()
	{
		if (!MkDir(L"empty_dir"))
		{
			LOG_ERROR("Failed to create empty_dir");
			return false;
		}

		WCHAR dirPath[128];
		BuildTestPath(L"empty_dir", Span<WCHAR>(dirPath));

		auto createResult = DirectoryIterator::Create(dirPath);
		if (!createResult)
		{
			LOG_ERROR("Create() failed for an EMPTY directory: %e", createResult.Error());
			(VOID)RmDir(L"empty_dir");
			return false;
		}

		// POSIX returns "." and ".." before the end — the empty listing is the
		// handler's view (dot entries skipped), not the iterator's. Drain every
		// entry asserting it is a dot entry, then the terminator must be the
		// clean-end sentinel — never a failure.
		DirectoryIterator &emptyIter = createResult.Value();
		while (true)
		{
			auto next = emptyIter.Next();
			if (next)
			{
				const DirectoryEntry &entry = emptyIter.Get();
				BOOL isDot = entry.Name[0] == L'.'
							 && (entry.Name[1] == L'\0' || (entry.Name[1] == L'.' && entry.Name[2] == L'\0'));
				if (!isDot)
				{
					LOG_ERROR("Empty directory yielded non-dot entry: %ws", entry.Name);
					(VOID)RmDir(L"empty_dir");
					return false;
				}
				continue;
			}
			BOOL cleanEnd = next.Error().Platform == Error::PlatformKind::Runtime
							&& next.Error().Code == Error::Fs_NoMoreEntries;
			if (!cleanEnd)
			{
				LOG_ERROR("Empty directory: iteration ended with %e (not the Fs_NoMoreEntries sentinel)", next.Error());
				(VOID)RmDir(L"empty_dir");
				return false;
			}
			break;
		}

		return (BOOL)RmDir(L"empty_dir");
	}

	// Windows resolves a path case-insensitively on open and on the existence
	// check alike, as the directory listing always did: a parent typed in
	// another case (e:\dcim) lists fine, so its files must open and exist too.
	// Without the flag NTFS answers each component case-SENSITIVELY.
	static BOOL TestCaseInsensitiveOpen()
	{
#if defined(PLATFORM_WINDOWS)
		if (!MkDir(L"CaseDir"))
		{
			LOG_ERROR("Failed to create CaseDir");
			return false;
		}
		if (!CreateEmptyFile(L"CaseDir\\CaseFile.txt"))
		{
			LOG_ERROR("Failed to create CaseFile.txt");
			(VOID)RmDir(L"CaseDir");
			return false;
		}

		BOOL ok = true;
		if (!PathExists(L"casedir\\casefile.txt"))
		{
			LOG_ERROR("File::Exists must resolve a path given in another case");
			ok = false;
		}

		if (ok)
		{
			auto openResult = OpenTestFile(L"casedir\\CASEFILE.TXT", File::ModeRead);
			if (!openResult)
			{
				LOG_ERROR("File::Open must resolve a path given in another case (error: %e)", openResult.Error());
				ok = false;
			}
			else
			{
				openResult.Value().Close();
			}
		}

		if (ok)
		{
			// The listing of that same lower-cased parent still names the file
			// with its REAL case — the name an open must also accept.
			WCHAR dirPath[128];
			BuildTestPath(L"CASEDIR", Span<WCHAR>(dirPath));
			auto iterResult = DirectoryIterator::Create(dirPath);
			if (!iterResult)
			{
				LOG_ERROR("Failed to list CASEDIR (error: %e)", iterResult.Error());
				ok = false;
			}
			else
			{
				DirectoryIterator &iter = iterResult.Value();
				BOOL sawRealName = false;
				while (iter.Next())
				{
					if (StringUtils::Equals(iter.Get().Name, L"CaseFile.txt"))
						sawRealName = true;
				}
				iter.Close();
				if (!sawRealName)
				{
					LOG_ERROR("The listing of CASEDIR does not name CaseFile.txt");
					ok = false;
				}
			}
		}

		(VOID)RmFile(L"CaseDir\\CaseFile.txt");
		return (BOOL)RmDir(L"CaseDir") && ok;
#else
		LOG_INFO("Case-insensitive open skipped (Windows-only: POSIX paths are case-sensitive)");
		return true;
#endif
	}

	// A read-only open shares the file with a writer: a document open in its
	// application, or a file still being copied onto removable media, must stay
	// readable. The writer's handle is kept OPEN while the reader opens — before
	// the share-mode change a reader asking for FILE_SHARE_READ alone was
	// refused with a sharing violation against the writer's access.
	static BOOL TestReadSharesAnOpenWriter()
	{
		auto writerResult = OpenTestFile(L"shared_writer.txt",
										 File::ModeCreate | File::ModeWrite | File::ModeTruncate);
		if (!writerResult)
		{
			LOG_ERROR("Failed to open shared_writer.txt for writing");
			return false;
		}
		File &writer = writerResult.Value();

		const CHAR payload[] = "still being written";
		constexpr USIZE payloadLen = sizeof(payload) - 1;
		auto writeResult = writer.Write(Span<const UINT8>((const UINT8 *)payload, payloadLen));
		if (!writeResult)
		{
			LOG_ERROR("Write to shared_writer.txt failed (error: %e)", writeResult.Error());
			writer.Close();
			(VOID)RmFile(L"shared_writer.txt");
			return false;
		}
		if (writeResult.Value() != payloadLen)
		{
			LOG_ERROR("Write to shared_writer.txt: expected %u bytes, got %u", (UINT32)payloadLen, writeResult.Value());
			writer.Close();
			(VOID)RmFile(L"shared_writer.txt");
			return false;
		}

		auto readerResult = OpenTestFile(L"shared_writer.txt", File::ModeRead);
		if (!readerResult)
		{
			LOG_ERROR("Read-only open refused while a writer holds the file (error: %e)", readerResult.Error());
			writer.Close();
			(VOID)RmFile(L"shared_writer.txt");
			return false;
		}
		File &reader = readerResult.Value();

		CHAR buffer[32];
		Memory::Zero(buffer, sizeof(buffer));
		BOOL ok = true;
		auto readResult = reader.Read(Span<UINT8>((UINT8 *)buffer, payloadLen));
		if (!readResult)
		{
			LOG_ERROR("Read past an open writer failed (error: %e)", readResult.Error());
			ok = false;
		}
		else if (readResult.Value() != payloadLen)
		{
			LOG_ERROR("Read past an open writer: expected %u bytes, got %u", (UINT32)payloadLen, readResult.Value());
			ok = false;
		}
		else
		{
			for (USIZE i = 0; i < payloadLen; i++)
			{
				if (buffer[i] != payload[i])
				{
					LOG_ERROR("Content mismatch at index %llu", (UINT64)i);
					ok = false;
					break;
				}
			}
		}

		reader.Close();
		writer.Close();
		return (BOOL)RmFile(L"shared_writer.txt") && ok;
	}

	// An entry unlinked between getdents and its stat must not ship as a
	// zeroed ghost: the iterator drops it and continues with the next entry.
	// Linux/Android riscv32 stats through statx (FstatatNoFollow's shim), so the
	// case is assertable there too.
	static BOOL TestVanishedEntriesSkipped()
	{
#if defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_MACOS) || defined(PLATFORM_IOS) || defined(PLATFORM_FREEBSD) || defined(PLATFORM_SOLARIS)
		if (!MkDir(L"vanish_dir"))
		{
			LOG_ERROR("Failed to create vanish_dir");
			return false;
		}
		BOOL created = CreateEmptyFile(L"vanish_dir\\a.txt");
		created = CreateEmptyFile(L"vanish_dir\\b.txt") && created;
		created = CreateEmptyFile(L"vanish_dir\\c.txt") && created;

		WCHAR dirPath[128];
		BuildTestPath(L"vanish_dir", Span<WCHAR>(dirPath));

		// getdents order is filesystem-specific — learn it from a full pass.
		WCHAR order[3][64];
		INT32 count = 0;
		BOOL ok = created;
		auto learn = DirectoryIterator::Create(dirPath);
		if (!learn)
		{
			LOG_ERROR("Failed to create DirectoryIterator for vanish_dir");
			ok = false;
		}
		else
		{
			DirectoryIterator &iter = learn.Value();
			while (iter.Next())
			{
				const DirectoryEntry &entry = iter.Get();
				if (entry.Name[0] == L'.')
					continue; // "." and ".."
				if (count >= 3)
					break;
				USIZE k = 0;
				for (; k < 63 && entry.Name[k] != 0; k++)
					order[count][k] = entry.Name[k];
				order[count][k] = 0;
				count++;
			}
		}
		if (count != 3)
		{
			LOG_ERROR("Vanished entries: expected 3 entries, saw %d", count);
			ok = false;
		}

		if (ok)
		{
			auto createResult = DirectoryIterator::Create(dirPath);
			if (!createResult)
			{
				LOG_ERROR("Failed to create a fresh DirectoryIterator for vanish_dir");
				ok = false;
			}
			else
			{
				DirectoryIterator &iter = createResult.Value();
				BOOL sawFirst = false;
				while (iter.Next())
				{
					if (iter.Get().Name[0] == L'.')
						continue;
					sawFirst = StringUtils::Equals((PWCHAR)iter.Get().Name, order[0]);
					break;
				}

				// The first file is consumed; unlink the one getdents serves next.
				WCHAR victim[160];
				USIZE vl = BuildTestPath(L"vanish_dir", Span<WCHAR>(victim));
				victim[vl++] = L'/';
				USIZE k = 0;
				for (; order[1][k] != 0; k++)
					victim[vl + k] = order[1][k];
				victim[vl + k] = 0;

				if (!sawFirst || !File::Delete((PCWCHAR)victim))
				{
					LOG_ERROR("Vanished entries: first entry out of order, or the delete failed");
					ok = false;
				}
				else
				{
					// The vanished entry must be skipped and the survivor served.
					BOOL sawSurvivor = false;
					BOOL sawGhost = false;
					BOOL cleanEnd = false;
					while (true)
					{
						auto next = iter.Next();
						if (next)
						{
							const WCHAR *n = (PWCHAR)iter.Get().Name;
							if (n[0] == L'.')
								continue;
							if (StringUtils::Equals((PWCHAR)n, order[1]))
								sawGhost = true;
							else if (StringUtils::Equals((PWCHAR)n, order[2]))
								sawSurvivor = true;
							continue;
						}
						cleanEnd = next.Error().Platform == Error::PlatformKind::Runtime
								   && next.Error().Code == Error::Fs_NoMoreEntries;
						break;
					}
					if (!sawSurvivor || sawGhost || !cleanEnd)
					{
						LOG_ERROR("Vanished entries: survivor=%d ghost=%d cleanEnd=%d", sawSurvivor, sawGhost, cleanEnd);
						ok = false;
					}
				}
			}
		}

		(VOID)RmFile(L"vanish_dir\\a.txt");
		(VOID)RmFile(L"vanish_dir\\b.txt");
		(VOID)RmFile(L"vanish_dir\\c.txt");
		return (BOOL)RmDir(L"vanish_dir") && ok;
#else
		LOG_INFO("TestVanishedEntriesSkipped skipped (no stat to report the vanished entry)");
		return true;
#endif
	}

	// A directory the agent can list but not search (no x bit): every stat answers
	// EACCES. That is a permission, not a dead filesystem — the names are still
	// data, so the listing keeps them with zeroed metadata instead of failing.
	static BOOL TestUnsearchableDirectoryKeepsNames()
	{
#if defined(PLATFORM_LINUX) && defined(TEST_HAS_DIR_SYSCALLS)
		if (!MkDir(L"noaccess_dir"))
		{
			LOG_ERROR("Failed to create noaccess_dir");
			return false;
		}
		BOOL created = CreateEmptyFile(L"noaccess_dir/a.txt");
		created = CreateEmptyFile(L"noaccess_dir/b.txt") && created;

		const CHAR rawDir[] = {'t', 'e', 's', 't', '_', 'i', 'o', '_', 'r', 'o', 'o', 't', '/',
							   'n', 'o', 'a', 'c', 'c', 'e', 's', 's', '_', 'd', 'i', 'r', '\0'};
		const CHAR rawA[] = "test_io_root/noaccess_dir/a.txt";
		const CHAR rawB[] = "test_io_root/noaccess_dir/b.txt";
		auto cleanup = [&]()
		{
			(VOID)System::Call(TEST_SYS_FCHMODAT, (USIZE)-100, (USIZE)rawDir, 0755, 0);
			(VOID)System::Call(TEST_SYS_UNLINKAT, (USIZE)-100, (USIZE)rawA, 0);
			(VOID)System::Call(TEST_SYS_UNLINKAT, (USIZE)-100, (USIZE)rawB, 0);
			(VOID)RmDir(L"noaccess_dir");
		};
		if (!created)
		{
			LOG_ERROR("Failed to create the fixture files");
			cleanup();
			return false;
		}

		SSIZE rc = System::Call(TEST_SYS_FCHMODAT, (USIZE)-100, (USIZE)rawDir, 0644, 0);
		if (rc != 0)
		{
			LOG_ERROR("fchmodat failed (rc=%lld)", (INT64)rc);
			cleanup();
			return false;
		}
		// Creating inside needs w+x, which 0644 withholds from the owner: success
		// means the permission is not enforced for this process (root) — nothing
		// to assert.
		if (MkDir(L"noaccess_dir/probe"))
		{
			(VOID)RmDir(L"noaccess_dir/probe");
			cleanup();
			return true;
		}

		WCHAR dirPath[128];
		BuildTestPath(L"noaccess_dir", Span<WCHAR>(dirPath));
		BOOL sawA = false;
		BOOL sawB = false;
		BOOL metadataZeroed = true;
		INT32 listed = 0;
		BOOL cleanEnd = false;
		auto createResult = DirectoryIterator::Create(dirPath);
		if (!createResult)
		{
			LOG_ERROR("Failed to create DirectoryIterator for noaccess_dir");
			cleanup();
			return false;
		}
		DirectoryIterator &iter = createResult.Value();
		while (true)
		{
			auto next = iter.Next();
			if (next)
			{
				const DirectoryEntry &entry = iter.Get();
				if (entry.Name[0] == L'.')
					continue; // "." and ".."
				listed++;
				if (StringUtils::Equals(entry.Name, L"a.txt"))
					sawA = true;
				else if (StringUtils::Equals(entry.Name, L"b.txt"))
					sawB = true;
				if (entry.Size != 0 || entry.LastModifiedTime != 0)
					metadataZeroed = false;
				continue;
			}
			cleanEnd = next.Error().Platform == Error::PlatformKind::Runtime
					   && next.Error().Code == Error::Fs_NoMoreEntries;
			break;
		}
		cleanup();

		if (!sawA || !sawB || !metadataZeroed || !cleanEnd || listed != 2)
		{
			LOG_ERROR("Unsearchable directory: a=%d b=%d zeroed=%d cleanEnd=%d listed=%d", sawA, sawB, metadataZeroed, cleanEnd, listed);
			return false;
		}
		return true;
#else
		return true; // raw-syscall fixture — Linux with the *at syscall numbers only
#endif
	}

	// A REAL open/iteration failure must be distinguishable from the clean-end
	// sentinel: the sentinel is Runtime/Fs_NoMoreEntries, while OS failures
	// carry the raw platform code as their root cause.
	static BOOL TestIterationErrorSeparation()
	{
		WCHAR missingPath[128];
		BuildTestPath(L"definitely_not_created_dir", Span<WCHAR>(missingPath));

		auto createResult = DirectoryIterator::Create(missingPath);
		if (createResult)
		{
			LOG_ERROR("Create() unexpectedly succeeded for a nonexistent directory");
			return false;
		}

		const Error &error = createResult.Error();
		BOOL isSentinel = error.Platform == Error::PlatformKind::Runtime && error.Code == Error::Fs_NoMoreEntries;
		if (isSentinel)
		{
			LOG_ERROR("Nonexistent directory misreported as clean end-of-iteration");
			return false;
		}

#if defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_MACOS) || defined(PLATFORM_IOS) || defined(PLATFORM_FREEBSD) || defined(PLATFORM_SOLARIS)
		// POSIX: the root cause must be the errno (ENOENT) tagged Posix — this
		// is what travels in the error-detail tail so the C2 can classify.
		if (error.RootPlatform() != Error::PlatformKind::Posix || error.RootCode() != 2 /* ENOENT */)
		{
			LOG_ERROR("Open failure root cause is not Posix/ENOENT (platform=%d code=%u)",
					  (INT32)error.RootPlatform(), error.RootCode());
			return false;
		}
#endif

		return true;
	}

	// Byte-exact round trip of the lossless UTF-8 <-> wide conversions:
	// well-formed input converts normally, malformed input round-trips through
	// the U+DC80+byte surrogate escape without losing a single byte.
	static BOOL TestUtf8RoundTripConversion()
	{
		struct Case
		{
			PCCHAR input;
			USIZE length;
		};

		// Well-formed: ASCII, 2-byte, 3-byte, astral (4-byte)
		const CHAR valid[] = {'a', 'h', (CHAR)0xC3, (CHAR)0xA9, 'l', 'l', 'o', ' ', (CHAR)0xE2, (CHAR)0x82, (CHAR)0xAC, ' ', (CHAR)0xF0, (CHAR)0x9F, (CHAR)0x98, (CHAR)0x80, '!'};
		// Malformed: bare 0xFF, bare 0xFE, overlong C0 80, lone continuation 0x80, ASCII 'A'
		const CHAR invalid[] = {'a', (CHAR)0xFF, (CHAR)0xFE, (CHAR)0xC0, (CHAR)0x80, (CHAR)0x80, 'A'};
		// 3-byte encoding of a surrogate (CESU-8): ED A0 80
		const CHAR cesu[] = {'x', (CHAR)0xED, (CHAR)0xA0, (CHAR)0x80, 'y'};

		const Case cases[] = {
			{valid, sizeof(valid)},
			{invalid, sizeof(invalid)},
			{cesu, sizeof(cesu)},
		};

		for (USIZE c = 0; c < sizeof(cases) / sizeof(cases[0]); c++)
		{
			Span<const CHAR> utf8(cases[c].input, cases[c].length);

			WCHAR wide[256];
			USIZE wideLen = StringUtils::Utf8ToWideLossless(utf8, Span<WCHAR>(wide, 256));
			if (wideLen == 0)
			{
				LOG_ERROR("Utf8ToWideLossless returned 0 for case %llu", (UINT64)c);
				return false;
			}

			CHAR back[256];
			USIZE backLen = UTF16::ToUTF8Lossless(Span<const WCHAR>(wide, wideLen), Span<CHAR>(back, sizeof(back)));

			if (backLen != cases[c].length)
			{
				LOG_ERROR("Round trip changed length for case %llu: %llu -> %llu",
						  (UINT64)c, (UINT64)cases[c].length, (UINT64)backLen);
				return false;
			}
			for (USIZE i = 0; i < backLen; i++)
			{
				if (back[i] != cases[c].input[i])
				{
					LOG_ERROR("Round trip changed byte %llu of case %llu", (UINT64)i, (UINT64)c);
					return false;
				}
			}
		}

		// Spot-check the escape encoding itself: byte 0xFF must become U+DCFF.
		const CHAR oneBad[] = {(CHAR)0xFF};
		WCHAR wide[8];
		USIZE wideLen = StringUtils::Utf8ToWideLossless(Span<const CHAR>(oneBad, 1), Span<WCHAR>(wide, 8));
		if (wideLen != 1 || wide[0] != (WCHAR)0xDCFF)
		{
			LOG_ERROR("Byte 0xFF did not escape to U+DCFF (len=%llu unit=0x%X)", (UINT64)wideLen, (UINT32)wide[0]);
			return false;
		}

		// And a REAL astral pair must survive: U+1F600 encoded in wide form
		// must not be unescaped even though low surrogates overlap the window.
		const CHAR emoji[] = {(CHAR)0xF0, (CHAR)0x9F, (CHAR)0x98, (CHAR)0x80};
		wideLen = StringUtils::Utf8ToWideLossless(Span<const CHAR>(emoji, sizeof(emoji)), Span<WCHAR>(wide, 8));
		CHAR back[8];
		USIZE backLen = UTF16::ToUTF8Lossless(Span<const WCHAR>(wide, wideLen), Span<CHAR>(back, sizeof(back)));
		if (backLen != sizeof(emoji) || back[0] != emoji[0] || back[3] != emoji[3])
		{
			LOG_ERROR("Astral codepoint did not survive the lossless round trip");
			return false;
		}

		return true;
	}

	// A filename that is not valid UTF-8 must be LISTED (escaped, not skipped
	// or mangled) and must be OPENABLE again through the escaped wide path —
	// the exact wire round trip the C2 performs. Linux-only: the raw-byte
	// creation needs direct syscalls.
	static BOOL TestLosslessFilenames()
	{
#if defined(PLATFORM_LINUX) && defined(TEST_HAS_DIR_SYSCALLS)
		if (!MkDir(L"lossless_dir"))
		{
			LOG_ERROR("Failed to create lossless_dir");
			return false;
		}

		// Create "bad\xFF\xFEname.bin" with raw syscalls (the wide API cannot
		// express these bytes without the escape, which is the point).
		const CHAR rawPath[] = {'t', 'e', 's', 't', '_', 'i', 'o', '_', 'r', 'o', 'o', 't', '/',
								'l', 'o', 's', 's', 'l', 'e', 's', 's', '_', 'd', 'i', 'r', '/',
								'b', 'a', 'd', (CHAR)0xFF, (CHAR)0xFE, 'n', 'a', 'm', 'e', '.', 'b', 'i', 'n', '\0'};
		SSIZE fd = System::Call(SYS_OPENAT, (USIZE)-100 /* AT_FDCWD */, (USIZE)rawPath, O_CREAT | O_WRONLY, 0600);
		if (fd < 0)
		{
			LOG_ERROR("Failed to create raw-byte filename (fd=%lld)", (INT64)fd);
			(VOID)RmDir(L"lossless_dir");
			return false;
		}
		(VOID)System::Call(SYS_CLOSE, (USIZE)fd);
		// Best-effort residue cleanup for every failure path below (raw unlink —
		// the escaped wide path is not always built yet at the failure site).
		auto cleanup = [&]()
		{
			(VOID)System::Call(TEST_SYS_UNLINKAT, (USIZE)-100, (USIZE)rawPath, 0);
			(VOID)RmDir(L"lossless_dir");
		};

		// List the directory: the entry must appear with the escaped name
		// b a d U+DCFF U+DCFE n a m e . b i n — not dropped, not mangled.
		WCHAR dirPath[128];
		BuildTestPath(L"lossless_dir", Span<WCHAR>(dirPath));
		auto createResult = DirectoryIterator::Create(dirPath);
		if (!createResult)
		{
			LOG_ERROR("Failed to iterate lossless_dir: %e", createResult.Error());
			cleanup();
			return false;
		}

		const WCHAR expected[] = {L'b', L'a', L'd', (WCHAR)0xDCFF, (WCHAR)0xDCFE, L'n', L'a', L'm', L'e', L'.', L'b', L'i', L'n', L'\0'};
		BOOL found = false;
		DirectoryIterator &iter = createResult.Value();
		while (iter.Next())
		{
			if (StringUtils::Equals((PWCHAR)iter.Get().Name, (PWCHAR)expected))
			{
				found = true;
				break;
			}
		}
		if (!found)
		{
			LOG_ERROR("Raw-byte filename was not listed with its escaped name");
			cleanup();
			return false;
		}

		// Round trip: open the file THROUGH the wide escaped path (this is
		// what the C2's ReadFile command does) and read back what we write.
		USIZE dirLen = StringUtils::Length((PWCHAR)dirPath);
		WCHAR combined[160];
		Memory::Copy(combined, dirPath, dirLen * sizeof(WCHAR));
		combined[dirLen] = L'/';
		Memory::Copy(combined + dirLen + 1, expected, 13 * sizeof(WCHAR));
		combined[dirLen + 14] = L'\0';

		auto writeOpen = File::Open((PCWCHAR)combined, File::ModeCreate | File::ModeWrite | File::ModeTruncate);
		if (!writeOpen)
		{
			LOG_ERROR("Escaped wide path failed to open for write: %e", writeOpen.Error());
			cleanup();
			return false;
		}
		const UINT8 payload[] = {0xAB, 0xCD};
		auto writeResult = writeOpen.Value().Write(Span<const UINT8>(payload, sizeof(payload)));
		writeOpen.Value().Close();
		if (!writeResult)
		{
			LOG_ERROR("Write through escaped path failed: %e", writeResult.Error());
			cleanup();
			return false;
		}

		auto readOpen = File::Open((PCWCHAR)combined, File::ModeRead);
		if (!readOpen)
		{
			LOG_ERROR("Escaped wide path failed to open for read: %e", readOpen.Error());
			cleanup();
			return false;
		}
		UINT8 got[2] = {0, 0};
		auto readResult = readOpen.Value().Read(Span<UINT8>(got, sizeof(got)));
		readOpen.Value().Close();
		if (!readResult || readResult.Value() != 2 || got[0] != 0xAB || got[1] != 0xCD)
		{
			LOG_ERROR("Read through escaped path returned wrong data");
			cleanup();
			return false;
		}

		// Cleanup through the wide path (same lossless normalization).
		if (!File::Delete((PCWCHAR)combined))
		{
			LOG_ERROR("Failed to delete raw-byte file through escaped path");
			cleanup();
			return false;
		}
		return (BOOL)RmDir(L"lossless_dir");
#else
		LOG_INFO("TestLosslessFilenames skipped on this platform (POSIX-only semantics)");
		return true;
#endif
	}

	// POSIX corner cases: symlinks, special files, odd names, EOF idempotence.
	static BOOL TestReadOnlyModeMapping()
	{
#if defined(PLATFORM_LINUX) && defined(TEST_HAS_DIR_SYSCALLS)
		// The (mode & 0222) == 0 → IsReadOnly mapping, asserted against the real
		// filesystem in BOTH directions: a freshly created writable file maps to
		// false, the same file with its write bits stripped maps to true.
		if (!MkDir(L"ro_dir"))
		{
			LOG_ERROR("Failed to create ro_dir");
			return false;
		}
		if (!CreateEmptyFile(L"ro_dir/ro_probe.bin"))
		{
			LOG_ERROR("Failed to create ro_probe.bin");
			(VOID)RmDir(L"ro_dir");
			return false;
		}
		const CHAR rawPath[] = {'t', 'e', 's', 't', '_', 'i', 'o', '_', 'r', 'o', 'o', 't', '/',
								'r', 'o', '_', 'd', 'i', 'r', '/',
								'r', 'o', '_', 'p', 'r', 'o', 'b', 'e', '.', 'b', 'i', 'n', '\0'};
		auto cleanup = [&]()
		{
			(VOID)System::Call(TEST_SYS_FCHMODAT, (USIZE)-100, (USIZE)rawPath, 0644, 0);
			(VOID)System::Call(TEST_SYS_UNLINKAT, (USIZE)-100, (USIZE)rawPath, 0);
			(VOID)RmDir(L"ro_dir");
		};
		const WCHAR probeName[] = L"ro_probe.bin";

		// One listing pass: finds the probe and reports its IsReadOnly flag.
		auto probeReadOnly = [&](BOOL &isReadOnly) -> BOOL
		{
			WCHAR dirPath[128];
			BuildTestPath(L"ro_dir", Span<WCHAR>(dirPath));
			auto createResult = DirectoryIterator::Create(dirPath);
			if (!createResult)
			{
				LOG_ERROR("Failed to iterate ro_dir: %e", createResult.Error());
				return false;
			}
			DirectoryIterator &iter = createResult.Value();
			while (iter.Next())
			{
				if (StringUtils::Equals((PWCHAR)iter.Get().Name, (PWCHAR)probeName))
				{
					isReadOnly = iter.Get().IsReadOnly;
					return true;
				}
			}
			LOG_ERROR("ro_probe.bin was not listed");
			return false;
		};

		BOOL isReadOnly = false;
		if (!probeReadOnly(isReadOnly) || isReadOnly)
		{
			LOG_ERROR("Writable file must not read as read-only");
			cleanup();
			return false;
		}
		SSIZE rc = System::Call(TEST_SYS_FCHMODAT, (USIZE)-100, (USIZE)rawPath, 0444, 0);
		if (rc != 0)
		{
			LOG_ERROR("fchmodat failed (rc=%lld)", (INT64)rc);
			cleanup();
			return false;
		}
		if (!probeReadOnly(isReadOnly) || !isReadOnly)
		{
			LOG_ERROR("File with write bits stripped (0444) must read as read-only");
			cleanup();
			return false;
		}
		cleanup();
		return true;
#else
		return true; // raw-syscall fixture — Linux with the *at syscall numbers only
#endif
	}

	static BOOL TestEnumerationCornerCases()
	{
#if defined(PLATFORM_LINUX) && defined(TEST_HAS_DIR_SYSCALLS)
		if (!MkDir(L"corner_dir")) return false;
		const CHAR base[] = "test_io_root/corner_dir/";
		constexpr USIZE baseLen = sizeof(base) - 1;
		CHAR p[512];

		// p = base + tail
		auto mkpath = [&](PCCHAR tail)
		{
			Memory::Copy(p, base, sizeof(base));
			if (tail == nullptr) return;
			USIZE n = 0;
			while (tail[n]) n++;
			Memory::Copy(p + baseLen, tail, n + 1);
		};

		BOOL ok = true;

		// Symlink to a directory: must be listed as a non-directory (lstat via NOFOLLOW).
		mkpath("target"); SSIZE tf = System::Call(SYS_OPENAT, (USIZE)-100, (USIZE)p, 0x40 | 1, 0600);
		if (tf >= 0) (VOID)System::Call(SYS_CLOSE, (USIZE)tf);
		mkpath("dirlink"); (VOID)System::Call(TEST_SYS_SYMLINKAT, (USIZE)"target", (USIZE)-100, (USIZE)p);
		// Broken symlink: entry must survive.
		mkpath("deadlink"); (VOID)System::Call(TEST_SYS_SYMLINKAT, (USIZE)"nowhere", (USIZE)-100, (USIZE)p);
		// FIFO: listed, not a directory, no crash.
		mkpath("apipe"); (VOID)System::Call(TEST_SYS_MKNODAT, (USIZE)-100, (USIZE)p, 0010000 /* S_IFIFO */ | 0666);
		// Drive-lookalike name: never flagged as a drive on POSIX.
		mkpath("C:"); auto f = System::Call(SYS_OPENAT, (USIZE)-100, (USIZE)p, 0x40 /* O_CREAT */ | 1 /* O_WRONLY */, 0600);
		if (f >= 0) (VOID)System::Call(SYS_CLOSE, (USIZE)f);
		// Hidden file.
		mkpath(".hidden"); f = System::Call(SYS_OPENAT, (USIZE)-100, (USIZE)p, 0x40 | 1, 0600);
		if (f >= 0) (VOID)System::Call(SYS_CLOSE, (USIZE)f);
		// Max-length name (255 bytes).
		CHAR longName[256];
		for (INT32 i = 0; i < 255; i++) longName[i] = 'a' + (i % 26);
		longName[255] = 0;
		mkpath(longName);
		f = System::Call(SYS_OPENAT, (USIZE)-100, (USIZE)p, 0x40 | 1, 0600);
		if (f >= 0) (VOID)System::Call(SYS_CLOSE, (USIZE)f);

		WCHAR dirPath[128];
		BuildTestPath(L"corner_dir", Span<WCHAR>(dirPath));
		auto createResult = DirectoryIterator::Create(dirPath);
		if (!createResult) { LOG_ERROR("corner Create failed: %e", createResult.Error()); (VOID)RmDir(L"corner_dir"); return false; }

		BOOL sawDirlink = false, sawDeadlink = false, sawFifo = false, sawDrive = false;
		BOOL sawHidden = false, sawLong = false, sawAstral = false;
		DirectoryIterator &iter = createResult.Value();
		BOOL eofTwice = false;
		while (true)
		{
			auto next = iter.Next();
			if (!next)
			{
				if (!(next.Error().Platform == Error::PlatformKind::Runtime && next.Error().Code == Error::Fs_NoMoreEntries))
				{
					LOG_ERROR("corner_dir ended with %e", next.Error());
					ok = false;
				}
				// EOF must be idempotent: a second call returns the sentinel again.
				auto again = iter.Next();
				eofTwice = !again && again.Error().Code == Error::Fs_NoMoreEntries;
				break;
			}
			const DirectoryEntry &e = iter.Get();
			if (StringUtils::Equals((PWCHAR)e.Name, (const WCHAR *)L"dirlink")) { sawDirlink = true; if (e.IsDirectory) { LOG_ERROR("dirlink listed as directory"); ok = false; } if (!e.IsLink) { LOG_ERROR("dirlink not flagged as a link"); ok = false; } }
			else if (StringUtils::Equals((PWCHAR)e.Name, (const WCHAR *)L"deadlink")) { sawDeadlink = true; if (!e.IsLink) { LOG_ERROR("deadlink not flagged as a link"); ok = false; } }
			else if (StringUtils::Equals((PWCHAR)e.Name, (const WCHAR *)L"apipe")) { sawFifo = true; if (e.IsDirectory) { LOG_ERROR("fifo listed as directory"); ok = false; } if (e.IsLink) { LOG_ERROR("fifo flagged as a link"); ok = false; } }
			else if (StringUtils::Equals((PWCHAR)e.Name, (const WCHAR *)L"target")) { if (e.IsLink) { LOG_ERROR("regular file flagged as a link"); ok = false; } }
			else if (StringUtils::Equals((PWCHAR)e.Name, (const WCHAR *)L"C:")) { sawDrive = true; if (e.IsDrive) { LOG_ERROR("C: flagged as drive on POSIX"); ok = false; } }
			else if (StringUtils::Equals((PWCHAR)e.Name, (const WCHAR *)L".hidden")) sawHidden = true;
			else if (StringUtils::Length((PWCHAR)e.Name) == 255) sawLong = true;
		}
		if (!sawDirlink || !sawDeadlink || !sawFifo || !sawDrive || !sawHidden || !sawLong || !eofTwice || !ok)
		{
			LOG_ERROR("corner cases: dirlink=%d deadlink=%d fifo=%d drive=%d hidden=%d long=%d eofTwice=%d",
					  sawDirlink, sawDeadlink, sawFifo, sawDrive, sawHidden, sawLong, eofTwice);
			ok = false;
		}

		// An astral (4-byte UTF-8) filename must NOT be escaped — exact name match.
		const WCHAR astral[] = {0x1F600, L'.', L't', L'x', L't', 0};
		{
			WCHAR ap[160];
			BuildTestPath(L"corner_dir", Span<WCHAR>(ap));
			USIZE dl = StringUtils::Length((PWCHAR)ap);
			Memory::Copy(ap + dl, (const WCHAR *)L"/", 2);
			Memory::Copy(ap + dl + 1, astral, 6 * sizeof(WCHAR));
			ap[dl + 6] = 0;
			auto fo = File::Open((PCWCHAR)ap, File::ModeCreate | File::ModeWrite);
			if (fo) fo.Value().Close();
		}
		createResult = DirectoryIterator::Create(dirPath);
		if (createResult)
		{
			DirectoryIterator &it2 = createResult.Value();
			while (it2.Next())
				if (StringUtils::Equals((PWCHAR)it2.Get().Name, (PWCHAR)astral)) { sawAstral = true; break; }
		}
		if (!sawAstral) { LOG_ERROR("astral filename not found unescaped"); ok = false; }

		// Cleanup (rm the fifo/links/file first, then dirs).
		const CHAR *names[] = {"dirlink", "deadlink", "apipe", "C:", ".hidden", longName, nullptr};
		for (USIZE i = 0; names[i]; i++)
		{
			mkpath(names[i]);
			(VOID)System::Call(TEST_SYS_UNLINKAT, (USIZE)-100, (USIZE)p, 0);
		}
		const WCHAR aw[] = {0x1F600, L'.', L't', L'x', L't', 0};
		{
			WCHAR ap[160];
			BuildTestPath(L"corner_dir", Span<WCHAR>(ap));
			USIZE dl = StringUtils::Length((PWCHAR)ap);
			Memory::Copy(ap + dl, (const WCHAR *)L"/", 2);
			Memory::Copy(ap + dl + 1, aw, 6 * sizeof(WCHAR));
			ap[dl + 6] = 0;
			(VOID)File::Delete((PCWCHAR)ap);
		}
		mkpath("target"); (VOID)System::Call(TEST_SYS_UNLINKAT, (USIZE)-100, (USIZE)p, 0);
		return (BOOL)RmDir(L"corner_dir") && ok;
#else
		LOG_INFO("TestEnumerationCornerCases skipped (POSIX-only)");
		return true;
#endif
	}

	// Exact-count listing across many getdents buffer refills.
	static BOOL TestLargeDirectory()
	{
#if defined(PLATFORM_LINUX) && defined(TEST_HAS_DIR_SYSCALLS)
		if (!MkDir(L"bulk_dir")) return false;
		BOOL created = true;
		const CHAR base[] = "test_io_root/bulk_dir/f";
		CHAR p[64];
		constexpr INT32 COUNT = 500;
		for (INT32 i = 0; i < COUNT; i++)
		{
			Memory::Copy(p, base, sizeof(base));
			// append decimal i
			CHAR num[12]; INT32 n = 0;
			INT32 v = i; if (v == 0) num[n++] = '0';
			while (v > 0) { num[n++] = '0' + v % 10; v /= 10; }
			USIZE bl = sizeof(base) - 1;
			for (INT32 k = 0; k < n; k++) p[bl + k] = num[n - 1 - k];
			p[bl + n] = 0;
			SSIZE fd = System::Call(SYS_OPENAT, (USIZE)-100, (USIZE)p, 0x40 | 1, 0600);
			if (fd < 0) { LOG_ERROR("bulk create failed at %d", i); created = false; break; }
			(VOID)System::Call(SYS_CLOSE, (USIZE)fd);
		}

		WCHAR dirPath[128];
		BuildTestPath(L"bulk_dir", Span<WCHAR>(dirPath));
		auto createResult = DirectoryIterator::Create(dirPath);
		if (!createResult) return false;
		INT32 seen = 0;
		DirectoryIterator &iter = createResult.Value();
		while (iter.Next())
		{
			const WCHAR *n = (PWCHAR)iter.Get().Name;
			if (n[0] == L'.' && (n[1] == 0 || (n[1] == L'.' && n[2] == 0))) continue;
			seen++;
		}
		if (seen != COUNT)
		{
			LOG_ERROR("large dir: expected %d entries, saw %d", COUNT, seen);
			// cleanup best-effort below still runs
		}
		// Cleanup
		for (INT32 i = 0; i < COUNT; i++)
		{
			Memory::Copy(p, base, sizeof(base));
			CHAR num[12]; INT32 n = 0;
			INT32 v = i; if (v == 0) num[n++] = '0';
			while (v > 0) { num[n++] = '0' + v % 10; v /= 10; }
			USIZE bl = sizeof(base) - 1;
			for (INT32 k = 0; k < n; k++) p[bl + k] = num[n - 1 - k];
			p[bl + n] = 0;
			(VOID)System::Call(TEST_SYS_UNLINKAT, (USIZE)-100, (USIZE)p, 0);
		}
		BOOL removed = (BOOL)RmDir(L"bulk_dir");
		return removed && created && seen == COUNT;
#else
		LOG_INFO("TestLargeDirectory skipped (POSIX-only)");
		return true;
#endif
	}

	// ── Tree delete (the DeleteDirectory command) ─────────────────────

	/// Creates test_io_root/<suffix> with `text` as its content.
	static BOOL WriteTestFile(PCWCHAR suffix, PCCHAR text)
	{
		WCHAR path[160];
		BuildTestPath(suffix, Span<WCHAR>(path));
		auto opened = File::Open(path, File::ModeCreate | File::ModeWrite | File::ModeTruncate);
		if (!opened)
			return false;
		UINT8 bytes[32];
		USIZE length = 0;
		while (text[length] && length < 32) { bytes[length] = (UINT8)text[length]; length++; }
		auto written = opened.Value().Write(Span<const UINT8>(bytes, length));
		return written && written.Value() == length;
	}

	static BOOL TestTreeDelete()
	{
		// test_io_root/tree_dir/{a.txt, empty/, sub/{b.txt, deep/c.txt}}
		if (!MkDir(L"tree_dir") || !MkDir(L"tree_dir\\sub") || !MkDir(L"tree_dir\\sub\\deep") || !MkDir(L"tree_dir\\empty"))
		{
			LOG_ERROR("tree fixture directories");
			return false;
		}
		if (!WriteTestFile(L"tree_dir\\a.txt", "alpha") || !WriteTestFile(L"tree_dir\\sub\\b.txt", "beta") || !WriteTestFile(L"tree_dir\\sub\\deep\\c.txt", "gamma"))
		{
			LOG_ERROR("tree fixture files");
			return false;
		}

		WCHAR path[160];
		BuildTestPath(L"tree_dir", Span<WCHAR>(path));
		TreeDeleteStats stats = {0, 0};

		// Empty-only on a non-empty directory: refused, and nothing was touched.
		auto refused = TreeDelete::Delete(path, false, stats);
		if (refused) { LOG_ERROR("empty-only delete removed a non-empty tree"); return false; }
#if defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID) || defined(PLATFORM_MACOS) || defined(PLATFORM_IOS) || defined(PLATFORM_FREEBSD) || defined(PLATFORM_SOLARIS)
		// The POSIX failure site names the cause itself: ENOTEMPTY's value is per OS.
		if (refused.Error().RootPlatform() != Error::PlatformKind::Runtime || refused.Error().RootCode() != Error::Fs_DirectoryNotEmpty)
		{
			LOG_ERROR("non-empty refusal lost its cause: %e", refused.Error());
			return false;
		}
#endif
		if (stats.EntriesDeleted != 0 || !PathExists(L"tree_dir\\a.txt") || !PathExists(L"tree_dir\\sub\\deep\\c.txt"))
		{
			LOG_ERROR("empty-only delete touched the tree");
			return false;
		}

		// Empty-only on an empty directory: gone.
		WCHAR empty[160];
		BuildTestPath(L"tree_dir\\empty", Span<WCHAR>(empty));
		if (!TreeDelete::Delete(empty, false, stats) || PathExists(L"tree_dir\\empty"))
		{
			LOG_ERROR("empty-only delete of an empty directory failed");
			return false;
		}

		// A root that is not there is an error.
		WCHAR missing[160];
		BuildTestPath(L"tree_dir\\nope", Span<WCHAR>(missing));
		if (TreeDelete::Delete(missing, true, stats)) { LOG_ERROR("a missing root deleted"); return false; }

		// Recursive: a.txt, sub/b.txt, sub/deep/c.txt, sub/deep, sub — five entries.
		stats = {0, 0};
		if (!TreeDelete::Delete(path, true, stats)) { LOG_ERROR("recursive delete failed"); return false; }
		if (stats.EntriesDeleted != 5 || stats.Failed != 0)
		{
			LOG_ERROR("recursive counts: %u deleted, %u failed", stats.EntriesDeleted, stats.Failed);
			return false;
		}
		if (PathExists(L"tree_dir") || PathExists(L"tree_dir\\sub\\deep\\c.txt")) { LOG_ERROR("recursive delete left the tree"); return false; }

		// An ordinary directory is not a link.
		if (!MkDir(L"tree_dir")) return false;
		BuildTestPath(L"tree_dir", Span<WCHAR>(path));
		auto isLink = Directory::IsLink(path);
		if (!isLink || isLink.Value()) { LOG_ERROR("a plain directory reported as a link"); return false; }
		return (BOOL)RmDir(L"tree_dir");
	}

	static BOOL TestTreeDeleteLinks()
	{
#if defined(PLATFORM_LINUX) && defined(TEST_HAS_DIR_SYSCALLS)
		// link_dir/keeper.txt must survive both deletes below.
		if (!MkDir(L"link_dir") || !WriteTestFile(L"link_dir\\keeper.txt", "keep"))
		{
			LOG_ERROR("link fixture");
			return false;
		}
		BOOL ok = true;
		TreeDeleteStats stats = {0, 0};

		// tree_root/{own.txt, lnk -> ../link_dir}: the walk removes the link itself.
		if (!MkDir(L"tree_root") || !WriteTestFile(L"tree_root\\own.txt", "own"))
		{
			LOG_ERROR("link tree fixture");
			return false;
		}
		(void)System::Call(TEST_SYS_SYMLINKAT, (USIZE)"../link_dir", (USIZE)-100, (USIZE)"test_io_root/tree_root/lnk");

		WCHAR link[160];
		BuildTestPath(L"tree_root\\lnk", Span<WCHAR>(link));
		auto linkQuery = Directory::IsLink(link);
		if (!linkQuery || !linkQuery.Value()) { LOG_ERROR("a symlink not reported as a link"); ok = false; }

		WCHAR root[160];
		BuildTestPath(L"tree_root", Span<WCHAR>(root));
		if (!TreeDelete::Delete(root, true, stats)) { LOG_ERROR("recursive delete with a link inside failed"); ok = false; }
		else if (stats.EntriesDeleted != 2 || stats.Failed != 0)
		{
			LOG_ERROR("link tree counts: %u deleted, %u failed", stats.EntriesDeleted, stats.Failed);
			ok = false;
		}
		if (PathExists(L"tree_root") || PathExists(L"tree_root\\lnk")) { LOG_ERROR("the link tree was left behind"); ok = false; }
		if (!PathExists(L"link_dir\\keeper.txt")) { LOG_ERROR("the walk followed the link and deleted its target"); ok = false; }

		// A root that is itself a link: the link goes, the target stays.
		(void)System::Call(TEST_SYS_SYMLINKAT, (USIZE)"link_dir", (USIZE)-100, (USIZE)"test_io_root/rootlink");
		BuildTestPath(L"rootlink", Span<WCHAR>(link));
		linkQuery = Directory::IsLink(link);
		if (!linkQuery || !linkQuery.Value()) { LOG_ERROR("a symlink root not reported as a link"); ok = false; }
		stats = {0, 0};
		if (!TreeDelete::Delete(link, true, stats) || stats.EntriesDeleted != 1) { LOG_ERROR("symlink root delete failed"); ok = false; }
		if (PathExists(L"rootlink")) { LOG_ERROR("the symlink root is still there"); ok = false; }
		if (!PathExists(L"link_dir\\keeper.txt")) { LOG_ERROR("deleting a symlink root removed its target"); ok = false; }

		if (!RmFile(L"link_dir\\keeper.txt") || !RmDir(L"link_dir")) ok = false;
		return ok;
#else
		LOG_INFO("TestTreeDeleteLinks skipped (needs the symlink syscall)");
		return true;
#endif
	}

	static BOOL TestTreeDeleteDepthCap()
	{
		// MaxDepth + 2 nested directories with a file at the bottom: the levels
		// past the cap are counted failed, and the root stays where it was.
		WCHAR path[512];
		USIZE length = BuildTestPath(nullptr, Span<WCHAR>(path));
		constexpr USIZE levels = TreeDelete::MaxDepth + 2;
		for (USIZE i = 0; i < levels; i++)
		{
			path[length++] = (WCHAR)PATH_SEPARATOR;
			path[length++] = L'd';
			path[length++] = L'0' + (WCHAR)(i / 10);
			path[length++] = L'0' + (WCHAR)(i % 10);
			path[length] = 0;
			if (!Directory::Create(path)) { LOG_ERROR("depth fixture level %u", (UINT32)i); return false; }
		}
		path[length++] = (WCHAR)PATH_SEPARATOR;
		path[length++] = L'b';
		path[length] = 0;
		auto bottom = File::Open(path, File::ModeCreate | File::ModeWrite);
		if (!bottom) { LOG_ERROR("depth fixture bottom file"); return false; }
		bottom.Value().Close();
		length -= 2; // back to the deepest directory

		WCHAR root[160];
		BuildTestPath(L"d00", Span<WCHAR>(root));
		TreeDeleteStats stats = {0, 0};
		BOOL ok = true;
		if (TreeDelete::Delete(root, true, stats)) { LOG_ERROR("a tree past the depth cap was fully deleted"); ok = false; }
		if (stats.Failed == 0) { LOG_ERROR("the depth cap was not counted as a failure"); ok = false; }
		if (!PathExists(L"d00")) { LOG_ERROR("the root was removed despite the cap"); ok = false; }

		// Wind the fixture back up: the bottom file, then every level, deepest first.
		path[length++] = (WCHAR)PATH_SEPARATOR;
		path[length++] = L'b';
		path[length] = 0;
		if (!File::Delete(path)) ok = false;
		length -= 2;
		for (USIZE i = levels; i > 0; i--)
		{
			path[length] = 0;
			if (!Directory::Delete(path)) { LOG_ERROR("depth fixture cleanup at level %u", (UINT32)(i - 1)); ok = false; }
			length -= 4;
		}
		return ok;
	}

	static BOOL TestTreeDeleteActions()
	{
		// The walk's per-entry decision on synthetic entries: the entry's own flags first,
		// then the fresh link check — a reported directory nobody could vouch for (d_type
		// unknown, its stat failed) is removed as a leaf, never walked.
		DirectoryEntry plainDir = {};
		plainDir.IsDirectory = true;
		DirectoryEntry file = {};
		DirectoryEntry link = {};
		link.IsDirectory = true; // a junction reports as a directory too
		link.IsLink = true;

		constexpr USIZE cap = TreeDelete::MaxDepth;
		BOOL ok = true;
		if (TreeDelete::ActionFor(plainDir, true, false, 0) != TreeDelete::TreeEntryAction::Recurse) { LOG_ERROR("a vouched-for directory should be walked"); ok = false; }
		if (TreeDelete::ActionFor(plainDir, true, false, cap) != TreeDelete::TreeEntryAction::DeleteDirectory) { LOG_ERROR("the depth cap should stop the walk"); ok = false; }
		if (TreeDelete::ActionFor(plainDir, false, false, 0) != TreeDelete::TreeEntryAction::DeleteDirectory) { LOG_ERROR("an unverified directory must be removed as a leaf"); ok = false; }
		if (TreeDelete::ActionFor(plainDir, true, true, 0) != TreeDelete::TreeEntryAction::DeleteLink) { LOG_ERROR("a directory the link check calls a link must go as a link"); ok = false; }
		if (TreeDelete::ActionFor(link, true, false, 0) != TreeDelete::TreeEntryAction::DeleteLink) { LOG_ERROR("a flagged link is removed as a link whatever the check says"); ok = false; }
		if (TreeDelete::ActionFor(file, false, false, 0) != TreeDelete::TreeEntryAction::DeleteFile) { LOG_ERROR("a plain file is deleted as a file"); ok = false; }
		return ok;
	}

	static BOOL TestDirectoryExists()
	{
		// exists_dir/{file.txt}: the directory answers TRUE, the file FALSE, a path
		// that is not there FALSE (an answer, not an error), a link to the directory
		// FALSE — it is a link, and IsLink says so.
		if (!MkDir(L"exists_dir") || !WriteTestFile(L"exists_dir\\file.txt", "x"))
		{
			LOG_ERROR("exists fixture");
			return false;
		}
		BOOL ok = true;
		WCHAR path[160];
		BuildTestPath(L"exists_dir", Span<WCHAR>(path));
		auto directory = Directory::Exists(path);
		if (!directory || !directory.Value()) { LOG_ERROR("a directory did not answer exists"); ok = false; }

		BuildTestPath(L"exists_dir\\file.txt", Span<WCHAR>(path));
		directory = Directory::Exists(path);
		if (!directory || directory.Value()) { LOG_ERROR("a file answered exists as a directory"); ok = false; }

		BuildTestPath(L"exists_dir\\nope", Span<WCHAR>(path));
		directory = Directory::Exists(path);
		if (!directory || directory.Value()) { LOG_ERROR("a missing path did not answer as not-a-directory"); ok = false; }

#if defined(PLATFORM_LINUX) && defined(TEST_HAS_DIR_SYSCALLS)
		(void)System::Call(TEST_SYS_SYMLINKAT, (USIZE)"exists_dir", (USIZE)-100, (USIZE)"test_io_root/exists_link");
		BuildTestPath(L"exists_link", Span<WCHAR>(path));
		directory = Directory::Exists(path);
		if (!directory || directory.Value()) { LOG_ERROR("a link to a directory answered exists as a directory"); ok = false; }
		if (!RmFile(L"exists_link")) ok = false;
#endif
		if (!RmFile(L"exists_dir\\file.txt") || !RmDir(L"exists_dir")) ok = false;
		return ok;
	}

	static BOOL TestFileDelete()
	{
		// del_dir/{gone.txt, keeper.txt}: a file goes; a directory is refused before
		// anything is touched — EFI's delete would remove a non-empty directory and
		// report success, so every platform refuses the same way, by the beacon's own
		// check; a missing path fails; a link goes as itself.
		if (!MkDir(L"del_dir") || !WriteTestFile(L"del_dir\\gone.txt", "bye") || !WriteTestFile(L"del_dir\\keeper.txt", "stay"))
		{
			LOG_ERROR("file delete fixture");
			return false;
		}
		WCHAR path[160];
		BuildTestPath(L"del_dir\\gone.txt", Span<WCHAR>(path));
		if (!FileDelete::Delete(path) || PathExists(L"del_dir\\gone.txt")) { LOG_ERROR("file delete left the file"); return false; }

		BuildTestPath(L"del_dir", Span<WCHAR>(path));
		auto refused = FileDelete::Delete(path);
		if (refused) { LOG_ERROR("file delete removed a directory"); return false; }
		if (refused.Error().RootPlatform() != Error::PlatformKind::Runtime || refused.Error().RootCode() != Error::Fs_IsDirectory)
		{
			LOG_ERROR("directory refusal lost its cause: %e", refused.Error());
			return false;
		}
		if (!PathExists(L"del_dir") || !PathExists(L"del_dir\\keeper.txt")) { LOG_ERROR("the directory refusal touched the directory"); return false; }

		BuildTestPath(L"del_dir\\nope.txt", Span<WCHAR>(path));
		if (FileDelete::Delete(path)) { LOG_ERROR("a missing file deleted"); return false; }

		BOOL ok = true;
#if defined(PLATFORM_LINUX) && defined(TEST_HAS_DIR_SYSCALLS)
		(void)System::Call(TEST_SYS_SYMLINKAT, (USIZE)"keeper.txt", (USIZE)-100, (USIZE)"test_io_root/del_dir/lnk");
		BuildTestPath(L"del_dir\\lnk", Span<WCHAR>(path));
		if (!FileDelete::Delete(path) || PathExists(L"del_dir\\lnk")) { LOG_ERROR("file symlink delete failed"); ok = false; }
		if (!PathExists(L"del_dir\\keeper.txt")) { LOG_ERROR("deleting a file symlink removed its target"); ok = false; }
#endif
		if (!RmFile(L"del_dir\\keeper.txt") || !RmDir(L"del_dir")) ok = false;
		return ok;
	}

	static BOOL TestAppendWritesAtEnd()
	{
		// "abc" then an appended "d" reads back "abcd" on every platform: the append
		// handle must land at the end — NT writes at the file pointer (0 after open)
		// unless the handle is append-only, and EFI has no append mode at all (the
		// handle is positioned by hand, and a positioning that cannot be done fails
		// the open rather than overwrite the head).
		if (!WriteTestFile(L"append.bin", "abc")) { LOG_ERROR("append fixture"); return false; }
		auto appending = OpenTestFile(L"append.bin", File::ModeWrite | File::ModeAppend);
		if (!appending) { LOG_ERROR("append open failed: %e", appending.Error()); return false; }
		auto written = appending.Value().Write(Span<const UINT8>((const UINT8 *)"d", 1));
		appending.Value().Close();
		if (!written || written.Value() != 1) { LOG_ERROR("append write failed"); return false; }

		auto reading = OpenTestFile(L"append.bin", File::ModeRead);
		if (!reading) { LOG_ERROR("append read-open failed"); return false; }
		CHAR buffer[8] = {};
		auto read = reading.Value().Read(Span<UINT8>((UINT8 *)buffer, sizeof(buffer)));
		reading.Value().Close();
		if (!read || read.Value() != 4 || buffer[0] != 'a' || buffer[1] != 'b' || buffer[2] != 'c' || buffer[3] != 'd')
		{
			LOG_ERROR("append did not land at the end");
			return false;
		}
		return RmFile(L"append.bin");
	}

	static BOOL TestWriteRefusesSpecialFiles()
	{
#if defined(PLATFORM_LINUX) && defined(TEST_HAS_DIR_SYSCALLS)
		// A FIFO with no reader blocks open(O_WRONLY) before a byte is written —
		// the command loop would never return. An upload target that exists must
		// be a regular file; the open refuses anything else before the syscall.
		constexpr USIZE S_IFIFO = 0x1000;
		(void)System::Call(TEST_SYS_MKNODAT, (USIZE)-100, (USIZE)"test_io_root/upload.fifo", (USIZE)(S_IFIFO | 0600), (USIZE)0);
		WCHAR path[160];
		BuildTestPath(L"upload.fifo", Span<WCHAR>(path));
		BOOL ok = true;
		auto first = File::Open(path, File::ModeCreate | File::ModeWrite | File::ModeTruncate);
		if (first) { first.Value().Close(); LOG_ERROR("a FIFO opened as an upload target"); ok = false; }
		auto appended = File::Open(path, File::ModeWrite | File::ModeAppend);
		if (appended) { appended.Value().Close(); LOG_ERROR("a FIFO opened for append"); ok = false; }
		(void)System::Call(TEST_SYS_UNLINKAT, (USIZE)-100, (USIZE)"test_io_root/upload.fifo", (USIZE)0);

		// A regular file still opens for writing, and a missing one is created.
		if (!WriteTestFile(L"regular.txt", "ok") || !RmFile(L"regular.txt")) ok = false;
		return ok;
#else
		return true;
#endif
	}

	static BOOL TestIteratorRefusesAFile()
	{
		// A file path is not a directory, whatever Open takes: iterating one must
		// fail, never read as empty — FAT under OVMF hands a zero-byte file to Read
		// as a clean end, which an empty-only delete would have taken for an empty
		// directory and then removed, and a POSIX open without O_DIRECTORY (RISC-V)
		// hands a file to getdents as an error instead of refusing at the open.
		if (!CreateEmptyFile(L"iter_file.bin")) return false;
		WCHAR path[128];
		BuildTestPath(L"iter_file.bin", Span<WCHAR>(path));
		auto created = DirectoryIterator::Create(path);
		if (created) { created.Value().Close(); LOG_ERROR("iterating a file succeeded"); return false; }

		TreeDeleteStats stats = {0, 0};
		if (TreeDelete::Delete(path, false, stats)) { LOG_ERROR("an empty-only delete removed a file as a directory"); return false; }
		if (!PathExists(L"iter_file.bin")) { LOG_ERROR("the file did not survive the directory delete"); return false; }
		return RmFile(L"iter_file.bin");
	}

	static BOOL TestTreeDeleteTrailingSeparator()
	{
		// A root path that ends in a separator names the directory all the same;
		// the separator is dropped before the link check, because POSIX resolves
		// "link/" as the link's TARGET whatever no-follow flag the stat carries.
		if (!MkDir(L"trail_dir")) return false;
		WCHAR path[160];
		BuildTestPath(L"trail_dir\\", Span<WCHAR>(path));
		TreeDeleteStats stats = {0, 0};
		if (!TreeDelete::Delete(path, false, stats) || PathExists(L"trail_dir")) { LOG_ERROR("empty-only delete with a trailing separator failed"); return false; }

#if defined(PLATFORM_LINUX) && defined(TEST_HAS_DIR_SYSCALLS)
		// trail_target/keeper.txt must survive: "trail_link/" is the LINK, not the target.
		if (!MkDir(L"trail_target") || !WriteTestFile(L"trail_target\\keeper.txt", "keep")) { LOG_ERROR("trailing-separator link fixture"); return false; }
		(void)System::Call(TEST_SYS_SYMLINKAT, (USIZE)"trail_target", (USIZE)-100, (USIZE)"test_io_root/trail_link");
		BuildTestPath(L"trail_link/", Span<WCHAR>(path)); // the literal POSIX separator
		stats = {0, 0};
		if (!TreeDelete::Delete(path, true, stats) || stats.EntriesDeleted != 1) { LOG_ERROR("a symlink root with a trailing separator was not removed as a link"); return false; }
		if (PathExists(L"trail_link")) { LOG_ERROR("the symlink root is still there"); return false; }
		if (!PathExists(L"trail_target\\keeper.txt")) { LOG_ERROR("the trailing separator led the walk into the link target"); return false; }
		if (!RmFile(L"trail_target\\keeper.txt") || !RmDir(L"trail_target")) return false;
#endif
		return true;
	}

	static BOOL TestTreeDeleteBackslashName()
	{
#if defined(PLATFORM_LINUX) && defined(TEST_HAS_DIR_SYSCALLS)
		// bs_dir/{decoy.txt, a/b.txt, "a\b.txt"}: the last name holds a literal
		// backslash — legal on POSIX — and every platform call normalizes it into a
		// separator, so acting on it would reach a/b.txt instead. The walk leaves it
		// in place and counts it; the others go; the root, still holding it, stays.
		if (!MkDir(L"bs_dir") || !MkDir(L"bs_dir\\a") || !WriteTestFile(L"bs_dir\\decoy.txt", "x") || !WriteTestFile(L"bs_dir\\a\\b.txt", "y"))
		{
			LOG_ERROR("backslash fixture");
			return false;
		}
		SSIZE fd = System::Call(SYS_OPENAT, (USIZE)-100, (USIZE)"test_io_root/bs_dir/a\\b.txt", O_WRONLY | O_CREAT | O_TRUNC, 0600);
		if (fd < 0) { LOG_ERROR("cannot create a backslash name: %d", (INT32)fd); return false; }
		(void)System::Call(SYS_CLOSE, (USIZE)fd);

		WCHAR path[160];
		BuildTestPath(L"bs_dir", Span<WCHAR>(path));
		TreeDeleteStats stats = {0, 0};
		if (TreeDelete::Delete(path, true, stats)) { LOG_ERROR("the walk reported success while one entry is unreachable"); return false; }
		if (stats.EntriesDeleted != 3 || stats.Failed != 1) { LOG_ERROR("backslash counts: %u deleted, %u failed", stats.EntriesDeleted, stats.Failed); return false; }
		if (PathExists(L"bs_dir\\decoy.txt") || PathExists(L"bs_dir\\a")) { LOG_ERROR("the reachable entries were left behind"); return false; }

		fd = System::Call(SYS_OPENAT, (USIZE)-100, (USIZE)"test_io_root/bs_dir/a\\b.txt", O_RDONLY, 0);
		if (fd < 0) { LOG_ERROR("the backslash-named file did not survive"); return false; }
		(void)System::Call(SYS_CLOSE, (USIZE)fd);
		(void)System::Call(TEST_SYS_UNLINKAT, (USIZE)-100, (USIZE)"test_io_root/bs_dir/a\\b.txt", (USIZE)0);
		return RmDir(L"bs_dir");
#else
		return true;
#endif
	}

	static BOOL TestTreeDeleteRootForms()
	{
		// RootLength: trailing separators go; a bare root keeps its one, and so does a
		// drive root — on Windows alone, where `C:` is drive-relative (whatever the
		// current directory on that drive is); elsewhere `x:` is an ordinary name
		// and a link so named must lose its separator like any other root.
#if defined(PLATFORM_WINDOWS)
		constexpr USIZE driveRootLength = 3;
#else
		constexpr USIZE driveRootLength = 2;
#endif
		if (TreeDelete::RootLength(L"/") != 1 || TreeDelete::RootLength(L"C:\\") != driveRootLength || TreeDelete::RootLength(L"C:/") != driveRootLength)
		{
			LOG_ERROR("a root separator was dropped or kept on the wrong platform");
			return false;
		}
		if (TreeDelete::RootLength(L"/a/b/") != 4 || TreeDelete::RootLength(L"/a/b//") != 4 || TreeDelete::RootLength(L"rel\\dir\\") != 7 || TreeDelete::RootLength(L"a") != 1)
		{
			LOG_ERROR("trailing separators not dropped");
			return false;
		}

		// A bare filesystem root is never a delete root; a mounted path is not bare.
#if defined(PLATFORM_WINDOWS)
		if (!TreeDelete::IsFilesystemRoot(L"C:\\") || !TreeDelete::IsFilesystemRoot(L"C:") || !TreeDelete::IsFilesystemRoot(L"\\") ||
		    !TreeDelete::IsFilesystemRoot(L"\\\\srv\\share") || !TreeDelete::IsFilesystemRoot(L"\\\\srv\\share\\") ||
		    TreeDelete::IsFilesystemRoot(L"C:\\work") || TreeDelete::IsFilesystemRoot(L"\\\\srv\\share\\dir") || TreeDelete::IsFilesystemRoot(L"C"))
		{
			LOG_ERROR("Windows root forms mis-read");
			return false;
		}
		// The NT spellings of the same roots resolve where their DOS forms do.
		if (!TreeDelete::IsFilesystemRoot(L"\\\\?\\C:\\") || !TreeDelete::IsFilesystemRoot(L"\\\\.\\C:") ||
		    !TreeDelete::IsFilesystemRoot(L"\\\\?\\UNC\\srv\\share\\") || !TreeDelete::IsFilesystemRoot(L"\\\\?\\Volume{123}\\") ||
		    TreeDelete::IsFilesystemRoot(L"\\\\?\\C:\\work") || TreeDelete::IsFilesystemRoot(L"\\\\?\\UNC\\srv\\share\\dir"))
		{
			LOG_ERROR("NT root spellings mis-read");
			return false;
		}
		// Drive-relative roots hide a dot in their first component and resolve
		// against the drive's current directory: refused like dot-component ones.
		if (!TreeDelete::IsDriveRelative(L"C:dir") || !TreeDelete::IsDriveRelative(L"C:.") || !TreeDelete::IsDriveRelative(L"C:..") ||
		    TreeDelete::IsDriveRelative(L"C:\\dir") || TreeDelete::IsDriveRelative(L"C:") || TreeDelete::IsDriveRelative(L"\\\\srv\\share\\dir"))
		{
			LOG_ERROR("drive-relative roots mis-read");
			return false;
		}
#elif defined(PLATFORM_UEFI)
		if (!TreeDelete::IsFilesystemRoot(L"\\") || !TreeDelete::IsFilesystemRoot(L"/") || TreeDelete::IsFilesystemRoot(L"\\test_io_root"))
		{
			LOG_ERROR("UEFI root forms mis-read");
			return false;
		}
#else
		// Either separator spelling is the root once the platform layer normalizes it.
		if (!TreeDelete::IsFilesystemRoot(L"/") || !TreeDelete::IsFilesystemRoot(L"\\") || TreeDelete::IsFilesystemRoot(L"/tmp") ||
		    TreeDelete::IsFilesystemRoot(L"C:\\") || TreeDelete::IsFilesystemRoot(L""))
		{
			LOG_ERROR("POSIX root forms mis-read");
			return false;
		}
#endif

		// Dot components: "/a/b/.." is /a and "./x" is x — neither names the
		// directory it spells; ".hidden", "..b" and "b..." are ordinary names.
		if (!TreeDelete::HasDotComponent(L"/a/b/..") || !TreeDelete::HasDotComponent(L"/a/./b") || !TreeDelete::HasDotComponent(L"..") ||
		    TreeDelete::HasDotComponent(L"/a/b") || TreeDelete::HasDotComponent(L"/a/.hidden") ||
		    TreeDelete::HasDotComponent(L"/a/..b") || TreeDelete::HasDotComponent(L"/a/b..."))
		{
			LOG_ERROR("dot components mis-read");
			return false;
		}

		// A name the platform layer would rewrite is unreachable: the walk leaves it
		// in place rather than act on the entry the rewritten path names.
#if defined(PLATFORM_WINDOWS)
		if (!TreeDelete::NameEscapesNormalization(L"file.") || !TreeDelete::NameEscapesNormalization(L"file ") ||
		    TreeDelete::NameEscapesNormalization(L"a.b") || TreeDelete::NameEscapesNormalization(L"a\\b") ||
		    TreeDelete::NameEscapesNormalization(L""))
		{
			LOG_ERROR("Windows normalization-escaping names mis-read");
			return false;
		}
#elif defined(PLATFORM_UEFI)
		if (TreeDelete::NameEscapesNormalization(L"file.") || TreeDelete::NameEscapesNormalization(L"file ") ||
		    TreeDelete::NameEscapesNormalization(L"a\\b") || TreeDelete::NameEscapesNormalization(L""))
		{
			LOG_ERROR("UEFI names mis-read as escaping normalization");
			return false;
		}
#else
		if (!TreeDelete::NameEscapesNormalization(L"a\\b") || TreeDelete::NameEscapesNormalization(L"file.") ||
		    TreeDelete::NameEscapesNormalization(L"file ") || TreeDelete::NameEscapesNormalization(L""))
		{
			LOG_ERROR("POSIX normalization-escaping names mis-read");
			return false;
		}
#endif

		// The walk itself: "<root>/dot_dir/.." must be refused with the parent's
		// contents intact — the walk never lists /a through "/a/b/..".
		if (!MkDir(L"dot_dir") || !WriteTestFile(L"keeper.txt", "keep")) { LOG_ERROR("dot-component fixture"); return false; }
		WCHAR path[160];
		BuildTestPath(L"dot_dir\\..", Span<WCHAR>(path));
		TreeDeleteStats stats = {0, 0};
		if (TreeDelete::Delete(path, true, stats) || stats.EntriesDeleted != 0) { LOG_ERROR("a dot-component root was walked"); return false; }
		BuildTestPath(L".\\dot_dir", Span<WCHAR>(path));
		if (TreeDelete::Delete(path, true, stats) || stats.EntriesDeleted != 0) { LOG_ERROR("a dot-component root was walked"); return false; }
		if (!PathExists(L"keeper.txt") || !PathExists(L"dot_dir")) { LOG_ERROR("a refused root cost an entry"); return false; }
		return RmFile(L"keeper.txt") && RmDir(L"dot_dir");
	}

	static BOOL TestCleanup()
	{
		// Delete files first (from deepest to shallowest)

		// Second level files
		if (!RmFile(L"level1_dir1\\level2_dir1\\deep_file1.txt"))
		{
			LOG_ERROR("Failed to delete deep_file1.txt");
			return false;
		}
		if (!RmFile(L"level1_dir1\\level2_dir2\\deep_file2.txt"))
		{
			LOG_ERROR("Failed to delete deep_file2.txt");
			return false;
		}
		if (!RmFile(L"level1_dir2\\level2_dir3\\deep_file3.txt"))
		{
			LOG_ERROR("Failed to delete deep_file3.txt");
			return false;
		}
		if (!RmFile(L"level1_dir2\\level2_dir4\\deep_file4.txt"))
		{
			LOG_ERROR("Failed to delete deep_file4.txt");
			return false;
		}
		if (!RmFile(L"level1_dir3\\level2_dir5\\deep_file5.txt"))
		{
			LOG_ERROR("Failed to delete deep_file5.txt");
			return false;
		}

		// First level files
		if (!RmFile(L"level1_dir1\\file1.txt"))
		{
			LOG_ERROR("Failed to delete file1.txt");
			return false;
		}
		if (!RmFile(L"level1_dir1\\extra1.txt"))
		{
			LOG_ERROR("Failed to delete extra1.txt");
			return false;
		}
		if (!RmFile(L"level1_dir1\\extra2.txt"))
		{
			LOG_ERROR("Failed to delete extra2.txt");
			return false;
		}
		if (!RmFile(L"level1_dir1\\binary_test.dat"))
		{
			LOG_ERROR("Failed to delete binary_test.dat");
			return false;
		}
		if (!RmFile(L"level1_dir2\\file2.txt"))
		{
			LOG_ERROR("Failed to delete file2.txt");
			return false;
		}
		if (!RmFile(L"level1_dir2\\offset_test.dat"))
		{
			LOG_ERROR("Failed to delete offset_test.dat");
			return false;
		}
#if !defined(PLATFORM_UEFI) && ((__POINTER_WIDTH__ == 64) || defined(PLATFORM_LINUX) || defined(PLATFORM_ANDROID))
		if (!RmFile(L"level1_dir2\\sparse_4gb_test.dat"))
		{
			LOG_ERROR("Failed to delete sparse_4gb_test.dat");
			return false;
		}
#endif // 64-bit seek gate — must match Test 4 above
		if (!RmFile(L"level1_dir3\\file3.txt"))
		{
			LOG_ERROR("Failed to delete file3.txt");
			return false;
		}

		// Root level files
		if (!RmFile(L"root_file.txt"))
		{
			LOG_ERROR("Failed to delete root_file.txt");
			return false;
		}
		if (!RmFile(L"test_write_read.txt"))
		{
			LOG_ERROR("Failed to delete test_write_read.txt");
			return false;
		}

		// Delete directories (from deepest to shallowest)

		// Second level directories
		if (!RmDir(L"level1_dir1\\level2_dir1"))
		{
			LOG_ERROR("Failed to delete level2_dir1");
			return false;
		}
		if (!RmDir(L"level1_dir1\\level2_dir2"))
		{
			LOG_ERROR("Failed to delete level2_dir2");
			return false;
		}
		if (!RmDir(L"level1_dir2\\level2_dir3"))
		{
			LOG_ERROR("Failed to delete level2_dir3");
			return false;
		}
		if (!RmDir(L"level1_dir2\\level2_dir4"))
		{
			LOG_ERROR("Failed to delete level2_dir4");
			return false;
		}
		if (!RmDir(L"level1_dir3\\level2_dir5"))
		{
			LOG_ERROR("Failed to delete level2_dir5");
			return false;
		}

		// First level directories
		if (!RmDir(L"level1_dir1"))
		{
			LOG_ERROR("Failed to delete level1_dir1");
			return false;
		}
		if (!RmDir(L"level1_dir2"))
		{
			LOG_ERROR("Failed to delete level1_dir2");
			return false;
		}
		if (!RmDir(L"level1_dir3"))
		{
			LOG_ERROR("Failed to delete level1_dir3");
			return false;
		}

		// Root directory
		if (!RmDir(nullptr))
		{
			LOG_ERROR("Failed to delete test_io_root");
			return false;
		}

		// Verify cleanup was successful
		if (PathExists(nullptr))
		{
			LOG_ERROR("test_io_root still exists after cleanup");
			return false;
		}

		return true;
	}
};
