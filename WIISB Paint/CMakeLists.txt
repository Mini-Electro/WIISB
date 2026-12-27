cmake_minimum_required(VERSION 3.21)
project(WIISBPaint VERSION 0.5.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets)

if(MSVC)
  add_compile_options(/W3 /permissive- /utf-8 /Zc:__cplusplus /EHsc)
  add_compile_definitions(_USE_MATH_DEFINES NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
endif()

# ---- core: no widgets, no Win32. Everything here is unit-testable. ----
file(GLOB CORE_SRC CONFIGURE_DEPENDS src/core/*.cpp src/core/*.h)
add_library(wpcore STATIC ${CORE_SRC})
target_include_directories(wpcore PUBLIC src)
target_link_libraries(wpcore PUBLIC Qt6::Core Qt6::Gui)

# ---- input: pen profile, router, shortcuts. Widgets-free except the native filter. ----
file(GLOB INPUT_SRC CONFIGURE_DEPENDS src/input/*.cpp src/input/*.h)
add_library(wpinput STATIC ${INPUT_SRC})
target_include_directories(wpinput PUBLIC src)
target_link_libraries(wpinput PUBLIC wpcore Qt6::Widgets)

# ---- application ----
file(GLOB UI_SRC CONFIGURE_DEPENDS src/ui/*.cpp src/ui/*.h)
set(APP_RC "")
if(WIN32 AND EXISTS ${CMAKE_SOURCE_DIR}/resources/app.rc)
  set(APP_RC resources/app.rc)
endif()
add_library(wpui STATIC ${UI_SRC})
target_include_directories(wpui PUBLIC src)
target_link_libraries(wpui PUBLIC wpinput wpcore Qt6::Widgets)
if(WIN32)
  target_link_libraries(wpui PUBLIC user32 shell32 ole32 mfplat mfreadwrite mfuuid winmm)
endif()
add_executable(WIISBPaint WIN32 src/main.cpp resources/resources.qrc ${APP_RC})
set_target_properties(WIISBPaint PROPERTIES OUTPUT_NAME WIISBPaint)
target_link_libraries(WIISBPaint PRIVATE wpui wpinput wpcore Qt6::Widgets)
if(WIN32)
  target_link_libraries(WIISBPaint PRIVATE user32 shell32)
  target_link_options(WIISBPaint PRIVATE /MANIFEST:EMBED /MANIFESTINPUT:${CMAKE_SOURCE_DIR}/resources/app.manifest)
endif()

# ---- tests ----
file(GLOB TEST_SRC CONFIGURE_DEPENDS tests/*.cpp tests/*.h)
add_executable(wiisb_tests ${TEST_SRC})
target_link_libraries(wiisb_tests PRIVATE wpui wpinput wpcore Qt6::Widgets)
enable_testing()
add_test(NAME wiisb_tests COMMAND wiisb_tests)
