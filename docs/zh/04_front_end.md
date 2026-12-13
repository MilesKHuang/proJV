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
