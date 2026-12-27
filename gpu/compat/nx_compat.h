/* Force-included into every Mesa file of the Windows ARM64 build: what Turnip and ir3 expect from Linux and mingw lacks.
 * The text streams are only for shader dumps, which therefore stay empty here. SPDX-License-Identifier: MIT */
#pragma once
#ifdef __cplusplus
#include <type_traits>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
static inline FILE *open_memstream(char **p, size_t *n) { *p = (char *)calloc(1, 1); *n = 0; return fopen("NUL", "w"); }
static inline FILE *fmemopen(void *p, size_t n, const char *m) { (void)p; (void)n; (void)m; return NULL; }
#ifndef __cplusplus
static inline long nx_getline(char **p, size_t *n, FILE *f) { (void)p; (void)n; (void)f; return -1; }
#define getline nx_getline
#endif
