$ErrorActionPreference = 'Stop'
$installDir = Join-Path $env:LOCALAPPDATA 'Programs\kjmgzs'
$sourceDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$startMenuDir = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\kjmgzs'
$desktopDir = [Environment]::GetFolderPath('Desktop')
$uninstallKeyPath = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\kjmgzs'
$existingInstall = (Test-Path (Join-Path $installDir 'kjmgzs.exe')) -or (Test-Path $uninstallKeyPath)

if ($existingInstall) {
    Add-Type -AssemblyName System.Windows.Forms
    $choice = [System.Windows.Forms.MessageBox]::Show(
        'kjmgzs is already installed. Replace the existing installation with this version?',
        'kjmgzs Setup',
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
                'kjmgzs is still running. Close it and run setup again.',
                'kjmgzs Setup',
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
$appShortcut = $wshShell.CreateShortcut((Join-Path $startMenuDir 'kjmgzs.lnk'))
$appShortcut.TargetPath = Join-Path $installDir 'kjmgzs.exe'
$appShortcut.WorkingDirectory = $installDir
$appShortcut.Save()

$uninstallShortcut = $wshShell.CreateShortcut((Join-Path $startMenuDir 'Uninstall kjmgzs.lnk'))
$uninstallShortcut.TargetPath = Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe'
$uninstallShortcut.Arguments = '-NoProfile -ExecutionPolicy Bypass -File "' + (Join-Path $installDir 'uninstall.ps1') + '"'
$uninstallShortcut.Save()

$desktopShortcut = $wshShell.CreateShortcut((Join-Path $desktopDir 'kjmgzs.lnk'))
$desktopShortcut.TargetPath = Join-Path $installDir 'kjmgzs.exe'
$desktopShortcut.WorkingDirectory = $installDir
$desktopShortcut.Save()

New-Item -Path $uninstallKeyPath -Force | Out-Null
Set-ItemProperty -Path $uninstallKeyPath -Name 'DisplayName' -Value 'kjmgzs'
Set-ItemProperty -Path $uninstallKeyPath -Name 'DisplayVersion' -Value '1.1.0'
Set-ItemProperty -Path $uninstallKeyPath -Name 'Publisher' -Value 'kjmgzs Studio'
Set-ItemProperty -Path $uninstallKeyPath -Name 'InstallLocation' -Value $installDir
Set-ItemProperty -Path $uninstallKeyPath -Name 'DisplayIcon' -Value (Join-Path $installDir 'kjmgzs.exe')
Set-ItemProperty -Path $uninstallKeyPath -Name 'UninstallString' -Value ('"' + (Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe') + '" -NoProfile -ExecutionPolicy Bypass -File "' + (Join-Path $installDir 'uninstall.ps1') + '"')
Set-ItemProperty -Path $uninstallKeyPath -Name 'NoModify' -Value 1 -Type DWord
Set-ItemProperty -Path $uninstallKeyPath -Name 'NoRepair' -Value 1 -Type DWord

Start-Process -FilePath (Join-Path $installDir 'kjmgzs.exe')
