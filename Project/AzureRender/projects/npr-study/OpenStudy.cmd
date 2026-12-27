@echo off
setlocal
set "PROJECT=%~dp0"
for %%D in ("%PROJECT%..\..") do set "ROOT=%%~fD"
if /i "%AZURE_STUDY_BASELINE%"=="1" goto baseline
set "WB=%ROOT%\dist\npr-workbench"
if not exist "%WB%\OpenWorkbench.cmd" goto baseline
cd /d "%WB%" || exit /b 1
set "AZURERENDER_RESOURCE_ROOT=%WB%\share\AzureRender"
set "AZURERENDER_EDITOR_CONFIG=%WB%\project\.azure\defense-editor"
set "AZURERENDER_EDITOR_WORKSPACE="
set "AZURERENDER_EDITOR_UI_ACTIONS=%AZURE_STUDY_REPLAY%"
set "AZURERENDER_EDITOR_DPI="
set "VK_LOADER_LAYERS_DISABLE=~implicit~"
set "AZURERENDER_PIPELINE_CHECKPOINTS=1"
set "AZURERENDER_PARALLEL_SCENE_PREPARATION=1"
set "AZURERENDER_PARALLEL_MATERIAL_PIPELINES=1"
"%WB%\bin\AzureRender.exe" --editor-project "%WB%\project\project.azureproject" --width 1600 --height 900 --set editor.scale=0.82 --set editor.language=1 --gpu-timing --editor-actions "%WB%\project\config\presentation.json" %*
exit /b %errorlevel%

:baseline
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
