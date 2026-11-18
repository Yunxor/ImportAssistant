# ImportAssistant 0.3：独立工具模式、手动保存与签出

- 修订：2026-11-19（Asia/Shanghai）
- 环境：Windows / UE 5.8.1 / WGameEditor Win64 DebugGame；首版不承诺 UE 5.6 兼容。
- 状态：0.3 完整 Editor 构建及 63 项回归已有记录；本次关闭生命周期修复的模块构建、独立宿主 64 项回归及无待保存内容的真实按钮关闭通过。真实 FBX、真实 Perforce、可视拖放和待保存退出交互仍需验收。

## 1. 两种宿主，一套界面和业务

编辑器内使用“FBX 工具 → 资产导入助手”。独立模式由 UE 的 `IEditorMainFrameProvider` 替换普通主界面，直接创建同一个 `SImportAssistantWindow`，不打开 Level Editor 主页签、不启动 PIE、不恢复项目启动地图或历史资产窗口。独立模式点击资产名称复制对象路径，不启动 Content Browser。

独立窗口仍然运行项目的 UE 进程和 Editor 模块，并非独立于引擎的 uasset 二进制编辑器。引擎/项目模块加载和资产发现仍有启动成本，其他项目插件的启动行为不由本插件全面接管；不保证低内存、零其他模块加载或极短冷启动。

设置、模板、列显隐、匹配、风险预检、更新队列和新增会话/保存/签出服务都共用，不维护第二份算法。`FUpdateBatchResult` 以结构字段表达成功、失败、取消、未执行、是否开始导入、涉及包与无法归属包，不解析中文结果文本。

## 2. 双击启动与参数

先正常关闭同项目的普通编辑器和后台 UE 任务。双击 [启动入口](G:/Projects/Perforce/WGame/Client/Plugins/ImportAssistant/Scripts/LaunchImportAssistant.cmd)，由 [PowerShell 启动器](G:/Projects/Perforce/WGame/Client/Plugins/ImportAssistant/Scripts/LaunchImportAssistant.ps1) 向上定位唯一 `.uproject` 并从工程引擎关联/注册表解析引擎。无法解析或有多个工程时明确报错，不猜路径。

```powershell
& 'G:\Projects\Perforce\WGame\Client\Plugins\ImportAssistant\Scripts\LaunchImportAssistant.ps1' -EngineDir 'G:\UESources\UnrealEngine' -Configuration DebugGame
```

- `-ProjectFile`：可显式选择安装了当前插件的工程；不允许借用另一个项目中的插件二进制。
- `-EngineDir`：包含 Engine 子目录的引擎根目录；必须为 UE 5.8。
- `-Configuration`：DebugGame（默认）或 Development；找不到对应编辑器/插件 DLL 时提示构建，不自动切配置、自动编译或下载。
- `-DryRun`：只做解析/只读进程检查并显示参数，不启动进程、不复制配置。

专用参数是 `-ImportAssistantStandalone -ImportAssistantIsolatedConfig -saveddirsuffix=ImportAssistant`，启动器还注入关闭自动重导入、自动保存、启动地图和资产恢复的进程级参数。不要追加 `-PIE`、`-immersive`；独立模式拒绝这两种参数。正常可视模式不要加 `-NullRHI`。

### 启动进度与控制台退出

CMD 中依次显示检查工程、检查引擎和插件、检查工程占用、准备独立配置及启动 UE 五个阶段。等待 UE 时显示动态提示和已耗时；这些阶段不代表整体耗时百分比。

每次启动使用 `Saved_ImportAssistant/Logs/ImportAssistant-Launcher-时间-唯一标识.log`，启动器增量读取本次日志。收到独立助手就绪标记且主窗口已出现后，脚本结束，双击打开的 CMD 自动关闭，助手继续运行；从已有终端调用只返回原终端。

启动失败或窗口就绪前进程退出时，CMD 保留错误和本次日志路径，按键后结束。长时间加载会持续显示耗时，不按固定时间误判成功，也不强制结束 UE。启动器结束后不再监控助手后续运行或退出错误；窗口就绪不表示资产发现和检索已经完成。

2026-11-19 已验证 Windows PowerShell 5.1 的中文编码、DryRun、从已有 CMD 返回、缺失工程的错误提示及退出码 1。真实启动时 CMD 约 20 秒后以退出码 0 结束，助手继续运行，随后由用户关闭；该时间仅为本机单次记录。脚本语法与 `git diff --check` 通过，本次未修改 C++。

### 配置隔离

专用进程使用工程 `Saved_ImportAssistant`，普通编辑器的 `Saved/Config/WindowsEditor` 仅作为启动时只读配置来源。自动保存/监控/恢复设置不会写回普通编辑器 ini；独立配置的 SourceControlSettings 首次从原配置复制，后续保留独立工具连接设置。不保存凭据到插件自定义配置。

