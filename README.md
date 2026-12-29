# Deck

**自由制卡，快捷拼版，带线裁切。 · Make cards. Arrange them. Print.**

[简体中文](#简体中文) · [English](#english)

## 简体中文

Deck 是制作和打印卡片的桌面工作台。你可以制作识字卡、观察卡、照片说明、游戏卡，
也可以自由组合文字与图片。编辑卡面、设置张数，再将多张卡片排到同一张纸上，导出带裁切线的 PDF。

Deck 0.4.0 的下载包适用于运行 macOS 26 或更高版本的 Apple Silicon Mac。[下载 Deck](https://github.com/glenzli/deck/releases/tag/v0.4.0)

### 界面预览

**在卡面旁边用 Codex。** 右栏的 **会话** 与「内容」「版式」并列。可以贴一段笔记
起草卡片，也可以选定当前卡、已选卡或整套，接着修改文案、配色或版式。
从欢迎页选「通过会话创建…」，填入创作描述，再在新建项目的会话内发送。重新打开同一项目和卡组时，
Deck 会恢复本机会话记录，并在卡片仍存在时恢复上次的编辑范围。
一条创作说明可以生成多张文字卡，单组上限为 64 张。用输入框左下角的加号附加图片或文本，
也可以拖入文件或粘贴截图。回复下方会显示 Codex 提供的本轮 tokens 和上下文占用，
输入框旁的额度按钮可以查看账户余量。

打开[口袋博物馆](docs/examples/pocket-museum/README.md)，把会话范围设为「整套」，
请 Codex 预检 A4、2 列 × 3 行、仅正面的排版。通过后可直接点回复里的「打印预览」。

![提灯狐卡面旁的 Deck 会话显示整套六张卡的打印预检结果、打印预览按钮和 tokens](docs/screenshots/pocket-museum-codex-zh.png)

**放大检查卡面。** 在画布上点放大镜，可切换「适应窗口」和「实际尺寸」。
在会话里重绘插画时，也可双击候选图查看细节，再点「采用插图」更新该卡的草稿。
重绘时可以按名称指定同组卡片作为画风参考，编辑范围仍由会话的范围选择器决定。

![Deck 的放大预览居中展示提灯狐卡面，可以在适应窗口和实际尺寸之间切换](docs/screenshots/pocket-museum-codex-preview-zh.png)

**把六张卡排到一张 A4 上。** 在预览里选「适配纸张」，把边距设为 10 毫米。
卡片按比例铺满所选网格，四角短线标出正面边距。导出带裁切线的 PDF 后，按实际尺寸打印。

![六张口袋博物馆卡片排成 A4 上的两列三行，四个短角标标出 10 毫米页边距](docs/screenshots/pocket-museum-codex-print-zh.png)

[打开原始卡组与离线复现](docs/examples/pocket-museum/README.md)

### 从制作到打印

1. **新建或打开 `.deck` 项目。** 首页可以从空白、图片、文字清单或模板开始，也可以打开最近项目。
   打开前可取消项目检查。打开后，在标题栏点「卡组」可切换卡组，在项目名菜单中选「关闭项目」可回到首页。
   从最近项目中移除一条记录会保留磁盘上的文件。
2. **编辑“内容”和“版式”。** 用 ⌘F 或 Ctrl+F 搜索卡片，按 Esc 清空搜索。“检查卡片”会在后台检查整组，定位待处理项。
   中间查看卡面，右侧修改文字、图片、张数和布局。若预览暂时不可用，可在画布上重试。
   用行旁的拖柄排序，也可从卡片菜单移动到顶部、底部或指定位置。
   可以设置整组默认版式，也可以单独调整某张卡。移除卡片后，可在当前卡组撤销最近一次移除。
3. **点击标题栏的打印图标。** Deck 先检查草稿能否按所选尺寸和份数拼版，以及立绘是否超出单次打印上限。
   调整到预检通过后采用该版本，预览并导出 PDF，再按 **100%／原始尺寸**打印。

将鼠标停在图标上可查看操作提示。打印提示会区分“采用并打印…”和“打印…”。
草稿自动保存。模板字段超出字节上限时，输入会留在编辑器里，缩短后才能保存。
用顶栏的保存图标或系统快捷键写入整组版本。也可在「偏好设置 → 保存」开启自动保存版本。
撤销和重做支持整批添加的图片卡和已确认的 Codex 配图，
撤销会保留已导入的项目素材。卡面文件导出位于“更多操作”菜单。
在 macOS 上，可拖动 Deck 字样或标题栏空白处移动窗口。

### 卡面设计

- **共享外框。** 选择「从模板开始…」，让整组卡片共用一个外框，每张卡都可以有自己的文字、配色和图片。
  SVG 外框可按卡片字段的值切换矢量图形，例如根据类别显示不同徽标。会话修改该字段后，徽标会随卡面更新。
  会话可以按需查阅外框和素材，调整线条、圆角或插画裁切。先看候选卡面，再确认应用到整组。
  [模板导入与导出](docs/AI.md#svg-template-projects) · [按字段显示矢量图形](docs/AI.md#field-driven-vector-visibility)
- 支持纯文字、完整卡面图片、图文组合；游戏卡字段按需展开。卡片可按名称、编号、阶段或技能查找。
  项目图片选择器可按名称搜索，显示当前立绘、卡组中已使用的素材及重名图片的版本尾号。
- 提供 **12 种可视预设**，包括重点卡、学习笔记、引语、图片、照片、说明、边框卡、
  图片位于文字上方或下方、左右图文并排，以及游戏卡。
  在版式类型下方可直接选用前六种，展开“更多内置预设”查看其余六种。个人预设每页显示六种。
- 卡面比例与实际打印尺寸独立设置。可调整图片填充和占比、字号、水平与垂直对齐、
  文字位置偏移，以及颜色、边框和留白。
- 将当前版式保存为个人预设，在其他卡片或项目中复用；可批量套用到选中的卡片或整套。
  批量操作保留文字、图片引用和张数，支持撤销最近一次套用。
- 复杂卡面可进入**区块编辑**：分别安排标题、正文、图片、类型、费用、数值和风味文字。
  拖动区块、调整尺寸和前后层次，或输入精确位置；各文字区块可独立设置字号、对齐和样式。
  区块绑定卡片字段，保存为预设时只保存排版，套用时使用目标卡片自己的内容。
  每张卡最多 16 个区块；多个图片区块复用该卡的图片，可分别设置完整显示或裁切填充。
  内容排版、左图右文和游戏卡三种区块起步结构可继续自由调整。
- 含图片的版式在缺图时显示明确占位。未完成的卡片可以保存为草稿；打印前需补齐图片，
  并处理无法以可读字号放入卡面的文字。
- 后续编辑保留卡片身份、可恢复草稿和已采用版本。

### 纸张拼版

支持 A4 和 Letter。可以选择 **1×1 至 4×4 快捷网格**，自定义 **1–8 列、1–8 行**，
或按毫米指定固定卡牌尺寸。不同卡片可按各自张数混排，也可以每种打印一张，
或重复某张卡片铺满纸张、打印指定份数。

卡片紧贴排列，默认只留 **0.2 毫米线缝**，相邻卡片共用浅灰虚线裁切线。
直接调整最小纸张边距。选择「适配纸张」，卡片按所选行列等比缩放。选择「固定卡片尺寸」，
可按毫米指定成品尺寸。正面预览的四角短线标出边距，导出的 PDF 使用实际裁切线。
在「详细设置」调整卡牌尺寸和线宽，线缝随线宽同步变化。
预检和拼版在后台进行。预检结束前可以修改设置或关闭窗口，只有当前设置通过后才会采用草稿。
写入版本时，Deck 会暂时锁定拼版设置和返回按钮。连续翻页时，预览会跳到最后选中的页面。
预览和导出 PDF 使用相同排版。
导出后在 PDF 阅读器中打开打印设置，按 **100%／原始尺寸**打印。
各卡组会在本机记住上次通过检查的拼版设置。若模板外框指定了实际尺寸，Deck 首次拼版时会使用该尺寸。
导出时会建议不重名的文件名；导出成功后可点击“打开 PDF”。
在“整套”版式设置中，可选择**统一卡背**：纯色，或项目中的已采用图片。
采用版本后，可导出仅正面、仅背面或**双面 PDF**。双面页按“第 1 张纸正面、背面，
第 2 张纸正面、背面……”排列；可选长边／短边翻转，最后一张纸的空位仍与正面对应。
**卡背出血**默认每边 1 毫米，可在 0–3 毫米之间调节。紧贴拼版的卡背在共用裁切线处连续衔接，
外缘向外延伸，以减少两面稍有错位时裁切露白的机会。启用出血时沿正面裁切线裁切，背面参考线仅在预览中显示。
纯色或四边相近的无框图案适合这种拼版方式。背面水平和垂直偏移可用于对齐校准，
实际打印时选择与 Deck 相同的翻转方向，先试印一张。逐卡独立卡背、正面出血和混合尺寸装箱有待扩展。
打印缩放会改变卡牌的实际尺寸，请关闭“适应页面”。

### 语言、外观与 AI

主界面使用黑白灰配色，支持**英文／简体中文**与**浅色／深色／跟随系统**。
未打开项目时也能在标题栏切换；偏好会保存，新配置默认使用浅色。
常用工具采用尺寸统一的矢量图标，附悬停提示和辅助功能名称；项目名与卡片集名保持同一行。

“**用 Infer 起草…**”通过 [Infer Runtime](https://github.com/glenzli/infer-runtime)
将简短描述生成 **1–16 张卡片的文字建议**。请先在设置中连接 Deck 自己的访问凭据。
请求仅使用本地文字模型，不回退到云端，费用上限为零。检查建议后，再明确添加到当前草稿。
建议不会覆盖已有卡片或自动采用版本；目标项目或草稿变化后需要重新生成。
基础制卡和打印不依赖 AI。

**会话**通过本机 App Server 使用已有的 Codex 登录。模型和推理强度可在输入框旁选择，
目录支持时默认使用 GPT-6.2 Sol High。回车默认发送，Shift+回车换行，快捷键可在偏好设置里调整。
聊天和生图可能使用相应额度。「内容 → 在会话中生成…」会把目标设为当前卡片，可直接发送图片要求和参考图。
选择「全部卡片」后，可在会话中设置统一纯色卡背，并要求双面拼版预检，例如「A4，2 列 3 行，卡背每边出血 1.5 毫米」。
预检通过后可从会话打开实际拼版，继续调整出血量或对齐偏移再导出。
[Codex 会话与插画使用说明](docs/AI.md#edit-cards-in-codex-chat)

### 项目与素材

Deck 独立打开和保存 .deck 项目。图片可从本地导入，也可在会话中生成后经确认采用。
需要分享时可导出模板源文件、卡面 ZIP 或拼版 PDF。

### 构建与开发

需要 **Rust 1.96+**、**Qt 6.9+**（Quick、Quick Controls、Concurrent、SVG、
Linguist 工具）、**CMake 3.28+**、**Ninja** 和 **Python 3**。
请将 Qt 工具加入 PATH，或配置 `CMAKE_PREFIX_PATH`。首次构建需要获取锁定的 Cargo 依赖。

```sh
CARGO_TARGET_DIR=../.deck-local-build/cargo cargo test --locked --workspace
cmake --preset desktop-dev
cmake --build --preset desktop-dev
ctest --preset desktop-dev
```

构建产物位于仓库外。构建并打开本地共用调试版：

```sh
./scripts/build_and_promote_debug.sh
./scripts/run_debug.sh
```

调试版脚本通过检查后更新 `../.deck-local-build/current-debug/Deck.app`，
也可以复用已验证的应用包及其匹配的原生检查记录。

桌面应用同时打包 `deck-cli`，通过与界面相同的卡片服务提供机器可读能力和精确版本操作：

```sh
deck-cli capabilities
deck-cli status /absolute/path/cards.deck
```

请求示例和真实 PDF 导出见 [AI 与 CLI 文档](docs/AI.md)；
职责划分见[源码边界](DEV_SKELETON.md)和[应用边界](docs/BOUNDARIES.md)。

### 许可与来源

Deck 使用 [MIT 许可证](LICENSE)。CardKit、素材服务和 Qt PDF 实现源自固定版本的
[Shape](https://github.com/glenzli/shape)。制卡、存储和 Qt 桥接源码随 Deck 仓库维护与编译。
署名、原始文件摘要和有意修改分别记录在 [CardKit 来源清单](third_party/shape-cardkit-provenance.json)
和 [UI 来源清单](third_party/shape-ui/sources.json) 中。

## English

Deck is a desktop workspace for making and printing cards: flashcards, observation cards,
photo captions, game cards, or your own mix of words and pictures. Edit the card face, choose
how many copies you need, and arrange them on a printable sheet with crop marks.

The Deck 0.4.0 download supports Apple silicon Macs running macOS 26 or later. [Download Deck](https://github.com/glenzli/deck/releases/tag/v0.4.0)

### Inside Deck

**Work with Codex alongside the canvas.** The **Chat** tab sits beside **Content** and **Layout**
in the right inspector. Paste notes to draft a card set, or choose the current card, a selection,
or the whole set to edit text, palettes, or layout.
Choose **Create with chat…** on the welcome screen to carry a creative brief into a new project.
Reopening the same project and card set restores its locally saved conversation and the previous
scope when the target cards are still present.
One brief can draft several text cards. Each set holds up to 64 cards. Use the plus button to
attach images or text, drag in files, or paste a screenshot. Responses show reported turn
tokens and context usage. The quota button beside the model picker shows the remaining allowance.

Open [Pocket Museum](docs/examples/pocket-museum/README.md#english), set the chat scope to **All**,
and ask Codex to check an A4 sheet with two columns, three rows, and fronts only. Once the check is
complete, choose **Print preview** in the reply.

![Deck shows the Lantern Fox beside a Chat reply with the preflight result for all six cards, a Print preview button, and token usage](docs/screenshots/pocket-museum-codex-en.png)

**Enlarge the card.** Use the magnifier above the canvas to switch between **Fit to window** and
**Actual size**. When Chat proposes a redraw, double-click it to inspect the illustration before
choosing **Use artwork** to update the draft.
To match a style, name other cards in the same set as references. The Chat scope still controls which cards can change.

![The enlarged Lantern Fox card is centered in Deck's card preview, with controls to fit the window or view at actual size](docs/screenshots/pocket-museum-codex-preview-en.png)

**Arrange all six cards on one A4 sheet.** In the print dialog, choose **Fit to paper** and set
a 10 mm margin. Deck scales the cards proportionally for the selected grid. Four corner marks
show the front-side margin. Export the PDF with cut guides and print at actual size.

![Six Pocket Museum cards are arranged in two columns and three rows on an A4 preview with four 10 mm margin marks](docs/screenshots/pocket-museum-codex-print-en.png)

[Open the original set and reproduce the PDF offline](docs/examples/pocket-museum/README.md#english)

### From a card to a printed sheet

1. **Create or open a `.deck` project.** The start page opens recent projects or starts a set from
   a blank card, images, a text list or a template. You can cancel the project check. Use **Card set**
   in the title bar to switch sets, or **Close project** in the project name menu to return to the start page.
   Removing an entry from Recent projects leaves its files on disk.
2. **Edit Content and Layout.** Press ⌘F or Ctrl+F to search and Esc to clear the search.
   Reorder rows by their drag handles, or use a card's menu to move it to the top, bottom, or a specific position.
   **Check cards** scans the set in the background and locates cards that need attention.
   You can retry an unavailable preview on the canvas. The inspector holds text, images,
   copies and layout. Set defaults for the whole set or override individual cards. Undo the most
   recent card removal from the same set.
3. **Choose the printer icon in the title bar.** Deck checks whether the selected size, quantities
   and artwork fit a print job before adopting the draft. Adjust the settings if needed, then
   preview and export the PDF. Print at **100% / actual size**.

Hover over an icon to see its action. The print tooltip distinguishes **Accept & print…** from
**Print…**. Drafts save automatically. An oversized template field stays editable until you shorten it
to fit the byte limit. Use the toolbar's **Save** icon or the standard shortcut to save a version
of the set. You can also enable **Automatically save card versions** in preferences.
Undo and redo cover batches of image cards and artwork applied from Codex. Undo keeps imported
materials in the project. Card-file export is in **More**. On macOS, drag the Deck
label or empty title-bar space to move the window.

### Card design

- **Shared frames.** Choose **From template…** to use one frame across the set. Each card
  can have its own text, colors and artwork. An SVG frame can show vector elements based on a card field,
  such as a badge that follows the card's category when you edit that field in Chat.
  Chat can inspect the frame and materials when needed and propose changes to shared strokes,
  corners or artwork cropping. Preview one card and confirm before applying the frame to the set.
  [Template import and export](docs/AI.md#svg-template-projects) · [Field-driven vector visibility](docs/AI.md#field-driven-vector-visibility)
- Text-only cards, complete card images, and combined image/text cards. Find cards by name, number,
  stage or move. Search project images by name and see usage and version suffixes for duplicate names.
- Twelve visual presets covering focus cards, study notes, quotes, pictures, photos, captions,
  framed cards, picture/text arrangements above, below or beside each other, and game cards.
  Choose among six presets below the layout type or expand **More built-in presets** to see the
  other six. The **Personal presets** tab shows six saved layouts per page.
- Card proportions independent of the physical print size; image fit and share; text size,
  horizontal/vertical alignment, position offsets, colors, borders and spacing.
- Save a personal layout preset for reuse across cards and projects. Apply it to selected cards
  or the whole set while retaining text, image references and quantities; undo the latest batch.
- Use **block editing** for more complex faces: arrange title, body, artwork, type, cost, stats
  and flavor text separately. Drag, resize, reorder or enter precise positions, with independent
  text sizing, alignment and styles. Blocks bind to card fields; a saved preset copies layout
  while each target card keeps its own content.
  Each card supports up to 16 blocks. Multiple artwork blocks reuse its image with independent
  contain or cover fitting. Start from content, picture-left or game-card arrangements and adjust them.
- Clear image placeholders in layouts awaiting artwork. Incomplete cards remain editable drafts;
  missing artwork or text that cannot fit readably must be resolved before printing.
- Stable card identities, recoverable drafts and accepted versions retained across later edits.

### Sheet layout

Use A4 or Letter paper. Pick a quick grid from **1×1 to 4×4**, set **1–8 columns and rows**, or
choose a fixed card size in millimeters. Mix different cards using their quantities, print one
of each, or repeat one selected card to fill a sheet or reach a chosen copy count.

Cards sit closely together with a **0.2 mm line gap** by default and share light gray dashed cut
guides. Set the minimum paper margin directly. **Fit to paper** scales the cards proportionally
for the selected grid. **Fixed card size** keeps the specified physical dimensions. Corner marks
show the margin in the front preview. The exported PDF uses its own cut guides.
Use **Fine adjustments…** for the card size and line width. The gap follows the line width.
Change settings or close the dialog during preflight. Only a successful
check of the current settings can start draft adoption. Deck briefly locks settings and navigation
while it writes the version. When you flip through pages quickly, the preview goes to your most
recent selection. The preview and exported PDF use the same layout. Open the PDF
in a reader and use its print settings at **100% / actual size**. Deck remembers the last valid
layout for each set on this Mac. The first print layout uses the frame's physical dimensions when the template specifies them.
Exports suggest an unused filename, and **Open PDF** opens the successful export in your PDF reader.
Choose a **shared card back** in the whole-set layout settings: a solid color or an accepted image
from the project. After accepting the version, export fronts, backs, or a **duplex PDF**. Duplex
pages alternate front and back for each physical sheet. Long-edge and short-edge flipping preserve
the corresponding slots, including empty positions on the last sheet. **Back bleed** defaults to
1 mm per edge and can be adjusted from 0 to 3 mm. Closely packed backs meet at shared trim lines
and extend beyond the occupied perimeter. With bleed enabled, cut along the front guides. Back
guides appear only in the preview. Solid colors and borderless patterns with similar edge colors
work well. Horizontal and vertical offsets support alignment calibration. Use the same flip edge
in your PDF reader and try one sheet first. Per-card backs, front bleed and mixed-size packing are
future extensions.
Printer scaling changes physical card dimensions,
so disable “fit to page” when printing the PDF.

### Language, appearance and AI

The neutral black, white and grey interface supports **English / Simplified Chinese** and
**Light / Dark / Follow system**. Switch from the title bar even before opening a project.
Preferences persist; new profiles start in light mode. Common tools use consistently sized
vector icons with tooltips and accessible names; the project and card-set heading stays on one line.

**Draft with Infer…** uses [Infer Runtime](https://github.com/glenzli/infer-runtime) to turn a brief
into **1–16 card-text suggestions**. Connect Deck's own access in Settings. Requests use local-only
text generation, no cloud fallback and a zero-cost ceiling. Review the results and explicitly
add them to the current draft. Suggestions do not replace cards or accept a version; changes to
the target project or draft require a new generation. Basic editing and printing work without AI.

**Chat** connects through the installed App Server and uses your existing Codex sign-in.
Choose the model and reasoning effort beside the message box. Deck defaults to GPT-6.2 Sol High
when the catalog supports it. Return sends by default, Shift+Return adds a line break, and the
shortcut can be changed in preferences. Chat and image generation may use their respective quotas.
Choose **Content → Generate in chat…** to address the current card, then send the brief and any reference images.
Select **All cards** to set a shared solid back in Chat, then request a duplex preflight such as
“A4, two columns by three rows, with 1.5 mm of back bleed per edge.” Open the checked print layout
from the response and adjust bleed or alignment before exporting.
[Codex chat and artwork guide](docs/AI.md#edit-cards-in-codex-chat)

### Projects and materials

Deck opens and saves its own .deck projects. Import local images or review artwork candidates in
Chat before applying them. Share portable template sources, card-face ZIPs, or print PDFs.

### Build and development

Requirements: **Rust 1.96+**, **Qt 6.9+** with Quick, Quick Controls, Concurrent, SVG
and Linguist tools, **CMake 3.28+**, **Ninja** and **Python 3**. Put Qt's tools on your PATH or
configure `CMAKE_PREFIX_PATH`. The first build needs access to the locked Cargo dependencies.

```sh
CARGO_TARGET_DIR=../.deck-local-build/cargo cargo test --locked --workspace
cmake --preset desktop-dev
cmake --build --preset desktop-dev
ctest --preset desktop-dev
```

Build products stay outside the checkout. For the shared local debug application:

```sh
./scripts/build_and_promote_debug.sh
./scripts/run_debug.sh
```

The promotion helper validates the build before updating
`../.deck-local-build/current-debug/Deck.app`. It can also reuse an already validated bundle
with its matching native-smoke evidence.

The desktop packages a sibling `deck-cli` for machine-readable capabilities and exact-version
actions through the same card services:

```sh
deck-cli capabilities
deck-cli status /absolute/path/cards.deck
```

See [AI and CLI usage](docs/AI.md) for requests and actual native PDF export,
[source boundaries](DEV_SKELETON.md) and [application boundaries](docs/BOUNDARIES.md) for ownership.

### License and source provenance

Deck is [MIT licensed](LICENSE). Its CardKit, material services and Qt PDF implementation derive
from a fixed [Shape](https://github.com/glenzli/shape) revision. The card engine, persistence and Qt bridge are built from sources in this repository.
Attribution, base hashes and deliberate adaptations are
recorded in [CardKit provenance](third_party/shape-cardkit-provenance.json) and
[UI provenance](third_party/shape-ui/sources.json).
