param(
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [switch]$SkipSelfTest,
    [switch]$CreateDesktopShortcut
)
$ErrorActionPreference = 'Stop'
$base = $PSScriptRoot
$proj = Join-Path $base 'launcher\DFO115USLauncher.csproj'
if (-not (Test-Path -LiteralPath $proj -PathType Leaf)) {
    throw "Launcher project not found: $proj"
}

Write-Host "[1/3] Building DFO 115US Launcher ($Configuration)..."
& dotnet build $proj -c $Configuration --nologo
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$outDir = Join-Path $base "launcher\bin\$Configuration\net8.0-windows\win-x64"
$exe = Join-Path $outDir '115US登录器.exe'
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
    throw "Expected output executable missing: $exe"
}

if (-not $SkipSelfTest) {
    Write-Host "[2/3] Running automated self-tests (--self-test)..."
    & $exe --self-test $base
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

Write-Host "[3/3] Creating workspace shortcut..."
$icon = Join-Path $outDir 'assets\DFO.ico'
$ws = New-Object -ComObject WScript.Shell
$lnk = $ws.CreateShortcut((Join-Path $base '地下城与勇士 115US 登录器.lnk'))
$lnk.TargetPath = $exe
$lnk.WorkingDirectory = $outDir
$lnk.IconLocation = "$icon,0"
$lnk.Description = 'DFO 115US 本地登录器（含 GM 工具与 MOD 模块）'
$lnk.Save()

if ($CreateDesktopShortcut) {
    $desk = [Environment]::GetFolderPath('Desktop')
    $dlnk = $ws.CreateShortcut((Join-Path $desk '地下城与勇士 115US 登录器.lnk'))
    $dlnk.TargetPath = $exe
    $dlnk.WorkingDirectory = $outDir
    $dlnk.IconLocation = "$icon,0"
    $dlnk.Description = 'DFO 115US 本地登录器（含 GM 工具与 MOD 模块）'
    $dlnk.Save()
    Write-Host "Desktop shortcut created: $(Join-Path $desk '地下城与勇士 115US 登录器.lnk')"
}

Write-Host "Launcher ready: $exe"
Write-Host "Shortcut ready: $(Join-Path $base '地下城与勇士 115US 登录器.lnk')"
