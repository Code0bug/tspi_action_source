#pragma once

#include <memory>
#include <perfetto.h>

PERFETTO_DEFINE_CATEGORIES(perfetto::Category("camera"));

inline constexpr char kTracePath[] = "/userdata/media.perfetto-trace";

std::unique_ptr<perfetto::TracingSession> startTrace();
void stopTrace(perfetto::TracingSession &session);
