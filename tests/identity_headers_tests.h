#pragma once

#include "beacon/identity_headers.h"
#include "core/string/string.h"
#include "tests.h"

class IdentityHeadersTests
{
public:
	static BOOL RunAll()
	{
		BOOL allPassed = true;

		LOG_INFO("Running Identity Header Tests...");

		// ASCII rides verbatim
		{
			CHAR out[64];
			const CHAR *got = IdentityHeaders::SanitizeValue("DESKTOP-1", Span<CHAR>(out, sizeof(out)));
			if (got == nullptr || !StringUtils::Compare(got, "DESKTOP-1"))
			{
				LOG_ERROR("  FAILED: an ASCII name must ride verbatim");
				allPassed = false;
			}
		}

		// A Cyrillic name arrives from the environment as UTF-8 (D1 85 = U+0445): every byte survives
		{
			const CHAR name[] = {'8', '-', '1', '-', (CHAR)0xD1, (CHAR)0x85, '3', '2', '\0'};
			CHAR out[64];
			const CHAR *got = IdentityHeaders::SanitizeValue(name, Span<CHAR>(out, sizeof(out)));
			if (got == nullptr || !StringUtils::Compare(got, name))
			{
				LOG_ERROR("  FAILED: a UTF-8 name must reach the wire byte for byte, never as '?'");
				allPassed = false;
			}
		}

		// Every control byte and DEL become '?'; the rest of the value stays
		{
			const CHAR raw[] = {'a', (CHAR)0x01, 'b', '\r', 'c', '\n', 'd', (CHAR)0x7F, 'e', '\0'};
			CHAR out[64];
			const CHAR *got = IdentityHeaders::SanitizeValue(raw, Span<CHAR>(out, sizeof(out)));
			if (got == nullptr || !StringUtils::Compare(got, "a?b?c?d?e"))
			{
				LOG_ERROR("  FAILED: a control byte or DEL must become '?', nothing else");
				allPassed = false;
			}
		}

		// A null source is an empty string; a short buffer truncates and still terminates
		{
			CHAR out[4];
			const CHAR *got = IdentityHeaders::SanitizeValue(nullptr, Span<CHAR>(out, sizeof(out)));
			if (got == nullptr || got[0] != '\0')
			{
				LOG_ERROR("  FAILED: a null value must yield an empty string");
				allPassed = false;
			}
			got = IdentityHeaders::SanitizeValue("abcdef", Span<CHAR>(out, sizeof(out)));
			if (got == nullptr || !StringUtils::Compare(got, "abc"))
			{
				LOG_ERROR("  FAILED: a short buffer must truncate and terminate");
				allPassed = false;
			}
		}

		if (allPassed)
			LOG_INFO("All identity header tests passed!");
		else
			LOG_ERROR("Some identity header tests failed!");

		return allPassed;
	}
};
