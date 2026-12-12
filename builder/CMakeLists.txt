cmake_minimum_required(VERSION 3.22)
# WeatherFoliageBuilder.exe: builds the Weather Foliage pak from the player's own game files. Use Build-Builder.ps1.
project(WeatherFoliageBuilder LANGUAGES CXX)

add_executable(WeatherFoliageBuilder
    src/main.cpp src/pak.cpp src/dxc.cpp src/hash.cpp src/irtext.cpp src/bend.cpp src/ground_wet.cpp)
target_compile_features(WeatherFoliageBuilder PRIVATE cxx_std_17)
# Static CRT: the exe needs nothing but Windows, plus dxcompiler.dll and dxil.dll loaded at run time.
set_property(TARGET WeatherFoliageBuilder PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_compile_definitions(WeatherFoliageBuilder PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS)
target_compile_options(WeatherFoliageBuilder PRIVATE /W4 /utf-8 /EHsc /permissive- /Brepro)
target_link_options(WeatherFoliageBuilder PRIVATE /Brepro)
target_link_libraries(WeatherFoliageBuilder PRIVATE bcrypt advapi32)
