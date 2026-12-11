#pragma once
#include "dm_windows_x64.h"
static inline char ***_NSGetEnviron(void) { return &environ; }
static inline char ***_NSGetArgv(void) {
    static char arg0[] = "dmhost_x64";
    static char *argv_stub[] = { arg0, NULL };
    static char **p = argv_stub;
    return &p;
}
