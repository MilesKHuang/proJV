# 04 · 前端：先讲架构，再给一张"屏幕上那块在哪"的地图

屏幕上出了问题、或者你正要动屏幕上的东西时，看这一页。

## 1. 架构，一屏讲完

```
projv_harness/view/            唯一的一层推导。用户读到的每个字符串、标签、颜色名、行序、
                               计数，都在这里定。
   view_model.{h,cpp}          Frame -> 各面板里放什么：行、dock、状态带、模态框
   bubble_model.{h,cpp}        一条消息 -> 用户看到的气泡（markdown、工具行、diff）
   chat_anchor.{h,cpp}         滚动那点算术：视口从哪一行开始
   theme_colors.h/.cpp         完整的一套颜色词汇（一个 Theme 的字段）
   theme_manager + theme JSON   当前是哪套主题，主题文件能设什么
   status、status_bar、speaker_slots、diff_rows、markdown_text、slash_menu、paste_flatten

application/tui/               FTXUI：画 Frame、收按键，别的不管
application/studio/            Dear ImGui：同样的事，外加分栏布局
```

**让两个前端不走样的那条规定**：前端不许自己发明内容。标签、计数、行序、颜色决策要变，就改在 `view/`
里，两个前端一起得到。前端里出现写死的 RGB 就是 bug：每个颜色都是 `ThemeColors` 的一个字段。

**动像素之前该知道的三个决定：**

| 决定 | 为什么 |
|---|---|
| 推导是个纯函数（`view_model::build(Frame)`） | 不开窗口也能测，而且 `tests/baseline/view_model.json` 会把整份结果逐字节比一遍 |
| 团队状态带是浮在聊天卡上的**浮层** | 一旦在滚动内容里给它留位置，squad 一启动就会把每个气泡顶走（修过两次，第二次是把"留位置"整个删掉） |
| 窗口每帧只取**一次**状态快照 | 一个"再问引擎一次"的 getter 就是看不见的每帧开销；面板上的计数都来自那一份快照 |

## 2. 屏幕上那块东西在哪？

用假造的会话跑窗口 —— 不用模型、不用 key —— 一次点亮一块。下面每个开关只点亮一个区域，所以这张地图
是**看得见的**，不是让你想象：

```bash
proJV_studio --demo-chat --screenshot shot.png                     # 素帧
proJV_studio --demo-chat --agents 5 --todo --task --screenshot b.png
proJV_studio --demo-chat --composer --insert --screenshot c.png
proJV_studio --demo-chat --palette --screenshot d.png
```

| 屏幕上的区域 | 点亮它的开关 | 谁画的 | 谁推的 |
|---|---|---|---|
| 顶栏：wordmark + 四个系统图标 | 一直在 | `studio_ui.cpp` 的 `drawHeader`、`drawSystemIcons` | `view_model`（标题、tokens、主题） |
| 对话上方的角色卡 | `--agents N` | `drawAgentStrip`、`drawRoleCard` | `view_model::AgentRow`（来自 squad 状态快照） |
| 对话区：markdown、工具行、diff、折叠 | `--demo-chat` | `drawChat`、`drawRowBody`、`drawFoldedTool`、`drawDiff*`、`drawSpinner`、`drawStreaming` | `bubble_model` + `view_model::ChatRow` |
| 右侧 dock（TODO、任务、agent） | `--todo`、`--task` | `drawDock` | `view_model` 的 dock 行 |
| 输入条和文本框 | `--composer` | `studio_input.cpp` | `view_model` 的 composer 状态 |
| 插入选择器 | `--insert` | `studio_modals.cpp` | `slash_menu` |
| 主题卡片（盖在编辑器上） | `--palette`、`--paletteEditor` | `studio_theme.cpp` | `theme_manager` + `ThemeColors` |
| 各种模态框：设置、会话、模型、MCP | 应用里 | `studio_modals.cpp` | `view_model::Modal` |

TUI 是同样的区域、自己的画法：`application/tui/chat_view.cpp`（对话）、`status_line*`（顶栏）、
`todo_view.cpp`（dock）、`markdown_view.cpp`、`diff_view.cpp`、`config_view.cpp`、`mcp_view.cpp`、
`theme_editor_view.cpp`。

## 3. 出什么毛病，先看哪个文件

