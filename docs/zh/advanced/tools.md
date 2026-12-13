# 深入：宿主自己加的工具

这里被问得最多的两件事：**一张宿主自己填的工具表**，和**不重新编译就能送到模型手里**。两样都已经有了；
这页讲一个工具走的这一路，以及它可能消失的五个地方。

## 1. 路线，说细一点

```
你的函数                              projv::CustomTool{name, description, parameters, run}
   │                                 或者运行中 Harness::use(tool)（只能在空闲期）
   ▼
工具表                                ToolRegistry：名字 -> {ToolDefinition, 执行体}
   │                                 内建工具由 engine_tools.cpp 注册；你的自己注册
   ▼
边界                                  ToolPaths：哪些根能写，以及这个回合是不是只读
   │                                 （角色回合、派发出去的回合）
   ▼
可见性                                isToolAllowed(name)：角色提示词里的 `tools available:` 那一行，
   │                                 或者"自动工具"（MCP 的名字只在运行时才存在）
   ▼
请求                                  getFilteredToolDefinitions() -> `tools` 数组
   │                                 以及**描述**它们的 [CAPABILITIES] 块
   ▼
模型调用它                            execute(...) 在回合线程；你的 run() 拿到原始 JSON
                                      参数，返回模型读到的文字
```

中间没有别的环节：没有插件注册表，也不从磁盘加载代码 —— `pytool/` 除外（那是 python 文件夹，不走这条
路）。

## 2. 把你已经有的函数变成工具

你本来就有这个，而且它好用：

```cpp
std::string room_temperature() { return "21 C"; }
```

给它一个模型能调的名字，再加一句说清**什么时候**用：

```cpp
projv::CustomTool tool;
tool.name        = "room_temperature";
tool.description = "报告这台机器所在房间的温度。用户问冷暖、问多少度的时候调它。";
tool.run         = [](const std::string&) { return room_temperature(); };
cfg.customTools.push_back(tool);            // 在构造 Harness 之前
```

三件事，只有中间那件容易做错：

- `name` 是模型调用的名字 —— 字母、数字、下划线，不带空格。
- `description` 是模型判断的依据。"返回温度"会让它去猜；"用户问冷暖时调用"才会真的被调。
- `run` 收到的是 JSON 文本形式的参数，返回一个字符串 —— 那个字符串就是模型读到的结果，所以照"回答一个
  人"的方式写。

需要参数的工具，再加 `tool.parameters`（名字、类型、描述、是否必需），并在 `run` 里自己解析 JSON；
`example/03_tool.cpp` 就是那一版，可以直接跑。

两条不太明显但重要的规矩：

- **`run` 拿到的是原始 JSON**，不是解析好的结构 —— 你声明了什么就自己解析，其余忽略。返回什么模型就
  读什么，所以写成回答，不要写成日志。
- **`use()` 只允许在空闲期**，这是故意的：回合线程读那张表的时候不加锁，中途加工具就是数据竞争。它会
  拒绝并且说明原因，而不是把请求搞坏。

## 3. 工具会消失的五个地方

| 现象 | 依次查 |
|---|---|
| 模型根本看不到它 | **挡位**：`BuiltinTools::None`/`ReadOnly` 会不会也挡了你的自定义工具？（自定义工具总是注册；挡位管的是内建工具） |
| 注册了，但请求里没有 | **白名单**：角色提示词里如果有 `tools available:` 那一行，没列出来的全被排除；`Harness` 不设这一行，所以不过滤 |
| 在表里，地图里没有 | **能力清单**每回合从注册表重建 —— 如果你是在某个回合进行中加的，它要到**下一回合**才出现 |
| 模型调它，却回 "Unknown tool" | **名字对不上**：schema 里的 `name` 和注册的名字必须一模一样（MCP 是 `mcp__<服务器>__<工具>`） |
| 能跑，但写不进去 | **边界**：`ToolPaths` 拒了那个路径，返回文本以 `__WORKSPACE_VIOLATION__` 开头并列出可用的根 |

对 squad worker 还有第六个：**A/B 路径** —— 调了 `setChildTools` 的时候，worker 的表在它自己的边界上
重建，**不继承**你的自定义工具；没调就转发调用方的表（见 [advanced/squad_engine](squad_engine.md) 第 3 节）。

## 4. 模型被告知什么，为什么这更要紧

工具只有"模型知道什么时候该用"才有用，所以两段文字比代码更关键：

- `description` —— 一句话说清它做什么、什么时候优先用它。"返回时间"这种描述会诱导模型去猜。
- 每个 `parameters[].description` —— 模型把这些当契约读；`required` 除了模型没人执行，所以用文字也说一遍。

`tests/sdk/tools_goal.cpp` 钉住"宿主工具能到达模型、结果能回来"；内建挡位由同一个文件和
`test_capabilities` 钉住。

## 5. 三条路对比

| 方式 | 住在哪 | 加它要多少功夫 | worker 会不会继承 |
|---|---|---|---|
| `CustomTool`（宿主自带） | 你的程序里 | 六行，不用重编 | 只有 B 路径会 |
| `pytool/<名字>/` | `projv_files/` 下一个文件夹（`tool.json` + `main.py`） | 不用重编、不用 C++ | 在 worker 边界重建（A 路径） |
| MCP 服务器 | `projv_files/mcp.json`，一个外部进程 | 不用重编，加一条 JSON | 作为表项，规则一样 |

三条路最后都汇到同一个注册表、同一套可见性规则 —— 所以一张"症状表"就够用了。
