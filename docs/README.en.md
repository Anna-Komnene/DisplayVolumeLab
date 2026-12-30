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

If the volume slider turns gray when you connect a monitor, **Display Volume Lab** adds an adjustable output in System Settings → Sound. Use the volume keys, mute key, keyboard wheel or Control Center to adjust audio from your Mac. The remote still controls the monitor’s hardware volume.

> [!NOTE]
> **The public installer is [version 0.6.2](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.6.2/DisplayVolumeLab-0.6.2-arm64.pkg).** No Xcode or developer account required. [Release notes and SHA-256](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.6.2)<br>
> **0.7.0 is an unreleased local build.** The new interface and screenshots below describe this build. Installing it from source requires Xcode and a local development signing identity.

## Compatibility

- Apple silicon and macOS 15 or later.
- An HDMI or DisplayPort output with a single 48 kHz stereo Float32 stream and a buffer of up to 2,048 frames. Check Audio MIDI Setup. USB-C adapters depend on the transport macOS reports.
- In 0.7.0, only confirmed fixed-volume displays qualify. If macOS already supports volume control, choose the display directly in Sound Settings. If detection fails, check the connection and try again.
- Version 0.6.2 was tested with one Mi Monitor over HDMI. DisplayPort and other models need more hardware testing. Multichannel audio and encoded passthrough are unsupported.

## Get started

**Public release 0.6.2** · Stop playback and quit the previous app. Double-click the downloaded `.pkg`, authorize the system-wide installation and restart your Mac. Open **显示器音量** (Display Volume Lab) in Applications. Lower the monitor volume with its remote before switching. In the Chinese settings window, choose your display and click **启用显示器音量** to switch now or **仅保存** to save without switching.

### One-click setup in the local 0.7.0 build

1. After installing all components and restarting your Mac, open Display Volume Lab. On first launch, the app selects a single eligible display for you. If several qualify, click the display name to choose one.
2. Pause playback and turn down the monitor with its remote. Click **Enable Volume Keys**. This saves your settings and switches the Mac’s output to Display Volume Lab. When using headphones, the button says **Switch to** followed by the display name. Leave the output unchanged to keep listening on headphones.
3. Open the gear in the top right and click **Check Volume Keys**. Press Volume Down or Mute within about 15 seconds. The check only reads volume and mute changes. Unmute and play something in your usual app to confirm sound. You can then quit the settings app.

<p align="center">
  <img src="assets/first-run.png" width="350" alt="First launch with one eligible display">
  <img src="assets/volume-check.png" width="350" alt="Volume keys enabled, with a button to switch back to Mac speakers">
  <br><sub>Before and after enabling volume keys in the local 0.7.0 build. Simulated devices.</sub>
</p>

## On reconnect

Click the gear (⌘,) and choose **On connect** for each display.

| Option | When the display reconnects |
| --- | --- |
| **Automatic** (default) | Switch from the Mac’s built-in speakers or the same display’s direct output. |
| **From Mac speakers only** | Switch only if the built-in speakers are selected. |
| **Manual** | Leave the current output in place until you choose to switch. |

Automatic switching always protects headphones, Bluetooth and USB devices, other displays and unidentified outputs. A manual **Switch to** action can still send sound to the display. If your previous output is available and the restore record is valid, click **Switch back to** followed by the device name. Otherwise use **Open Sound Settings**.

## Per-display settings

- **Volume limit** applies to audio sent through the virtual output. Choose 1% to 100%. The monitor’s direct output and other connected sources bypass this limit.
- **Ultra-low latency** keeps audio ready while the virtual device is the default output, at the cost of higher idle power use. Leave it off for smart standby. Smart standby keeps the output ready for about 0.8 to 15 seconds after playback stops. [Preview settings](assets/startup.png)
- **Saving and switching** work separately. Edits to the current display save automatically. If playback is in progress, stop it and wait for confirmation before quitting. Settings for a new display save when you enable it. Only one display receives audio at a time. Switching displays while the virtual output is active requires confirmation. **⌘S** saves without switching when available. **⌘R** checks devices again.

In earlier testing with a Mi Monitor, the first software transfer after a three-second pause took 21 ms in 0.6.2, down from 138 ms in 0.6.1. These measurements exclude speaker latency. [Measurements and limits](PERFORMANCE.md)

## Updates and removal in 0.7.0

From the application menu, choose **Check for Updates…**. The app contacts GitHub only when you request a check. If a newer public release is available, choose **View Releases** to open the release page. Downloading and installing are manual.

To uninstall, stop playback and move both sound output and alerts to another device. Choose **Uninstall Display Volume Lab…** in the application menu, confirm **Uninstall** and authorize with macOS. This removes the app, driver and services for all users. Local presets stay in place and the removed components are backed up under `/Library/Application Support/DisplayVolumeLab/Uninstalled.*`. Save your work and restart your Mac to finish. [Installation paths and removal for 0.6.2 in Chinese](SETUP.md#卸载)

## Development

```sh
git clone https://github.com/Anna-Komnene/DisplayVolumeLab.git
cd DisplayVolumeLab
./build.sh
```

Run `./build.sh` in your chosen source checkout with the full Xcode installed. The build and offline tests require no developer identity, driver installation or connected display. For a local 0.7.0 install, use the 0.7.0 source tree and run `./Setup.command --check`, then `./Setup.command`. The [HAL plug-in](../Sources/Driver/) writes stereo samples to a shared ring. The [relay](../Sources/Relay/) applies gain and feeds the hardware output. The [settings app](../Sources/Settings/) can quit without interrupting audio.

In historical testing on one Mac, median Control Center adjustment time fell from 77.5 ms in 0.5.0 to 17.5 ms in 0.5.2 across two sessions of 78 and 140 wheel actions. These timings exclude display refresh and speaker latency. [Test details](PERFORMANCE.md) · [Code map](../CONTRIBUTING.md) · [Report a problem](https://github.com/Anna-Komnene/DisplayVolumeLab/issues)

## License

Original material and project changes on this branch use [MIT + No Capture 1.1](../LICENSE) (`LicenseRef-MITNC-1.1`), a source-available license with exclusions. It does not meet the OSI Open Source Definition.

Derived from [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138) by boyan01. Upstream portions retain their [Apache-2.0 terms](../licenses/Apache-2.0.txt). See [NOTICE](../NOTICE) and the [original upstream text](../licenses/UPSTREAM.txt). Earlier releases retain their original terms, including [v0.5.2](https://github.com/Anna-Komnene/DisplayVolumeLab/blob/v0.5.2/LICENSE).
