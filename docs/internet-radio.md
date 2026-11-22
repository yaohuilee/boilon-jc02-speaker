# 网络电台播放验证

2026-11-22，测试固件用 JC-02 自带的 2.4 GHz Wi-Fi 直接从央广拉流。使用的 **CNR 经济之声**入口为 `http://ngcdn002.cnr.cn/live/jjzs/index.m3u8`。当日电脑端确认 HLS 媒体列表约每 10 秒一片，MPEG-TS 中为 **AAC-LC、48 kHz、双声道**。直播地址和编码可能随服务调整。[广播源清单](https://github.com/qist/tvbox/blob/master/radio.txt) · [M3U 清单](https://github.com/fanmingming/live/blob/main/radio/m3u/index.m3u)

## 设备侧播放链路

ESP32-S3 通过 Wi-Fi 获取播放列表和分片，以 PSRAM 缓冲。设备本地解封装和解码，再用 I²S 向 ES8311 发送 16 位 PCM。首轮以 80% 音量验证了约 40 秒的连续 PCM 输出，随后将开机音量改为 50%，并增加屏幕刷新和按键控制。

| 控制 | 样机行为 |
| --- | --- |
| 开机 | 音量设为 50%，LCD 写入当前百分比 |
| 中键 | 短按减 10 个百分点 |
| 底键 | 按下加 10 个百分点 |
| 顶部按键 | 当前播放逻辑未绑定动作 |

实机串口记录到音量变化和继续播放。该记录覆盖数字音频输出和 LCD 写入，扬声器听感、屏幕目视效果与长期稳定性仍需要现场验证。

## 电台目录参考

可从社区 M3U 或 TXT 清单按台名交叉核对，也可通过 Radio Browser 按地区查询。筛选后应实测目标网络上的源地址、编码和重连行为，并记录验证日期。[Radio Browser API](https://docs.radio-browser.info/) · [央广云听](https://www.radio.cn/)
