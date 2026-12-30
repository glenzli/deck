# Deck

[简体中文](#简体中文) · [English](#english)

## 简体中文

Deck 用来制作和打印学习卡、图鉴和游戏卡。编辑卡面、设置张数，再把一组卡排到纸上，导出带裁切线的 PDF。

[下载 Deck 0.4.0](https://github.com/glenzli/deck/releases/tag/v0.4.0) · Apple Silicon Mac，macOS 26 或更新版本。

![Deck 中的提灯狐卡面和右侧会话，显示整组卡片的打印预检结果](docs/screenshots/pocket-museum-codex-zh.png)

### 快速上手

1. **建立卡组。** 用空白、文字清单、图片或模板创建 `.deck` 项目，也可以打开[「口袋博物馆」示例](docs/examples/pocket-museum/README.md)。
2. **编辑卡面。** 调整文字、插图和版式，拖动卡片排序。整组可以共用外框，每张卡可有自己的内容和配色。
3. **预览并导出。** 选择 A4 或 Letter、适配纸张或固定卡片尺寸。支持统一卡背和双面拼版。导出后按 **100%／原始尺寸**打印。

右侧的「会话」可连接已登录的 Codex。用一段描述起草多张卡，或指定同组其他卡的立绘作为画风参考。选择当前卡、已选卡或整套作为编辑范围，预览候选图后再采用。

### 文档

[会话、模板和 CLI](docs/AI.md) · [桌面构建与测试](apps/desktop/README.md) · [项目边界](docs/BOUNDARIES.md)

Deck 使用 [MIT 许可证](LICENSE)。CardKit、素材服务和 Qt PDF 实现源自 [Shape](https://github.com/glenzli/shape)。[CardKit 来源](third_party/shape-cardkit-provenance.json) · [UI 来源](third_party/shape-ui/sources.json)

## English

Deck is a desktop app for making and printing flashcards, illustrated collections, and game cards. Edit the cards, choose how many copies to print, then arrange them on a sheet and export a PDF with cut guides.

[Download Deck 0.4.0](https://github.com/glenzli/deck/releases/tag/v0.4.0) · Apple silicon Macs running macOS 26 or later.

![The Lantern Fox card beside a Chat reply showing the print preflight for the full set](docs/screenshots/pocket-museum-codex-en.png)

### Quick start

1. **Create a set.** Start a `.deck` project from a blank card, a list, images or a template. You can also open the [Pocket Museum sample](docs/examples/pocket-museum/README.md#english).
2. **Edit the cards.** Adjust text, artwork, and layout, then drag cards to reorder them. A set can share a frame while each card keeps its own content and colors.
3. **Preview and export.** Choose A4 or Letter and fit the grid to paper or use a fixed card size. Deck supports shared backs and duplex layouts. Print the exported PDF at **100% / actual size**.

The Chat tab connects to your existing Codex sign-in. Draft several cards from one brief, or name other cards in the set to use their illustrations as style references. Select the current card, a selection, or the full set as the edit scope. Review an artwork candidate before applying it.

### Documentation

[Chat, templates, and CLI](docs/AI.md) · [Desktop builds and tests](apps/desktop/README.md) · [Application boundaries](docs/BOUNDARIES.md)

Deck uses the [MIT license](LICENSE). CardKit, material services, and Qt PDF export originate from [Shape](https://github.com/glenzli/shape). [CardKit provenance](third_party/shape-cardkit-provenance.json) · [UI provenance](third_party/shape-ui/sources.json)
