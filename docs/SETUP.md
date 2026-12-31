<img src="../Sources/Settings/AppIcon.png" width="96" alt="" align="right">

# 安装与排障

[返回首页](../README.md) · [English](README.en.md) · [开发指南](../CONTRIBUTING.md)

**当前稳定版 1.0.0**　[下载 Apple 芯片版安装包](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v1.0.0/DisplayVolume-1.0.0-arm64.pkg) · [SHA-256 校验文件](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v1.0.0/DisplayVolume-1.0.0-arm64.pkg.sha256) · [版本说明](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v1.0.0)

## 先确认是否适合

- 需要 Apple 芯片和 macOS 15 或更高版本。打开「系统设置 → 声音」，选择显示器。如果音量条已经可以使用，就无需安装。
- 显示器的音频连接需要被 Mac 识别为 HDMI 或 DisplayPort。通过 USB-C 转接器或扩展坞连接时，也取决于 Mac 识别出的音频类型。
- 在「音频 MIDI 设置」里确认输出为 48,000 Hz 双声道。应用支持单流 Float32 音频，设备缓冲大小为 32～2,048 帧。暂不支持多声道和压缩码流直通。
- 安装会影响这台 Mac 的所有用户。只有当前前台用户可以修改设置。所有用户共用显示器预设，「切回」记录按用户分别保存。

## 安装正式版

1.0.0 正式安装包使用 Apple Developer ID 签名，已通过 Apple 公证。安装无需 Xcode 或开发者账号。

