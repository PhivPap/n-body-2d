# cmake -DSHADERS=<files> -DOUTPUT=<file> -P embed_shaders.cmake
# Writes GLSL files as the elements of a C++ array, each a file's name and its text, which
# src/Shader.cpp includes

set(elements "")
foreach(shader IN LISTS SHADERS)
    cmake_path(GET shader FILENAME name)
    file(READ ${shader} text)
    string(APPEND elements "{\"${name}\", R\"glsl(${text})glsl\"},\n")
endforeach()
file(WRITE ${OUTPUT} "${elements}")
