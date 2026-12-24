#pragma once
// 日志：同时写 OutputDebugString 与 bin/island.log，便于无 IDE 时排查
#include <string>

namespace si {

void LogInit(const char* logFileName = "island.log");
void LogShutdown();
void LogInfo(const char* fmt, ...);
void LogWarn(const char* fmt, ...);
void LogError(const char* fmt, ...);

}  // namespace si
