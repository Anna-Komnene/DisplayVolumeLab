<img src="../Sources/Settings/AppIcon.png" width="96" alt="" align="right">

# 安装与排障

[返回首页](../README.md) · [English](README.en.md) · [开发指南](../CONTRIBUTING.md)

**当前稳定版 0.7.0**　[下载 Apple 芯片版安装包](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg) · [SHA-256 校验文件](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg.sha256) · [版本说明](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.7.0)

## 先确认是否适合

- 需要 Apple 芯片和 macOS 15 或更高版本。打开「系统设置 → 声音」，选择显示器的直连输出。如果已经可以调节音量，直接用系统控制即可。
- 显示器必须由 Core Audio 识别为 HDMI 或 DisplayPort。USB-C 转接器或扩展坞取决于系统识别出的音频类型。在「音频 MIDI 设置」里检查输出格式，需为 48,000 Hz、单流、双声道 Float32，块长不超过 2,048 帧。多声道和压缩码流直通暂不支持。0.7.0 已在一台 Mi Monitor 上通过 HDMI 实测，其他型号和 DisplayPort 仍需更多实机验证。
- 安装会影响这台 Mac 的所有用户。只有当前前台用户可以修改设置。显示器预设在本机用户间共用，切回原输出的记录按用户保存。
- 每次切换前先暂停播放，用遥控器调低显示器硬件音量。软件音量上限只对经过虚拟输出「Display Volume Lab」的声音生效。

## 安装正式版

0.7.0 正式安装包使用 Apple Developer ID 签名，已通过 Apple 公证。安装无需 Xcode 或开发者账号。

