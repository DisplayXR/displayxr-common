// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
#include "dxr_ui/log.h"

#include <atomic>
#include <cstdio>

#if defined(__ANDROID__)
#include <android/log.h>
#endif

namespace dxr::ui {

namespace {
std::atomic<LogSink> g_sink{nullptr};
}

void SetLogSink(LogSink sink) { g_sink.store(sink); }

void Log(LogLevel level, const char* fmt, ...) {
    if (level == LogLevel::Debug) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (LogSink sink = g_sink.load()) {
        sink(level, buf);
        return;
    }
#if defined(__ANDROID__)
    const int prio = level == LogLevel::Error  ? ANDROID_LOG_ERROR
                     : level == LogLevel::Warn ? ANDROID_LOG_WARN
                                               : ANDROID_LOG_INFO;
    __android_log_write(prio, "dxr_ui", buf);
#else
    const char* tag = level == LogLevel::Error ? "E" : level == LogLevel::Warn ? "W" : "I";
    std::fprintf(stderr, "[dxr_ui %s] %s\n", tag, buf);
#endif
}

}  // namespace dxr::ui
