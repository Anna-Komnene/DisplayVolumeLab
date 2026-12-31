// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Display Volume 0.9. Standalone Core Audio diagnostics.
// report is read-only. test sends a tiny nonzero pattern only to the virtual
// output. controls temporarily lowers only its software volume and tests mute.
// gain checks the relay peak while running that same low-level pattern.
// No default device, hardware level, sample rate or buffer size is ever set.
#include "ClientTarget.h"
#include <AudioToolbox/AudioHardwareService.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <map>
#include <numeric>
#include <string_view>
#include <thread>

namespace {
using namespace std::chrono;
using Clock = steady_clock;
constexpr auto output = kAudioObjectPropertyScopeOutput;
constexpr auto mainLevel = kAudioHardwareServiceDeviceProperty_VirtualMainVolume;
constexpr auto mute = kAudioDevicePropertyMute;
constexpr auto running = kAudioDevicePropertyDeviceIsRunningSomewhere;
constexpr auto bufferSize = kAudioDevicePropertyBufferFrameSize;
volatile std::sig_atomic_t cancel = 0;
void interrupted(int) { cancel = 1; }
double elapsed(Clock::time_point start) { return duration<double, std::milli>(Clock::now() - start).count(); }

AudioDeviceID virtualDevice() {
    CFStringRef uid = CFSTR("local.displayvolumelab.Audio.Device");
    AudioObjectPropertyAddress a{kAudioHardwarePropertyTranslateUIDToDevice, kAudioObjectPropertyScopeGlobal,
                                 0};
    AudioDeviceID id{};
    UInt32 n = sizeof id;
    return AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, sizeof uid, &uid, &n, &id) == noErr &&
                   n == sizeof id
               ? id
               : 0;
}
template <class T>
T get(AudioObjectID id, UInt32 key, T fallback, UInt32 scope = kAudioObjectPropertyScopeGlobal,
      UInt32 channel = 0) {
    AudioObjectPropertyAddress a{key, scope, channel};
    T value{};
    UInt32 bytes = sizeof value;
    return id && AudioObjectGetPropertyData(id, &a, 0, nullptr, &bytes, &value) == noErr &&
                   bytes == sizeof value
               ? value
               : fallback;
}
struct Route {
    AudioDeviceID main = get(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, 0U);
    AudioDeviceID alerts = get(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultSystemOutputDevice, 0U);
    bool operator==(const Route &) const = default;
};
struct Levels {
    float main, left, right;
    UInt32 muted;
    explicit Levels(AudioDeviceID v)
        : main(get(v, mainLevel, -1.f, output)),
          left(get(v, kAudioDevicePropertyVolumeScalar, -1.f, output, 1)),
          right(get(v, kAudioDevicePropertyVolumeScalar, -1.f, output, 2)), muted(get(v, mute, 2U, output)) {}
    bool equalTo(float x) const {
        return std::abs(main - x) < 0.0001f && std::abs(left - x) < 0.0001f && std::abs(right - x) < 0.0001f;
    }
};
struct Status {
    std::string text;
    explicit Status(AudioDeviceID v) {
        auto raw = mi::stringProperty(v, 'stat');
        if (!raw.empty())
            text = "," + raw;
    }
    std::string_view field(const char *name) const {
        std::string key = std::string(",") + name + "=";
        auto i = text.find(key);
        if (i == std::string::npos)
            return {};
        i += key.size();
        return std::string_view(text).substr(i, text.find(',', i) - i);
    }
    long long number(const char *key) const {
        auto value = field(key);
        if (value.empty())
            return -1;
        long long x = 0;
        auto end = value.data() + value.size();
        auto r = std::from_chars(value.data(), end, x);
        return r.ec == std::errc{} && r.ptr == end ? x : -1;
    }
    // Earlier drivers measured continuously and have no freshness field.
    bool measured() const { return field("diagnosticsReady") != "0"; }
    bool online() const {
        return setup::diagnosticVersion(field("version")) && field("available") == "yes" &&
               field("published") == "yes";
    }
    bool ready() const {
        return online() && number("running") > 0 && field("target") == "yes" && field("priming") == "no" &&
               number("targetIOFrames") > 0 && number("writeBlock") > 0 && number("targetStartError") == 0;
    }
    AudioDeviceID display() const {
        auto id = number("targetID");
        if (field("targetID").empty())
            return mi::find();
        return id > 0 && id <= UINT32_MAX ? setup::diagnosticTarget(field("version"), AudioDeviceID(id)) : 0;
    }
};
void report(AudioDeviceID v, const Status &s) {
    Route route;
    auto h = s.display();
    Levels l(v);
    std::printf("default=%u alerts=%u virtual=%u display=%u virtualHALFrames=%u displayHALFrames=%u "
                "volume=%.6f L=%.6f R=%.6f mute=%u virtualRunning=%u displayRunning=%u\n",
                route.main, route.alerts, v, h, get(v, bufferSize, 0U), get(h, bufferSize, 0U), l.main,
                l.left, l.right, l.muted, get(v, running, 2U), get(h, running, 2U));
    std::printf("stat%s\n", s.text.empty() ? ",unavailable" : s.text.c_str());
}
bool idle(AudioDeviceID v, AudioDeviceID h, bool restarting = false) {
    Status s(v);
    if (cancel || v != virtualDevice() || !s.online() || !h || s.display() != h || s.number("running") != 0 ||
        get(v, running, 2U) != 0 || !mi::supportsStereo(h))
        return false;
    UInt32 physical = get(h, running, 2U);
    return (physical == 0 && s.field("target") == "no") ||
           (restarting && physical == 1 && s.field("target") == "yes");
}
bool awaitIdle(AudioDeviceID v, AudioDeviceID h, bool restarting) {
    auto until = Clock::now() + (restarting ? 500ms : 5600ms);
    do {
        if (idle(v, h, restarting))
            return true;
        if (cancel || Status(v).number("running") != 0)
            return false;
        std::this_thread::sleep_for(80ms);
    } while (Clock::now() < until);
    return false;
}

