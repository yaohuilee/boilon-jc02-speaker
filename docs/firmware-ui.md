# JC-02 固件交互

固件沿用原型的 240 × 296 LCD、216 × 216 中心区域、深蓝和暖米色配色。上键确认，中键向左或向前，下键向右或向后。菜单按所选的四宫格、九宫格或跑马灯显示，收音机固定使用跑马灯。

| 路径 | 当前行为 |
| --- | --- |
| 开机 → 主菜单 | 显示约一秒品牌封面。菜单显示 Wi-Fi 状态、电池估计值、音量图标和时间。设备时间无效时用横线显示。 |
| 收音机 | 跑马灯浏览经济之声、中国之声和音乐之声。短按上键播放、切台或停止。长按上键约 0.65 秒打开音量浮层，中键减、下键加，每次 10 个百分点，立即生效。短按上键保存并返回，播放和选台焦点继续保留。收音机播放进入待机后也可长按上键直接调音量。 |
| 本地音乐 | 功能入口和返回路径已接入。microSD 曲目扫描和播放待接入。 |
| 小智 AI | 联网后使用已绑定的小智服务。短按上键开始，聆听中短按上键结束本轮输入，下键退出。显示待命、连接、聆听、思考、回复及识别与回复字幕。回复播完自动恢复聆听。长按上键可调音量。详见[语音与报时](voice-and-chime.md)。 |
| 相册 | 内置两张原创静态图片和一段原创动画。中键、下键切换。相册设置支持固定选择、轮播间隔和独立背光。动态文件上传与解码待接入。 |
| 时钟与待机 | 主菜单进入时钟保持当前亮度。自动时钟待机按设定亮度的 75% 显示，等待时间可选 15、30、60、120、300 秒或关闭。待机相册使用独立亮度。按键回到原位置。时钟支持大字数字钟、带 12/3/6/9 的指针钟、12/24 小时、秒、日期和星期。关闭秒后数字钟只显示到分钟。 |
| 屏幕亮度与音量 | 中键减、下键加，每次 10 个百分点。上键确认返回。亮度和音量实时预览并保存，0% 时扬声器静音。收音机、小智和报时共用音频驱动。 |
| 配置网络 | 进入后启动使用临时密码的 WPA2 热点。手机连接屏幕上的热点后，扫网址二维码打开配网页。完成连接时保存 Wi-Fi 配置。取得 IP 后在后台通过 SNTP 授时，首选 `ntp.aliyun.com`，失败后尝试 `ntp.tencent.com`，默认每小时同步。界面采用北京时间。 |
| Web 配置 | 已联网时启动局域网 HTTP 登录页，屏幕显示 IP、端口、二维码和六位登录码。登录码每分钟更新，返回时服务关闭。后台目前只验证登录，编辑和上传待接入。 |
| 整点报时 | 按北京时间触发。语音模式用乐鑫 ESP-TTS「小乐」在设备上离线合成，全天整点播报。江汉关模式于 08:00–12:00 和 14:00–21:00 的整点先奏《威斯敏斯特》，再按 12 小时制敲点。仓库默认采用合成钟声。设置中可试听，启用后时钟显示铃铛。 |
| 闹钟、语音提示 | 支持查看示例记录，时钟显示对应图标和示例的下一次时间。真实调度、音频与后台编辑待接入。 |
| 重启与关机 | 先确认再执行。关机使用屏幕熄灭后的深睡眠，顶部键触发唤醒。 |

配网与 Web 配置期间暂停待机计时，退出后重新计时。公共顶栏显示 Wi-Fi、页名和电池。电池按估算电量填充，数字居中。公共底栏左侧为音量，时间居中，小智页右下显示会话状态。电量由样机分压系数和校准 ADC 推算，容量曲线待标定。

## 功能验收与待办

