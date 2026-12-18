cmake_minimum_required(VERSION 3.20)
project(SnapDiff CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(SnapDiff WIN32
    src/main.cpp
    src/ui.cpp
    src/scanner.cpp
    src/snapshot.cpp
    src/diff.cpp
    res/app.rc
)

target_include_directories(SnapDiff PRIVATE src)

if(MSVC)
    target_compile_options(SnapDiff PRIVATE /O2 /W3 /utf-8 /EHsc /permissive-)
    target_compile_definitions(SnapDiff PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    set_property(TARGET SnapDiff PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    target_link_options(SnapDiff PRIVATE /MANIFEST:NO)
endif()

target_link_libraries(SnapDiff PRIVATE
    d2d1 dwrite dwmapi shell32 shlwapi advapi32 ole32 comdlg32 user32 gdi32 ntdll)
