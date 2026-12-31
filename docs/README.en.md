<img src="../Sources/Settings/AppIcon.png" width="96" alt="" align="right">

# Display Volume

Control your external display’s volume in macOS.

Use it if your Mac’s volume slider turns gray when you connect a display over HDMI or DisplayPort.

**[Download 0.7.0](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg)** · Apple silicon · macOS 15 or later · [简体中文](../README.md)

## Get started with 0.7.0

1. Open the installer, follow the prompts and restart your Mac.
2. Pause playback and turn down the volume using the display’s buttons or remote.
3. Open **Display Volume Lab** in Applications, choose your display and click **Enable Volume Keys**.

You can now quit the app. Adjust the volume in Control Center, in System Settings or with your keyboard.

> If you built the app from source, open **Display Volume** in step 3 and turn on **System volume control**. If another device is selected, click **Switch** or **Use Speakers…** next to your display.

## Common questions

**Does installation require administrator access?**

Yes. Everyone on this Mac shares the audio driver and display settings.

**Will connecting a display interrupt my headphones?**

The app keeps your headphones selected. Switching to the display manually plays sound through its speakers.

**How do I switch back to headphones or Mac speakers?**

Choose the device in **Control Center → Sound**. To prevent automatic switching next time, press ⌘, in the app and choose **On connect → Manual**. In the new interface, choose **When connected → Don’t switch automatically**.

**Why does the display still show the same volume?**

macOS adjusts the sound sent by your Mac. The display’s buttons or remote still control its hardware volume. Changing the volume in macOS leaves other sources, such as game consoles, untouched.

**Why can’t I find my display?**

Look in **System Settings → Sound → Output**. With a USB-C adapter or dock, your Mac must recognize the audio connection as HDMI or DisplayPort. If your Mac already controls the volume, you can use the display directly.

**How do I uninstall?**

Stop playback and move both sound and alerts to another device. In the app menu, choose **Uninstall Display Volume Lab…** (0.7.0) or **Uninstall Display Volume…** (source build). Follow the prompts and restart your Mac. Your settings and local backups are kept.

<details>
<summary>Compatibility and per-display settings</summary>

- **Audio format.** Check Audio MIDI Setup for a single 48 kHz stereo Float32 stream with up to 2,048 frames per buffer. Multichannel audio and encoded passthrough are unsupported.
- **Automatic switching.** By default the app switches only from Mac speakers or the same display’s direct output. Choose **From Mac speakers only** to keep direct display output.
- **Volume limit.** Set a limit of 1–100% in the app’s settings. Direct output and other sources bypass the limit. Turn down the display before switching back.
- **Ultra-low latency.** Keeps the output ready while selected. It uses more power when idle. Leave this off to let the app release the output after a short pause.
- **Saving.** Changes to the current display save automatically. If a save is pending, stop playback and wait for confirmation. Settings for another display save when you switch to it.

</details>

---

[Setup and troubleshooting (Chinese)](SETUP.md) · [Release notes](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.7.0) · [SHA-256](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg.sha256) · [Report an issue](https://github.com/Anna-Komnene/DisplayVolumeLab/issues) · [Performance](PERFORMANCE.md) · [Contributing](../CONTRIBUTING.md)

Based on [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138) by boyan01. Original work and changes on this branch use [MIT + No Capture 1.1](../LICENSE) (`LicenseRef-MITNC-1.1`), a source-available license with restrictions. Upstream code retains its [Apache-2.0 license](../licenses/Apache-2.0.txt). Earlier releases keep their original terms. [Notices](../NOTICE) · [Original upstream text](../licenses/UPSTREAM.txt)
