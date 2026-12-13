# 深入：审批这条链

三个问题，三个地方。顺序读错，就会把一个策略问题当成"审批 bug"来查。

```
这条命令危险吗？         core/tool/delete_guard.cpp        Verdict{Allow, Ask, Deny}
这个会话要不要问？       Agent::policyNeedsApproval        模式 + 记住的命令
谁来回答？               Agent::awaitApproval              宿主回调，或者对话框
```

## 1. 危不危险

`delete_guard::evaluateCommandPolicy(command)` 给命令文本分类：红线（格式化设备、分区）是 `Deny`；
删除、覆盖、重定向到设备、`git commit/push` 是 `Ask`；其余 `Allow`。它是命令字符串上的纯函数，所以不用
开一个回合就能测（`test_delete_guard`），而且只有一个家：再写一个分类器，就是同一个问题的第二个答案。

## 2. 这个会话问不问

`Agent::policyNeedsApproval(verdict, command)`：`Deny` 从不"问"（直接拒绝，没有覆盖选项），`Allow` 从不
问，`Ask` 取决于模式和记住过什么：

| `approval_mode` | 遇到 `Ask` | 给不给"总是允许" |
|---|---|---|
| `strict` | 每次都问 | **不给** —— 什么都不记 |
| `balanced`（默认） | 破坏性的问；`build > log.txt` 这种功能性覆盖照跑 | 给 |
| `loose` | 照跑；只拦红线 | 给 |

`hasGrant(command)` 是**原文精确匹配** —— 不是前缀，也不是正则。所以"记住"就是"记住这一条命令"，这也是
这份清单可以长期存着的原因。

## 3. 谁来回答

`Agent::awaitApproval(call)` 在回合线程被调用，整个回合就停在这儿等：

1. **宿主先答。** 设了 `onApprovalAnswer`，它就返回 `Deny`/`Once`/`Always`；引擎**只在**
   `canAlways()` 成立（也就是不是 strict）时记下 `Always` 并调 `rememberGrant()`；`onApproval`（bool）
   是两态版本。宿主的回答不能放宽策略：它回答的是被问的那个问题。
2. **否则走对话框。** 引擎把 `pendingApproval_` 发布出去、阶段设成 `AwaitApproval`，然后等
   `approveTool(0|1|2)` 来唤醒那个 rendezvous（`approvalCv_`）。`approveTool(2)` 记下授权，并请运行时
   落盘（`onGrantPersist`）。
3. **取消优先。** 宿主还在纠结的时候用户按了 Esc，答案作废：`return granted && !cancelRequested_`。

拒绝不是异常：工具结果带着 `[error] blocked by policy: <原因>` 回来，整批丢掉 —— 模型看到一次干净的
拒绝，而不是执行了一半的批。

## 4. "总是允许"记在哪，谁写文件

引擎只在内存里存（`grants_`，由 `approvalMutex_` 保护）。它自己**从不**写文件：
`onGrantPersist(command)` 把这条记录交给所有者。在应用里那个所有者是壳（SDK 会话设了
`rememberGrantsIn` 就写一行到那个文件；留空就只在内存里 —— 库的默认行为就该是这样）。

`rememberGrant()` 自己会检查 `canAlways()`，所以宿主即使在 strict 模式下直接调它，也造不出记住的命令。

## 5. 想改哪一块

| 你想 | 改这里 | 钉住它的测试 |
|---|---|---|
| 加一种危险模式 | `delete_guard.cpp` | `test_delete_guard` |
| 换默认严格度 | `Agent`/`HarnessConfig` 的默认值，以及上面那张表 | `test_approval_policy` |
| 授权换一种方式持久化 | `onGrantPersist` 的所有者（壳 / 宿主） | `tests/sdk/approval_goal.cpp` |
| 更丰富的弹窗（是/否/总是/取消） | 前端的模态框；引擎那三种答案已经在了 | `approval_goal`、`test_approval_logic` |

两条值得点名的铁律：**模型永远不能给自己授权**；**授权绑定的是屏幕上显示的那条命令原文** —— 弹窗显示
的是 `commandOf(call)`，记下来的也是同一个字符串。哪天这两者变得不一致，这个功能就是漏洞，不是便利。
