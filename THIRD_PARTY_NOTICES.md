# 许可证与第三方来源

JC‑02 自研代码、项目文档和本项目制作的素材采用根目录的 MIT 许可证。下列第三方代码、依赖和素材继续适用各自的许可。发布源代码或固件包时，随附相关版权声明和许可文本。[项目许可证](LICENSE)

## 随仓库提供的第三方内容

| 内容 | 来源和许可 |
| --- | --- |
| 小智协议与音频服务 | 基于 `xiaozhi-esp32` v2.6.0（`4de00ae`）适配 MQTT＋UDP、WebSocket 及音频任务。保留上游 MIT 版权声明和许可。JC‑02 自有界面、按键和板级音频驱动独立维护。[上游源码](https://github.com/78/xiaozhi-esp32/tree/v2.6.0) · [随仓库保留的许可](main/voice/protocol/LICENSE) · [适配说明](docs/voice-and-chime.md) |
| GC9309NA LCD 驱动 | 来自官方小智 v2.2.4 的 `jiuchuan-s3` 板卡，带 Espressif 版权声明，使用 Apache‑2.0。[驱动源码](main/board/esp_lcd_panel_gc9301.c) · [许可文本](main/board/LICENSE-APACHE-2.0.txt) |
| QR Code generator | Project Nayuki QR Code generator v1.8.0，MIT 声明保留在 C 源码和头文件中。[源码与声明](main/vendor/qrcodegen.c) |
| Web 相册 GIF 解码 | `gifuct-js` 2.1.2 和 `js-binary-schema-parser` 2.0.3，由 esbuild 0.25.12 合为离线浏览器脚本。两个组件使用相同的 MIT 版权声明。[GIF 解码](https://github.com/matt-way/gifuct-js) · [二进制解析](https://github.com/matt-way/jsBinarySchemaParser) · [许可文本](main/vendor/LICENSE-gifuct.txt) |
| Noto Sans CJK SC | 菜单字形及小智字幕位图源自 Noto Sans CJK SC Regular，© 2014–2021 Adobe，采用 SIL OFL 1.1。[上游字体](https://github.com/notofonts/noto-cjk/tree/Sans2.004/Sans/OTF/SimplifiedChinese) · [许可文本](main/assets/OFL-1.1.txt) |

## 构建时取得的依赖

确切版本以组件锁文件为准。打包固件时附上实际使用依赖的 `LICENSE`、随附的 `NOTICE` 和适用的组件声明。ESP-IDF 自身的组件可能有独立的许可声明。[组件锁文件](dependencies.lock)

| 依赖 | 许可与文本位置 |
| --- | --- |
| ESP-IDF 5.5.3 | 框架使用 Apache‑2.0。附上 ESP-IDF 根目录许可证及实际使用的组件许可声明。[ESP-IDF 许可](https://github.com/espressif/esp-idf/blob/v5.5.3/LICENSE) |
| `78/esp-ml307`、`78/uart-uhci`、`espressif/esp_codec_dev` | Apache‑2.0。以组件包内的许可为准。`uart-uhci` 的组件清单声明 Apache‑2.0。[Apache‑2.0 文本](main/board/LICENSE-APACHE-2.0.txt) |
| `espressif/esp_audio_codec`、`espressif/esp_audio_effects`、`espressif/gmf_fft` | Espressif Modified MIT。各组件包的 `LICENSE` 包含 Espressif 产品使用限制及各自版权声明。 |
| ESP-TTS ESP32‑S3 库与「小乐」音库 | 固定为 `esp-sr` 提交 `78a923d`。准备脚本校验并保存 Espressif 许可证。音库单列在固件烧录清单中。发布包需附上本次构建目录的 `tts-xiaole/LICENSE`。[准备脚本](tools/prepare_tts.py) · [上游许可](https://raw.githubusercontent.com/espressif/esp-sr/78a923d29a45e4e1433b909d3da12ab5b0f994fc/LICENSE) |

小智官网账号、设备绑定和云端对话服务仍适用服务提供方的条款。代码许可证覆盖仓库中相应的代码。

## 项目素材与试验记录

- **默认报时音源**由项目脚本合成《威斯敏斯特》整点旋律和单次敲点。可从源码重建当前内嵌资源。[合成脚本](tools/generate_chime_audio.py)
- **内置相册**包含可重建的原创高山湖泊、金盏花和轨道动图。[相册生成脚本](tools/generate_demo_album.py)
- **界面演示与硬件照片**由本项目生成或拍摄。界面示例使用 Noto 位图字形，并采用示例字幕和状态。[界面说明](docs/firmware-ui.md) · [LCD 实拍记录](docs/display.md)
- **江汉关街边录音**用于此前的本地实机试验。未经确认再分发授权的录音和剪辑已从当前默认音源替换，原文件及试验固件保留在被 Git 忽略的构建目录。此前提交中已有现场录音的提取版，更新当前文件不会删除旧 Git 对象。[素材与实测记录](docs/voice-and-chime.md#江汉关音源迭代)
