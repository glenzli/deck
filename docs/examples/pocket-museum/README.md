# 口袋博物馆 · Pocket Museum

[简体中文](#简体中文) · [English](#english)

## 简体中文

提灯狐替人引路，撑伞鲸收集雨声，织星蛾把星星连成线。六张虚构生物图鉴卡共用
[一张 SVG 外框](frame.svg)。[卡组清单](cards.json)把每张卡的中英文名、编号、备注和配色
与[六幅原创插图](artwork/)对应起来。插图没有烘焙卡片文字。整套示例可以离线使用。

1. 保持这个文件夹的结构，在 Deck 选择**从模板开始…**，选中 `cards.json`，新建一个项目。
   直接选 `frame.svg` 只会创建一张样卡。
2. 在**内容**中选提灯狐，把英文名称改成 `Little Lantern`。等预览更新后改回 `Lantern Fox`，
   切到撑伞鲸再切回来，确认修改已保存。点配色色块可更换外框颜色。
3. 保持每张卡一份，点顶栏打印图标。选择 **A4、5 毫米边距、仅打印正面、多卡混排 · 按各自份数**，
   再选 **2 × 3**。确认预览为一页六张，导出到项目外的新 PDF 文件。
4. 快捷拼版按纸张可用空间缩放，卡片约为 68.4 × 95.4 毫米。打印时选 **100%／原始尺寸**。
   若需要外框声明的 76 × 106 毫米，改用固定尺寸排版，六张卡将需要多页。

主 README 的截图用了 10 毫米边距。在「会话」选「整套」可先预检，再打开打印预览调整边距。

[中文工作台](../../screenshots/pocket-museum-codex-zh.png) · [中文拼版](../../screenshots/pocket-museum-codex-print-zh.png)

## English

The Lantern Fox guides lost travelers, the Umbrella Whale collects rain, and the Stitchlight Moth
connects the stars. The [manifest](cards.json) binds six [original illustrations](artwork/) to
[one SVG frame](frame.svg). Names, numbers, notes and palette assignments stay editable. The
fictional collection works offline.

1. Keep the folder together. Choose **From template…** in Deck, select `cards.json` and
   create a project. Selecting only `frame.svg` starts a single sample card.
2. In **Content**, rename the Lantern Fox to `Little Lantern`. Wait for the preview, change the
   name back, then select another card and return. Use the palette swatch to recolor the frame.
3. Leave each quantity at one. Click the printer icon and choose **A4**, a **5 mm** margin,
   **Fronts only**, **Mix cards · use their quantities** and **2 × 3**. Check for six cards on
   one page and export a new PDF outside the project.
4. The grid fits each card to about 68.4 × 95.4 mm. Print at **100% / Actual size**.
   For the frame’s nominal 76 × 106 mm, choose a fixed card size and allow multiple pages.

The main README shows a 10 mm margin. Set Chat to **All** to run a print preflight, then
adjust the margin in the sheet preview.

[English editor](../../screenshots/pocket-museum-codex-en.png) · [English sheet](../../screenshots/pocket-museum-codex-print-en.png)

## 命令行复现 · Reproduce from the command line

在仓库根目录运行以下命令。脚本仅在指定的新目录创建项目，检查并采用该示例版本，再调用 Deck
导出并核验 PDF。重复运行时请另选输出目录。

Run from the repository root on macOS after the [desktop build](../../../README.md#构建与开发).
The script creates a fresh project, checks and accepts the imported example, then exports and
verifies its PDF using Deck. Choose a new output directory for each run.

```sh
python3 docs/examples/pocket-museum/make_demo.py \
  ../.deck-local-build/desktop-dev/apps/desktop/deck-desktop.app/Contents/MacOS/deck-cli \
  ../PocketMuseum
```

输出文件为 `Pocket Museum.deck` 和 `Pocket Museum.pdf`。打开项目后可继续编辑。

Open `Pocket Museum.deck` to edit the cards or `Pocket Museum.pdf` to print the sheet.
The frame, six illustrations and text were made for this [MIT-licensed project](../../../LICENSE).
