add_library(AzureNarrative STATIC EXCLUDE_FROM_ALL
    src/narrative/NarrativeCommandRegistry.cpp
    src/narrative/CommandValidation.cpp
    src/narrative/NarrativeProgram.cpp
    src/narrative/NarrativeFlow.cpp
    src/narrative/NarrativeExecutor.cpp
    src/narrative/NarrativeCheckpoint.cpp
    src/narrative/Stage.cpp
    src/narrative/VariableOps.cpp
    src/narrative/GameplayBindings.cpp
    src/narrative/GameplayBridge.cpp
    src/narrative/GameplaySnapshot.cpp
)
target_link_libraries(AzureNarrative PUBLIC AzureGameplayContracts)
