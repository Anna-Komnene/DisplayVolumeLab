# 参与开发

在 Apple Silicon Mac 上安装 Xcode 后运行 `./build.sh`。构建和离线测试不需要管理员权限、开发签名或外接屏幕。界面与接管测试使用模拟设备。实际安装流程见 [安装说明](docs/SETUP.md)。

## 项目入口

- `Settings.swift`、`SetupPlan.swift` 和 `OutputRoute.swift` 管理首次配置、按键检查和恢复原输出。模拟流程在 `Tests/` 下。
- `DisplayCtl.mm` 查询设备并向转发进程提交偏好。`Preferences.h` 负责兼容旧格式与目标匹配。`ClientTarget.h` 在接管和诊断进程内匹配显示器，避免把服务内的设备编号直接用于另一个进程。
- `PureDriver.cpp` 是实际构建的音频驱动。`DriverBridge.h` 与 `Channel.h` 负责生命周期和共享队列。旧的 `MacDisplayVolumeAudioDriver.cpp` 只用于离线回归。
- `RelayService.cpp` 负责物理输出、时钟和缓冲恢复。`Receiver.h` 与 `Relay.h` 在输出回调处理样本。`DisplayWatch.cpp` 在用户会话按需处理重连。
- `Tools/MakeIcon.swift` 用绘图代码生成图标。`Tests/RenderSetup.swift` 用虚构设备绘制文档预览。

## 测试和反馈

提交修复时请附复现步骤和适用测试。音频回调避免内存分配、加锁、磁盘访问、日志和同步 IPC。改动共享结构时请同步检查两端版本标记。

反馈兼容性问题时可以提供 macOS 版本、传输类型、音频格式、缓冲档位和症状。请去掉设备 UID、序列号、用户名、证书和音频内容。不要提交 `TargetConfig.local.h`、State、签名产物、完整系统日志或个人桌面截图。
