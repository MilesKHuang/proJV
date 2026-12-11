# 参与 proJV 开发

**简体中文** | [English](CONTRIBUTING.md)

感谢关注。这份文件是路标，不是手册 —— 细节都在开发指南里。

## 动手之前

1. 先读 [docs/zh/dev-guide/README.md](docs/zh/dev-guide/README.md)：请求链路、
   编译命令、代码约定（线程模型、取消、错误格式、测试缝）。
2. 翻一下 [module-map.md](docs/zh/dev-guide/module-map.md)，找到你的改动属于哪个模块。
3. 在 [recipes.md](docs/zh/dev-guide/recipes.md) 里找对应配方 —— 它按顺序列出要改的文件。

## 编译与测试

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Windows：在 x64 Native Tools 命令行里跑（VS 2019+）。
Linux：先 `sudo apt-get install -y libcurl4-openssl-dev libsdl2-dev`。

只有全部测试通过才可合并。测试按模块分成五个可执行，各带 ctest 标签：

```bash
ctest --test-dir build -C Release                 # 全部
ctest --test-dir build -C Release -L engine       # 单个模块（engine|tools|client|view|studio）
```

新行为要配新测试，放进 `tests/CMakeLists.txt` 里对应的那份清单（`ENGINE_TESTS`、
`TOOLS_TESTS`、`CLIENT_TESTS`、`VIEW_TESTS`、`STUDIO_TESTS`）——它们不是通配。修 bug
要先有能复现的测试。哪个目标覆盖哪一块看 `docs/zh/dev-guide/test-map.md`，那份地图是
生成的：动了清单就跑 `python scripts/dev/gen_test_map.py`，`--check` 看它是否过期。

SDK 有两个目录、两种读者。`tests/sdk/` 是验收，第六个标签 `sdk`：六个 goal 文件，带断言、
失败退出非零、不需要 API key。`examples/` 是给人抄的范例：不带断言，每个五到二十行
（见 `docs/zh/dev-guide/sdk.md`）。

```bash
cmake --build build --config Release --target projv_demos   # 范例
ctest --test-dir build -C Release -L sdk                    # 验收
```

编译器查不了的三件事，同样属于"可合并"的一部分：

```bash
python scripts/dev/check_deps.py       # 哪个模块可以 include 哪个
python scripts/dev/check_tests.py      # 新头文件必须被某个测试包含
python scripts/dev/check_includes.py   # 每个引号 include 都能解析
```

CI 在 `ctest` 之后跑这三条；当一次改动声称"行为不变"时，用
`scripts/dev/baselines.ps1 -Check` 比对事件流、视图模型和用例数。

## 分支与提交

- 从 `main` 开分支：`feat/<简短名>`、`fix/<简短名>`、`docs/<简短名>`。
- 提交标题用 `type(scope): summary` —— `feat(tools)`、`fix(squad)`、`docs:`、
  `build:`、`chore(tests)`。
- 正文写清**为什么**，并列出形态变化的地方（新增配置键、新增工具、新增测试缝）。
  评审看的是正文，不是 diff。

## 合并请求

清单见 [.github/PULL_REQUEST_TEMPLATE.md](.github/PULL_REQUEST_TEMPLATE.md)：

- 本地测试通过；
- 新增或改变的行为有测试覆盖；
- **中英文档一起改** —— `docs/en/` 与 `docs/zh/` 是镜像，文件名一一对应；
  `README.md` 与 `README_zh.md` 同理；
- 不带敏感信息：绝不提交 `config.toml`、`projv_files/sessions/`、API Key 或日志。

## 会被拒绝的改动

- 把唯一的进程 runner 改成进程池，或去掉它的锁 —— 串行是刻意的
  （见 `src/platform/process/iprocess_runner.h`）。
- 插件注册表、包管理器，或任何被二进制加载的代码。MCP server 不属于这类：
  它是 `projv_files/mcp.json` 里声明的外部进程，通过 stdio 对话。
- 在主题系统之外写死颜色。前端只能读 `ThemeColors`（`src/view/theme_colors.h`）或
  `projv_files/theme/` 里的主题 JSON，各自负责自己的转换；新增视觉元素要加主题字段，
  不许写字面 RGB。
- 在 AGENTS.md 的「Vendored dependencies」表里没有对应行的情况下，新增或改动
  `external/` 下的目录。vendored 代码只读：修复往上游提，不改副本。
- 让编排删除它自行判定为死代码的东西。死代码只报告，不删除。（编排可以写工具根内的
  文件 —— workspace 与 `projv_files` —— 但必须报告改了什么；`projv_files/sessions` 和
  `projv_files/logs` 对所有人只读。）
- 在 `prompts/*.md` 里重新手写工具清单，或让提示词里出现 allowlist 触发串的字面量。
  模型读到的唯一工具清单是每轮生成的能力地图（`src/core/context/context_assembler.cpp`）。
- `docs/archive/` 是被忽略的设计稿：不要提交它（不用 `git add -f`，不开 `!` 例外），
  也不要在任何提交内的文件（`README*`、代码注释、发布说明、CMake 注释）里链接它。
  需要公开的理由写到 `docs/en/` 与 `docs/zh/`。

## 报告问题

用 issue 模板，写清 proJV 版本（状态栏 / `/help`）、系统与终端、模型名、复现步骤，
以及 `projv_files/logs` 里相关的一段。记得把 Key 涂掉。

