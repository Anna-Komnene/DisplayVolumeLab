// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Display Volume 1.0. Standalone diagnostics for the 0.4–1.0 stat ABI.
// No default device, volume, mute, sample rate or buffer property is written.
// test opens only the virtual output. All other subcommands are read-only.
// ps reports cumulative CPU time in centiseconds. The CPU window contains no
// stat/ps polling. The separate latency window samples fresh callback snapshots,
// not speaker latency or a census of all callbacks.
#include "ClientTarget.h"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <map>
#include <numeric>
#include <string_view>
#include <thread>

namespace {
using namespace std::chrono;
using Clock = steady_clock;
volatile std::sig_atomic_t cancel = 0;
void interrupted(int) { cancel = 1; }
double ms(Clock::time_point start) { return duration<double, std::milli>(Clock::now() - start).count(); }

AudioDeviceID device() {
    CFStringRef uid = CFSTR("local.displayvolumelab.Audio.Device");
    AudioObjectPropertyAddress key{kAudioHardwarePropertyTranslateUIDToDevice, kAudioObjectPropertyScopeGlobal,
                                   0};
    AudioDeviceID id = 0;
    UInt32 size = sizeof(id);
    return AudioObjectGetPropertyData(kAudioObjectSystemObject, &key, sizeof(uid), &uid, &size, &id) == noErr &&
                   size == sizeof(id)
               ? id
               : 0;
}
long long integer(std::string_view s) {
    if (s.empty())
        return -1;
    long long x = 0;
    auto end = s.data() + s.size();
    auto result = std::from_chars(s.data(), end, x);
    return result.ec == std::errc{} && result.ptr == end ? x : -1;
}
struct Status {
    std::string text;
    explicit Status(AudioDeviceID v) : text("," + mi::stringProperty(v, 'stat')) {}
    std::string_view field(const char *name) const {
        std::string key = std::string(",") + name + "=";
        auto i = text.find(key);
        if (i == std::string::npos)
            return {};
        i += key.size();
        return std::string_view(text).substr(i, text.find(',', i) - i);
    }
    long long n(const char *key) const { return integer(field(key)); }
    // Earlier drivers measured continuously and have no freshness field.
    bool measured() const { return field("diagnosticsReady") != "0"; }
    AudioDeviceID target() const {
        auto id = n("targetID");
        return id > 0 && id <= UINT32_MAX ? setup::diagnosticTarget(field("version"), AudioDeviceID(id)) : 0;
    }
    bool online() const {
        auto version = field("version");
        return setup::diagnosticVersion(version) && field("available") == "yes" &&
               field("published") == "yes" && target() && n("sampleRate") == 48000;
    }
    bool ready() const {
        return online() && n("running") > 0 && field("target") == "yes" && field("priming") == "no" &&
               n("targetIOFrames") > 0 && n("writeBlock") > 0 && n("targetStartError") == 0;
    }
    bool idle() const { return online() && n("running") == 0 && field("target") == "no"; }
};
void delta(const char *name, const Status &a, const Status &b) {
    std::printf("%s", name);
    for (const char *key :
         {"dropped", "underruns", "written", "read", "trimmed", "compressed", "stretched", "late", "changes"}) {
        auto x = a.n(key), y = b.n(key);
        if (x >= 0 && y >= 0)
            std::printf(" %s=%lld%s", key, y >= x ? y - x : y, y >= x ? "" : "(reset)");
    }
    std::puts("");
}

struct Process {
    std::string name;
    long long centis = -1, rssKiB = 0;
};
// Only for the final parked check, outside the CPU window. Request arguments
// for a matching DisplayWatch PID only. An unknown mode cannot pass as idle.
bool installObserver(int pid) {
    if (pid <= 0)
        return false;
    char command[80]{}, line[256]{};
    std::snprintf(command, sizeof(command), "/bin/ps -ww -p %d -o command=", pid);
    FILE *ps = popen(command, "r");
    if (!ps)
        return false;
    bool observer = std::fgets(line, sizeof(line), ps) &&
                    std::string_view(line) == "/Library/Application Support/DisplayVolumeLab/DisplayWatch --observe-install\n";
    return pclose(ps) == 0 && observer;
}
struct Snapshot {
    Clock::time_point t;
    std::map<int, Process> procs;
    bool valid = true;
    void parse(const char *line) {
        char time[48]{}, path[4096]{};
        int pid = 0;
        long long rss = 0;
        if (std::sscanf(line, "%d %47s %lld %4095[^\n]", &pid, time, &rss, path) != 4)
            return;
        std::string_view name(path);
        if (name == "Core Audio Driver (DisplayVolumeLab.driver)")
            name = "HAL";
        else if (name.starts_with("/Library/Application Support/DisplayVolumeLab/")) {
            name.remove_prefix(name.rfind('/') + 1);
            if (name != "RelayService" && name != "DisplayWatch" && name != "RelayWorker")
                return;
        } else if (name == "/Applications/Display Volume.app/Contents/MacOS/DisplayVolumeSettings")
            name = "Settings";
        else
            return;
        long long m = 0, s = 0, cs = 0;
        int end = 0;
        if (std::sscanf(time, "%lld:%lld.%lld%n", &m, &s, &cs, &end) != 3 || time[end] != '\0' ||
            m < 0 || s < 0 || s >= 60 || cs < 0 || cs >= 100) {
            valid = false;
            return;
        }
        procs[pid] = {std::string(name), (m * 60 + s) * 100 + cs, rss};
    }
    bool has(std::string_view name) const {
        for (auto &[pid, proc] : procs)
            if (proc.name == name)
                return true;
        return false;
    }
    bool audioJobsStopped(bool (*observer)(int) = installObserver) const {
        for (const auto &[pid, p] : procs)
            if (p.name == "RelayService" || p.name == "RelayWorker" ||
                (p.name == "DisplayWatch" && !observer(pid)))
                return false;
        return true;
    }
    bool take() {
        auto start = Clock::now();
        FILE *ps = popen("/bin/ps -Aww -o pid=,time=,rss=,comm=", "r");
        if (!ps)
            return false;
        char buf[8192];
        while (std::fgets(buf, sizeof(buf), ps))
            parse(buf);
        bool ok = !std::ferror(ps);
        auto result = pclose(ps);
        t = start + (Clock::now() - start) / 2;
        return valid && ok && result == 0;
    }
};
bool cpuWindow(AudioDeviceID v, AudioDeviceID h, seconds period, bool playing, bool warm = false) {
    const bool parked = !v && !h && !playing;
    auto matches = [&](const Status &s) {
        if (warm)
            return h == s.target() && s.online() && !s.n("running") && !s.n("queuedFrames") &&
                   s.field("target") == "yes" && s.n("targetIOFrames") > 0 && !s.n("targetStartError");
        return parked || (h == s.target() && (playing ? s.ready() : s.idle()));
    };
    Status first(v);
    const auto progressStart = Clock::now();
    if (!matches(first))
        return false;
    if (!parked)
        std::printf("cpu_begin%s\n", first.text.c_str());
    // The stat read above enables detailed metering for 100 ms. Let it
    // expire before taking the first process CPU snapshot.
    if (playing && !first.field("diagnosticsReady").empty())
        std::this_thread::sleep_for(110ms);
    Snapshot a, b;
    if (!a.take() || !a.has("HAL") || ((playing || warm) && !a.has("RelayService"))) {
        std::puts("CPU unavailable. Cannot identify the running driver or relay.");
        return false;
    }
    std::this_thread::sleep_for(period);
    if (!b.take() || cancel)
        return false;
    auto elapsed = duration<double>(b.t - a.t).count();
    Status last(v);
    const auto progressSeconds = duration<double>(Clock::now() - progressStart).count();
    if (!parked) {
        delta("cpu_delta", first, last);
        std::printf("cpu_end%s\n", last.text.c_str());
    }
    auto frames = last.n("read") - first.n("read");
    // A stopped or stalled stream must not pass as an efficient playback run.
    bool steady = matches(last) && (parked || v == device()) &&
                  (playing ? frames >= 0.98 * progressSeconds * 48000 && frames <= 1.02 * progressSeconds * 48000
                           : frames == 0 && last.n("written") == first.n("written"));
    if (warm && (first.n("startUS") != last.n("startUS") ||
                 first.n("changes") != last.n("changes") || first.n("routeEpoch") != last.n("routeEpoch")))
        steady = false;
    long long total = 0, rss = 0;
    int count = 0;
    for (auto &[pid, p] : a.procs) {
        auto it = b.procs.find(pid);
        if (it == b.procs.end() || p.name != it->second.name || p.centis > it->second.centis) {
            if (p.name != "Settings")
                steady = false;
            continue;
        }
        auto &q = it->second;
        auto diff = q.centis - p.centis;
        std::printf("process=%s pid=%d CPU_s=%.2f one_core_pct=%.3f RSS_MiB=%.2f%s\n",
                    p.name.c_str(), pid, diff / 100., diff / elapsed, q.rssKiB / 1024.,
                    p.name == "Settings" ? " optional_UI_excluded" : "");
        if (p.name != "Settings") {
            total += diff;
            rss += q.rssKiB;
            ++count;
        }
    }
    for (auto &[pid, p] : b.procs)
        if (p.name != "Settings" && !a.procs.count(pid))
            steady = false;
    if (!steady) {
        std::puts("CPU window invalid. Processes, route or playback state changed.");
        return false;
    }
    // Worst-case rounding of the centisecond delta is one tick per process.
    std::printf("background_s=%.3f CPU_s=%.2f one_core_pct=%.3f ps_quantization_pp=%.3f RSS_sum_MiB=%.2f\n",
                elapsed, total / 100., total / elapsed, count / elapsed, rss / 1024.);
    if (parked) {
        // A process-only check. The caller must verify the cable state.
        bool quiet = b.audioJobsStopped();
        std::printf("helpers_absent=%d\n", quiet);
        return quiet;
    }
    return true;
}

struct Distribution {
    std::vector<double> values;
    void add(long long x, double scale = 1000.) {
        if (x >= 0)
            values.push_back(double(x) / scale);
    }
    void print(const char *name) {
        std::printf("%s n=%zu", name, values.size());
        if (values.empty()) {
            std::puts(" unavailable");
            return;
        }
        std::sort(values.begin(), values.end());
        const auto n = values.size();
        auto pct = [&](size_t p) { return values[(p * n + 99) / 100 - 1]; };
        auto mean = std::accumulate(values.begin(), values.end(), 0.) / n;
        std::printf(" mean=%.3f min=%.3f p50=%.3f p95=%.3f p99=%.3f max=%.3f\n",
                    mean, values.front(), pct(50), pct(95), pct(99), values.back());
    }
};
bool latencyWindow(AudioDeviceID v, AudioDeviceID h, seconds period) {
    Distribution wait, lead, queue;
    std::map<std::pair<long long, long long>, unsigned> blocks;
    Status first(v);
    auto start = Clock::now(), end = start + period;
    auto previous = first.n("read");
    unsigned polls = 0, ready = 0;
    while (Clock::now() < end && !cancel) {
        Status s(v);
        ++polls;
        if (!s.online() || s.target() != h || s.n("read") < previous)
            return false;
        if (s.ready() && s.measured() && s.n("read") > previous) {
            ++ready;
            wait.add(s.n("waitUS"));
            lead.add(s.n("leadUS"));
            queue.add(s.n("queuedFrames"), 48.);
            ++blocks[{s.n("writeBlock"), s.n("targetIOFrames")}];
            previous = s.n("read");
        }
        auto pause = microseconds(16400 + (polls * 5743u % 17741u));
        std::this_thread::sleep_until(std::min(Clock::now() + pause, end));
    }
    Status last(v);
    std::printf("snapshots_s=%.3f fresh=%u/%u\n", ms(start) / 1000., ready, polls);
    delta("latency_delta", first, last);
    for (auto [pair, n] : blocks)
        std::printf("writer=%lld sink=%lld snapshots=%u\n", pair.first, pair.second, n);
    wait.print("wait_ms");
    lead.print("lead_ms");
    queue.print("queue_depth_ms");
    return !cancel && last.ready() && last.target() == h && !wait.values.empty() && !lead.values.empty();
}

struct Stream {
    std::atomic<UInt64> frames{0};
    std::atomic<long long> firstUS{-1};
    Clock::time_point start;
    AudioDeviceID id = 0;
    AudioDeviceIOProcID proc = nullptr;
    bool active = false;
    static OSStatus source(AudioObjectID, const AudioTimeStamp *, const AudioBufferList *,
                           const AudioTimeStamp *, AudioBufferList *out, const AudioTimeStamp *, void *ctx) {
        auto &stream = *static_cast<Stream *>(ctx);
        if (!out)
            return noErr;
        const auto base = stream.frames.load(std::memory_order_relaxed);
        if (!base)
            stream.firstUS.store(duration_cast<microseconds>(Clock::now() - stream.start).count(),
                                 std::memory_order_relaxed);
        unsigned n = 0;
        for (UInt32 i = 0; i < out->mNumberBuffers; ++i) {
            auto &b = out->mBuffers[i];
            if (!b.mData)
                continue;
            if (!b.mNumberChannels || b.mDataByteSize % sizeof(float)) {
                std::memset(b.mData, 0, b.mDataByteSize);
                continue;
            }
            auto *dst = static_cast<float *>(b.mData);
            unsigned count = b.mDataByteSize / sizeof(float);
            if (!i)
                n = count / b.mNumberChannels;
            for (unsigned j = 0; j < count; j++) {
                // Same nonzero -132 dBFS peak diagnostic pattern as measure04.
                float amp = (float((base + j / b.mNumberChannels) % 98) - 48.5f) * 5.e-9f;
                dst[j] = ((i + j % b.mNumberChannels) & 1) ? -amp : amp;
            }
        }
        stream.frames.fetch_add(n, std::memory_order_relaxed);
        return noErr;
    }
    bool open(AudioDeviceID v, AudioDeviceID h) {
        auto idle = [](AudioDeviceID d) {
            UInt32 running = 1;
            return mi::read(d, kAudioDevicePropertyDeviceIsRunningSomewhere, running) && !running;
        };
        if (!mi::supportsStereo(v) || !mi::supportsStereo(h) || !idle(v) || !idle(h))
            return false;
        id = v;
        if (AudioDeviceCreateIOProcID(id, source, this, &proc))
            return false;
        Status before(v);
        if (cancel || device() != v || !before.idle() || before.target() != h || !idle(v) || !idle(h))
            return false;
        start = Clock::now();
        if (AudioDeviceStart(id, proc))
            return false;
        active = true;
        auto created = ms(start);
        do {
            Status s(v);
            if (s.target() != h)
                return false;
            if (s.ready() && frames.load() && s.n("read") > before.n("read") &&
                s.n("written") > before.n("written")) {
                std::printf("start_ms=%.3f first_virtual_ms=%.3f first_ready_ms=%.3f\n",
                            created, firstUS.load() / 1000., ms(start));
                delta("startup_delta", before, s);
                return true;
            }
            std::this_thread::sleep_for(2ms);
        } while (!cancel && ms(start) < 4000.);
        return false;
    }
    bool stop() {
        auto stopped = active ? AudioDeviceStop(id, proc) : 0;
        auto destroyed = proc ? AudioDeviceDestroyIOProcID(id, proc) : 0;
        if (active)
            std::printf("test_frames=%llu stop=%d destroy=%d\n", frames.load(), stopped, destroyed);
        active = false;
        proc = nullptr;
        return !stopped && !destroyed;
    }
    ~Stream() { stop(); }
};
} // namespace

