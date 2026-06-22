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
    ${MIDIFILE_SRC}
    src/resources.rc
)

# include 目录 (必须在 target 创建之后)
target_include_directories(ytpmv_player PRIVATE
    external/midifile/include
    include
)

# FFmpeg
find_package(ffmpeg CONFIG QUIET)
if(NOT ffmpeg_FOUND)
    find_package(FFMPEG REQUIRED)
endif()

if(TARGET FFmpeg::avformat)
    target_link_libraries(ytpmv_player PRIVATE
        FFmpeg::avformat
        FFmpeg::avcodec
        FFmpeg::avutil
        FFmpeg::swscale
    )
elseif(TARGET FFMPEG::avformat)
    target_link_libraries(ytpmv_player PRIVATE
        FFMPEG::avformat
        FFMPEG::avcodec
        FFMPEG::avutil
        FFMPEG::swscale
    )
else()
    target_include_directories(ytpmv_player PRIVATE ${FFMPEG_INCLUDE_DIRS})
    target_link_libraries(ytpmv_player PRIVATE ${FFMPEG_LIBRARIES})
endif()

# Windows 平台库
if (WIN32)
    target_link_libraries(ytpmv_player PRIVATE
        winmm
        user32
        gdi32
        comctl32
    )

    # 拷贝 FFmpeg DLL 到输出目录
    if(FFMPEG_LIBRARY_DIRS)
        list(GET FFMPEG_LIBRARY_DIRS 0 _libdir)
        get_filename_component(_bindir "${_libdir}" DIRECTORY)
        set(_bindir "${_bindir}/bin")
        if(EXISTS "${_bindir}")
            file(GLOB _ff_dlls "${_bindir}"/avcodec-*.dll "${_bindir}"/avformat-*.dll
                              "${_bindir}"/avutil-*.dll "${_bindir}"/swscale-*.dll
                              "${_bindir}"/swresample-*.dll)
            foreach(_dll ${_ff_dlls})
                add_custom_command(TARGET ytpmv_player POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_dll}" "$<TARGET_FILE_DIR:ytpmv_player>")
            endforeach()
        endif()
    endif()
endif()