插件自身 `Config/ImportAssistant.ini` 仍由两种窗口共用，配置编辑和列显隐照旧自动保存。资产不自动保存，与插件配置保存是不同概念。

### 工程访问互斥

普通编辑器持有 `Saved/ImportAssistant/Workspace.lock` 共享句柄，独立模式持有独占句柄，进程退出自动释放，不根据锁文件“是否存在”判断进程。启动器和独立宿主还只读枚举旧 UE 进程；读取不到命令行时拒绝启动，不强制结束进程。

这是合作式工程锁，不是操作系统对所有 uasset 的写保护。未加载新插件的旧工具、命令行写入器以及其他进程不受共享锁约束；使用独立工具时仍须关闭可能写工程的其他工具。命令行 Commandlet 并非本轮交付入口。

## 3. 更新与累计待保存

“更新所选”仍只改内存，未签出不阻止导入。允许连续更新多批；`FImportAssistantSession` 按包累计批次号和目标归属，并持有包及资产强引用。刷新、清空 FBX、切换勾选、关闭并重开普通编辑器页签不会清除共享会话的待保存内容。

成功导入后的目标、预检直接依赖及新建直接依赖可进入待保存清单。导入期间出现其他无法确认归属的脏包时只报告并阻止保存，不自动扩大为全工程 Save All。保存清单包含包名、磁盘文件、更新记录编号及版本管理/权限状态。

### 失败锁定

累计未保存期间，已开始导入的任一批次失败、取消或未完整执行，会锁定全部累计未保存内容。最后一项完成但批次仍收到停止请求，同样保守锁定。预检弹窗取消、或所有项目均未进入导入时，不新增失败锁。

后续成功、刷新、清空或重开页签不会解除锁。已成功落盘的历史批次不回滚。独立模式选择“丢弃后退出”并重启恢复；普通编辑器由用户确认恢复方式后重启，不自动重载、清脏或回退。编辑器原生 Save All/第三方保存并不受插件锁定控制，请勿绕过失败提示。

## 4. 手动 CheckOut

两种窗口都提供“签出所选…”和“版本管理…”。

1. 对当前选择执行共用预检，整理目标及直接依赖文件，先展示清单和状态。
2. 用户确认后，通过 UE Source Control Provider 签出；不提交、不同步、不回退、不解锁、不将文件强制变为可写。
3. 已签出或不需要签出的文件只显示就绪；Provider 未连接、他人锁定、状态未知、冲突或过期时报告具体错误。
4. 未启用 Provider 时允许写入本地可写文件；只读文件必须先正确连接并签出。需要签出的 Provider 即使磁盘文件恰好可写，仍要求签出。
5. 导入后新增依赖也可在“保存待保存资产…”清单内手动点击“签出清单文件”；签出结果逐文件显示，再重新审阅保存清单。

版本管理设置使用 UE 原生登录窗口；不实现第二套密码或 token 存储。真实团队 Provider 的连接/签出仍需指定可恢复测试文件验收，不对生产文件进行自动测试签出。

## 5. 手动“保存待保存资产…”

保存范围是**累计更新后仍未保存的资产及其关联依赖包**，不受当前勾选范围影响。按钮不因列表清空而失去待保存数据。

- 先完成相关资产编译，再检查失败锁、包归属、磁盘文件内容指纹、版本控制状态、只读状态和确认期间的包修订；任何预检不通过则零写入。
- 用户点击“确认保存”后重新预检，逐包调用原生 SavePackage，不调用会隐式签出的 SavePackages 或 Save All。关联包优先于目标，但不承诺跨文件原子性。
- 写入前还复核文件时间/大小、包修订及 Provider 状态；文件发生外部修改后不以新指纹覆盖原基线。
- 中途失败立即停止，明确列出已保存、失败和未保存包，保留未保存项供修复后重试，不重复写成功项。不会自动撤销已写入文件。
- 目标和归属依赖全部保存后更新行状态；部分保存明确显示仍有依赖未保存。CSV 保持 16 列，保存结果放在状态/结果列。

保存范围只含会话持有的包；编辑器内预先存在的脏修改若与更新目标/直接依赖同包，用户确认保存该包就会一起落盘。无法把一个包中旧编辑与新导入逐字段拆分，保存前必须审阅。

## 6. 关闭行为

- 更新、预检、签出、保存或确认弹窗期间不允许关闭独立主窗口。
- 正常待保存内容：保存后退出／丢弃后退出／取消；选择保存会再次展示完整包清单。
- 失败锁定：仅丢弃后退出／取消，不能借退出走原生 Save All 绕过。
- 普通编辑器仅关闭助手页签不保存、不丢弃、不关闭整个编辑器；共享会话保留到工程退出，原生退出行为不被替换。
- 导入队列仍由可见窗口 Tick 推进，最小化或隐藏时不承诺持续实时推进；单项 Legacy 导入可能阻塞 UI，停止需等单项返回。

