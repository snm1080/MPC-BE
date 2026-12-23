#pragma once
// MPCBE_DEC_DIAG_4K60_V1: decoder output / allocator wait diagnostic, no behavior change.
// Gated by env MPCBE_DIAG=1, %TEMP%\mpcbe-diag.enable, %TEMP%\mpcvr-diag.enable,
// or mpcbe-diag.enable beside the exe. Appends to %TEMP%\mpcbe-dec-diag.log.
// Timestamps are GetTickCount64 ms, same clock as mpcvr-diag.log / mpcbe-diag.log.
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cstring>
#include <string>

namespace decdiag {
inline long long NowMs() { return (long long)GetTickCount64(); }
struct State {
    bool init = false, on = false;
    FILE* f = nullptr;
    CRITICAL_SECTION cs{};
    long long deliverCnt = 0, getbufCnt = 0;
    long long lastDeliverStart = 0, lastSummary = 0;
    // per-second accumulators
    long long sDeliver = 0, sDeliverSum = 0, sDeliverMax = 0, sGapMax = 0;
    long long sGetbuf = 0, sGetbufSum = 0, sGetbufMax = 0;
};
inline State& S() { static State s; return s; }
inline bool On() {
    State& s = S();
    if (s.init) return s.on;
    s.init = true;
    InitializeCriticalSection(&s.cs);
    char buf[8] = {};
    DWORD n = GetEnvironmentVariableA("MPCBE_DIAG", buf, sizeof(buf));
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    auto exists = [](const std::string& p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; };
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string exeDir(exe);
    auto slash = exeDir.find_last_of("\\/");
    exeDir = (slash == std::string::npos) ? std::string() : exeDir.substr(0, slash + 1);
    s.on = (n && buf[0] == '1')
        || exists(std::string(tmp) + "mpcbe-diag.enable")
        || exists(std::string(tmp) + "mpcvr-diag.enable")
        || (!exeDir.empty() && exists(exeDir + "mpcbe-diag.enable"));
    if (s.on) {
        s.f = fopen((std::string(tmp) + "mpcbe-dec-diag.log").c_str(), "a");
        if (s.f) { fprintf(s.f, "MPCBE_DEC_DIAG_4K60_V1 start tick=%lld\n", NowMs()); fflush(s.f); }
        else s.on = false;
    }
    return s.on;
}
inline void Log(const char* fmt, ...) {
    State& s = S();
    if (!s.f) return;
    EnterCriticalSection(&s.cs);
    va_list ap; va_start(ap, fmt); vfprintf(s.f, fmt, ap); va_end(ap);
    fflush(s.f);
    LeaveCriticalSection(&s.cs);
}
// Call around allocator GetBuffer. Returns start tick (0 if diag off).
inline long long GetBufferBegin() { return On() ? NowMs() : 0; }
inline void GetBufferEnd(long long start, long hr, const char* path) {
    if (!start) return;
    State& s = S();
    long long now = NowMs(), dur = now - start;
    s.getbufCnt++; s.sGetbuf++; s.sGetbufSum += dur;
    if (dur > s.sGetbufMax) s.sGetbufMax = dur;
    if (dur > 20 || hr < 0)
        Log("GETBUFFER_WAIT tick=%lld start=%lld dur_ms=%lld hr=0x%08lx path=%s getbuf=%lld deliver=%lld\n",
            now, start, dur, (unsigned long)hr, path, s.getbufCnt, s.deliverCnt);
}
// Call around output pin Deliver(). pts_ms = frame start / 10000.
inline long long DeliverBegin(long long pts_ms, const char* path) {
    if (!On()) return 0;
    State& s = S();
    long long now = NowMs();
    long long gap = s.lastDeliverStart ? now - s.lastDeliverStart : 0;
    if (gap > s.sGapMax) s.sGapMax = gap;
    if (s.lastDeliverStart && gap > 100)
        Log("DELIVER_GAP tick=%lld gap_ms=%lld pts_ms=%lld path=%s deliver=%lld getbuf=%lld\n",
            now, gap, pts_ms, path, s.deliverCnt, s.getbufCnt);
    s.lastDeliverStart = now;
    return now;
}
inline void DeliverEnd(long long start, long hr, long long pts_ms, const char* path) {
    if (!start) return;
    State& s = S();
    long long now = NowMs(), dur = now - start;
    s.deliverCnt++; s.sDeliver++; s.sDeliverSum += dur;
    if (dur > s.sDeliverMax) s.sDeliverMax = dur;
    if (dur > 50 || hr < 0)
        Log("DELIVER_SLOW tick=%lld start=%lld dur_ms=%lld hr=0x%08lx pts_ms=%lld path=%s deliver=%lld getbuf=%lld\n",
            now, start, dur, (unsigned long)hr, pts_ms, path, s.deliverCnt, s.getbufCnt);
    if (!s.lastSummary) s.lastSummary = now;
    if (now - s.lastSummary >= 1000) {
        Log("tick=%lld deliver=%lld deliver_s=%lld deliver_avg_ms=%lld deliver_max_ms=%lld gap_max_ms=%lld "
            "getbuf=%lld getbuf_s=%lld getbuf_avg_ms=%lld getbuf_max_ms=%lld pts_ms=%lld path=%s\n",
            now, s.deliverCnt, s.sDeliver, s.sDeliver ? s.sDeliverSum / s.sDeliver : 0, s.sDeliverMax, s.sGapMax,
            s.getbufCnt, s.sGetbuf, s.sGetbuf ? s.sGetbufSum / s.sGetbuf : 0, s.sGetbufMax, pts_ms, path);
        s.lastSummary = now;
        s.sDeliver = s.sDeliverSum = s.sDeliverMax = s.sGapMax = 0;
        s.sGetbuf = s.sGetbufSum = s.sGetbufMax = 0;
    }
}
} // namespace decdiag
