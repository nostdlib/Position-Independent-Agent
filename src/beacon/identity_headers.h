#pragma once

#include "runtime.h"

/**
 * The identity values the host names itself by (X-Device-Name, X-User-Id).
 *
 * @details They arrive from the environment as UTF-8 - a Cyrillic user or computer
 * name is such a string - and ride verbatim: the C2 reads them back as UTF-8. Only a
 * byte that cannot live in a header line (a control char or DEL) becomes '?'.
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
		if (out.Size() > 0)
		{
			out[0] = '\0';
			if (value != nullptr)
			{
				while (value[len] != '\0' && len < out.Size() - 1)
				{
					UINT8 b = (UINT8)value[len];
					out[len] = (b >= 0x20 && b != 0x7F) ? (CHAR)b : '?';
					len++;
				}
				out[len] = '\0';
			}
		}
		return out.Data();
	}
};
