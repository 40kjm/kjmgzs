$ErrorActionPreference = 'Stop'
$appName = '科技喵工作室'
$installDir = Join-Path $env:LOCALAPPDATA 'Programs\科技喵工作室'
$legacyInstallDir = Join-Path $env:LOCALAPPDATA 'Programs\kjmgzs'
$sourceDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$startMenuDir = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\科技喵工作室'
$legacyStartMenuDir = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\kjmgzs'
$desktopDir = [Environment]::GetFolderPath('Desktop')
$uninstallKeyPath = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\kjmgzs'
$existingInstall = (Test-Path (Join-Path $installDir 'kjmgzs.exe')) -or (Test-Path $uninstallKeyPath)

if ($existingInstall) {
    Add-Type -AssemblyName System.Windows.Forms
    $choice = [System.Windows.Forms.MessageBox]::Show(
        '科技喵工作室 已安装，是否替换为当前版本？',
        '科技喵工作室 安装程序',
        [System.Windows.Forms.MessageBoxButtons]::YesNo,
        [System.Windows.Forms.MessageBoxIcon]::Question)
    if ($choice -ne [System.Windows.Forms.DialogResult]::Yes) {
        exit 0
    }

    $runningProcesses = @(Get-Process -Name 'kjmgzs' -ErrorAction SilentlyContinue)
    foreach ($process in $runningProcesses) {
        $null = $process.CloseMainWindow()
    }
    if ($runningProcesses.Count -gt 0) {
        $runningProcesses | Wait-Process -Timeout 5 -ErrorAction SilentlyContinue
        if (Get-Process -Name 'kjmgzs' -ErrorAction SilentlyContinue) {
            [void][System.Windows.Forms.MessageBox]::Show(
                '科技喵工作室 仍在运行，请关闭后重新安装。',
                '科技喵工作室 安装程序',
                [System.Windows.Forms.MessageBoxButtons]::OK,
                [System.Windows.Forms.MessageBoxIcon]::Warning)
            exit 1
        }
    }
}

New-Item -ItemType Directory -Path $installDir -Force | Out-Null
Get-ChildItem -LiteralPath $sourceDir -File | Where-Object { $_.Extension -in '.exe', '.dll' } | Copy-Item -Destination $installDir -Force
Copy-Item -LiteralPath (Join-Path $sourceDir 'uninstall.ps1') -Destination $installDir -Force
foreach ($optionalName in @('server.txt', 'windows.json')) {
    $optionalPath = Join-Path $sourceDir $optionalName
    if (Test-Path $optionalPath) {
        Copy-Item -LiteralPath $optionalPath -Destination $installDir -Force
    }
}

New-Item -ItemType Directory -Path $startMenuDir -Force | Out-Null
$wshShell = New-Object -ComObject WScript.Shell
$appShortcut = $wshShell.CreateShortcut((Join-Path $startMenuDir '科技喵工作室.lnk'))
$appShortcut.TargetPath = Join-Path $installDir 'kjmgzs.exe'
$appShortcut.WorkingDirectory = $installDir
$appShortcut.Save()

$uninstallShortcut = $wshShell.CreateShortcut((Join-Path $startMenuDir '卸载 科技喵工作室.lnk'))
$uninstallShortcut.TargetPath = Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe'
$uninstallShortcut.Arguments = '-NoProfile -ExecutionPolicy Bypass -File "' + (Join-Path $installDir 'uninstall.ps1') + '"'
$uninstallShortcut.Save()

$desktopShortcut = $wshShell.CreateShortcut((Join-Path $desktopDir '科技喵工作室.lnk'))
$desktopShortcut.TargetPath = Join-Path $installDir 'kjmgzs.exe'
$desktopShortcut.WorkingDirectory = $installDir
$desktopShortcut.Save()

New-Item -Path $uninstallKeyPath -Force | Out-Null
Set-ItemProperty -Path $uninstallKeyPath -Name 'DisplayName' -Value $appName
Set-ItemProperty -Path $uninstallKeyPath -Name 'DisplayVersion' -Value '1.3.1'
Set-ItemProperty -Path $uninstallKeyPath -Name 'Publisher' -Value $appName
Set-ItemProperty -Path $uninstallKeyPath -Name 'InstallLocation' -Value $installDir
Set-ItemProperty -Path $uninstallKeyPath -Name 'DisplayIcon' -Value (Join-Path $installDir 'kjmgzs.exe')
Set-ItemProperty -Path $uninstallKeyPath -Name 'UninstallString' -Value ('"' + (Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe') + '" -NoProfile -ExecutionPolicy Bypass -File "' + (Join-Path $installDir 'uninstall.ps1') + '"')
Set-ItemProperty -Path $uninstallKeyPath -Name 'NoModify' -Value 1 -Type DWord
Set-ItemProperty -Path $uninstallKeyPath -Name 'NoRepair' -Value 1 -Type DWord

# 清理旧版英文目录与快捷方式
if ($legacyInstallDir -ne $installDir -and (Test-Path -LiteralPath $legacyInstallDir)) {
    Remove-Item -LiteralPath $legacyInstallDir -Recurse -Force -ErrorAction SilentlyContinue
}
if (Test-Path -LiteralPath $legacyStartMenuDir) {
    Remove-Item -LiteralPath $legacyStartMenuDir -Recurse -Force -ErrorAction SilentlyContinue
}
Remove-Item -LiteralPath (Join-Path $desktopDir 'kjmgzs.lnk') -Force -ErrorAction SilentlyContinue

Start-Process -FilePath (Join-Path $installDir 'kjmgzs.exe')
