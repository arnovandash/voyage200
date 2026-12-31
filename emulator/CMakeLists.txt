cmake_minimum_required(VERSION 3.16)
project(v200emu CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# Moira 68000 core (MIT), pinned as a git submodule.
add_subdirectory(third_party/Moira/Moira)

# Accuracy over speed: sync() before every bus access, and real address errors.
# PUBLIC so our code sees the same configuration as the library.
target_compile_definitions(moira PUBLIC
  MOIRA_PRECISE_TIMING=true
  MOIRA_EMULATE_ADDRESS_ERROR=true)

add_executable(v200emu
  src/main.cpp
  src/v200.cpp
  src/flash.cpp
  src/asic.cpp
  src/lcd.cpp
  src/script.cpp
  src/osfile.cpp
  src/server.cpp
  src/link.cpp)
find_package(ZLIB REQUIRED)
target_link_libraries(v200emu PRIVATE moira ZLIB::ZLIB)

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(SDL2 QUIET sdl2)
endif()
if(NOT SDL2_FOUND)
  find_package(SDL2 QUIET)
endif()
if(SDL2_FOUND)
  target_sources(v200emu PRIVATE src/gui.cpp)
  target_compile_definitions(v200emu PRIVATE V200_HAVE_SDL2=1)
  if(TARGET SDL2::SDL2)
    target_link_libraries(v200emu PRIVATE SDL2::SDL2)
  else()
    target_include_directories(v200emu PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(v200emu PRIVATE ${SDL2_LINK_LIBRARIES})
  endif()
  message(STATUS "SDL2 found: interactive --gui enabled")
else()
  message(STATUS "SDL2 not found: building headless v200emu only")
endif()

target_compile_options(v200emu PRIVATE -Wall -Wextra)
