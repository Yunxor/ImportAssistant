# FBX 新增导入

修订日期：2026-11-19。环境：UE 5.8.1，Windows，WGameEditor Win64 DebugGame。

## 功能与交互

每个已添加 FBX 都有独立的“新增…”按钮，不依赖检索是否命中已有资产。编辑器页签与独立宿主调用同一个新增窗口。

新增窗口包含：

- 源 FBX 路径。
- 保存目录文本框及 UE 内容目录选择器；默认采用当前源文件存放模板的第一个目标目录，否则使用首个检索目录或 `/Game`。
- StaticMesh、SkeletalMesh、AnimSequence 三个导入内容选项，可以组合。
- 官方 Interchange 通用资产管线参数面板，包括模型、动画、变换、材质纹理等设置。此处不是 Legacy FBX 导入参数面板。
- “生成资产清单”：解析源文件并运行官方管线的节点规划，不创建资产。清单列出所有将新增的资产，可以逐项编辑名称与相对保存目录。
- “导入”：复核名称、目录和源文件状态后异步创建资产，显示活动进度与最终报告。配置或预览时可取消；执行后等待当前文件完成再关闭。

纯动画必须选择现有 Skeleton。SkeletalMesh 可以复用 Skeleton，也可以保留 None 新建；新 Skeleton 的名称在产物清单中独立配置。一起导入的网格与动画保留官方依赖关系。多个 Mesh、动画或骨架各自占一行，不用单个名称替代全部产物。

## 新增与保存边界

- 不替换磁盘资产或同名的未保存包；清单内部也不允许重名。
- 显式名称在资产创建前设置，不通过导入后重命名，也不生成重定向器。
- 官方导入元数据随资产保留，后续可使用原有同源检索和重导入流程。
- 新增结果立即保留在当前 FBX 分组，不受现有资产检索目录和类型筛选影响。新建 Skeleton 等辅助产物可在导入报告和保存清单中查看。
- 成功导入只修改内存，由现有“保存待保存资产…”流程显式保存。被修改的已有 Skeleton 与选用的 PhysicsAsset 在执行前建立磁盘基线；新产物在完成后纳入会话。
- 失败且没有产生修改时不阻塞已有待保存内容；部分创建、修改后失败或无法归属的脏包会限制累计保存，要求重新打开工程或独立工具。
- 不自动签出、标记新增、提交。已有受控包使用现有手动签出；新文件保存后由用户在版本管理工具中标记新增。
- 新增配置、执行、保存与已有重导入流程互斥，新增窗口打开期间宿主不能关闭。正在 PIE 或其他 Interchange 导入时不能开始新增。
- 普通编辑器的原生自动保存、自动重导入和第三方工具仍可能独立工作；独立模式沿用既有隔离设置。

## 实现要点

`UImportAssistantImportPipeline` 继承官方 `UInterchangeGenericAssetsPipeline`。预览使用官方 Translator 与管线的副本生成 Factory Node 清单；实际导入重新规划并比对节点 UID 和类型，再应用已审阅名称、子目录。UID 和依赖关系保持不变。

参数面板使用 PropertyEditor 及 InterchangeEditorPipelines 已注册的属性定制；不包含引擎 Private Slate 头文件。执行使用 `UInterchangeManager::ImportAssetAsync`，关闭覆盖，不调用自动保存接口，也不修改全局 Interchange 开关。

新增窗口使用 Slate 非阻塞模态入口，保持引擎 Tick 推进异步任务；不在阻塞式模态循环内等待 Interchange。窗口关闭后解除参数控件和任务持有引用，宿主退出前也会释放子窗口内容。

管线及其参数会保存在新资产的 Interchange 导入数据中；重导入时跳过新增专用的碰撞检查与命名处理，使用引擎重导入逻辑。因此使用这些资产的工程需要保持本插件可用。

解析预览会显示读取提示，首次解析及官方管线中的对象加载仍可能占用主线程；同一窗口重复预览复用未变化的源场景。实际导入使用官方异步任务，但不承诺所有阶段无主线程耗时。

## 验证

自动化真实样本使用引擎 `FbxEditorAutomation/BlenderCube.fbx` 和 `AnimatedCharacter.fbx`。测试资产保留在 `Saved/ImportAssistantTests/NewImport/<GUID>`，独立模式使用对应 `Saved_ImportAssistant` 目录；不写入生产 Content，不调用真实版本管理，也不删除测试文件。

新增测试覆盖名称与重名、未保存包碰撞、节点依赖不变、预览内容变化、部分失败与未知依赖、两端参数控件构建与取消、StaticMesh、SkeletalMesh＋动画＋PhysicsAsset、纯动画复用 Skeleton、自定义名称、手动保存、后续同源重导入及磁盘重读。

2026-11-19 最终版本：完整 Editor 构建及插件增量构建成功，普通与独立宿主各 **69 项通过、0 失败、退出码 0**。真实导入用例在非阻塞模态窗口打开期间执行，同时验证执行中关闭保护、完成后关闭与引用释放。

- [普通宿主完整回归](G:/Projects/Perforce/WGame/Client/Saved/Logs/Automation-ImportAssistant-NewImport-All.log)
- [独立宿主完整回归](G:/Projects/Perforce/WGame/Client/Saved/Logs/Automation-ImportAssistant-NewImport-Standalone.log)
- [最终插件构建](G:/Projects/Perforce/WGame/Client/Saved/Logs/UBT-ImportAssistant.log)

真实 UI 鼠标交互验收尚未完成：独立窗口已启动并进入文件选择，随后用户按 Esc 停止电脑控制。控件自动化不等同视觉验收；实际项目 FBX、材质纹理组合和 Perforce 操作仍需项目样本验收。
