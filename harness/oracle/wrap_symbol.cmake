# wrap_symbol.cmake - make a copy of libatari800.a that gives the effect of
# "ld --wrap=POKEY_GetByte --wrap=SIO_Handler" (RANDOM record, SIO patch
# cycles) for a linker that has no --wrap (zig 0.17.1 for Windows ignores
# it). atari800 is not changed: only a copy of the archive in the build
# folder.
#
#   pokey.obj:  definition POKEY_GetByte -> __real_POKEY_GetByte
#   memory.obj: reference  POKEY_GetByte -> __wrap_POKEY_GetByte
#   sio.obj:    definition SIO_Handler   -> __real_SIO_Handler
#   esc.obj:    reference  SIO_Handler   -> __wrap_SIO_Handler
#
# memory.obj is the only object that refers to POKEY_GetByte, and esc.obj
# the only object that refers to SIO_Handler. Calls inside the defining
# object stay on the real function, as with GNU --wrap, which wraps only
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
_sally_run("${AR}" x "${LIB_OUT}.tmp" pokey.obj memory.obj sio.obj esc.obj)
foreach(_o pokey.obj memory.obj sio.obj esc.obj)
  if(NOT EXISTS "${WORK}/${_o}")
    message(FATAL_ERROR "wrap_symbol.cmake: ${_o} is not in ${LIB_IN}")
  endif()
endforeach()
_sally_run("${OBJCOPY}" --redefine-sym POKEY_GetByte=__real_POKEY_GetByte pokey.obj)
_sally_run("${OBJCOPY}" --redefine-sym POKEY_GetByte=__wrap_POKEY_GetByte memory.obj)
_sally_run("${OBJCOPY}" --redefine-sym SIO_Handler=__real_SIO_Handler sio.obj)
_sally_run("${OBJCOPY}" --redefine-sym SIO_Handler=__wrap_SIO_Handler esc.obj)
set(_objs pokey.obj memory.obj sio.obj esc.obj)
# WRAP_ANTIC (sp_oracle_trace only): also ANTIC_GetByte, for the VCOUNT log
# of the instruction compare. memory.obj is the CPU path that calls it; the
# monitor (monitor.obj, not used) keeps the real function.
if(WRAP_ANTIC)
  _sally_run("${AR}" x "${LIB_OUT}.tmp" antic.obj monitor.obj)
  _sally_run("${OBJCOPY}" --redefine-sym ANTIC_GetByte=__real_ANTIC_GetByte antic.obj)
  _sally_run("${OBJCOPY}" --redefine-sym ANTIC_GetByte=__real_ANTIC_GetByte monitor.obj)
  _sally_run("${OBJCOPY}" --redefine-sym ANTIC_GetByte=__wrap_ANTIC_GetByte memory.obj)
  list(APPEND _objs antic.obj monitor.obj)
endif()
_sally_run("${AR}" r "${LIB_OUT}.tmp" ${_objs})
file(RENAME "${LIB_OUT}.tmp" "${LIB_OUT}")
