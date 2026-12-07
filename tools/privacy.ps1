# ruan: privacy / phone-home hardening (HKLM part runs as SYSTEM; HKCU part runs as the logged-in user). Idempotent. Log: C:\ProgramData\ruan\logs\privacy.log
param([switch]$User)
$log='C:\ProgramData\ruan\logs\privacy.log'
function L($m){ "$(Get-Date -f s) $m" | Add-Content $log }
function R($p,$n,$v,$t='DWord'){ try{ if(!(Test-Path $p)){New-Item -Path $p -Force|Out-Null}; New-ItemProperty -Path $p -Name $n -Value $v -PropertyType $t -Force|Out-Null } catch { L "ERR $p\$n $_" } }
if($User){
  L '[user] start'
  $c='HKCU:\Software\Microsoft\Windows\CurrentVersion'
  R "$c\AdvertisingInfo" Enabled 0
  R "$c\Privacy" TailoredExperiencesWithDiagnosticDataEnabled 0
  R "HKCU:\Software\Microsoft\Siuf\Rules" NumberOfSIUFInPeriod 0
  R "HKCU:\Software\Microsoft\InputPersonalization" RestrictImplicitInkCollection 1
  R "HKCU:\Software\Microsoft\InputPersonalization" RestrictImplicitTextCollection 1
  R "HKCU:\Software\Microsoft\InputPersonalization\TrainedDataStore" HarvestContacts 0
  R "HKCU:\Software\Microsoft\Personalization\Settings" AcceptedPrivacyPolicy 0
  R "HKCU:\Software\Microsoft\Speech_OneCore\Settings\OnlineSpeechPrivacy" HasAccepted 0
  R "$c\Search" BingSearchEnabled 0
  R "$c\Search" CortanaConsent 0
  R "$c\SearchSettings" IsDynamicSearchBoxEnabled 0
  R "$c\Explorer\Advanced" Start_TrackProgs 0
  R "$c\Explorer\Advanced" ShowSyncProviderNotifications 0
  foreach($n in 'SubscribedContent-338388Enabled','SubscribedContent-338389Enabled','SubscribedContent-338393Enabled','SubscribedContent-353694Enabled','SubscribedContent-353696Enabled','SubscribedContent-310093Enabled','SystemPaneSuggestionsEnabled','SilentInstalledAppsEnabled','SoftLandingEnabled','ContentDeliveryAllowed','OemPreInstalledAppsEnabled','PreInstalledAppsEnabled'){ R "$c\ContentDeliveryManager" $n 0 }
  R "$c\UserProfileEngagement" ScoobeSystemSettingEnabled 0
  R "HKCU:\Software\Policies\Microsoft\Windows\WindowsCopilot" TurnOffWindowsCopilot 1
  R "HKCU:\Software\Policies\Microsoft\Windows\WindowsAI" DisableAIDataAnalysis 1
  R "HKCU:\Software\Policies\Microsoft\Windows\Explorer" DisableSearchBoxSuggestions 1
  R "HKCU:\Software\Policies\Microsoft\Windows\CloudContent" DisableTailoredExperiencesWithDiagnosticData 1
  R "HKCU:\Software\Policies\Microsoft\Windows\CloudContent" DisableWindowsSpotlightFeatures 1
  L '[user] done'; return
}
L '[machine] start'
$p='HKLM:\SOFTWARE\Policies\Microsoft\Windows'
R "$p\DataCollection" AllowTelemetry 0
R "$p\DataCollection" MaxTelemetryAllowed 0
R "$p\DataCollection" DoNotShowFeedbackNotifications 1
R "$p\DataCollection" AllowDeviceNameInTelemetry 0
R "$p\DataCollection" DisableOneSettingsDownloads 1
R "$p\DataCollection" LimitDiagnosticLogCollection 1
R "$p\DataCollection" LimitDumpCollection 1
R 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Policies\DataCollection' AllowTelemetry 0
R "$p\System" EnableActivityFeed 0
R "$p\System" PublishUserActivities 0
R "$p\System" UploadUserActivities 0
R "$p\System" AllowClipboardHistory 0
R "$p\System" AllowCrossDeviceClipboard 0
R "$p\AdvertisingInfo" DisabledByGroupPolicy 1
R "$p\AppCompat" AITEnable 0
R "$p\AppCompat" DisableInventory 1
R "$p\AppCompat" DisableUAR 1
R "$p\AppCompat" DisablePCA 1
R 'HKLM:\SOFTWARE\Policies\Microsoft\SQMClient\Windows' CEIPEnable 0
R "$p\Windows Error Reporting" Disabled 1
R 'HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting' Disabled 1
R "$p\CloudContent" DisableWindowsConsumerFeatures 1
R "$p\CloudContent" DisableSoftLanding 1
R "$p\CloudContent" DisableCloudOptimizedContent 1
R "$p\Windows Search" AllowCortana 0
R "$p\Windows Search" DisableWebSearch 1
R "$p\Windows Search" ConnectedSearchUseWeb 0
R "$p\Windows Search" AllowCloudSearch 0
R "$p\WindowsCopilot" TurnOffWindowsCopilot 1
R "$p\WindowsAI" DisableAIDataAnalysis 1
R "$p\WindowsAI" AllowRecallEnablement 0
R "$p\LocationAndSensors" DisableLocation 1
R "$p\LocationAndSensors" DisableWindowsLocationProvider 1
R "$p\SettingSync" DisableSettingSync 2
R "$p\SettingSync" DisableSettingSyncUserOverride 1
R "$p\TabletPC" PreventHandwritingDataSharing 1
R "$p\HandwritingErrorReports" PreventHandwritingErrorReports 1
R "$p\AppPrivacy" LetAppsAccessLocation 2
R "$p\AppPrivacy" LetAppsGetDiagnosticInfo 2
R "$p\AppPrivacy" LetAppsRunInBackground 2
R "$p\Messaging" AllowMessageSync 0
R "$p\EdgeUI" DisableMFUTracking 1
R "$p\FindMyDevice" AllowFindMyDevice 0
R "$p\DeliveryOptimization" DODownloadMode 0
R 'HKLM:\SOFTWARE\Policies\Microsoft\InputPersonalization' AllowInputPersonalization 0
R 'HKLM:\SOFTWARE\Policies\Microsoft\Speech' AllowSpeechModelUpdate 0
R 'HKLM:\SOFTWARE\Policies\Microsoft\MRT' DontReportInfectionInformation 1
R 'HKLM:\SOFTWARE\Policies\Microsoft\Windows NT\CurrentVersion\Software Protection Platform' NoGenTicket 1
R 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\location' Value 'Deny' 'String'
# Edge + Chrome telemetry
$e='HKLM:\SOFTWARE\Policies\Microsoft\Edge'
foreach($n in 'MetricsReportingEnabled','PersonalizationReportingEnabled','DiagnosticData','UserFeedbackAllowed','EdgeShoppingAssistantEnabled','ShowRecommendationsEnabled','SpotlightExperiencesAndRecommendationsEnabled','EdgeCollectionsEnabled','HubsSidebarEnabled'){ R $e $n 0 }
R $e StartupBoostEnabled 0; R $e BackgroundModeEnabled 0
$g='HKLM:\SOFTWARE\Policies\Google\Chrome'
R $g MetricsReportingEnabled 0; R $g UserFeedbackAllowed 0; R $g BackgroundModeEnabled 0; R $g UrlKeyedAnonymizedDataCollectionEnabled 0; R $g SpellCheckServiceEnabled 0; R $g DeviceMetricsReportingEnabled 0
# telemetry/CEIP scheduled tasks
$tasks='\Microsoft\Windows\Application Experience\Microsoft Compatibility Appraiser','\Microsoft\Windows\Application Experience\Microsoft Compatibility Appraiser Exp','\Microsoft\Windows\Application Experience\ProgramDataUpdater','\Microsoft\Windows\Application Experience\StartupAppTask','\Microsoft\Windows\Application Experience\PcaPatchDbTask','\Microsoft\Windows\Application Experience\MareBackup','\Microsoft\Windows\Autochk\Proxy','\Microsoft\Windows\Customer Experience Improvement Program\Consolidator','\Microsoft\Windows\Customer Experience Improvement Program\UsbCeip','\Microsoft\Windows\DiskDiagnostic\Microsoft-Windows-DiskDiagnosticDataCollector','\Microsoft\Windows\Feedback\Siuf\DmClient','\Microsoft\Windows\Feedback\Siuf\DmClientOnScenarioDownload','\Microsoft\Windows\Windows Error Reporting\QueueReporting','\Microsoft\Windows\CloudExperienceHost\CreateObjectTask','\Microsoft\Windows\Maps\MapsUpdateTask','\Microsoft\Windows\Maps\MapsToastTask','\Microsoft\Windows\Flighting\FeatureConfig\UsageDataReporting','\Microsoft\Windows\Flighting\OneSettings\RefreshCache','\Microsoft\Windows\Device Information\Device','\Microsoft\Windows\Device Information\Device User','\Microsoft\Windows\PI\Sqm-Tasks','\Microsoft\Windows\NetTrace\GatherNetworkInfo','\Microsoft\Windows\Location\Notifications','\Microsoft\Windows\Location\WindowsActionDialog','\Microsoft\Windows\WindowsAI\Recall\InitialConfiguration','\Microsoft\Windows\WindowsAI\Recall\PolicyConfiguration'
foreach($t in $tasks){ $n=Split-Path $t -Leaf; $f=(Split-Path $t -Parent)+'\'; try{ Disable-ScheduledTask -TaskPath $f -TaskName $n -ErrorAction Stop|Out-Null; L "task off $t" } catch { L "task skip $t" } }
# autologgers that ship diagnostics
foreach($a in 'AutoLogger-Diagtrack-Listener','SQMLogger','Diagtrack-Listener'){ R "HKLM:\SYSTEM\CurrentControlSet\Control\WMI\Autologger\$a" Start 0 }
L '[machine] done'
