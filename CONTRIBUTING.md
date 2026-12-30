# 参与开发

[项目首页](README.md) · [English overview](docs/README.en.md) · [安装与排障](docs/SETUP.md) · [性能测量](docs/PERFORMANCE.md)

在装有完整版 Xcode 的 Apple Silicon Mac 上运行 `./build.sh`。第一行打印临时构建目录。构建会运行 C++ 和 Swift 离线测试，生成可检查的驱动、设置应用和服务目录。无需开发签名、管理员权限或外接屏幕。

## 音频如何流动

```mermaid
flowchart LR
    A["播放器"] --> B["虚拟输出<br/>Core Audio HAL"]
    B --> C["共享环形缓冲"]
    C --> D["转发服务<br/>增益与静音"]
    D --> E["HDMI 或 DisplayPort"]
    F["系统音量键"] -.-> B
    G["设置应用"] -. "选择显示器与缓冲" .-> D
```

实线是音频数据，虚线是控制操作。驱动向共享内存写入样本和控制值，转发服务负责物理设备的 I/O。音频回调中避免分配内存、加锁、写日志、访问磁盘和同步 IPC。与 HAL 宿主通信时，先释放状态锁，避免同步回读导致死锁。

## 从哪里读代码

| 你想修改的功能 | 代码入口 | 优先验证 |
| --- | --- | --- |
| 键盘滚轮、静音和声道平衡 | [PureDriver.cpp](Sources/Driver/PureDriver.cpp) | [DriverTests.cpp](Tests/DriverTests.cpp) |
| 跨进程传输和队列 | [DriverBridge.h](Sources/Driver/DriverBridge.h) · [Channel.h](Sources/Shared/Channel.h) | [ChannelTests.cpp](Tests/ChannelTests.cpp) |
| 播放、时钟、欠载与缓冲恢复 | [RelayService.cpp](Sources/Relay/RelayService.cpp) · [Receiver.h](Sources/Relay/Receiver.h) · [Relay.h](Sources/Relay/Relay.h) | [StreamTests.cpp](Tests/StreamTests.cpp) · [RecoveryTests.cpp](Tests/RecoveryTests.cpp) |
| 首次设置与撤销输出切换 | [设置应用](Sources/Settings/) | [FlowTests.swift](Tests/FlowTests.swift) · [OutputRouteTests.swift](Tests/OutputRouteTests.swift) |
| 显示器选择、重连与偏好 | [DisplayCtl.mm](Sources/CLI/DisplayCtl.mm) · [DisplayWatch.cpp](Sources/CLI/DisplayWatch.cpp) · [ClientTarget.h](Sources/Shared/ClientTarget.h) | [PreferenceTests.cpp](Tests/PreferenceTests.cpp) · [TargetTests.cpp](Tests/TargetTests.cpp) |
| 本机工具、签名和安装 | [Tools](Tools/) · [Scripts](Scripts/) · [Packaging](Packaging/) | `./Setup.command --check` 和本地 `--package-only` |

后台服务与当前用户可能看到不同的 Core Audio 设备编号。跨进程使用已保存的设备身份进行匹配，避免把进程内编号当作持久标识。修改共享内存布局时，同步核对两端协议版本和升级行为。

[Tests/Legacy](Tests/Legacy/) 保存早期驱动作为三组离线测试的参考实现，测试用例覆盖缓冲、变长音频块和模拟时钟漂移。实际安装的驱动来自 [Sources/Driver](Sources/Driver/)。单独构建 Xcode 工程只会生成驱动，完整本机安装请使用 [Setup.command](Setup.command)。

## 验证与反馈

1. 运行 `./build.sh`，检查与修改相关的测试。在提交中说明复现步骤、预期结果和实际结果。
2. 修改音频链路时，分别报告设备格式、实际块长、采样窗口和欠载计数。区分内部等待、系统音量响应和扬声器实际延迟。
3. 需要排查实体设备时，按 [排障文档](docs/SETUP.md) 收集必要信息。移除设备 UID、序列号、用户名、开发者身份及个人桌面截图。
4. 请勿提交本机配置、签名产物、密钥、证书、完整系统日志或音频样本。替换文档截图时可用 [RenderSetup.swift](Tests/RenderSetup.swift) 中的虚构设备。

## 构建分发包

在干净的源码副本中运行 `./build.sh`，记下第一行输出的绝对路径。以下命令的 `$build` 指这个目录。安装器只包含打包根目录中的文件，不读取已安装的驱动、显示器设置或音频样本。

- **本地演练**运行 `./Scripts/distribute.sh "$build" --rehearsal`。它用临时签名检查安装器布局、驱动加载和权限。文件名带 `REHEARSAL`，仅用于测试。持续集成只进行演练。
- **准备分发**需要同一团队的 Developer ID Application 和 Developer ID Installer 身份。运行 `./Scripts/distribute.sh "$build" --sign "$TEAM_ID"`，保存最后一行的安装包路径。工具逐一加固签名、清理归档所有者信息，并校验签名、时间戳、文件清单和许可文本。签名证书中的实名或组织名称与 Team ID 对下载者可见。
- **提交公证**时，先用 `xcrun notarytool store-credentials` 在本机钥匙串配置凭据，再运行 `./Scripts/notarize.sh "$pkg" "$profile"`。保留输出的提交编号。若等待超时，将编号作为第三个参数再次运行即可继续查询。只有 Apple 接受、包的哈希与公证记录匹配，才会附加票据。
- **发布前**检查最终文件的 `stapler validate` 和 Gatekeeper 结果，用干净设备验证安装、重启、声音输出与卸载。只发布已附票据的安装包和对应的 `.sha256`。请勿将钥匙串、签名请求或公证日志添加到仓库。

## 许可范围

请先阅读 [MITNC-1.1](LICENSE) 和 [NOTICE](NOTICE)。项目原创贡献采用 `LicenseRef-MITNC-1.1`。混合文件中源自上游的部分保留 [Apache-2.0](licenses/Apache-2.0.txt) 授权。请保留第三方版权、许可证和已有修改说明，并注明新增第三方材料的来源。
