add_library(AzureGameplayContracts STATIC
    src/gameplay/contracts/TypedFields.cpp
    src/gameplay/contracts/Blackboard.cpp
    src/gameplay/contracts/SignalBus.cpp
)
target_link_libraries(AzureGameplayContracts PUBLIC AzureBuildOptions nlohmann_json::nlohmann_json)
