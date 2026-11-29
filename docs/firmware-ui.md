# JC-02 固件交互

固件沿用原型的 240 × 296 LCD、216 × 216 中心区域、深蓝和暖米色配色。上键确认，中键向左或向前，下键向右或向后。菜单按所选的四宫格、九宫格或跑马灯显示，收音机固定使用跑马灯。

| 路径 | 当前行为 |
| --- | --- |
| 开机 → 主菜单 | 显示约一秒品牌封面。菜单显示 Wi-Fi 状态、电池估计值、音量图标和时间。设备时间无效时用横线显示。 |
| 收音机 | 跑马灯浏览经济之声、中国之声和音乐之声。短按上键播放、切台或停止。长按上键约 0.65 秒打开音量浮层，中键减、下键加，每次 10 个百分点，立即生效。短按上键保存并返回，播放和选台焦点继续保留。收音机播放进入待机后也可长按上键直接调音量。 |
| 本地音乐 | 进入时扫描 FAT 格式 microSD 卡的根目录和子目录，最多列出 64 首 MP3。跑马灯显示文件名，中键和下键浏览，短按上键播放、切曲或停止。长按上键调整音量。曲目播完后停止，可在「重新扫描」刷新列表。 |
| 小智 AI | 联网后使用已绑定的小智服务。短按上键开始，聆听中短按上键结束本轮输入，下键退出。显示待命、连接、聆听、思考、回复及识别与回复字幕。回复播完自动恢复聆听。长按上键可调音量。详见[语音与报时](voice-and-chime.md)。 |
| 相册 | 内置两张原创静态图片和一段原创动画。也可用 Web 配置上传 JPEG、PNG 和 GIF 至 microSD。中键、下键切换。浏览时长按上键，可确认把当前照片设为固定待机图片。短按上键返回。相册设置支持固定选择、轮播间隔和独立背光。 |
| 时钟与待机 | 主菜单进入时钟保持当前亮度。自动时钟待机按设定亮度的 75% 显示，等待时间可选 15、30、60、120、300 秒或关闭。待机相册使用独立亮度。按键回到原位置。时钟支持大字数字钟、带 12/3/6/9 的指针钟、12/24 小时、秒、日期和星期。关闭秒后数字钟只显示到分钟。 |
| 屏幕亮度与音量 | 中键减、下键加，每次 10 个百分点。上键确认返回。亮度和音量实时预览并保存，0% 时扬声器静音。收音机、小智、报时和闹钟共用音频驱动。 |
| 配置网络 | 进入后启动使用临时密码的 WPA2 热点。手机连接屏幕上的热点后，扫网址二维码打开配网页。完成连接时保存 Wi-Fi 配置。取得 IP 后在后台通过 SNTP 授时，首选 `ntp.aliyun.com`，失败后尝试 `ntp.tencent.com`，默认每小时同步。界面采用北京时间。 |
| Web 配置 | 已联网时启动局域网 HTTP 登录页，屏幕显示 IP、端口、二维码和六位登录码。登录码每分钟更新，已经登录的浏览器可以管理闹钟、语音提示和相册，直到机身退出 Web 配置，服务和会话一起关闭。 |
| 整点报时 | 按北京时间触发。语音模式用乐鑫 ESP-TTS「小乐」在设备上离线合成，全天整点播报。江汉关模式于 08:00–12:00 和 14:00–21:00 的整点先奏《威斯敏斯特》，再按 12 小时制敲点。仓库默认采用合成钟声。设置中可试听，启用后时钟显示铃铛。 |
| 闹钟 | 在 Web 配置新增、编辑或删除最多 8 组闹钟，可设名称、时间、一次性日期或每周重复日，以及单组开关。规则写入 NVS。机身提供总开关、分页列表和详情。在详情选「开启」或「关闭」可切换单组，时钟随即更新下一次响铃时间。关闭或删除该组会取消其待响的 5 分钟再响。 |
| 语音提示 | 在 Web 配置新增、编辑或删除最多 8 组提示，设置普通话播报内容、重复日、固定时间或循环时段，以及单组开关。机身提供总开关、分页列表和单组开关，时钟随即更新下一次提示时间。开关不修改已配置的时间、重复规则和播报文字。 |
| 重启与关机 | 先确认再执行。关机使用屏幕熄灭后的深睡眠，顶部键触发唤醒。 |

