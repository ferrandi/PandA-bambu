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
# cases). Directives, as comment lines in <name>.ll that start with "; " (a misspelled one, or one commented out with
# ";;", is an error):
#   ; PASSES: <opt pipeline>   default: dfConstArg,verify
#   ; ARGS: <extra opt arguments>
#   ; EXPECT: <text>          the output IR contains <text>, after the previous EXPECT
#   ; EXPECT-NOT: <text>      the output IR does not contain <text> between the EXPECT before it and the one after it
#   ; EXPECT-IMPLICIT-NOT: <text>  the output IR does not contain <text> anywhere, as --implicit-check-not of FileCheck
#   ; EXPECT-BLOCK: <label> <text>      the basic block <label> of the output IR contains <text>
#   ; EXPECT-NOT-BLOCK: <label> <text>  the basic block <label> does not contain <text>
#   ; EXPECT-XML: <text>      as EXPECT, on the architecture.xml left by the pass
#   ; EXPECT-XML-NOT: <text>  as EXPECT-NOT, on architecture.xml
#   ; EXPECT-XML-IMPLICIT-NOT: <text>  as EXPECT-IMPLICIT-NOT, on architecture.xml
#   ; EXPECT-ERROR: <text>    opt fails, and as EXPECT on its error output; the other EXPECT directives are not checked
#   ; EXPECT-STDERR: <text>   opt succeeds, and as EXPECT on its error output (the remarks of -panda-transform-remarks)
#   ; EXPECT-STDERR-NOT: <text>  as EXPECT-NOT, on the error output
#   ; EXPECT-STDERR-IMPLICIT-NOT: <text>  as EXPECT-IMPLICIT-NOT, on the error output
# The texts are searched as FileCheck does. The output IR, architecture.xml and the error output have a cursor each: a
# text found moves the cursor of its output after it, and the next one is searched from there. A NOT directive looks
# from the cursor to the next text found, or to the end. The directives on a block look at the whole block and leave the
# cursors where they are. A run of spaces and tabs is equal to one space. {{<regex>}} in a text is a CMake regex, which
# matches inside a line; the rest of the text is literal.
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

# Takes the first line out of the variable TEXT.
macro(_next_line _text _line)
   string(FIND "${${_text}}" "\n" _eol)
   string(SUBSTRING "${${_text}}" 0 ${_eol} ${_line})
   if(_eol EQUAL -1)
      set(${_text} "")
   else()
      math(EXPR _eol "${_eol} + 1")
      string(SUBSTRING "${${_text}}" ${_eol} -1 ${_text})
   endif()
endmacro()

# Sets OUT to the CMake regex of a directive text: what is in {{...}} is a regex, the rest is literal.
function(_text_regex _text _out)
   set(_regex "")
   while(NOT _text STREQUAL "")
      string(FIND "${_text}" "{{" _open)
      string(SUBSTRING "${_text}" 0 ${_open} _literal)
      string(REGEX REPLACE "([][+.*()^$?|\\\\])" "\\\\\\1" _literal "${_literal}")
      string(APPEND _regex "${_literal}")
      if(_open EQUAL -1)
         break()
      endif()
      string(SUBSTRING "${_text}" ${_open} -1 _text)
      string(FIND "${_text}" "}}" _close)
      if(_close EQUAL -1)
         message(FATAL_ERROR "${CASE}: {{ without }}")
      endif()
      math(EXPR _length "${_close} - 2")
      string(SUBSTRING "${_text}" 2 ${_length} _part)
      string(APPEND _regex "(${_part})")
      math(EXPR _close "${_close} + 2")
      string(SUBSTRING "${_text}" ${_close} -1 _text)
   endwhile()
   set(${_out} "${_regex}" PARENT_SCOPE)
endfunction()

