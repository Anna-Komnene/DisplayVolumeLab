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
  <a href="https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg"><b>下载 0.7.0 正式版 · Apple 芯片</b></a>　·　<a href="https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.7.0">版本说明</a>　·　<a href="https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg.sha256">SHA-256</a>　·　<a href="docs/README.en.md">English</a>
  <br><sub>macOS 15 或更高版本　·　Developer ID 签名　·　已通过 Apple 公证</sub>
</p>

连接 HDMI 或 DisplayPort 后，Mac 的音量滑块变灰了？**Display Volume Lab** 会为这台显示器添加可调节的音频输出。启用一次，就能用音量键、静音键、键盘滚轮或控制中心调节 Mac 发出的声音。遥控器仍控制显示器的硬件音量。

**系统已经能调节音量？** 直接使用 macOS 即可。0.7.0 会跳过这类显示器。无法确认设备能力时，应用也会保留当前输出。

## 快速开始

1. **安装并重启。** 暂停播放，退出旧版设置应用。双击 [0.7.0 安装包](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg)，按 macOS 提示完成管理员验证，然后手动重启 Mac。驱动和服务供整台 Mac 使用。升级会保留已有预设。
2. **点「启用音量键」。** 打开「应用程序 → 显示器音量」。只有一台可用显示器时会自动选中，多台时点名称选择。首次切换前请先用遥控器调低显示器音量。
3. **按音量减小键。** 用熟悉的播放器确认声音来自显示器。也可以点右上角齿轮 →「检查音量键」，在 15 秒内按音量键，检查系统读数。完成后就可以关闭设置窗口。

<p align="center">
  <img src="docs/assets/first-run.png" width="350" alt="首次打开，点击启用音量键">
  <img src="docs/assets/volume-check.png" width="350" alt="已启用，可一键切回 Mac 扬声器">
  <br><sub>首次启用与日常使用 · 图中为模拟设备</sub>
</p>

