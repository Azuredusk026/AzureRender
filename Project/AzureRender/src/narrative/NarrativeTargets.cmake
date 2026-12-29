add_library(AzureNarrative STATIC
    src/narrative/NarrativeCommandRegistry.cpp
    src/narrative/CommandValidation.cpp
)
target_link_libraries(AzureNarrative PUBLIC AzureGameplayContracts)
