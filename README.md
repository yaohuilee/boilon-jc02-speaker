# boilon JC-02 开源音箱固件

适用于 boilon Mini Wireless Smart AI Speaker（Model: JC-02）的开源固件项目。项目从网络收音机起步，逐步支持 microSD 本地播放和音质调校。

根目录是可构建的 ESP32-S3 固件工程。已实现三键操作、屏幕绘制、待机、设置保存、热点配网和局域网 Web 登录。收音机已接入 CNR 经济之声、中国之声和音乐之声直播。其余业务服务的接入状态见[固件交互说明](docs/firmware-ui.md)。

## 构建

激活 ESP-IDF 5.5.3 后，在仓库根目录执行：

```sh
idf.py build
```

工程默认目标为 ESP32-S3。构建输出为 `build/jc02.bin`。本工程使用独立的 factory 分区布局，实机验证前按[备份与恢复记录](docs/bring-up.md)保护原固件。

## 技术资料

- [开发记录](docs/development-log.md) · 原型、固件与实机验证进度。

- [硬件探测与引脚表](docs/hardware.md) · 主控、存储、音频、LCD、三键、电源、microSD 和 RTC。
- [LCD 网格实拍与圆角测量](docs/display.md) · 240 × 296 画布和可视边界。
- [备份、恢复与实机验证](docs/bring-up.md) · 原机恢复流程和已测功能。
- [硬件测试数据](docs/test-results.md) · PSRAM、音频、按键、ADC、microSD 和 RTC 的实测条件与结果。
- [网络电台播放验证](docs/internet-radio.md) · 直播源、音频格式、播放链路与按键基线。

## 开发方向

1. 完成网络收音机的预设电台、配网、断线恢复和播放状态界面。
2. 测量底噪、爆音、高音量失真和分片间隙，在数据基础上调整音量曲线。
3. 复用音频输出和交互组件，加入 microSD 本地播放。
