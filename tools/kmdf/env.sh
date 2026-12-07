# Source me: paths + flags for clang-cl ARM64 KMDF 1.33 builds (WDK/SDK 10.0.26100.6584 from NuGet).
BE=${BE:-/DATA/tank/ruan-win/buildenv/x}
W=$BE/wdk.arm64/c; S=$BE/sdk.cpp/c
WI=$W/Include/10.0.26100.0; SI=$S/Include/10.0.26100.0
KM_CFLAGS="--target=aarch64-pc-windows-msvc /kernel /c /O2 /GS- /Gy /W3 /Zc:wchar_t- /Z7
 -D_ARM64_ -DARM64 -D_WIN64 -D_KERNEL_MODE -D_USE_DECLSPECS_FOR_SAL=1 -DSTD_CALL -DDEPRECATE_DDK_FUNCTIONS=1
 -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DWINNT=1 -DNTDDI_VERSION=0x0A000010
 -DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33
 /imsvc $BE/../casefix /imsvc $WI/km/crt /imsvc $WI/km /imsvc $WI/shared /imsvc $SI/shared /imsvc $W/Include/wdf/kmdf/1.33"
KM_LIBDIRS="/libpath:$W/Lib/10.0.26100.0/km/ARM64 /libpath:$W/Lib/wdf/kmdf/ARM64/1.33"
KM_LDFLAGS="/machine:arm64 /driver /subsystem:native,10.00 /entry:FxDriverEntry /nodefaultlib
 /merge:_TEXT=.text /merge:_PAGE=PAGE /section:INIT,erd /release /debug /opt:ref /opt:icf
  /tsaware:no $KM_LIBDIRS bufferoverflowfastfailk.lib ntoskrnl.lib hal.lib wmilib.lib wdfldr.lib wdfdriverentry.lib"