# Looks for a directive text in OUTPUT: sets BEGIN and END to the place of the first match, BEGIN to -1 without one.
function(_find_text _output _text _begin _end)
   set(${_begin} -1 PARENT_SCOPE)
   if(NOT _text MATCHES "{{")
      string(FIND "${_output}" "${_text}" _pos)
      string(LENGTH "${_text}" _length)
   else()
      # Line by line, since '.' matches a newline too in CMake.
      _text_regex("${_text}" _regex)
      set(_pos -1)
      set(_line_begin 0)
      while(NOT _output STREQUAL "")
         _next_line(_output _line)
         if(_line MATCHES "${_regex}")
            # CMake gives the text of the match, not its place: the first copy of that text where the regex matches.
            string(LENGTH "${CMAKE_MATCH_0}" _length)
            set(_match "${CMAKE_MATCH_0}")
            string(FIND "${_line}" "${_match}" _skip)
            string(SUBSTRING "${_line}" ${_skip} -1 _tail)
            math(EXPR _pos "${_line_begin} + ${_skip}")
            while(NOT _tail MATCHES "^(${_regex})")
               string(SUBSTRING "${_tail}" 1 -1 _tail)
               string(FIND "${_tail}" "${_match}" _skip)
               string(SUBSTRING "${_tail}" ${_skip} -1 _tail)
               math(EXPR _pos "${_pos} + 1 + ${_skip}")
            endwhile()
            break()
         endif()
         string(LENGTH "${_line}" _line_length)
         math(EXPR _line_begin "${_line_begin} + ${_line_length} + 1")
      endwhile()
   endif()
   if(NOT _pos EQUAL -1)
      math(EXPR _length "${_pos} + ${_length}")
      set(${_begin} ${_pos} PARENT_SCOPE)
      set(${_end} ${_length} PARENT_SCOPE)
   endif()
endfunction()

# Checks the pending NOT directives of STREAM on OUTPUT, the text between two matches, and forgets them.
function(_check_nots _stream _output)
   foreach(_not IN LISTS _nots_${_stream})
      _find_text("${_output}" "${_text_${_not}}" _begin _end)
      if(NOT _begin EQUAL -1)
         string(APPEND _failures "\n  ${_title_${_stream}} contains: ${_text_${_not}}")
      endif()
   endforeach()
   set(_failures "${_failures}" PARENT_SCOPE)
   set(_nots_${_stream} "" PARENT_SCOPE)
endfunction()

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

# The EXPECT directives go, in order, in _key_<n> and _text_<n>: a list would break on a ';' or a '[' in their texts.
file(READ "${CASE}" _content)
set(_passes "dfConstArg,verify")
set(_args ${OPT_ARGS})
set(_expect_error FALSE)
set(_expect_count 0)
while(NOT _content STREQUAL "")
   _next_line(_content _line)
   if(NOT _line MATCHES "^[ \t]*; ([A-Z-]+): (.*)$")
      # A misspelled or commented out directive would be a comment, and its check would never run.
      string(TOUPPER "${_line}" _upper)
      if(_line MATCHES "^[ \t]*;[; \t]*(EXPECT|PASSES|ARGS|CASE)"
         OR _upper MATCHES "^[ \t]*;[; \t]*(EXPECT|PASSES|ARGS|CASE)([-_ ][A-Z_-]*)?[ \t]*:")
         message(FATAL_ERROR "${CASE}: malformed directive, '; <DIRECTIVE>: <text>' is expected: ${_line}")
      endif()
      continue()
   endif()
   set(_key "${CMAKE_MATCH_1}")
   set(_value "${CMAKE_MATCH_2}")
   if(_key STREQUAL "PASSES")
      set(_passes "${_value}")
   elseif(_key STREQUAL "ARGS")
      separate_arguments(_value UNIX_COMMAND "${_value}")
      list(APPEND _args ${_value})
   elseif(_key MATCHES "^EXPECT((-XML|-STDERR)?(-NOT|-IMPLICIT-NOT)?|-BLOCK|-NOT-BLOCK|-ERROR)$")
      string(REGEX REPLACE "[ \t]+" " " _value "${_value}")
      string(STRIP "${_value}" _value)
      if(_value STREQUAL "")
         message(FATAL_ERROR "${CASE}: ${_key} without a text")
      endif()
      if(_key MATCHES "BLOCK$" AND NOT _value MATCHES " ")
         message(FATAL_ERROR "${CASE}: ${_key} without a text, '<label> <text>' is expected")
      endif()
      if(_key STREQUAL "EXPECT-ERROR")
         set(_expect_error TRUE)
      endif()
      math(EXPR _expect_count "${_expect_count} + 1")
      set(_key_${_expect_count} "${_key}")
      set(_text_${_expect_count} "${_value}")
   elseif(_key STREQUAL "CASE")
      # The name of a case of a file with several cases.
   else()
      message(FATAL_ERROR "${CASE}: unknown directive ${_key}")
   endif()
