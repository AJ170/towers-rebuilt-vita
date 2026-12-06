# The translated Xbox shaders (67 vertex, 28 pixel) and their test expectations, made at build time
# from the user's own Default.xbe by tools/xbox/vertex_shaders.py and pixel_shaders.py into
# <build>/shaders/xbox - they are made from the game, so they are never kept in git.
#
#   LOTR_XBE      the Xbox disc's Default.xbe (default: <project>/disc/xbox/Default.xbe)
#   LOTR_PYTHON   Python 3 (found on the PATH)
#
# Sets XBOX_SHADER_DIR and XBOX_SHADER_FILES (the 95 .vert / .frag files) and the target
# xbox_shaders; the files are OUTPUTs of a rule here, so anything listing them waits for them.

set(LOTR_XBE "${CMAKE_SOURCE_DIR}/disc/xbox/Default.xbe" CACHE FILEPATH
    "The Xbox disc's Default.xbe: the translated Xbox shaders are made from it at build time")
find_program(LOTR_PYTHON NAMES python3 python DOC "Python 3, to make the Xbox shaders")
if(NOT EXISTS "${LOTR_XBE}")
  message(WARNING "The Xbox disc's Default.xbe was not found at ${LOTR_XBE}: the Xbox shaders cannot be "
                  "made, so the build will stop there. Copy the disc's files to disc/xbox/ in the project, "
                  "or give its place with -DLOTR_XBE=<path to Default.xbe>.")
endif()

set(XBOX_SHADER_DIR ${CMAKE_BINARY_DIR}/shaders/xbox)
set(XBOX_SHADER_FILES)
foreach(i RANGE 0 66)
  if(i LESS 10)
    set(n 0${i})
  else()
    set(n ${i})
  endif()
  list(APPEND XBOX_SHADER_FILES ${XBOX_SHADER_DIR}/xbox_vs_${n}.vert)
endforeach()
foreach(i RANGE 0 27)
  if(i LESS 10)
    set(n 0${i})
  else()
    set(n ${i})
  endif()
  list(APPEND XBOX_SHADER_FILES ${XBOX_SHADER_DIR}/xbox_ps_${n}.frag)
endforeach()

add_custom_command(
  OUTPUT ${XBOX_SHADER_FILES} ${XBOX_SHADER_DIR}/xbox_vs_expect.txt ${XBOX_SHADER_DIR}/xbox_ps_expect.txt
  COMMAND ${CMAKE_COMMAND} -DXBE=${LOTR_XBE} -DPYTHON=${LOTR_PYTHON} -DOUT=${XBOX_SHADER_DIR}
          -DTOOLS=${CMAKE_SOURCE_DIR}/tools/xbox -P ${CMAKE_SOURCE_DIR}/tools/xbox/make_shaders.cmake
  DEPENDS ${CMAKE_SOURCE_DIR}/tools/xbox/vertex_shaders.py ${CMAKE_SOURCE_DIR}/tools/xbox/pixel_shaders.py
          ${CMAKE_SOURCE_DIR}/tools/xbox/make_shaders.cmake
  COMMENT "Making the Xbox shaders from ${LOTR_XBE}"
  VERBATIM)
add_custom_target(xbox_shaders DEPENDS ${XBOX_SHADER_FILES})
