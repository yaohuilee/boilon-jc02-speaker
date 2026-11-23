# 备份、恢复与实机验证

## 备份与恢复基线

2026-10-08 和 10-09 两轮实验均先保留设备当时的完整 16 MiB Flash，再运行测试程序。恢复后在原应用启动前执行整片校验，摘要一致。随后确认小智 2.2.4 正常启动。样机当时的 Secure Boot 和 Flash Encryption 均未启用，实验期间未写 eFuse。

以下示例使用 esptool 4.x。先通过 USB 枚举确认设备与串口号，替换 `PORT`。仅用于已经确认 Flash 容量和安全状态与本记录相符的样机。备份包含整片设备数据，应存入私有位置。

```sh
python -m esptool --chip esp32s3 --port PORT --after no_reset read_flash 0x0 0x1000000 jc02-original.bin
python -m esptool --chip esp32s3 --port PORT --after no_reset verify_flash 0x0 jc02-original.bin
```

需要恢复时，核对文件长度和备份时保存的 SHA-256，将已有备份写回，再做整片校验。

```sh
python -m esptool --chip esp32s3 --port PORT --after no_reset write_flash 0x0 jc02-original.bin
python -m esptool --chip esp32s3 --port PORT --after hard_reset verify_flash 0x0 jc02-original.bin
```

校验完成后确认设备启动。冷断电、ROM 下载模式或恢复后可能需要按顶部按键并重新枚举 USB。Windows 串口号会随模式变化。原应用运行后可能更新 NVS，因此备份与设备一致的结论以恢复校验时为准。

## 原固件样机分区

| 分区 | 起始地址 | 大小 |
| --- | --- | --- |
| Bootloader | `0x000000` | 以镜像头为准 |
| 分区表 | `0x008000` | 以分区表为准 |
| nvs | `0x009000` | `0x004000` |
| otadata | `0x00D000` | `0x002000` |
| phy_init | `0x00F000` | `0x001000` |
| ota_0 | `0x020000` | `0x3F0000` |
| ota_1 | `0x410000` | `0x3F0000` |
| assets | `0x800000` | `0x800000` |

## 验证记录

| 日期 | 独立验证 |
| --- | --- |
| 2026-10-08 | 7 MiB PSRAM 测试、ES8311 扬声器提示音与麦克风采样、LCD 五色与网格、三键按下释放、ADC、Wi-Fi/BLE 扫描。原固件完整恢复 |
| 2026-10-09 | microSD 读取、写入、重挂载校验，内置 RTC 深睡眠唤醒。原固件完整恢复 |
| 2026-11-22 | 上板验证 Wi-Fi 直连 CNR 经济之声及 48 kHz 音频输出。后续版本验证了音量更新和屏幕写入 |
| 2026-11-23 | 完整备份 16 MiB Flash 并与设备校验后，烧录 ESP-IDF 交互固件。串口记录了启动封面、主菜单、三键切换、收音机、相册、小智 AI、亮度与音量设置，以及配网热点启动。修正了未联网时反复查询 RSSI 的日志，更新应用并复验启动、菜单布局切换、热点启动与退出，以及约 30 秒后自动进入待机时钟、背光降至 75%。 |
