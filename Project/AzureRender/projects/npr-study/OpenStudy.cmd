@echo off
setlocal
set "PROJECT=%~dp0"
for %%D in ("%PROJECT%..\..") do set "ROOT=%%~fD"
set "EDITOR=%ROOT%\build\ninja-msvc-release"
if exist "%ROOT%\dist\npr-study-editor\AzureRender.exe" set "EDITOR=%ROOT%\dist\npr-study-editor"
if not exist "%EDITOR%\AzureRender.exe" (
    echo Build the AzureRender target in build\ninja-msvc-release first.
    pause
    exit /b 1
)
if not exist "%PROJECT%assets\local\character.glb" (
    python -B "%PROJECT%prepare.py"
    if errorlevel 1 (
        echo The local non-commercial model files are required. See README.md.
        pause
        exit /b 2
    )
)
rem Apply the isolated layout and loader settings only to this editor process.
set "AZURERENDER_RESOURCE_ROOT=%EDITOR%"
set "AZURERENDER_EDITOR_CONFIG=%PROJECT%.azure\study-editor"
set "VK_LOADER_LAYERS_DISABLE=~implicit~"
start "" /D "%EDITOR%" "%EDITOR%\AzureRender.exe" --project "%PROJECT%project.azureproject" --width 1600 --height 900 --gpu-timing %*