1. 下载 [DisplayVolume-1.0.0-arm64.pkg](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v1.0.0/DisplayVolume-1.0.0-arm64.pkg)。可在安装器中查看签名。若要核对文件完整性，请按下方步骤校验。
2. 暂停播放并保存工作。升级时请先退出应用。双击安装包，按 macOS 提示进行管理员验证。升级时声音可能短暂中断。
3. 允许 Display Volume 在后台运行。安装后按[首次打开](#首次打开)设置显示器音量。如果应用提示重启，请保存工作并重启 Mac。

<details>
<summary><b>如何核对下载文件？</b></summary>

将 [SHA-256 校验文件](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v1.0.0/DisplayVolume-1.0.0-arm64.pkg.sha256) 与安装包放在同一目录，保留原文件名。在该目录打开终端并运行下列命令。

```sh
shasum -a 256 -c DisplayVolume-1.0.0-arm64.pkg.sha256
pkgutil --check-signature DisplayVolume-1.0.0-arm64.pkg
```

校验结果应为 `OK`，签名信息应包含受信任的 Developer ID Installer 证书。如果校验失败或签名异常，请停止安装，从[正式发布页](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v1.0.0)重新下载。请保留 macOS 安全保护。
</details>

## 首次打开

先暂停播放，用显示器按键或遥控器调低音量。在「应用程序」中打开 **Display Volume**，找到要用的显示器。

| 窗口显示 | 怎么做 |
| --- | --- |
| 「系统音量调节」开关 | 打开开关。声音仍从这台显示器播放，之后可在 macOS 里调节音量。 |
| 「切换」或「切换…」 | 点显示器旁的按钮，按提示将声音切到这台显示器，同时启用系统音量调节。 |
| 「切换到外放…」 | 确认后，声音会从耳机等当前设备切到显示器。想继续使用当前设备，请点「取消」。 |
| 「macOS 已支持」 | 无需设置。在「控制中心 → 声音」选择这台显示器即可。 |
| 「无法确认」 | 检查连接，按 ⌘R 重新检测。 |

<img src="assets/system-volume.png" width="350" alt="打开系统音量调节开关">
<img src="assets/system-volume-native.png" width="350" alt="macOS 已支持这台显示器，无需设置">

在「控制中心 → 声音」调低音量并取消静音，再播放一段熟悉的声音。确认声音来自目标显示器，等设置保存后就可以退出应用。

**关闭「系统音量调节」前请先调低显示器本身的音量。** 关闭后，Mac 会直接把声音送到显示器，音量可能突然变大。

### 检查音量调节

启用后按 ⌘, 打开设置，点「检查音量调节」。在 15 秒内调节系统音量或切换静音。出现「已检测到变化」表示应用读到了系统音量或静音状态的变化。检查过程中不会播放测试音。

## 接上显示器时

在 **Display Volume → 设置…**（⌘,）中找到「接上显示器时」。如果连接了多台显示器，也可以在主窗口右键点按要设置的显示器，打开它的设置。

| 选项 | 重新连接显示器时 |
| --- | --- |
| 自动切换（默认） | 仅从 Mac 内置扬声器或这台显示器自己的直连输出切换 |
| 仅从 Mac 扬声器切换 | 只有声音来自 Mac 内置扬声器时才会切换 |
| 不自动切换 | 保持当前声音输出，等你手动选择 |

连接显示器时，耳机、蓝牙、USB、其他显示器和无法识别的输出会保持原样。提示音原本跟随主输出时会尝试一起切换，单独指定的提示音设备保持原样。

## 多台显示器

应用会为每台显示器分别保存音量、静音状态、音量上限、自动切换和超低延迟设置。要更换显示器，先停止播放，调低新屏的硬件音量，再切换到新屏。切换或重新连接后，原来的「切回」按钮可能会消失，可在「控制中心 → 声音」中选回原设备。

- **音量上限。** 按 ⌘, 打开设置，拖动「音量上限」设置 1%～100%。降低上限会同时限制已保存的音量。遥控器、直连输出和其他音源不受此上限约束。
- **保存。** 编辑当前目标时会自动保存。若显示修改待保存，请停止播放并等待保存确认。超时或出错后点「重试」。新目标的设置通常在启用时保存。可用时按 ⌘S 只保存、不切换。已经使用虚拟输出时，换屏会改变声音去向，⌘S 会停用。
- **重连。** 一次只向一台显示器转发。当前屏幕仍可用时，新接入的屏幕不会取代它。首选屏断开或不再符合条件时，只有一台其他已保存、允许自动切换且仍符合条件的屏幕才会被选作替代。多个候选同时可用时请手动选择。

## 超低延迟

在 **Display Volume → 设置…**（⌘,）中选择「超低延迟」。开启后可能会增加功耗。

- **关闭（默认）**。停止播放一段时间后，应用会释放音频设备。再次播放时，显示器可能需要一点时间唤醒。
- **开启**。显示器使用系统音量调节且被选为默认输出时，应用会让音频设备保持就绪。切换到其他默认输出且没有播放时，应用会释放设备。

部分播放器暂停画面后仍会持续发送静音，这种情况也算播放。

## 使用与排障

**想切回耳机或扬声器。** 原设备在线且恢复记录仍有效时，点主窗口中的「切回」按钮。若无法恢复，在「系统设置 → 声音」中选择输出。若希望以后接屏时保持原样，请[关闭自动切换](#接上显示器时)。

**显示器已经支持系统音量。** 在「系统设置 → 声音」直接选该显示器即可。应用会跳过这类设备。若暂时无法确认能否调节，应用也会保留当前输出。检查连接后按 ⌘R 重新检测。

**没有显示器或格式不兼容。** 检查线缆、扩展坞和显示器是否支持音频，在「音频 MIDI 设置」中确认有对应输出及 48,000 Hz 双声道格式。两台同名屏幕可分开接入，帮助确认目标。重新连接后编号可能变化。

**显示器音频尚未就绪。** 确认 Display Volume 的后台项目已开启。可在「系统设置」中搜索「登录项」。回到应用点「重新检测」，仍未就绪时请重启 Mac。若问题依旧，请重新安装完整安装包。

**无法保存。** 停止使用虚拟输出的应用再试。部分游戏和浏览器暂停画面后仍会发送静音。如果设备或设置在操作中途发生变化，请重新选择屏幕。

**能调音量但听不到。** 检查静音、音量上限、遥控器和播放器的声卡选择。让播放器跟随系统输出或选择虚拟输出「Display Volume Lab」。应用里的音量检查只能确认系统读数变化。

**断音或卡顿。** 新显示器优先尝试 128 帧，已有预设保留原缓冲偏好。出现欠载时服务会尝试回退到 256 帧。其他应用占用设备时，缓冲调整可能无法生效。先停止其他音频应用，再重新检测。

**音量调节响应慢。** 可运行下方的 `./measure05 report`，确认版本与安装包一致，主输出编号与虚拟输出编号相同。主音量应等于较大一侧的声道音量。

**升级后系统音频持续高占用。** 检查是否同时加载了其他版本的驱动。先切回内置扬声器，保留备份，避免重复加载。请勿移除其他音频插件。

## 升级与安装位置

在 **Display Volume → 检查更新…** 中查看是否有新版本。有更新时，点「打开发布页」下载完整安装包。应用只在你点按时查询 GitHub，不会自动下载或安装。

升级时无需卸载旧版。退出应用，按[安装正式版](#安装正式版)的步骤更新即可。安装器会保留已保存的显示器设置。

| 位置 | 用途 |
| --- | --- |
| `/Applications/Display Volume.app` | 设置应用和命令行工具 `displayctl` |
| `/Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver` | 提供虚拟输出「Display Volume Lab」 |
| `/Library/LaunchDaemons/local.displayvolumelab.Relay.plist` | 注册系统级转发服务 |
| `/Library/LaunchAgents/local.displayvolumelab.Route.plist` | 在前台用户会话中切换输出 |
| `/Library/LaunchAgents/local.displayvolumelab.Install.plist` | 在应用移到废纸篓时询问是否移除驱动和后台服务 |
| `/Library/Application Support/DisplayVolumeLab` | 后台服务、诊断工具和显示器预设 `State/profiles-v1` |

## 本机检查

```sh
"/Applications/Display Volume.app/Contents/MacOS/displayctl" list
cd "/Library/Application Support/DisplayVolumeLab"
./DisplayWatch --check
./measure05 report
```

`displayctl list` 会请求服务响应。断开期间若要观察进程是否退出，请改用 `./bench05 parked 15`。诊断工具不上传样本或设备清单。共享预设中包含所选设备的 UID，恢复原输出的设备标识仅写入当前用户的本机偏好。提交问题时请隐藏设备名称，勿附上 `State` 目录。

## 卸载

1. 暂停播放，退出 Display Volume。把「应用程序」里的 **Display Volume** 拖进废纸篓，先别清空。
2. 等约 6 秒。如果提示要切换声音或提示音，请确认目标设备。点「移除」，按 macOS 提示完成管理员授权。
3. 如果「系统设置 → 声音」仍列出「Display Volume Lab」，请保存工作并重启 Mac。

这会为这台 Mac 上的所有用户移除音频驱动和后台服务。默认保留显示器设置。若勾选「同时删除已保存的显示器设置」，其他用户也会失去这些设置。

**想撤销？** 确认前在废纸篓里选中应用，选择「放回」，提示会自动关闭。若点了「取消」，驱动和服务仍会保留，应用会留在废纸篓里。要继续使用，请将应用放回。

**没有出现提示？** 移到废纸篓后的提示需要后台项目运行。也可以放回应用并打开，从屏幕顶部的 **Display Volume** 菜单选择 **卸载 Display Volume…**。若已清空废纸篓，请重新安装后从菜单卸载。

**提示暂时无法移除？** 停止播放，必要时退出播放器。若无法自动切换，请在「系统设置 → 声音」中将声音输出和提示音切换到其他设备，再点「重试」。

## 从源码安装

开发者可安装完整版 Xcode，完成首次启动设置后，在仓库根目录执行以下命令。如果只想编译并运行离线测试，执行 `./build.sh` 即可，无需开发签名或连接显示器。

1. 运行 `./Setup.command --check` 检查本机开发签名。若有多个身份，请在本机用 `DVL_IDENTITY` 指定 Apple Development 身份。切勿在反馈中粘贴身份信息。
2. 以普通用户身份运行 `./Setup.command`。它会编译组件、运行离线测试、签名、检查驱动能否载入，最后打开 macOS 安装器。如果只需要生成本机安装包，运行 `./Setup.command --package-only`。
3. 先暂停播放并退出旧版应用，通过系统安装器完成管理员验证。安装后打开 Display Volume，按[首次打开](#首次打开)启用。若应用提示需要重新启动，请保存工作并重启 Mac。开发构建未经公证，请保留 Gatekeeper 和系统完整性保护。

## 开发构建与隐私

`./Setup.command --package-only` 生成的是本机测试包。内部组件的开发证书可能包含姓名、邮箱、团队和开发者标识，安装归档元数据也可能带有本机用户名。不要把这类构建附在 Issue、公开仓库或 Release 中。不要将开发证书、私钥或公证凭据随软件分发。

公开分发需要单独准备 [Developer ID 应用与安装器签名](https://developer.apple.com/help/account/certificates/create-developer-id-certificates/)，完成 [Apple 公证](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution) 并验证最终下载包。对外发布前请实际检查证书和归档内的身份信息。
