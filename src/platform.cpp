#include "platform.h"
#include <cstdio>

#ifdef _WIN32
#include <windows.h>

void now_string(char *buf, size_t size) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    snprintf(buf, size, "%04u-%02u-%02u %02u:%02u:%02u.%03u",
             t.wYear, t.wMonth, t.wDay,
             t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
}

int64_t mono_ms() { return (int64_t)GetTickCount64(); }

void sleep_ms(int ms) { Sleep((DWORD)ms); }

int64_t my_pid() { return (int64_t)GetCurrentProcessId(); }

bool self_path(char *buf, size_t size) {
    DWORD n = GetModuleFileNameA(NULL, buf, (DWORD)size);
    return n > 0 && n < size;
}

#else
#include <time.h>
#include <unistd.h>

void now_string(char *buf, size_t size) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    char date[32];
    strftime(date, sizeof date, "%Y-%m-%d %H:%M:%S", &tm);
    snprintf(buf, size, "%s.%03ld", date, ts.tv_nsec / 1000000);
}

int64_t mono_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void sleep_ms(int ms) {
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

int64_t my_pid() { return (int64_t)getpid(); }

bool self_path(char *buf, size_t size) {
    ssize_t n = readlink("/proc/self/exe", buf, size - 1);
    if (n <= 0) return false;
    buf[n] = '\0';
    return true;
}

#endif
