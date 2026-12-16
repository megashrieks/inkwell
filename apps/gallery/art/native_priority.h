#pragma once
// Included by the native entry points after their UI headers.
#include "base/core.h"
#if IW_OS_WINDOWS
#include <windows.h>
#elif IW_OS_MACOS
#include <pthread.h>
#include <pthread/qos.h>
#else
#include <sched.h>
#include <sys/resource.h>
#endif

namespace gallery::art {
inline void idle_priority() {
#if IW_OS_WINDOWS
  if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE))
    iw::log_info("gallery: could not lower artwork thread priority");
#elif IW_OS_MACOS
  if (pthread_set_qos_class_self_np(QOS_CLASS_BACKGROUND, 0))
    iw::log_info("gallery: could not lower artwork thread priority");
#else
  sched_param p{};
  if (sched_setscheduler(0, SCHED_IDLE, &p) && setpriority(PRIO_PROCESS, 0, 19))
    iw::log_info("gallery: could not lower artwork thread priority");
#endif
}
}  // namespace gallery::art
