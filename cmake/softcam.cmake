# Softcam (MIT): a DirectShow virtual camera. It only comes with Visual Studio projects, so its
# sources are built here. Defines the target softcam.
include(FetchContent)
FetchContent_Declare(softcam_source
    GIT_REPOSITORY https://github.com/tshino/softcam.git
    GIT_TAG 35349254167528884873e41c0b7e6b1939c74d26)
FetchContent_MakeAvailable(softcam_source)

set(softcam_root "${softcam_source_SOURCE_DIR}/src")
file(GLOB softcam_files CONFIGURE_DEPENDS
    "${softcam_root}/baseclasses/*.cpp"
    "${softcam_root}/softcamcore/*.cpp"
    "${softcam_root}/softcam/*.cpp")
add_library(softcam SHARED ${softcam_files} "${softcam_root}/softcam/softcam.def")
target_include_directories(softcam
    PRIVATE "${softcam_root}/baseclasses" "${softcam_root}"
    INTERFACE "${softcam_root}/softcam")
target_compile_definitions(softcam PRIVATE WIN32 UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(softcam PRIVATE strmiids winmm)
