# 设计决策

代码本身说不出来的十二条规则。每一条都是因为破坏它会产生"症状离原因很远"的
bug，并且每一条都真的被踩过。动手改之前，先读你要碰的那一条。

后面两条是本次结构重构中**显式记录下来的例外**，不是遗漏。

## 1. 固定前缀是 P0–P3，P3 每轮重建

P0（角色种子）、P1（环境块）、P2（memory / wish / todo）跨轮稳定；P3（能力表）
每轮重建且**永不落库**。把 P3 写进前缀会让每轮的缓存前缀都变，而整套设计靠前缀
缓存命中才划算。

## 2. `view_model` 是唯一的派生源

两个前端渲染的都是 `src/view/view_model.h` 描述的东西。谁自己在一个前端里拼
标签、颜色引用、派生摘要或行序，一个版本内就会和另一端漂移。新增视觉元素 =
新增视图模型字段，不是新增 TUI 私有函数。

## 3. `IProcessRunner` 一次一个子进程，并且持锁到底

`Run()` 在子进程整个生命周期里持有 runner 的锁；`Cancel()` 只针对自己的子进程。
改成池会毁掉 `Cancel()` 的语义（取消谁？）和 TUI 的 ESC 路径。一个 owner 一个
runner：整个进程一个（TUI、headless），studio 每个 pane 一个。见
`src/platform/process/iprocess_runner.h`。

## 4. 没有 OS 沙箱，文件边界不等于隔离

`ToolPaths` 决定工具能碰哪些路径。那是权限矩阵，不是沙箱：一条 shell 命令能做
用户能做的任何事。不要把它描述成隔离，也不要拿它对抗恶意输入。

## 5. `__WORKSPACE_VIOLATION__` 和 `Error:` 是字符串契约

模型把工具结果当文本读。工具结果开头的 `Error:`，以及拒绝路径时的字面量
`__WORKSPACE_VIOLATION__`，都会被模型和测试解析。改文案等于悄悄关掉它驱动的
行为。

## 6. 强制 `tool_choice` 与 thinking 互斥

对推理模型同时要求"必须调某个工具"会被 API 拒绝。`SubAgent` 已有重试时降级
`tool_choice` 的路径，保留它。

## 7. 带工具的 assistant 回合必须回传 `reasoning_content`

assistant 消息里含 tool call 时，推理文本要在下一次请求里带回。丢掉会得到
一个看起来像 schema 错误的 400。

## 8. `followEnabled` 是读者自持的 latch

聊天会跟随新输出，直到用户向上滚动；这个标志由**读滚动位置的人**清除，不是
"来内容就复位"。按'来内容就复位'会让视图在用户阅读时自己弹回底部。

## 9. diff 捕获槽是 `thread_local`

工具在多个线程上跑、共享一个注册表。文件工具停放 diff 的槽必须是线程本地的；
做成工具或 agent 的成员，两个并发调用会互相覆盖。

## 10. 快照按 workspace 分片

一个 workspace 一个快照库，被这个 workspace 里所有会话共享，因为 /undo 恢复的是
文件，不是对话。按 session 分片会让撤销动到另一个会话的编辑。

## 11. shell 输出保留尾部

`exec_shell` 从头截断、保留尾部：构建和测试的结论在最后。保留头部会让模型永远
看不到 "2 errors generated"。

## 12. 没有托盘，关窗即退出

关窗就是结束进程。托盘 + 隐藏窗口试过，并且在隐藏/恢复时挂死；可靠的做法是
最无聊的那种。

## 13. 例外：`speaker_colors` 留在 `src/tui/`

重构把 `status_line` + `status_bar` 合并成 `view/status.*`，把 `tool_list_parser`
合并进 `core/context/prompts.*`。但**没有**按原计划把 `view/speaker_slots.*`
合进 `speaker_colors.*`：`speaker_colors.h` 里有 FTXUI，那样合并会把前端头文件
放进 `src/view/`，而"view 里没有 FTXUI/ImGui"是构建强制的唯一一处边界。

## 14. 树的规则，以及允许保留的两条边

这条规则靠人读、靠评审守：看每一处 include，出现树不允许的边就要在评审里被拦下。
它守的树是：

    view -> core -> client | platform -> common
    tools -> core
    tui、studio -> 所有（它们是叶子，没有东西反向 include 它们）

有三条边不是"声明例外"，而是直接删掉了——声明例外是欠账，不是设计：

- `core -> view`：runtime 为了一个纯字符串函数（`sessionTitleFallback`）引了视图模型。
  它现在住在 `core/context/session.h`——从消息里派生一个标签，本来就是会话的事。
- 头文件 `core/runtime/session_runtime.h -> tools/shell/python_tool_manager.h`：一个成员
  类型让每个包含 runtime 头的文件（TUI、studio、全部测试）都拖进了一个 tools 类。现在
  成员是不完整类型上的 `shared_ptr`——shared_ptr 会捕获自己的删除器，所以不需要定义——
  而 runtime 唯一那次静态调用变成 core 级声明（`core/tool/pytool_cache.h`），实现留在 tools。
- `memory.md` 原先被当成工具。文档格式搬到 `core/context/memory.{h,cpp}`：runtime 每轮都
  注入那个块，而它的写手只有一个才是工具。`tools/agent/memory_tool.cpp` 只剩
  `registerMemoryTool`，它调用唯一那个公共入口 `applyUpdateToFile(...)`，返回的工具结果
  字符串一字不差。

仍保留一条，都在 `check_deps.py` 里带着理由：

| 文件 | 为什么还要碰 `tools/` |
|---|---|
| `core/runtime/session_runtime_tools.cpp` | 组装点：把工具装进注册表，并持有 pytool 管理器 |

## 15. 只有一个公开头，版本只有一处

`projv_harness/include/projv/sdk.h` 是唯一被安装的头，且不 include 树里任何东西：宿主只对这一个
文件编译。`include/` 下再加一个头，就要守同一条规矩，并在 `docs/<lang>/05_engine.md` 写一行。内部
胶水（`projv_harness/sdk/harness_impl.h`）不允许被 `sdk/` 之外的任何地方 include。

版本只存在于一处：`CMakeLists.txt` 里的 `project(proJV VERSION ...)`，其余地方读生成的宏。
