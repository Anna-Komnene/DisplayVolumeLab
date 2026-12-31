<div align="right">

**简体中文** · [English](docs/README.en.md)

</div>

<div align="center">

# <img src="Sources/Settings/AppIcon.png" width="112" alt=""><br>Display Volume

[![最新版本](https://img.shields.io/github/v/release/Anna-Komnene/DisplayVolumeLab?label=&logo=github&logoColor=white&color=d65317)](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/latest)
[![macOS 构建状态](https://img.shields.io/github/actions/workflow/status/Anna-Komnene/DisplayVolumeLab/macos.yml?branch=main&label=build)](https://github.com/Anna-Komnene/DisplayVolumeLab/actions/workflows/macos.yml)
[![已通过 Apple 公证](https://img.shields.io/badge/Notarized-3d4652?logo=apple&logoColor=white)](docs/SETUP.md#安装正式版)

**为外接显示器添加 macOS 系统音量调节功能。**<br>
适用于通过 HDMI 或 DisplayPort 连接后，Mac 音量条变灰的显示器。

**[下载 Display Volume 1.0.0](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v1.0.0/DisplayVolume-1.0.0-arm64.pkg)**

[![Apple 芯片](https://img.shields.io/badge/Apple%20Silicon-e9edf2?logo=apple&logoColor=24292f&style=flat)](docs/SETUP.md#先确认是否适合)
[![macOS 15 或更高版本](https://img.shields.io/badge/macOS%2015%2B-e9edf2?style=flat)](docs/SETUP.md#先确认是否适合)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/system-volume-dark.png">
  <img src="docs/assets/system-volume.png" width="398" alt="Display Volume 主窗口中，当前输出的显示器下方有系统音量调节开关">
</picture>

</div>

## 安装与使用

1. 暂停播放，退出正在运行的 Display Volume。双击安装包，按提示授权安装，允许应用在后台运行。
2. 用显示器按键或遥控器调低音量。
3. 在「应用程序」里打开 **Display Volume**，找到要用的显示器。若应用提示重启，请先重启 Mac。

| 窗口里显示 | 怎么做 |
| :--- | :--- |
| **系统音量调节** | 打开开关，声音仍从这台显示器播放。 |
| **切换 / 切换到外放…** | 点击按钮，把声音从当前设备切到这台显示器，同时开启系统音量调节。 |
| **macOS 已支持** | 无需设置，直接在「控制中心 → 声音」选择这台显示器。 |

设置好就可以退出应用。之后可用控制中心、系统设置或键盘调节音量。

## 常见问题

<details>
<summary><strong>安装需要管理员权限吗？</strong></summary>

需要。这台 Mac 上的所有用户共用音频驱动和显示器设置。

</details>

<details>
<summary><strong>接上显示器会中断耳机播放吗？</strong></summary>

不会。应用会保留耳机输出，只有你手动切换才会从显示器外放。

</details>

<details>
<summary><strong>怎么切回耳机或 Mac 扬声器？</strong></summary>

在「控制中心 → 声音」里选回原来的设备。如果希望下次接上显示器时也由自己选择，可以[关闭自动切换](docs/SETUP.md#接上显示器时)。

</details>

<details>
<summary><strong>为什么显示器上的音量数字没变？</strong></summary>

系统音量条调节的是 Mac 发出的声音。显示器本身的音量仍由机身按键或遥控器控制，接在同一台显示器上的游戏机等设备不受影响。

</details>

<details>
<summary><strong>找不到显示器？</strong></summary>

先到「系统设置 → 声音 → 输出」看看有没有这台显示器。通过 USB-C 或扩展坞连接时，能否使用取决于 Mac 识别到的音频设备类型。[查看排查步骤](docs/SETUP.md#使用与排障)

</details>

<details>
<summary><strong>怎么卸载？</strong></summary>

暂停播放并退出应用。把「应用程序」里的 **Display Volume** 拖进废纸篓，先别清空。约 6 秒后，点「移除」并按提示授权，卸载驱动和后台服务。默认保留显示器设置。

没看到提示？把应用放回并打开，从 **Display Volume** 菜单选择 **卸载 Display Volume…**。[查看卸载说明](docs/SETUP.md#卸载)

</details>

---

<div align="center">

[安装与排障](docs/SETUP.md) · [版本说明](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v1.0.0) · [校验文件](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v1.0.0/DisplayVolume-1.0.0-arm64.pkg.sha256) · [反馈问题](https://github.com/Anna-Komnene/DisplayVolumeLab/issues) · [性能实测](docs/PERFORMANCE.md) · [开发指南](CONTRIBUTING.md)

<sub>基于 boyan01 的 [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138)。本分支的原创内容和修改采用 [MIT + No Capture 1.1](LICENSE)（`LicenseRef-MITNC-1.1`，有使用限制的源码可用许可）。上游代码保留 [Apache-2.0](licenses/Apache-2.0.txt) 许可。旧版本沿用各自的许可。[致谢与声明](NOTICE) · [上游许可原文](licenses/UPSTREAM.txt)</sub>

</div>
