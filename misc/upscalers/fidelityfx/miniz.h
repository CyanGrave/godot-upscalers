/**************************************************************************/
/*  miniz.h                                                               */
/**************************************************************************/
/* Part of godot-upscalers, a fork of Godot Engine. Same license (MIT).   */
/**************************************************************************/

#pragma once

// AMD can compress the shaders. Those of shaders.py are not, so this is never called.
typedef unsigned char mz_uint8;
typedef unsigned long mz_ulong;
enum {
	MZ_OK = 0,
};
inline int mz_uncompress(unsigned char *, mz_ulong *, const unsigned char *, mz_ulong) {
	return -1;
}
