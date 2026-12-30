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

接上 HDMI 或 DisplayPort 后，Mac 的音量滑块变灰了？**Display Volume Lab** 会在「系统设置 → 声音」里增加一个可调节的输出。选中它后，音量键、静音键、键盘滚轮和控制中心都能调节发往显示器的声音。

**0.6.2 让短暂停顿后的声音更快接上。** 默认开启智能保活，暂停后短时间内继续播放，通常可以省去重新唤醒 HDMI 的等待。每台屏幕都能单独记住启动方式、音量、静音和音量上限。

> [!TIP]
> **[下载适用于 Apple 芯片的安装包 ↗](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.6.2/DisplayVolumeLab-0.6.2-arm64.pkg)**　·　[版本说明与 SHA-256](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.6.2)<br>
> 双击安装，无需 Xcode 或开发者账号。请先保存工作，安装后需要手动重启 Mac。

## 兼容性

| 先检查这三项 | 当前支持范围 |
| --- | --- |
| Mac | Apple 芯片，macOS 15 或更高版本 |
| 显示器 | 在「音频 MIDI 设置」里能找到对应输出，系统识别为 HDMI 或 DisplayPort |
| 声音格式 | 48,000 Hz、双声道、单音频流、32 位浮点。暂不支持多声道和压缩码流直通 |

USB-C 转接器和扩展坞要看 macOS 实际识别出的音频类型。0.6.2 已在一台 Mi Monitor 上实测 HDMI。其他型号和 DisplayPort 仍需要更多用户验证。

## 快速开始

1. **下载安装包。** 打开 [0.6.2 发布页](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.6.2)，选择 `DisplayVolumeLab-0.6.2-arm64.pkg`。升级前请暂停音频并退出「显示器音量」。
2. **安装并重启。** 双击 `.pkg`，按 macOS 提示完成管理员验证。它会为这台 Mac 的所有用户安装驱动和服务。安装完成后手动重启。
3. **选择显示器。** 在「应用程序」打开「显示器音量」，确认目标显示器。首次使用建议保留默认设置。暂停播放，用遥控器调低硬件音量，再点 **启用显示器音量**。想继续用耳机就点 **仅保存**。
4. **试一下音量键。** 启用后点 **检查音量键**，在 15 秒内按音量减小键或静音键。检查只读取系统音量，实际出声请用常用播放器确认。设置完成后可以退出应用。

<p align="center">
  <img src="docs/assets/volume-check.png" width="510" alt="设置窗口显示记忆音量 45%、上限 80%、接入即切、耳机保护和音量键检查">
  <br><sub>启用后的设置窗口 · 图中为模拟设备数据</sub>
</p>

[查看首次设置界面](docs/assets/first-run.png) · [安装失败或没有声音](docs/SETUP.md#使用与排障) · [卸载与恢复](docs/SETUP.md#卸载)

## 暂停后，多久能接着听？

在「高级设置 → 启动方式」中选择，停播后按 **⌘S** 保存。两种模式都保留原来的缓冲偏好。

| 启动方式 | 适合的场景 | 停播后 |
| --- | --- | --- |
| **智能保活（默认）** | 日常视频、音乐和通话 | 按使用情况保持就绪约 0.8～15 秒，之后释放输出 |
| **超低延迟** | 游戏、间隔较长的短音效 | 虚拟设备为默认输出时持续预热，会增加待机功耗 |

在一台 Mi Monitor 上，暂停 3 秒后首次转发从 0.6.1 的 138 毫秒缩短到 21 毫秒。完全释放 HDMI 后，首次播放仍可能等待超过 200 毫秒。这里测的是软件转发，扬声器实际出声还需要时间。[查看设置示例](docs/assets/startup.png) · [实测方法与限制](docs/PERFORMANCE.md)

## 接上屏幕时，声音去哪里？

在「接管策略」里为每台显示器单独选择。修改后按 **⌘S** 保存，当前系统输出保持不变。

| 接管策略 | 重新接入时的行为 |
| --- | --- |
| 手动 | 保持当前输出，等你主动切换 |
| 接入即切（默认） | 尝试自动切换。默认开启「耳机保护」，保留耳机、蓝牙和 USB 等外接输出 |
| 仅内置扬声器 | 只有当前正在用 Mac 内置扬声器时才尝试切换 |

**耳机保护**只影响「接入即切」。主动点「启用显示器音量」或「保存并切换输出」仍会切换到显示器。想避免突然外放，请在切换前暂停播放。

## 日常使用

<details>
<summary><b>怎么给两台显示器设不同的音量上限？</b></summary>

在「目标显示器」里逐台选择，调整「音量上限」后分别保存。范围为 1% 到 100%。一次只转发到一台显示器。正在使用虚拟输出时，换屏会改变声音去向，此时 ⌘S 停用，需点「更换显示器…」确认。

上限只约束经由 Display Volume Lab 输出的声音。遥控器仍控制硬件音量，游戏机等其他音源不受影响。[多屏选择规则](docs/SETUP.md#多台显示器)
</details>

<details>
<summary><b>拔掉线后，还会占用资源吗？</b></summary>

如果没有其他可接管的显示器，macOS 会选择其他声音输出。目标音频设备稳定离线后，转发和接管进程会退出。系统仍保留驱动宿主，等待下次连接。单独关闭屏幕电源时，音频设备可能仍保持在线。
</details>

<details>
<summary><b>玩游戏该选哪一档缓冲？</b></summary>

先试系统默认。需要更低延迟时可以展开「高级设置」试 128 帧，出现断音可改为 256 帧。低延迟档检测到欠载后会尝试自动回退。缓冲会影响共用设备的其他应用，音量滚轮的响应速度不靠缩小缓冲来改善。
</details>

<details>
<summary><b>怎么换回原来的输出？</b></summary>

手动或自动切换后，若有有效的恢复记录且原设备仍在线，可点「恢复原输出」。也可以在「系统设置 → 声音」重新选择扬声器或耳机。切回直连显示器前请先调低硬件音量。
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

安装完整版 Xcode 后即可编译并运行离线测试。该命令无需签名，不安装驱动，也不播放声音。[从源码安装](docs/SETUP.md#从源码安装)另需开发签名。

[架构与贡献指南](CONTRIBUTING.md) · [驱动](Sources/Driver/) · [转发服务](Sources/Relay/) · [设置应用](Sources/Settings/) · [测试](Tests/) · [反馈问题](https://github.com/Anna-Komnene/DisplayVolumeLab/issues)

## 许可与致谢

本项目基于 boyan01 的 [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138)。感谢上游提供驱动基础。

- **当前主分支**中本项目的原创内容和修改采用 [MIT + No Capture 1.1](LICENSE)（`LicenseRef-MITNC-1.1`）。这是带有使用限制的源码可用许可，不符合 OSI 的开源定义。
- **上游代码**保留 [Apache-2.0](licenses/Apache-2.0.txt) 授权。[上游随附文本](licenses/UPSTREAM.txt)和 [NOTICE](NOTICE) 说明了来源及适用范围。
- **此前发布的版本**保留各自的原许可，包括 [v0.5.2 的 Apache-2.0 授权](https://github.com/Anna-Komnene/DisplayVolumeLab/blob/v0.5.2/LICENSE)。
