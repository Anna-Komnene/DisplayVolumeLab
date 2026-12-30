// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Offline Core Audio fixtures. No system audio enumeration, writes or playback.
#include "NativeVolume.h"
#include <cstdio>
#include <map>
#include <tuple>
#include <vector>

namespace {
using namespace mi::volume_detail;
using enum mi::VolumeSupport;
constexpr AudioDeviceID device = 7;
constexpr Address alive{kAudioDevicePropertyDeviceIsAlive, global, 0};
constexpr Address layout{kAudioDevicePropertyStreamConfiguration, output, 0};
constexpr Address list{kAudioObjectPropertyControlList, global, 0};
constexpr Address scalar{kAudioDevicePropertyVolumeScalar, output, 0};
constexpr Address decibel{kAudioDevicePropertyVolumeDecibels, output, 0};
constexpr Address combined{kAudioHardwareServiceDeviceProperty_VirtualMainVolume, output, 0};
constexpr Address pair{kAudioDevicePropertyPreferredChannelsForStereo, output, 0};
constexpr Address controlScalar{kAudioLevelControlPropertyScalarValue, global, 0};
constexpr Address controlDB{kAudioLevelControlPropertyDecibelValue, global, 0};

struct Property {
    std::vector<std::byte> data;
    int writable = 0; // -1 simulates a failed IsPropertySettable query.
    bool unreadable = false;
};
struct Fixture {
    using Key = std::tuple<UInt32, UInt32, UInt32, UInt32>;
    std::map<Key, Property> properties;
    static Key key(AudioObjectID id, Address a) {
        return {id, a.mSelector, a.mScope, a.mElement};
    }
    Property &property(Address a, AudioObjectID id = device) {
        return properties[key(id, a)];
    }
    template <class T>
    void put(Address a, const T &value, int writable = 0, AudioObjectID id = device) {
        auto &item = property(a, id);
        item.data.resize(sizeof(value));
        std::memcpy(item.data.data(), &value, sizeof(value));
        item.writable = writable;
    }
    void channels(std::initializer_list<UInt32> counts) {
        auto &bytes = property(layout).data;
        UInt32 n = UInt32(counts.size());
        auto offset = offsetof(AudioBufferList, mBuffers);
        bytes.resize(offset + n * sizeof(AudioBuffer));
        std::memcpy(bytes.data(), &n, sizeof(n));
        for (auto channels : counts) {
            AudioBuffer buffer{channels, 0, nullptr};
            std::memcpy(bytes.data() + offset, &buffer, sizeof(buffer));
            offset += sizeof(buffer);
        }
    }
    Fixture() {
        put(alive, 1u);
        channels({2});
        property(list);
    }
    void control(UInt32 id, UInt32 type = kAudioVolumeControlClassID, UInt32 scope = output) {
        auto &ids = property(list).data;
        auto offset = ids.size();
        ids.resize(offset + sizeof(id));
        std::memcpy(ids.data() + offset, &id, sizeof(id));
        put({kAudioObjectPropertyClass, global, 0}, type, 0, id);
        put({kAudioControlPropertyScope, global, 0}, scope, 0, id);
    }
    bool has(AudioObjectID id, Address a) const { return properties.contains(key(id, a)); }
    bool writable(AudioObjectID id, Address a, Boolean &value) const {
        const int mode = properties.at(key(id, a)).writable;
        value = mode > 0;
        return mode >= 0;
    }
    bool size(AudioObjectID id, Address a, UInt32 &bytes) const {
        if (!has(id, a))
            return false;
        bytes = UInt32(properties.at(key(id, a)).data.size());
        return true;
    }
    bool read(AudioObjectID id, Address a, UInt32 bytes, void *data) const {
        if (!has(id, a))
            return false;
        const auto &item = properties.at(key(id, a));
        if (item.unreadable || bytes != item.data.size())
            return false;
        std::memcpy(data, item.data.data(), bytes);
        return true;
    }
};
} // namespace

