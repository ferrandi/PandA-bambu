# Runs passes of the customSROA plugin (DFConstArgPass by default) on IR cases and checks the result.
#
#   cmake -DOPT=<opt> -DPLUGIN=<opt_plugin_customSROA.so> -DCASE=<dir>/<name>.ll -DWORK=<dir> -P run_ir_case.cmake
#
# A file may hold several cases, each a whole module that starts with a line "; CASE: <case name>": the text before
# the first one is put in front of each case, and each case runs on its own, in WORK/<case name>.
#
# OPT_ARGS, optional, holds opt arguments for the case and for the verifier run, such as -opaque-pointers=0 to read
# typed pointers with LLVM 16 as bambu does.
#
# <name>.xml, when it exists, is copied to WORK/architecture.xml before the run (for each case of a file of several
# cases). Directives, as comments in <name>.ll:
#   ; PASSES: <opt pipeline>   default: dfConstArg,verify
#   ; ARGS: <extra opt arguments>
#   ; EXPECT: <text>          the output IR contains <text>
#   ; EXPECT-NOT: <text>      the output IR does not contain <text>
#   ; EXPECT-BLOCK: <label> <text>      the basic block <label> of the output IR contains <text>
#   ; EXPECT-NOT-BLOCK: <label> <text>  the basic block <label> does not contain <text>
#   ; EXPECT-XML: <text>      the architecture.xml left by the pass contains <text>
#   ; EXPECT-XML-NOT: <text>  same, does not contain <text>
#   ; EXPECT-ERROR: <text>    opt fails and its error output contains <text>
#   ; EXPECT-STDERR: <text>   opt succeeds and its error output contains <text> (the remarks of -panda-transform-remarks)
#   ; EXPECT-STDERR-NOT: <text>  opt succeeds and its error output does not contain <text>
# When the arguments hold -panda-transform-remarks, opt runs a second time without it, in WORK/no_remarks, and both its
# output IR (but the ModuleID and source_filename lines) and its architecture.xml must be the same: the remarks must
# not change what the passes do.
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

# Several cases: run this script on each one, and report the cases that fail.
file(READ "${CASE}" _content)
# A newline in front, so that a case on the first line is found like the others.
string(FIND "\n${_content}" "\n; CASE: " _first)
if(NOT _first EQUAL -1 AND NOT IR_CASE_SECTION)
   string(SUBSTRING "${_content}" 0 ${_first} _preamble)
   string(SUBSTRING "${_content}" ${_first} -1 _rest)
   set(_case_failures "")
   set(_case_count 0)
   while(NOT _rest STREQUAL "")
      string(FIND "${_rest}" "\n; CASE: " _next)
      if(_next EQUAL -1)
         set(_section "${_rest}")
         set(_rest "")
      else()
         math(EXPR _next "${_next} + 1")
         string(SUBSTRING "${_rest}" 0 ${_next} _section)
         string(SUBSTRING "${_rest}" ${_next} -1 _rest)
      endif()
      if(NOT _section MATCHES "^; CASE: ([A-Za-z0-9_]+)")
         message(FATAL_ERROR "${CASE}: a case without a name")
      endif()
      set(_case "${CMAKE_MATCH_1}")
      math(EXPR _case_count "${_case_count} + 1")
      file(MAKE_DIRECTORY "${WORK}/${_case}")
      file(WRITE "${WORK}/${_case}/${_case}.ll" "${_preamble}${_section}")
      if(EXISTS "${_dir}/${_name}.xml")
         configure_file("${_dir}/${_name}.xml" "${WORK}/${_case}/${_case}.xml" COPYONLY)
      endif()
      execute_process(
         COMMAND "${CMAKE_COMMAND}" "-DOPT=${OPT}" "-DPLUGIN=${PLUGIN}" "-DOPT_ARGS=${OPT_ARGS}"
                 "-DCASE=${WORK}/${_case}/${_case}.ll"
                 "-DWORK=${WORK}/${_case}/run" -DIR_CASE_SECTION=ON -P "${CMAKE_CURRENT_LIST_FILE}"
         RESULT_VARIABLE _case_rc
         OUTPUT_VARIABLE _case_out
         ERROR_VARIABLE _case_err)
      if(NOT _case_rc EQUAL 0)
         string(APPEND _case_failures "${_case_out}${_case_err}")
      endif()
   endwhile()
   if(_case_failures)
      message(FATAL_ERROR "${_name}: failing cases\n${_case_failures}")
   endif()
   message(STATUS "${_name}: ${_case_count} cases passed")
   return()
endif()
if(EXISTS "${_dir}/${_name}.xml")
   configure_file("${_dir}/${_name}.xml" "${WORK}/architecture.xml" COPYONLY)
endif()

