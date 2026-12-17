param(
    [ValidateSet('all', 'admin', 'doctor', 'patient')]
    [string]$Role = 'all'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build'
$current = Join-Path $build 'current-demo.txt'

function Test-DemoFolder([string]$Name) {
    if ($Name -notmatch '^demo-\d+-\d+$') { return $false }
    $folder = Join-Path $build $Name
    return Test-Path -LiteralPath (Join-Path $folder '.hospital-demo') -PathType Leaf
}

function New-DemoFolder {
    $relative = & (Join-Path $PSScriptRoot 'run_demo.bat') prepare-clock
    if ($LASTEXITCODE -ne 0) { throw 'Could not prepare the demo data.' }
    $name = Split-Path -Leaf $relative
    if (!(Test-DemoFolder $name)) { throw 'The demo data directory is invalid.' }
    return $name
}

# Serialize startup so independent launchers opened together choose the same data.
$sha = [System.Security.Cryptography.SHA256]::Create()
try {
    $hash = [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::Unicode.GetBytes($root.ToUpperInvariant())))
} finally {
    $sha.Dispose()
}
$mutex = [System.Threading.Mutex]::new($false, "Local\HospitalDemoLauncher-$hash")
$acquired = $false
try {
    try {
        $acquired = $mutex.WaitOne([TimeSpan]::FromMinutes(3))
    } catch [System.Threading.AbandonedMutexException] {
        $acquired = $true
    }
    if (!$acquired) { throw 'Another demo launcher is still starting. Please retry.' }

    $roles = if ($Role -eq 'all') { @('admin', 'doctor', 'patient', 'patient') } else { @($Role) }
    foreach ($app in ($roles | Select-Object -Unique)) {
        if (!(Test-Path -LiteralPath (Join-Path $build "$app.exe") -PathType Leaf)) {
            & (Join-Path $PSScriptRoot 'build_qt.bat')
            if ($LASTEXITCODE -ne 0) { throw 'Could not build the desktop applications.' }
            break
        }
    }

    $name = ''
    if ($Role -ne 'all' -and (Test-Path -LiteralPath $current -PathType Leaf)) {
        $name = ([string](Get-Content -LiteralPath $current -Raw)).Trim()
    }
    if ($Role -ne 'all' -and !(Test-DemoFolder $name) -and (Test-Path -LiteralPath $build)) {
        $latest = Get-ChildItem -LiteralPath $build -Filter 'demo-*' -Directory |
            Where-Object { (Test-DemoFolder $_.Name) -and (Test-Path -LiteralPath (Join-Path $_.FullName 'state.bin') -PathType Leaf) } |
            Sort-Object CreationTime -Descending | Select-Object -First 1
        if ($latest) { $name = $latest.Name }
    }
    if (!(Test-DemoFolder $name)) { $name = New-DemoFolder }
    Set-Content -LiteralPath $current -Value $name -Encoding Ascii

    $env:PATH = "D:\Qt\6.8.3\msvc2022_64\bin;$env:PATH"
    $dataset = Join-Path 'build' $name
    Write-Host "[demo] Shared directory: $dataset"
    foreach ($app in $roles) {
        Start-Process -FilePath (Join-Path $build "$app.exe") -WorkingDirectory $root -ArgumentList @('--shared', $dataset)
    }
} finally {
    if ($acquired) { $mutex.ReleaseMutex() }
    $mutex.Dispose()
}
