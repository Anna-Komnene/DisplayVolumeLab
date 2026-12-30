<p align="center">
  <img src="assets/banner.png" width="100%" alt="Display Volume Lab · HDMI and DisplayPort audio controls for Mac">
</p>

<h3 align="center">Use your Mac’s volume keys with an external display.</h3>

<p align="center">
  <a href="https://github.com/Anna-Komnene/DisplayVolumeLab/actions/workflows/macos.yml"><img alt="macOS build and tests" src="https://github.com/Anna-Komnene/DisplayVolumeLab/actions/workflows/macos.yml/badge.svg?branch=main"></a>
  <a href="#compatibility"><img alt="macOS 15 or later" src="https://img.shields.io/badge/macOS-15%2B-34425D"></a>
  <a href="#compatibility"><img alt="Apple Silicon" src="https://img.shields.io/badge/Apple-Silicon-2563BB"></a>
  <a href="../LICENSE"><img alt="Source available under MITNC-1.1" src="https://img.shields.io/badge/License-MITNC--1.1-087D79"></a>
</p>

<p align="center"><a href="../README.md">简体中文</a> · <a href="https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.5.3/DisplayVolumeLab-0.5.3-arm64.pkg"><b>Download 0.5.3</b></a> · <a href="#get-started">Get started</a> · <a href="#development">Development</a> · <a href="#license">License</a></p>

When the volume slider turns gray after you plug in a monitor, select **Display Volume Lab** as your Mac’s sound output. The virtual device gives you volume, mute, keyboard wheel and Control Center controls. The monitor’s remote still sets the hardware volume limit. Other sources connected to the monitor keep their own audio levels.

> [!TIP]
> **[Download the notarized installer for Apple silicon](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.5.3/DisplayVolumeLab-0.5.3-arm64.pkg)** · [Release notes and SHA-256](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.5.3)<br>
> No Xcode or developer account required. The installer supports English and Simplified Chinese. The settings app uses Simplified Chinese.

## Compatibility

- Apple Silicon and macOS 15 or later.
- One HDMI or DisplayPort output, reported by Core Audio as a single stream of 48 kHz stereo Float32 audio. Check Audio MIDI Setup before installing. USB-C adapters depend on how macOS identifies the output.
- Physical testing to date covers one Mi Monitor over HDMI. DisplayPort and other models need more hardware testing. Multichannel and encoded passthrough audio are unsupported.

## Get started

1. [Download the .pkg file](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.5.3/DisplayVolumeLab-0.5.3-arm64.pkg). Save your work, pause playback and quit any previous copy of Display Volume Lab.
2. Double-click the installer, authorize it as an administrator and restart your Mac after it finishes. The audio driver and services apply to all users.
3. Open **显示器音量** in Applications. Select a display and keep the default buffer to start. Pause playback and turn down the monitor using its remote before you switch.
4. Use the controls below. Confirm that your usual player produces sound. You can then quit the settings app.

| Control | What it does |
| --- | --- |
| 启用显示器音量 | Save the display and switch to the virtual output. |
| 仅保存 | Save without changing the current output. |
| 重新接入时自动切换 | When enabled, reconnecting the display can switch away from headphones. |
| 检查音量键 | Press volume down or mute within 15 seconds. The check reads software volume without playing a sound. |
| 恢复原输出 | Return to the previous output if you switched through the app and the old device is still available. |

<p align="center"><img src="assets/first-run.png" width="470" alt="First-run window using example display data"></p>

If sound cuts out, use the default buffer or 256 frames. The 128-frame mode attempts to fall back to 256 after an underrun. Changing the buffer can affect other clients of the same device. To stop using the driver, turn off automatic switching, save, and select another output in System Settings → Sound. [Installation paths and removal instructions in Chinese](SETUP.md#卸载)

## Development

```sh
git clone https://github.com/Anna-Komnene/DisplayVolumeLab.git
cd DisplayVolumeLab
./build.sh
```

The build and offline tests require no developer identity, driver installation or connected display. The [HAL plug-in](../Sources/Driver/) writes stereo samples to a shared ring. The [relay](../Sources/Relay/) applies gain and feeds the hardware output. The [settings app](../Sources/Settings/) can quit without interrupting audio.

Version 0.5.2 exposes a linked main volume control that preserves left/right balance. On one Mac, median Control Center adjustment time fell from 77.5 ms to 17.5 ms across two sessions of 78 and 140 wheel actions. These timings exclude display refresh and speaker latency. [Test details](PERFORMANCE.md) · [Code map](../CONTRIBUTING.md) · [Report a problem](https://github.com/Anna-Komnene/DisplayVolumeLab/issues)

## License

Original material and project changes on this branch use [MIT + No Capture 1.1](../LICENSE) (`LicenseRef-MITNC-1.1`), a source-available license with exclusions. It does not meet the OSI Open Source Definition.

Derived from [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138) by boyan01. Upstream portions retain their [Apache-2.0 terms](../licenses/Apache-2.0.txt). See [NOTICE](../NOTICE) and the [original upstream text](../licenses/UPSTREAM.txt). Earlier releases retain their original terms, including [v0.5.2](https://github.com/Anna-Komnene/DisplayVolumeLab/blob/v0.5.2/LICENSE).
