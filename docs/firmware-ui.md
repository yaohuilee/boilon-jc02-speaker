# JC-02 固件交互

固件沿用原型的 240 × 296 LCD、216 × 216 中心区域、深蓝和暖米色配色。上键确认，中键向左或向前，下键向右或向后。菜单按所选的四宫格、九宫格或跑马灯显示，收音机固定使用跑马灯。

| 路径 | 当前行为 |
| --- | --- |
| 开机 → 主菜单 | 显示约一秒品牌封面。菜单显示 Wi-Fi 状态、电池估计值、音量图标和时间。首次联网前用横线显示未知时间。 |
| 收音机 | 跑马灯浏览经济之声、中国之声和音乐之声。短按上键播放、切台或停止。长按上键约 0.65 秒打开音量浮层，中键减、下键加，每次 10 个百分点，立即生效。短按上键保存并返回，播放和选台焦点继续保留。收音机播放进入待机后也可长按上键直接调音量。 |
| 本地音乐 | 功能入口和返回路径已接入。microSD 曲目扫描和播放待接入。 |
| 小智 AI | 上键开始或结束，状态依次显示聆听、思考、回复。下键返回。当前版本使用本地状态演示。 |
| 相册 | 内置两张静态图片和一段动画。中键、下键切换。相册设置支持固定选择、轮播间隔和独立背光。动态文件上传与解码待接入。 |
| 时钟与待机 | 主菜单进入时钟保持当前亮度。自动时钟待机按 75% 背光显示。待机相册使用独立亮度。任意键回到原位置。支持数字钟、指针钟、12/24 小时、秒、日期与星期。 |
| 屏幕亮度与音量 | 中键减、下键加，每次 10 个百分点。上键确认返回。屏幕背光实时生效，收音机使用已保存的音量，0% 时静音。 |
| 配置网络 | 进入后启动使用临时密码的 WPA2 热点。手机连接屏幕上的热点后，扫网址二维码打开配网页。完成连接时保存 Wi-Fi 配置。取得 IP 后在后台通过 SNTP 授时，首选 `ntp.aliyun.com`，失败后尝试 `ntp.tencent.com`，默认每小时同步。界面采用北京时间。 |
| Web 配置 | 已联网时启动局域网 HTTP 登录页，屏幕显示 IP、端口、二维码和六位登录码。登录码每分钟更新，返回时服务关闭。后台目前只验证登录，编辑和上传待接入。 |
| 整点报时、闹钟、语音提示 | 可配置报时方式和总开关。闹钟、提示支持查看示例记录，时钟显示对应图标和示例的下一次时间。真实调度、音频与后台编辑待接入。 |
| 重启与关机 | 先确认再执行。关机使用屏幕熄灭后的深睡眠，顶部键触发唤醒。 |

配网与 Web 配置期间暂停待机计时，退出后重新计时。电量百分比由样机分压系数和校准 ADC 推算，暂未标定容量曲线。

## 模块

- `main/ui.c` 管理页面、焦点、按键和定时转换，独立于 ESP-IDF。
- `main/render.c` 将逻辑页面绘制到 RGB565 帧缓冲。
- `main/board/` 驱动 LCD、实体按键、电池 ADC、背光和电源保持。
- `main/network.c` 提供 STA/AP、联网授时、页面级 HTTP 服务和二维码。
- `main/radio.c` 使用独立的 HLS 下载与音频输出任务，缓冲 TS 分片并通过 ES8311 播放 48 kHz 双声道 PCM。
- `main/app_main.c` 连接三键采样、NVS 设置、状态机和硬件。

## 电脑上验证

在仓库根目录执行。测试程序也可接受一个已存在的目录，把关键页面的实际绘制结果保存为 PPM。

```sh
mkdir -p build/host
cc -std=gnu11 -Wall -Wextra -Imain tests/ui_flow.c main/ui.c main/render.c -lm -o build/host/ui_flow
build/host/ui_flow build/host
```

在 Windows 的 x64 Developer Command Prompt 中：

```bat
if not exist build\host mkdir build\host
cd build\host
cl /nologo /std:c11 /utf-8 /D_CRT_SECURE_NO_WARNINGS /W4 /I..\..\main ..\..\tests\ui_flow.c ..\..\main\ui.c ..\..\main\render.c /Fe:ui_flow.exe
ui_flow.exe .
```

## 资源来源

- 显示驱动复用此前样机验证使用的 GC9309NA 代码，保留源文件许可。见[原板卡驱动](https://github.com/78/xiaozhi-esp32/blob/v2.2.4/main/boards/jiuchuan-s3/esp_lcd_panel_gc9301.c)和 [Apache-2.0](../main/board/LICENSE-APACHE-2.0.txt)。
- 字形由 [Noto Sans CJK SC Regular](https://github.com/notofonts/noto-cjk/tree/Sans2.004/Sans/OTF/SimplifiedChinese) 生成，© 2014–2021 Adobe，遵循 [SIL OFL 1.1](../main/assets/OFL-1.1.txt)。从本地字体和原型相册再生成时使用 `tools/generate_ui_assets.py` 和 Pillow。
- 二维码使用 [Project Nayuki QR Code generator v1.8.0](https://github.com/nayuki/QR-Code-generator/tree/v1.8.0/c)，MIT 许可证保留在源文件。