### microSD 相册

1. 在设备打开「系统设置 → Web 配置」，用浏览器打开屏幕上的地址并输入六位登录码，然后选择「相册」。
2. 选择 JPEG、PNG 或 GIF，可先预览，再上传。已上传的照片可在列表预览或删除。单张原图最多 2 MiB，GIF 最多 60 帧，microSD 最多存 16 张上传图片，设备的内置样片也可继续浏览。
3. 在设备的「相册」用中键和下键切换。浏览时长按上键，确认后待机内容会切到相册，播放方式切到当前图片固定显示。想改成轮播，可到「相册设置」切换。

浏览器将图片等比适配到 180 × 180 像素。设备在 microSD 根目录的 `photos` 目录按图片存储 `.jca` 文件，每个文件包含原图、文件名和设备播放所需的帧。Web 预览返回原图，设备按帧读取 GIF，动画和轮播间隔分别计时。固定图片按相册 ID 保存。进入待机时如果 microSD 未插入或固定图片已删除，设备会显示之前选中的内置样片。

配网与 Web 配置期间暂停待机计时，退出后重新计时。公共顶栏显示 Wi-Fi、页名和电池。电池按估算电量填充，数字居中。公共底栏左侧为音量，时间居中，小智页右下显示会话状态。电量由样机分压系数和校准 ADC 推算，容量曲线待标定。

闹钟和语音提示按北京时间运行。音箱授时成功后，断网时仍可按设备时钟触发。响铃时待机屏幕恢复正常亮度，按系统音量播放本地铃声。上键结束响铃，下键从按下时起延后 5 分钟再响，一分钟无操作会自动停止。稍后再响保留到本次运行结束。同一分钟的多组闹钟合响一次，界面显示列表中第一组。响铃优先于直播、小智会话、语音提示和整点报时。关机深睡期间无法触发，开机授时后也不会补播错过的提醒。

语音提示间隔为 0 时在所选星期的开始时间播报一次，间隔大于 0 时从开始时间每隔指定分钟播报，直到结束时间。跨午夜时，重复日以开始当天为准。语音播报使用设备内的 ESP‑TTS「小乐」，与整点报时共用播放任务。同一时刻先处理整点报时，再按列表顺序处理语音提示。若扬声器被闹钟、收音机或小智占用，待播提示最长等待 30 秒。播放中被更高优先级的音频打断时结束本次播报。

## 功能验收与待办

