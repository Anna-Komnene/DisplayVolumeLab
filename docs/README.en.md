<div align="right">

[简体中文](../README.md) · **English**

</div>

<div align="center">

# <img src="../Sources/Settings/AppIcon.png" width="112" alt=""><br>Display Volume

[![Latest release](https://img.shields.io/github/v/release/Anna-Komnene/DisplayVolumeLab?label=&logo=github&logoColor=white&color=d65317)](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/latest)
[![macOS build status](https://img.shields.io/github/actions/workflow/status/Anna-Komnene/DisplayVolumeLab/macos.yml?branch=main&label=build)](https://github.com/Anna-Komnene/DisplayVolumeLab/actions/workflows/macos.yml)
[![Notarized by Apple](https://img.shields.io/badge/Notarized-3d4652?logo=apple&logoColor=white)](SETUP.md#安装正式版)

**Control the volume of an external display when the macOS volume slider is grayed out.**<br>
Display Volume works with displays that your Mac recognizes as HDMI or DisplayPort audio outputs.

**[Download Display Volume 1.0.0](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v1.0.0/DisplayVolume-1.0.0-arm64.pkg)**

[![Apple silicon](https://img.shields.io/badge/Apple%20Silicon-e9edf2?logo=apple&logoColor=24292f&style=flat)](SETUP.md#先确认是否适合)
[![macOS 15 or later](https://img.shields.io/badge/macOS%2015%2B-e9edf2?style=flat)](SETUP.md#先确认是否适合)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/system-volume-en-dark.png">
  <img src="assets/system-volume-en.png" width="398" alt="Display Volume showing the System volume control switch below the current display">
</picture>

</div>

## Get started

1. Pause playback and quit Display Volume if it’s running. Open the installer, approve the installation and allow Display Volume to run in the background.
2. Turn down the volume using the display’s buttons or remote.
3. Open **Display Volume** in Applications and find your display. Restart your Mac if the app asks you to.

| What you see | What to do |
| :--- | :--- |
| **System volume control** | Turn on the switch. Audio continues playing through this display. |
| **Switch / Use Speakers…** | Click the button to move audio to the display and enable system volume control. |
| **Built into macOS** | No setup needed. Choose the display in **Control Center → Sound**. |

You can now quit the app. Adjust the volume in Control Center, in System Settings or with your keyboard.

## Common questions

<details>
<summary><strong>Does installation require administrator access?</strong></summary>

Yes. Everyone on this Mac shares the audio driver and display settings.

</details>

<details>
<summary><strong>Will connecting a display interrupt my headphones?</strong></summary>

No. The app keeps your headphones selected until you choose to switch to the display.

</details>

<details>
<summary><strong>How do I switch back to headphones or Mac speakers?</strong></summary>

Choose the device in **Control Center → Sound**. To keep your current output the next time you connect a display, open **Display Volume → Settings** and choose **When connected → Don’t switch automatically**.

</details>

<details>
<summary><strong>Why does the display still show the same volume?</strong></summary>

macOS adjusts the sound sent by your Mac. The display’s buttons or remote still control its hardware volume. Other sources, such as game consoles, keep their own volume.

</details>

<details>
<summary><strong>Why can’t I find my display?</strong></summary>

Look in **System Settings → Sound → Output**. With a USB-C adapter or dock, your Mac must recognize the audio connection as HDMI or DisplayPort. Check Audio MIDI Setup for 48 kHz stereo output.

</details>

<details>
<summary><strong>How do I uninstall?</strong></summary>

Stop playback, quit Display Volume and move it from Applications to the Trash. Leave it there until the prompt appears, usually in about six seconds. Click **Remove** and approve the removal of the driver and background services for all users. Saved display settings are kept by default.

To undo the move before confirming, choose **Put Back** in the Trash. If you click **Cancel**, the app stays in the Trash and the driver and services stay installed.

If no prompt appears, put the app back, open it and choose **Display Volume → Uninstall Display Volume…**. If you already emptied the Trash, reinstall the app first. Restart your Mac if **Display Volume Lab** is still listed in Sound settings after removal.

</details>

---

<div align="center">

[Setup and troubleshooting (Chinese)](SETUP.md) · [Release notes](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v1.0.0) · [SHA-256](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v1.0.0/DisplayVolume-1.0.0-arm64.pkg.sha256) · [Report an issue](https://github.com/Anna-Komnene/DisplayVolumeLab/issues) · [Performance](PERFORMANCE.md) · [Contributing](../CONTRIBUTING.md)

<sub>Based on [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138) by boyan01. Original work and changes on this branch use [MIT + No Capture 1.1](../LICENSE) (`LicenseRef-MITNC-1.1`), a source-available license with restrictions. Upstream code retains its [Apache-2.0 license](../licenses/Apache-2.0.txt). Earlier releases keep their original terms. [Notices](../NOTICE) · [Original upstream text](../licenses/UPSTREAM.txt)</sub>

</div>
