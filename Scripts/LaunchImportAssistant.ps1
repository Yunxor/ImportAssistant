[CmdletBinding()]
param(
    [string]$ProjectFile,
    [string]$EngineDir,
    [ValidateSet('DebugGame', 'Development')] [string]$Configuration = 'DebugGame',
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
try {
    if (-not $ProjectFile) {
        $directory = [IO.DirectoryInfo]$PSScriptRoot
        while ($directory) {
            $projects = @(Get-ChildItem -LiteralPath $directory.FullName -Filter '*.uproject' -File)
            if ($projects.Count -gt 1) { throw '存在多个工程，请使用 -ProjectFile 指定。' }
            if ($projects.Count -eq 1) { $ProjectFile = $projects[0].FullName; break }
            $directory = $directory.Parent
        }
    }
    if (-not $ProjectFile -or -not (Test-Path -LiteralPath $ProjectFile -PathType Leaf)) { throw '找不到工程，请指定 -ProjectFile。' }
    $ProjectFile = (Resolve-Path -LiteralPath $ProjectFile).Path
    $project = Get-Content -LiteralPath $ProjectFile -Raw | ConvertFrom-Json
    if (-not $EngineDir) {
        $association = [string]$project.EngineAssociation
        $custom = Get-ItemProperty -LiteralPath 'HKCU:\SOFTWARE\Epic Games\Unreal Engine\Builds' -ErrorAction SilentlyContinue
        if ($custom -and $custom.PSObject.Properties[$association]) { $EngineDir = $custom.PSObject.Properties[$association].Value }
        if (-not $EngineDir) {
            foreach ($key in @("HKLM:\SOFTWARE\EpicGames\Unreal Engine\$association", "HKLM:\SOFTWARE\WOW6432Node\EpicGames\Unreal Engine\$association")) {
                $installed = Get-ItemProperty -LiteralPath $key -ErrorAction SilentlyContinue
                if ($installed -and $installed.InstalledDirectory) { $EngineDir = $installed.InstalledDirectory; break }
            }
        }
        if (-not $EngineDir) { throw '无法解析工程引擎关联，请使用 -EngineDir 指定引擎根目录。' }
    }
    $EngineDir = (Resolve-Path -LiteralPath $EngineDir).Path
    $version = Get-Content -LiteralPath (Join-Path $EngineDir 'Engine\Build\Build.version') -Raw | ConvertFrom-Json
    if ($version.MajorVersion -ne 5 -or $version.MinorVersion -ne 8) { throw '独立工具首版仅支持 UE 5.8，请使用匹配的引擎及插件构建。' }
    $executableName = if ($Configuration -eq 'DebugGame') { 'UnrealEditor-Win64-DebugGame.exe' } else { 'UnrealEditor.exe' }
    $executable = Join-Path $EngineDir "Engine\Binaries\Win64\$executableName"
    $pluginRoot = Split-Path -Parent $PSScriptRoot
    $dllName = if ($Configuration -eq 'DebugGame') { 'UnrealEditor-ImportAssistant-Win64-DebugGame.dll' } else { 'UnrealEditor-ImportAssistant.dll' }
    foreach ($file in @($executable, (Join-Path $pluginRoot "Binaries\Win64\$dllName"))) {
        if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw "缺少 $Configuration 构建产物：$file。请先构建工程 Editor 目标，不自动切换配置或编译。" }
    }
    $projectRoot = Split-Path -Parent $ProjectFile
    $projectPlugins = [IO.Path]::GetFullPath((Join-Path $projectRoot 'Plugins')) + [IO.Path]::DirectorySeparatorChar
    if (-not $pluginRoot.StartsWith($projectPlugins, [StringComparison]::OrdinalIgnoreCase)) { throw '启动器必须位于目标工程的 Plugins 目录内，请使用目标工程安装的插件启动器。' }
    if (@($project.Plugins | Where-Object { $_.Name -eq 'ImportAssistant' -and $_.Enabled -eq $false }).Count) { throw '目标工程已禁用 ImportAssistant，请先启用并构建。' }
    # 先检查不受本插件锁保护的旧编辑器和其他后台 UE 进程；无法读取命令行时不猜测安全。
    foreach ($process in @(Get-CimInstance Win32_Process -Filter "Name LIKE 'UnrealEditor%.exe'")) {
        if (-not $process.CommandLine) { throw "无法确认 UE 进程 $($process.ProcessId) 所属工程，请先关闭。" }
        if ($process.CommandLine.Replace('\', '/').IndexOf($ProjectFile.Replace('\', '/'), [StringComparison]::OrdinalIgnoreCase) -ge 0) {
            throw "该工程已有 UE 进程 $($process.ProcessId)，请先正常退出。"
        }
    }
    $arguments = @($ProjectFile, '-ImportAssistantStandalone', '-ImportAssistantIsolatedConfig', '-saveddirsuffix=ImportAssistant',
        '-NoSplash', '-NoSound', '-Mainframe.ShowRestoreAssetsPromptOnStartup=0', '-ini:EditorPerProjectUserSettings:/Script/UnrealEd.EditorLoadingSavingSettings:bMonitorContentDirectories=False',
        '-ini:EditorPerProjectUserSettings:/Script/UnrealEd.EditorLoadingSavingSettings:bAutoSaveEnable=False',
        '-ini:EditorPerProjectUserSettings:/Script/UnrealEd.EditorLoadingSavingSettings:LoadLevelAtStartup=None',
        '-ini:EditorPerProjectUserSettings:/Script/UnrealEd.EditorLoadingSavingSettings:RestoreOpenAssetTabsOnRestart=NeverRestore')
    if ($DryRun) {
        [pscustomobject]@{ Executable = $executable; Project = $ProjectFile; Configuration = $Configuration; Arguments = ($arguments -join ' ') }
        return
    }
    # 独立 Saved 目录隔离自动恢复、窗口布局和编辑器设置，原用户 ini 只读复制，不写回。
    $sourceConfig = Join-Path $projectRoot 'Saved\Config\WindowsEditor'
    $isolatedConfig = Join-Path $projectRoot 'Saved_ImportAssistant\Config\WindowsEditor'
    New-Item -ItemType Directory -Path $isolatedConfig -Force | Out-Null
    foreach ($name in @('Editor.ini', 'EditorPerProjectUserSettings.ini', 'SourceControlSettings.ini', 'Input.ini')) {
        $source = Join-Path $sourceConfig $name
        $destination = Join-Path $isolatedConfig $name
        if ((Test-Path -LiteralPath $source -PathType Leaf) -and ($name -ne 'SourceControlSettings.ini' -or -not (Test-Path -LiteralPath $destination))) { Copy-Item -LiteralPath $source -Destination $destination -Force }
    }
    $lockDirectory = Join-Path $projectRoot 'Saved\ImportAssistant'
    New-Item -ItemType Directory -Path $lockDirectory -Force | Out-Null
    # 仅做启动预检，实际进程会持有同一文件锁至退出，竞争窗口由引擎内锁再次裁定。
    $probe = [IO.File]::Open((Join-Path $lockDirectory 'Workspace.lock'), [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
    $probe.Dispose()
    $argumentLine = ($arguments | ForEach-Object { '"' + $_.Replace('"', '\"') + '"' }) -join ' '
    # 这是用户主动启动的可视工具窗口，不是隐藏的后台辅助服务；等待进程以可靠获得退出码。
    $process = Start-Process -FilePath $executable -ArgumentList $argumentLine -WorkingDirectory $projectRoot -WindowStyle Normal -Wait -PassThru
    if ($process.ExitCode -ne 0) { throw "UE 工具进程退出码：$($process.ExitCode)" }
    Write-Output '独立导入助手已退出。资产保存与签出仅由工具内的明确操作执行。'
}
catch {
    Write-Error $_ -ErrorAction Continue
    exit 1
}