# The directives start with ';', the CMake list separator: replace it before splitting the lines.
file(READ "${CASE}" _content)
string(REPLACE ";" "@SEMI@" _content "${_content}")
string(REGEX MATCHALL "@SEMI@ [A-Z-]+: [^\n]*" _lines "${_content}")
set(_passes "dfConstArg,verify")
set(_args ${OPT_ARGS})
set(_expect "")
set(_expect_not "")
set(_expect_block "")
set(_expect_not_block "")
set(_expect_xml "")
set(_expect_xml_not "")
set(_expect_error "")
set(_expect_stderr "")
set(_expect_stderr_not "")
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
   elseif(_key STREQUAL "EXPECT-BLOCK")
      list(APPEND _expect_block "${_value}")
   elseif(_key STREQUAL "EXPECT-NOT-BLOCK")
      list(APPEND _expect_not_block "${_value}")
   elseif(_key STREQUAL "EXPECT-XML")
      list(APPEND _expect_xml "${_value}")
   elseif(_key STREQUAL "EXPECT-XML-NOT")
      list(APPEND _expect_xml_not "${_value}")
   elseif(_key STREQUAL "EXPECT-ERROR")
      list(APPEND _expect_error "${_value}")
   elseif(_key STREQUAL "EXPECT-STDERR")
      list(APPEND _expect_stderr "${_value}")
   elseif(_key STREQUAL "EXPECT-STDERR-NOT")
      list(APPEND _expect_stderr_not "${_value}")
   elseif(_key STREQUAL "CASE")
      # The name of a case of a file with several cases.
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
   # Without the plugin: the options of the plugin are left out.
   set(_verify_args ${OPT_ARGS})
   list(FILTER _verify_args EXCLUDE REGEX "^-panda-")
   execute_process(COMMAND "${OPT}" ${_verify_args} -passes=verify -disable-output "${_out}"
                   RESULT_VARIABLE _vrc ERROR_VARIABLE _verr)
   if(NOT _vrc EQUAL 0)
      list(APPEND _failures "the verifier rejects the output: ${_verr}")
   endif()
   file(READ "${_out}" _ir)
   set(_xml "")
   if(EXISTS "${WORK}/architecture.xml")
      file(READ "${WORK}/architecture.xml" _xml)
   endif()
   if("-panda-transform-remarks" IN_LIST _args)
      set(_plain_args ${_args})
      list(REMOVE_ITEM _plain_args "-panda-transform-remarks")
      set(_plain_work "${WORK}/no_remarks")
      file(MAKE_DIRECTORY "${_plain_work}")
      if(EXISTS "${_dir}/${_name}.xml")
         configure_file("${_dir}/${_name}.xml" "${_plain_work}/architecture.xml" COPYONLY)
      endif()
      set(_plain_out "${_plain_work}/${_name}.out.ll")
      execute_process(
         COMMAND "${OPT}" "-load=${PLUGIN}" "-load-pass-plugin=${PLUGIN}" "-passes=${_passes}"
                 "-panda-outputdir-csroa=${_plain_work}" "-panda-TFN-csroa=top" ${_plain_args} -S -o "${_plain_out}"
                 "${CASE}"
         RESULT_VARIABLE _plain_rc
         ERROR_VARIABLE _plain_err)
      if(NOT _plain_rc EQUAL 0)
         list(APPEND _failures "opt fails without -panda-transform-remarks: ${_plain_err}")
      else()
         file(STRINGS "${_out}" _with_lines)
         file(STRINGS "${_plain_out}" _plain_lines)
         list(FILTER _with_lines EXCLUDE REGEX "ModuleID = |^source_filename = ")
         list(FILTER _plain_lines EXCLUDE REGEX "ModuleID = |^source_filename = ")
         if(NOT _with_lines STREQUAL _plain_lines)
            list(APPEND _failures "the output IR differs without -panda-transform-remarks (${_plain_out})")
         endif()
         set(_plain_xml "")
         if(EXISTS "${_plain_work}/architecture.xml")
            file(READ "${_plain_work}/architecture.xml" _plain_xml)
         endif()
         if(NOT _xml STREQUAL _plain_xml)
            list(APPEND _failures "architecture.xml differs without -panda-transform-remarks")
         endif()
      endif()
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
   # The text of a basic block: from its label to the blank line that ends it.
   foreach(_kind IN ITEMS block not_block)
      foreach(_spec IN LISTS _expect_${_kind})
         string(FIND "${_spec}" " " _space)
         string(SUBSTRING "${_spec}" 0 ${_space} _label)
         math(EXPR _space "${_space} + 1")
         string(SUBSTRING "${_spec}" ${_space} -1 _text)
         string(FIND "${_ir}" "\n${_label}:" _start)
         if(_start EQUAL -1)
            list(APPEND _failures "output has no block ${_label}")
            continue()
         endif()
         string(SUBSTRING "${_ir}" ${_start} -1 _block)
         string(FIND "${_block}" "\n\n" _end)
         if(NOT _end EQUAL -1)
            string(SUBSTRING "${_block}" 0 ${_end} _block)
         endif()
         string(FIND "${_block}" "${_text}" _pos)
         if(_kind STREQUAL "block" AND _pos EQUAL -1)
            list(APPEND _failures "block ${_label} lacks: ${_text}")
         elseif(_kind STREQUAL "not_block" AND NOT _pos EQUAL -1)
            list(APPEND _failures "block ${_label} contains: ${_text}")
         endif()
      endforeach()
   endforeach()
   # The directives cannot hold a ';': @SEMI@ stands for it, as in the directive lines read above.
   string(REPLACE ";" "@SEMI@" _err "${_stderr}")
   foreach(_text IN LISTS _expect_stderr)
      string(FIND "${_err}" "${_text}" _pos)
      if(_pos EQUAL -1)
         list(APPEND _failures "error output lacks: ${_text}")
      endif()
   endforeach()
   foreach(_text IN LISTS _expect_stderr_not)
      string(FIND "${_err}" "${_text}" _pos)
      if(NOT _pos EQUAL -1)
         list(APPEND _failures "error output contains: ${_text}")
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
