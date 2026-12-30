<p align="center">
  <img src="docs/assets/banner.png" alt="Display Volume Lab · 用 Mac 音量键调节 HDMI 和 DisplayPort 显示器" width="100%">
</p>

<h3 align="center">接上外接显示器，照常用键盘调音量。</h3>

<p align="center">
  <a href="https://github.com/Anna-Komnene/DisplayVolumeLab/actions/workflows/macos.yml"><img alt="macOS 编译与离线测试" src="https://github.com/Anna-Komnene/DisplayVolumeLab/actions/workflows/macos.yml/badge.svg?branch=main"></a>
  <a href="#兼容性"><img alt="macOS 15 及以上" src="https://img.shields.io/badge/macOS-15%2B-34425D"></a>
  <a href="#兼容性"><img alt="Apple Silicon" src="https://img.shields.io/badge/Apple-Silicon-2563BB"></a>
  <a href="LICENSE"><img alt="源码可用许可 MITNC-1.1" src="https://img.shields.io/badge/License-MITNC--1.1-087D79"></a>
</p>

<p align="center">
  <a href="https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.5.3/DisplayVolumeLab-0.5.3-arm64.pkg"><b>下载 0.5.3 安装包</b></a>　·　<a href="#快速开始">快速开始</a>　·　<a href="docs/SETUP.md">安装与排障</a>　·　<a href="docs/PERFORMANCE.md">性能实测</a>　·　<a href="#开发者指南">开发者指南</a>　·　<a href="docs/README.en.md">English</a>
</p>

接上 HDMI 或 DisplayPort 后，Mac 的音量滑块变灰了？**Display Volume Lab** 会在「系统设置 → 声音」里增加一个可调节的输出。选中它后，音量键、静音键、键盘滚轮和控制中心都能调节发往显示器的声音。

显示器遥控器仍控制硬件音量。把它调到舒适的上限后，日常用键盘调节即可。接在同一屏幕上的游戏机等其他音源不受影响。

> [!TIP]
> **[下载适用于 Apple 芯片的安装包 ↗](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.5.3/DisplayVolumeLab-0.5.3-arm64.pkg)**　·　[版本说明与 SHA-256](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.5.3)<br>
> 通过 Apple 公证。双击安装，无需 Xcode 或开发者账号。请先保存工作，安装后需要手动重启 Mac。

## 兼容性

| 先检查这三项 | 当前支持范围 |
| --- | --- |
| Mac | Apple 芯片，macOS 15 或更高版本 |
| 显示器 | 在「音频 MIDI 设置」里能找到对应输出，系统识别为 HDMI 或 DisplayPort |
| 声音格式 | 48,000 Hz、双声道、单音频流、32 位浮点。暂不支持多声道和压缩码流直通 |

USB-C 转接器和扩展坞要看 macOS 实际识别出的音频类型。已用一台 Mi Monitor 做过 HDMI 实机测试，其他型号和 DisplayPort 仍需要更多用户验证。

## 快速开始

1. **下载安装包。** 打开 [0.5.3 发布页](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.5.3)，选择 `DisplayVolumeLab-0.5.3-arm64.pkg`。升级前请暂停音频并退出「显示器音量」。
2. **安装并重启。** 双击 `.pkg`，按 macOS 提示完成管理员验证。它会为这台 Mac 的所有用户安装驱动和服务。安装完成后手动重启。
3. **选择显示器。** 打开「应用程序 → 显示器音量」。只有一台兼容设备时会自动预选。第一次使用建议保留系统默认缓冲。暂停播放，用遥控器调低硬件音量，再点 **启用显示器音量**。
4. **试一下音量键。** 点 **检查音量键**，在 15 秒内按音量减小键或静音键。检查只读取系统音量，实际出声请用常用播放器确认。设置完成后可以退出应用。

<p align="center">
  <img src="docs/assets/volume-check.png" width="465" alt="显示器音量设置窗口，包含重连开关、缓冲档位、音量键检测和恢复原输出">
  <br><sub>启用后的设置窗口 · 使用模拟设备数据，图中展开了高级设置</sub>
