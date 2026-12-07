# run-vktest.ps1 [dir, default: this script's folder] [fill] - Turnip (vulkan_freedreno.dll) headless test on ruanwddm
# (research/gpu-turnip-build.md). Needs ruanwddm started with GpuMaxStep 5 (zap) in this boot, as for wddmtest2 (wddm-v07.ps1 flow).
# PowerShell 5.1, any user that can open the adapter. -> C:\ProgramData\ruan\status\vktest-<time>.txt
param([string]$Dir = $PSScriptRoot, [string]$Mode = '')
$d = 'C:\ProgramData\ruan'; New-Item -ItemType Directory -Force "$d\status" | Out-Null
$out = "$d\status\vktest-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
function L($m) { $s = "$([Environment]::TickCount / 1000)s $m"; $s; Add-Content $out $s }

# the files must be the built ones (SHA256SUMS from build.sh package)
Get-Content "$Dir\SHA256SUMS" | ForEach-Object {
  $h, $f = $_ -split '\s+', 2
  $a = (Get-FileHash "$Dir\$f" -Algorithm SHA256 -ErrorAction SilentlyContinue).Hash
  L "$f $(if ($a -and $a -eq $h.ToUpper()) { 'sha256 ok' } else { "SHA256 MISMATCH ($a)" })"
}

if (-not $env:TU_DEBUG) { $env:TU_DEBUG = 'sysmem,noubwc,nolrz,startup' }   # first runs: no GMEM, no UBWC, no LRZ
$env:TU_WDDM_TRACE = '1'                                                      # one line per GEM_SUBMIT (tu_knl_wddm.cc)
L "TU_DEBUG=$env:TU_DEBUG mode '$Mode'"

$o = "$env:TEMP\vktest.out"; $e = "$env:TEMP\vktest.err"
$p = Start-Process "$Dir\vktest.exe" -ArgumentList "`"$Dir\vulkan_freedreno.dll`" $Mode" -NoNewWindow -PassThru `
  -RedirectStandardOutput $o -RedirectStandardError $e
$null = $p.Handle
if (-not $p.WaitForExit(300 * 1000)) { $p.Kill(); $null = $p.WaitForExit(5000); L 'TIMEOUT after 300 s: vktest killed' }
(Get-Content $o, $e -ErrorAction SilentlyContinue) | ForEach-Object { L "  | $_" }
L "vktest exit $($p.ExitCode)"

# the KMD's view (msm escape counters, fence/ring state, post-mortem on a WAIT_FENCE timeout)
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey('SYSTEM\CurrentControlSet\Services\ruanwddm\Parameters')
if ($k) { @($k.GetValue('Status')) | Select-Object -Last 60 | ForEach-Object { L "  st: $_" } }