| 哪儿不对 | 第一个该打开的文件 |
|---|---|
| 某一行的文字、顺序、折叠状态、哪几行合并成一张卡 | `projv_harness/view/view_model.cpp` |
| 气泡里的 markdown、工具块、diff 渲染 | `bubble_model.cpp`（内容）+ 前端的 `drawRowBody`（画） |
| 滚动乱跳、滚不动 | `view/chat_anchor.h`（算术）+ 前端动手的地方（`drawChat` / `chat_view.cpp`） |
| 两个前端颜色都错 | `theme_colors.h`（字段）+ 主题 JSON |
| 只有一个前端颜色错 | 那个前端自己的映射：`theme_map.cpp` / `studio_theme.cpp` |
| 按键没反应、或者作用不对 | 前端的输入文件（`studio_input.cpp`、`app_tui.cpp`）→ 它调的那个动作 |
| 某个尺寸下布局难看 | `application/studio/tokens.h`（间距、圆角、字号）+ `studio_ui.cpp` |
| 休眠卡、pane 清单（`studio_state.json`）、15 分钟规则 | `application/studio/studio_state.h` + `studio_app.cpp` 的槽位表 |
| 某个终端宽度下排版难看 | `application/tui/` + `view/status_bar.cpp` |

## 4. 先看到改动，再证明它

```bash
proJV_studio --demo-chat --screenshot shot.png     # 像素
proJV_studio --demo-chat --frame-stats --screenshot s.png   # 写出 s.png.frame.txt（每帧毫秒）
proJV_tui --bench-frames 300 --bench-out f.json    # 跑一段帧，算 fps

ctest --test-dir build -C Release -L view          # 推导 + golden 文字渲染
ctest --test-dir build -C Release -L studio        # 设计 token + 文字层
python tests/baseline/run.py --check               # view_model.json：窗口自己的推导
```

改变了屏幕内容的改动，必须**故意**推动其中一份基线；号称中性的改动，得让四份基线逐字节相同。golden
渲染或 `view_model.json` 确实该变的时候，先读 diff，再 `--record`。

## 5. 两个坑

- **每帧重新推导是最贵的错误。** 计数、标签、行都来自那一次快照；一个看起来无害、实际会遍历整段对话的
  accessor，就是毫秒级开销。
- **状态带不属于布局。** 任何"在对话顶部留出空间"的想法，都会在它出现时把每个气泡顶走 —— 先在设计里
  说清楚，再写代码。

## 6. Studio 的左栏与槽位表

左栏从上到下是三段：**Daily** 卡（一直在）、**Sessions / Files** 页签条、以及填满剩余高度的一张
内容卡。Sessions 和 Files 是这张卡的两种页面 —— 它们之间不再有分栏手柄，每次启动都默认停在
Sessions（不持久化）。折叠箭头在页签条右端；折叠后左栏是一条带展开箭头的小竖条，所以折叠不是单向门。

会话卡的第一行就是 pane 的身份：

    #<槽位下标+1> <workspace 末段> : <会话标题>

标题来自会话数据库（`session_meta.title`）；还没有标题的显示 `New session`。鼠标悬停显示完整的
`workspace : title`。没有运行时实例的格子写 `Sleeping zzZ`，CPU / MEM / GPU 一律显示 `-`，不会显示
休眠前的旧采样。

**槽位表。** 窗口用一张固定 15 格的槽位表（`application/studio/studio_state.h` 的 `kMaxPanes`）；
槽位下标 0–14 就是 pane 的身份，卡片显示成 `#1`–`#15`。新建取最小空槽位，关闭释放槽位，到上限时
`+ New` 拒绝并提示 `pane limit reached (15): close one first`。一格只处于三个状态之一：

| 槽位状态 | 是否持有运行时 | 卡片 |
|---|---|---|
| 空置 | 否 | 没有卡片 |
| 休眠 | 否 | `Sleeping zzZ`，CPU/MEM/GPU 显示 `-` |
| 醒着 | 是（runner + SessionRuntime） | 照常显示状态词与资源条 |

`Pane::State`（`Starting` / `Ready` / `Failed`）原样保留，只描述醒着的实例；core 的 phase 状态机
（Idle / Streaming / …）是第三样东西，只在醒着且就绪时读。硬不变量：醒着 ⇒ 持有实例，休眠或空置 ⇒
没有实例。

