cmake_minimum_required(VERSION 3.16)
project(hmi_library CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets)

# Build as static library
add_library(hmi_library STATIC
    src/mainwindow.cpp
    src/trajectory_widget.cpp
    src/profile_widget.cpp
    src/mvc/models.cpp
    src/mvc/controller.cpp
    src/Application/gui_application.cpp
    src/resources.qrc
)

# OpenCV + ONNX Runtime for vision headers included by gui_application.cpp
find_package(OpenCV REQUIRED)
set(ONNXRUNTIME_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../thirdparty/onnxruntime)

target_include_directories(hmi_library PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../../control/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../common
    ${CMAKE_CURRENT_SOURCE_DIR}/../../common/Event
    ${CMAKE_CURRENT_SOURCE_DIR}/../../common/Application
    ${CMAKE_CURRENT_SOURCE_DIR}/../../thirdparty/include
    ${OpenCV_INCLUDE_DIRS}
    ${ONNXRUNTIME_ROOT}/include
)

target_link_libraries(hmi_library PUBLIC Qt5::Core Qt5::Gui Qt5::Widgets)
