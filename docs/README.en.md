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

<p align="center"><a href="../README.md">简体中文</a> · <a href="https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.6.2/DisplayVolumeLab-0.6.2-arm64.pkg"><b>Download 0.6.2</b></a> · <a href="#get-started">Get started</a> · <a href="#development">Development</a> · <a href="#license">License</a></p>

When the volume slider turns gray after you plug in a monitor, select **Display Volume Lab** as your Mac’s sound output. The virtual device gives you volume, mute, keyboard wheel and Control Center controls. The monitor’s remote still sets the hardware volume. Other sources connected to the monitor keep their own audio levels.

**Version 0.6.2 resumes playback faster after a short pause.** Smart standby keeps the display output ready for up to 15 seconds, then releases it to save power. Each display remembers its startup mode, volume, mute state and software volume limit.

> [!TIP]
> **[Download the installer for Apple silicon](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.6.2/DisplayVolumeLab-0.6.2-arm64.pkg)** · [Release notes and SHA-256](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.6.2)<br>
> No Xcode or developer account required. The installer supports English and Simplified Chinese. The settings app uses Simplified Chinese.

## Compatibility

- Apple Silicon and macOS 15 or later.
- One active HDMI or DisplayPort output at a time, reported by Core Audio as a single stream of 48 kHz stereo Float32 audio. Check Audio MIDI Setup before installing. USB-C adapters depend on how macOS identifies the output.
- Version 0.6.2 was tested with one Mi Monitor over HDMI. DisplayPort and other models need more hardware testing. Multichannel and encoded passthrough audio are unsupported.

## Get started

1. [Download the .pkg file](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.6.2/DisplayVolumeLab-0.6.2-arm64.pkg). Save your work, pause playback and quit any previous copy of Display Volume Lab.
2. Double-click the installer, authorize it as an administrator and restart your Mac after it finishes. The audio driver and services apply to all users.
3. Open **显示器音量** (Display Volume Lab) in Applications. Choose your display under **目标显示器**. Leave the default buffer selected. Pause playback and lower the monitor volume with its remote.
4. Click **启用显示器音量** to switch now, or **仅保存** to save the preset and stay on your current output. After switching, click **检查音量键** and press volume down or mute within 15 seconds. The check is silent. Confirm playback in your usual player, then quit the settings app.

<p align="center"><img src="assets/first-run.png" width="510" alt="First-run window with a simulated HDMI display and headphone protection enabled"></p>

## Choose a startup mode

Open **高级设置 → 启动方式** (Advanced → Startup mode). Stop playback and press **⌘S** to save. You can change the mode without changing the buffer size.

| Mode | After playback stops |
| --- | --- |
| **智能保活** · Smart standby (default) | Keeps the output ready for about 0.8 to 15 seconds, depending on recent playback. |
| **超低延迟** · Ultra-low latency | Keeps the output ready while the virtual device is the default output. Useful for intermittent sounds, at the cost of higher idle power use. |

On one Mi Monitor, a three-second pause was followed by the first software transfer after 21 ms, down from 138 ms with 0.6.1. A fully stopped HDMI device can still take over 200 ms to wake. These timings exclude the speakers. [Preview the controls](assets/startup.png) · [Measurements and limits](PERFORMANCE.md)

Before downgrading to 0.6.0 or 0.6.1, switch every display back to smart standby and save, or restore a matching settings backup.

## Set up each display

Choose a connected display and set **音量上限** to a software limit from 1% to 100%. The limit applies only to audio sent through Display Volume Lab. Each display also has its own buffer, volume, mute state and reconnect policy. These presets are shared across users of this Mac.

| 接管策略 · Reconnect policy | When the display reconnects |
| --- | --- |
| 手动 · Manual | Keep the current output until you switch it yourself. |
| 接入即切 · Automatic (default) | Try to switch to the display. With **耳机保护** on, keep headphones, Bluetooth, USB and other external outputs. |
| 仅内置扬声器 · Built-in speakers only | Switch only when the Mac’s built-in speakers are the current output. |

Headphone protection applies to automatic switching. Explicitly choosing **启用显示器音量** or **保存并切换输出** can still send audio to the display.

- **Save without switching.** Press **⌘S**. If the virtual output is active and you pick another display, saving would redirect audio. The shortcut is disabled until you return to the current display. To proceed with the change, click **更换显示器…** and confirm **保存并更换**.
- **Switch back.** Click **恢复原输出** when the previous device is available and a valid restore record exists. You can also choose a different output in System Settings → Sound. For a lasting change, first select **手动** and save.
- **If sound cuts out**, expand **高级设置** and try the default buffer or 256 frames. The 128-frame setting attempts to fall back to 256 after an underrun. Changing the buffer can affect other clients of the same device.

[Volume check preview](assets/volume-check.png) · [Installation paths and removal instructions in Chinese](SETUP.md#卸载)

## Development

```sh
git clone https://github.com/Anna-Komnene/DisplayVolumeLab.git
cd DisplayVolumeLab
./build.sh
```

The build and offline tests require no developer identity, driver installation or connected display. The [HAL plug-in](../Sources/Driver/) writes stereo samples to a shared ring. The [relay](../Sources/Relay/) applies gain and feeds the hardware output. The [settings app](../Sources/Settings/) can quit without interrupting audio.

In historical testing on one Mac, median Control Center adjustment time fell from 77.5 ms in 0.5.0 to 17.5 ms in 0.5.2 across two sessions of 78 and 140 wheel actions. These timings exclude display refresh and speaker latency. [Test details](PERFORMANCE.md) · [Code map](../CONTRIBUTING.md) · [Report a problem](https://github.com/Anna-Komnene/DisplayVolumeLab/issues)

## License

Original material and project changes on this branch use [MIT + No Capture 1.1](../LICENSE) (`LicenseRef-MITNC-1.1`), a source-available license with exclusions. It does not meet the OSI Open Source Definition.

Derived from [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138) by boyan01. Upstream portions retain their [Apache-2.0 terms](../licenses/Apache-2.0.txt). See [NOTICE](../NOTICE) and the [original upstream text](../licenses/UPSTREAM.txt). Earlier releases retain their original terms, including [v0.5.2](https://github.com/Anna-Komnene/DisplayVolumeLab/blob/v0.5.2/LICENSE).