int main(int argc, char **argv) {
    std::setbuf(stdout, nullptr);
    std::string_view op = argc > 1 ? argv[1] : "report";
    auto cpu = argc > 2 ? integer(argv[2]) : 25;
    auto timing = argc > 3 ? integer(argv[3]) : 12;
    auto warmup = argc > 4 ? integer(argv[4]) : 7;
    if (!((op == "report" && argc <= 2) || (op == "test" && argc <= 5) ||
          (op == "live" && argc <= 4) || ((op == "idle" || op == "warm" || op == "parked") && argc <= 3)) ||
        cpu < 1 || cpu > 600 || timing < 1 || timing > 600 || warmup < 0 || warmup > 60) {
        std::fprintf(stderr, "Usage: bench05 report | parked [cpu_s] | idle [cpu_s] | warm [cpu_s] | live [cpu_s [latency_s]] | "
                             "test [cpu_s [latency_s [warmup_s]]]\n");
        return 64;
    }
    for (int sig : {SIGINT, SIGHUP, SIGTERM})
        std::signal(sig, interrupted);
    if (op == "parked")
        return cpuWindow(0, 0, seconds(cpu), false) ? 0 : 4;
    auto v = device();
    Status initial(v);
    if (op == "report" && initial.ready() && !initial.measured()) {
        std::this_thread::sleep_for(50ms);
        initial = Status(v);
    }
    auto h = initial.target();
    std::printf("virtual=%u display=%u%s\n", v, h, initial.text.c_str());
    if (!v || !initial.online())
        return 2;
    if (op == "report")
        return 0;
    Stream stream;
    if (op == "test") {
        if (!initial.idle() || !stream.open(v, h)) {
            std::puts("Test requires idle virtual and physical devices and a successful cold start.");
            return 3;
        }
        std::this_thread::sleep_for(seconds(warmup));
        delta("preheat_delta", initial, Status(v));
    }
    const bool playing = op == "test" || op == "live";
    bool ok = !cancel && cpuWindow(v, h, seconds(cpu), playing, op == "warm");
    if (!cancel && playing)
        ok = latencyWindow(v, h, seconds(timing)) && ok;
    Status last(v);
    if (playing && !last.field("firstOutputUS").empty())
        std::printf("last_physical_start mixer_us=%lld first_nonzero_callback_us=%lld\n",
                    last.n("mixerUS"), last.n("firstOutputUS"));
    delta("session_delta", initial, last);
    bool stopped = stream.stop();
    return ok && stopped && !cancel ? 0 : 4;
}
