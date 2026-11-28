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

## 当前 JC-02 工程分区与样机镜像

下表对应仓库 `partitions.csv` 和 ESP-IDF 5.5.3 生成的分区表。当前工程使用 factory 应用。第一次升级到「小乐」版时随应用写入新分区表和音库。之后若设备分区表与构建产物一致，江汉关音源迭代只需更新应用。

| 分区 | 起始地址 | 大小 | 用途 |
| --- | --- | --- | --- |
| nvs | `0x009000` | `0x004000` | 当前 Wi-Fi、UI 设置和小智本地身份 |
| phy_init | `0x00F000` | `0x001000` | PHY 参数 |
| factory | `0x020000` | `0x3F0000` | JC-02 应用，内嵌江汉关音频 |
| voice_data | `0x410000` | `0x300000` | 只读 ESP-TTS「小乐」音库 |
| radio_wifi | `0x7E0000` | `0x006000` | 旧收音机 Wi-Fi 配置迁移来源 |

当前样机在 2026-11-28 晚间烧录了江汉关录音提取版，串口启动 ELF 前缀为 `82cf295dc`，已进入主菜单并用阿里云 SNTP 同步。应用大小 3,698,144 字节，factory 余量 430,624 字节（约 10%）。烧录前读取设备分区表并与构建文件逐字节核对，本次只写应用并通过 esptool 哈希校验。

| 本地文件 | SHA-256 |
| --- | --- |
| `build/jianghan-audio/jc02-extracted-tested.bin`（实测应用存档） | `58a6c64946acee8f6bf068b4e227a6d2495ca6477798598a834f9c0b4afb380c` |
| `build/jianghan-audio/jc02-extracted-tested.elf`（实测 ELF 存档） | `82cf295dc77bf7e98c2128d3a18a0c43a887a6802dc25edf0fcccc9f1a9ee23f` |
| `build/jianghan-audio/jc02-raw-rollback.bin`（未降噪版） | `9fe5b0ef1a5a7f1df434febf287ca92521db2882a8e4df8719f83fadc360bf7e` |
| `build/jianghan-audio/chime-extracted-tested.bin`（提取版音频存档） | `6a425850a098b79a0a7e028d27fa9fc10dd907944f86c4d5ba3f945914811e42` |
| `build/tts-xiaole/esp_tts_voice_data_xiaole.dat` | `e4aaadc1566b984e3ffc47f654ff52ed3fb8f5af420ffb187bd8a8741706d382` |

上表摘要用于识别实测产物。当前仓库默认素材已更新为合成钟声和原创相册样片，构建输出与上表的试验镜像不同。样机仍运行先前的提取版。

未降噪回退镜像仅对应当前自研分区布局中的 `0x020000` 应用。恢复出厂固件应使用原机整片备份和本页开头的整片校验流程。两种备份用途不同。

## 验证记录

| 日期 | 独立验证 |
| --- | --- |
| 2026-10-08 | 7 MiB PSRAM 测试、ES8311 扬声器提示音与麦克风采样、LCD 五色与网格、三键按下释放、ADC、Wi-Fi/BLE 扫描。原固件完整恢复 |
| 2026-10-09 | microSD 读取、写入、重挂载校验，内置 RTC 深睡眠唤醒。原固件完整恢复 |
| 2026-11-22 | 上板验证 Wi-Fi 直连 CNR 经济之声及 48 kHz 音频输出。后续版本验证了音量更新和屏幕写入 |
| 2026-11-23 | 完整备份 16 MiB Flash 并与设备校验后，烧录 ESP-IDF 交互固件。串口记录了启动封面、主菜单、三键切换、收音机、相册、小智 AI、亮度与音量设置，以及配网热点启动。修正了未联网时反复查询 RSSI 的日志，更新应用并复验启动、菜单布局切换、热点启动与退出，以及约 30 秒后自动进入待机时钟、背光降至 75%。 |
| 2026-11-28 收音机、授时 | 实机验证三台播放、切台、重播和快捷音量。经济之声实体键试听中调节、确认返回均未打断直播。阿里云主用与腾讯云故障注入备用均完成同步。 |
| 2026-11-28 小智 AI | 初版连接后出现 `LoadProhibited` 重启。修复后正常对话，沿用既有绑定。用户确认能听到真实回复、连续对话、静默回待命后重新开始，以及返回收音机播放。串口和实机确认快捷音量、局域网和公网 IP 工具调用及 IPIP 版可播报。 |
| 2026-11-28 江汉关原始版 | 写入新分区表、应用和「小乐」音库，三段均通过哈希校验。ELF 前缀 `05842653a`。21 点试听从串口时间 29.023 秒到 98.443 秒，约 69.4 秒。用户确认能播，听感待调整。 |
| 2026-11-28 江汉关提取版 | 仅更新应用。第一次试听退出页面，第二次从串口时间 132.483 秒到 201.903 秒，完整播放约 69.4 秒，对应旋律与九下钟声。用户反馈底噪减少，钟声或余韵不够自然。 |

原始版的写入及试听日志为 `build/jianghan-audio/raw-chime-flash.log` 和 `raw-chime-device.log`。提取版为同目录的 `extracted-chime-flash.log`、`extracted-chime-device.log` 和 `extracted-chime-device-followup.log`。小智历次设备日志在本机项目归档的 `device-tests/`。上述原始记录与设备标识、网络数据一并保留在本地。