### 2026-11-18 关闭崩溃修复

独立宿主此前把助手控件持有到模块卸载，控件析构时访问 `UEditorLoadingSavingSettings` 的默认对象晚于 UObject 清理，导致关闭后崩溃。现在通过 `SWindow::GetOnWindowClosedEvent()` 同时解除主窗口内容和宿主引用，并解绑窗口回调；仅重置宿主的 `Content` 不足以解除主窗口的引用。

模块通过 `FEditorDelegates::OnEditorPreExit` 提前释放独立宿主、普通页签内容和共享会话，覆盖引擎直接退出的路径；工程访问锁仍持有到模块卸载。控件原有的设置委托解绑、后台查询收尾及保存确认流程保留。

## 7. 验证及待验收

- 完整 WGameEditor Win64 DebugGame 构建通过，增量构建通过。
- 原 51 项＋新增 12 项共 **63 项**，最终普通宿主和独立宿主分别运行，均为 **63 Success、0 Fail**，两次进程退出码均为 0。
- 独立模式完整集合包含 `ImportAssistant.Standalone.HostState`，主窗口替换、无 Level Editor 页签/PIE、禁用自动保存/监控均通过；这是 NullRHI 运行时断言，不等同屏幕视觉验收。
- `RealSaveAndReload` 使用真实 SavePackage 将临时曲线写入 `Saved/ImportAssistantTests/RealSave`，释放对象、GC 后重新读取并核对值；不是模型/动画实际 FBX 保留验收。
- 其他保存/签出测试使用模拟工作区，不执行真实 Perforce 操作。磁盘冲突文件仅位于 Saved；锁测试也只创建 Saved 下的临时锁。
- 未修改生产资产、未签出、未删除测试文件，原插件配置保持不变。

2026-11-18 本次修复验证：

- `ImportAssistant` 模块构建成功，UBT `Result: Succeeded`，退出码 0；`git diff --check` 通过。
- 独立宿主完整集合 **64 Success、0 Fail**。新增 `ImportAssistant.Standalone.ContentLifetime` 验证关闭通知后控件释放、回调解绑、重复通知和宿主先销毁的引用释放。
- 普通宿主完整集合报告 **64 Success、0 Fail**；其中新生命周期用例按设计跳过，仅在独立宿主中实际执行，原 63 项正常执行。
- 用户在真实可视窗口点击右上角关闭，无待保存内容；进程退出码 0，日志记录“导入助手用户关闭”、对象系统正常关闭及 `LogExit: Exiting`，未新增崩溃报告。
- 独立宿主通过 `QUIT_EDITOR` 直接请求引擎退出，未先触发窗口关闭；进程退出码 0，对象系统及进程正常关闭，验证 `OnEditorPreExit` 提前释放路径。普通 `Quit` 命令在该宿主中未退出，不作为通过记录。
- 自动化测试结束使用 UE 强制退出，不能代替正常关闭验证；真实按钮关闭单独记录。

仍待人工验收：双击启动器与真实窗口拖放、签出/保存/丢弃/取消弹窗的鼠标交互、失败锁定退出、多显示器布局、真实 Perforce、三类实际 FBX 的 Legacy/Interchange 导入及落盘重开、材质/碰撞/LOD/蒙皮/Notify 等保留、大型工程内存与启动耗时。

日志：
- [完整 Editor 构建](G:/Projects/Perforce/WGame/Client/Saved/Logs/UBT-ImportAssistant-03-Complete.log)
- [63 项完整回归](G:/Projects/Perforce/WGame/Client/Saved/Logs/Automation-ImportAssistant-03-Complete.log)
- [独立宿主 63 项完整回归](G:/Projects/Perforce/WGame/Client/Saved/Logs/Automation-ImportAssistant-03-Standalone.log)
- [关闭修复模块构建](G:/Projects/Perforce/WGame/Client/Saved/Logs/UBT-ImportAssistant-CloseLifecycle.log)
- [关闭修复独立宿主回归](G:/Projects/Perforce/WGame/Client/Saved/Logs/Automation-ImportAssistant-CloseLifecycle-Standalone.log)
- [关闭修复普通宿主回归](G:/Projects/Perforce/WGame/Client/Saved/Logs/Automation-ImportAssistant-CloseLifecycle-Editor.log)
- [真实窗口关闭](G:/Projects/Perforce/WGame/Client/Saved/Logs/ImportAssistant-CloseLifecycle-Visible.log)
- [直接引擎退出](G:/Projects/Perforce/WGame/Client/Saved/Logs/ImportAssistant-CloseLifecycle-EngineExitVerified.log)

独立工具模式仍须先在可恢复样本上验证，再用于生产更新；任何真实资产保存由用户明确选择并确认。
