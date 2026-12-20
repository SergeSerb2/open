# Windows x64 installer

Open Desktop Setup installs the browser and the local CLI for the current Windows user. The NSIS bootstrapper is 32-bit and requires native x64 Windows. The browser and CLI are x64.

## Build on Windows

Use NSIS 3.12, Python 3.11 with `pefile` (verified with 2024.8.26) and the complete native Chromium output. Build the browser and WebUI together. Keep the generated headers, `.pak.info` maps, English locale and matching Chromium `tools/grit` in place. The product and engine versions come from [Desktop/VERSIONS](../../Desktop/VERSIONS).

```powershell
.\Desktop\tools\installers\windows\build.ps1 `
  -BuildDir E:\serge\open\chromium\src\out\Open `
  -AgentPath E:\serge\open\installers\inputs\open-agent.exe `
  -OutputDir E:\serge\open\installers\artifacts `
  -MakeNsis E:\tools\nsis-3.12\makensis.exe
```

Set `-AgentPath` to the current CLI. Omit it to package `open-agent.exe` from `-BuildDir`. Choose a new output directory outside the build. The script checks the architecture and engine version, copies the runtime files into staging, then applies the following changes.

- `brand-paks.py` uses the build's GRIT maps to brand the copied locale and resource packs.
- `brand-browser.py` updates the product metadata and eight icon sizes with the Windows resource API. Explorer reads the named `IDR_MAINFRAME` group in `chrome.exe`. The running browser loads group 101 from `chrome.dll` through Chromium's `chrome/browser/win/app_icon.cc` and `chrome/app/chrome_dll_resource.h`. The script checks every resource after writing and keeps the engine file version. It refuses signed inputs for these two files.
- NSIS uses the same `OpenDesktop.ico`, the 164 × 314 welcome image and the 150 × 57 header for Setup and Uninstall.

The output is `Open-Desktop-<version>-windows-x64-setup.exe` with a `.sha256` sidecar. The script refuses to replace either file. It produces unsigned builds and includes no update service. A signed release needs payload signing after branding, uninstaller signing during packaging and a signed final installer before calculating its checksum.

## Install, update and remove

Setup installs into `%LOCALAPPDATA%\Open Desktop\Application` and adds **Open Desktop** to Start and Installed apps. The finish page offers to launch the browser and an optional desktop shortcut. Setup leaves the default browser and file associations alone.

Launch from Start, the desktop shortcut or `Open Desktop.lnk` in the installation folder. These shortcuts use `%LOCALAPPDATA%\Open Desktop\User Data`. The internal `Browser\chrome.exe` needs an explicit `--user-data-dir` for direct launches. Run `Browser\open-agent.exe --help` for CLI usage. Isolated CLI runs create and remove temporary profiles.

To update or reinstall, close Open Desktop and the CLI, open the new Setup program and choose **Update**. Setup stages the new files on the same drive. It backs up each file it replaces and restores those files if a replacement fails. Leave room for another copy of the browser during the update. Your profile, extra files and existing shortcuts stay in place.

If you already removed the old app, choose **Install**. Setup can reuse a leftover Start shortcut that points to the expected browser and profile. If that shortcut points elsewhere, rename it in Start before installing. Setup also stops if it cannot identify an existing application folder or the registration belongs to another installation.

To remove the app, close the browser and CLI, then use **Installed apps** or `Uninstall.exe`. Uninstall keeps your profile and extra files.

## Verify without user integration

Use `/S /NOINTEGRATION` with a new disposable directory. Put `/D=` last, without quotes around the path. Setup creates the local shortcut and uninstaller and directs that shortcut to `User Data` inside the disposable directory. It skips Start, the desktop and Installed apps. Run these commands from the repository root.

```powershell
$destination = 'E:\serge\open\installers\disposable check'
$setup = 'E:\serge\open\installers\artifacts\Open-Desktop-0.1.0-windows-x64-setup.exe'
$options = "/S /NOINTEGRATION /D=$destination"
if ((Get-FileHash $setup).Hash -ne (Get-Content "$setup.sha256").Split(' ')[0]) { throw 'Checksum mismatch' }
Get-AuthenticodeSignature $setup
if ((Start-Process $setup -Wait -PassThru -ArgumentList $options).ExitCode) { throw 'Install failed' }
$browser = "$destination\Browser\chrome.exe"
New-Item -ItemType Directory "$destination\User Data"
Set-Content "$destination\User Data\preserve.txt" 'profile data'
# Hold a late payload file open to exercise rollback after earlier replacements.
function Get-InstallHashes {
    Get-ChildItem -LiteralPath $destination -Recurse -File | Sort-Object FullName |
        ForEach-Object { $_.FullName + ' ' + (Get-FileHash -LiteralPath $_.FullName).Hash }
}
$before = Get-InstallHashes
$held = [IO.File]::Open("$destination\Browser\resources.pak", 'Open', 'Read', 'Read')
try {
    if (!(Start-Process $setup -Wait -PassThru -ArgumentList $options).ExitCode) { throw 'Ignored locked file' }
} finally {
    $held.Dispose()
}
if (Compare-Object $before (Get-InstallHashes)) { throw 'Rollback changed files' }
if ((Start-Process $setup -Wait -PassThru -ArgumentList $options).ExitCode) { throw 'Update failed' }
if ((Get-Content "$destination\User Data\preserve.txt") -ne 'profile data') { throw 'Lost profile' }
python -B Desktop\tests\e2e\installed_brand.py --open-binary $browser
if ($LASTEXITCODE) { throw 'Browser identity failed' }
python -B Desktop\tests\e2e\agent_cli.py "$destination\Browser\open-agent.exe"
if ($LASTEXITCODE) { throw 'CLI failed' }
python -B Desktop\tests\e2e\runner.py --backend open --open-headless `
  --open-binary $browser --suite p1 --scenario P1-15 --with-negative `
  --out-dir E:\serge\open\installers\welcome-check
if ($LASTEXITCODE) { throw 'Welcome flow failed' }
if ((Start-Process "$destination\Uninstall.exe" -Wait -PassThru -ArgumentList '/S').ExitCode) { throw 'Uninstall failed' }
if ((Get-Content "$destination\User Data\preserve.txt") -ne 'profile data' -or
    @(Get-ChildItem -Force $destination).Count -ne 1) { throw 'Unexpected uninstall result' }
```

Check that P1-15 passed and its negative control failed at the expected step. Confirm the integration entries stayed unchanged. Remove the disposable profile and directory when finished.
