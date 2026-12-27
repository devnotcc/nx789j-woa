/* ARM64EC: the compiler calls itself x86-64 there. The code is ARM64, so Mesa must take its ARM64 paths. */
#pragma once
#if defined(__arm64ec__)
#define WIN32_LEAN_AND_MEAN
#ifdef __cplusplus
#include <atomic>
#include <algorithm>
#endif
#include <windows.h>
#include <winioctl.h>
#include <intrin.h>
#define float16_t nx_neon_float16_t   /* Mesa has a type of its own with this name */
#include <arm_neon.h>
#undef float16_t
#include <math.h>
#include <setjmp.h>
#undef __x86_64__
#undef __x86_64
#undef __amd64__
#undef __amd64
#undef __SSE__
#undef __SSE2__
#undef __SSE2_MATH__
#undef __SSE_MATH__
#undef __MMX__
#undef __FXSR__
#define __aarch64__ 1
#endif
