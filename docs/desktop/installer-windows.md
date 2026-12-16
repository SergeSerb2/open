# Windows x64 installer

Open Desktop Setup is a per-user NSIS installer for x64 Windows. It uses the native Chromium build at `E:\serge\open\chromium\src\out\Open`. The build supplies the browser, its WebUI resources and the adjacent `open-agent.exe`. The product version comes from [Desktop/VERSIONS](../../Desktop/VERSIONS).

## Build

Run on Windows with NSIS 3.12 and a current native x64 build. Build the WebUI from the same revision as the browser. Include the current `resources.pak` from that build. Setup packages a list of runtime files, the locale packs, and browser resources. It checks the architecture of the main executable, DLLs and CLI before packaging.

For source revision `074f9fb8`, apply the [Windows enumerator patch](../../Desktop/tools/installers/windows/chromium-160-media-enumerator.patch) to the staged Chromium source before compiling. Chromium 160 exposes `SHOW_SYM_LINKS` only on POSIX and Fuchsia. The Windows build uses its existing link check to skip these entries.

```powershell
.\Desktop\tools\installers\windows\build.ps1 `
  -BuildDir E:\serge\open\chromium\src\out\Open `
  -OutputDir E:\serge\open\installers\artifacts `
  -MakeNsis E:\tools\nsis-3.12\makensis.exe
```

The script writes `Open-Desktop-<version>-windows-x64-setup.exe` and its `.sha256` file. It refuses to replace an existing artifact. The NSIS setup program uses a 32-bit bootstrapper and checks for native x64 Windows. The browser and CLI are native x64.

The packaging script produces unsigned artifacts. Check the available Authenticode signing identity and distribution requirements before a release. This installer has no update service.

## Install and remove

Setup installs into `%LOCALAPPDATA%\Open Desktop\Application`. It adds an **Open Desktop** Start menu shortcut and a per-user Installed apps entry. Launch from the Start menu or the **Open Desktop** shortcut inside the installation folder. Both shortcuts set the profile path to `%LOCALAPPDATA%\Open Desktop\User Data`. Setup creates no default browser or file associations. The Chromium executable is an internal entry point. Any direct launch of `Browser\chrome.exe` needs an explicit `--user-data-dir` to select the Open Desktop profile.

Run `Browser\open-agent.exe --help` from the installation folder to use the CLI. Its isolated runs create and remove their own temporary profiles.

Use **Installed apps** or run `Uninstall.exe` in the installation folder. Uninstall removes the files and entries that Setup created. It keeps the Open Desktop profile and any extra files. Uninstall the existing copy before installing a new build in the same location.

## Verify on a build host

Run the same Setup executable with `/NOINTEGRATION` and a new disposable destination. This mode creates the installation shortcut and uninstaller. It keeps the test profile inside the destination and skips the Start menu and Installed apps entries.

```powershell
$destination = 'E:\serge\open\installers\disposable-check'
$setup = 'E:\serge\open\installers\artifacts\Open-Desktop-0.1.0-windows-x64-setup.exe'
Start-Process $setup -Wait -PassThru -ArgumentList "/S /NOINTEGRATION /D=$destination"
python Desktop\tests\e2e\agent_cli.py "$destination\Browser\open-agent.exe"
python Desktop\tests\e2e\runner.py --backend open --open-headless `
  --open-binary "$destination\Browser\chrome.exe" --suite p1 --scenario P1-15 `
  --with-negative --out-dir E:\serge\open\installers\welcome-check
Start-Process "$destination\Uninstall.exe" -Wait -PassThru -ArgumentList '/S'
```

Check both Setup and Uninstall exit codes. Check that Uninstall removed the browser and CLI. Remove the disposable profile and destination after the check.