| 已验证或可用 | 仍待完成或验收 |
| --- | --- |
| 三键导航、三种布局、时钟和相册待机、亮度与音量、热点启停 | 手机扫码配网与 Web 登录的端到端复测，以及当前固件深睡唤醒复测 |
| 三路央广直播、快捷音量、对时主备、真实小智对话及设备工具 | 更长时间的网络重连、音频稳定性和复合场景回归 |
| 整点调度主机测试、报时试听、江汉关录音两版实机播放 | 实际跨整点、待机报时、音频占用冲突以及「小乐」实机播报听感 |
| 相册浏览、内置样片、亮度和轮播 | 图片和 GIF 上传、外部素材保存与解码 |
| 闹钟、语音提示开关、示例记录、时钟角标与示例时间 | 多组闹钟、固定时间或时段循环语音提醒、真实下次触发时间和 Web 配置 |
| microSD 硬件已独立验证，主菜单有本地音乐入口 | 曲目扫描、媒体解码与播放 |

## 模块

- `main/ui.c` 管理页面、焦点、按键和定时转换，独立于 ESP-IDF。
- `main/render.c` 将逻辑页面绘制到 RGB565 帧缓冲。
- `main/board/` 驱动 LCD、实体按键、电池 ADC、背光和电源保持。
- `main/board/audio.c` 统一 ES8311 的占用、音量、输入输出和小智播放完成等待。
- `main/network.c` 提供 STA/AP、联网授时、页面级 HTTP 服务和二维码。
- `main/radio.c` 使用独立的 HLS 下载与音频输出任务，缓冲 TS 分片并通过 ES8311 播放 48 kHz 双声道 PCM。
- `main/voice/` 包含小智绑定、连接、音频服务、会话与 MCP 工具。
- `main/chime_schedule.c` 判断整点边界和允许时段，`main/chime.c` 调度报时并播放钟声，`main/local_tts.c` 流式合成普通话。
- `main/app_main.c` 连接三键采样、NVS 设置、状态机和硬件。

## 电脑上验证

在仓库根目录执行。测试程序也可接受一个已存在的目录，把关键页面的实际绘制结果保存为 PPM。

```sh
mkdir -p build/host
cc -std=gnu11 -Wall -Wextra -Imain tests/ui_flow.c main/ui.c main/render.c -lm -o build/host/ui_flow
build/host/ui_flow build/host
cc -std=c11 -Wall -Wextra -Imain tests/chime_schedule_test.c main/chime_schedule.c -o build/host/chime_schedule
build/host/chime_schedule
```

在 Windows 的 x64 Developer Command Prompt 中：

```bat
if not exist build\host mkdir build\host
cd build\host
cl /nologo /std:c11 /utf-8 /D_CRT_SECURE_NO_WARNINGS /W4 /I..\..\main ..\..\tests\ui_flow.c ..\..\main\ui.c ..\..\main\render.c /Fe:ui_flow.exe
ui_flow.exe .
cl /nologo /std:c11 /utf-8 /W4 /I..\..\main ..\..\tests\chime_schedule_test.c ..\..\main\chime_schedule.c /Fe:chime_schedule_test.exe
chime_schedule_test.exe
```

## 资源来源

- 显示驱动复用此前样机验证使用的 GC9309NA 代码，保留源文件许可。见[原板卡驱动](https://github.com/78/xiaozhi-esp32/blob/v2.2.4/main/boards/jiuchuan-s3/esp_lcd_panel_gc9301.c)和 [Apache-2.0](../main/board/LICENSE-APACHE-2.0.txt)。
- 字形由 [Noto Sans CJK SC Regular](https://github.com/notofonts/noto-cjk/tree/Sans2.004/Sans/OTF/SimplifiedChinese) 生成，© 2014–2021 Adobe，遵循 [SIL OFL 1.1](../main/assets/OFL-1.1.txt)。从本地字体和原型相册再生成时使用 `tools/generate_ui_assets.py` 和 Pillow。
- 二维码使用 [Project Nayuki QR Code generator v1.8.0](https://github.com/nayuki/QR-Code-generator/tree/v1.8.0/c)，MIT 许可证保留在源文件。
- 默认相册和钟声为本项目生成素材，可分别用 `tools/generate_demo_album.py` 和 `tools/generate_chime_audio.py` 重建。小智上游代码、字体和其他第三方依赖沿用各自许可。[许可证与第三方来源](../THIRD_PARTY_NOTICES.md)
