add_library(AzureNarrativeDocuments STATIC EXCLUDE_FROM_ALL
    src/plugins/narrative/document/StoryDocument.cpp
    src/plugins/narrative/document/StorySampling.cpp
    src/plugins/narrative/document/StoryTimeline.cpp
)
target_link_libraries(AzureNarrativeDocuments PUBLIC AzureNarrative)
