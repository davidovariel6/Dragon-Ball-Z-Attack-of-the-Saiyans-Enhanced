# In-game updater: downloads release <Tag> of the project, puts the new source over the project folder (the old files are kept in update\previous\<old version>),
# builds the game again from the ROM that is already installed and starts it. Started by the game's update window (Help > Check for updates).
#   powershell -File installer\update.ps1 -Tag v0.3.1 -Dest <project folder> [-WaitProcess dbz]
param(
    [Parameter(Mandatory = $true)][string]$Tag,
    [string]$Dest = (Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)),
    [string]$WaitProcess = ''
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$Repo = 'mogelpeter/Dragon-Ball-Z-Attack-of-the-Saiyans-Enhanced'
$Dest = [IO.Path]::GetFullPath($Dest)
$Host.UI.RawUI.WindowTitle = "Updating to $Tag"
Add-Type -AssemblyName System.IO.Compression.FileSystem
# only these parts of the project are replaced; ROM, game folder, saves, settings and extracted data are never touched
$Parts = @('Install.bat', 'Install.sh', 'Update.bat', 'Update.sh', 'LICENSE', 'NOTICE', 'VERSION', 'README.md', 'Cargo.toml', 'Cargo.lock', '.gitattributes', 'installer', 'scripts', 'src', 'tools', 'docs', 'release')

function Fail([string]$msg) { Write-Host ''; Write-Host "UPDATE FAILED: $msg" -ForegroundColor Red; Write-Host 'Your old version is still in place (or in update\previous). Press Enter to close.'; [void][Console]::ReadLine(); exit 1 }

try {
    Write-Host "== Updating to $Tag"
    if ($WaitProcess) { Write-Host '   waiting for the game to close'; for ($i = 0; $i -lt 60 -and (Get-Process -Name $WaitProcess -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Milliseconds 500 } }
    $rom = Join-Path $Dest 'rom\game.nds'
    if (-not (Test-Path $rom)) { Fail "rom\game.nds is missing: run Install.bat once." }
    $oldVer = if (Test-Path (Join-Path $Dest 'VERSION')) { (Get-Content (Join-Path $Dest 'VERSION') -Raw).Trim() } else { 'unknown' }

    Write-Host '== Downloading'
    $ver = $Tag.TrimStart('v')
    $zip = Join-Path $env:TEMP "dbz-update-$ver.zip"
    $tmp = Join-Path $env:TEMP "dbz-update-$ver"
    if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
    $ok = $false
    foreach ($url in @("https://github.com/$Repo/releases/download/$Tag/release-$ver.zip", "https://github.com/$Repo/archive/refs/tags/$Tag.zip")) {
        try { Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing; $ok = $true; break } catch { Write-Host "   $url did not work" }
    }
    if (-not $ok) { Fail 'The download did not work (no internet?).' }
    [IO.Compression.ZipFile]::ExtractToDirectory($zip, $tmp)
    Remove-Item $zip -Force
    $src = $tmp
    if (-not (Test-Path (Join-Path $src 'VERSION'))) {                         # a GitHub tag archive has one folder around everything
        $inner = Get-ChildItem -LiteralPath $tmp -Directory | Select-Object -First 1
        if ($inner) { $src = $inner.FullName }
    }
    if (-not (Test-Path (Join-Path $src 'VERSION')) -or -not (Test-Path (Join-Path $src 'src\app\front.c'))) { Fail 'The download is not a release of this project.' }
    foreach ($bad in '*.exe', '*.dll', '*.nds') { if (Get-ChildItem -LiteralPath $src -Recurse -Filter $bad -ErrorAction SilentlyContinue) { Fail "The download contains $bad files: refused." } }

    Write-Host "== Keeping the old version in update\previous\$oldVer"
    $prev = Join-Path $Dest "update\previous\$oldVer"
    if (Test-Path $prev) { Remove-Item -Recurse -Force $prev }
    New-Item -ItemType Directory -Force -Path $prev | Out-Null
    foreach ($p in $Parts) { $s = Join-Path $Dest $p; if (Test-Path $s) { Copy-Item -LiteralPath $s -Destination $prev -Recurse -Force } }

    Write-Host '== Installing the new files'
    foreach ($p in $Parts) {
        $s = Join-Path $src $p; if (-not (Test-Path $s)) { continue }
        $d = Join-Path $Dest $p
        if ((Get-Item -LiteralPath $s).PSIsContainer) { if (Test-Path $d) { Remove-Item -Recurse -Force $d }; Copy-Item -LiteralPath $s -Destination $d -Recurse -Force }
        else { Copy-Item -LiteralPath $s -Destination $d -Force }
    }
    Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue

    Write-Host '== Building the new version from your ROM (a few minutes)'
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $Dest 'installer\prepare.ps1') -Rom $rom -Dest $Dest
    if ($LASTEXITCODE -ne 0) {
        Write-Host '   the build failed: putting the old version back'
        foreach ($p in $Parts) { $s = Join-Path $prev $p; if (Test-Path $s) { $d = Join-Path $Dest $p; if (Test-Path $d) { Remove-Item -Recurse -Force $d }; Copy-Item -LiteralPath $s -Destination $d -Recurse -Force } }
        Fail 'The new version could not be built.'
    }
    Write-Host "== Done: version $ver. Starting the game."
    Start-Process -FilePath (Join-Path $Dest 'game\dbz.exe') -WorkingDirectory (Join-Path $Dest 'game')
} catch { Fail $_.Exception.Message }
