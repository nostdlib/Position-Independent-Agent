#pragma once

#include "runtime.h"

/**
 * The identity values the host names itself by (X-Device-Name, X-User-Id).
 *
 * @details They arrive from the environment as UTF-8 - a Cyrillic user or computer
 * name is such a string - and ride verbatim: the C2 reads them back as UTF-8. The copy
 * never emits a partial character: a byte that cannot live in a header line (a control
 * char or DEL) or is not valid UTF-8 becomes '?', and a character that does not fit the
 * buffer, or whose source ends mid-character, ends the value.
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
			if (b < 0x20 || b == 0x7F || Utf8Width(b) == 0)
			{
				out[len] = '?';
				len++;
				continue;
			}
			const USIZE width = Utf8Width(b);
			if (width > room - len)
				break;
			USIZE k = 1;
			while (k < width && ((UINT8)value[len + k] & 0xC0) == 0x80)
				k++;
			if (k < width)
			{
				if (value[len + k] == '\0')
					break;
				out[len++] = '?';
				continue;
			}
			for (k = 0; k < width; k++)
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
};
