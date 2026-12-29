$ErrorActionPreference = 'Stop'
$installDir = Join-Path $env:LOCALAPPDATA 'Programs\kjmgzs'
$startMenuDir = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\kjmgzs'
$desktopShortcut = Join-Path ([Environment]::GetFolderPath('Desktop')) 'kjmgzs.lnk'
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
            'kjmgzs is still running. Close it and run uninstall again.',
            'kjmgzs Uninstall',
            [System.Windows.Forms.MessageBoxButtons]::OK,
            [System.Windows.Forms.MessageBoxIcon]::Warning)
        exit 1
    }
}

Remove-Item -LiteralPath $startMenuDir -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $desktopShortcut -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $uninstallKeyPath -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $installDir -Recurse -Force
