# CMakeLists.txt — StrataUI (programa dedicado em Qt6 Widgets).
#
# Build (a partir da raiz do projeto):
#   cmake -S qt -B build-qt && cmake --build build-qt -j
# Run:
#   ./build-qt/strataui
# Captura offscreen (teste):
#   ./build-qt/strataui --shot /tmp/strataui.png

cmake_minimum_required(VERSION 3.16)
project(strataui-qt LANGUAGES CXX)

# Release por padrão: programa dedicado leve (otimizado, sem símbolos de depuração).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

# A camada de domínio (src/) pertence à aplicação inteira; a GUI a chama
# diretamente, sem HTTP nem frontend.
set(ROOT_DIR ${CMAKE_CURRENT_LIST_DIR}/..)

add_executable(strataui-qt
    main.cpp
    api.cpp
    bridge.cpp
    mainwindow.cpp
    api.hpp
    bridge.hpp
    mainwindow.hpp
    json_qt.hpp
    style.hpp
    ${ROOT_DIR}/src/util.cpp
    ${ROOT_DIR}/src/json.hpp
    ${ROOT_DIR}/src/catalog.cpp
    ${ROOT_DIR}/src/models.cpp
    ${ROOT_DIR}/src/settings.cpp
    ${ROOT_DIR}/src/engines.cpp
    ${ROOT_DIR}/src/runtime.cpp
)

target_include_directories(strataui-qt PRIVATE ${ROOT_DIR}/src ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(strataui-qt PRIVATE Qt6::Widgets)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(strataui-qt PRIVATE -Wall -Wextra)
    target_link_options(strataui-qt PRIVATE -s)   # binário enxuto
endif()

# O programa dedicado se chama strataui (o nome do antigo servidor web sumiu junto).
set_target_properties(strataui-qt PROPERTIES OUTPUT_NAME strataui)