// Only these two selectors on the application-specific virtual UID are writable.
template <class T> bool writeControl(AudioDeviceID v, UInt32 key, T value) {
    if (!v || v != virtualDevice() || (key != mute && key != mainLevel))
        return false;
    AudioObjectPropertyAddress a{key, output, 0};
    Boolean writable = false;
    return AudioObjectIsPropertySettable(v, &a, &writable) == noErr && writable &&
           AudioObjectSetPropertyData(v, &a, 0, nullptr, sizeof value, &value) == noErr;
}
template <class F> bool confirmed(AudioDeviceID v, F predicate) {
    for (int i = 0; i < 35; i++) {
        std::this_thread::sleep_for(15ms);
        if (predicate(Levels(v)))
            return true;
    }
    return false;
}
// Read only the scalar peak of fresh output blocks, never their contents.
// Reject contamination by a separate application instead of changing its gain.
double samplePeak(AudioDeviceID v, AudioDeviceID h, const char *stage) {
    if (cancel)
        return -1;
    std::this_thread::sleep_for(95ms);
    std::array<double, 11> values{};
    size_t count = 0;
    auto previous = Status(v).number("read");
    for (int i = 0; i < 40 && !cancel && count < values.size(); ++i) {
        std::this_thread::sleep_for(22ms);
        Status s(v);
        if (!s.ready() || s.display() != h || s.number("running") != 1)
            return -1;
        auto read = s.number("read");
        if (!s.measured() || read <= previous)
            continue;
        previous = read;
        auto raw = std::string(s.field("outPeak"));
        char *end = nullptr;
        double peak = std::strtod(raw.c_str(), &end);
        if (raw.empty() || end != raw.c_str() + raw.size() || !std::isfinite(peak) || peak < 0 ||
            peak > 1.e-6) {
            std::puts("Unexpected output peak or other playback detected. Stopping gain check.");
            return -1;
        }
        values[count++] = peak;
    }
    if (count != values.size())
        return -1;
    std::sort(values.begin(), values.end());
    auto result = values[values.size() / 2];
    std::printf("gain stage=%s fresh_blocks=%zu outPeak_median=%.9g outPeak_max=%.9g\n", stage, count, result,
                values.back());
    return std::string_view(stage) == "muted" ? values.back() : result;
}
int controls(AudioDeviceID v, AudioDeviceID h, bool gain = false) {
    const Route route;
    const Levels original(v);
    auto canChange = [&] {
        if (!gain)
            return idle(v, h);
        Status s(v);
        return s.ready() && s.number("running") == 1 && s.display() == h;
    };
    if (!original.equalTo(original.main) || original.main < 0.01f || original.main > 1.f ||
        original.muted != 0 || !canChange()) {
        std::puts("Skipping controls. Requires idle, unmuted, nonzero, balanced software volume.");
        return 3;
    }
    const float low = original.main * 0.5f;
    auto quiet = [&](const Levels &x) { return x.equalTo(low) && x.muted == 0; };
    const double baseline = gain ? samplePeak(v, h, "original") : 1.;
    if (baseline <= 0 || !Levels(v).equalTo(original.main) || Levels(v).muted != 0 || !canChange() ||
        route != Route{} || cancel)
        return 3;
    bool wroteLevel = writeControl(v, mainLevel, low);
    bool levelOK = wroteLevel && confirmed(v, quiet);
    const double reduced = gain && levelOK ? samplePeak(v, h, "half") : .5;
    bool wroteMute = levelOK && reduced >= 0 && canChange() && route == Route{} && quiet(Levels(v)) &&
                     !cancel && writeControl(v, mute, 1U);
    bool muteOK = wroteMute && confirmed(v, [&](const Levels &x) { return x.muted == 1; });
    const double silent = gain && muteOK ? samplePeak(v, h, "muted") : 0.;
    std::printf("controls lower_to=%.6f level_ok=%d mute_ok=%d\n", low, levelOK, muteOK);
    // SIGINT/TERM requests stop after restoration. Do not overwrite a different
    // level selected concurrently, or unmute a device muted before this probe.
    for (int retry = 0; retry < 3 && wroteMute && Levels(v).muted == 1; ++retry) {
        writeControl(v, mute, 0U);
        if (confirmed(v, [](const Levels &x) { return x.muted == 0; }))
            break;
    }
    for (int retry = 0; retry < 3 && wroteLevel && Levels(v).equalTo(low); ++retry) {
        writeControl(v, mainLevel, original.main);
        if (confirmed(v, [&](const Levels &x) { return x.equalTo(original.main); }))
            break;
    }
    Levels now(v);
    bool restored = now.equalTo(original.main) && now.muted == original.muted;
    std::printf("restored=%d route_unchanged=%d\n", restored, route == Route{});
    report(v, Status(v));
    bool gainOK = true;
    if (gain) {
        const double resumed = restored ? samplePeak(v, h, "restored") : -1.;
        gainOK = levelOK && muteOK && std::abs(reduced / baseline - .5) < .05 && silent == 0 &&
                 std::abs(resumed / baseline - 1.) < .10;
        std::printf("gain half_ratio=%.5f mute_max=%.9g restored_ratio=%.5f gain_ok=%d\n", reduced / baseline,
                    silent, resumed / baseline, gainOK);
    }
    return gainOK && levelOK && muteOK && restored && route == Route{} && !cancel ? 0 : 4;
}

