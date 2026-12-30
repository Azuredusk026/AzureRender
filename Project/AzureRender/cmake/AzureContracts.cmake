add_custom_target(AzureEngineContracts ALL
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/release/write_engine_contracts.py"
        --source "${CMAKE_CURRENT_SOURCE_DIR}"
        --manifest "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/engine-evolution-manifest.json"
        --output "${CMAKE_CURRENT_BINARY_DIR}/contracts"
    COMMENT "Generating verified engine interface snapshots and schemas"
    VERBATIM)
if(BUILD_TESTING)
    add_test(NAME AzureTools.EvolutionCoverage COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_evolution_coverage.py")
    add_test(NAME AzureTools.EngineContracts COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_engine_contracts.py")
    add_test(NAME AzureEngine.ContractsSnapshot COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/release/write_engine_contracts.py"
        --verify --output "${CMAKE_CURRENT_BINARY_DIR}/contracts")
    set(AZURE_EVOLUTION_COVERAGE_BUILD_DIR "" CACHE PATH
        "Additional configuration of this source tree with all historical test features enabled")
    set(azure_coverage_build "${CMAKE_BINARY_DIR}")
    if(AZURE_EVOLUTION_COVERAGE_BUILD_DIR)
        load_cache("${AZURE_EVOLUTION_COVERAGE_BUILD_DIR}" READ_WITH_PREFIX azure_coverage_ CMAKE_HOME_DIRECTORY)
        if(NOT azure_coverage_CMAKE_HOME_DIRECTORY STREQUAL CMAKE_SOURCE_DIR)
            message(FATAL_ERROR "Evolution coverage requires a build configured from this source tree")
        endif()
        set(azure_coverage_build "${AZURE_EVOLUTION_COVERAGE_BUILD_DIR}")
    endif()
    add_test(NAME AzureEngine.EvolutionCoverage COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/maintenance/verify_evolution_coverage.py"
        --manifest "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/engine-evolution-manifest.json"
        --evidence "${CMAKE_CURRENT_BINARY_DIR}/evolution-coverage"
        --build-dir "${azure_coverage_build}" --configuration "$<CONFIG>"
        --historical-policy committed-content)
    set_tests_properties(AzureEngine.EvolutionCoverage PROPERTIES RUN_SERIAL TRUE TIMEOUT 300)
endif()
