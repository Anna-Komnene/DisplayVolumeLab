// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Called on a worker between discovery and changing either output role.
#include "VolumeCheck.h"
#include "MiTarget.h"
#include "NativeVolume.h"
#include "Routing.h"

bool DVLFixedDisplay(uint32_t device) {
    UInt32 transport = 0;
    Float64 rate = 0;
    return device && mi::read(device, kAudioDevicePropertyTransportType, transport) &&
           mi::allowedTransport(transport, mi::Transport::Either) &&
           mi::read(device, kAudioDevicePropertyNominalSampleRate, rate) && std::abs(rate - 48000.) < 1. &&
           mi::supportsStereo(device) && mi::supportedBuffer(device) &&
           mi::volumeSupport(device) == mi::VolumeSupport::fixed;
}

bool DVLProtectedOutput(uint32_t device) {
    UInt32 transport = 0, terminal = 0, source = 0;
    if (!mi::read(device, kAudioDevicePropertyTransportType, transport))
        return true;
    if (mi::allowedTransport(transport, mi::Transport::Either))
        return false; // The UI names the current screen explicitly.
    if (transport == kAudioDeviceTransportTypeBuiltIn) {
        AudioStreamID stream = 0;
        mi::read(device, kAudioDevicePropertyDataSource, source, kAudioObjectPropertyScopeOutput);
        if (mi::read(device, kAudioDevicePropertyStreams, stream, kAudioObjectPropertyScopeOutput))
            mi::read(stream, kAudioStreamPropertyTerminalType, terminal);
    }
    return routing::classify(transport, terminal, source, false) != routing::Output::speaker;
}
