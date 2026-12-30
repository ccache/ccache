// Copyright (C) 2020-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifndef _WIN32
#  include <signal.h>
#endif

class Context;

class SignalHandler
{
public:
  SignalHandler(Context& ctx);
  ~SignalHandler();

  static void on_signal(int signum);
  static bool is_active();
#ifndef _WIN32
  static const sigset_t& get_signals_to_reset();
#endif

private:
#ifndef _WIN32
  Context& m_ctx;
#endif
};

class SignalHandlerBlocker
{
public:
  SignalHandlerBlocker();
  ~SignalHandlerBlocker();

private:
#ifndef _WIN32
  sigset_t m_original_mask;
  bool m_active;
#endif
};

#ifdef _WIN32
inline SignalHandler::SignalHandler(Context&)
{
}

inline SignalHandler::~SignalHandler()
{
}

inline SignalHandlerBlocker::SignalHandlerBlocker()
{
}

inline SignalHandlerBlocker::~SignalHandlerBlocker()
{
}
#endif