struct Stream {
    std::atomic<UInt64> calls{0}, frames{0};
    std::atomic<long long> firstUS{-1};
    std::array<std::atomic<unsigned>, 8194> blocks{};
    Clock::time_point start;
};
OSStatus source(AudioObjectID, const AudioTimeStamp *, const AudioBufferList *, const AudioTimeStamp *,
                AudioBufferList *out, const AudioTimeStamp *, void *ctx) {
    Stream &stream = *static_cast<Stream *>(ctx);
    if (!out)
        return noErr;
    if (stream.calls.fetch_add(1, std::memory_order_relaxed) == 0)
        stream.firstUS.store(duration_cast<microseconds>(Clock::now() - stream.start).count(),
                             std::memory_order_relaxed);
    const auto base = stream.frames.load(std::memory_order_relaxed);
    unsigned n = 0;
    for (UInt32 i = 0; i < out->mNumberBuffers; i++) {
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
            // Nonzero on both channels, peak 2.425e-7 (about -132 dBFS).
            float amp = (float((base + j / b.mNumberChannels) % 98) - 48.5f) * 5.e-9f;
            dst[j] = ((i + j % b.mNumberChannels) & 1) ? -amp : amp;
        }
    }
    stream.frames.fetch_add(n, std::memory_order_relaxed);
    stream.blocks[std::min(n, 8193u)].fetch_add(1, std::memory_order_relaxed);
    return noErr;
}
using Hist = std::map<long long, unsigned>;
void printBlocks(const char *name, const Hist &hist) {
    std::printf("%s frames:count", name);
    for (auto [n, k] : hist)
        std::printf(" %lld:%u", n, k);
    std::puts("");
}
struct Distribution {
    std::vector<double> values;
    void add(long long x, double divisor) {
        if (x >= 0)
            values.push_back(double(x) / divisor);
    }
    void print(const char *name) {
        std::printf("%s n=%zu", name, values.size());
        if (values.empty()) {
            std::puts(" unavailable");
            return;
        }
        std::sort(values.begin(), values.end());
        const auto count = values.size();
        double mean = std::accumulate(values.begin(), values.end(), 0.) / count;
        double median = 0.5 * (values[(count - 1) / 2] + values[count / 2]);
        double p95 = values[(95 * count + 99) / 100 - 1];
        std::printf(" mean=%.3f median=%.3f p95=%.3f max=%.3f\n", mean, median, p95, values.back());
    }
};
void delta(const char *name, const Status &a, const Status &b) {
    std::printf("%s", name);
    for (const char *key :
         {"dropped", "underruns", "written", "read", "trimmed", "compressed", "stretched", "late"}) {
        auto x = a.number(key), y = b.number(key);
        if (x >= 0 && y >= 0)
            std::printf(" %s=%lld%s", key, y >= x ? y - x : y, y >= x ? "" : "(reset)");
    }
    std::puts("");
}
bool measure(AudioDeviceID v, AudioDeviceID h, milliseconds period) {
    Distribution wait, lead, queue;
    Hist writer, sink;
    Status first(v);
    auto start = Clock::now();
    auto end = start + period;
    unsigned polls = 0, ready = 0;
    long long lastRead = first.number("read");
    bool valid = true;
    while (Clock::now() < end && !cancel) {
        Status s(v);
        polls++;
        if (!s.online() || (!s.field("targetID").empty() && s.display() != h)) {
            valid = false;
            break;
        }
        auto read = s.number("read");
        if (s.ready() && s.measured()) {
            ready++;
            if (read < 0 || lastRead != read) {
                wait.add(s.number("waitUS"), 1000.);
                lead.add(s.number("leadUS"), 1000.);
                queue.add(s.number("queuedFrames"), 48.);
                writer[s.number("writeBlock")]++;
                sink[s.number("targetIOFrames")]++;
                lastRead = read;
            }
        }
        // Deliberately vary polling phase relative to the 48 kHz device clocks.
        auto next = Clock::now() + microseconds(16400 + ((polls * 5743u) % 17741u));
        std::this_thread::sleep_until(std::min(next, end));
    }
    Status last(v);
    std::printf("steady_s=%.3f ready_polls=%u/%u virtualHALFrames=%u displayHALFrames=%u\n",
                elapsed(start) / 1000., ready, polls, get(v, bufferSize, 0U), get(h, bufferSize, 0U));
    delta("steady_delta", first, last);
    std::puts(
        "Polled snapshots in ms. Queue depth, write wait and output timestamp lead are separate metrics.");
    queue.print("queue_depth_ms");
    wait.print("wait_ms");
    lead.print("lead_ms");
    printBlocks("writer_polls", writer);
    printBlocks("sink_polls", sink);
    std::printf("end%s\n", last.text.c_str());
    bool progress =
        last.number("read") > first.number("read") && last.number("written") > first.number("written");
    return !cancel && valid && progress && last.ready() && !writer.empty();
}
bool run(AudioDeviceID v, AudioDeviceID h, milliseconds period, bool restart, bool gain = false) {
    if (!awaitIdle(v, h, restart) || !mi::supportsStereo(v)) {
        std::puts("Active, unsupported or unavailable output. No stream started.");
        return false;
    }
    Status before(v);
    Stream stream{};
    AudioDeviceIOProcID proc = nullptr;
    auto err = AudioDeviceCreateIOProcID(v, source, &stream, &proc);
    if (err) {
        std::printf("create_error=%d\n", err);
        return false;
    }
    stream.start = Clock::now();
    err = AudioDeviceStart(v, proc);
    if (err) {
        AudioDeviceDestroyIOProcID(v, proc);
        std::printf("start_error=%d\n", err);
        return false;
    }
    auto startMS = elapsed(stream.start);
    double readyMS = -1;
    Status s(v);
    do {
        // Counters are cumulative. A warm HDMI endpoint may still advertise
        // its previous callback size and ready state from the prior session.
        bool advanced =
            s.number("written") > before.number("written") && s.number("read") > before.number("read");
        if (s.ready() && stream.calls.load() > 0 && advanced) {
            readyMS = elapsed(stream.start);
            break;
        }
        std::this_thread::sleep_for(2ms);
        s = Status(v);
    } while (!cancel && elapsed(stream.start) < 4000.);
    std::printf("%s prior_target=%s start_ms=%.3f first_virtual_ms=%.3f first_ready_ms=%.3f\n",
                restart ? "restart" : "initial", std::string(before.field("target")).c_str(), startMS,
                stream.firstUS.load() < 0 ? -1. : stream.firstUS.load() / 1000., readyMS);
    std::printf("startup%s\n", s.text.c_str());
    delta("startup_delta", before, s);
    if (readyMS >= 0 && !cancel)
        std::this_thread::sleep_for(restart ? 150ms : 550ms);
    bool ok = readyMS >= 0 && !cancel && (gain ? controls(v, h, true) == 0 : measure(v, h, period));
    Status last(v);
    if (!last.field("firstOutputUS").empty())
        std::printf("last_physical_start mixer_us=%lld first_nonzero_callback_us=%lld\n",
                    last.number("mixerUS"), last.number("firstOutputUS"));
    delta("session_delta", before, last);
    auto stop = AudioDeviceStop(v, proc);
    auto destroy = AudioDeviceDestroyIOProcID(v, proc);
    std::printf("callbacks=%llu frames=%llu stop=%d destroy=%d\n", stream.calls.load(), stream.frames.load(),
                stop, destroy);
    Hist actual;
    for (size_t i = 0; i < stream.blocks.size(); i++) {
        auto count = stream.blocks[i].load();
        if (count)
            actual[i] = count;
    }
    printBlocks("client_callbacks", actual);
    return ok && !stop && !destroy;
}
} // namespace
int main(int argc, char **argv) {
    std::setbuf(stdout, nullptr);
    std::string_view op = argc > 1 ? argv[1] : "report";
    int seconds = 0;
    if (op == "test" && argc == 3) {
        auto *end = argv[2] + std::strlen(argv[2]);
        auto res = std::from_chars(argv[2], end, seconds);
        if (res.ec != std::errc{} || res.ptr != end)
            seconds = 0;
    }
    if (!((op == "test" && seconds >= 1 && seconds <= 600) ||
          ((op == "report" || op == "controls" || op == "gain") && argc <= 2))) {
        std::fprintf(stderr, "Usage: measure05 [report | test <seconds 1..600> | controls | gain]\n");
        return 64;
    }
    for (int sig : {SIGINT, SIGHUP, SIGTERM})
        std::signal(sig, interrupted);
    Route route;
    auto v = virtualDevice();
    Status s(v);
    if (op == "report" && s.ready() && !s.measured()) {
        std::this_thread::sleep_for(50ms);
        s = Status(v);
    }
    report(v, s);
    if (!v || !s.online())
        return 2;
    if (op == "report")
        return 0;
    auto h = s.display();
    if (!awaitIdle(v, h, false)) {
        std::puts("Device not idle or status unknown. Skipping checks.");
        return 3;
    }
    if (op == "controls")
        return controls(v, h);
    if (op == "gain") {
        bool ok = run(v, h, 0ms, false, true);
        report(v, Status(v));
        return ok && route == Route{} ? 0 : 7;
    }
    if (!run(v, h, milliseconds(seconds * 1000), false))
        return 5;
    std::this_thread::sleep_for(240ms);
    bool warm = run(v, h, 1400ms, true);
    std::printf("unchanged_route=%d\n", route == Route{});
    report(v, Status(v));
    return warm && route == Route{} ? 0 : 6;
}
