# ruan-lite.ps1: our own "superlite" for the Windows 11 Pro ARM64 24H2 install (Ghost-Spectre-style, conservative).
# Runs as SYSTEM from ruan-setup.cmd "complete" (SetupComplete), AFTER admin/SSH/driver/app steps, before the first logon.
# Idempotent; every step is wrapped so a failure only logs and moves on. Log: C:\ProgramData\ruan\logs\ruan-lite.log
# Re-run later over SSH: powershell -NoProfile -ExecutionPolicy Bypass -File C:\ProgramData\ruan\ruan-lite.ps1
# Kept on purpose: Edge/WebView2, Defender, Store, App Installer, Photos, Notepad, Terminal, Calculator, Snipping Tool,
# BITS, WinRM/sshd/TermService, PnP, power services. Windows Update state is owned by ruan-setup.cmd (not touched here).
# ASCII only: Windows PowerShell 5.1 reads a BOM-less script as ANSI.

$ErrorActionPreference = 'Continue'
$LogDir = 'C:\ProgramData\ruan\logs'
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$Log = Join-Path $LogDir 'ruan-lite.log'
function Log($m) { $l = '{0} {1}' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $m; Add-Content -Path $Log -Value $l; Write-Output $l }
function Step($name, [scriptblock]$body) {
	Log "[$name] start"
	try { & $body; Log "[$name] done" } catch { Log "[$name] FAIL $($_.Exception.Message)" }
}
# reg.exe instead of the PS provider: works the same on loaded offline hives and never holds a handle open
function Dword($key, $name, $val) {
	$o = reg.exe add $key /v $name /t REG_DWORD /d $val /f 2>&1
	if ($LASTEXITCODE -ne 0) { Log "  reg FAIL $key\$name : $o" }
}

Log "==== ruan-lite start (user $(whoami), build $([Environment]::OSVersion.Version))"

# --- 1. Appx bloat: explicit remove-list (a keep-list would also hit frameworks, SecHealthUI, codecs) ---
$Remove = @(
	'Clipchamp.Clipchamp', 'MSTeams', 'MicrosoftTeams',                 # Clipchamp, Teams / Chat
	'Microsoft.Bing*',                                                  # News, Weather, Search, ...
	'Microsoft.Xbox*', 'Microsoft.GamingApp',                           # Xbox app + overlays/identity
	'Microsoft.GetHelp', 'Microsoft.WindowsFeedbackHub', 'Microsoft.MicrosoftSolitaireCollection',
	'Microsoft.Copilot', 'Microsoft.Windows.Ai.Copilot.Provider',
	'Microsoft.MicrosoftOfficeHub',                                     # "Microsoft 365 Copilot" app
	'MicrosoftWindows.Client.WebExperience',                            # Widgets
	'Microsoft.Todos', 'Microsoft.People', 'Microsoft.WindowsMaps', 'Microsoft.OutlookForWindows',
	'Microsoft.Windows.DevHome', 'Microsoft.PowerAutomateDesktop', 'MicrosoftCorporationII.QuickAssist',
	'Microsoft.549981C3F5F10',                                          # Cortana
	'MicrosoftCorporationII.MicrosoftFamily', 'Microsoft.OneDriveSync'
)
function Match($n) { foreach ($p in $Remove) { if ($n -like $p) { return $true } }; return $false }

Step 'appx-provisioned' {
	# at SetupComplete the user has no packages yet: removing the provisioned copy is what keeps them off the profile
	foreach ($p in Get-AppxProvisionedPackage -Online | Where-Object { Match $_.DisplayName }) {
		try { Remove-AppxProvisionedPackage -Online -PackageName $p.PackageName -ErrorAction Stop | Out-Null; Log "  removed provisioned $($p.DisplayName)" }
		catch { Log "  FAIL provisioned $($p.DisplayName): $($_.Exception.Message)" }
	}
}
Step 'appx-installed' {
	foreach ($p in Get-AppxPackage -AllUsers | Where-Object { Match $_.Name }) {
		try { Remove-AppxPackage -Package $p.PackageFullName -AllUsers -ErrorAction Stop; Log "  removed $($p.PackageFullName)" }
		catch { Log "  FAIL $($p.PackageFullName): $($_.Exception.Message)" }
	}
}

