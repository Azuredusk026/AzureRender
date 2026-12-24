param([Parameter(Mandatory)][string]$Output, [Parameter(Mandatory)][string]$Android,
      [Parameter(Mandatory)][string]$Driver, [Parameter(Mandatory)][string]$Shaders,
      [Parameter(Mandatory)][string]$VulkanSdk)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$cc = "$Android/NDK/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe"
$bt = "$Android/SDK/build-tools/36.0.0"
$jar = "$Android/SDK/platforms/android-36/android.jar"
$source = (Resolve-Path "$PSScriptRoot/../../..").Path
$lib = 'lib/arm64-v8a'
$flags = @('--target=aarch64-linux-android33','-fPIC','-O2')
$cpp = @('--driver-mode=g++','-std=c++17',"-I$VulkanSdk/Include","-I$source/src",'-include','api.h')
$link = @('-shared','-Wl,--no-undefined','-Wl,-s','-Wl,-z,max-page-size=16384','-Wl,-z,common-page-size=16384')
[void](New-Item -Type Directory -Path "$Output/$lib" -Force)
Push-Location $Output
try {
    python -B "$PSScriptRoot/generate.py" $Driver
    foreach ($name in 'hardware','cutils','sync') {
        & $cc @flags @link "-D$($name.ToUpperInvariant())" "$PSScriptRoot/compat.c" -o "$lib/lib$name.so"
    }
    $files = Get-Content "$source/src/sources.txt" | ForEach-Object {"$source/$_"}
    & $cc @flags @cpp -Dmain=qualifyMain -c "$source/src/qualification.cpp" -o qualification.o
    & $cc @flags @cpp @link -static-libstdc++ "$PSScriptRoot/entry.cpp" @files qualification.o -landroid -ldl -llog -o "$lib/libstudy.so"
    Copy-Item "$PSScriptRoot/AndroidManifest.xml" .
    javac --release 8 -classpath $jar -d . "$PSScriptRoot/Study.java"
    & "$bt/d8.bat" --lib $jar --min-api 33 --output . org/azure/thesislocal/Study.class
    & "$bt/aapt.exe" package -f -M AndroidManifest.xml -I $jar -A $Shaders -F raw.apk
    & "$bt/aapt.exe" add raw.apk classes.dex "$lib/libstudy.so" "$lib/libtu.so" "$lib/libhardware.so" "$lib/libsync.so" "$lib/libcutils.so"
    & "$bt/zipalign.exe" -f -P 16 4 raw.apk aligned.apk
    if (!(Test-Path temp.jks)) {
        keytool -genkeypair -keystore temp.jks -storepass temporary -keypass temporary -alias study -keyalg RSA -validity 3 -dname CN=LocalStudy
    }
    & "$bt/apksigner.bat" sign --ks temp.jks --ks-pass pass:temporary --out study.apk aligned.apk
    & "$bt/apksigner.bat" verify study.apk
    & "$bt/aapt.exe" dump permissions study.apk
} finally {
    Pop-Location
}
