/**************************************************************************/
/*  compat.h                                                              */
/**************************************************************************/
/* Part of godot-upscalers, a fork of Godot Engine. Same license (MIT).   */
/**************************************************************************/

// Included before every file of AMD's source. What only the compiler and the C library of Microsoft know.

#pragma once

// AMD forgot these.
#include <cmath>
#include <mutex>

#ifdef _WIN32

#include <cwchar>
#define swprintf_s swprintf

#else

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

inline int wcscpy_s(wchar_t *r_to, size_t p_size, const wchar_t *p_from) {
	if (p_size == 0) {
		return 1;
	}
	const size_t length = wcsnlen(p_from, p_size - 1);
	wmemmove(r_to, p_from, length);
	r_to[length] = 0;
	return 0;
}
template <size_t SIZE>
inline int wcscpy_s(wchar_t (&r_to)[SIZE], const wchar_t *p_from) {
	return wcscpy_s(r_to, SIZE, p_from);
}

inline int strcpy_s(char *r_to, size_t p_size, const char *p_from) {
	if (p_size == 0) {
		return 1;
	}
	snprintf(r_to, p_size, "%s", p_from);
	return 0;
}
template <size_t SIZE>
inline int strcpy_s(char (&r_to)[SIZE], const char *p_from) {
	return strcpy_s(r_to, SIZE, p_from);
}

inline int wcstombs_s(size_t *r_count, char *r_to, size_t p_size, const wchar_t *p_from, size_t p_most) {
	const size_t count = wcstombs(r_to, p_from, p_most < p_size ? p_most : p_size - 1);
	r_to[count == (size_t)-1 ? 0 : (count < p_size ? count : p_size - 1)] = 0;
	if (r_count) {
		*r_count = count;
	}
	return 0;
}

#define swprintf_s swprintf
#define strncpy_s(m_to, m_size, m_from, m_most) strcpy_s(m_to, m_size, m_from)
#define UNREFERENCED_PARAMETER(m_name) ((void)(m_name))
#define OutputDebugStringW(m_text) ((void)(m_text))
#define _countof(m_array) (sizeof(m_array) / sizeof((m_array)[0]))

#endif // _WIN32
