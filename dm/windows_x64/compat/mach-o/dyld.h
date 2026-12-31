// Windows x64 stand-in for Darwin <mach-o/dyld.h>
#pragma once
#include "dm_windows_x64.h"
#include <stdint.h>
static inline int _NSGetExecutablePath(char *buf, uint32_t *bufsize) {
    if (!buf || !bufsize || *bufsize == 0) return -1;
    unsigned long dm_win_exe_path(char *, unsigned long);
    unsigned long n = dm_win_exe_path(buf, *bufsize);
    if (n == 0 || n >= *bufsize) return -1;
    buf[n] = '\0';
    *bufsize = (uint32_t)(n + 1);
    return 0;
}
