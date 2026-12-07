# 导航语音提示 / Turn prompts

九段提示音：单声道、16 位有符号小端 PCM、22050 Hz。

| 文件 | 内容 |
|---|---|
| `km_left` / `km_right` | “一公里，左转／右转” |
| `m500` `m200` `m100` `m50` `m10` | 只播报距离 |
| `left` / `right` | 立即左转／右转 |

**仓库里的 `.pcm` 都是 0.1 秒静音占位文件。** macOS 系统语音的许可只允许个人非商业使用，
所以开源仓库不附带合成好的语音。在自己的 Mac 上运行下面的命令即可生成真实语音（需要安装
“婷婷 / Tingting” 中文语音），然后重新编译固件：

```sh
python3 tools/generate_nav_audio.py
```

你也可以换成任何你有权使用的录音，只要格式相同即可。音频嵌入在固件 Flash 中，
以 512 字节为单位送到 ES8311 编解码器，不占用额外的堆内存。

---

The committed `.pcm` files are 0.1 s silent placeholders (macOS voices are
licensed for personal, non-commercial use only). Run
`python3 tools/generate_nav_audio.py` on your own Mac to synthesise real
prompts, or drop in any mono s16le 22.05 kHz clips you have rights to.
