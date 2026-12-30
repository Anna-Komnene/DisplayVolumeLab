# Display Volume Lab 0.5.0

macOS 显示器软件音量控制。选择 **Display Volume Lab** 作为声音输出后，系统音量、静音键和菜单栏滑块控制经插件送出的双声道音频。显示器遥控器仍决定硬件音量上限。固定在其他声卡的应用需要在应用内改用系统默认输出。

本项目是 [Mac Display Volume](https://github.com/boyan01/mac-display-volume) 的独立衍生版本。保留 Apache 2.0 许可证与修改说明，详见 LICENSE、NOTICE。请勿传播带个人开发签名、显示器 UID 或本机偏好设置的构建。公开分发的签名与公证仍待完成。

## 使用

1. 在「应用程序」中打开 Display Volume Lab。选择显示器和缓冲档位，暂停播放后保存。仅处理 Core Audio 报告为 HDMI 或 DisplayPort、48 kHz、Float32 双声道、单流且块长不超过 2048 帧的输出。初始目标是唯一同名的 Mi Monitor HDMI。建议手动保存一次，将精确 UID 存在音频服务账户的本地设置中。
2. 已保存的目标上线后，系统前台登录用户的一次性工具将主输出切到插件。若提示音原来跟随主输出，它也随之切换。单独指定给其他设备的提示音保留。即使当时使用耳机，重新接入指定屏幕也会触发切换。连接期间手动选择其他设备不会被周期性切回。重启服务或重新发布设备也可能触发一次接管。
3. 拔下目标屏幕后，macOS 选择可用的替代输出。插件撤下虚拟设备，停止转发并恢复仍归它管理的缓冲。物理设备完全消失并稳定一段时间后，转发进程退出。接管工具也会自行退出。驱动宿主仍由 Core Audio 管理，保留少量内存接收事件。只关屏而 HDMI 仍在线、音频格式暂不兼容、系统不支持事件注册等情况下，服务可能留在待机状态。
4. 合上设置窗口即可退出设置应用。播放中的应用即使送出全零样本也可能持续占用音频设备。要进入真正空闲状态，需要客户端停止输出流。

### 缓冲策略

系统默认档不主动调整缓冲。选择 128 或 256 帧时，插件先检查物理设备是否已在用。若被占用，会等到连续两次确认自己独占输出再尝试调档。调档可能影响同一音频设备上的其他应用。系统允许的实际块长可能不同。停止约 0.8 秒后尝试释放设备，其他应用已改写的首选值不会被强制覆盖。

首选 128 帧时，播放欠载触发 256 帧保护。稳定约 2.5 秒后尝试收回额外的一块保护量，当前播放仍保持 256 帧。若再欠载则保留额外保护。离上次回退超过 60 秒后的下一次完整启动，或重新保存设置、重新接入目标时，可以再次尝试 128 帧。爆音或断续频繁时建议用 256 帧或系统默认。

## 实现

- PureDriver.cpp 仅实现虚拟输出、系统音量和共享环形队列写入。DriverBridge.h 的生命周期工作在控制队列。音频线程不调用客户端 HAL、磁盘、日志、XPC 或分配器。正常断开时服务与驱动握手休眠，意外退出则尝试恢复。IOKit 匹配通知只发起重新扫描，实际目标由服务逐项核对。不同机型或转接器上事件类型可能不同。
- RelayService.cpp 注册设备、格式和播放进程变化事件。优先用 AudioDeviceStart(device, nullptr) 启动虚拟设备计时，无额外静音音频回调。活跃时缓存一个正在使用虚拟输出的音频对象，监听其变化并低频复核。空闲时停用定时器。服务在 _coreaudiod 下运行，音频通道仅接受音频服务账户，设置请求仅接受图形前台用户。
- DisplayWatch.cpp 随用户登录或本地通知按需启动。它复核在线目标，向系统服务请求一次性接管权限，经过验证后切换输出并退出。超时或消费过的请求失效。它不写音量或静音。
- Channel.h 的预分配共享区按每 16 帧一组记时。Receiver.h、Relay.h 使用双声道同步重叠处理冷启动积压和时钟漂移。追赶期间会改变局部时长，超过容量仍可能丢帧。静音命令会立即清零新输出，音量变化使用短渐变。旧版 MacDisplayVolumeAudioDriver.cpp 只供离线回归测试。
- waitUS 取每次未剪接输出块中四个位置的写入至取走时间。leadUS 表示回调时间到系统预计输出时间的间隔。扬声器延迟需要另外测量。

## 构建与测试

构建目标为 Apple Silicon 和 macOS 15 以上，需 Xcode、Swift 和 C++20。使用本地非同步目录构建。以下首条命令运行离线检查并生成临时构建目录，选取其打印的实际目录执行余下命令。

```sh
DVL_BUILD_PARENT="$TMPDIR" ./build.sh
./sign.sh /path/to/build.XXXXXX 'Apple Development'
./package.sh /path/to/build.XXXXXX
```

驱动使用 Xcode 部署构建。本机 Apple Development 签名仅用于开发验证。安装会影响本机所有用户，需管理员授权。安装器会注册转发服务及登录用户的按需接管工具，未自动重启系统音频。动态探针通过后仍须核对系统驱动的实际加载结果。遇到系统保护拦截请保留保护设置。不要把本地生成的安装包当作已公证发行版。

### 已安装版本的检查

```sh
"/Applications/Display Volume Lab.app/Contents/MacOS/displayctl" list
cd "/Library/Application Support/DisplayVolumeLab"
./DisplayWatch --check
./select05 report
./measure05 report
./bench05 idle 30
```

若系统重载后显示编号不一致、屏幕已接入但没有恢复，可先在设置窗口点刷新，或用 displayctl wake。请勿在拔线测量期间打开设置查询，设置客户端本身会按需唤醒服务。

- 空闲时用 `./bench05 test 45 15 7` 发送极低电平非零信号。预热 7 秒，独立测量 45 秒 CPU、15 秒延迟。已有音频时用 `./bench05 live 45 15` 做只读测量。
- 空闲时用 `./measure05 gain` 短时降低软件音量、静音再尝试恢复，并核对输出峰值。测试期间不要切换设备或调整音量。
- 断开约 5 秒后用 `./bench05 parked 15` 只检查进程。若要模拟停止，先暂停音频并将主输出和提示音临时切到其他设备，再运行应用内的 `displayctl standby`。用 `displayctl wake` 唤醒。
- CPU 按两个进程累计时间差除以墙钟时间计算。设置窗口和共享系统服务不计入插件合计。RSS 包含共享页。短窗口可能受百分之一秒量化影响。

## 回退与卸载

若同机安装了原始 Mi Monitor (Volume) 0.2，可暂停播放，运行 `./select05 rollback` 切换过去，`./select05 activate` 切回。它只在已知虚拟设备之间迁移默认路由和音量。重新接入已保存屏幕仍可能触发新版自动接管。若希望停用自动接管，管理员可注销 local.displayvolumelab.Route 并移走其启动项。完整恢复旧版需要恢复旧版成套组件。

卸载前先切换到其他输出并等待缓冲恢复。请管理员注销用户的 local.displayvolumelab.Route 和系统的 local.displayvolumelab.Relay，备份需要保留的配置及旧组件，再移除下列项目并重启。不要删除其他驱动。

- /Applications/Display Volume Lab.app
- /Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver
- /Library/LaunchDaemons/local.displayvolumelab.Relay.plist
- /Library/LaunchAgents/local.displayvolumelab.Route.plist
- /Library/Application Support/DisplayVolumeLab