# --- 2. OneDrive (Win32 on 24H2: installed per user at first logon by the Default hive's Run value) ---
Step 'onedrive' {
	Dword 'HKLM\SOFTWARE\Policies\Microsoft\Windows\OneDrive' 'DisableFileSyncNGSC' 1
	foreach ($exe in "$env:SystemRoot\System32\OneDriveSetup.exe", "$env:SystemRoot\SysWOW64\OneDriveSetup.exe") {
		if (Test-Path $exe) { $p = Start-Process $exe '/uninstall' -PassThru -WindowStyle Hidden; if (-not $p.WaitForExit(120000)) { Log "  $exe /uninstall still running after 120 s" } else { Log "  $exe /uninstall rc=$($p.ExitCode)" } }
	}
	Get-ScheduledTask -TaskName 'OneDrive*' -ErrorAction SilentlyContinue | ForEach-Object { Unregister-ScheduledTask -TaskName $_.TaskName -TaskPath $_.TaskPath -Confirm:$false; Log "  task removed $($_.TaskName)" }
}

# --- 3. Machine policies (HKLM) ---
Step 'policies' {
	# Pro honours 1 (Required) at minimum: 0 (Security) only takes effect on Enterprise/Education/IoT
	Dword 'HKLM\SOFTWARE\Policies\Microsoft\Windows\DataCollection' 'AllowTelemetry' 0
	Dword 'HKLM\SOFTWARE\Policies\Microsoft\Windows\DataCollection' 'DoNotShowFeedbackNotifications' 1
	Dword 'HKLM\SOFTWARE\Policies\Microsoft\Windows\AdvertisingInfo' 'DisabledByGroupPolicy' 1
	Dword 'HKLM\SOFTWARE\Policies\Microsoft\Windows\CloudContent' 'DisableWindowsConsumerFeatures' 1   # Enterprise/Edu only; per-user values below cover Pro
	Dword 'HKLM\SOFTWARE\Policies\Microsoft\Windows\CloudContent' 'DisableSoftLanding' 1
	Dword 'HKLM\SOFTWARE\Policies\Microsoft\Windows\CloudContent' 'DisableCloudOptimizedContent' 1
	Dword 'HKLM\SOFTWARE\Policies\Microsoft\Windows\Explorer' 'HideRecommendedSection' 1
	Dword 'HKLM\SOFTWARE\Policies\Microsoft\Dsh' 'AllowNewsAndInterests' 0                           # Widgets
	Dword 'HKLM\SOFTWARE\Policies\Microsoft\Windows\WindowsCopilot' 'TurnOffWindowsCopilot' 1
	# DO = HTTP only, no peering. Not DoSvc Start=4: Store/winget downloads go through DO
	Dword 'HKLM\SOFTWARE\Policies\Microsoft\Windows\DeliveryOptimization' 'DODownloadMode' 0
}

