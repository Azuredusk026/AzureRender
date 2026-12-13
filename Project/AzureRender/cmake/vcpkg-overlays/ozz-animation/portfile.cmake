vcpkg_check_linkage(ONLY_STATIC_LIBRARY)
vcpkg_from_git(
    OUT_SOURCE_PATH SOURCE_PATH
    URL https://github.com/guillaumeblanc/ozz-animation.git
    REF 744eb9d99f606eda849acb0b1204f7a3dc20bca1
)

# Export the upstream targets with their headers and transitive dependencies.
file(WRITE "${SOURCE_PATH}/src/CMakeLists.txt"
    "add_subdirectory(base)\nadd_subdirectory(animation)\n")
foreach(module base animation/runtime animation/offline)
    vcpkg_replace_string("${SOURCE_PATH}/src/${module}/CMakeLists.txt"
        "DESTINATION lib" "EXPORT ozzTargets DESTINATION lib")
endforeach()
file(APPEND "${SOURCE_PATH}/CMakeLists.txt"
    "\ninstall(EXPORT ozzTargets NAMESPACE ozz:: FILE ozz-config.cmake DESTINATION share/ozz)\n")
set(dll_crt OFF)
if(VCPKG_CRT_LINKAGE STREQUAL "dynamic")
    set(dll_crt ON)
endif()
vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -Dozz_build_msvc_rt_dll=${dll_crt}
        -Dozz_build_postfix=OFF
        -Dozz_build_tools=OFF
        -Dozz_build_fbx=OFF
        -Dozz_build_gltf=OFF
        -Dozz_build_data=OFF
        -Dozz_build_samples=OFF
        -Dozz_build_howtos=OFF
        -Dozz_build_tests=OFF
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME ozz)
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include"
    "${CURRENT_PACKAGES_DIR}/debug/share" "${CURRENT_PACKAGES_DIR}/share/doc")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE.md")