**状态转移。** 聚焦一个休眠格就唤醒它（新建 runner + runtime，走与新 pane 同一条懒加载队列，随后按
记住的会话路径调 `switchToDialog` 重建聊天）；非聚焦、实例就绪、不忙的格子失焦满 15 分钟就休眠
（`kIdleSleepMs`，`tick()` 里每 5 秒巡检一次）；聚焦的格子永不休眠，正在跑 turn、有排队输入、等审批
或有后台任务在跑的格子不算空闲。休眠会释放运行时和 runner（先 `rt` 后 `runner`），保留身份、
workspace、会话路径、标题、未发送草稿和已显示的消息。

**清单。** `projv_files/studio_state.json`（与 `config.toml` 同目录）记录台面：`version`、顶层的
`focused` 槽位下标（`-1` = Daily）、每个 pane 一行（`id`、`workspace`、`session`、`title`、
`sleeping`）。在每个变化点写（新建 / 关闭 / 聚焦 / 休眠 / 唤醒 / 会话或标题变了），原子写（临时文件
+ rename），启动时只读一次：先把卡片全部摆出（零引擎工作），再把醒着的行按每帧一个实例化、focused
的排最前；休眠的行完全不实例化。文件缺失、JSON 坏了、`version` 不认识 → 空台面（Daily 页）。缺
workspace 的行丢弃，最多保留文件顺序前 15 条，重复 / 缺失 / 越界的 `id` 取最小空槽位，指不到任何行的
`focused` 变 `-1`，focused 指向的行强制为醒着。一次性运行（`--dump-view-model`、`--screenshot`、
`--demo-*`）既不读也不写它（`setStatePersistenceEnabled(false)`）。恢复不会续跑被中断的 turn：core
从 Idle 开始。

**Files 页。** 双击文件用系统默认程序打开（`application/studio/design/open_path.*`：Windows 走
`ShellExecuteW`，Linux 走 `xdg-open`，macOS 走 `open`）；双击目录仍是设为树根，行内图标与右键菜单
仍然负责发送路径 / `@path`。打不开时收据显示 `cannot open <name>: <reason>`，不会崩。

`--demo-sleep` 只把槽位摆成休眠卡（只有身份，没有运行时，不写清单），用于截图。

## 7. Squad 窗口、run 卡、wish 卡

- **Squad 窗口**（设计 05，P2）：聊天栏第 5 个圆钮（`Icon::Squad`，不进 actions 表）打开窗口。它是一个独立窗口：主窗口开着 ImGui multi-viewport（`--screenshot` 运行关掉它，那时窗口浮在主窗口内），所以 Squad 窗口有自己的 OS 窗口（无边框，头行可拖动）。窗口的界面是 studio 自己的，不是 ImGui 的：自绘头行（`Squad - <name>`、模式 chip、Edit 时的 squad 下拉、`Open config`、关闭叉）、studio 调色板与控件库、自绘下拉列表、自绘折叠行；没有 ImGui 标题栏、没有 docking、没有 ImGui 风格按钮。当前
  激活 pane 的 squad 在跑时是 **Run** 视图——第一次看到这次 run 时冻结的定义、实时
  `squadStatus()` 行、按 `progress` 模板匹配点亮当前 step；否则是 **Edit**——选中 squad 的
  `config.json` 经 `SquadConfig::loadFromJson` 解析，文件签名变了就重读（约 1 秒轮询）。方块图就是
  JSON 的形状（agents 条、loop 限制图标、step、action、`on_converge`、config 折叠）；点一个角色打开
  它的上下文面板（prompt 文件、topic、本次 run 产出、它的 action）。`Open config` 用系统默认程序
  打开 `config.json`。
- **run 卡**（P2-7）：聊天区每个 squad run 一张卡（`kind == "squadcard"`）：名字（只有数据库时
  `Squad run`）、状态 chip、实时 progress、交付折叠与过程折叠。角色气泡、`[squad]` 系统行、浮动角色
  条都不再出现。Studio 侧从 run 的 bubble 构建卡片（`studio_app.cpp` 的 `buildSquadCards` /
  `decorateSquadCards` + `squad_ui.*`）；TUI 输出不变。
