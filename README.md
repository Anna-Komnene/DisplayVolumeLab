<p align="center"><img alt="" src="docs/icon.png" width="94"></p>
<h1 align="center">Display Volume Lab</h1>

<p align="center">用 Mac 的音量键调节 HDMI 和 DisplayPort 显示器的声音。</p>
<p align="center"><a href="#首次使用">首次使用</a> · <a href="docs/SETUP.md">构建与排障</a> · <a href="docs/PERFORMANCE.md">性能实测</a> · <a href="#english">English</a></p>

连接外接显示器后，如果音量滑块变灰，可以把 **Display Volume Lab** 设为声音输出。它调节 Mac 发出的音频，再把声音送到你选择的显示器。显示器遥控器仍控制硬件音量上限，其他输入源不受影响。

**0.5.2 预览版**　当前提供源码。安装需要 Apple 芯片、macOS 15 或更新版本、完整版 Xcode 和本机可用的 Apple Development 签名。没有公证过的通用安装包。只想看界面可以直接查看下方预览，无需安装。

**0.5.2 的变化**　新增主音量控件，滚轮和音量键可以一次更新两个声道。保留独立的左右声道调节，音量降到零再升高时恢复原来的左右比例。[验证方法与实测](docs/PERFORMANCE.md)

## 首次使用

1. 确认「音频 MIDI 设置」能看到显示器，支持 48,000 Hz 双声道。下载并解压[源码](https://github.com/Anna-Komnene/DisplayVolumeLab/archive/refs/heads/main.zip)。
2. 阅读 [安装范围与要求](docs/SETUP.md)，在项目目录运行 `./Setup.command`。脚本先检查环境，再测试、签名、打包并打开系统安装器。安装完成后请保存工作，重启 Mac。
3. 在「应用程序」打开「显示器音量」。只有一台兼容设备时会自动预选，多台时请手动选择。初次使用可以保留系统默认缓冲。
4. 先用遥控器调低显示器音量，再点 **启用显示器音量**。如需继续用耳机，请选 **仅保存**。也可以关闭「重新接入时自动切换」。
5. 点 **检查音量键**，在 15 秒内按音量减小键或静音键。检测只读系统音量变化。用常用播放器确认出声后即可退出设置应用。

<p align="center">
<img width="520" alt="首次使用界面，选择兼容显示器、设置重连行为并启用" src="docs/first-run.png">
</p>

<details>
<summary>查看启用后的音量检查与恢复原输出</summary>

<p align="center"><img width="520" alt="已启用界面，含音量检查、缓冲档位与恢复原输出" src="docs/volume-check.png"></p>

界面预览由应用代码和虚构的显示器数据生成。通过设置窗口切换后，如果原设备仍可用，可点「恢复原输出」。切换前请核对设备音量。若从系统设置或自动接管流程切换，可直接到「系统设置 → 声音」选回原设备。
</details>

## 日常使用

- **接入**　开启自动切换后，已保存的屏幕上线时会尝试切换一次，即使当前正在使用耳机。独立指定的提示音输出保留。也可在连接期间手动改选设备。
- **断开**　系统选择替代输出。物理设备离线稳定后，转发服务退出，系统驱动宿主保留少量内存等待接入。只关闭显示器电源时，HDMI 音频设备有可能仍在线。
- **延迟**　高级设置提供系统默认、256 帧和 128 帧。低延迟档欠载时会尝试回退到 256 帧。自定义缓冲可能影响共用输出设备的应用。
- **适配范围**　支持系统枚举为 HDMI 或 DisplayPort 的单流、双声道 Float32 输出。其他采样率、多声道和码流直通不在此版本支持范围内。实际只在一台 HDMI 显示器上完成过物理拔插测试。

## 开发与验证

```sh
./build.sh                 # 编译并运行离线测试，不安装驱动
./Setup.command --check    # 检查本机构建环境
```

[构建、验证、排障与卸载](docs/SETUP.md) · [性能实测和下一步](docs/PERFORMANCE.md) · [贡献指南](CONTRIBUTING.md)

## English

Display Volume Lab adds software volume and mute controls to a compatible HDMI or DisplayPort audio output. It routes 48 kHz stereo audio through a virtual Core Audio device. Hardware volume stays independent. The settings UI is in Simplified Chinese.

This developer preview targets Apple Silicon and macOS 15+. Run `./build.sh` with Xcode for offline tests, without installing anything. Local installation requires an Apple Development identity. Run `./Setup.command`, review the system installer and restart the Mac. Open the settings app, select a display and click **启用显示器音量** to switch to it. **仅保存** saves without switching. Turn off **重新接入时自动切换** to keep the current output on reconnection. The project does not ship notarized binaries.

## License

[Apache-2.0](LICENSE)。本项目基于 boyan01 的 [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138) 独立开发。上游随附文本保存在 [licenses/UPSTREAM.txt](licenses/UPSTREAM.txt)，修改记录及来源见 [NOTICE](NOTICE)。本项目与上游、Apple 或显示器厂商无隶属关系。
