#pragma once

#include "runtime.h"

/**
 * The identity values the host names itself by (X-Device-Name, X-User-Id).
 *
 * @details They arrive from the environment as UTF-8 - a Cyrillic user or computer
 * name is such a string - and ride verbatim: the C2 reads them back as UTF-8. Every byte
 * that leaves is either part of a well-formed character or '?': a control char or DEL, a
 * stray or malformed byte, an overlong form, a UTF-16 surrogate or a code point above
 * U+10FFFF each become '?', and a character that does not fit the buffer ends the value.
 */
class IdentityHeaders
{
public:
	/**
	 * Copies a NUL-terminated value into out for a header line.
	 *
	 * @param value Source string (may be null).
	 * @param out Output buffer for the sanitized copy.
	 * @return Pointer to out (empty string for null or empty input), always NUL-terminated.
	 */
	static const CHAR *SanitizeValue(PCCHAR value, Span<CHAR> out)
	{
		USIZE len = 0;
		if (out.Size() == 0)
			return out.Data();
		out[0] = '\0';
		if (value == nullptr)
			return out.Data();
		const USIZE room = out.Size() - 1;
		while (value[len] != '\0' && len < room)
		{
			const UINT8 b = (UINT8)value[len];
			const USIZE width = Utf8Width(b);
			if (width <= 1)
			{
				out[len] = (width == 1 && b >= 0x20 && b != 0x7F) ? (CHAR)b : '?';
				len++;
				continue;
			}
			if (width > room - len)
				break;
			if (!Utf8SequenceIsWellFormed(value + len, width))
			{
				out[len] = '?';
				len++;
				continue;
			}
			for (USIZE k = 0; k < width; k++)
				out[len + k] = value[len + k];
			len += width;
		}
		out[len] = '\0';
		return out.Data();
	}

private:
	// The bytes of the UTF-8 character a lead byte starts; 0 when b is no valid start.
	static constexpr USIZE Utf8Width(UINT8 b)
	{
		if (b < 0x80)
			return 1;
		if (b >= 0xC2 && b <= 0xDF)
			return 2;
		if (b >= 0xE0 && b <= 0xEF)
			return 3;
		if (b >= 0xF0 && b <= 0xF4)
			return 4;
		return 0;
	}

	// Whether the width bytes at s form one character: every continuation present, no
	// overlong form, no UTF-16 surrogate, nothing above U+10FFFF. Never reads past a NUL.
	static constexpr BOOL Utf8SequenceIsWellFormed(PCCHAR s, USIZE width)
	{
		const UINT8 lead = (UINT8)s[0];
		const UINT8 second = (UINT8)s[1];
		if ((second & 0xC0) != 0x80)
			return false;
		if (lead == 0xE0 && second < 0xA0)
			return false;
		if (lead == 0xED && second > 0x9F)
			return false;
		if (lead == 0xF0 && second < 0x90)
			return false;
		if (lead == 0xF4 && second > 0x8F)
			return false;
		for (USIZE k = 2; k < width; k++)
		{
			if (((UINT8)s[k] & 0xC0) != 0x80)
				return false;
		}
		return true;
	}
};
