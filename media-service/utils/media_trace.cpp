#include "media_trace.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

PERFETTO_TRACK_EVENT_STATIC_STORAGE();

std::unique_ptr<perfetto::TracingSession> startTrace()
{
    const char *enabled = std::getenv("TSPI_PERFETTO");
    if (!enabled || std::strcmp(enabled, "1") != 0)
        return nullptr;

    perfetto::TracingInitArgs args;
    args.backends = perfetto::kInProcessBackend;
    perfetto::Tracing::Initialize(args);
    perfetto::TrackEvent::Register();

    perfetto::TraceConfig config;
    config.add_buffers()->set_size_kb(2048);
    config.add_data_sources()->mutable_config()->set_name("track_event");
    auto session = perfetto::Tracing::NewTrace();
    session->Setup(config);
    session->StartBlocking();
    return session;
}

void stopTrace(perfetto::TracingSession &session)
{
    perfetto::TrackEvent::Flush();
    session.StopBlocking();
    auto data = session.ReadTraceBlocking();
    std::ofstream file(kTracePath, std::ios::binary);
    file.write(data.data(), data.size());
    file.close();
    if (!file || data.empty())
        std::fprintf(stderr, "media-service: failed to save trace to %s\n", kTracePath);
}
