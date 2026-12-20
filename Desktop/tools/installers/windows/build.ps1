[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $BuildDir,
    [Parameter(Mandatory)] [string] $OutputDir,
    [Parameter(Mandatory)] [string] $MakeNsis,
    [string] $AgentPath = (Join-Path $BuildDir 'open-agent.exe')
)

$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath $BuildDir).ProviderPath
$compiler = (Resolve-Path -LiteralPath $MakeNsis).ProviderPath
$agent = (Resolve-Path -LiteralPath $AgentPath).ProviderPath
$branding = Join-Path $PSScriptRoot '..\branding'
$versions = Join-Path $PSScriptRoot '..\..\..\VERSIONS'
$versionLine = Select-String -LiteralPath $versions -Pattern '^OPEN_DESKTOP_VERSION=(\d+\.\d+\.\d+)$'
if (-not $versionLine) { throw "Missing product version in $versions" }
$version = $versionLine.Matches[0].Groups[1].Value
$chromiumLine = Select-String -LiteralPath $versions -Pattern '^CHROMIUM_TAG=(\d+\.\d+\.\d+\.\d+)$'
if (-not $chromiumLine) { throw "Missing Chromium version in $versions" }
$chromiumVersion = $chromiumLine.Matches[0].Groups[1].Value

function Assert-X64([string] $path) {
    $reader = New-Object System.IO.BinaryReader([IO.File]::OpenRead($path))
    try {
        if ($reader.ReadUInt16() -ne 0x5A4D) { throw "Missing MZ header in $path" }
        $reader.BaseStream.Position = 0x3c
        $reader.BaseStream.Position = $reader.ReadUInt32()
        if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne 0x8664) {
            throw "Expected an x64 Windows binary at $path"
        }
    } finally {
        $reader.Dispose()
    }
}

'chrome.exe', 'chrome.dll', 'chrome_renderer.dll' | ForEach-Object { Assert-X64 (Join-Path $build $_) }
Assert-X64 $agent
$browser = Get-Item -LiteralPath (Join-Path $build 'chrome.exe')
if ($browser.VersionInfo.ProductVersion -ne $chromiumVersion) {
    throw "Expected Chromium $chromiumVersion, found $($browser.VersionInfo.ProductVersion) in $($browser.FullName)"
}

$files = @(
    'chrome.exe', 'chrome.dll', 'chrome_renderer.dll', 'chrome_elf.dll', 'open-agent.exe',
    'chrome_proxy.exe', 'chrome_pwa_launcher.exe', 'chrome_wer.dll', 'eventlog_provider.dll',
    'notification_helper.exe', 'd3dcompiler_47.dll', 'dxcompiler.dll', 'libEGL.dll', 'libGLESv2.dll',
    'vk_swiftshader.dll', 'vk_swiftshader_icd.json', 'vulkan-1.dll',
    'msvcp140.dll', 'msvcp140_atomic_wait.dll', 'vccorlib140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll',
    'chrome_100_percent.pak', 'chrome_200_percent.pak', 'resources.pak', 'headless_command_resources.pak',
    "$chromiumVersion.manifest", 'icudtl.dat', 'v8_context_snapshot.bin', 'snapshot_blob.bin', 'LICENSE',
    'MEIPreload\manifest.json', 'MEIPreload\preloaded_data.pb',
    'IwaKeyDistribution\manifest.json', 'IwaKeyDistribution\iwa-key-distribution.pb'
)

$localeRoot = Join-Path $build 'locales'
if (-not (Test-Path -LiteralPath (Join-Path $localeRoot 'en-US.pak') -PathType Leaf)) {
    throw "Missing en-US.pak in $localeRoot"
}
$files += Get-ChildItem -LiteralPath $localeRoot -File -Filter '*.pak' | ForEach-Object { "locales\$($_.Name)" }
foreach ($folder in 'hyphen-data', 'resources') {
    $root = Join-Path $build $folder
    $contents = @(Get-ChildItem -LiteralPath $root -File -Recurse)
    if (-not $contents.Count) { throw "No runtime files in $root" }
    $files += $contents | ForEach-Object { $_.FullName.Substring($build.Length + 1) }
}

