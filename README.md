# ImportAssistant

检索、选择性更新并新增导入 FBX 资产的 Unreal Engine 编辑器插件，支持 **AnimSequence、StaticMesh、SkeletalMesh**，减少一份源文件对应多个动画或模型时的漏更新。

- 当前版本：`0.3.0`（Beta），单个 `Editor` 模块。
- 已核查环境：Windows、UE 5.8.1 源码、`WGameEditor Win64 DebugGame`；未声明兼容所有 UE 版本。
- 文档修订：2026-11-20。
- 最近一次验证：2026-11-19（Asia/Shanghai），完整 Editor 目标及插件增量构建成功；最终普通与独立宿主各 **69 项自动化通过，0 失败**。
- 新增验证包含引擎自带真实 FBX 导入、自定义 Skeleton 名称、PhysicsAsset、纯动画复用骨架、保存重读和后续同源重导入；落盘仅限 Saved 测试目录。
- 新增窗口采用非阻塞模态方式，保持引擎任务推进；窗口导入中关闭保护和完成后释放已通过自动化。实际项目 FBX、Perforce 和完整鼠标交互仍待验收。

## 快速使用

1. 启动对应配置的项目编辑器，在 **FBX 工具 → 资产导入助手** 打开窗口。入口已从 Tools 移至独立的 FBX 顶级菜单，不指定相对其他菜单的顺序。
2. 设置一个或多个 `/Game/...` 或已挂载插件内容目录，勾选要检索的资产类型（默认三类全部启用），启用源路径或名称关键词匹配；需要时配置路径映射、资产存放模板。
3. 拖入 FBX，或点击“添加 FBX…”。等待资产发现、索引和后台匹配完成；结果按 FBX 分组发布，不在匹配尚未完成时执行。
4. 审阅实际命中依据、原来源、脏状态和版本时间。使用单条、分组或表头三态框选择；“选择明确同源项”提供较保守的选择方式。
5. 点击“更新所选…”。插件先加载本次所选资产进行准确预检，来源改绑、覆盖未保存修改或非主来源槽位内容更新时弹出风险确认；原生 Auto Reimport 风险有独立提示。
6. 可连续执行更新，更新仍不自动落盘。使用“签出所选…”明确签出；点击“保存待保存资产…”审阅累计待保存清单，再确认保存。失败/取消会锁定全部累计未保存内容，不通过插件保存。

## 独立工具启动

先关闭同项目普通编辑器，再双击 [LaunchImportAssistant.cmd](G:/Projects/Perforce/WGame/Client/Plugins/ImportAssistant/Scripts/LaunchImportAssistant.cmd)。启动器自动定位工程与关联引擎；无法解析时在 PowerShell 中指定：

```powershell
& 'G:\Projects\Perforce\WGame\Client\Plugins\ImportAssistant\Scripts\LaunchImportAssistant.ps1' -EngineDir 'G:\UESources\UnrealEngine' -Configuration DebugGame
```

支持 `-ProjectFile`、`-EngineDir`、`-Configuration DebugGame|Development`、`-DryRun`。独立模式仍启动 UE 5.8 进程，但只承载同一个助手界面，不依赖 PIE，不复刻第二套界面。配置、算法与编辑器内完全共用；资产名称按钮改为复制路径。

启动期间 CMD 显示当前阶段和已耗时；工具窗口就绪后自动关闭 CMD，助手继续运行。启动失败时保留错误及日志路径；从已有终端调用会返回原终端。

详细启动与保存边界见 [0.3 独立模式说明](G:/Projects/Perforce/WGame/Client/Plugins/ImportAssistant/Docs/ImportAssistant_V03_Standalone.md)。

## 新增导入

普通编辑器助手窗口与独立工具共用新增流程，不修改引擎。点击 FBX 分组右侧的 **新增…**，零匹配的分组也可操作。

1. 设置 `/Game/...` 或已挂载的可写内容目录，勾选 StaticMesh、SkeletalMesh、AnimSequence。
2. 左侧配置官方 **Interchange** 参数；单独导入动画必须选择 Skeleton。导入 SkeletalMesh 时，Skeleton 为 None 表示新建，也可选择已有骨架。
3. 点击 **生成资产清单**，右侧列出将创建的资产。逐项填写名称和子目录，包括新建 Skeleton、PhysicsAsset、材质等依赖；名称不含 `.uasset`。
4. 点击 **导入**。新增不覆盖已有资产或未保存包；源文件或产物变化时需要重新预览。完成后关闭新增窗口，结果标记为新增、未保存。
5. 点击 **保存待保存资产…** 审阅并保存。已有 Skeleton 等被导入修改的包一并跟踪。新文件不会自动执行 Perforce 标记新增或提交，保存后请在版本管理工具中管理。

导入前可取消；开始导入后需等待本文件完成，窗口显示活动进度，不支持强行中断。部分失败保留诊断并限制插件保存，不自动撤销内存修改。游戏正在 PIE 时禁止新增，请先停止 PIE。详见 [新增导入说明](G:/Projects/Perforce/WGame/Client/Plugins/ImportAssistant/Docs/ImportAssistant_NewImport.md)。

