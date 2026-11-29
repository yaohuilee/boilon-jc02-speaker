# 构建与调试

## 构建普通固件

激活 ESP-IDF 5.5.3 后，在仓库根目录执行：

```sh
idf.py build
```

工程默认目标为 ESP32-S3。构建输出为 `build/jc02.bin`。本工程使用独立的 factory 分区布局，实机验证前按[备份与恢复记录](bring-up.md)保护原固件。

公开分发构建产物时附上主项目许可证、第三方声明和本次构建所用依赖的许可文本。收集清单见[许可证与第三方来源](../THIRD_PARTY_NOTICES.md)。

首次配置会下载并校验固定版本的乐鑫 ESP-TTS ESP32-S3 库和「小乐」音库，保存在构建目录的 `tts-xiaole/`，其中含乐鑫许可证。完整的烧录清单 `build/flash_args` 包含分区表及 `voice_data` 音库。首次升级到语音报时版需要写入这两项。

## 主机验证

界面状态机可以在电脑上运行并输出界面图。整点调度测试覆盖静默时段、首次对时、跨整点、回拨和时间跳变。Linux 和 Windows 的运行命令见[界面与调度主机测试](firmware-ui.md#电脑上验证)。

## USB 按键自动化

默认构建关闭调试入口。要单独构建调试固件，在 ESP-IDF 环境中运行以下命令，配置和产物都放在 `build/debug/`。也可以在 `menuconfig` 的 `JC-02 Debug` 菜单开启 `Enable USB key automation`。

```sh
idf.py -B build/debug -DSDKCONFIG=build/debug/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.debug.defaults" build
```

烧录调试固件后，通过 USB 串口运行下列命令。将 `COM10` 改为设备实际端口，先关闭占用同一串口的监视器。脚本使用 ESP-IDF Python 环境中的 `pyserial`。

```sh
python tools/jc02_debug.py COM10 ping
python tools/jc02_debug.py COM10 key confirm
python tools/jc02_debug.py COM10 key confirm_hold
python tools/jc02_debug.py COM10 status
python tools/jc02_debug.py COM10 web
python tools/jc02_debug.py COM10 music
```

按键名称为 `confirm`（上键）、`previous`（中键）、`next`（下键）和 `confirm_hold`（长按上键）。长按模拟的是应用按键事件，例如调出播放中的收音机音量，深度休眠唤醒仍需要实物按键。

测试程序也可以直接以 115200 波特率发送 `JC02 PING`、`JC02 KEY confirm`、`JC02 STATUS` 等 ASCII 命令，每条以换行结束。设备日志和应答共用同一串口。一次发送一条命令并等候以 `JC02 OK` 或 `JC02 ERR` 开头的应答。`JC02 OK KEY` 表示按键已入队，后续可轮询 `STATUS` 等待界面进入预期状态。`screen`、`dialogue` 和 `radio` 的数值对应 `main/ui.h` 中的枚举。队列满时会返回 `JC02 ERR BUSY`。

`STATUS` 还提供闹钟和语音提示总开关、响铃与稍后再响状态，以及下一次触发的 Unix 时间戳（无排期时为 0）。`WEB` 仅在设备显示 Web 配置页时返回屏幕上的网址和当前登录码，供局域网端到端测试。

相册验收可用 `STATUS` 查看 `photo_id`、`photo_frame`、`fixed_album` 和 `gallery_confirm`。在提醒详情可查看 `reminder_on` 和 `reminder_error`。`wake_ext0=1` 表示本次启动由机身上键触发 RTC EXT0 唤醒。

在本地音乐页面，`MUSIC` 返回焦点曲目的 UTF‑8 名称。`STATUS` 提供曲目数、播放状态、播放序号，以及当前播放已送入 ES8311 的 PCM 帧数。

闹钟验收可查看 `alarm_volume`（已保存的百分比）、`alarm_output`（试听或响铃当前输出百分比，两者均未运行时为 0）和 `alarm_blocks`（本次启动以来成功写入 ES8311 的铃声音频块数）。

定时停播验收可查看 `play_timer`（0 为关闭，1、2、3 分别为 15、30、60 分钟）和 `play_until_ms`（以开机后的单调时钟计时的截止毫秒数，未开始倒计时时为 0）。`radio_station`、`radio_epoch` 和 `stations` 分别提供当前电台索引、播放序号和电台总数。
