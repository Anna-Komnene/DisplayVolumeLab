<p align="center">
  <img src="assets/icon.png" alt="" width="88">
</p>
<h1 align="center">Display Volume Lab</h1>
<p align="center"><b>Use your Mac’s volume keys with an HDMI or DisplayPort monitor.</b></p>

<p align="center">
  <a href="https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg"><b>Download 0.7.0 for Apple silicon</b></a>
  · <a href="https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.7.0">Release notes</a>
  · <a href="https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg.sha256">SHA-256</a>
  · <a href="../README.md">简体中文</a>
</p>
<p align="center"><sub>Stable release 0.7.0 · macOS 15 or later · Signed with Apple Developer ID · Notarized by Apple</sub></p>

If your monitor’s volume slider is grayed out, Display Volume Lab adds an adjustable output in **System Settings → Sound**. Use your keyboard or Control Center to change the volume or mute your Mac. The remote still sets the monitor’s hardware volume.

## Get started

1. **Install and restart.** Stop playback, quit any previous version and open the [installer](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg). Approve the system-wide installation as an administrator, then restart your Mac.
2. **Choose your display.** Connect the monitor and open **Display Volume Lab** in Applications. Turn down the monitor with its remote, then click **Enable Volume Keys**. If you’re using headphones, clicking **Switch to** moves audio to the named display.
3. **Test the keys.** Click the gear → **Check Volume Keys** and press Volume Down or Mute within 15 seconds. The check is silent. Unmute and play something at low volume to confirm sound, then quit the app.

<p align="center">
  <img src="assets/first-run-en.png" width="350" alt="Enable volume keys for the selected monitor">
  <img src="assets/volume-check-en.png" width="350" alt="Volume keys enabled, with a shortcut to switch back to Mac speakers">
</p>

## Compatibility

The app only enables displays with confirmed fixed volume. If your Mac can already adjust the display’s volume, select it directly in Sound Settings. If detection fails, check the connection and press **⌘R**.

- **Mac** · Apple silicon, macOS 15 or later. No Xcode or developer account required.
- **Connection** · Core Audio must report HDMI or DisplayPort, including through a USB-C adapter or dock.
- **Audio** · One 48 kHz stereo Float32 stream, up to 2,048 frames per buffer. Check Audio MIDI Setup. Multichannel audio and encoded passthrough are unsupported.

## Per-display settings

Click the gear (**⌘,**) to edit the selected display’s preset. All users on this Mac share these presets. Changes save automatically for the current display. If a save is pending, stop playback and wait for confirmation. Switching to another display requires confirmation while the virtual output is active.

<p align="center"><img src="assets/startup-en.png" width="350" alt="On connect, ultra-low latency, volume limit and the volume key check"></p>

| Setting | What it does |
| --- | --- |
| **On connect** | **Automatic** switches from Mac speakers or the same display’s direct output. Choose **From Mac speakers only** to keep direct output, or **Manual** to switch yourself. |
| **Ultra-low latency** | Keeps the output ready while it’s selected, using more power at idle. Leave it off for smart standby, which releases the output after a short pause. |
| **Volume limit** | Caps software volume at 1–100%. Direct monitor output and other sources bypass the limit. |

**Headphones keep priority.** Automatic switching leaves headphones, Bluetooth and USB devices, other displays and unidentified outputs in place. To restore your previous output, click **Switch back to** followed by the device name. Otherwise, choose **Open Sound Settings**.

## Updates and removal

- **Check for Updates…** in the app menu contacts GitHub only when you click it. Choose **View Releases** to download and install an update yourself.
- **Uninstall Display Volume Lab…** removes the app, driver and services for everyone. Stop playback and move both sound and alerts to another device first. Confirm the action, authorize it in macOS and restart your Mac. Local presets and backups are kept.

## Development

Install Xcode, then run `./build.sh` from the repository root to build and run offline tests. No signing identity, driver installation or connected display is required.

[Contributing](../CONTRIBUTING.md) · [Setup and troubleshooting](SETUP.md) · [Performance measurements](PERFORMANCE.md) · [Report an issue](https://github.com/Anna-Komnene/DisplayVolumeLab/issues)

## License

Original material and project changes on this branch use [MIT + No Capture 1.1](../LICENSE) (`LicenseRef-MITNC-1.1`), a source-available license with exclusions. It does not meet the OSI Open Source Definition.

Derived from [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138) by boyan01. Upstream portions retain their [Apache-2.0 terms](../licenses/Apache-2.0.txt). See [NOTICE](../NOTICE) and the [original upstream text](../licenses/UPSTREAM.txt). Earlier releases retain their original terms, including [v0.5.2](https://github.com/Anna-Komnene/DisplayVolumeLab/blob/v0.5.2/LICENSE).
