# Prebuilt ONNX Runtime from NuGet: the DirectML build on Windows (any DirectX 12 graphics card, no
# CUDA installation), the CPU build on Linux. Defines the target onnxruntime and, on Windows,
# MIMORA_RUNTIME_DLLS.
include(FetchContent)
set(MIMORA_NUGET https://api.nuget.org/v3-flatcontainer)

if(WIN32)
    FetchContent_Declare(onnxruntime_package
        URL ${MIMORA_NUGET}/microsoft.ml.onnxruntime.directml/1.24.4/microsoft.ml.onnxruntime.directml.1.24.4.nupkg
        URL_HASH SHA256=57e9f11b73437bef7a309496135d4c1f96b1a8e9ddba60013fa27bfc1d788681
        DOWNLOAD_NAME onnxruntime.zip)
    FetchContent_Declare(directml_package
        URL ${MIMORA_NUGET}/microsoft.ai.directml/1.15.4/microsoft.ai.directml.1.15.4.nupkg
        URL_HASH SHA256=4e7cb7ddce8cf837a7a75dc029209b520ca0101470fcdf275c1f49736a3615b9
        DOWNLOAD_NAME directml.zip)
    FetchContent_MakeAvailable(onnxruntime_package directml_package)
    set(ort_native "${onnxruntime_package_SOURCE_DIR}/runtimes/win-x64/native")
    set(MIMORA_RUNTIME_DLLS
        "${ort_native}/onnxruntime.dll"
        "${directml_package_SOURCE_DIR}/bin/x64-win/DirectML.dll")
    set(ort_include
        "${onnxruntime_package_SOURCE_DIR}/build/native/include"
        "${directml_package_SOURCE_DIR}/include")
else()
    FetchContent_Declare(onnxruntime_package
        URL ${MIMORA_NUGET}/microsoft.ml.onnxruntime/1.24.4/microsoft.ml.onnxruntime.1.24.4.nupkg
        URL_HASH SHA256=4b978d5065b85e7004b6c6f60ca494bd978fbe6836cbf0a0b52d82b61ab99638
        DOWNLOAD_NAME onnxruntime.zip)
    FetchContent_MakeAvailable(onnxruntime_package)
    set(ort_native "${onnxruntime_package_SOURCE_DIR}/runtimes/linux-x64/native")
    set(ort_include "${onnxruntime_package_SOURCE_DIR}/build/native/include")
endif()

add_library(onnxruntime SHARED IMPORTED)
target_include_directories(onnxruntime INTERFACE ${ort_include})
if(WIN32)
    set_target_properties(onnxruntime PROPERTIES
        IMPORTED_LOCATION "${ort_native}/onnxruntime.dll"
        IMPORTED_IMPLIB "${ort_native}/onnxruntime.lib")
else()
    # The library is linked by its versioned name, which the package does not contain.
    file(CREATE_LINK "${ort_native}/libonnxruntime.so" "${ort_native}/libonnxruntime.so.1" SYMBOLIC)
    set_target_properties(onnxruntime PROPERTIES
        IMPORTED_LOCATION "${ort_native}/libonnxruntime.so.1"
        IMPORTED_SONAME "libonnxruntime.so.1")
endif()
