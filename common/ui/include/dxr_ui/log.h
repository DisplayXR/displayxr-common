// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// The kit's logging: one printf-style sink the host can redirect (its own log file,
// logcat). Default: stderr, or logcat (tag "dxr_ui") on Android. The LOG_* macros are
// for the kit's own sources only (they are not exported to hosts' code by any other
// kit header).
#pragma once

#include <cstdarg>

namespace dxr::ui {

enum class LogLevel { Debug, Info, Warn, Error };
using LogSink = void (*)(LogLevel level, const char* message);

//! Route the kit's log lines to `sink` (nullptr restores the default). Any thread.
void SetLogSink(LogSink sink);
void Log(LogLevel level, const char* fmt, ...);

}  // namespace dxr::ui

#if !defined(DXR_UI_NO_LOG_MACROS)
#define LOG_DEBUG(...) ::dxr::ui::Log(::dxr::ui::LogLevel::Debug, __VA_ARGS__)
#define LOG_INFO(...) ::dxr::ui::Log(::dxr::ui::LogLevel::Info, __VA_ARGS__)
#define LOG_WARN(...) ::dxr::ui::Log(::dxr::ui::LogLevel::Warn, __VA_ARGS__)
#define LOG_ERROR(...) ::dxr::ui::Log(::dxr::ui::LogLevel::Error, __VA_ARGS__)
#endif
