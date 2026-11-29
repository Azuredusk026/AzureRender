set(azure_documentation_root "${CMAKE_CURRENT_SOURCE_DIR}/docs")
set(azure_documentation_destination "${CMAKE_INSTALL_DATADIR}/AzureRender/docs")
set(azure_archive_directories acceptance archive audits history research)
set(azure_runtime_exclusions)
foreach(directory IN LISTS azure_archive_directories)
    list(APPEND azure_runtime_exclusions PATTERN "${directory}" EXCLUDE)
    install(DIRECTORY "${azure_documentation_root}/${directory}"
        DESTINATION "${azure_documentation_destination}"
        COMPONENT AcceptanceArchive EXCLUDE_FROM_ALL)
endforeach()
install(DIRECTORY "${azure_documentation_root}/"
    DESTINATION "${azure_documentation_destination}"
    FILES_MATCHING PATTERN "*.md" PATTERN "*.json" ${azure_runtime_exclusions})
