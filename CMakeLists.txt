cmake_minimum_required(VERSION 3.16)
project(CedarFS LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(cedarfs
  src/main.cpp
  src/http.cpp
  src/util.cpp
  src/storage_node.cpp
  src/metadata_server.cpp
  src/client.cpp
)

target_include_directories(cedarfs PRIVATE include)

if(UNIX)
  target_link_libraries(cedarfs PRIVATE pthread)
endif()
