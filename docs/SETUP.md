<img src="assets/icon.png" alt="" width="78" align="right">

# 安装与排障

[返回首页](../README.md) · [English](README.en.md) · [开发指南](../CONTRIBUTING.md)

## 先确认是否适合

安装会修改所有用户共用的音频驱动和转发服务。每个图形登录会话有一个按需接管工具，只有前台用户可以提交设置，显示器目标与缓冲设置在本机共用。

- 需要 Apple Silicon 和 macOS 15 或更新版本。普通用户下载安装包即可。
- 需要 Core Audio 报告为 HDMI 或 DisplayPort 的输出，单流、48 kHz、双声道 Float32，块长最多 2048 帧。USB-C 转接器取决于系统枚举结果。
- 切换之前先暂停音频，使用遥控器把显示器音量调到舒适上限。音量键只影响经由虚拟输出发送的声音。

## 安装正式版

1. 从 [GitHub Releases](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.5.3) 下载 [DisplayVolumeLab-0.5.3-arm64.pkg](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.5.3/DisplayVolumeLab-0.5.3-arm64.pkg)。只需下载这个文件。安装器有简体中文和英文引导，设置窗口使用简体中文。
2. 升级前请记录当前输出，退出设置应用并暂停播放。双击安装包，按系统提示进行管理员验证。升级会替换同路径的组件，可能短暂中断声音。
3. 完成后保存工作，手动重启 Mac。连接显示器，打开「应用程序 → 显示器音量」，按[首次打开](#首次打开)完成设置。

已下载的安装包可在安装器右上角查看签名。也可以对照发布页的 SHA-256，在下载目录中运行 `shasum -a 256 DisplayVolumeLab-0.5.3-arm64.pkg`。如果签名或校验和不符，请停止安装并重新从发布页下载。无需关闭系统安全保护。

## 从源码安装

使用完整版 Xcode，完成首次启动设置。运行 `./Setup.command --check` 检查本机开发签名。若有多个身份，请在本机用 `DVL_IDENTITY` 指定拟使用的 Apple Development 身份。切勿在反馈中粘贴身份信息。

在源码目录中运行 `./Setup.command`。它使用临时目录完成离线测试、图标生成、Xcode 构建、签名和驱动加载探针，通过后才打开 macOS 安装器。脚本以普通用户身份运行，管理员验证在安装器中完成。若只需要本机的安装包，可使用 `./Setup.command --package-only`。请保留系统安全保护，遇到阻止时不要关闭 Gatekeeper 或系统完整性保护。

## 升级与安装位置

重启后 Core Audio 才能载入与转发服务匹配的驱动。0.5.3 沿用 0.5.2 的偏好格式，能读取 0.5.0 和 0.5.1 的偏好。请成套更新驱动、服务和应用，避免混用版本。使用新版本保存后配置格式会更新，回退时建议同时恢复更新前的配置。

| 组件 | 用途 |
| --- | --- |
| `/Applications/Display Volume Lab.app` | 设置窗口和 displayctl |
| `/Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver` | 虚拟输出和系统音量 |
| `/Library/LaunchDaemons/local.displayvolumelab.Relay.plist` | 注册系统级转发服务 |
| `/Library/LaunchAgents/local.displayvolumelab.Route.plist` | 接屏时在前台用户会话中切换输出 |
| `/Library/Application Support/DisplayVolumeLab` | 服务、工具和本机私有偏好目录 State |

## 首次打开

<p align="center"><img src="assets/first-run.png" width="510" alt="首次选择显示器并设置连接选项，示例数据"></p>

1. 打开「应用程序 → 显示器音量」。确认所选设备和音频格式。多台兼容显示器需要手动选择一台。
2. 想继续用耳机时，关闭「重新接入时自动切换」并点「仅保存」。准备好切换时，先调低显示器硬件音量，再点「启用显示器音量」。
3. 点「检查音量键」，在 15 秒内按降低音量或静音键。再播放熟悉的内容确认声音来自目标屏幕。设置完成后可以退出应用。

## 使用与排障

**只有一台显示器，想保留系统默认缓冲。** 直接点「启用显示器音量」，无需来回切换档位。首次配置保存的是物理设备标识。若选择「仅保存」，当前系统输出保持原样。重新连接或重新发布设备时，系统依据自动切换选项处理。

**没有显示器或显示不兼容。** 检查线缆、扩展坞与显示器音频支持，在「音频 MIDI 设置」中确认有对应的输出及 48,000 Hz 双声道格式，再回到窗口刷新。设备编号可能在重新连接时变化。两台同名的屏幕可以分开接入，帮助确认目标。

**提示驱动未就绪。** 先点「重新检测」。检查是否完整安装同版本驱动、应用和服务，是否允许后台项目运行。更新后若仍加载旧驱动，请重启再试。本地加载探针通过并不能保证系统音频进程也接受该签名。

**无法保存。** 先停止使用虚拟输出的播放或录音应用再刷新。某些游戏和浏览器暂停画面后仍持续输出静音。验证时不要强制退出未保存的应用。

**滚轮响应慢。** 运行下方的 `./measure05 report`。确认加载版本为 `version=0.5.3`，主输出编号与虚拟输出编号相同。正常状态下主音量等于较大一侧的声道音量。新版本无需调小播放缓冲即可使用主音量控件。

**能调音量但听不到。** 检查音量和静音、显示器遥控器以及播放器内选择的声卡。使用系统默认输出，或在播放器里直接选择 Display Volume Lab。检查音量键时只读取软件音量与静音变化，无法验证扬声器出声。

**断音或卡顿。** 优先切回系统默认缓冲，再试 256 帧。先排查采样率或其他音频客户端占用。若要临时停用，请先关闭自动切换并保存，然后选回其他声音输出。切回直连 HDMI 前请调低硬件音量。

## 本地构建的隐私

`./Setup.command --package-only` 生成的是本机测试包。内部组件的开发证书可能包含姓名、邮箱、团队和开发者标识，安装归档元数据也可能带有本机用户名。不要把这类构建附在 Issue、公开仓库或 Release 中。不要将开发证书、私钥或公证凭据随软件分发。

公开分发需要单独准备 [Developer ID 应用与安装器签名](https://developer.apple.com/help/account/certificates/create-developer-id-certificates/)，完成 [Apple 公证](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution) 并验证最终下载包。对外发布前请实际检查证书和归档内的身份信息。

## 本机检查

```sh
"/Applications/Display Volume Lab.app/Contents/MacOS/displayctl" list
cd "/Library/Application Support/DisplayVolumeLab"
./DisplayWatch --check
./measure05 report
```

`displayctl list` 会请求服务响应。断开期间若要观察进程是否退出，请改用 `./bench05 parked 15`。诊断工具不上传样本或设备清单。共享设置文件保留所选设备 UID。手动启用时，恢复原输出所需的设备标识仅写入当前用户的本机偏好。

## 卸载

先暂停播放，在系统声音设置中选回其他可用输出，等待设备缓冲恢复并退出设置应用。可以由管理员注销当前登录用户的接管工具以及系统服务，然后将上表五个项目移至备份目录并重新启动。其他用户已登录时请先让他们退出会话。

```sh
launchctl bootout "gui/$(id -u)/local.displayvolumelab.Route"
sudo launchctl bootout system/local.displayvolumelab.Relay
```

注销启动项不会删除文件。如果希望保留显示器选择，请备份安装目录中的 State。请勿删除整个 HAL 或 LaunchDaemons 目录。