[安装与排障](docs/SETUP.md) · [检查更新](docs/SETUP.md#升级与安装位置) · [卸载与备份](docs/SETUP.md#卸载) · [性能实测](docs/PERFORMANCE.md) · [开发者指南](#开发者指南)

## 兼容性

| 项目 | 要求 |
| --- | --- |
| Mac | Apple 芯片，macOS 15 或更高版本 |
| 显示器 | 系统识别为 HDMI 或 DisplayPort，且输出音量固定 |
| 声音格式 | 48,000 Hz、双声道、单音频流、32 位浮点，块长不超过 2,048 帧 |

USB-C 转接器和扩展坞取决于 Mac 实际识别出的音频类型。暂不支持多声道和压缩码流直通。0.7.0 已在一台 Mi Monitor 上通过 HDMI 实测。其他型号与 DisplayPort 仍需更多实机验证。

## 接上屏幕时，声音去哪里？

点右上角齿轮（⌘,），为每台显示器选择「接入时」的行为。

| 选项 | 重连时的行为 |
| --- | --- |
| **自动启用（默认）** | 仅当声音从 Mac 内置扬声器或这台显示器的直连输出播放时，尝试自动切换 |
| **仅从 Mac 扬声器切换** | 只有当前输出为 Mac 内置扬声器时才尝试切换 |
| **手动启用** | 保留当前系统输出，等待你主动切换 |

**自动切换始终保护耳机。** 蓝牙、USB 设备、其他显示器和无法识别的输出也会保留。主动点「切换到」仍会把声音送到目标显示器，请先调低硬件音量。

## 日常使用

<details>
<summary><b>怎么切回耳机或扬声器？</b></summary>

原设备仍可用且恢复记录有效时，点主窗口的「切回」按钮。也可以点「打开声音设置」或到「系统设置 → 声音」选其他输出。若希望下次接屏时保持原样，把「接入时」改为「手动启用」。
</details>

<details>
<summary><b>怎么给两台显示器设不同的音量上限？</b></summary>

点显示器名称选择目标，再点右上角齿轮调整「音量上限」（1%～100%）。当前目标的更改会自动保存。正在播放时请先停播，等窗口确认保存后再退出。新目标在启用时保存。每次只向一台显示器转发，使用中换屏要再次确认。

上限只约束经由 Display Volume Lab 输出的声音。切回直连显示器前请调低硬件音量，游戏机等其他音源不受软件上限约束。[多屏选择规则](docs/SETUP.md#多台显示器)
</details>

<details>
<summary><b>短暂停播后怎样更快接着听？</b></summary>

默认启用智能保活，暂停后按使用情况保持就绪约 0.8～15 秒，随后释放输出。游戏或间隔较长的提示音可以试试齿轮里的「超低延迟」。它会在虚拟设备作为默认输出时持续预热，增加待机功耗。[查看设置示例](docs/assets/startup.png)

HDMI 完全休眠后，首次播放可能仍需等待显示器唤醒。如果播放器持续输出静音，保活计时会推迟到它真正停止使用设备时开始。
</details>

<details>
<summary><b>怎么检查更新或卸载？</b></summary>

0.7.0 只在你点应用菜单里的「检查更新…」时联系 GitHub。找到新版后可点「打开发布页」手动下载安装。

卸载前请停播，把声音和提示音都切换到其他输出，再从应用菜单选择「卸载显示器音量…」，按系统提示授权。卸载会保留本机配置和组件备份，完成后请手动重启 Mac。[卸载步骤](docs/SETUP.md#卸载)
</details>

## 0.7.0 实测

在一台 Apple 芯片 Mac 和 Mi Monitor 上，通过 HDMI 观察已有音频流。写入与输出均为 128 帧。下列结果只代表这次测试。

| 观察项目 | 结果 |
| --- | --- |
| 软件内部等待 | 三个完整采样窗口的 P95 为 1.74、2.87、2.20 毫秒 |
| 驱动与转发服务合计 CPU | 30 秒窗口占单核 1.13%，另一次 14 秒窗口占 0.71% |
| 本次稳定性 | 累计写入约 198 秒音频帧，未记录欠载或硬丢帧 |

内部等待只涵盖从虚拟设备写入到转发回调取走样本的时间。首次 HDMI 启动到首次回调约 131 毫秒。扬声器实际出声时间还受播放器、系统调度和显示器影响。[测试方法、适用边界和历史对照](docs/PERFORMANCE.md)

## 开发者指南

应用把声音交给虚拟 Core Audio 设备。驱动将双声道样本写入共享环形缓冲，独立的转发服务应用增益，再交给选定的物理输出。设置应用退出后，音频链路仍能工作。

```sh
git clone https://github.com/Anna-Komnene/DisplayVolumeLab.git
cd DisplayVolumeLab
./build.sh
```

需要完整版 Xcode。上述命令构建默认分支并运行离线测试，无需签名，不安装驱动，也不播放声音。要复现当前稳定版，构建前先运行 `git switch --detach v0.7.0`。[从源码安装](docs/SETUP.md#从源码安装)另需开发签名。

[架构与贡献指南](CONTRIBUTING.md) · [驱动](Sources/Driver/) · [转发服务](Sources/Relay/) · [设置应用](Sources/Settings/) · [测试](Tests/) · [反馈问题](https://github.com/Anna-Komnene/DisplayVolumeLab/issues)

## 许可与致谢

本项目基于 boyan01 的 [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138)。感谢上游提供驱动基础。

- **当前主分支**中本项目的原创内容和修改采用 [MIT + No Capture 1.1](LICENSE)（`LicenseRef-MITNC-1.1`）。这是带有使用限制的源码可用许可，不符合 OSI 的开源定义。
- **上游代码**保留 [Apache-2.0](licenses/Apache-2.0.txt) 授权。[上游随附文本](licenses/UPSTREAM.txt)和 [NOTICE](NOTICE) 说明了来源及适用范围。
- **此前发布的版本**保留各自的原许可，包括 [v0.5.2 的 Apache-2.0 授权](https://github.com/Anna-Komnene/DisplayVolumeLab/blob/v0.5.2/LICENSE)。
