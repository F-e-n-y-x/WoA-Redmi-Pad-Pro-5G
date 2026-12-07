# Complete GPU verification suite (0.0.7.1): WDDM2 Render/Patch + TDR + IRQ + TM-C + Turnip WSI/GMEM + Zink OpenGL
param([string]$Root = 'C:\ProgramData\ruan', [string]$Tag = "gpu$(Get-Date -Format MMddHHmmss)")
$w = "$Root\wddm"; $t = "$Root\turnip"; $z = "$Root\zink"
$out = "$Root\status\gpu-full-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
function L($m) { $s = "$([Environment]::TickCount / 1000)s $m"; $s; Add-Content $out $s }

# 1. Core WDDM2 + gpucore step 5 + wddmtest2 + wddmtest (calls wddm-v07)
& "$w\wddm-v07.ps1" "" 5 $Tag noacpipost tool

# 2. TM-C: sample Task Manager 3D engine utilization during a 6 s wddmtest loop
if (Test-Path "$w\wddmtest.exe") {
  L '--- TM-C: wddmtest.exe loop 6 s + \GPU Engine(*)\Utilization Percentage'
  $lo = "$env:TEMP\wddmloop.out"
  $lp = Start-Process "$w\wddmtest.exe" -ArgumentList 'loop' -NoNewWindow -PassThru -RedirectStandardOutput $lo
  Start-Sleep 2
  $ctr = Get-Counter '\GPU Engine(*)\Utilization Percentage' -SampleInterval 1 -MaxSamples 3 -ErrorAction SilentlyContinue
  if ($ctr) {
    $ctr.CounterSamples | Where-Object { $_.CookedValue -gt 0 -or $_.InstanceName -match '0024|phys_0' } |
      ForEach-Object { L "  tm-c: $($_.Path) = $($_.CookedValue)" }
  }
  $null = $lp.WaitForExit(15000)
  (Get-Content $lo -ErrorAction SilentlyContinue) | ForEach-Object { L "  loop: $_" }
}

# 3. Register Turnip ICD in Khronos Vulkan registry & verify vulkaninfo
New-Item -Path 'HKLM:\SOFTWARE\Khronos\Vulkan\Drivers' -Force | Out-Null
New-ItemProperty -Path 'HKLM:\SOFTWARE\Khronos\Vulkan\Drivers' -Name "$t\freedreno_icd.aarch64.json" -PropertyType DWord -Value 0 -Force | Out-Null
$env:PATH = "$z;$t;$env:PATH"
if (Test-Path "$z\vulkaninfo.exe") {
  L '--- vulkaninfo.exe --summary'
  $vo = "$env:TEMP\vkinfo.out"; $ve = "$env:TEMP\vkinfo.err"
  $vp = Start-Process "$z\vulkaninfo.exe" -ArgumentList '--summary' -NoNewWindow -PassThru -RedirectStandardOutput $vo -RedirectStandardError $ve
  if (-not $vp.WaitForExit(30000)) { $vp.Kill() }
  (Get-Content $vo, $ve -ErrorAction SilentlyContinue) | ForEach-Object { L "  vki: $_" }
}

# 4. Turnip vktest baseline + GMEM/UBWC/LRZ
$env:TU_DEBUG = 'sysmem,noubwc,nolrz,startup'
& "$t\run-vktest.ps1" $t
$env:TU_DEBUG = 'startup'
L '--- vktest with GMEM + UBWC + LRZ enabled (TU_DEBUG=startup)'
& "$t\run-vktest.ps1" $t

# 5. Zink OpenGL (opengl32.dll -> libgallium_wgl.dll -> vulkan-1.dll -> vulkan_freedreno.dll)
if (Test-Path "$z\gltest.exe") {
  L '--- gltest.exe (Zink OpenGL)'
  $go = "$env:TEMP\gltest.out"; $ge = "$env:TEMP\gltest.err"
  $gp = Start-Process "$z\gltest.exe" -WorkingDirectory $z -NoNewWindow -PassThru -RedirectStandardOutput $go -RedirectStandardError $ge
  if (-not $gp.WaitForExit(60000)) { $gp.Kill() }
  (Get-Content $go, $ge -ErrorAction SilentlyContinue) | ForEach-Object { L "  gl: $_" }
  L "  gltest exit $($gp.ExitCode)"
}