1. 下载 [DisplayVolumeLab-0.7.0-arm64.pkg](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg)。可在安装器中查看签名。若要核对文件完整性，请按下方步骤校验。
2. 暂停播放、保存工作并退出旧版设置应用。双击安装包，按 macOS 提示进行管理员验证。升级会替换同路径的组件，可能短暂中断声音。
3. 安装完成后**手动重启 Mac**，再按[首次打开](#首次打开)设置显示器音量。

<details>
<summary><b>如何核对下载文件？</b></summary>

将 [SHA-256 校验文件](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/download/v0.7.0/DisplayVolumeLab-0.7.0-arm64.pkg.sha256) 与安装包放在同一目录，保留原文件名。在该目录打开终端并运行下列命令。

```sh
shasum -a 256 -c DisplayVolumeLab-0.7.0-arm64.pkg.sha256
pkgutil --check-signature DisplayVolumeLab-0.7.0-arm64.pkg
```

校验结果应为 `OK`，签名信息应包含受信任的 Developer ID Installer 证书。如果校验失败或签名异常，请停止安装，从[正式发布页](https://github.com/Anna-Komnene/DisplayVolumeLab/releases/tag/v0.7.0)重新下载。请保留 macOS 安全保护。
</details>

## 升级与安装位置

**手动检查更新。** 打开应用，在屏幕顶部的应用菜单中点「检查更新…」。只有点击检查时，应用才会请求 GitHub 的公开发布信息，并在本机比较版本号。若有更新，可点「打开发布页」自行下载。应用不会在后台检查更新、自动下载安装包或替换驱动。

**升级前先暂停播放并退出应用。** 驱动、转发服务、接管工具和设置应用需要成套更新。安装后重启，避免新版应用连接旧版服务。0.7.0 会沿用已保存的预设，重新检查每台显示器是否需要软件音量。即使旧预设曾关闭耳机保护，自动切换也会保留耳机输出。

显示器预设存放在 `/Library/Application Support/DisplayVolumeLab/State/profiles-v1`。

| 组件 | 用途 |
| --- | --- |
| `/Applications/Display Volume.app` | 源码版的设置窗口和 displayctl |
| `/Applications/Display Volume Lab.app` | 0.7.0 正式版的设置窗口和 displayctl |
| `/Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver` | 虚拟输出和系统音量 |
| `/Library/LaunchDaemons/local.displayvolumelab.Relay.plist` | 注册系统级转发服务 |
| `/Library/LaunchAgents/local.displayvolumelab.Route.plist` | 接屏时在前台用户会话中切换输出 |
| `/Library/Application Support/DisplayVolumeLab` | 服务、工具和本机私有偏好目录 State |

## 首次打开

先暂停播放，用显示器按键或遥控器调低音量。

### 下载的 0.7.0

打开「应用程序」里的「显示器音量」（Display Volume Lab）。只有一台可用显示器时，应用会自动选中它。多台可用时，点名称选择一台。点「启用音量键」，Mac 的声音会从这台显示器播放。如果正在使用耳机，按钮会显示「切换到」和目标名称。点它会立即外放。

<details>
<summary>查看 0.7.0 的界面截图（模拟设备）</summary>

<img src="assets/first-run.png" width="350" alt="0.7.0 首次打开时的启用音量键按钮">
<img src="assets/volume-check.png" width="350" alt="0.7.0 启用后可切回 Mac 扬声器">

</details>

### 从源码构建的新版

打开「应用程序」里的 **Display Volume**，在窗口中找到要用的显示器。

| 看到什么 | 怎么做 |
| --- | --- |
| 「系统音量调节」开关 | 打开开关，声音仍从这台显示器播放。关闭前请调低显示器本身的音量，避免突然变响。 |
| 「切换」或「切换到外放…」 | 点按钮把声音从当前设备切到这台显示器。想继续用耳机时，请取消切换。 |
| 「macOS 已支持」 | 无需设置。直接在「控制中心 → 声音」选择这台显示器。 |
| 「无法确认」 | 检查连接，按 ⌘R 重新检测。 |

<details>
<summary>查看新版的两种界面（模拟设备）</summary>

<img src="assets/system-volume.png" width="350" alt="需要软件调节时，显示系统音量调节开关">
<img src="assets/system-volume-native.png" width="350" alt="系统可以直接调节时，显示 macOS 已支持">

</details>

### 确认声音

在「控制中心 → 声音」调低音量，取消静音，再播放一段熟悉的声音。确认声音来自目标显示器，等设置保存后就可以退出应用。

也可以按 ⌘, 打开设置，点「检查音量调节」（0.7.0 为「检查音量键」）。在 15 秒内调节音量或切换静音。检查只读取系统音量和静音状态，全程不会播放测试音。

## 接上显示器时

在新版的应用菜单中选择「设置…」（⌘,），找到「接上显示器时」。使用 0.7.0 时，点右上角的齿轮，找到「接入时」。

| 新版 | 0.7.0 | 重新连接显示器时 |
| --- | --- | --- |
| 不自动切换 | 手动启用 | 保持当前系统输出，等你主动切换 |
| 自动切换（默认） | 自动启用（默认） | 仅从 Mac 内置扬声器或这台显示器自己的直连输出切换 |
| 仅从 Mac 扬声器切换 | 仅从 Mac 扬声器切换 | 仅从 Mac 内置扬声器切换 |

应用只在目标显示器连上时尝试自动切换。耳机、蓝牙、USB、其他显示器和无法识别的输出会保持原样。提示音原本跟随主输出时会尝试一起切换，单独指定的提示音设备保持原样。**手动切换到显示器会外放。**

## 多台显示器

应用会为每台显示器分别保存音量、静音状态、音量上限、自动切换和超低延迟设置。要更换显示器，先停止播放，调低新屏的硬件音量，再切换到新屏。切换或重新连接后，原来的「切回」按钮可能会消失，可在「控制中心 → 声音」中选回原设备。

- **音量上限。** 按 ⌘, 打开设置，拖动「音量上限」设置 1%～100%。降低上限会同时限制已记忆的音量。遥控器、直连输出和其他音源不受此上限约束。
- **保存。** 编辑当前目标时会自动保存。若显示修改待保存，请停止播放并等待保存确认。超时或出错后点「重试」。新目标的设置通常在启用时保存。可用时按 ⌘S 只保存、不切换。已经使用虚拟输出时，换屏会改变声音去向，⌘S 会停用。
- **重连。** 一次只向一台显示器转发。当前屏幕仍可用时，新接入的屏幕不会取代它。首选屏断开或不再符合条件时，只有一台其他已保存、允许自动启用且仍符合条件的屏幕才会被选作替代。多个候选同时可用时请手动选择。

## 启动方式

在应用设置（⌘,）里打开或关闭「超低延迟」。修改后等设置保存再退出。两种模式都可能受到 HDMI 唤醒速度和其他音频应用的影响。

- **关闭时使用智能保活（默认）。** 切换到虚拟输出时会尝试提前唤醒约 3 秒。播放结束后按使用情况保留约 0.8～15 秒，再释放设备。之后首次播放仍可能需要等待 HDMI 唤醒。
- **开启后持续预热。** 虚拟设备为默认输出时，物理输出保持就绪。这样适合间隔较长的提示音，也会增加待机功耗。切到其他默认输出且没有播放时会释放。
- 播放器持续发送静音也算播放。部分应用暂停画面后仍会占用音频输出。

## 使用与排障

**想切回耳机或扬声器。** 原设备在线且恢复记录仍有效时，点主窗口中的「切回」按钮。若无法恢复，在「系统设置 → 声音」中选择输出。若希望以后接屏时保持原样，请[关闭自动切换](#接上显示器时)。

**显示器已经支持系统音量。** 在「系统设置 → 声音」直接选该显示器即可。应用会跳过这类设备。若暂时无法确认能否调节，应用也会保留当前输出。检查连接后按 ⌘R 重新检测。

**没有显示器或格式不兼容。** 检查线缆、扩展坞和显示器是否支持音频，在「音频 MIDI 设置」中确认有对应输出及 48,000 Hz 双声道格式。两台同名屏幕可分开接入，帮助确认目标。重新连接后编号可能变化。

**提示驱动未就绪。** 确认安装了同版本的应用、驱动和服务，允许后台项目运行，重启后点「重新检测」。本机加载探针通过也无法保证系统音频进程接受该签名。

**无法保存。** 停止使用虚拟输出的应用再试。部分游戏和浏览器暂停画面后仍会发送静音。如果设备或设置在操作中途发生变化，请重新选择屏幕。

**能调音量但听不到。** 检查静音、音量上限、遥控器和播放器的声卡选择。让播放器跟随系统输出或选择虚拟输出「Display Volume Lab」。应用里的音量检查只能确认系统读数变化。

**断音或卡顿。** 新显示器优先尝试 128 帧，已有预设保留原缓冲偏好。出现欠载时服务会尝试回退到 256 帧。其他应用占用设备时，缓冲调整可能无法生效。先停止其他音频应用，再重新检测。

**滚轮响应慢。** 可运行下方的 `./measure05 report`，确认版本与安装包一致，主输出编号与虚拟输出编号相同。主音量应等于较大一侧的声道音量。

**升级后系统音频持续高占用。** 检查是否同时加载了其他版本的驱动。先切回内置扬声器，保留备份，避免重复加载。请勿移除其他音频插件。

## 本机检查

```sh
app="/Applications/Display Volume.app"
[ -d "$app" ] || app="/Applications/Display Volume Lab.app"
"$app/Contents/MacOS/displayctl" list
cd "/Library/Application Support/DisplayVolumeLab"
./DisplayWatch --check
./measure05 report
```

`displayctl list` 会请求服务响应。断开期间若要观察进程是否退出，请改用 `./bench05 parked 15`。诊断工具不上传样本或设备清单。共享预设中包含所选设备的 UID，恢复原输出的设备标识仅写入当前用户的本机偏好。提交问题时请隐藏设备名称，勿附上 `State` 目录。

## 卸载

1. 停止播放。在「系统设置 → 声音」中，将**声音输出和提示音**都切换到其他设备。退出仍占用虚拟输出的播放器，等待音频释放。
2. 打开应用，从屏幕顶部的应用菜单选择 **卸载 Display Volume…**（0.7.0 正式版为 **卸载显示器音量…**）。确认「卸载」，按系统提示进行管理员授权。此操作影响本机所有用户。
3. 卸载会保留 `/Library/Application Support/DisplayVolumeLab/State` 中的配置，并将应用、驱动、启动项和服务工具移到同级的 `Uninstalled.*` 备份目录。看到「已卸载」后保存工作，**手动重启 Mac**，让系统卸载仍在内存中的驱动。

若提示「请先切换输出」，请再次检查提示音与当前播放应用。若提示「未能完成卸载」，请检查管理员权限和安装路径。组件不完整时可重新安装同一版本再试。单独把应用移到废纸篓会留下驱动和服务。

## 从源码安装

开发者可安装完整版 Xcode，完成首次启动设置后，在仓库根目录执行以下命令。如果只想编译并运行离线测试，执行 `./build.sh` 即可，无需开发签名或连接显示器。

1. 运行 `./Setup.command --check` 检查本机开发签名。若有多个身份，请在本机用 `DVL_IDENTITY` 指定 Apple Development 身份。切勿在反馈中粘贴身份信息。
2. 以普通用户身份运行 `./Setup.command`。它会编译组件、运行离线测试、签名、检查驱动能否载入，最后打开 macOS 安装器。如果只需要生成本机安装包，运行 `./Setup.command --package-only`。
3. 通过系统安装器完成管理员验证。安装后保存工作并手动重启，再按[首次打开](#首次打开)启用。开发构建未经公证，请保留 Gatekeeper 和系统完整性保护。

## 开发构建与隐私

`./Setup.command --package-only` 生成的是本机测试包。内部组件的开发证书可能包含姓名、邮箱、团队和开发者标识，安装归档元数据也可能带有本机用户名。不要把这类构建附在 Issue、公开仓库或 Release 中。不要将开发证书、私钥或公证凭据随软件分发。

公开分发需要单独准备 [Developer ID 应用与安装器签名](https://developer.apple.com/help/account/certificates/create-developer-id-certificates/)，完成 [Apple 公证](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution) 并验证最终下载包。对外发布前请实际检查证书和归档内的身份信息。