## 主要能力

- 按导入源路径、显式路径映射或名称关键词检索三类已有资产，支持同源一对多与多 FBX 冲突提示。
- 每个 FBX 独立分组，虚拟化列表、独立边框、官方类型配色、全局与组内三态选择。
- 插件列表、编辑器菜单、助手页签与独立工具标题栏使用统一图标；界面采用 SVG 适配显示缩放，普通编辑器的应用 Logo 不变。
- 仅实际命中路径、映射或关键词的资产进入匹配结果。无关的未知来源只在底部作范围诊断；关键词命中但缺来源槽位的候选留在对应 FBX 组并禁止更新。
- 齿轮菜单控制信息列显隐；**表头 Tooltip 解释字段，单元格 Tooltip 显示具体记录**。
- “是否脏数据”检查目标资产及直接关联依赖包的未保存修改，静态模型不要求 Skeleton；确认后允许覆盖，不再因已确认的脏状态跳过。
- “版本时间”展示**上次导入记录的源 FBX 修改时间（UTC）**，不是重导入操作或 uasset 保存时间。
- 三类名称模板分别生效，例如动画 `AN_Male_Run`、骨骼模型 `SK_Male`、静态模型 `SM_Props_Chair`；按“FBX＋类别”隔离范围，默认保留原目录补查。
- “自动重导入”列按活动目录、规则和真实来源关联评估，不仅检查 Monitor Content Directories 总开关。
- 设置和列显隐通过 UE Config 保存到插件 `Config/ImportAssistant.ini`；CSV 导出不受界面隐藏列影响。

## 使用前必须了解

> “更新所选”仅修改内存；保存和签出是独立的显式确认操作，但这不等于不会覆盖未保存编辑。对脏资产或直接关联依赖确认重导入后，原生导入器可能改变已有内容；不保证可以一次撤销，也不自动回滚已完成项目。

- 检索不批量加载资产；**执行前预检会加载全部本次所选资产并持有相关对象至批次结束**，大批次有内存和耗时成本，建议分批执行。
- 路径范围、模板限制和来源元数据决定检索完整性；“没有匹配”不等于全工程没有同源资产。
- 全局全选跳过多 FBX 来源冲突项；组内全选视为明确选择该组来源，会取消其他组同资产的互斥选择。
- 编辑器内的原生 Auto Reimport、自动保存及第三方工具仍是独立流程；独立模式通过专用 Saved 目录及进程级参数禁用自动重导入/自动保存，不改写普通编辑器配置。工程锁约束使用本插件的进程，不能阻止未加载插件的外部写入。
- 本轮“FBX 类型支持”指上述三类，**不是所有 FBX 派生对象通用导入**。不直接更新独立 Skeleton、材质、纹理或 PhysicsAsset；场景导入/自定义角色工厂、独立 LOD 工具、Commandlet 和直接修改 uasset 二进制不在本轮范围。
- 自动化通过不等于真实 FBX 数据保留或 UI 视觉验收通过。先在可恢复样本上验证动画附加数据以及模型材质槽、碰撞、LOD、蒙皮等；Legacy 骨骼来源槽位 0/1/2 表示完整内容/几何体/蒙皮，不是 LOD。无法确认的槽位不执行。

## 旧版本配置兼容

旧配置没有资产类型字段时默认三类启用；若要维持动画单类范围，请在“检索范围 → 资产类型”关闭静态和骨骼模型后刷新。旧类别枚举值及模板配置不重命名、不丢弃。CSV 在原 14 列末尾新增“资产类型”“来源槽位内容”，合计 16 列，解析报告的外部脚本应同步检查表头。

## 文档导航

| 文档 | 用途 |
| --- | --- |
| [0.3 独立模式与保存/签出](G:/Projects/Perforce/WGame/Client/Plugins/ImportAssistant/Docs/ImportAssistant_V03_Standalone.md) | 启动器、工程互斥、累计保存、签出和关闭边界 |
| [共用窗口使用与验证记录](G:/Projects/Perforce/WGame/Client/Plugins/ImportAssistant/Docs/ImportAssistant_V1_Usage.md) | 完整流程、信息列、选择/确认规则、常见问题、测试记录与限制 |
| [实现方案与技术边界](G:/Projects/Perforce/WGame/Client/Plugins/ImportAssistant/Docs/ImportAssistant_ImplementationPlan.md) | 原始调研、当前源码结构、线程/预检模型、验收计划与后续阶段 |
| [资产存放模板编写指南](G:/Projects/Perforce/WGame/Client/Plugins/ImportAssistant/Docs/ImportAssistant_StorageTemplates.md) | 按名称位置定义字段、替换目录变量、范围策略及填写示例 |

以上链接指向当前工作区绝对路径，其他机器使用时需替换根目录；配置中的本机 FBX 路径同样应在共享前检查。
