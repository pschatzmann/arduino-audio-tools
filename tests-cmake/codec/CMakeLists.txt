cmake_minimum_required(VERSION 3.20)

# set the project name
project(tests-codec)
set (CMAKE_CXX_STANDARD 11)
set (DCMAKE_CXX_FLAGS "-Werror" )
# add_compile_options(-Wstack-usage=1024)


include(FetchContent)

# Build with arduino-audio-tools
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. ${CMAKE_CURRENT_BINARY_DIR}/arduino-audio-tools )
endif()

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/aac-faad ${CMAKE_CURRENT_BINARY_DIR}/aac-faad)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/aac-faad2 ${CMAKE_CURRENT_BINARY_DIR}/aac-faad2)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/aac-faad3 ${CMAKE_CURRENT_BINARY_DIR}/aac-faad3)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/aac-faac-faad3 ${CMAKE_CURRENT_BINARY_DIR}/aac-faac-faad3)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/aac-faac-encode ${CMAKE_CURRENT_BINARY_DIR}/aac-faac-encode)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/aac-fdk ${CMAKE_CURRENT_BINARY_DIR}/aac-fdk)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/aac-fdk-encode ${CMAKE_CURRENT_BINARY_DIR}/aac-fdk-encode)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/aac-helix ${CMAKE_CURRENT_BINARY_DIR}/aac-helix)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/adpcm ${CMAKE_CURRENT_BINARY_DIR}/adpcm)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/alac ${CMAKE_CURRENT_BINARY_DIR}/alac)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/atrac ${CMAKE_CURRENT_BINARY_DIR}/atrac)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/container-avi ${CMAKE_CURRENT_BINARY_DIR}/container-avi)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/container-binary ${CMAKE_CURRENT_BINARY_DIR}/container-binary)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/container-m4a ${CMAKE_CURRENT_BINARY_DIR}/container-m4a)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/container-mpg ${CMAKE_CURRENT_BINARY_DIR}/container-mpg)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/container-mts ${CMAKE_CURRENT_BINARY_DIR}/container-mts)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/hls ${CMAKE_CURRENT_BINARY_DIR}/hls)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/m4a-extractor ${CMAKE_CURRENT_BINARY_DIR}/m4a-extractor)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/mp3-helix ${CMAKE_CURRENT_BINARY_DIR}/mp3-helix)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/mp3-lame ${CMAKE_CURRENT_BINARY_DIR}/mp3-lame)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/mp3-mad ${CMAKE_CURRENT_BINARY_DIR}/mp3-mad)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/mp3-metadata ${CMAKE_CURRENT_BINARY_DIR}/mp3-metadata)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/mp3-parser ${CMAKE_CURRENT_BINARY_DIR}/mp3-parser)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/mp4-parser ${CMAKE_CURRENT_BINARY_DIR}/mp4-parser)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/mts ${CMAKE_CURRENT_BINARY_DIR}/mts)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/opus ${CMAKE_CURRENT_BINARY_DIR}/opus)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/opusogg ${CMAKE_CURRENT_BINARY_DIR}/opusogg)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/wav ${CMAKE_CURRENT_BINARY_DIR}/wav)

#add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/container-avi-movie ${CMAKE_CURRENT_BINARY_DIR}/container-avi-movie)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/wav-decoder-chunks ${CMAKE_CURRENT_BINARY_DIR}/wav-decoder-chunks)
