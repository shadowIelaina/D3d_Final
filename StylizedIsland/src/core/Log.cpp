#include "core/Log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <io.h>

namespace si {
namespace {
FILE* g_file = nullptr;
CRITICAL_SECTION g_cs;
bool g_csInit = false;

// 用共享模式打开日志，保证运行中外部工具也能读取（便于无 IDE 排查）
FILE* OpenSharedLog(const char* path) {
    const int wlen = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
    if (wlen <= 0) return nullptr;
    wchar_t wpath[MAX_PATH]{};
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, wlen);

    HANDLE handle = CreateFileW(wpath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return nullptr;
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_WRONLY | _O_APPEND);
    if (fd < 0) return nullptr;
    return _fdopen(fd, "w");
}

void WriteLine(const char* level, const char* fmt, va_list args) {
    char body[2048];
    vsnprintf(body, sizeof(body), fmt, args);

    SYSTEMTIME st;
    GetLocalTime(&st);
    char line[2304];
    snprintf(line, sizeof(line), "[%02d:%02d:%02d.%03d] %-5s %s\n", st.wHour, st.wMinute, st.wSecond,
             st.wMilliseconds, level, body);

    OutputDebugStringA(line);

    if (g_csInit) EnterCriticalSection(&g_cs);
    if (g_file) {
        fputs(line, g_file);
        fflush(g_file);  // 崩溃时也要留下最后一行
    }
    if (g_csInit) LeaveCriticalSection(&g_cs);
}
}  // namespace

void LogInit(const char* logFileName) {
    if (!g_csInit) {
        InitializeCriticalSection(&g_cs);
        g_csInit = true;
    }
    if (g_file) return;
    g_file = OpenSharedLog(logFileName);
}

void LogShutdown() {
    if (g_file) {
        fclose(g_file);
        g_file = nullptr;
    }
}

void LogInfo(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLine("INFO", fmt, args);
    va_end(args);
}

void LogWarn(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLine("WARN", fmt, args);
    va_end(args);
}

void LogError(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLine("ERROR", fmt, args);
    va_end(args);
}

}  // namespace si
