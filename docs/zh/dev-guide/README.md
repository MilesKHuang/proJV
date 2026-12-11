# proJV 开发指南

> [English](../../en/dev-guide/README.md) | **中文**

> 读完这页你能：编译、跑测试，并且知道改某个功能该开哪几个文件。

## 一次请求的路径

```
输入框
   |  Agent::submitUserMessage
   v
Agent（src/core/agent.*）  —— 会话、上下文预算、压缩
   |  ChatRequest
   v
DeepSeekClient（src/client/deepseek.*）  —— libcurl、SSE、重试
   |  StreamCallbacks：text / thinking / tool_call
   v
Agent 回合循环  —— 审批？-> ToolRegistry::execute -> 工具结果
   |                     （或：进入编排阶段，见下）
   v
ChatView / 气泡（src/tui/*）  <-- onEvent / onProgress
```

编排是一个独立阶段：工具阶段结束后，`SessionRuntime::runSkillBlocking` 创建 `SquadRunner`，
它持有一组角色 `Agent`。每个 Agent 跑与主 agent 同一条回合循环，只是取报告回合的策略值；
runner 解释 `config.json`（轮次、动作、槽位、投票），把 `[角色]` 消息发进同一个聊天区。

## 编译与测试

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

- 测试用 doctest：`tests/unit/` 测逻辑，`tests/golden/` 在内存里渲染 FTXUI 界面
  （不需要真终端）。
- `PROJV_BUILD_TESTS=ON` 是默认值；发布包不带测试。
- CI（`.github/workflows/ci.yml`）在 `windows-latest` + `ubuntu-latest` 上跑上面
  三条命令；打 `v*` 标签时走 `release.yml`，额外用 CPack 打包。

## 目录结构

```
src/
├── common/     debug 日志、base64、sha256、JSON 取值、shell 输出整形
├── client/     DeepSeek 客户端、请求/响应模型、错误文案
├── core/
│   ├── tool/      工具注册表、路径矩阵（ToolPaths）、diff 捕获槽
│   ├── context/   session、上下文装配、项目上下文、prompts、图片、
│   │              token 估算、todo 状态
│   ├── agent/     Agent（主/角色）、回合循环、编排引擎、wish、删除守卫、声明表
│   ├── store/     config.toml、SQLite 存储、快照
│   ├── runtime/   SessionRuntime、后台任务、daily 例程、事件流
│   └── mcp/       MCP 客户端（stdio JSON-RPC）：分帧、子进程控制、配置
├── view/      前端中立的派生层：视图模型、气泡、Markdown 文本、diff 行、
│              状态行/状态栏、审批逻辑、斜杠菜单、主题
├── tools/     按工具种类分目录：file/、shell/、web/、agent/
├── platform/
│   ├── process/   进程 runner 与系统工具（Windows / Linux）
│   ├── system/    整机采样（CPU、内存、负载）
│   ├── desktop/   通知与开机自启
│   └── app/       CLI 参数、安装 shim、日志文件、全部路径函数
├── tui/        终端前端（只含 FTXUI）
└── studio/     GUI 前端（Dear ImGui）：窗口、界面、设计系统
tests/          doctest 单测 + golden 渲染测试
projv_files/    运行时数据：theme/、pytool/、skills/（config/prompts/sessions
                首次启动时生成，永不打包）
external/       内置依赖：FTXUI、imgui（docking）、SQLiteCpp、curl、
                json、toml++、loguru、doctest
```

## 依赖

| 库 | 用途 | 位置 |
|----|------|------|
| FTXUI 7.0.3 | 终端界面 | `external/` |
| Dear ImGui 1.93.0（docking） | studio 图形界面 | `external/` |
| SDL2 | Linux 上 studio 的窗口（输入法） | 系统库 |
| SQLiteCpp 3.3.3 | 会话存储 | `external/` |
| libcurl 8.21.0 | HTTP | Windows 在 `external/`，Linux 用系统库 |
| nlohmann/json | JSON | 单头文件 |
| toml++ | config.toml | 单头文件 |
| loguru | 日志 | `external/loguru.cpp` |
| doctest | 测试 | 单头文件 |

不需要 vcpkg / conan / npm / pip。

## 真正要紧的代码约定

- **线程模型。** FTXUI 只在 TUI 线程。耗时活儿（API、工具、编排）在 worker 线程。
  UI 回调（`onEvent`、`onProgress`）只在 join 之后、在 runner 线程调用，worker 线程
  绝不直接调。
- **取消。** `Esc` -> `Agent::cancel()` -> `ToolRegistry::cancelAll()` ->
  `IProcessRunner::Cancel()`；编排另有一条 cancel probe
  （`SquadRunner::setCancelProbe`），因为 TUI 摸不到 runner 对象。
- **只有一个进程 runner。** `Run()` 全程持锁是刻意的，不要改成进程池；需要并发的
  场景用内部工具。见 `src/platform/process/iprocess_runner.h` 的注释。
- **错误格式。** 工具返回字符串；错误以 `Error:` 开头（编排内部是 `[error]`），
  这些文本是给模型读的。
- **测试缝。** 角色 `Agent` 支持脚本化 responder（`setResponder` /
  `setResponderMulti` / `setResponderText`），所以编排测试不联网。
- **编码。** 源码 UTF-8；MSVC 需要 `/utf-8`（已按 target 设置）。

---

接着读 -> [模块地图](module-map.md) | 改动配方 -> [recipes](recipes.md)

代码为什么长这样 -> [设计决策](decisions.md)：十二条踩了就会出问题的规则，以及本次
结构重构留下的两条例外。

当初怎么合进去的 -> [Agent 统一](agent-unification.md)：把旧的"角色类"并进 `Agent` 的实测
计划，每一步的代价，以及回合循环现在的样子。

那个窗口 -> [studio](studio-gui.md)：同一引擎的 Dear ImGui 前端，以及让它与 TUI 保持一致的那份视图模型。编写 squad -> [squad 编写指南](../user-guide/09-squads-authoring.md)：不看源码也能搭出 sub-agent 编排（配置全表、模板陷阱、两种模式、两个可复制例子、起飞前清单）

安全边界 -> [安全边界](security-model.md)：哪些路径有检查、哪些没有、为什么不做沙箱

用别的程序驱动这个引擎 -> [sdk](sdk.md)：`include/projv/sdk.h`、`examples/` 里的六个 goal 文件，以及两个刻度（判多严、谁来答）。