endwhile()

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
set(_ir "")
set(_xml "")
if(_expect_error)
   if(_rc EQUAL 0)
      string(APPEND _failures "\n  opt succeeded, an error was expected")
   endif()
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
      string(APPEND _failures "\n  the verifier rejects the output: ${_verr}")
   endif()
   file(READ "${_out}" _ir)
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
         string(APPEND _failures "\n  opt fails without -panda-transform-remarks: ${_plain_err}")
      else()
         file(STRINGS "${_out}" _with_lines)
         file(STRINGS "${_plain_out}" _plain_lines)
         list(FILTER _with_lines EXCLUDE REGEX "ModuleID = |^source_filename = ")
         list(FILTER _plain_lines EXCLUDE REGEX "ModuleID = |^source_filename = ")
         if(NOT _with_lines STREQUAL _plain_lines)
            string(APPEND _failures "\n  the output IR differs without -panda-transform-remarks (${_plain_out})")
         endif()
         set(_plain_xml "")
         if(EXISTS "${_plain_work}/architecture.xml")
            file(READ "${_plain_work}/architecture.xml" _plain_xml)
         endif()
         if(NOT _xml STREQUAL _plain_xml)
            string(APPEND _failures "\n  architecture.xml differs without -panda-transform-remarks")
         endif()
      endif()
   endif()
endif()

# _full_<stream> is the whole output, _rest_<stream> what follows its cursor, _nots_<stream> the numbers of the NOT
# directives met since the last match.
set(_title_ir "output")
set(_title_xml "architecture.xml")
set(_title_stderr "error output")
foreach(_stream IN ITEMS ir xml stderr)
   string(REGEX REPLACE "[ \t]+" " " _full_${_stream} "${_${_stream}}")
   set(_rest_${_stream} "${_full_${_stream}}")
   set(_nots_${_stream} "")
endforeach()

set(_n 0)
while(_n LESS _expect_count)
   math(EXPR _n "${_n} + 1")
   set(_key "${_key_${_n}}")
   set(_text "${_text_${_n}}")
   if(_expect_error AND NOT _key STREQUAL "EXPECT-ERROR")
      continue()
   endif()
   if(_key MATCHES "BLOCK$")
      # The text of a basic block: from its label to the blank line that ends it.
      string(FIND "${_text}" " " _space)
      string(SUBSTRING "${_text}" 0 ${_space} _label)
      math(EXPR _space "${_space} + 1")
      string(SUBSTRING "${_text}" ${_space} -1 _text)
      string(FIND "${_full_ir}" "\n${_label}:" _start)
      if(_start EQUAL -1)
         string(APPEND _failures "\n  output has no block ${_label}")
         continue()
      endif()
      string(SUBSTRING "${_full_ir}" ${_start} -1 _block)
      string(FIND "${_block}" "\n\n" _end)
      string(SUBSTRING "${_block}" 0 ${_end} _block)
      _find_text("${_block}" "${_text}" _begin _end)
      if(_key STREQUAL "EXPECT-BLOCK" AND _begin EQUAL -1)
         string(APPEND _failures "\n  block ${_label} lacks: ${_text}")
      elseif(_key STREQUAL "EXPECT-NOT-BLOCK" AND NOT _begin EQUAL -1)
         string(APPEND _failures "\n  block ${_label} contains: ${_text}")
      endif()
      continue()
   endif()

   if(_key MATCHES "XML")
      set(_stream xml)
   elseif(_key MATCHES "ERR")
      set(_stream stderr)
   else()
      set(_stream ir)
   endif()
   if(_key MATCHES "IMPLICIT-NOT$")
      _find_text("${_full_${_stream}}" "${_text}" _begin _end)
      if(NOT _begin EQUAL -1)
         string(APPEND _failures "\n  ${_title_${_stream}} contains: ${_text}")
      endif()
      continue()
   endif()
   if(_key MATCHES "NOT$")
      list(APPEND _nots_${_stream} ${_n})
      continue()
   endif()
   _find_text("${_rest_${_stream}}" "${_text}" _begin _end)
   if(NOT _begin EQUAL -1)
      string(SUBSTRING "${_rest_${_stream}}" 0 ${_begin} _gap)
      _check_nots(${_stream} "${_gap}")
      string(SUBSTRING "${_rest_${_stream}}" ${_end} -1 _rest_${_stream})
   else()
      # The cursor stays, to report the other failures too; the place where the NOT directives look is not known.
      set(_nots_${_stream} "")
      _find_text("${_full_${_stream}}" "${_text}" _begin _end)
      if(_begin EQUAL -1)
         string(APPEND _failures "\n  ${_title_${_stream}} lacks: ${_text}")
      else()
         string(APPEND _failures "\n  ${_title_${_stream}} has it only before the end of the previous match: ${_text}")
      endif()
   endif()
endwhile()
foreach(_stream IN ITEMS ir xml stderr)
   _check_nots(${_stream} "${_rest_${_stream}}")
endforeach()

if(NOT _failures STREQUAL "")
   message(FATAL_ERROR "${_name}:${_failures}\n--- opt stderr ---\n${_stderr}")
endif()
message(STATUS "${_name}: passed")