# --- 4. Per-user tips/suggestions/Start: Default profile (ruan's profile is copied from it at first logon)
#        plus any real user hive already loaded (re-run over SSH) ---
function UserTweaks($root) {
	$cdm = "$root\Software\Microsoft\Windows\CurrentVersion\ContentDeliveryManager"
	foreach ($v in 'ContentDeliveryAllowed', 'SilentInstalledAppsEnabled', 'SystemPaneSuggestionsEnabled', 'SoftLandingEnabled',
		'OemPreInstalledAppsEnabled', 'PreInstalledAppsEnabled', 'PreInstalledAppsEverEnabled', 'SubscribedContentEnabled',
		'SubscribedContent-338387Enabled', 'SubscribedContent-338388Enabled', 'SubscribedContent-338389Enabled',
		'SubscribedContent-310093Enabled', 'SubscribedContent-353694Enabled', 'SubscribedContent-353696Enabled', 'SubscribedContent-353698Enabled') {
		Dword $cdm $v 0
	}
	$adv = "$root\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced"
	Dword $adv 'Start_IrisRecommendations' 0
	Dword $adv 'Start_AccountNotifications' 0
	Dword $adv 'TaskbarMn' 0                                   # Chat/Teams button
	Dword "$root\Software\Microsoft\Windows\CurrentVersion\AdvertisingInfo" 'Enabled' 0
	Dword "$root\Software\Microsoft\Windows\CurrentVersion\UserProfileEngagement" 'ScoobeSystemSettingEnabled' 0
	Dword "$root\Software\Policies\Microsoft\Windows\WindowsCopilot" 'TurnOffWindowsCopilot' 1
	reg.exe delete "$root\Software\Microsoft\Windows\CurrentVersion\Run" /v OneDriveSetup /f 2>&1 | Out-Null
	reg.exe delete "$root\Software\Microsoft\Windows\CurrentVersion\Run" /v OneDrive /f 2>&1 | Out-Null
}
Step 'default-user' {
	$hive = 'C:\Users\Default\NTUSER.DAT'
	$o = reg.exe load 'HKU\RuanDefault' $hive 2>&1
	if ($LASTEXITCODE -ne 0) { throw "reg load $hive : $o" }
	try { UserTweaks 'HKU\RuanDefault' }
	finally {
		[gc]::Collect(); Start-Sleep -Seconds 1
		$o = reg.exe unload 'HKU\RuanDefault' 2>&1; Log "  unload rc=$LASTEXITCODE $o"
	}
}
Step 'loaded-users' {
	foreach ($k in Get-ChildItem Registry::HKEY_USERS | Where-Object { $_.PSChildName -match '^S-1-5-21-[\d-]+$' }) { UserTweaks "HKU\$($k.PSChildName)"; Log "  $($k.PSChildName)" }
}

# --- 5. Services: only these four. Not touched: wuauserv/UsoSvc/WaaSMedicSvc (ruan-setup.cmd), TrustedInstaller (DISM/CU),
#        BITS, DoSvc, Store (InstallService), WinDefend, WinRM, sshd, TermService, PlugPlay, Power ---
Step 'services' {
	foreach ($s in @{ DiagTrack = 'Disabled'; dmwappushservice = 'Disabled'; SysMain = 'Disabled'; WSearch = 'Manual' }.GetEnumerator()) {
		$svc = Get-Service -Name $s.Key -ErrorAction SilentlyContinue
		if (-not $svc) { Log "  $($s.Key) not present"; continue }
		try { Stop-Service -Name $s.Key -Force -ErrorAction Stop } catch { Log "  stop $($s.Key): $($_.Exception.Message)" }
		Set-Service -Name $s.Key -StartupType $s.Value
		Log "  $($s.Key) -> $($s.Value) ($((Get-Service $s.Key).Status))"
	}
}

# --- 6. Compact OS (diag.cmd applies with dism /Compact, so normally already set) ---
Step 'compactos' {
	$q = (compact.exe /compactos:query) -join ' '
	if ($q -match 'is in the Compact state') { Log '  already Compact' }
	else { Log "  query: $q"; compact.exe /compactos:always | Select-Object -Last 3 | ForEach-Object { Log "  $_" } }
}

# --- 7. Component store cleanup, no /ResetBase (the 26100 CU can still be added later). Bounded: it holds the logon screen ---
Step 'component-cleanup' {
	$out = Join-Path $LogDir 'dism-cleanup.log'
	$p = Start-Process dism.exe '/Online /Cleanup-Image /StartComponentCleanup /NoRestart' -PassThru -RedirectStandardOutput $out
	if ($p.WaitForExit(1800000)) { Log "  dism rc=$($p.ExitCode) (output: $out)" }
	else { Log "  dism still running after 30 min: left running, logon continues (output: $out)" }
}

Log '==== ruan-lite end'
exit 0
