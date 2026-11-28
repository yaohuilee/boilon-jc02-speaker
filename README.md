# boilon JC-02 开源音箱固件

适用于 boilon Mini Wireless Smart AI Speaker（Model: JC-02）的开源固件项目。项目从网络收音机起步，逐步支持 microSD 本地播放和音质调校。

根目录是可构建的 ESP32-S3 固件工程。已实现三键导航、时钟和相册待机、设置保存、热点配网、国内 SNTP 主备和局域网 Web 登录。收音机接入三个央广频道，小智 AI 支持真实连续对话、设备端 MCP 和快捷音量。整点报时提供「小乐」离线语音和江汉关钟声。各功能的完成度和实机验证范围见[固件交互说明](docs/firmware-ui.md)。

## 构建

激活 ESP-IDF 5.5.3 后，在仓库根目录执行：

```sh
idf.py build
```

工程默认目标为 ESP32-S3。构建输出为 `build/jc02.bin`。本工程使用独立的 factory 分区布局，实机验证前按[备份与恢复记录](docs/bring-up.md)保护原固件。

首次配置会下载并校验固定版本的乐鑫 ESP-TTS ESP32-S3 库和「小乐」音库，保存在构建目录的 `tts-xiaole/`，其中含乐鑫许可证。完整的烧录清单 `build/flash_args` 包含分区表及 `voice_data` 音库。首次升级到语音报时版需要写入这两项。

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
```

按键名称为 `confirm`（上键）、`previous`（中键）、`next`（下键）和 `confirm_hold`（长按上键）。长按模拟的是应用按键事件，例如调出播放中的收音机音量，深度休眠唤醒仍需要实物按键。

测试程序也可以直接以 115200 波特率发送 `JC02 PING`、`JC02 KEY confirm`、`JC02 STATUS` 等 ASCII 命令，每条以换行结束。设备日志和应答共用同一串口。一次发送一条命令并等候以 `JC02 OK` 或 `JC02 ERR` 开头的应答。`JC02 OK KEY` 表示按键已入队，后续可轮询 `STATUS` 等待界面进入预期状态。`screen`、`dialogue` 和 `radio` 的数值对应 `main/ui.h` 中的枚举。队列满时会返回 `JC02 ERR BUSY`。

## 技术资料

- [开发记录](docs/development-log.md) · 原型、固件与实机验证进度。

- [硬件探测与引脚表](docs/hardware.md) · 主控、存储、音频、LCD、三键、电源、microSD 和 RTC。
- [LCD 网格实拍与圆角测量](docs/display.md) · 240 × 296 画布和可视边界。
- [备份、恢复与实机验证](docs/bring-up.md) · 原机恢复流程和已测功能。
- [硬件测试数据](docs/test-results.md) · PSRAM、音频、按键、ADC、microSD 和 RTC 的实测条件与结果。
- [网络电台播放验证](docs/internet-radio.md) · 直播源、音频格式、播放链路与按键基线。
- [小智 AI、共用音频与整点报时](docs/voice-and-chime.md) · 设备绑定、会话、MCP、「小乐」音库和江汉关音源迭代。

## 下一阶段

1. 复测报时跨整点、待机和前台音频冲突，确认「小乐」离线合成听感，继续比较江汉关音源的底噪与余韵。
2. 实现多组闹钟、定时语音提示和 Web 后台编辑，加入相册上传和外部图片/GIF 播放。
3. 接入 microSD 本地曲目扫描、解码和播放，补充收音机长时间播放及断线恢复验证。