$output = [IO.Path]::GetFullPath($OutputDir)
if ($output -eq $build -or $output.StartsWith("$build\", [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Choose a packaging directory outside the Chromium build.'
}
[void] [IO.Directory]::CreateDirectory($output)
$baseName = "Open-Desktop-$version-windows-x64-setup.exe"
$artifact = Join-Path $output $baseName
$checksum = "$artifact.sha256"
if ((Test-Path -LiteralPath $artifact) -or (Test-Path -LiteralPath $checksum)) {
    throw "Choose a new output directory. An artifact already exists at $artifact."
}

$stage = Join-Path $output ('.pack-' + [guid]::NewGuid().ToString('N'))
try {
    [void] [IO.Directory]::CreateDirectory($stage)
    # Relative include paths keep source paths out of the compiled uninstaller.
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'OpenDesktop.nsi') -Destination $stage
    foreach ($asset in 'OpenDesktop.ico', 'header.bmp', 'welcome.bmp') {
        Copy-Item -LiteralPath (Join-Path $branding "windows\$asset") -Destination $stage
    }
    $install = New-Object 'System.Collections.Generic.List[string]'
    $replace = New-Object 'System.Collections.Generic.List[string]'
    $remove = New-Object 'System.Collections.Generic.List[string]'
    $directories = New-Object 'System.Collections.Generic.HashSet[string]'
    foreach ($relative in ($files | Sort-Object -Unique)) {
        if ($relative -notmatch '^[A-Za-z0-9_. -]+(\\[A-Za-z0-9_. -]+)*$') {
            throw "Unexpected runtime path: $relative"
        }
        $destination = Join-Path $stage "Payload\$relative"
        [void] [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination))
        $source = Join-Path $build $relative
        if ($relative -eq 'open-agent.exe') { $source = $agent }
        if ($relative -eq 'LICENSE') { $source = Join-Path $build '..\..\LICENSE' }
        Copy-Item -LiteralPath $source -Destination $destination
        $directory = 'Browser'
        $parent = Split-Path $relative
        if ($parent) { $directory += "\$parent" }
        $install.Add(('SetOutPath "$Stage\new\{0}"' -f $directory))
        $install.Add('IfErrors rollback')
        $install.Add(('File "Payload\{0}"' -f $relative))
        $install.Add('IfErrors rollback')
        $replace.Add(('Push "Browser\{0}"' -f $relative))
        $replace.Add('Call ReplaceFile')
        $replace.Add('IfErrors rollback')
        $remove.Add(('Delete "$INSTDIR\Browser\{0}"' -f $relative))
        while ($directory) {
            [void] $directories.Add($directory)
            $directory = Split-Path $directory
        }
    }
    $remove.Add('IfErrors uninstall_failed')
    $prepare = foreach ($directory in ($directories | Sort-Object Length)) {
        '!insertmacro PrepareDirectory "{0}"' -f $directory
    }
    $check = foreach ($directory in ($directories | Sort-Object Length)) {
        '!insertmacro CheckDirectory "{0}" uninstall_failed' -f $directory
    }
    Set-Content -LiteralPath (Join-Path $stage 'CheckDirs.nsh') -Value $check -Encoding UTF8
    $emptyDirs = foreach ($directory in ($directories | Sort-Object Length -Descending)) {
        'RMDir "$INSTDIR\{0}"' -f $directory
    }
    $remove.Add('!include "RemoveEmptyDirs.nsh"')
    Set-Content -LiteralPath (Join-Path $stage 'RemoveEmptyDirs.nsh') -Value $emptyDirs -Encoding UTF8
    Set-Content -LiteralPath (Join-Path $stage 'ReplacePayload.nsh') -Value ($prepare + $replace) -Encoding UTF8
    $remove.Add('ClearErrors')
    Set-Content -LiteralPath (Join-Path $stage 'InstallPayload.nsh') -Value $install -Encoding UTF8
    Set-Content -LiteralPath (Join-Path $stage 'RemovePayload.nsh') -Value $remove -Encoding UTF8

    $payload = Join-Path $stage 'Payload'
    & python -B "$branding\brand-paks.py" --out-dir $build --stage $payload
    if ($LASTEXITCODE -ne 0) { throw "Pack branding exited $LASTEXITCODE" }
    & python -B "$PSScriptRoot\brand-browser.py" $payload $version
    if ($LASTEXITCODE -ne 0) { throw "Windows resource branding exited $LASTEXITCODE" }
    $bytes = (Get-ChildItem -LiteralPath $payload -File -Recurse | Measure-Object Length -Sum).Sum
    $sizeKiB = [Math]::Ceiling($bytes / 1024)

    Push-Location -LiteralPath $stage
    try {
        & $compiler '/V3' "/DVERSION=$version" "/DSIZE_KIB=$sizeKiB" "/DOUTPUT=$baseName" 'OpenDesktop.nsi'
        if ($LASTEXITCODE -ne 0) { throw "MakeNSIS exited $LASTEXITCODE" }
    } finally {
        Pop-Location
    }
    $stagedArtifact = Join-Path $stage $baseName
    $sha256 = [Security.Cryptography.SHA256]::Create()
    $stream = [IO.File]::OpenRead($stagedArtifact)
    try {
        $digest = [BitConverter]::ToString($sha256.ComputeHash($stream)).Replace('-', '').ToLowerInvariant()
    } finally {
        $stream.Dispose()
        $sha256.Dispose()
    }
    Set-Content -LiteralPath "$stagedArtifact.sha256" -Value "$digest  $baseName" -Encoding Ascii
    Move-Item -LiteralPath $stagedArtifact -Destination $artifact
    Move-Item -LiteralPath "$stagedArtifact.sha256" -Destination $checksum
    Write-Output "$artifact"
    Write-Output "$digest  $baseName"
} finally {
    if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
}
