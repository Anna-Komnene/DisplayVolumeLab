// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Synthetic process rows. Never launch ps or contact a device.
#include <cassert>
#define main benchEntry
#include "../Tools/Diagnostics/Bench.cpp"
#undef main

int main() {
    Snapshot state;
    auto isObserver = [](int pid) { return pid == 42; };
    state.parse("12 0:00.11 6400 Core Audio Driver (DisplayVolumeLab.driver)\n");
    assert(state.has("HAL") && state.audioJobsStopped(isObserver));
    state.parse("42 0:00.01 4200 /Library/Application Support/DisplayVolumeLab/DisplayWatch\n");
    assert(state.has("DisplayWatch") && state.audioJobsStopped(isObserver));
    assert(state.procs.at(42).rssKiB == 4200 && state.procs.at(42).centis == 1);
    assert(!state.audioJobsStopped([](int) { return false; }));
    state.parse("43 0:00.01 4000 /Library/Application Support/DisplayVolumeLab/DisplayWatch\n");
    assert(!state.audioJobsStopped(isObserver));
    state.procs.erase(43);
    state.parse("44 0:00.02 8000 /Library/Application Support/DisplayVolumeLab/RelayService\n");
    assert(!state.audioJobsStopped(isObserver));
    state.procs.at(44).name = "RelayWorker";
    assert(!state.audioJobsStopped(isObserver));
    puts("PASS parked diagnostics retain observer costs and reject active audio helpers.");
}