| 已验证或可用 | 仍待完成或验收 |
| --- | --- |
| 三键导航、三种布局、时钟和相册待机、亮度与音量、热点启停。实机确认短按上键从深睡唤醒并重新联网 | 手机扫码配网与 Web 登录的端到端复测 |
| 三路央广直播、快捷音量、对时主备、真实小智对话及设备工具 | 更长时间的网络重连、音频稳定性和复合场景回归 |
| 整点调度主机测试、报时试听、江汉关录音两版实机播放 | 实际跨整点、待机报时、音频占用冲突以及「小乐」实机播报听感 |
| JPEG、PNG、GIF 的 Web 上传、原图预览、删除，内置和上传图片的切换、固定待机及轮播，重启后恢复固定图片。用 USB 模拟按键实测相册浏览中长按设置待机图 | 更换 microSD 后的相册目录识别与长时间 GIF 播放的屏幕观感 |
| 闹钟和语音提示的时间边界、跨午夜及界面主机测试。实机已验证 Web 持久化、待机响铃、5 分钟再响、离线语音播放及直播占用时延迟跳过。机身的单组开关已验证 Web 同步、时钟更新与重启保留。已复测授时后断网、与小智聆听和整点语音报时撞点。现场确认闹钟打断小智回复时正常响铃、没有爆音，停铃后可再次对话 | 单独试听的铃声和中文播报清晰度反馈。断网首测未触发，后续复测见[验收记录](bring-up.md#2026-11-29-断网与音频撞点复测) |
| 实机通过 microSD 扫描、44.1 kHz 双声道及 32 kHz 单声道 MP3 播放。USB 模拟按键确认跑马灯选曲、启停和音量调节。现场确认中文显示正常，调音量和确认时音乐持续播放 | 本地音乐与闹钟等功能的实机音频切换。[本地音乐验收](bring-up.md#2026-11-29-microsd-本地音乐验收) |

## 模块

- `main/ui.c` 管理页面、焦点、按键和定时转换，独立于 ESP-IDF。
- `main/render.c` 将逻辑页面绘制到 RGB565 帧缓冲。
- `main/board/` 驱动 LCD、实体按键、电池 ADC、背光和电源保持。
- `main/board/audio.c` 统一 ES8311 的占用、音量、输入输出和小智播放完成等待。
- `main/network.c` 提供 STA/AP、联网授时、页面级 HTTP 服务和二维码。
- `main/radio.c` 使用独立的 HLS 下载与音频输出任务，缓冲 TS 分片并通过 ES8311 播放 48 kHz 双声道 PCM。
- `main/music.c` 在后台挂载 microSD 和扫描曲目，流式解码 MP3，并将单声道或原始采样率转换为 ES8311 使用的 48 kHz 双声道 PCM。
- `main/voice/` 包含小智绑定、连接、音频服务、会话与 MCP 工具。
- `main/chime_schedule.c` 判断整点边界和允许时段，`main/chime.c` 调度报时并播放钟声，`main/local_tts.c` 流式合成普通话。
- `main/alarm_schedule.c` 计算闹钟和语音提示的触发时间，`main/alarm_store.c` 管理持久化规则，`main/alarm_sound.c` 通过共用音频驱动播放铃声。
- `main/app_main.c` 连接三键采样、NVS 设置、状态机和硬件。

## 电脑上验证

在仓库根目录执行。测试程序也可接受一个已存在的目录，把关键页面的实际绘制结果保存为 PPM。

```sh
mkdir -p build/host
cc -std=gnu11 -Wall -Wextra -Imain tests/ui_flow.c main/ui.c main/render.c main/alarm_schedule.c -lm -o build/host/ui_flow
build/host/ui_flow build/host
cc -std=c11 -Wall -Wextra -Imain tests/chime_schedule_test.c main/chime_schedule.c -o build/host/chime_schedule
build/host/chime_schedule
cc -std=c11 -Wall -Wextra -Imain tests/alarm_schedule_test.c main/alarm_schedule.c -o build/host/alarm_schedule
build/host/alarm_schedule
```

在 Windows 的 x64 Developer Command Prompt 中：

```bat
if not exist build\host mkdir build\host
cd build\host
cl /nologo /std:c11 /utf-8 /D_CRT_SECURE_NO_WARNINGS /W4 /I..\..\main ..\..\tests\ui_flow.c ..\..\main\ui.c ..\..\main\render.c ..\..\main\alarm_schedule.c /Fe:ui_flow.exe
ui_flow.exe .
cl /nologo /std:c11 /utf-8 /W4 /I..\..\main ..\..\tests\chime_schedule_test.c ..\..\main\chime_schedule.c /Fe:chime_schedule_test.exe
chime_schedule_test.exe
cl /nologo /std:c11 /utf-8 /W4 /I..\..\main ..\..\tests\alarm_schedule_test.c ..\..\main\alarm_schedule.c /Fe:alarm_schedule_test.exe
alarm_schedule_test.exe
```

## 资源来源

- 显示驱动复用此前样机验证使用的 GC9309NA 代码，保留源文件许可。见[原板卡驱动](https://github.com/78/xiaozhi-esp32/blob/v2.2.4/main/boards/jiuchuan-s3/esp_lcd_panel_gc9301.c)和 [Apache-2.0](../main/board/LICENSE-APACHE-2.0.txt)。
- 字形由 [Noto Sans CJK SC Regular](https://github.com/notofonts/noto-cjk/tree/Sans2.004/Sans/OTF/SimplifiedChinese) 生成，© 2014–2021 Adobe，遵循 [SIL OFL 1.1](../main/assets/OFL-1.1.txt)。从本地字体和原型相册再生成时使用 `tools/generate_ui_assets.py` 和 Pillow。
- 二维码使用 [Project Nayuki QR Code generator v1.8.0](https://github.com/nayuki/QR-Code-generator/tree/v1.8.0/c)，MIT 许可证保留在源文件。
- 默认相册和钟声为本项目生成素材，可分别用 `tools/generate_demo_album.py` 和 `tools/generate_chime_audio.py` 重建。小智上游代码、字体和其他第三方依赖沿用各自许可。[许可证与第三方来源](../THIRD_PARTY_NOTICES.md)