int main() {
    unsigned count = 0, failed = 0;
    auto check = [&](const char *label, mi::VolumeSupport expected, const Fixture &f,
                     AudioDeviceID id = device) {
        ++count;
        if (inspect(id, f) != expected) {
            std::fprintf(stderr, "Failed native-volume check: %s\n", label);
            ++failed;
        }
    };
    Fixture f;
    check("unknown device", unknown, f, 0);
    check("stale device", unknown, f, 8);
    check("empty control list", fixed, f);
    f.put(alive, 0u);
    check("offline", unknown, f);
    f = {};
    f.control(31, 'lpcm', global);
    f.control(32, 'evis');
    f.control(33, kAudioMuteControlClassID);
    f.put(pair, std::array{1u, 2u}, 1);
    f.put({kAudioDevicePropertyMute, output, 0}, 0u, 1);
    f.put({kAudioHardwareServiceDeviceProperty_VirtualMainBalance, output, 0}, .5f, 1);
    f.put({kAudioDevicePropertyVolumeScalar, kAudioObjectPropertyScopeInput, 0}, .5f, 1);
    f.control(34, kAudioVolumeControlClassID, kAudioObjectPropertyScopeInput);
    f.control(35, kAudioLFEVolumeControlClassID);
    f.put(controlScalar, .5f, 1, 34);
    f.put(controlScalar, .5f, 1, 35);
    check("codec, input, mute, balance and subwoofer are not output gain", fixed, f);
    f.put(scalar, .6f);
    f.put(decibel, -6.f);
    f.put(combined, .6f);
    check("read-only levels", fixed, f);
    f.put(scalar, 0.f, 1);
    check("writable main at zero", native, f);
    f = {};
    f.put(decibel, -INFINITY, 1);
    check("dB-only main at silence", native, f);
    f = {};
    f.put(combined, .4f, 1);
    check("virtual main alone", native, f);
    f = {};
    f.channels({1, 1});
    f.put({kAudioDevicePropertyVolumeScalar, output, 2}, .4f, 1);
    check("split stereo right channel", native, f);
    f = {};
    f.channels({8});
    f.put({kAudioDevicePropertyVolumeDecibels, output, 7}, -5.f, 1);
    check("later channel, dB only", native, f);
    f.channels({2});
    check("unrelated element", fixed, f);
    f.put(pair, std::array{4u, 7u});
    check("non-contiguous preferred elements", native, f);
    f.property(pair).unreadable = true;
    check("broken preferred pair", unknown, f);
    f = {};
    f.put(pair, std::array{1u, UInt32(kAudioObjectPropertyElementWildcard)});
    check("wildcard is not a single preferred channel", unknown, f);
    f = {};
    f.control(25, 'gain');
    f.put(controlScalar, .25f, 1, 25);
    f.put({kAudioObjectPropertyBaseClass, global, 0}, UInt32(kAudioLevelControlClassID), 0, 25);
    check("non-volume level control", fixed, f);
    f.put({kAudioObjectPropertyBaseClass, global, 0}, UInt32(kAudioVolumeControlClassID), 0, 25);
    check("vendor subclass of output volume", native, f);
    f = {};
    f.control(19);
    check("volume control missing level properties", unknown, f);
    f.put(controlScalar, .5f, 0, 19);
    check("read-only output control", fixed, f);
    f.put(controlDB, -3.f, 1, 19);
    check("dB-only writable output control", native, f);
    f.put(controlDB, -3.f, -1, 19);
    check("control settable query failed", unknown, f);
    f.put(controlScalar, .4f, 1, 19);
    check("independently confirmed scalar", native, f);
    f.properties.erase(Fixture::key(19, {kAudioControlPropertyScope, global, 0}));
    check("missing control scope", unknown, f);
    f = {};
    f.put(scalar, .25f, -1);
    check("settable query failed", unknown, f);
    f.put(scalar, .25f, 1);
    f.property(scalar).unreadable = true;
    check("advertised but unreadable", unknown, f);
    f = {};
    f.put(combined, NAN, 1);
    check("invalid level", unknown, f);
    f = {};
    f.channels({});
    check("no output channels", unknown, f);
    f.channels({UINT32_MAX});
    check("unbounded channel count", unknown, f);
    f.channels({2});
    f.property(layout).data.pop_back();
    check("truncated stream configuration", unknown, f);
    f = {};
    f.property(list).data.resize(1);
    check("misaligned control list", unknown, f);
    f.property(list).data.resize(65536);
    check("unbounded control list", unknown, f);
    f.put(list, 99u);
    check("disappeared control", unknown, f);
    f.property(list).unreadable = true;
    check("control list changed while reading", unknown, f);
    f.properties.erase(Fixture::key(device, list));
    check("missing control list", unknown, f);
    f.put({kAudioObjectPropertyControlList, output, 0}, 31u);
    f.put({kAudioObjectPropertyClass, global, 0}, UInt32(kAudioVolumeControlClassID), 0, 31);
    f.put({kAudioControlPropertyScope, global, 0}, UInt32(output), 0, 31);
    f.put(controlScalar, .75f, 1, 31);
    check("output-scoped control list", native, f);
    std::printf("%u/%u offline native-volume tests passed.\n", count - failed, count);
    return failed ? 1 : 0;
}
