@echo off
setlocal
set "PROJECT=%~dp0"
for %%D in ("%PROJECT%..\..") do set "ROOT=%%~fD"
set "EDITOR=%ROOT%\build\ninja-msvc-release"
if exist "%ROOT%\dist\npr-study-editor\AzureRender.exe" set "EDITOR=%ROOT%\dist\npr-study-editor"
if exist "%ROOT%\dist\npr-study-live\AzureRender.exe" set "EDITOR=%ROOT%\dist\npr-study-live"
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
rem Keep the measurements table in view on both the monitor and a projector.
set "STUDY_WINDOW=--width 1600 --height 900 --set editor.scale=0.82"
where.exe python >nul 2>nul
if not errorlevel 1 (
    for /f "tokens=1,2,3" %%W in ('python -I -B "%PROJECT%study_window.py"') do set "STUDY_WINDOW=--width %%W --height %%X --set editor.scale=%%Y"
)
rem Apply the isolated layout and loader settings only to this editor process.
set "AZURERENDER_RESOURCE_ROOT=%EDITOR%"
set "AZURERENDER_EDITOR_CONFIG=%PROJECT%.azure\study-editor"
set "VK_LOADER_LAYERS_DISABLE=~implicit~"
start "" /D "%EDITOR%" "%EDITOR%\AzureRender.exe" --project "%PROJECT%project.azureproject" %STUDY_WINDOW% --gpu-timing %*
