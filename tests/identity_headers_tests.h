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

		// A multibyte character is never split: one that does not fit ends the value whole
		{
			const CHAR name[] = {'a', (CHAR)0xD1, (CHAR)0x85, 'b', '\0'};   // a, U+0445, b
			CHAR out[3];                                                    // room for 'a' and one byte more
			const CHAR *got = IdentityHeaders::SanitizeValue(name, Span<CHAR>(out, sizeof(out)));
			if (got == nullptr || !StringUtils::Compare(got, "a"))
			{
				LOG_ERROR("  FAILED: a character that does not fit the buffer must not be split");
				allPassed = false;
			}
		}

		// A 4-byte character rides whole, and is dropped whole when only part of it fits
		{
			const CHAR name[] = {'a', (CHAR)0xF0, (CHAR)0x9F, (CHAR)0x98, (CHAR)0x80, 'b', '\0'};   // a, U+1F600, b
			CHAR out[16];
			const CHAR *got = IdentityHeaders::SanitizeValue(name, Span<CHAR>(out, sizeof(out)));
			if (got == nullptr || !StringUtils::Compare(got, name))
			{
				LOG_ERROR("  FAILED: a 4-byte character must ride byte for byte");
				allPassed = false;
			}
			CHAR small[4];                                                   // room for 'a' and three bytes: not the whole character
			got = IdentityHeaders::SanitizeValue(name, Span<CHAR>(small, sizeof(small)));
			if (got == nullptr || !StringUtils::Compare(got, "a"))
			{
				LOG_ERROR("  FAILED: a 4-byte character that does not fit must not be split");
				allPassed = false;
			}
		}

		// A source that ends mid-character (a truncated environment copy): the dangling lead is
		// malformed and becomes '?', the rest of the value is kept
		{
			const CHAR cut[] = {'a', (CHAR)0xD1, 'b', '\0'};                 // a, half of U+0445, b
			CHAR out[16];
			const CHAR *got = IdentityHeaders::SanitizeValue(cut, Span<CHAR>(out, sizeof(out)));
			if (got == nullptr || !StringUtils::Compare(got, "a?b"))
			{
				LOG_ERROR("  FAILED: a source ending mid-character must mark the dangling lead and keep the rest");
				allPassed = false;
			}
		}

		// A byte that is no valid UTF-8 start becomes '?'
		{
			const CHAR stray[] = {'a', (CHAR)0x85, 'b', (CHAR)0xC0, 'c', '\0'};   // a stray continuation, an overlong lead
			CHAR out[16];
			const CHAR *got = IdentityHeaders::SanitizeValue(stray, Span<CHAR>(out, sizeof(out)));
			if (got == nullptr || !StringUtils::Compare(got, "a?b?c"))
			{
				LOG_ERROR("  FAILED: a byte that starts no valid character must become '?'");
				allPassed = false;
			}
		}

		// Overlong forms, UTF-16 surrogates and code points above U+10FFFF are no characters
		{
			const CHAR bad[] = {'a',
				(CHAR)0xC1, (CHAR)0xBF,                     // overlong 2-byte form
				(CHAR)0xE0, (CHAR)0x80, (CHAR)0x80,         // overlong 3-byte form
				(CHAR)0xED, (CHAR)0xA0, (CHAR)0x80,         // U+D800, a UTF-16 surrogate
				(CHAR)0xF4, (CHAR)0x90, (CHAR)0x80, (CHAR)0x80,   // above U+10FFFF
				'b', '\0'};
			CHAR out[32];
			const CHAR *got = IdentityHeaders::SanitizeValue(bad, Span<CHAR>(out, sizeof(out)));
			if (got == nullptr || !StringUtils::Compare(got, "a????????????b"))
			{
				LOG_ERROR("  FAILED: an overlong form, a surrogate or an out-of-range code point must become '?' bytes");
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
