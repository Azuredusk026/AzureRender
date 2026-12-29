add_library(AzureNarrativeRuntime STATIC
    src/plugins/narrative/runtime/NarrativeRuntime.cpp
    src/plugins/narrative/runtime/NarrativeService.cpp
    src/plugins/narrative/runtime/GameplayServices.cpp
    src/plugins/narrative/runtime/PresentationBindings.cpp
)
target_link_libraries(AzureNarrativeRuntime PUBLIC AzureNarrativeStages)
