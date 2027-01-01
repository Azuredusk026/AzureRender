add_library(AzureAudioMixerEditor STATIC EXCLUDE_FROM_ALL
    src/plugins/audio_mixer/AudioMixerPlugin.cpp
    src/plugins/audio_mixer/MixerAssets.cpp
    src/plugins/audio_mixer/MixerSession.cpp
    src/plugins/audio_mixer/MixSettings.cpp
    src/plugins/audio_mixer/PresetFile.cpp
    src/plugins/audio_mixer/MixerDeck.cpp
    src/plugins/audio_mixer/DeviceMonitor.cpp
    src/plugins/audio_mixer/AudioMixerPanel.cpp
    src/plugins/audio_mixer/MixerSources.cpp
    src/plugins/audio_mixer/MixerStrips.cpp)
target_link_libraries(AzureAudioMixerEditor PUBLIC AzureEditor)
target_compile_definitions(AzureAudioMixerEditor PRIVATE AZURERENDER_HAS_IMGUI=1)
azure_plugin_entry(AzureAudioMixerEditor Editor
    plugins/audio_mixer/AudioMixerPlugin.hpp azurerender::audio_mixer::registerPlugin)
if(BUILD_TESTING)
    include(tests/audio_mixer/AudioMixerTests.cmake)
endif()
