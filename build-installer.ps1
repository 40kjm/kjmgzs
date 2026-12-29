$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$project = Join-Path $root 'kjmgzs\kjmgzs.vcxproj'
$payloadDir = Join-Path $root 'installer-assets\bootstrap\payload'
$bootstrapDir = Join-Path $root 'installer-assets\bootstrap'
$outputDir = Join-Path $root 'installer-output'
$installerPath = Join-Path $outputDir 'kjmgzs-Setup-x64.exe'
$portablePath = Join-Path $outputDir 'kjmgzs-portable-x64.zip'
$archivePath = Join-Path $bootstrapDir 'payload.zip'
$vsRoot = $env:KJMGZS_VSROOT
if (-not $vsRoot) {
	$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
	if (Test-Path $vswhere) {
		$vsRoot = (& $vswhere -latest -products * -property installationPath | Select-Object -First 1).Trim()
	}
}
if (-not $vsRoot) {
	throw 'Visual Studio was not found. Set KJMGZS_VSROOT to your VS installation directory.'
}
$msbuild = Join-Path $vsRoot 'MSBuild\Current\Bin\MSBuild.exe'
$vcvars = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars64.bat'
$sdkBinRoot = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'

if (-not (Test-Path $msbuild) -or -not (Test-Path $vcvars)) {
	throw 'Visual Studio MSBuild or vcvars64.bat was not found. Check KJMGZS_VSROOT.'
}

& $msbuild $project /t:Build /p:Configuration=Release /p:Platform=x64 /m /nologo
if ($LASTEXITCODE -ne 0) {
	throw "Release build failed with exit code $LASTEXITCODE."
}

$resourceCompiler = Get-ChildItem -LiteralPath $sdkBinRoot -Directory |
	Sort-Object Name -Descending |
	ForEach-Object { Join-Path $_.FullName 'x64\rc.exe' } |
	Where-Object { Test-Path $_ } |
	Select-Object -First 1
if (-not $resourceCompiler) {
	throw 'The Windows SDK resource compiler was not found.'
}

$appExe = Join-Path $root 'kjmgzs\x64\Release\kjmgzs.exe'
$appIcon = Join-Path $root 'kjmgzs\kjmgzs.ico'
$webViewLoader = Join-Path $root 'kjmgzs\webview2\x64\WebView2Loader.dll'
foreach ($requiredPath in @($appExe, $appIcon, $webViewLoader)) {
	if (-not (Test-Path $requiredPath)) {
		throw "Required packaging input is missing: $requiredPath"
	}
}

if (Test-Path $payloadDir) {
	Remove-Item -LiteralPath $payloadDir -Recurse -Force
}
New-Item -ItemType Directory -Path $payloadDir -Force | Out-Null
New-Item -ItemType Directory -Path $outputDir -Force | Out-Null
Copy-Item -LiteralPath $appExe, $webViewLoader -Destination $payloadDir -Force
Copy-Item -LiteralPath (Join-Path $bootstrapDir 'install.ps1'), (Join-Path $bootstrapDir 'uninstall.ps1') -Destination $payloadDir -Force
foreach ($optionalName in @('server.txt', 'windows.json')) {
	$optionalPath = Join-Path $root $optionalName
	if (Test-Path $optionalPath) {
		Copy-Item -LiteralPath $optionalPath -Destination $payloadDir -Force
	}
}
Copy-Item -LiteralPath $appIcon -Destination (Join-Path $bootstrapDir 'setup.ico') -Force

Push-Location $bootstrapDir
try {
	& $resourceCompiler /nologo /fo setup.res setup.rc
	$resourceCompileExit = $LASTEXITCODE
} finally {
	Pop-Location
}
if ($resourceCompileExit -ne 0) {
	throw "Installer icon resource compilation failed with exit code $LASTEXITCODE."
}

$stubPath = Join-Path $outputDir 'kjmgzs-Setup-x64.stub.exe'
$objectPath = Join-Path $outputDir 'setup_stub.obj'
$compileCommand = 'call "{0}" >nul && cd /d "{1}" && cl.exe /nologo /utf-8 /std:c++17 /EHsc /O2 /MT /DUNICODE /D_UNICODE setup_stub.cpp setup.res /Fo"{3}" /link /SUBSYSTEM:WINDOWS user32.lib /OUT:"{2}"' -f $vcvars, $bootstrapDir, $stubPath, $objectPath
& $env:ComSpec /c $compileCommand
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $stubPath)) {
	throw "Installer launcher compilation failed with exit code $LASTEXITCODE."
}

if (Test-Path $archivePath) {
	Remove-Item -LiteralPath $archivePath -Force
}
Compress-Archive -Path (Join-Path $payloadDir '*') -DestinationPath $archivePath -CompressionLevel Optimal
if (-not (Test-Path $archivePath)) {
	throw 'Failed to create installer payload archive.'
}

