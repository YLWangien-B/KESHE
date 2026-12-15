# 控制台多进程回归。每次仅在 build 下新建的独立样本目录中运行。
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
function Start-HospitalClient([string] $folder) {
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = Join-Path $root 'build\hospital.exe'
    $info.Arguments = "--shared $folder"
    $info.WorkingDirectory = $root
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardInput = $true
    $info.RedirectStandardOutput = $true
    $info.StandardOutputEncoding = [Text.Encoding]::UTF8
    $process = [Diagnostics.Process]::Start($info)
    return @{ proc = $process; output = $process.StandardOutput.ReadToEndAsync() }
}
function Read-HospitalResult($client, [int] $expected = 0) {
    $p = $client.proc
    $p.StandardInput.Close()
    if (!$p.WaitForExit(15000)) { $p.Kill(); throw 'Client timed out' }
    $result = $client.output.Result
    if ($p.ExitCode -ne $expected) { throw "Unexpected exit code $($p.ExitCode) $result" }
    $p.Dispose()
    return $result
}
function New-HospitalFixture {
    $dir = & (Join-Path $root 'tools\run_demo.bat') prepare
    if ($LASTEXITCODE -ne 0 -or $dir -notmatch '^build\\demo-\d+-\d+$') { throw "Fixture failed $dir" }
    return $dir
}
$folder = New-HospitalFixture
$schedule = Join-Path $root "$folder\schedules.txt"
[IO.File]::WriteAllText($schedule, [IO.File]::ReadAllText($schedule).Replace('D1|0|0|15', 'D1|0|0|1'), [Text.UTF8Encoding]::new($false))
$a = Start-HospitalClient $folder
$b = Start-HospitalClient $folder
$a.proc.StandardInput.Write("3`nP1`nD1`n1 0`n`n0`n")
$b.proc.StandardInput.Write("3`nP2`nD1`n1 0`n`n0`n")
$both = (Read-HospitalResult $a) + (Read-HospitalResult $b)
if ([regex]::Matches($both, 'TK0001').Count -ne 1 -or $both -notmatch '号源已满' -or $both -match 'TK0002') { throw "Last slot race failed $both" }
$c = Start-HospitalClient $folder
$c.proc.StandardInput.Write("4`nP1`n`n`n4`nP2`n`n`n0`n")
$reopened = Read-HospitalResult $c
if ([regex]::Matches($reopened, 'TK0001').Count -ne 1 -or $reopened -notmatch '已预约') { throw "Reopen failed $reopened" }
Write-Output '[PASS] Two processes, one slot, one persisted receipt'
$other = New-HospitalFixture
$bad = Join-Path $root "$other\state.bin"
[IO.File]::WriteAllText($bad, 'unknown-layout')
$client = Start-HospitalClient $other
[void](Read-HospitalResult $client 1)
if ([IO.File]::ReadAllText($bad) -ne 'unknown-layout') { throw 'Invalid state was overwritten' }
Write-Output '[PASS] Unknown state refused and left unchanged'
