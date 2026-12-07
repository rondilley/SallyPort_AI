# wrap_symbol.cmake - make a copy of libatari800.a that gives the effect of
# "ld --wrap=POKEY_GetByte" (RANDOM record) for a linker that has no --wrap (zig 0.17.1
# for Windows ignores it). atari800 is not changed: only a copy of the
# archive in the build folder.
#
#   pokey.obj:  definition POKEY_GetByte -> __real_POKEY_GetByte
#   memory.obj: reference  POKEY_GetByte -> __wrap_POKEY_GetByte
#
# memory.obj is the only object that refers to POKEY_GetByte. Calls inside
# pokey.obj stay on the real function, as with GNU --wrap, which wraps only
# undefined references.
#
#   cmake -DLIB_IN=<libatari800.a> -DLIB_OUT=<copy.a> -DWORK=<folder>
#         -DAR=<ar> -DOBJCOPY=<objcopy> -P wrap_symbol.cmake

foreach(_v LIB_IN LIB_OUT WORK AR OBJCOPY)
  if(NOT ${_v})
    message(FATAL_ERROR "wrap_symbol.cmake: ${_v} is not set")
  endif()
endforeach()

function(_sally_run)
  execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${WORK}"
                  RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "wrap_symbol.cmake: ${ARGN} failed (${_rc}): ${_out}")
  endif()
endfunction()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
file(COPY_FILE "${LIB_IN}" "${LIB_OUT}.tmp")
_sally_run("${AR}" x "${LIB_OUT}.tmp" pokey.obj memory.obj)
foreach(_o pokey.obj memory.obj)
  if(NOT EXISTS "${WORK}/${_o}")
    message(FATAL_ERROR "wrap_symbol.cmake: ${_o} is not in ${LIB_IN}")
  endif()
endforeach()
_sally_run("${OBJCOPY}" --redefine-sym POKEY_GetByte=__real_POKEY_GetByte pokey.obj)
_sally_run("${OBJCOPY}" --redefine-sym POKEY_GetByte=__wrap_POKEY_GetByte memory.obj)
_sally_run("${AR}" r "${LIB_OUT}.tmp" pokey.obj memory.obj)
file(RENAME "${LIB_OUT}.tmp" "${LIB_OUT}")
