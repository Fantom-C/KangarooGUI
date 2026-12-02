cmake_minimum_required(VERSION 3.20)
project(KangarooGUI LANGUAGES CXX CUDA)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CUDA_STANDARD 17)
if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
  # Turing .. Blackwell (Pascal/Maxwell/Volta are unsupported by CUDA 13+).
  # The binary is a fat one: one file runs on GTX 16xx/RTX 20xx, RTX 30xx,
  # RTX 40xx, H100 and RTX 50xx. Pass -DCMAKE_CUDA_ARCHITECTURES=... to trim.
  set(CMAKE_CUDA_ARCHITECTURES 75 80 86 89 90 100 120)
endif()

find_package(CUDAToolkit REQUIRED)

set(SRC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src)
set(LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lib)

add_executable(KangarooGUI WIN32
  ${SRC_DIR}/GuiMain.cpp
  ${SRC_DIR}/Solver.cpp
  ${SRC_DIR}/EC.cpp
  ${SRC_DIR}/Rng.cpp
  ${SRC_DIR}/I18n.cpp
  ${SRC_DIR}/CpuJumper.cpp
  ${SRC_DIR}/Selftest.cpp
  ${SRC_DIR}/GpuEngine.cu
  ${LIB_DIR}/Int.cpp
  ${LIB_DIR}/IntMod.cpp
  ${LIB_DIR}/IntGroup.cpp
)

set_source_files_properties(${SRC_DIR}/GpuEngine.cu PROPERTIES LANGUAGE CUDA)

target_include_directories(KangarooGUI PRIVATE
  ${SRC_DIR}
  ${LIB_DIR}
  ${LIB_DIR}/GPU
)

target_compile_definitions(KangarooGUI PRIVATE WIN64 _CRT_SECURE_NO_WARNINGS NOMINMAX)

if(MSVC)
  target_compile_options(KangarooGUI PRIVATE /utf-8 /O2 /EHsc)
  target_compile_options(KangarooGUI PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:-Xcompiler=/utf-8>)
endif()

target_link_libraries(KangarooGUI PRIVATE
  CUDA::cudart_static
  user32
  gdi32
  comctl32
  advapi32
  bcrypt
)
