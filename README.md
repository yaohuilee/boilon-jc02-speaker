# boilon JC-02 开源音箱固件

适用于 boilon Mini Wireless Smart AI Speaker（Model: JC-02）的开源固件项目。项目从网络收音机起步，逐步支持 microSD 本地播放和音质调校。

当前阶段为硬件资料归档。已在一台 JC-02 上验证板载 Wi-Fi 直连、CNR 经济之声直播、本地 AAC 解码、实体键调音量和 LCD 百分比显示。首批公开内容为技术文档与实测证据。

## 技术资料

- [硬件探测与引脚表](docs/hardware.md) · 主控、存储、音频、LCD、三键、电源、microSD 和 RTC。
- [LCD 网格实拍与圆角测量](docs/display.md) · 240 × 296 画布和可视边界。
- [备份、恢复与实机验证](docs/bring-up.md) · 原机恢复流程和已测功能。
- [硬件测试数据](docs/test-results.md) · PSRAM、音频、按键、ADC、microSD 和 RTC 的实测条件与结果。
- [网络电台播放验证](docs/internet-radio.md) · 直播源、音频格式、播放链路与按键基线。

## 开发方向

1. 完成网络收音机的预设电台、配网、断线恢复和播放状态界面。
2. 测量底噪、爆音、高音量失真和分片间隙，在数据基础上调整音量曲线。
3. 复用音频输出和交互组件，加入 microSD 本地播放。
