// Android stand-in for Darwin <mach-o/dyld.h>
#pragma once
#include "dm_android.h"
#include <stdint.h>
#include <string.h>
#include <unistd.h>
static inline int _NSGetExecutablePath(char *buf, uint32_t *bufsize) {
    if (!buf || !bufsize || *bufsize == 0) return -1;
    ssize_t n = readlink("/proc/self/exe", buf, (size_t)*bufsize - 1);
    if (n < 0) { buf[0] = '\0'; return -1; }
    buf[n] = '\0';
    *bufsize = (uint32_t)(n + 1);
    return 0;
}
