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
  <a href="https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.6.2/DisplayVolumeLab-0.6.2-arm64.pkg"><b>下载 0.6.2 安装包</b></a>　·　<a href="#快速开始">快速开始</a>　·　<a href="docs/SETUP.md">安装与排障</a>　·　<a href="docs/PERFORMANCE.md">性能实测</a>　·　<a href="#开发者指南">开发者指南</a>　·　<a href="docs/README.en.md">English</a>
</p>

接上 HDMI 或 DisplayPort 后，Mac 的音量滑块变灰了？**Display Volume Lab** 会在「系统设置 → 声音」里增加一个可调节的输出。用键盘音量键、静音键、滚轮或控制中心就能调节 Mac 发给显示器的声音。遥控器仍控制显示器本身的音量。

> [!NOTE]
> **公开下载的是 [0.6.2 安装包](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.6.2/DisplayVolumeLab-0.6.2-arm64.pkg)**，无需 Xcode 或开发者账号。[版本说明与 SHA-256](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.6.2)<br>
> **0.7.0 是本地开发版，尚未发布。** 下方新界面和操作说明对应 0.7.0。[从源码安装](docs/SETUP.md#从源码安装)需要 Xcode 和本机开发签名。

## 兼容性

| 先检查这三项 | 支持范围 |
| --- | --- |
| Mac | Apple 芯片，macOS 15 或更高版本 |
| 显示器 | 在「音频 MIDI 设置」里能找到对应输出，系统识别为 HDMI 或 DisplayPort |
| 声音格式 | 48,000 Hz、双声道、单音频流、32 位浮点，块长不超过 2,048 帧 |

0.7.0 只为确认无法用系统调节音量的显示器启用软件音量。**如果 macOS 已支持音量键，直接在声音设置里选显示器即可。** 设备信息不完整时，应用会等待重新检测。

USB-C 转接器和扩展坞能否使用取决于 Mac 识别出的音频类型。暂不支持多声道和压缩码流直通。0.6.2 已在一台 Mi Monitor 上通过 HDMI 实测，其他型号和 DisplayPort 仍需要更多验证。

## 快速开始

**安装公开版 0.6.2**　暂停播放、退出旧版设置应用，双击下载的 `.pkg`，按 macOS 提示授权。驱动和服务供整台 Mac 的用户共用。保存工作并手动重启，再打开「应用程序 → 显示器音量」。用遥控器调低音量，选中目标显示器，点「启用显示器音量」。想先保留当前输出，可点「仅保存」。[完整安装步骤](docs/SETUP.md#安装正式版)

### 0.7.0 本地版一键启用

1. **确认显示器。** 完整安装并重启后，打开「显示器音量」。首次使用时，若只有一台兼容屏幕，应用会自动选中它。多台可选时，点显示器名称选择。
2. **点「启用音量键」。** 先暂停播放，用遥控器调低显示器音量。应用会保存设置并切换到 Display Volume Lab。正在用耳机时，按钮会写明要切换到哪台显示器。想继续用耳机就保留当前输出。
3. **试一下音量键。** 点右上角齿轮 →「检查音量键」，在约 15 秒内按音量减小键或静音键。检查只读取音量变化。取消静音后用常用播放器确认出声，随后可以退出应用。

<p align="center">
  <img src="docs/assets/first-run.png" width="350" alt="首次启用显示器音量键">
  <img src="docs/assets/volume-check.png" width="350" alt="已启用音量键，可切回 Mac 扬声器">
  <br><sub>0.7.0 本地版 · 启用前与启用后，图中为模拟设备</sub>
</p>

[安装失败或没有声音](docs/SETUP.md#使用与排障) · [更新与升级](docs/SETUP.md#升级与安装位置) · [卸载与备份](docs/SETUP.md#卸载)

## 接上屏幕时，声音去哪里？

在 0.7.0 中点右上角齿轮（⌘,），为每台显示器选择「接入时」的行为。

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

历史测试中，同一台 Mi Monitor 暂停 3 秒后，首次软件转发时间从 0.6.1 的 138 毫秒缩短到 0.6.2 的 21 毫秒。这里没有测量扬声器实际出声时间。[实测方法与限制](docs/PERFORMANCE.md)
</details>

<details>
<summary><b>怎么检查更新或卸载？</b></summary>

0.7.0 只在你点应用菜单里的「检查更新…」时联系 GitHub。找到新版后可点「打开发布页」手动下载安装。

卸载前请停播，把声音和提示音都切换到其他输出，再从应用菜单选择「卸载显示器音量…」，按系统提示授权。卸载会保留本机配置和组件备份，完成后请手动重启 Mac。[卸载步骤](docs/SETUP.md#卸载)
</details>

## 历史实测 · 音量滚轮响应

0.5.2 将左右声道联动到一个主音量控件。一次调节只需写入一次主音量，降到零再调回也会保留左右比例。

| 同一台 Mac 的实测中位数 | 0.5.0 | 0.5.2 |
| --- | ---: | ---: |
| 控制中心完成一次音量调节 | 77.5 ms | **17.5 ms** |
| 系统报告音量条显示，可单独配对的操作 | 90 ms | **23 ms** |

这是 0.5.0 和 0.5.2 的历史对比。两组分别采集了 78 和 140 次滚轮操作，其中 32 和 56 次可以单独配对弹窗。以上计时不含屏幕刷新，也不代表扬声器延迟。[查看测试方法、音频延迟和 CPU 数据](docs/PERFORMANCE.md)

## 开发者指南

应用把声音交给虚拟 Core Audio 设备。驱动将双声道样本写入共享环形缓冲，独立的转发服务应用增益，再交给选定的物理输出。设置应用退出后，音频链路仍能工作。

```sh
git clone https://github.com/Anna-Komnene/DisplayVolumeLab.git
cd DisplayVolumeLab
./build.sh
```

上述命令构建 GitHub 上的默认分支。手头已有 0.7.0 本地源码时，直接在该目录运行 `./build.sh`。需要完整版 Xcode，离线测试无需签名，不安装驱动，也不播放声音。[从源码安装](docs/SETUP.md#从源码安装)另需开发签名。

[架构与贡献指南](CONTRIBUTING.md) · [驱动](Sources/Driver/) · [转发服务](Sources/Relay/) · [设置应用](Sources/Settings/) · [测试](Tests/) · [反馈问题](https://github.com/Anna-Komnene/DisplayVolumeLab/issues)

## 许可与致谢

本项目基于 boyan01 的 [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138)。感谢上游提供驱动基础。

- **当前主分支**中本项目的原创内容和修改采用 [MIT + No Capture 1.1](LICENSE)（`LicenseRef-MITNC-1.1`）。这是带有使用限制的源码可用许可，不符合 OSI 的开源定义。
- **上游代码**保留 [Apache-2.0](licenses/Apache-2.0.txt) 授权。[上游随附文本](licenses/UPSTREAM.txt)和 [NOTICE](NOTICE) 说明了来源及适用范围。
- **此前发布的版本**保留各自的原许可，包括 [v0.5.2 的 Apache-2.0 授权](https://github.com/Anna-Komnene/DisplayVolumeLab/blob/v0.5.2/LICENSE)。
