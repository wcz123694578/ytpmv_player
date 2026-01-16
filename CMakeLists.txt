cmake_minimum_required(VERSION 3.20)

project(ytpmv_player LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# MSVC 编译选项
if (MSVC)
    add_compile_options(/utf-8 /EHsc /W4)
endif()

# Windows 平台
if (WIN32)
    add_definitions(-DUNICODE -D_UNICODE)
endif()

# 收集 midifile 的 .cpp 文件
file(GLOB MIDIFILE_SRC
    external/midifile/src/*.cpp
)

# 可执行文件 (先创建 target)
add_executable(ytpmv_player
    src/main.cpp
    src/MidiParser.cpp
    ${MIDIFILE_SRC}   # ✅ 把 midifile 的实现文件加进去
)

# include 目录 (必须在 target 创建之后)
target_include_directories(ytpmv_player PRIVATE
    external/midifile/include
    include
)

# Windows 平台库
if (WIN32)
    target_link_libraries(ytpmv_player
        winmm
        user32
        gdi32
    )
endif()