</p>

[查看首次设置界面](docs/assets/first-run.png) · [安装失败或没有声音](docs/SETUP.md#使用与排障) · [卸载与恢复](docs/SETUP.md#卸载)

## 日常使用

<details>
<summary><b>我戴着耳机，接上显示器会抢走声音吗？</b></summary>

开启「重新接入时自动切换」后，已保存的显示器上线时会尝试切换一次，即使你正在使用耳机。想继续听耳机，可以关闭这个选项并点「仅保存」。已单独指定的提示音输出会保留。
</details>

<details>
<summary><b>拔掉线后，还会占用资源吗？</b></summary>

macOS 会选择其他声音输出。目标音频设备稳定离线后，转发和接管进程会退出。系统仍保留驱动宿主，等待下次连接。单独关闭屏幕电源时，音频设备可能仍保持在线。
</details>

<details>
<summary><b>玩游戏该选哪一档缓冲？</b></summary>

先试系统默认。需要更低延迟时可以试 128 帧，出现断音可改为 256 帧。低延迟档检测到欠载后会尝试自动回退。缓冲会影响共用设备的其他应用，音量滚轮的响应速度不靠缩小缓冲来改善。
</details>

<details>
<summary><b>怎么换回原来的输出？</b></summary>

通过应用启用、且原设备仍在线时，可点「恢复原输出」。也可以在「系统设置 → 声音」重新选择扬声器或耳机。切回直连显示器前请先调低硬件音量。
</details>

## 这次滚轮快了多少？

0.5.2 将左右声道联动到一个主音量控件。一次调节只需写入一次主音量，降到零再调回也会保留左右比例。

| 同一台 Mac 的实测中位数 | 0.5.0 | 0.5.2 |
| --- | ---: | ---: |
| 控制中心完成一次音量调节 | 77.5 ms | **17.5 ms** |
| 系统报告音量条显示，可单独配对的操作 | 90 ms | **23 ms** |

两组分别采集了 78 和 140 次滚轮操作，其中 32 和 56 次可以单独配对弹窗。以上计时不含屏幕刷新，也不代表扬声器延迟。[查看测试方法、音频延迟和 CPU 数据](docs/PERFORMANCE.md)

## 开发者指南

应用把声音交给虚拟 Core Audio 设备。驱动将双声道样本写入共享环形缓冲，独立的转发服务应用增益，再交给选定的物理输出。设置应用退出后，音频链路仍能工作。

```sh
git clone https://github.com/Anna-Komnene/DisplayVolumeLab.git
cd DisplayVolumeLab
./build.sh
```

安装完整版 Xcode 后即可编译并运行离线测试。该命令无需签名，不安装驱动，也不播放声音。[从源码安装](docs/SETUP.md#从源码安装)另需开发签名。

[架构与贡献指南](CONTRIBUTING.md) · [驱动](Sources/Driver/) · [转发服务](Sources/Relay/) · [设置应用](Sources/Settings/) · [测试](Tests/) · [反馈问题](https://github.com/Anna-Komnene/DisplayVolumeLab/issues)

## 许可与致谢

本项目基于 boyan01 的 [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138)。感谢上游提供驱动基础。

- **当前主分支**中本项目的原创内容和修改采用 [MIT + No Capture 1.1](LICENSE)（`LicenseRef-MITNC-1.1`）。这是带有使用限制的源码可用许可，不符合 OSI 的开源定义。
- **上游代码**保留 [Apache-2.0](licenses/Apache-2.0.txt) 授权。[上游随附文本](licenses/UPSTREAM.txt)和 [NOTICE](NOTICE) 说明了来源及适用范围。
- **此前发布的版本**保留各自的原许可，包括 [v0.5.2 的 Apache-2.0 授权](https://github.com/Anna-Komnene/DisplayVolumeLab/blob/v0.5.2/LICENSE)。
