cmake_minimum_required(VERSION 3.22)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE "Debug")
endif()

project(stm32f4-bare-metal C ASM)

set(COMMON ${CMAKE_SOURCE_DIR}/common)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# add_example(<name> SOURCES main.c ... COMMON clock board ...)
#   COMMON lists the modules of common/src/ the example uses.
#   Every example gets the startup file, SystemInit and the newlib stubs.
function(add_example name)
  cmake_parse_arguments(EX "" "" "SOURCES;COMMON" ${ARGN})
  set(srcs ${EX_SOURCES})
  foreach(m IN LISTS EX_COMMON)
    list(APPEND srcs ${COMMON}/src/${m}.c)
  endforeach()
  add_executable(${name} ${srcs}
    ${COMMON}/src/syscalls.c
    ${COMMON}/cmsis/Device/system_stm32f4xx.c
    ${COMMON}/cmsis/Device/startup_stm32f401xc.s)
  target_compile_definitions(${name} PRIVATE STM32F401xC HSE_VALUE=25000000U)
  target_include_directories(${name} PRIVATE ${COMMON}/inc ${COMMON}/cmsis/Include ${COMMON}/cmsis/Device)
  target_link_options(${name} PRIVATE
    -T${COMMON}/stm32f401cc.ld
    -Wl,-Map=${CMAKE_BINARY_DIR}/bin/${name}.map)
  add_custom_command(TARGET ${name} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${name}> ${CMAKE_BINARY_DIR}/bin/${name}.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${name}>)
endfunction()

file(GLOB example_dirs LIST_DIRECTORIES true ${CMAKE_SOURCE_DIR}/examples/*)
foreach(dir IN LISTS example_dirs)
  if(EXISTS ${dir}/CMakeLists.txt)
    add_subdirectory(${dir})
  endif()
endforeach()
