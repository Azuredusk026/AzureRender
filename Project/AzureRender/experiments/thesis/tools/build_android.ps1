param(
    [Parameter(Mandatory)][string]$Ndk,
    [Parameter(Mandatory)][string]$VulkanSdk,
    [Parameter(Mandatory)][string]$OutputDir
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$compiler = Join-Path $Ndk 'toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'
$glslc = Join-Path $VulkanSdk 'Bin/glslc.exe'
$source = Resolve-Path "$PSScriptRoot/.."
$flags = @('--driver-mode=g++','--target=aarch64-linux-android35','-std=c++17','-O2','-static-libstdc++',"-I$VulkanSdk/Include")
New-Item -ItemType Directory -Path "$OutputDir/shaders" | Out-Null
$output = Resolve-Path $OutputDir
Push-Location $source
try {
    & $compiler @flags src/qualification.cpp -lvulkan -o "$output/qualification"
    $renderer = Get-Content src/sources.txt
    & $compiler @flags src/benchmark.cpp @renderer -lvulkan -o "$output/benchmark"
    foreach ($shader in 'geometry.vert','geometry.frag','mesh.vert','mesh.frag','fullscreen.vert','toon.frag','contour.frag') {
        & $glslc --target-env=vulkan1.3 "shaders/$shader" -o "$output/shaders/$shader.spv"
    }
    & $glslc --target-env=vulkan1.3 -DLOCAL_READ shaders/toon.frag -o "$output/shaders/toon-local.frag.spv"
    & $glslc --target-env=vulkan1.3 -DLOCAL_READ -DDYNAMIC_PATH shaders/toon.frag -o "$output/shaders/toon-dynamic.frag.spv"
} finally {
    Pop-Location
}
