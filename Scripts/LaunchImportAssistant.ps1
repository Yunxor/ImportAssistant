[CmdletBinding()]
param(
    [string]$ProjectFile,
    [string]$EngineDir,
    [ValidateSet('DebugGame', 'Development')] [string]$Configuration = 'DebugGame',
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
$launchTimer = [Diagnostics.Stopwatch]::StartNew()
$launchLog = $null
$logReader = $null
try {
    Write-Host '[1/5] 检查工程…'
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
    Write-Host '[2/5] 检查引擎和插件…'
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
    Write-Host '[3/5] 检查工程占用…'
    # 先检查不受本插件锁保护的旧编辑器和其他后台 UE 进程；无法读取命令行时不猜测安全。
    foreach ($process in @(Get-CimInstance Win32_Process -Filter "Name LIKE 'UnrealEditor%.exe'")) {
        if (-not $process.CommandLine) { throw "无法确认 UE 进程 $($process.ProcessId) 所属工程，请先关闭。" }
        if ($process.CommandLine.Replace('\', '/').IndexOf($ProjectFile.Replace('\', '/'), [StringComparison]::OrdinalIgnoreCase) -ge 0) {
            throw "该工程已有 UE 进程 $($process.ProcessId)，请先正常退出。"
        }
    }
    $launchId = Get-Date -Format 'yyyyMMdd-HHmmss'
    $launchId += '-' + [Guid]::NewGuid().ToString('N')
    $launchLog = Join-Path $projectRoot "Saved_ImportAssistant\Logs\ImportAssistant-Launcher-$launchId.log"
    $arguments = @($ProjectFile, '-ImportAssistantStandalone', '-ImportAssistantIsolatedConfig', '-saveddirsuffix=ImportAssistant', "-abslog=$launchLog",
        '-NoSplash', '-NoSound', '-Mainframe.ShowRestoreAssetsPromptOnStartup=0', '-ini:EditorPerProjectUserSettings:/Script/UnrealEd.EditorLoadingSavingSettings:bMonitorContentDirectories=False',
        '-ini:EditorPerProjectUserSettings:/Script/UnrealEd.EditorLoadingSavingSettings:bAutoSaveEnable=False',
        '-ini:EditorPerProjectUserSettings:/Script/UnrealEd.EditorLoadingSavingSettings:LoadLevelAtStartup=None',
        '-ini:EditorPerProjectUserSettings:/Script/UnrealEd.EditorLoadingSavingSettings:RestoreOpenAssetTabsOnRestart=NeverRestore')
    if ($DryRun) {
        [pscustomobject]@{ Executable = $executable; Project = $ProjectFile; Configuration = $Configuration; Log = $launchLog; Arguments = ($arguments -join ' ') }
        return
    }
    Write-Host '[4/5] 准备独立配置…'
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
    New-Item -ItemType Directory -Path (Split-Path -Parent $launchLog) -Force | Out-Null
    $argumentLine = ($arguments | ForEach-Object { '"' + $_.Replace('"', '\"') + '"' }) -join ' '
    Write-Host '[5/5] 启动 UE，等待工具窗口…'
    Write-Host "启动日志：$launchLog"
    # 仅等待窗口就绪，启动器结束后可视工具进程继续运行。
    $process = Start-Process -FilePath $executable -ArgumentList $argumentLine -WorkingDirectory $projectRoot -WindowStyle Normal -PassThru
    $stage = '正在加载 UE 和工程模块'
    $logTail = ''
    $ready = $false
    $spinner = @('|', '/', '-', '\')
    $tick = 0
    while ($true) {
        if (-not $logReader -and (Test-Path -LiteralPath $launchLog -PathType Leaf)) {
            $stream = [IO.File]::Open($launchLog, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
            $logReader = [IO.StreamReader]::new($stream, [Text.Encoding]::UTF8)
        }
        if ($logReader) {
            # 每次只读取新增内容，保留短尾部以识别跨读取边界的日志标记。
            $text = $logTail + $logReader.ReadToEnd()
            if ($text.Contains('Fatal error:') -or $text.Contains('Engine exit requested')) { throw 'UE 在工具窗口就绪前发生错误或请求退出，请查看启动日志。' }
            if ($text.Contains('Engine is initialized.')) { $stage = '正在创建工具窗口' }
            if ($text.Contains('ImportAssistantStandalone Ready:')) { $ready = $true; $stage = '等待工具窗口显示' }
            $logTail = $text.Substring([Math]::Max(0, $text.Length - 256))
        }
        $process.Refresh()
        if ($process.HasExited) { throw "UE 在工具窗口就绪前退出，退出码：$($process.ExitCode)" }
        if ($ready -and $process.MainWindowHandle -ne [IntPtr]::Zero) { break }
        $elapsed = [int]$launchTimer.Elapsed.TotalSeconds
        Write-Progress -Id 1 -Activity '启动资产导入助手' -Status "$stage，已耗时 $elapsed 秒" -CurrentOperation $spinner[$tick % 4]
        if ($tick % 10 -eq 0) { Write-Host "  $stage，已耗时 $elapsed 秒…" }
        ++$tick
        $process.WaitForExit(1000) | Out-Null
    }
    Write-Progress -Id 1 -Activity '启动资产导入助手' -Completed
    Write-Host ('工具窗口已就绪，启动耗时 {0:N1} 秒。' -f $launchTimer.Elapsed.TotalSeconds)
    Write-Host '启动器即将关闭，资产导入助手继续运行。'
}
catch {
    Write-Progress -Id 1 -Activity '启动资产导入助手' -Completed
    if ($launchLog) { Write-Host "启动日志：$launchLog（若 UE 尚未开始写入，文件可能尚未生成）" }
    Write-Error $_ -ErrorAction Continue
    exit 1
}
finally {
    if ($logReader) { $logReader.Dispose() }
}
