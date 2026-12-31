# 参与开发

[项目首页](README.md) · [English overview](docs/README.en.md) · [安装与排障](docs/SETUP.md) · [性能测量](docs/PERFORMANCE.md)

只想在 Mac 上调节显示器音量，请[下载 1.0.0 稳定版](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v1.0.0/DisplayVolume-1.0.0-arm64.pkg)。正式安装包使用 Apple Developer ID 签名，已通过 Apple 公证。[SHA-256 校验文件](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v1.0.0/DisplayVolume-1.0.0-arm64.pkg.sha256) · [校验与安装步骤](docs/SETUP.md#安装正式版)

在装有完整版 Xcode 的 Apple Silicon Mac 上运行 `./build.sh`。第一行打印临时构建目录。构建会运行 C++ 和 Swift 离线测试，生成可检查的驱动、设置应用和服务目录。无需开发签名、管理员权限或外接屏幕。

## 音频如何流动

```mermaid
flowchart LR
    A["播放器"] --> B["虚拟输出<br/>Core Audio HAL"]
    B --> C["共享环形缓冲"]
    C --> D["转发服务<br/>增益与静音"]
    D --> E["HDMI 或 DisplayPort"]
    F["macOS 系统音量"] -.-> B
    G["设置应用"] -. "通过 displayctl 保存预设" .-> D
    G -. "手动切换或撤销" .-> H["macOS 默认输出"]
    D -. "一次性授权" .-> I["当前用户的 DisplayWatch"]
    I -. "按策略自动切换" .-> H
```

实线是音频数据，虚线是控制操作。驱动向共享内存写入样本和控制值，转发服务负责物理设备的 I/O。音频回调中避免分配内存、加锁、写日志、访问磁盘和同步 IPC。与 HAL 宿主通信时，先释放状态锁，避免同步回读导致死锁。

物理设备协商的缓冲大小为 [32～2,048 帧](Sources/Shared/AudioLimits.h)。短于 32 帧的收尾数据仍会播放。回调收到超过上限的块或无效声道布局时会清零输出、记录错误并停止更新有效回调时间。控制队列负责重新检查设备。修改这些逻辑后，请运行 [OutputBufferTests](Tests/OutputBufferTests.cpp) 和 [PhaseTests](Tests/PhaseTests.cpp)。

## 从哪里读代码

| 你想修改的功能 | 代码入口 | 优先验证 |
| --- | --- | --- |
| 系统音量、静音和声道平衡 | [PureDriver.cpp](Sources/Driver/PureDriver.cpp) | [DriverTests.cpp](Tests/DriverTests.cpp) |
| 跨进程传输和队列 | [DriverBridge.h](Sources/Driver/DriverBridge.h) · [Channel.h](Sources/Shared/Channel.h) | [ChannelTests.cpp](Tests/ChannelTests.cpp) |
| 播放、时钟、欠载与缓冲恢复 | [RelayService.cpp](Sources/Relay/RelayService.cpp) · [Receiver.h](Sources/Relay/Receiver.h) · [Relay.h](Sources/Relay/Relay.h) | [StreamTests.cpp](Tests/StreamTests.cpp) · [RecoveryTests.cpp](Tests/RecoveryTests.cpp) |
| 启动音质、保活与续播 | [Timing.h](Sources/Relay/Timing.h) · [Standby.h](Sources/Relay/Standby.h) · [Relay.h](Sources/Relay/Relay.h) | [StartupTests.cpp](Tests/StartupTests.cpp) · [StandbyTests.cpp](Tests/StandbyTests.cpp) · [ResumeTests.cpp](Tests/ResumeTests.cpp) |
| 首次设置、预设编辑与切换确认 | [设置应用](Sources/Settings/) · [DisplayCtl.mm](Sources/CLI/DisplayCtl.mm) | [SetupTests.swift](Tests/SetupTests.swift) · [FlowTests.swift](Tests/FlowTests.swift) |
| 主窗口、设备设置和音量通知 | [DisplayViews.swift](Sources/Settings/DisplayViews.swift) · [VolumeObserver.swift](Sources/Settings/VolumeObserver.swift) | [RenderSetup.swift](Tests/RenderSetup.swift) · [VolumeObserverTests.swift](Tests/VolumeObserverTests.swift) |
| 应用图标 | 用 Icon Composer 打开 [AppIcon.icon](Sources/Settings/AppIcon.icon/) | 检查浅色和深色外观，同步更新旧版工具链和文档共用的 [AppIcon.png](Sources/Settings/AppIcon.png) |
| 原生音量识别与目标筛选 | [NativeVolume.h](Sources/Shared/NativeVolume.h) · [VolumeCheck.cpp](Sources/Settings/VolumeCheck.cpp) | [NativeVolumeTests.cpp](Tests/NativeVolumeTests.cpp) · [EligibilityTests.cpp](Tests/EligibilityTests.cpp) |
| 手动检查更新与卸载 | [Maintenance.swift](Sources/Settings/Maintenance.swift) · [Removal.swift](Sources/Settings/Removal.swift) · [RemovalRoute.swift](Sources/Settings/RemovalRoute.swift) | [MaintenanceTests.swift](Tests/MaintenanceTests.swift) · [RemovalRouteTests.swift](Tests/RemovalRouteTests.swift) |
| 安装、升级与移到废纸篓 | [安装脚本](Packaging/Installer/) · [InstallWatch.h](Sources/CLI/InstallWatch.h) · [DisplayWatch.cpp](Sources/CLI/DisplayWatch.cpp) | [InstallCheck.sh](Tests/InstallCheck.sh) · [InstallWatchTests.cpp](Tests/InstallWatchTests.cpp) |
| 多屏选择、音量上限与旧偏好迁移 | [Profiles.h](Sources/Shared/Profiles.h) · [Preferences.h](Sources/Shared/Preferences.h) | [ProfileTests.cpp](Tests/ProfileTests.cpp) · [PreferenceTests.cpp](Tests/PreferenceTests.cpp) |
| 自动接管、耳机保护与撤销 | [DisplayWatch.cpp](Sources/CLI/DisplayWatch.cpp) · [Routing.h](Sources/Shared/Routing.h) · [OutputRoute.swift](Sources/Settings/OutputRoute.swift) | [RoutePolicyTests.cpp](Tests/RoutePolicyTests.cpp) · [OutputRouteTests.swift](Tests/OutputRouteTests.swift) |
| 本机工具、签名和安装 | [Tools](Tools/) · [Scripts](Scripts/) · [Packaging](Packaging/) | `./Setup.command --check` 和本地 `--package-only` |

## 修改设备选择和接管逻辑

Display Volume 只接管已确认无法用系统调节音量的显示器。应用可以记住多台显示器，每次向一台转发声音。调试时请分别核对以下环节。

1. **只读检测音量支持。** 在控制线程调用 `mi::volumeSupport`。检测系统主音量、虚拟主音量、各声道和输出音量控件的可写性。只有 `fixed` 可以继续，`native` 与 `unknown` 都应跳过。只读音量、静音或平衡控件不能证明音量可调。测试用模拟属性，避免向真实设备试写音量。
2. **转发服务选择物理设备。** 先在完整设备列表里确认身份唯一，再检查音量能力与格式。当前屏幕仍可用时，插入另一台屏幕不会替换它。首选屏不可用时，只有唯一符合条件的自动候选屏幕可以接替。显示器音量、静音、声道平衡、音量上限、启动方式、缓冲和接入策略保存在本机共享预设中。
3. **前台用户切换系统输出。** 自动接管须先领取一次性授权，再按策略检查当前输出。「自动切换」仅接受已确认的内置扬声器或目标显示器的直连音频，旧预设关闭耳机保护也不能覆盖这条规则。独立设置的提示音输出保持原样。手动和自动切换共用当前用户的撤销记录，显示器切换或驱动重新连接后，旧记录随 `routeEpoch` 变化而失效。

后台服务、命令行工具和设置应用可能看到不同的 Core Audio 设备编号。设置应用启动时生成一次随机值，通过 `displayctl --window` 保持同一台显示器的选择在服务休眠后仍然有效。查询预设和写入时仍需使用服务当前的会话，并重新核对设备身份。参考 [WindowIdentity](Sources/Shared/WindowIdentity.h)、[WindowIdentityTests](Tests/WindowIdentityTests.cpp) 和 [TargetTests](Tests/TargetTests.cpp)。

仅当预设文件和旧版配置都不存在时，才视为首次使用。读取失败后，[ProfileStore](Sources/Relay/ProfileStore.h) 会阻止保存，直到重新读取成功。可用 [ProfileStoreTests](Tests/ProfileStoreTests.cpp) 验证短读、损坏、未知版本和写入失败时原文件是否保留。修改共享内存布局时，同步核对两端协议版本和升级行为。

[Tests/Legacy](Tests/Legacy/) 保存早期驱动作为三组离线测试的参考实现，测试用例覆盖缓冲、变长音频块和模拟时钟漂移。实际安装的驱动来自 [Sources/Driver](Sources/Driver/)。单独构建 Xcode 工程只会生成驱动，完整本机安装请使用 [Setup.command](Setup.command)。

## 验证与反馈

1. 运行 `./build.sh`，检查与修改相关的测试。在提交中说明复现步骤、预期结果和实际结果。
2. 修改音频链路时，分别报告设备格式、实际块长、采样窗口和欠载计数。区分内部等待、系统音量响应和扬声器实际延迟。
3. 需要排查实体设备时，按 [排障文档](docs/SETUP.md) 收集必要信息。移除设备 UID、序列号、用户名、开发者身份及个人桌面截图。
4. 请勿提交本机配置、签名产物、密钥、证书、完整系统日志或音频样本。替换文档截图时可用 [RenderSetup.swift](Tests/RenderSetup.swift) 中的虚构设备。

## 检查设置窗口

主窗口根据实际输出显示音量开关，设置窗口按显示器分别编辑。若关闭系统音量调节后仍从同一台显示器播放，主窗口会显示已打开的开关。若原输出是其他设备且可以恢复，窗口会显示该设备名与「切回」。检查音量调节和静音时，窗口通过系统通知读取状态。相关离线测试包含在 `./build.sh` 中。

在有桌面会话的 Mac 上，可用下面的命令渲染中英文、深浅色界面并检查确认框。渲染程序使用模拟数据，不启动应用入口或音频监听。

```sh
preview=$(mktemp -d)
xcrun swiftc -target arm64-apple-macosx15.0 -D SETUP_PREVIEW -parse-as-library \
  Sources/Settings/*.swift Tests/RenderSetup.swift -o "$preview/RenderSetup"
"$preview/RenderSetup" Sources/Settings/AppIcon.png "$preview/windows"
```

## 验证安装与卸载

登录任务以 `--observe-install` 参数单独运行 `DisplayWatch`。空闲时进程阻塞在 `kevent`，只等已安装的应用目录和观察程序本身发生变化。普通移动、同名替换和安装期间的变化都不应弹窗。只有原应用进入当前前台用户的本机废纸篓，才等待约 6 秒并再次检查。此时才启动卸载界面并检查声音输出。

先用 `./build.sh` 检查临时目录中的重命名、撤销、安装互斥、取消授权和失败回滚。真机验收时，分别验证移入后立即放回、弹窗出现后放回、取消授权和正在播放时重试。观察进程的 CPU 时间、唤醒次数和物理内存占用应单独测量。完整移除与重装请在专用测试机上验证，包括声音和提示音去向、保留或清除预设，以及重启后系统的设备列表。

## 构建分发包

在干净的源码副本中运行 `./build.sh`，记下第一行输出的绝对路径。以下命令的 `$build` 指这个目录。安装器只包含打包根目录中的文件，不读取已安装的驱动、显示器设置或音频样本。

- **本地演练**运行 `./Scripts/distribute.sh "$build" --rehearsal`。它用临时签名检查安装器布局、驱动加载和权限。文件名带 `REHEARSAL`，仅用于测试。持续集成只进行演练。
- **准备分发**需要同一团队的 Developer ID Application 和 Developer ID Installer 身份。运行 `./Scripts/distribute.sh "$build" --sign "$TEAM_ID"`，保存最后一行的安装包路径。工具逐一加固签名、清理归档所有者信息，并校验签名、时间戳、文件清单和许可文本。签名证书中的实名或组织名称与 Team ID 对下载者可见。
- **提交公证**时，先用 `xcrun notarytool store-credentials` 在本机钥匙串配置凭据，再运行 `./Scripts/notarize.sh "$pkg" "$profile"`。保留输出的提交编号。若等待超时，将编号作为第三个参数再次运行即可继续查询。只有 Apple 接受、包的哈希与公证记录匹配，才会附加票据。
- **发布前**检查最终文件的 `stapler validate` 和 Gatekeeper 结果，用干净设备验证安装、重启、声音输出与卸载。只发布已附票据的安装包和对应的 `.sha256`。请勿将钥匙串、签名请求或公证日志添加到仓库。

## 许可范围

请先阅读 [MITNC-1.1](LICENSE) 和 [NOTICE](NOTICE)。项目原创贡献采用 `LicenseRef-MITNC-1.1`。混合文件中源自上游的部分保留 [Apache-2.0](licenses/Apache-2.0.txt) 授权。请保留第三方版权、许可证和已有修改说明，并注明新增第三方材料的来源。
