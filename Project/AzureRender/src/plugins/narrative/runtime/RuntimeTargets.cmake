add_library(AzureNarrativeRuntime STATIC EXCLUDE_FROM_ALL
    src/plugins/narrative/runtime/NarrativeRuntime.cpp
    src/plugins/narrative/runtime/NarrativeService.cpp
    src/plugins/narrative/runtime/GameplayServices.cpp
    src/plugins/narrative/runtime/PresentationBindings.cpp
)
target_link_libraries(AzureNarrativeRuntime PUBLIC AzureNarrativeStages)
azure_plugin_entry(AzureNarrativeRuntime Runtime
    plugins/narrative/runtime/NarrativeRuntime.hpp azurerender::narrative::registerRuntime)
