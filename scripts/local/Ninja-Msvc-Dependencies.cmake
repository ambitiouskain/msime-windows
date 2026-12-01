# This machine's Chinese cl.exe emits UTF-8 diagnostics; CMake 3.31 detects them as ACP.
# Match the actual bytes so Ninja records headers instead of silently recording zero dependencies.
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "注意: 包含文件:  ")
endif()
