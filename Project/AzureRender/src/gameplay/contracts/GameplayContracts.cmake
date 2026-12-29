add_library(AzureGameplayContracts STATIC
    src/gameplay/contracts/TypedFields.cpp
)
target_link_libraries(AzureGameplayContracts PUBLIC AzureBuildOptions nlohmann_json::nlohmann_json)
