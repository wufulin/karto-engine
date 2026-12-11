// Android stand-in for Darwin <crt_externs.h>
#pragma once
#include "dm_android.h"
#include <unistd.h>
extern char **environ;
static inline char ***_NSGetEnviron(void) { return &environ; }
static inline char ***_NSGetArgv(void) {
    static char arg0[] = "dmhost";
    static char *argv_stub[] = { arg0, NULL };
    static char **p = argv_stub;
    return &p;
}
