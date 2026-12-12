# 改 TUI 或窗口

两个前端，一份推导。用户**读到的**一切来自共享视图模型，而不是前端自己的副本 —— 这条规矩是两者不
走样的原因，也是「改动要在两边都出现」时第一个该查的地方。

```
application/tui/       proJV_tui    FTXUI，外加 headless `run` 子命令
application/studio/    proJV_studio  Dear ImGui
projv_harness/view/    共享推导：view_model、bubble_model、markdown_text、
                       status、chat_anchor、speaker_slots、theme_colors/manager
```

## 改哪里

| 想改 | TUI | 窗口 | 共享 |
|---|---|---|---|
| 一个气泡/一行的渲染 | `application/tui/chat_view.cpp` | `application/studio/studio_ui.cpp` | `projv_harness/view/bubble_model.cpp`、`view_model.cpp` |
| 状态行 | `application/tui/status_line*` | `studio_ui.cpp`（`statusBand`） | `projv_harness/view/status.cpp` |
| markdown | `application/tui/markdown_view.cpp` | `studio_markdown.cpp` | `projv_harness/view/markdown_text.cpp` |
| 主题/颜色 | `theme_map.cpp` | `studio_theme.cpp` | `projv_harness/view/theme_manager.cpp`；字段表 `theme_colors.h` |
| 工具行的折叠、点击 | `chat_view.cpp` | `studio_input.cpp` | `view_model::build` |
| 滚动 | `chat_view.cpp` | `studio_ui.cpp` + `view/chat_anchor.h` | `chat_anchor`（纯算术） |
| 输入框 / 模态框 | `app_tui.cpp`、`config_view.cpp` | `studio_input.cpp`、`studio_modals.cpp` | — |

每个颜色都是 `ThemeColors` 的字段；前端里出现字面 RGB 是 bug，不是捷径。

## 十秒内看到改动

**窗口，不用模型、不用 key** —— 固定对话走真实推导，再出图：

```bash
proJV_studio --demo-chat --screenshot shot.png
proJV_studio --demo-chat --agents 5 --todo --task
```

**窗口帧耗时** —— `--frame-stats` 把每帧毫秒打到 stdout；今天实测静态 1.2 ms、流式 1.7 ms，布局改动
若翻倍立刻可见。

**TUI** —— `proJV_tui --bench-frames 300 --bench-out f.json` 打印一段帧的 fps。

## 必须保持绿的东西

```bash
ctest --test-dir build -C Release -L view     # 推导 + golden 渲染
ctest --test-dir build -C Release -L studio   # 设计系统与文字层
scripts/dev/baselines.py --check              # view_model.json 就是窗口自己的推导
```

`tests/golden/` 渲染文字帧并比对；`tests/baseline/view_model.json` 是固定对话的整份推导。改动改变了
屏幕上的东西，就必须**故意**反映到其中之一 —— 改了就 `--record`，但先读 diff。

## 两个值得知道的坑

- **团队状态条是浮层。** 它不在滚动内容里占位，聊天内容被裁到它的底部。改成"占位"会让 squad 一启动
  就把每个气泡顶走（我们修过两次，第二次是把占位整个删掉）。
- **每帧重新推导比看起来贵。** 窗口每帧只取一次状态快照；给 `TuiApp` 加一个"再问一次引擎"的
  getter，就是一次隐藏的每帧开销。
