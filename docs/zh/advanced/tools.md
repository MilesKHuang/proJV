# 深入：宿主自己加的工具

这里被问得最多的两件事：**一张宿主自己填的工具表**，和**不重新编译就能送到模型手里**。两者都已经存在；
这页讲一个工具走的路，以及它可能消失的五个地方。

## 1. 路线，精确版

```
你的函数                              projv::CustomTool{name, description, parameters, run}
   │                                 或运行中 Harness::use(tool)（仅空闲期）
   ▼
工具表                                ToolRegistry：名字 -> {ToolDefinition, 执行体}
   │                                 内建工具由 engine_tools.cpp 注册；你的自己注册
   ▼
边界                                  ToolPaths：哪些根可写，以及本回合是否只读
   │                                  （角色、派发出去的回合）
   ▼
可见性                                isToolAllowed(name)：角色提示词里的 `tools available:` 行，
   │                                  或"自动工具"（MCP 的名字只在运行时存在）
   ▼
请求                                  getFilteredToolDefinitions() -> `tools` 数组
   │                                  以及**描述**它们的 [CAPABILITIES] 块
   ▼
模型调用它                            execute(...) 在回合线程；你的 run() 拿到原始 JSON
                                      参数，返回模型读到的文字
```

没有别的环节：没有插件注册表，也不从磁盘加载代码——`pytool/` 除外（那是一个 python 文件夹，不走这条路）。

## 2. 把你已经有的函数变成工具

你本来就有这个，而且它好用：

```cpp
std::string room_temperature() { return "21 C"; }
```

给它一个模型能调用的名字，再给它一句话说清**什么时候**用：

```cpp
projv::CustomTool tool;
tool.name        = "room_temperature";
tool.description = "报告这台机器所在房间的温度。当用户问冷暖、多少度时调用它。";
tool.run         = [](const std::string&) { return room_temperature(); };
cfg.customTools.push_back(tool);            // 在构造 Harness 之前
```

三件事，只有中间那件容易做错：

- `name` 是模型调用的名字——字母、数字、下划线，不带空格。
- `description` 是模型判断的依据。"返回温度"会让它去猜；"用户问冷暖时调用"才会被调用。
- `run` 收到的是 JSON 文本形式的参数，返回一个字符串——那个字符串就是模型读到的工具结果，所以照着
  "回答一个人"的方式去写。

需要参数的工具再加 `tool.parameters`（名字、类型、描述、是否必需），并在 `run` 里解析 JSON；
`example/03_tool.cpp` 就是那一版，可以直接跑。

两条不明显但重要的规矩：

- **`run` 拿到的是原始 JSON**，不是解析后的结构——你声明了什么就自己解析，其余忽略。返回什么模型就读什么，
  所以写成回答，不要写成日志。
- **`use()` 只允许空闲期**，这是故意的：回合线程不加锁地读那张表，中途加工具就是数据竞争。它会拒绝并
  说明原因，而不是把请求搞坏。

## 3. 工具消失的五个地方

| 现象 | 依次检查 |
|---|---|
| 模型根本看不到它 | **挡位**：`BuiltinTools::None/ReadOnly` 也会挡住你的自定义工具吗？（自定义工具总是注册；挡位管的是内建工具） |
| 注册了但不在请求里 | **白名单**：角色提示词里若有 `tools available:` 行，它没列出的全被排除；`Harness` 不设这一行，所以不过滤 |
| 在表里，地图里没有 | **能力清单**每回合从注册表重建——如果你是在某一回合进行中加的，它出现在**下一回合** |
| 模型调用它却得到 "Unknown tool" | **名字不一致**：schema 里的 `name` 和注册名必须完全相同（MCP 是 `mcp__<服务器>__<工具>`） |
| 能跑但写不进去 | **边界**：`ToolPaths` 拒绝了那个路径，结果以 `__WORKSPACE_VIOLATION__` 开头并列出可用根 |

对 squad worker 还有第六个：**A/B 路径** —— 调了 `setChildTools` 时 worker 的表在它自己的边界上重建，
**不继承**你的自定义工具；没调则转发调用方的表（见 [advanced/squad_engine](squad_engine.md) 第 3 节）。

## 4. 模型被告知什么，以及为什么这更重要

工具只有"模型知道什么时候该用它"才有用，所以两段文字比代码更关键：

- `description` —— 一句话说清它做什么、什么时候优先用它。"返回时间"这种描述会诱导模型去猜。
- 每个 `parameters[].description` —— 模型把它们当契约读；`required` 除了模型没人执行，所以用文字也说一遍。

`tests/sdk/tools_goal.cpp` 钉住"宿主工具能到达模型、结果能回来"；内建挡位由同一个文件和
`test_capabilities` 钉住。

## 5. 三条路对比

| 方式 | 住在哪 | 加它的成本 | worker 是否继承 |
|---|---|---|---|
| `CustomTool`（宿主） | 你的程序里 | 六行，不用重编 | 仅 B 路径 |
| `pytool/<名>/` | `projv_files/` 下一个文件夹（`tool.json` + `main.py`） | 不用重编、不用 C++ | 在 worker 边界重建（A 路径） |
| MCP 服务器 | `projv_files/mcp.json`，一个外部进程 | 不用重编，一条 JSON | 作为表项，规则相同 |

三条都汇到同一个注册表和同一套可见性规则——所以一张症状表就够用。
