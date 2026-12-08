// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_fptrgroup.h
 * @brief Function pointer group annotations.
 *
 * xcc must know every function a function pointer may call to compute stack
 * usage. Pointers and their targets are tagged with the same group name.
 */
#ifndef XUA_FPTRGROUP_H
#define XUA_FPTRGROUP_H

#if defined(__xcore__)
#define XUA_FPTRGROUP(name) __attribute__((fptrgroup(name)))
#else
#define XUA_FPTRGROUP(name)
#endif

#endif
