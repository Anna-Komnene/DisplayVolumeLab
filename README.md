<img src="Sources/Settings/AppIcon.png" width="96" alt="" align="right">

# Display Volume

为外接显示器添加 macOS 系统音量调节功能。

适用于通过 HDMI 或 DisplayPort 连接后，Mac 音量条变灰的显示器。

**[下载 0.7.0](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg)** · Apple 芯片 · macOS 15 或更高版本 · [English](docs/README.en.md)

## 安装与使用（0.7.0）

1. 双击安装包，按提示完成安装后重启 Mac。
2. 暂停播放，用显示器按键或遥控器调低音量。
3. 打开「应用程序」里的「显示器音量」（Display Volume Lab），选中显示器，点「启用音量键」。

启用后即可退出应用。你可以通过控制中心、系统设置或键盘调节音量。

> 如果你用的是[源码版](docs/SETUP.md#从源码构建的新版)，第 3 步请打开 **Display Volume**，开启「系统音量调节」。如果声音来自其他设备，点显示器旁的「切换」或「切换到外放…」。

## 常见问题

**安装需要管理员权限吗？**

需要。音频驱动和显示器设置由这台 Mac 的所有用户共用。

**接上显示器会中断耳机播放吗？**

应用不会自动从耳机切到显示器。手动切换后，声音会从显示器外放。

**怎么切回耳机或 Mac 扬声器？**

在「控制中心 → 声音」选回想用的设备。如果下次接上显示器也想自己选，可以[关闭自动切换](docs/SETUP.md#接上显示器时)。

**为什么显示器上的音量数字没变？**

系统音量条调的是 Mac 发出的声音。显示器本身的音量仍由机身按键或遥控器控制，接在同一台显示器上的游戏机等设备不受影响。

**找不到显示器？**

先到「系统设置 → 声音 → 输出」看看有没有这台显示器。通过 USB-C 或扩展坞连接时，能否使用取决于 Mac 识别到的设备类型。[查看排查步骤](docs/SETUP.md#使用与排障)

**怎么卸载？**

暂停播放，把声音和提示音都切到其他设备。从屏幕顶部的应用菜单选择「卸载显示器音量…」（源码版为「卸载 Display Volume…」），按提示操作后重启 Mac。[卸载与备份](docs/SETUP.md#卸载)

---

[安装与排障](docs/SETUP.md) · [版本说明](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.7.0) · [校验文件](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg.sha256) · [反馈问题](https://github.com/Anna-Komnene/DisplayVolumeLab/issues) · [性能实测](docs/PERFORMANCE.md) · [开发指南](CONTRIBUTING.md)

基于 boyan01 的 [Mac Display Volume](https://github.com/boyan01/mac-display-volume/tree/8e5156f2c182f6acf1a28ab802b57875800d3138)。本分支的原创内容和修改采用 [MIT + No Capture 1.1](LICENSE)（`LicenseRef-MITNC-1.1`，有使用限制的源码可用许可）。上游代码保留 [Apache-2.0](licenses/Apache-2.0.txt) 许可。旧版本沿用各自的许可。[致谢与声明](NOTICE) · [上游许可原文](licenses/UPSTREAM.txt)
