# cmake -DXBE=<Default.xbe> -DPYTHON=<python> -DOUT=<folder> -DTOOLS=<tools/xbox> -P make_shaders.cmake
# The build's step that makes the translated Xbox shaders (tools/xbox/shaders.cmake).

if(NOT EXISTS "${XBE}")
  message(FATAL_ERROR "\n"
    "The Xbox shaders are made from the Xbox disc's Default.xbe, which was not found at\n"
    "  ${XBE}\n"
    "Copy the Xbox disc's files to disc/xbox/ in the project (so that disc/xbox/Default.xbe exists),\n"
    "or tell cmake where it is:  cmake -DLOTR_XBE=<path to Default.xbe> <build folder>\n")
endif()
if(NOT PYTHON)
  message(FATAL_ERROR "\nPython 3 is needed to make the Xbox shaders, and none was found on the PATH\n"
    "(give one with -DLOTR_PYTHON=<path to python>).\n")
endif()
file(MAKE_DIRECTORY "${OUT}")
foreach(kind vertex pixel)
  if(kind STREQUAL "vertex")
    set(expect "${OUT}/xbox_vs_expect.txt")
  else()
    set(expect "${OUT}/xbox_ps_expect.txt")
  endif()
  execute_process(COMMAND "${PYTHON}" -I "${TOOLS}/${kind}_shaders.py" "${XBE}" "${OUT}" --expect "${expect}"
                  RESULT_VARIABLE r)
  if(NOT r EQUAL 0)
    message(FATAL_ERROR "\nMaking the Xbox ${kind} shaders from ${XBE} failed (is it the game's Default.xbe?)\n")
  endif()
endforeach()
