cmake_minimum_required(VERSION 3.16)
project(AquaMapper3D LANGUAGES CXX)

option(AQUAMAPPER_HEADLESS "Build the survey self-test without OpenGL" OFF)
add_executable(aquamapper main.cpp)
target_compile_features(aquamapper PRIVATE cxx_std_17)
set_target_properties(aquamapper PROPERTIES CXX_EXTENSIONS OFF)

if(AQUAMAPPER_HEADLESS)
    target_compile_definitions(aquamapper PRIVATE AQUAMAPPER_HEADLESS)
else()
    find_package(OpenGL REQUIRED)
    find_package(GLUT REQUIRED)
    target_link_libraries(aquamapper PRIVATE OpenGL::GL OpenGL::GLU GLUT::GLUT)
endif()

if(MSVC)
    target_compile_options(aquamapper PRIVATE /W4)
else()
    target_compile_options(aquamapper PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()
add_test(NAME survey COMMAND aquamapper --self-test)
