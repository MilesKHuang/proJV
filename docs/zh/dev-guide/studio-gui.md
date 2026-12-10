# studio（GUI 前端）

> 读完这一页，你能构建这个窗口、知道某个元素在哪个文件里画、并且能证明一次改动
> 没有让 GUI 与 TUI 产生差别。

proJV 现在是**一个引擎、两个窗口**：

```
SessionRuntime (src/core/)  -- submit / run / cancel，事件流出。不含视图。
        |
        +-- proJV_tui     FTXUI     src/tui/
        +-- proJV_studio  Dear ImGui studio/
        |
   两者都经由 view_model::Source -> Screen -> 一份 JSON 快照
```

studio 不是第二个产品，而是同一状态的第二个窗口；共享的投影层保证它一直是。

## 构建与运行

两个可执行文件都**始终构建**，GUI 没有开关。

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
# Windows
build/Release/proJV_studio.exe
# Linux（SDL2 是构建期依赖：sudo apt-get install -y libsdl2-dev）
build/proJV_studio
```

安装器的 `projv-studio` 转发器打开窗口，`projv` 仍然打开 TUI。
`--dump-view-model [file]` 输出一帧快照后退出——这是"窗口显示了终端没有的东西"
的排查入口。

## 视图模型（设计 08.5 D4）

`src/view/view_model.h` 就是契约：

| 组成 | 含义 |
|---|---|
| `view_model::Source` | 前端填的纯数据：气泡、Agent 状态、各面板行、模态、输入行 |
| `view_model::build` | 必须与 TUI 逐字节一致的推导 |
| `view_model::toJson` | 整屏一份 JSON 对象，键有序，UTF-8 不转义 |

只存在于这一处（前端不得再写一遍）的推导：

- 气泡 -> 聊天行，规则来自 `chat_view.cpp`：`── You ──` 一类标签、思考的 18 行
  尾窗、工具结果 5 行截断、tool_call 与 tool_result 合并、投票配色、
  `[Context compacted:` 的警告色；
- 状态行（`status_line::render`）与状态栏分段（`status_bar::renderSegments`）；
- `/` 菜单窗口（可见 10 行，跟随选中）；
- 键帽提示条。

前端只负责**版面与输入**，不负责文案。标签错了就是两边一起错，这正是目的。

## 版面一致性

| TUI | studio |
|---|---|
| 标题 `proJV (TUI)` + `[Agent: phase]` | `proJV (studio)` + 同一行 phase，同一主题字段 |
| ——（没有左栏） | 左栏：Sessions（每个 pane 一张卡片，卡内自带 CPU/MEM/GPU 三条细进度条）与 Files，一列堆叠（`src/studio/studio_leftbar.cpp`） |
| 活动条：39 列单元、自动换行 | 改为对话区上方的**角色工牌**：状态灯 + 名字 + supervisor 的皇冠 + 一行旁白。纯显示、不接收点击，所以有 squad 时才占一条，没有就整块不出现 |
| 聊天：带框块、markdown、思考卡、diff 块 | 同一批行，用 ImGui 画；markdown 用同一个 `markdown_text` 解析器 |
| 右 dock 36 列：TODO + 后台任务 | 同样的切分与宽度 |
| 状态行 + 转轮 + `[squad]` | 相同；转轮是同样四帧字形 |
| 输入框上方的 `/` 菜单 | 同样的行、同样的 10 行窗口 |
| 输入行 | **可换行的多行输入框**：Enter 发送，Shift+Enter（或 Ctrl+Enter）换行，框随文字一行行长高，最多七行 |
| `Queued: N message(s)` | 同一行、同一颜色 |
| 状态栏分段 + 角色胶囊 | 同样的分段与颜色，且都在 Body 档 |
| 键帽提示 F1..Esc | **既没有键帽条，也没有一排文字按钮**：右上角四个线条图标（主题／MCP／配置／帮助，悬停显示快捷键）、对话区右侧竖排常驻的四个图标（新建／会话／思考／dock）、输入区两个胶囊（角色、模型）。同一张表 `src/studio/design/actions.h` 决定每个键归哪一组，单测钉住"每个键恰好一个去处" |

## 按键

与 `docs/*/user-guide/08-reference.md` 完全一致：F1 帮助、F2 配置、F3 新会话、
F4 打开会话、F5 MCP、F6 视觉系统（F7 打开同一个面板的下一层：逐色编辑）、F8 展开思考、F9 dock、F10 模型、
Tab 切角色、Up/Down/PgUp/PgDn 滚动、Enter 发送、Esc＝取消／清空／询问退出、
Ctrl+C 永不退出。

应用自己的按键表在**任何控件提交之前**运行（`App::handleKey`），所以获得焦点的
输入框吞不掉 Tab 与 F 键。十一个键各有一个固定去处，由 `src/studio/design/actions.h`
里的组决定：

- **rail**（`Group::Content`）—— 新建／会话／思考／dock：聊天卡片右缘里的常驻图标，
  开关态用 accent 点亮。滚动区在 rail 左缘就结束，气泡和选区高亮永远不会画到按钮
  底下；
- **右上角**（`Group::System`）—— 主题／MCP／配置／帮助：header 右端右对齐的图标。
  MCP 有服务器断开或未 trust 时带一个 danger 圆点，悬停提示列出 N 个 server、M 个工具；
- **输入区**（`Group::Input`）—— 角色、模型两个胶囊；
- **面板内**（`Group::Layer`）—— 颜色编辑层，是视觉系统面板的第二层。

这张表是纯数据、不依赖 ImGui，所以 `tests/unit/test_studio_design.cpp` 不打开窗口
就能钉住图标、分组与开关态。

### 图标的三条几何规则（`src/studio/ui/icons.cpp`）

1. **尺寸**：整组图标一个边长，取 `Metrics::iconSize`，不是"格子多大就多大"。同一行里
   两个不同大小的图标，读起来像两种重要程度，而它们不表达这个；
2. **外边距**：图标方形最多占父格子的 60%，居中放置——留白是图标定义的一部分，不是
   调用方每次自己去补；
3. **光学居中**：每个图形按自己的墨迹包围盒缩放到方形的 0.88 并把墨迹中心对到方形中心。
   "带加号的纸"本身不对称，眼睛对的是墨迹，不是外框。

两个图标簇（对话区右侧、右上角）与输入区的两个按钮都是**圆形**按钮：`ui::fabButton`
画一个填充圆（悬停亮一档、开关态连圆环一起点亮），图标用同一套线条——圆的形状本身
就说"可以按"，而不是靠一个方框的热区去暗示。

### 对话区右侧的 rail 与角色工牌是**浮层**，不占位

两者都是 `drawOverlayLayers` 里各自一个无边框子窗口，贴在对话卡片的两个上角：

- **rail**：右上角一列圆形按钮。它**不**盖住滚动条：滚动区在它左边就结束（滚动条是控件，
  按钮压上去等于吃掉一次拖动），代价是阅读栏左移半个 rail 宽；
- **工牌**：左上角一块带底色的"搁板"，最多两行，超出的折成 `+K`；squad 开始时对话
  不会整体下移。对话内容的**顶部**让出搁板的高度（`drawChat`），所以卡片不会压住
  第一行正文——"不占版面"和"压在文字上"是两件事。

为什么非得用子窗口：父窗口自己画的图形会被**先提交的子窗口**（滚动区）盖住，而子窗口
之间按提交顺序叠放，所以后提交的浮层既在正文之上，又能照常接收点击。浮层之外的拖选、
复制、滚轮完全不受影响；落在浮层上的点击不会再触发选区（`drawChat` 里有这一条判断）。
Enter/Shift+Enter 是 studio 唯一多出来的键——终端里输入行只有一行，窗口里的输入框
会折行；Shift+Enter 与 Ctrl+Enter 换行，Enter 校验发送
（`ImGuiInputTextFlags_CtrlEnterForNewLine`）。输入行只有一行时方向键滚动聊天；
一旦输入框有两行以上，Up/Down 归光标——一次按键同时滚聊天和移光标是两件事在动。

## 状态是图标，不是一句话（设计 03, 第 4 节）

状态曾经是 dock 里的一串文字、header 里的一条文字带。现在每行一个标记，颜色只用主题
里已有的四个字段：

| 位置 | 标记 | 取色字段 |
|---|---|---|
| TODO 已完成 | 勾 | `todoDone` |
| TODO 进行中 | 圆环里一个点（四分之三圆弧在截图里读成字母 C，所以换成环+点） | `todoInProgress` |
| TODO 未开始 | 空心圆环 | `todoOpen` / `todoPending` |
| 角色卡：工作 | 旋转弧，用该角色自己的颜色 | 角色的 speaker slot |
| 角色卡：空闲／出错 | 圆点 | `textDim` / `danger` |
| 后台任务 | 同一个旋转弧（在跑的才进这一行） | `accent` |

TODO 行原文带 markdown 勾选框（`- [x] `），画图标的前端改用 `TodoRow::label`（已剥掉
标记）——否则同一行会把"完成"说两遍，一遍是勾、一遍是 `[x]`；TUI 仍然画
`TodoRow::text`，标记还在里面。后台任务用角色卡那一套语言（旋转弧、`bg#N`、最后一行
输出），"在等后台"和"在等某个角色"因此看起来是同一件事，本来就该是。

角色卡上的 supervisor 皇冠是窗口里**唯一**的层级表达，而且它是后端事实：
`SquadRunner::drivers_` 把 `AgentStatus::supervisor` 发出来，
`studio::design::agentRow` 把它抄进 `AgentRow::isSupervisor`。这段映射住在
`src/studio/design/agents.{h,cpp}`（不依赖 ImGui，有单测）——因为漏掉这次拷贝的那一版，
driver 型 squad 跑起来根本没有皇冠，角标只可能在 demo 数据里出现。

输入区左侧的角色胶囊用角色自己的颜色：名字哈希到主题的 speaker slot，与它的气泡同色。

## 设计语言：一套数字，全窗口共用

规矩只有几条，但每一条都曾经被违反过，所以写在这里，改界面之前先读：

| 名字 | 值（100% 下） | 用在哪 |
|---|---|---|
| `Space` 阶梯 | 4 / 8 / 12 / 16 / 24 / 32 | 所有间距。没有第七种数字 |
| `gridGap` | 8 | 卡片之间、行与行之间、以及装它们的面板的内边距——**同一个值** |
| `iconButton` | 与 `controlH` 同高，不小于图标方形 + 两边 8 | 窗口里**每一个**图标按钮：header、rail、文件栏、输入区 |
| `cardH` | 两行文字 + 上下各一个 `gridGap` | 角色卡；行与行按 `cardH + gridGap` 堆叠 |
| `chipH` | `controlH - 2*Xs` | 输入区的 pill |
| `radius` | 4 / 8 / 12 / 16 / pill | 小组件 / 按钮输入 / 卡片 / 对话框 |
| 图标线宽 | `1.6 * hairline`（下限 1.4px） | 全部线条图标 |

四条推导规则（违反其中一条就会"看起来不像一套东西"）：

1. **容器的内边距等于子项的间距**。内边距比间距小，就是"卡片没 margin"；
2. **横竖同一个 gap**。行距和列距不是两个数；
3. **同一行/同一网格里，列宽一致**。任何"按需插入的一列"都会让两行的列宽不同——
   `+K` 因此是网格里的一个单元格，不是临时挤出来的；
4. **组件尺寸由 token 决定，不由容器剩余空间决定**。容器装不下时，容器长高或滚动，
   按钮不缩——缩过一次就等于没有固定尺寸。

### 落地位置

`src/studio/design/tokens.{h,cpp}` 是这些数字唯一的出生地（`Metrics::gridGap`、
`iconButton`、`cardH`、`chipH`、`cardW`）。`src/studio/ui/icons.cpp` 负责三条图标几何
（统一尺寸、与父格子留边、按墨迹光学居中）。任何绘制函数里如果出现一个新的像素数字，
那是 bug，不是风格。

## 输入区：控件条与文字区（设计 03, 5.4）

`chrome::composerSplit` 把 composer 切成两块互不重叠的矩形：上面一行控件条，下面
输入框。这是整份设计里最容易翻车的点——控件画到文字区上，截图看着没问题，随后就吃掉
"把光标放到两个词中间"的那一次点击——所以它由纯函数决定，单测按一组窗口尺寸断言两块
矩形不相交、且输入框永远至少一行高。

- 常驻控件：角色胶囊（点一下＝Tab 切角色）、模型胶囊（点开 F10 的面板）、插入、许愿；
- pill 只给**特色功能**（squad／skill／wish）：点插入或魔法棒生成 `[monica]`、
  `[skill: pdf-extract]`、`[wish]`，再点 pill 就移除。发送时由
  `view_model::composeInput` 合成唯一一条字符串（`/monica <topic>`、
  `/skill pdf-extract <text>`、`/wish <objective>`），后端协议一行未改；
- 常见命令（`/help`、`/compress`、`/undo`……）保持裸文本，不做 pill：它们输入简单，
  控件化只增加点击；
- 焦点：点控件、开下拉、放 pill 都在同一帧把键盘交回输入框，Esc 关掉下拉后同样回到
  输入框。"任何操作之后都还能继续打字"是验收项，不是愿望。

最后这条是整份设计里最容易翻车的点，所以它没有散落在绘制函数里的几个布尔量里：
`src/studio/design/focus.{h,cpp}` 只放规则（`Focus` + `askKeyboard` + `fieldActive` +
`lineConsumed`），不依赖 ImGui；`test_studio_design.cpp` 把整条链路走一遍——点胶囊、
选择器开与关、对话框开与关、文件栏推入路径、Enter 发送——断言输入框**恰好**在该要键盘
的那些帧要键盘、其它帧不要。反过来的一半也在同一条用例里：每帧都索要焦点的输入框既点
不走，Esc 也永远离不开。

## 模态


十个，与 TUI 的十个一一对应：approval、config、help、quit、welcome、MCP、
打开会话、模型、视觉系统（主题卡片在上、颜色编辑在下：一个对话框两层）。同时只有
一个；打开时后面的界面不接受输入。
Esc 关闭除审批以外的全部——破坏性命令要一个明确答复。没有 API key 时，
欢迎页上的 Esc 直接退出（此时还没有可输入的东西）。

## 字体、输入法、hi-DPI（设计 D7）

- 等宽在前、CJK 合并在后：Windows 用 Consolas + 微软雅黑，Linux 用
  DejaVu Sans Mono + Noto Sans Mono CJK SC。换成比例字体，TUI 依赖的框线表格
  会整片错位。
- **一个气泡里只有一套字体、一个字号。** Markdown 标题是正文大小的粗体 + 主题色
  （`mdH1`/`mdH2`/`mdH3`），跟 TUI 完全一样（`markdown_view.cpp` 只推 `bold | color`，
  从不推字号）。老做法对 H1/H2 推 Title（22px）/ Heading（18px），而且推的是**比例字体**，
  于是一行文字上出现了三把尺子：`buildLines` 按等宽前进宽度换行、`drawBlock` 按比例字体
  绘制、`hitTest` 又量第三种。现在命中测试读的是每行自己记下的 `cw`（`VisualLine::cw`），
  点哪儿就落在哪儿，与调用方在字体栈上留下了什么无关。
- 标题上方的空气改成一个固定值，不再按 tier 分档：字号没了以后，按档变化的间距会变成
  唯一还在暗示"这里更大"的东西。
- `io.ConfigDpiScaleFonts` 加 `style.FontScaleMain` 跟随显示器 DPI；ImGui 1.92+
  按实际字号重新栅格化，125% / 150% 依然清晰。
- 输入法候选窗通过 `ImGui::GetPlatformIO().Platform_SetImeDataFn` 跟随光标
  （见 `src/studio/main_studio.cpp` 的 `setImeData`）。imgui_impl_win32 1.93 不带
  这个回调，缺了它候选窗会停在屏幕角落。
- 粘贴与 TUI 同样处理：制表符变成空格、超长截断；但换行符在多行框里保留下来——
  Enter 是发送键而不是粘贴里的一个字符，粘进来的块不会自己发出去。

## 设计系统（重建后的界面）

窗口不再靠"每个调用点自己写数字"摆版面，而是三层：

| 层 | 文件 | 负责 |
|---|---|---|
| 令牌 | `studio/design/tokens.{h,cpp}` | 唯一的尺寸阶梯：字号 28/22/18/16/13.5/12.5、间距 0/4/8/12/16/24/32、圆角 4/8/12/16/胶囊，按（显示器 DPI × 用户缩放）解析成 `Metrics` |
| 布局 | `studio/design/layout.{h,cpp}` | Flexbox 子集：方向、间隙、内边距、Fixed/Fit/Grow/Percent、min/max、交叉轴 Align、主轴 Justify。纯算术，不依赖 ImGui |
| 控件 | `studio/ui/ui.{h,cpp}` | 一套调色板 + 一套控件：按钮四种权重、勾选、单选、分段选择、输入框、列表行、卡片、徽章、键帽、滚动区 |

规矩只有三条：

1. `studio/` 里没有第二个人写 `12.0f * dpi`——要间距就写 `tokens::spacePx(m, Space::Md)`。
2. 界面上的颜色只能来自 `ui::palette()`（它从 `ThemeColors` 推导），`src/studio/ui/` 之外不出现 RGB。
3. 字要放得进去：单行文字一律先量再画（`fit::ellipsize` / `fit::bestTier`），标题在空间不够时自动降一档。

### 帧几何

`drawFrame` 每帧先算完所有区块再画：

```
window
├── header    只有 wordmark + 忙碌转轮，右端四个系统图标
├── body      Row [ 左栏(固定 26%) | 聊天区(Grow) | dock(Fixed) ]   dock 可用 F9 关闭
│   ├── 左栏    Col [ Sessions（内容高度） | 手柄 | Files（吃掉剩余） ]   Files 标题上的箭头折叠整列
│   └── 浮层    对话区右侧常驻竖排圆钮（New/Sessions/Reasoning/Dock）；左上角角色工牌货架（最多两行，其余 +K）
├── composer  控件条（角色／模型胶囊、插入、许愿、pill）+ 下方的输入框，两块矩形永不交叠
├── footer    状态行、排队行、服务栏
└── slash     锚在输入框上方的 "/" 菜单浮层
```

高度全部由本帧内容量出来：有没有角色工牌、dock 开不开、有没有排队行、输入框里有几
行字，都会改变结果。这就是窗口缩放不再"慢一帧"、也不再需要 `static float
bottomHeight` 的原因——那类上一帧残留状态在这个文件里已经一个不剩。

### 动作表是数据，每行只有一个家

按钮曾经是绘制点上写死的六个字面量，而"响应式"那一段会把放不下的直接**丢掉**：
"按钮和 TUI 能做的事对不上"是字面意义上的事实，窗口越窄越对不上。现在
`src/studio/design/actions.h` 里是"每个文档化的键一行"，每行写明它用哪个线条图标、
属于哪个 `Group`。分组的位置是固定的，所以窗口再窄也不可能把功能藏进一次换行里：

| 分组 | 行 | 画在哪 |
|---|---|---|
| `Content` | New / Sessions / Reasoning / Dock | 对话区右侧的竖排圆钮 |
| `System` | Theme / MCP / Config / Help | 标题区最右上角 |
| `Input` | Role / Model | 输入区的控件条，画成胶囊 |
| `Layer` | ThemeEditor（`F7`） | 视觉系统面板的第二层 |

Reasoning 与 Dock 是唯一两个画状态的：开＝accent，关＝弱化色（`ui::fabButton`）。
其余每一行都是动作，点一下就亮的图标等于宣称有一个并不存在的开关。

`tests/unit/test_studio_design.cpp` 断言表里的快捷键集合等于参考手册的键位表、每行都
写了线条图标、且四个分组正好各持有每一行一次（旧 header 把 Role 画了两遍——一个 chip
加一个按钮——读者分不清哪个才算数）。

### 左栏：会话与文件

左栏是调度台（参照窗口的形状）：这个窗口在跑什么、磁盘上有什么。

| 面板 | 显示什么 | 接到哪里 |
|---|---|---|
| Sessions | 本窗口拥有的 pane，**一个一张卡片**：第一行标题 + 状态，下面同一张卡里是 CPU / MEM / GPU 三条细进度条。选中的卡用强调色描边、悬停填充；点一下切过去，右键出唯一那个菜单，中键关闭，`+ New` 在树当前目录开一个会话 | `App::activatePane` / `closePane` / `startPaneHere` |
| Files | 当前 pane 工作目录的树。双击文件夹换根、双击文件发路径；每行右边缘两个热区 `>`（纯路径）和 `@`（`@path`，proJV 本来就懂的上下文写法）；右键菜单再给一遍，外加复制与在此启动 | `ftree::Tree` + `path_text::payload` |

三条规矩：

1. **agent 碰不到的行要标出来。** 树去问 `ToolPaths::resolve`，允许根之外的行画淡、tooltip 写原因——被拒绝在点之前就能看见，而不是等工具回一句 `__WORKSPACE_VIOLATION__`。
2. **测不到就是 `-`，不是 `0`。** GPU 0% 和 GPU 未知 是两句不同的话（见 `src/platform/system/isystem_stats.h`）。
3. **每个点击都有回执。** 最近一次动作的一行结果在服务栏右端停六秒，没有任何操作会静默结束。

### 一个窗口，多个 pane

一个 pane = 一个 `SessionRuntime` 加它自己的聊天、输入行与推导出来的 Screen（`src/studio/studio_app.h` 的 `struct Pane`）。界面外壳是共享的，读的是当前 pane。两条要点：

- **工作目录按 pane，不按进程。** `SessionRuntime::setWorkspace` 在 `initialize()` 之前存下它，`session_runtime.cpp` 里 7 处 `getWorkspaceDir()` 改读这个成员；默认值仍是启动目录，所以 TUI 与 `projv run` 行为不变。任何地方都不调 `chdir`：一个 pane 改进程目录，会把别的 pane 的工具和它的快照库一起挪走。`/undo` 守同一条规则：快照库按工作目录取，同一个目录上的两个 pane 共享一份基线、一个 blob 目录和一个索引，另一个目录上的 pane 看不到、也还原不到那个目录的文件。turn 仍然按会话算：每一轮都带着会话数据库名，别人的 turn 留下的内容不会被这一轮记成自己的改动。
- **忙着的 pane 拒绝关闭。** `closePane` 回一句先按 Esc 停，而不是销毁一个工作线程还在写库的 `SessionRuntime`。

开会话没有对话框：从文件树落点——工具栏上的 `+`、文件夹右键的 "Start a session here"、或 Sessions 面板的 `+ New`（用树当前目录）。想换目录就在树顶那行路径里输。

- **开一个会话的代价是一帧 + 约 40 ms。** 按阶段计时实测过：卡片和 `starting...` 在点击那一帧出现，`SessionRuntime::initialize()`（配置、工具、agent、提示词、固定上下文块、MCP 起进程）约 40 ms，整次点击不到 100 ms。所以引擎工作留在 UI 线程；挪到后台线程试过，会在 `initialize()` 里崩，而且没有值得挪的东西。之前感觉到的 3-5 秒是同一条路径上的**崩溃**（`newPane` 里移动后使用了空 `unique_ptr`），不是这个调用。
- **同目录的第二张卡片带序号**（proJV @ Release (2)），两张卡不会读起来一样。
- **每张卡先 `Dummy()` 占位再画**：卡片和树行都是绝对矩形绘制，不先占位 ImGui 就会报 "SetCursorScreenPos() to extend window boundaries" 并把整块面板描成纯红；右键菜单由行打开、但只在循环外画一次，否则同名弹窗每行查一次就是 id 冲突（多 pane 右键出错就是它）。

## 一致性测试

- `tests/unit/test_view_model.cpp` 钉住推导，并与 TUI 自己的渲染器交叉验证：
  视图模型产生的每个标签，必须逐字出现在 `chat_view::renderBubbles` 对同一批
  气泡的输出里。
- `tests/unit/test_studio_design.cpp` 钉住几何：字号阶梯单调、缩放被夹住、
  行/列/Percent/Grow/min-max 的矩形、CJK 算两列、省略号不切断码点、
  `bestTier` 选最大能放下的档位、多行输入框需要几行（换行符／折行／末尾换行符），
  以及头部那张表：每个文档化的键恰好一条、开关与角色胶囊的标签跟随状态、
  `actions::pack` 只换行不丢按钮。这些模块都不含 ImGui，所以不需要 GPU 也能测。
- `cpuPercentBetween` 同样钉住：四核上一秒 CPU / 一秒墙上时间 = 25%，进程树变小会夹到 0，零长度窗口没有速率。
- `tests/unit/test_worker_wait.cpp` 钉住退出语义：干完的线程会被 join（可以安全清理），
  没干完的线程被 detach 且调用立刻返回（`src/core/runtime/worker_wait.h`）。没有"等 N 秒"这种判据。
- `tests/unit/test_status_line.cpp` 钉住 `Stopping...`：取消请求压过所有运行中的状态，
  但空闲时不会显示（两端共用这一条推导）。
- `proJV_studio --dump-view-model screen.json` 写窗口快照；
  `proJV_tui run --jsonl` 写同一会话的事件流。两者对照，就是"不靠人眼看屏幕"
  找行为差异的方法。

## 每个会话的数字能说什么、不能说什么

`ISystemStats` 每个会话喂一组 pid，所以卡片上的 CPU/MEM/GPU 属于这个会话自己的子进程：它的后台任务（`bg_task::Snapshot::pid`）、它的 MCP 服务（`mcp::Manager::serverPids`），以及它自己的 runner 当前持有的那个子进程（`IProcessRunner::CurrentPid`——每个 pane 各持一个，`Pane::runner`）。两条限制写明：

- **runner 是串行的，但 owner 不共享。** `IProcessRunner` 一次只跑一个子进程、且全程持锁（`src/platform/process/iprocess_runner.h`）。studio 给每个 pane 一个自己的 runner，所以两个 pane 的 shell 可以并行，一个 pane 的 ESC 只打到自己那个子进程。
- **Linux 上 GPU 是 `-`。** 内核只暴露整卡占用（amdgpu 的 `gpu_busy_percent`），没有按进程的；从整卡数字里分一份给会话，是把猜测包装成测量。Windows 的 PDH 实例名带 `pid_<n>`，那里的数字是真的。

### 工具块折叠成一行

聊天区把一次工具调用画成一行——三角、第一个调用、结果状态、被折起来的内容有多大——点击展开。哪个气泡属于哪一行的规则本来就在推导里，所以折叠也在那里算（`view_model::ChatRow` 的 `key`、`collapsible`、`collapsed`、`summary`、`status`、`diffSummary`、`diffText`、`extraFull`、`lines`）。

- 一行由 `key`（`"<msgId>:<k>"`，在 `studio_app.cpp` 追加气泡处生成）识别，绝不用行号：流式追加和最旧 200 条的裁剪都会让行号错位。
- `view_model::Source::toolsCollapsed` 是总开关，`expandedKeys` 是用户手工打开过的行——和 `reasoningExpanded` 同一个形状，所以 `build()` 仍是纯函数，快照仍可做基准测试。
- 写文件工具的 diff 被吸进它自己那一行。它以前会让合并循环提前退出：一次回合两个调用时，第二个结果掉出来变成 "Result" 卡片，每份 diff 再各自成卡片。TUI 仍把 diff 画成独立块，那边同步改是另一个决定。
- `extraFull` 存结果正文（`Bubble::body`）；`extra` 保留 TUI 的五条上限（截的是压缩后的展示串）。
- 点击命中在 `EndChild` 之后判定（那里才拿得到该子窗口的矩形），并且消费点击的那一帧不再进 `TextSurface::handleInput`，否则一次按下既折叠行又开始选字。

`proJV_studio --screenshot out.png [--frames N] [--demo-chat] [--expand KEY] [--scroll-up N]` 走真实绘制路径渲染，再读回帧缓冲写成 PNG。不引入图像库：`src/studio/png_writer.cpp` 直接写 stored deflate 块（见 `tests/unit/test_png_writer.cpp`）。`--demo-chat` 灌一份固定对话，验收图因此不依赖在线模型。

### 页脚属于对话列

输入框和服务栏是这个会话自己的家具，所以它们住在对话列里：左右两栏各自拿到全高，页脚的左边缘与输入框对齐，而不是与窗口对齐。状态行从输入框上方的堆叠里搬到了它右边的列（上行是状态，下行是本轮计时或 squad 胶囊），正是这一列给输入框换来默认两行的高度：`composerRowCount` 不再返回小于 2 的值。

跟随对话末尾是**读者自己的闩锁**（`App::followEnabled`）：滚轮滚离末尾或拖动滚动条关掉它，滚回末尾重新打开，别的东西都不碰它。它开着的时候，聊天每帧都贴住底部（`ui::scrollToBottom`）。内容到达**永远不会**去武装任何东西——之前三版都这么干，三版都同样死法：它们必须在某一帧回答"读者是不是跑远了"，而 ImGui 报的内容高度比刚画完的行落后一帧（imgui.cpp 里那句 "Update contents size from last frame"），于是一个只是在追赶新气泡的视图被判成"跑远了"，从此放弃。逐帧追踪显示，流式输出一分钟后会落后 1.3 屏。`--demo-stream N` 每 N 帧追加一条演示气泡，这个 bug 就是靠它复现的。

服务栏是**属于 pane 的**：workspace 取自 `Pane::workspace`（以前打印的是窗口的启动目录），receipt 存在 pane 上，会话卡片直接问 pane 要当前阶段而不是读它的 `Screen`——每帧只重建活动 pane 的 Screen，其它卡片上的阶段停在它上次被看的时候。窗口还接管了 TUI 的"回合结束"提示音（`tui::beepIdle`，与 `main_tui.cpp` 同一个下降沿）。

spinner 是画出来的圆弧，相位取自帧号（所以截图可复现），不是 TUI 的 `|/-\` 字形——那几个字符挨着标签看就是一根多余的竖线。两个右键菜单都在 `BeginPopup` 之前压自己的窗口内边距：弹窗在自己的窗口开始时读取这个值，写在块内不起作用，结果是文字压到边框上。

## 关窗就是退出

`src/studio/main_studio.cpp` 的主循环四件事：泵消息、tick、绘制、交换缓冲。这一版没有托盘图标、
也没有隐藏状态，所以循环不必先问"有人看得见吗"：关窗直接退出（`WM_CLOSE` 投递 `WM_QUIT`），
这就是 0.8.4 的规矩。

0.8.6 加了通知区域图标，好让 daily 面板在窗口藏起来时继续跑；这同时让"窗口存在但无法呈现在
屏幕上"变成用户会主动走到的状态。在这种表面上调 `SwapBuffers`，图形驱动里可能一直阻塞；阻塞
期间线程不泵消息，Windows 判"无响应"，最后结束进程。0.8.6b 改成隐藏时不绘制，把"永久卡死"
换成了"还原后第一帧卡一下"。两者都随托盘一起去掉了：表面一直在提交，不会变陈旧；
`--screenshot`（本来就要渲染隐藏窗口）保留自己的保护。

循环固定 30 fps：`swapInterval` 关掉（0），每一帧对着截止时间排（`nextFrame += 1000 / 30`），
而不是"这一帧花多久、再睡 8 ms"。提交不再等 vblank，就不会把 UI 线程停在里面；截止时间吸收
Windows 约 15.6 ms 的定时器粒度（晚一帧后面就跟一个更短的睡眠，速率不会漂），某一帧超时就
重新对齐，不会连着补帧。SDL 那半边是同一套节奏。

## 有意保留的差异

- **一个窗口拥有多个会话。** TUI 是一进程一会话；studio 能并排多个 pane，各带自己的工作目录。这是 studio 的特性而不是共享推导：pane 状态住在 `src/studio/studio_app.h`，`view_model` 一个字段都没加。
- **资源采样有自己的线程，且不拉子进程。** `ISystemStats` 只读计数器（Windows 用 Toolhelp32 + `GetProcessTimes` + PDH，Linux 用 `/proc` + sysfs）。它从不经过 `IProcessRunner`——那个 runner 按设计一次一个子进程，采样排在一条 30 分钟的命令后面毫无意义。没有的 GPU 计数器报未知并给原因，绝不编一个 0%。
- **多 pane 共享一个进程时，不做 per-pane 的 CPU/MEM 归属。** 它们的 shell 子进程同父，System 面板报整棵树；给出 per-pane 数字等于把猜测包装成测量。
- **暂不做版面持久化。** 左栏宽度、分割比例、树根只在内存里，跟没有 `imgui.ini`一致。
- **停靠开着，但还没有 dock 宿主。** 设了 `ImGuiConfigFlags_DockingEnable`、
  关掉了多视口（D1）；版面仍是 TUI 的固定版式，浮动面板等 08.7 蓝图编辑器要用
  时再接。
- **窗口有鼠标，也有选区模型。** 聊天区文字可拖选并 Ctrl+C 复制
  （`src/studio/studio_text.cpp`）；`/` 列表是锚在输入行上方的浮层窗口，永远不会把
  输入框挤出窗口；模态对话框带 Close/OK 按钮。这些都是键位表之上的补充，从不替代它。
  拖选像文本框，靠四条规则：高亮画在**前景** draw list 上并按聊天区矩形裁剪（子窗口的
  文字在父窗口之后渲染，画在父窗口列表上的高亮会被它标记的那些字盖住）；拖到空白处
  没命中任何字形时吸附到最近一行的首列或末列，所以滑过两个气泡之间的缝隙不会"卡住"；
  每行都带着它换行时用的字符宽度；流式块与已完成行用同一个 `blockSeq` 编号，跨两者拖选
  按视觉顺序复制（老的固定 `-11/-12` 让正在输出的块排在整个对话之前）。排序规则自身
  在 `src/studio/design/text_select.h`，不 include ImGui，由
  `tests/unit/test_studio_select.cpp` 钉住。
- **十个模态共用一个外壳。** 标题栏（含关闭按钮）、可滚动正文、右对齐动作页脚，
  尺寸随内容长；按钮里主操作用强调色。以前十种对话框十种尺寸，在 150% 下会裁字。
- **次要文字以可读性优先。** `studio_theme::readable()` 把次要文字提到对窗口底色
  至少 4.5:1 的对比度。Light 主题里那档"禁用灰"只有 2.7:1，在终端里没问题，
  在窗口里看不清。
- **版面按行缓存**，长会话不再每帧重解析——正是那份二次复杂度让编排运行时窗口
  看起来"没响应"。
- **不写 `imgui.ini`。** 版面固定，没有需要漂移的状态文件。
- **正文字号 16px（100% 时）。** 上一版是 14.5，在 4K/100% 上要凑近看；整套阶梯
  按 ~1.2 的比例重排，先保证能读，再谈层级。
- **退出不定死时间，清理不了就不清理。** `SessionRuntime::shutdown()` 只问一句：
  工作线程结束了没有？结束了就 join，然后关库、收子进程、关 MCP；没结束就 detach，
  **什么都不清理**——因为线程可能还在写会话库，在线程还活着时关库就是 use-after-free
  （`src/core/runtime/worker_wait.h`）。剩下的交给操作系统回收，SQLite 下次启动重放 WAL。
  上一版是“等 5 秒再照常清理”，两头不讨好：既像随机卡顿，又踩了那个竞态。
- **ESC 立刻可见。** `Agent::cancel()` 置 `AgentStatus::cancelling`，
  `status_line::render` 把它渲染成 `Stopping...`，两端在下一帧就能看到“请求已收到”。
- **回合路径里的每个阻塞等待都可取消。** 并行工具抢槽原来是 `cv_.wait`，从不看取消位，
  停在那里的线程叫不醒；现在等的是“有槽位 **或** 已取消”
  （`src/core/agent/agent_role.cpp`），与审批等待同一个范式。
- **输入框是一个控件，不是“卡片套输入框”。** 输入框自己的框就是那个框：主题底色、
  一条 hairline 边框、token 圆角与内边距，并把 `ImGuiCol_NavCursor` 推成透明；
  键盘焦点只取一次（每帧抢焦点会让窗口里其他控件都按不下去）。
  之前是卡片 + ImGui 焦点高亮，两圈必然对不齐。
- **输入框是多行的。** 换行由 `ImGuiInputTextFlags_WordWrap` 负责，高度由这一帧先量
  好的行数决定（最多七行，再多就在框里滚动）——所以输入框长高的同时，聊天区就少
  同样的高度，不需要等下一帧。
- **页脚在 Body 档。** 状态行与服务栏原来是 Small（13.5px），"字太小"报过两次；
  终端只有一个字号，窗口的页脚现在也跟聊天正文一样大，只有徽章还小一号。
- **多行粘贴保留换行。** 单行输入框当年必须把它们压成空格（以免粘进来就自己发出去）；
  现在 Enter 才是发送键、Shift+Enter 是换行，粘贴的块不会自己发出去。制表符仍变空格，
  截断上限沿用 TUI 的。

## 不靠人眼测试这个窗口

- `build/studio.ps1` 用 `Start-Process` 启动/停止。直接用 `start` 会让 GUI 继承
  shell 的 stdout 管道，命令要等到窗口关闭才返回——这就是"kill 没生效"的真相。
- `build/shot.ps1` 截图前先声明 per-monitor DPI awareness。DPI-unaware 的
  PowerShell 在 4K/150% 屏上拍到的是缩放到 2560x1440 的桌面，底栏会缩成几粒近黑像素。
- `build/drive.ps1` 注入按键前把目标窗口切到 en-US。中文输入法激活时，预编辑会吞掉
  注入的字符。
- `PROJV_STUDIO_DEBUG_LAYOUT=1` 会写 `layout.log`（各区块光标位置、clip 矩形、
  帧心跳）与 `wnd.log`（原始 Win32 按键消息）。这一阶段每个版面与输入缺陷都是靠
  这三个文件定位的。

## 文件

| 文件 | 负责 |
|---|---|
| `src/studio/main_studio.cpp` | Windows：WGL 上下文、输入法钩子、主循环 |
| `src/studio/main_studio_sdl.cpp` | Linux：同一套循环，走 SDL2 |
| `studio/studio_app.{h,cpp}` | 状态、动作、按键表、填充 `Source` |
| `src/studio/studio_ui.cpp` | 主界面：聊天、dock、状态、会换行的头部、输入 |
| `src/studio/studio_leftbar.cpp` | 左栏：Sessions、Files、System 与两条拖拽手柄 |
| `src/studio/studio_modals.cpp` | 十个模态（没有启动器：会话从文件树开） |
| `studio/design/file_tree.{h,cpp}` | 树模型：Explorer 顺序、惰性层级、可见行 |
| `studio/design/path_text.{h,cpp}` | 路径 -> 提示文本的规则（`>`、`@`、加引号） |
| `studio/design/gauges.{h,cpp}` | System 面板的字节/百分比/占比/上限算术 |
| `studio/design/work_clock.{h,cpp}` | 回合耗时与吞吐，时间戳外部注入；结束的一轮把时长冻结在 `finalElapsedMs` |
| `studio/design/text_select.{h,cpp}` | 一次拖选覆盖了什么：归一化顺序、行区间、列区间（不碰 ImGui，所以可单测） |
| `src/platform/system/isystem_stats.h` | 采样接口（不拉子进程，未知不等于 0） |
| `src/platform/system_stats_{win,linux}.cpp` | 两份实现（Toolhelp32 + PDH / `/proc` + sysfs） |
| `src/studio/studio_modals.cpp` | 十个模态 |
| `src/studio/studio_markdown.cpp` | `markdown_text` 行 -> ImGui 绘制 |
| `src/studio/studio_theme.cpp` | `ThemeColors` -> ImU32（studio 唯一的颜色转换）、字体 |
| `studio/design/actions.{h,cpp}` | 头部按钮表：每个文档化的键一行，外加换行打包 |
| `studio/design/tokens.{h,cpp}` | 尺寸阶梯（字号/间距/圆角）与 `Metrics` |
| `studio/design/layout.{h,cpp}` | Flexbox 子集求解器，纯算术 |
| `studio/design/fit.{h,cpp}` | 量宽、省略号、按档位自适应、折行行数，量测函数外部注入 |
| `studio/ui/ui.{h,cpp}` | 调色板 + 控件工具箱（按钮/勾选/单选/分段/输入/列表行/滚动区） |
| `src/core/view_model.{h,cpp}` | 上面的契约 |
| `src/view/speaker_slots.{h,cpp}` | 两端共用的角色配色槽 |