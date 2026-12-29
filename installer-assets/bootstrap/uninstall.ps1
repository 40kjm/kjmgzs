$ErrorActionPreference = 'Stop'
$installDir = Join-Path $env:LOCALAPPDATA 'Programs\科技喵工作室'
$legacyInstallDir = Join-Path $env:LOCALAPPDATA 'Programs\kjmgzs'
$startMenuDir = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\科技喵工作室'
$legacyStartMenuDir = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\kjmgzs'
$desktopDir = [Environment]::GetFolderPath('Desktop')
$uninstallKeyPath = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\kjmgzs'
$runningProcesses = @(Get-Process -Name 'kjmgzs' -ErrorAction SilentlyContinue)

foreach ($process in $runningProcesses) {
    $null = $process.CloseMainWindow()
}
if ($runningProcesses.Count -gt 0) {
    $runningProcesses | Wait-Process -Timeout 5 -ErrorAction SilentlyContinue
    if (Get-Process -Name 'kjmgzs' -ErrorAction SilentlyContinue) {
        Add-Type -AssemblyName System.Windows.Forms
        [void][System.Windows.Forms.MessageBox]::Show(
            '科技喵工作室 仍在运行，请关闭后重试卸载。',
            '科技喵工作室 卸载程序',
            [System.Windows.Forms.MessageBoxButtons]::OK,
            [System.Windows.Forms.MessageBoxIcon]::Warning)
        exit 1
    }
}

Remove-Item -LiteralPath $startMenuDir -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $legacyStartMenuDir -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath (Join-Path $desktopDir '科技喵工作室.lnk') -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath (Join-Path $desktopDir 'kjmgzs.lnk') -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $uninstallKeyPath -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $installDir -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $legacyInstallDir -Recurse -Force -ErrorAction SilentlyContinue
