# 参与 proJV 开发

**简体中文** | [English](CONTRIBUTING.md)

谢谢你愿意动手。这份文件只做路标，不是手册 —— 细节在 `docs/zh/` 里。

## 动手之前

1. [docs/zh/01_build.md](docs/zh/01_build.md) —— 两条命令，以及几道闸门。
2. [docs/zh/05_engine.md](docs/zh/05_engine.md) —— 你的改动属于哪块，哪条测试会告诉你结果。
3. [docs/zh/03_customize.md](docs/zh/03_customize.md) —— 如果这个改动本质是一个文件（提示词、skill、
   squad、主题），它就该写在那儿，不该动 C++。

## 编译和测试

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Windows 上就在 x64 Native Tools 命令行里跑（VS 2019+）。Linux 上先
`sudo apt-get install -y libcurl4-openssl-dev libsdl2-dev`。想省事的话，`scripts/clean_and_build.*`
一条命令全干了。

测试全过才能合并。测试按模块分成五个可执行，各自带一个 ctest 标签：

```bash
ctest --test-dir build -C Release                 # 全部
ctest --test-dir build -C Release -L engine       # 只跑一个模块（engine|tools|client|view|studio）
```

新行为要配新测试，放进 `tests/CMakeLists.txt` 里对应的那份清单（`ENGINE_TESTS`、`TOOLS_TESTS`、
`CLIENT_TESTS`、`VIEW_TESTS`、`STUDIO_TESTS`）—— 它们不是通配，漏了就不会跑。修 bug 要先有能复现的
测试。哪块测什么看 `docs/zh/08_test_map.md`（那是一份快照；当前清单直接读 `tests/CMakeLists.txt`）。

SDK 有两个目录、两种读者。`tests/sdk/` 是验收，第六个标签 `sdk`：六个 goal 文件，带断言、失败退出
非零、不需要 API key。`example/` 是给人抄的例子：不带断言，每个五到二十行（见
[docs/zh/05_engine.md](docs/zh/05_engine.md)）。

```bash
cmake --build build --config Release --target projv_demos   # 例子
ctest --test-dir build -C Release -L sdk                    # 验收
```

编译器查不了的那件事，也属于"可以合并"的一部分 —— 行为回归：

```bash
python tests/baseline/run.py --check   # 事件流、视图模型、请求形状、用例数
```

一次改动声称"行为不变"时，这四份必须逐字节一样；真该变，就先读 diff，再在同一次提交里 `--record`。

## 分支和提交

- 从 `main` 开分支：`feat/<简短名>`、`fix/<简短名>`、`docs/<简短名>`。
- 提交标题用 `type(scope): summary` —— `feat(tools)`、`fix(squad)`、`docs:`、`build:`、
  `chore(tests)`。
- 正文要说清**为什么**，以及哪些东西改了形状（新配置项、新工具、新接口）。评审读的是正文，不是 diff。

## 提 PR

清单在 [.github/PULL_REQUEST_TEMPLATE.md](.github/PULL_REQUEST_TEMPLATE.md)：

- 本地测试跑过；
- 新增或改变的行为有测试跟着；
- **中英文档都更新** —— `docs/en/` 和 `docs/zh/` 是一一对应的镜像，文件名都一样；
  `README.md` 和 `README_zh.md` 同理；
- 别夹带秘密：`config.toml`、`projv_files/sessions/`、API key、日志，都不要提交。

## 会被拒掉的东西

- 把"一个进程一个 runner"改成池，或者去掉那把锁。它是故意串行的（见
  `projv_harness/platform/process/iprocess_runner.h`）。
- 插件注册表、包管理器，或者任何"二进制从磁盘加载代码"的做法。MCP 服务器都不是这些：它们是写在
  `projv_files/mcp.json` 里的外部进程，用 stdio 说话。
- 把颜色写死在主题系统之外。前端只能读 `ThemeColors`（`projv_harness/view/theme_colors.h`）或
  `projv_files/theme/` 里的主题 JSON，转换由前端自己做；新加一个视觉元素就要加一个主题字段，
  不能用一个字面 RGB。
- 往 `projv_harness/external/` 里加目录或改里面的东西，却没在
  [docs/zh/05_engine.md](docs/zh/05_engine.md) 的依赖表里加一行。vendored 的代码是只读的，修要往上游修。
- squad 自作主张删掉它认为没用的代码。死代码只报告，不删。（squad 可以写工具根里的文件 —— 工作区和
  `projv_files` —— 但必须报告改了哪些；`projv_files/sessions` 和 `projv_files/logs` 对谁也不开写。）
- 往 `prompts/*.md` 里重新塞一份工具清单，或者任何把 allowlist 触发词原样写出来的提示词文本。模型读的
  工具清单只有一个来源：每回合生成的能力地图
  （`projv_harness/core/context/context_assembler.cpp`）。
- `docs/archive/` 是 gitignore 掉的本地设计笔记：永远不要提交（不许 `git add -f`，不许加 `!` 例外），
  也不要在提交进仓库的文件里链它（`README*`、代码注释、发版说明、CMake 注释都不行）。要公开的理由，
  写进 `docs/en/` + `docs/zh/`。

## 报 bug

用 issue 模板，附上：proJV 版本（状态栏或 `/help` 里有）、操作系统和终端、模型名、复现步骤，以及
`projv_files/logs` 里相关的那几段。记得先把 API key 抹掉。