- **wish 卡**（P3-2）：引擎的三条 wish notice 由 `parseWishNotice`（`studio_state.*`）解析成卡片，
  带状态图标和左侧色条；Decisions / Still open 是折叠列表头。`wishActive()` 时 `wish_glow.cpp` 在
  气泡后面画一层低分辨率渐变（`#version 150`，离屏靶，一个 ImGui 贴图铺到聊天卡上）；0.4 秒淡入、
  0.6 秒淡出，空转一个 pass 后变暗变慢。没有 GL program 就不画，卡片照常。
- 验收开关：`--demo-sleep`、`--demo-wish N`、`--demo-squad NAME`、`--tab files`。

## 8. 附件、文件引用与语音输入（design 06）

- **拖入文件**到主窗口（Win32 `WM_DROPFILES`、SDL `SDL_DROPFILE`）交给 `App::addDroppedPaths`：
  按文件头（JPEG/PNG/GIF/WebP，不看扩展名）判为 `"image"` 胶囊，其它文件与目录为 `"file"` 胶囊。
  重复路径忽略；8 张 / 单文件 30 MiB / 编码后 32 MiB 上限取自 `image_input.h`；有命令胶囊
  （`/wish`、squad、skill）时拒绝添加附件，有附件时选命令胶囊会清空并提示（都有 receipt）。
- **输入区附件行**在命令栏与输入框之间单独一行（`Frame::composerAttach`；无附件不增高）：缩略图
  或文件图标 + 文件名 + ×，放不下尾部 `+N`。点图片打开预览模态（`modal == "preview"`，
  `studio_modals.cpp`；× / 点遮罩 / Esc 关闭）。删胶囊只从 `App::attachments_` 移除——纹理缓存
  `studio_image.*` 与已发送气泡共用。
- **发送**仍是纯文本：`view_model::composeInput` 在命令胶囊之后、文字之前序列化
  `InputView.attachments`——图片 `@"<绝对路径>"`，文件为裸路径。引擎解析不变，TUI 不设置该字段。
- **已发送气泡**：`Bubble.imagePaths` / `ChatRow.imagePaths` 透传图片路径；Studio 显示时去掉尾部
  `[Image] <name>` 行并在文字下方画缩略图（点击预览）。用户/助手正文里的文件路径在文字下方画一行
  引用胶囊（`studio_paths.*` `findFileRefs`：绝对/相对/引号/带空格贪心，只留存在的文件，跳过
  code、链接与 http(s) URL），点击用 `openLocalPath` 打开；两者都消耗点击，不触发选字。
  一行在到达视口底边（含上方所有行）时才构建 extras 并在向上滚动时保留（不让读者脚下内容
  变高）；引用缓存随被看会话切换而清空（切 pane、新会话、切会话）。
- **语音**：输入框右端的麦克风按钮录 16 kHz 单声道 16 位 PCM（miniaudio，`studio_audio.*`；
  Windows WASAPI、Linux best effort、macOS 不可用），停止后把 WAV 上传到
  `POST {baseUrl}v1/tools/asr`（`DeepSeekClient::transcribeAudio`，multipart `file`），结果追加
  到输入框。**没有覆盖层、不锁界面**：同一个麦克风按钮就是全部控制——录音中变成停止方块并在旁边
  显示计时 `0:07`（再点一次停止并识别），识别中显示 `transcribing`（再点一次取消），Esc 也能取消；
  文字回到开始录音时所在的那个 pane（Daily 视图也算一个）；那个 pane 已被关掉时放进当前 pane，
  receipt 会说明。取消或结束的请求不会卡住窗口：取消会中止上传（curl 进度回调），已完成的 job
  在后续 poll 里 join。只有空闲 pane 且有 API key 才能开始；错误（400/408/413/429/503/504、
  无麦克风、无 key、静音）都给 receipt。图片解码前先限界（文件 ≤ 64 MiB、边长 ≤ 16384、≤ 64 MP）；
  重试请求每次重试前清空响应体。
- **design 05 收尾**：无终态行（或 `stopped after`）的 run 卡为 `stopped`；runId → 名字按会话记录并
  带历史兜底（`/<squad>` 行或 `[squad] '<name>' started` 工具结果）；wish 背景用自己的时钟
  （变暗只减速、无相位跳变），着色器 3 层、频率 2.8、拉伸 1.5、法线步长 2 texel。
- 验收开关：`--demo-attachments [preview]`、`--demo-voice recording|transcribing`。
