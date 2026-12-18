cmake_minimum_required(VERSION 3.22)
include("${CMAKE_CURRENT_LIST_DIR}/source_assertions.cmake")

set(formatted [=[
hal_status_t connect(void) {
  return hid_host_connect (
      s_candidate_address,
      HID_PROTOCOL_MODE_REPORT,
      & hid_cid);
}
]=])

if(NEGATIVE STREQUAL empty)
    source_has_fragment(found formatted "   ")
    return()
elseif(NEGATIVE STREQUAL missing)
    source_fragment_position(at formatted "missing_call()")
    return()
elseif(NEGATIVE STREQUAL decoy)
    set(script "#!/bin/sh\nlegacy_stage() {\n    run\n}\n")
    shell_function_body(body script stage)
    return()
elseif(NEGATIVE STREQUAL unterminated)
    set(code "void open(void) {\n  if (ready) {\n    run();\n}\n")
    source_function_body(body code "void open(void)")
    return()
endif()

require_fragments(formatted "hid_host_connect(s_candidate_address, HID_PROTOCOL_MODE_REPORT, &hid_cid)")
forbid_fragments(formatted "HID_PROTOCOL_MODE_BOOT")
set(command [=[command("DISC OVER")]=])
forbid_fragments(command [=[command("DISCOVER")]=] [=[command("DISC  OVER")]=])
require_fragments(command [=[command("DISC OVER")]=])
source_fragment_position(at formatted "return hid_host_connect(")
if(NOT at GREATER 0)
    message(FATAL_ERROR "Unexpected return position ${at}")
endif()
source_section(body formatted "hal_status_t connect(void)" "}")
require_fragments(body "return hid_host_connect(")
forbid_fragments(body "hal_status_t" "}")
set(escaped [=[if (v[4] != ' ') f("a \"b c\" | $.*^+?[]()");]=])
require_fragments(escaped [=[if(v[4]!=' ') f("a \"b c\" | $.*^+?[]()");]=])
forbid_fragments(escaped [=[f("a \"b  c\" | $.*^+?[]()")]=])
set(repeated "end open( ) value; end open() end")
source_section(body repeated "open()" "end")
if(NOT body STREQUAL " value; ")
    message(FATAL_ERROR "Section boundaries shifted: ${body}")
endif()

# Only a function defined at the start of a line counts, and its body ends
# at the closing brace of the function, not of the first nested block.
set(script "#!/bin/sh\nlegacy_stage() {\n    decoy\n}\n\n")
string(APPEND script "stage() {\n    if true; then\n        real\n    fi\n}\nnext() {\n    later\n}\n")
shell_function_body(body script stage)
if(NOT body STREQUAL "    if true; then\n        real\n    fi")
    message(FATAL_ERROR "Unexpected shell function body: ${body}")
endif()
set(code [=[
bool start(int value);
static void other(void) { prepare(); }
bool start(int value) {
  if (value) {
    return run();
  }
  return false;
}
void after(void) { later(); }
]=])
source_function_body(body code "bool start(int value)")
if(NOT body STREQUAL "{\n  if (value) {\n    return run();\n  }\n  return false;\n}")
    message(FATAL_ERROR "Unexpected function body: ${body}")
endif()

foreach(case IN ITEMS empty missing decoy unterminated)
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DNEGATIVE=${case}" -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE code ERROR_VARIABLE error)
    if(code STREQUAL "0" OR
       (case STREQUAL empty AND NOT error MATCHES "source fragment must not be empty") OR
       (case STREQUAL missing AND NOT error MATCHES "is missing missing_call") OR
       (case STREQUAL decoy AND NOT error MATCHES "script has no stage[(][)]") OR
       (case STREQUAL unterminated AND NOT error MATCHES "code has an unterminated body for void open"))
        message(FATAL_ERROR "Expected ${case} fragment to fail: ${error}")
    endif()
endforeach()
