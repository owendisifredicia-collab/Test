#pragma once
#include <android/log.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>

namespace ragdoll_diag {
inline char *Path() { static char path[1024]{}; return path; }
inline void Write(const char *fmt, ...) {
    char message[768]{};
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    __android_log_print(ANDROID_LOG_INFO, "GTA4Ragdoll", "%s", message);
    if (!Path()[0]) return;
    FILE *f = fopen(Path(), "a");
    if (!f) return;
    fprintf(f, "%s\n", message);
    fclose(f); // persist each stage before a possible abort
}
inline void Init(const char *data) {
    if (!data || !*data) return;
    int n = snprintf(Path(), 1024, "%s/GTA4Ragdoll.log", data);
    if (n < 0 || n >= 1024) { Path()[0] = 0; return; }
    FILE *f = fopen(Path(), "w");
    if (f) fclose(f);
    Write("GTA4 Ragdoll session started");
}
}