Copy-Item -LiteralPath $stubPath -Destination $installerPath -Force
$outputStream = $null
$payloadStream = $null
try {
	$outputStream = [System.IO.File]::Open($installerPath, [System.IO.FileMode]::Append, [System.IO.FileAccess]::Write, [System.IO.FileShare]::None)
	$payloadStream = [System.IO.File]::OpenRead($archivePath)
	$payloadLength = [UInt64]$payloadStream.Length
	$payloadStream.CopyTo($outputStream)
	$footerMagic = [System.Text.Encoding]::ASCII.GetBytes('KJMGZSPK')
	$outputStream.Write($footerMagic, 0, $footerMagic.Length)
	$lengthBytes = [BitConverter]::GetBytes($payloadLength)
	$outputStream.Write($lengthBytes, 0, $lengthBytes.Length)
} finally {
	if ($null -ne $payloadStream) { $payloadStream.Dispose() }
	if ($null -ne $outputStream) { $outputStream.Dispose() }
}

$verifyDir = Join-Path $bootstrapDir 'verify-temp'
if (Test-Path $verifyDir) {
	Remove-Item -LiteralPath $verifyDir -Recurse -Force
}
New-Item -ItemType Directory -Path $verifyDir -Force | Out-Null
$installerStream = $null
$verifiedArchiveStream = $null
try {
	$installerStream = [System.IO.File]::OpenRead($installerPath)
	if ($installerStream.Length -lt 16) { throw 'Installer is truncated.' }
	$installerStream.Seek(-16, [System.IO.SeekOrigin]::End) | Out-Null
	$magicBytes = New-Object byte[] 8
	if ($installerStream.Read($magicBytes, 0, 8) -ne 8) { throw 'Installer footer is truncated.' }
	$lengthBytes = New-Object byte[] 8
	if ($installerStream.Read($lengthBytes, 0, 8) -ne 8) { throw 'Installer footer is truncated.' }
	$embeddedLength = [BitConverter]::ToUInt64($lengthBytes, 0)
	if ([System.Text.Encoding]::ASCII.GetString($magicBytes) -ne 'KJMGZSPK' -or $embeddedLength -gt ($installerStream.Length - 16)) {
		throw 'Installer payload footer validation failed.'
	}
	$installerStream.Seek(-16 - [long]$embeddedLength, [System.IO.SeekOrigin]::End) | Out-Null
	$verifiedArchivePath = Join-Path $verifyDir 'payload.zip'
	$verifiedArchiveStream = [System.IO.File]::Create($verifiedArchivePath)
	$remaining = [long]$embeddedLength
	$buffer = New-Object byte[] 65536
	while ($remaining -gt 0) {
		$count = $installerStream.Read($buffer, 0, [int][Math]::Min($buffer.Length, $remaining))
		if ($count -le 0) { throw 'Embedded installer payload is truncated.' }
		$verifiedArchiveStream.Write($buffer, 0, $count)
		$remaining -= $count
	}
} finally {
	if ($null -ne $verifiedArchiveStream) { $verifiedArchiveStream.Dispose() }
	if ($null -ne $installerStream) { $installerStream.Dispose() }
}

$extractedDir = Join-Path $verifyDir 'files'
Expand-Archive -LiteralPath (Join-Path $verifyDir 'payload.zip') -DestinationPath $extractedDir -Force
foreach ($requiredName in @('kjmgzs.exe', 'WebView2Loader.dll', 'install.ps1', 'uninstall.ps1')) {
	if (-not (Test-Path (Join-Path $extractedDir $requiredName))) {
		throw "Installer payload is missing $requiredName."
	}
}
Add-Type -AssemblyName System.Drawing
$setupIcon = [System.Drawing.Icon]::ExtractAssociatedIcon($installerPath)
if ($null -eq $setupIcon -or $setupIcon.Size.Width -ne 32) {
	throw 'The application icon is missing from the installer.'
}

$portableItems = @($appExe, $webViewLoader)
foreach ($optionalName in @('server.txt', 'windows.json')) {
	$optionalPath = Join-Path $root $optionalName
	if (Test-Path $optionalPath) {
		$portableItems += $optionalPath
	}
}
Compress-Archive -Path $portableItems -DestinationPath $portablePath -CompressionLevel Optimal -Force
Remove-Item -LiteralPath $verifyDir -Recurse -Force
Remove-Item -LiteralPath $archivePath -Force
Remove-Item -LiteralPath $payloadDir -Recurse -Force
Remove-Item -LiteralPath $stubPath, $objectPath, (Join-Path $bootstrapDir 'setup.res') -Force -ErrorAction SilentlyContinue

Get-Item $installerPath, $portablePath | Select-Object FullName, Length, LastWriteTime
