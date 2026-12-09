# Runs one pass of the customSROA plugin (DFConstArgPass by default) on one IR case and checks the result.
#
#   cmake -DOPT=<opt> -DPLUGIN=<opt_plugin_customSROA.so> -DCASE=<dir>/<name>.ll -DWORK=<dir> -P run_case.cmake
#
# <name>.xml is copied to WORK/architecture.xml and <name>.implicit_copies.txt to WORK/implicit_copies.txt before
# the run, when they exist. Directives, as comments in <name>.ll:
#   ; PASSES: <opt pipeline>   default: dfConstArg,verify
#   ; ARGS: <extra opt arguments>
#   ; EXPECT: <text>          the output IR contains <text>
#   ; EXPECT-NOT: <text>      the output IR does not contain <text>
#   ; EXPECT-XML: <text>      the architecture.xml left by the pass contains <text>
#   ; EXPECT-XML-NOT: <text>  same, does not contain <text>
#   ; EXPECT-ERROR: <text>    opt fails and its error output contains <text>
# Otherwise opt must succeed, and the output must also pass the verifier in a separate opt run.
cmake_minimum_required(VERSION 3.16)

foreach(_var OPT PLUGIN CASE WORK)
   if(NOT DEFINED ${_var})
      message(FATAL_ERROR "${_var} is not set")
   endif()
endforeach()

get_filename_component(_dir "${CASE}" DIRECTORY)
get_filename_component(_name "${CASE}" NAME_WE)
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
if(EXISTS "${_dir}/${_name}.xml")
   configure_file("${_dir}/${_name}.xml" "${WORK}/architecture.xml" COPYONLY)
endif()
if(EXISTS "${_dir}/${_name}.implicit_copies.txt")
   configure_file("${_dir}/${_name}.implicit_copies.txt" "${WORK}/implicit_copies.txt" COPYONLY)
endif()

# The directives start with ';', the CMake list separator: replace it before splitting the lines.
file(READ "${CASE}" _content)
string(REPLACE ";" "@SEMI@" _content "${_content}")
string(REGEX MATCHALL "@SEMI@ [A-Z-]+: [^\n]*" _lines "${_content}")
set(_passes "dfConstArg,verify")
set(_args "")
set(_expect "")
set(_expect_not "")
set(_expect_xml "")
set(_expect_xml_not "")
set(_expect_error "")
foreach(_line IN LISTS _lines)
   string(REGEX MATCH "^@SEMI@ ([A-Z-]+): (.*)$" _ "${_line}")
   set(_key "${CMAKE_MATCH_1}")
   set(_value "${CMAKE_MATCH_2}")
   if(_key STREQUAL "PASSES")
      set(_passes "${_value}")
   elseif(_key STREQUAL "ARGS")
      separate_arguments(_value UNIX_COMMAND "${_value}")
      list(APPEND _args ${_value})
   elseif(_key STREQUAL "EXPECT")
      list(APPEND _expect "${_value}")
   elseif(_key STREQUAL "EXPECT-NOT")
      list(APPEND _expect_not "${_value}")
   elseif(_key STREQUAL "EXPECT-XML")
      list(APPEND _expect_xml "${_value}")
   elseif(_key STREQUAL "EXPECT-XML-NOT")
      list(APPEND _expect_xml_not "${_value}")
   elseif(_key STREQUAL "EXPECT-ERROR")
      list(APPEND _expect_error "${_value}")
   else()
      message(FATAL_ERROR "${CASE}: unknown directive ${_key}")
   endif()
endforeach()

set(_out "${WORK}/${_name}.out.ll")
# A fatal error of opt-13 prints a stack trace: do not spend seconds symbolizing it.
set(ENV{LLVM_DISABLE_SYMBOLIZATION} 1)
execute_process(
   COMMAND "${OPT}" "-load=${PLUGIN}" "-load-pass-plugin=${PLUGIN}" "-passes=${_passes}"
           "-panda-outputdir-csroa=${WORK}" "-panda-TFN-csroa=top" ${_args} -S -o "${_out}" "${CASE}"
   RESULT_VARIABLE _rc
   OUTPUT_VARIABLE _stdout
   ERROR_VARIABLE _stderr)

set(_failures "")
if(_expect_error)
   if(_rc EQUAL 0)
      list(APPEND _failures "opt succeeded, an error was expected")
   endif()
   foreach(_text IN LISTS _expect_error)
      string(FIND "${_stderr}" "${_text}" _pos)
      if(_pos EQUAL -1)
         list(APPEND _failures "error output lacks: ${_text}")
      endif()
   endforeach()
else()
   if(NOT _rc EQUAL 0)
      message(FATAL_ERROR "${_name}: opt failed (${_rc})\n${_stdout}\n${_stderr}")
   endif()
   # A second, plugin-free run of the verifier on the printed module.
   execute_process(COMMAND "${OPT}" -passes=verify -disable-output "${_out}"
                   RESULT_VARIABLE _vrc ERROR_VARIABLE _verr)
   if(NOT _vrc EQUAL 0)
      list(APPEND _failures "the verifier rejects the output: ${_verr}")
   endif()
   file(READ "${_out}" _ir)
   set(_xml "")
   if(EXISTS "${WORK}/architecture.xml")
      file(READ "${WORK}/architecture.xml" _xml)
   endif()
   foreach(_text IN LISTS _expect)
      string(FIND "${_ir}" "${_text}" _pos)
      if(_pos EQUAL -1)
         list(APPEND _failures "output lacks: ${_text}")
      endif()
   endforeach()
   foreach(_text IN LISTS _expect_not)
      string(FIND "${_ir}" "${_text}" _pos)
      if(NOT _pos EQUAL -1)
         list(APPEND _failures "output contains: ${_text}")
      endif()
   endforeach()
   foreach(_text IN LISTS _expect_xml)
      string(FIND "${_xml}" "${_text}" _pos)
      if(_pos EQUAL -1)
         list(APPEND _failures "architecture.xml lacks: ${_text}")
      endif()
   endforeach()
   foreach(_text IN LISTS _expect_xml_not)
      string(FIND "${_xml}" "${_text}" _pos)
      if(NOT _pos EQUAL -1)
         list(APPEND _failures "architecture.xml contains: ${_text}")
      endif()
   endforeach()
endif()

if(_failures)
   string(REPLACE ";" "\n  " _failures "${_failures}")
   message(FATAL_ERROR "${_name}:\n  ${_failures}\n--- opt stderr ---\n${_stderr}")
endif()
message(STATUS "${_name}: passed")
