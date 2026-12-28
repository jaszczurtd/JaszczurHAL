# Exercise actual Git hooks on a disposable index. Only the generator and
# formatter are fixtures. Normalization and message checks use the built jh.
cmake_minimum_required(VERSION 3.22)
if(NOT EXISTS "${JH}" OR NOT JH_WORK OR NOT IS_DIRECTORY "${JH_HAL_SOURCE}/.githooks")
  message(FATAL_ERROR "Pass JH, JH_HAL_SOURCE and JH_WORK")
endif()
find_program(git_program git REQUIRED)
file(REMOVE_RECURSE "${JH_WORK}")
set(repo "${JH_WORK}/repo")
set(bin "${JH_WORK}/bin")
file(MAKE_DIRECTORY "${repo}/scripts" "${repo}/tools/jh" "${bin}")
file(COPY "${JH_HAL_SOURCE}/.githooks" "${JH_HAL_SOURCE}/.gitattributes"
  DESTINATION "${repo}" USE_SOURCE_PERMISSIONS)
foreach(name IN ITEMS GIT_DIR GIT_INDEX_FILE GIT_WORK_TREE GIT_COMMON_DIR
    JH_DEPENDENCY_ROOT JH_OUTPUT_ROOT JH_JHBASE_DIR)
  unset(ENV{${name}})
endforeach()
# Git for Windows runs these shell fixtures with the same shell as the hooks.
function(tool name content)
  file(WRITE "${bin}/${name}" "#!/bin/sh\nset -eu\n${content}")
  file(CHMOD "${bin}/${name}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endfunction()
tool(clang-format [=[
case "$1" in
  -i) grep -q "// formatted" "$2" || echo "// formatted" >> "$2";;
  --assume-filename=*) cat; echo "// formatted";;
  *) exit 2;;
esac
]=])
tool(bootstrap [=[
root=${1#-DJH_ROOT=}
result=${2#-DJH_RESULT_FILE=}
grep -q "int staged_tool;" "$root/tools/jh/staged.c"
# The checkouts follow the pins of the working tree.
pin=third_party/jhbase_version.conf
if [ -f "$root/$pin" ] && ! cmp -s "$root/$pin" "$JH_DEPENDENCY_ROOT/$pin"; then
  echo "Wrong revision in third_party/jhbase. Run scripts/ensure_jhbase.sh" >&2
  exit 1
fi
printf "%s\n" "$JH_EXECUTABLE" > "$result"
]=])
tool(fake-jh [=[
if [ "$1" != generate ]; then exec "$REAL_JH" "$@"; fi
test "$2" = all && test "$3" = --root && test "$5" = --write && test "$6" = --report-file || exit 10
root=$4
report=$7
git -C "$root" ls-files --cached | grep -qx '.gitattributes'
test "$JH_DEPENDENCY_ROOT" = "$JH_EXECUTABLE_ROOT_EXPECTED"
test "$JH_OUTPUT_ROOT" = "$JH_DEPENDENCY_ROOT/.build/host-tools"
test -z "${JH_JHBASE_DIR+x}"
if [ -f "$root/layout.h" ] && grep -q formatted "$root/layout.h"; then exit 13; fi
cd "$root"
count=0
paths='  (none)'
if [ -f config.txt ]; then
  if ! cmp -s config.txt generated.txt; then
    cp config.txt generated.txt
    count=1
  elif [ -n "${JH_STUB_MODE_ONLY:-}" ]; then
    chmod 600 generated.txt
    count=1
  fi
fi
if [ "$count" = 1 ]; then paths='  - generated.txt'; fi
printf 'Mode: write\nGenerated artifacts changed: %d\n%s\n' "$count" "$paths" > "$report"
]=])
tool(python3 "exit 91\n")
if(WIN32)
  set(ENV{PATH} "${bin};$ENV{PATH}")
else()
  set(ENV{PATH} "${bin}:$ENV{PATH}")
endif()
set(ENV{JH_COMPONENT_PYTHON} "${bin}/python3")
set(ENV{JH_VSCODE_PYTHON} "${bin}/python3")
set(ENV{REAL_JH} "${JH}")
set(ENV{JH_EXECUTABLE} "${bin}/fake-jh")
set(ENV{JH_EXECUTABLE_ROOT} "${repo}")
set(ENV{JH_EXECUTABLE_ROOT_EXPECTED} "${repo}")
# put(<file> <data>): writes <data> byte for byte. On Windows, file(WRITE)
# writes each LF as CRLF; file(CONFIGURE) writes the line ends of one style,
# so <data> is empty or ends every line, the last one included, with CRLF
# only or with LF only.
function(put file data)
  set(style UNIX)
  if(data MATCHES "\r\n")
    set(style CRLF)
  endif()
  file(CONFIGURE OUTPUT "${file}" CONTENT "${data}" @ONLY NEWLINE_STYLE ${style})
endfunction()
function(git expected)
  execute_process(COMMAND "${git_program}" -c user.name=test -c user.email=t@t
      -c commit.gpgsign=false ${ARGN} WORKING_DIRECTORY "${repo}"
    RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 40)
  if(NOT code MATCHES "^[0-9]+$" OR
      (expected STREQUAL "ok" AND NOT code EQUAL 0) OR
      (expected STREQUAL "fail" AND code EQUAL 0))
    message(FATAL_ERROR "git ${ARGN} returned ${code} (expected ${expected})\n${out}\n${err}")
  endif()
  set(stdout "${out}" PARENT_SCOPE)
  set(stderr "${err}" PARENT_SCOPE)
endfunction()
function(stage name data)
  put("${repo}/${name}" "${data}")
  git(ok add -- "${name}")
endfunction()
function(commit)
  git(ok commit -q -m "feat: probe" ${ARGN})
  set(diagnostic "${stderr}" PARENT_SCOPE)
endfunction()
function(blocked reason)
  git(fail commit -q -m "feat: probe" ${ARGN})
  if(NOT stderr MATCHES "${reason}" OR
      NOT stderr MATCHES "scripts/jh generate all --root [.] --write")
    message(FATAL_ERROR "Missing blocked-commit reason or guidance\n${stderr}")
  endif()
endfunction()
function(expect expected)
  git(ok ${ARGN})
  if(NOT stdout STREQUAL expected)
    message(FATAL_ERROR "git ${ARGN}: expected [${expected}], got [${stdout}]")
  endif()
endfunction()
# file(READ) drops the CR of a CRLF line end, so the bytes are compared.
function(working file expected)
  file(READ "${repo}/${file}" data HEX)
  string(HEX "${expected}" wanted)
  if(NOT data STREQUAL wanted)
    message(FATAL_ERROR "Working copy of ${file}: expected bytes ${wanted}, got ${data}")
  endif()
endfunction()

git(ok init -q)
git(ok config core.hooksPath .githooks)
git(ok add .gitattributes)
commit()
stage(config.h "#define A 1\n")
# The hook rewrites these characters in every staged file, this test
# included, so it builds them from their UTF-8 bytes.
string(ASCII 226 128 153 rsquo)
string(ASCII 226 128 156 ldquo)
string(ASCII 226 128 157 rdquo)
string(ASCII 226 128 148 mdash)
string(ASCII 226 128 166 hellip)
stage(notes.md "one\r\nit${rsquo}s ${ldquo}quoted${rdquo} ${mdash} done${hellip}  \r\n")
working(notes.md "one\r\nit${rsquo}s ${ldquo}quoted${rdquo} ${mdash} done${hellip}  \r\n")
commit()
expect("#define A 1\n// formatted\n" show HEAD:config.h)
expect("one\nit's \"quoted\" - done...\n" show HEAD:notes.md)

stage(notes.md "staged text  \n")
put("${repo}/notes.md" "working copy text\n")
git(ok commit -q -m "fix: normalized ${mdash} title\n\nCo-authored-by: test <t@t>")
expect("staged text\n" show HEAD:notes.md)
working(notes.md "working copy text\n")
git(ok log -1 --format=%B)
string(STRIP "${stdout}" subject)
if(NOT subject STREQUAL "fix: normalized - title")
  message(FATAL_ERROR "Commit message normalization: ${subject}")
endif()
stage(partial.h "#define B 2  \n")
put("${repo}/partial.h" "#define B 3\n")
commit()
expect("#define B 2\n// formatted\n" show HEAD:partial.h)
working(partial.h "#define B 3\n")
stage(path.txt "initial\n")
commit()
put("${repo}/path.txt" "selected  \n")
commit(-- path.txt)
expect("selected\n" show HEAD:path.txt)
stage(unrelated.txt "other\n")
commit()
expect("selected\n" show HEAD:path.txt)
expect("unrelated.txt\n" diff-tree --no-commit-id --name-only -r HEAD)

foreach(flag IN ITEMS assume-unchanged skip-worktree)
  set(name "${flag}.txt")
  stage("${name}" "staged  \n")
  git(ok update-index "--${flag}" -- "${name}")
  put("${repo}/${name}" "working text  \n")
  commit()
  expect("staged\n" show "HEAD:${name}")
  working("${name}" "working text  \n")
  if(flag STREQUAL "assume-unchanged")
    set(tag h)
  else()
    set(tag S)
  endif()
  expect("${tag} ${name}\n" ls-files -v -- "${name}")
endforeach()

# A generator must see the blob after clang-format.
stage(layout.h "#define LAYOUT 1\n")
blocked("could not be refreshed")
git(ok rm -q --cached layout.h)
file(REMOVE "${repo}/layout.h")
stage(config.txt "a\n")
stage(generated.txt "a\n")
commit()
stage(notes.md "two\n")
set(ENV{JH_STUB_MODE_ONLY} 1)
commit()
unset(ENV{JH_STUB_MODE_ONLY})
expect("notes.md\n" show --name-only --format= HEAD)
if(diagnostic MATCHES "generated[.]txt")
  message(FATAL_ERROR "A mode-only change was staged: ${diagnostic}")
endif()
stage(config.txt "b\n")
commit()
if(NOT diagnostic MATCHES "Refreshed and staged generated[.]txt")
  message(FATAL_ERROR "Missing refresh message: ${diagnostic}")
endif()
expect("b\n" show HEAD:generated.txt)
working(generated.txt "b\n")
expect("" status --porcelain -- generated.txt)
stage(config.txt "c\n")
put("${repo}/generated.txt" "c\n")
commit()
expect("c\n" show HEAD:generated.txt)
stage(config.txt "d\n")
put("${repo}/generated.txt" "edited\n")
blocked("generated.txt has unstaged changes")
working(generated.txt "edited\n")
expect("c\n" show :generated.txt)
put("${repo}/generated.txt" "c\n")
commit()
expect("d\n" show HEAD:generated.txt)
put("${repo}/config.txt" "e\n")
commit(-a)
expect("e\n" show HEAD:generated.txt)
expect("" status --porcelain -- config.txt generated.txt)
put("${repo}/config.txt" "f\n")
blocked("a commit naming paths cannot take them" config.txt)
working(generated.txt "e\n")
put("${repo}/generated.txt" "f\n")
commit(config.txt generated.txt)
if(UNIX)
  file(REMOVE "${repo}/generated.txt")
  file(CREATE_LINK "${JH_WORK}/outside" "${repo}/generated.txt" SYMBOLIC)
  stage(config.txt "g\n")
  blocked("symbolic link")
  if(NOT IS_SYMLINK "${repo}/generated.txt" OR EXISTS "${JH_WORK}/outside")
    message(FATAL_ERROR "The generated file redirected a write outside the worktree")
  endif()
  expect("f\n" show HEAD:generated.txt)
  file(REMOVE "${repo}/generated.txt")
endif()

stage(tools/jh/staged.c "int staged_tool;\n")
stage(scripts/jh_bootstrap.cmake "")
commit()
put("${repo}/tools/jh/staged.c" "this is not valid C\n")
stage(bootstrap.txt "tracked change\n")
unset(ENV{JH_EXECUTABLE_ROOT})
set(ENV{JH_BOOTSTRAP_CMAKE} "${bin}/bootstrap")
commit()
expect("tracked change\n" show HEAD:bootstrap.txt)
working(tools/jh/staged.c "this is not valid C\n")

# A pin changed in the working tree but not staged, with the checkouts at the
# new pin: the ensure script the bootstrap names changes nothing, so the hook
# names the pin and the ways out.
stage(third_party/jhbase_version.conf "JHBASE_REF=1\n")
commit()
put("${repo}/third_party/jhbase_version.conf" "JHBASE_REF=2\n")
stage(bootstrap.txt "another change\n")
git(fail commit -q -m "feat: probe")
if(NOT stderr MATCHES "changed in the working tree but not staged" OR
    NOT stderr MATCHES "git add third_party/jhbase_version[.]conf" OR
    NOT stderr MATCHES "git stash push -- third_party/jhbase_version[.]conf")
  message(FATAL_ERROR "An unstaged pin is not explained\n${stderr}")
endif()
expect("JHBASE_REF=1\n" show :third_party/jhbase_version.conf)
git(ok add third_party/jhbase_version.conf)
commit()
expect("JHBASE_REF=2\n" show HEAD:third_party/jhbase_version.conf)
expect("another change\n" show HEAD:bootstrap.txt)

if(UNIX)
  # A consumer sources the helper with a single HAL root. Its index is
  # unrelated to the tool's source tree and must not reach CMake.
  tool(consumer-bootstrap [=[
test -z "${GIT_DIR+x}${GIT_WORK_TREE+x}${GIT_INDEX_FILE+x}"
test "${1#-DJH_ROOT=}" = "$JH_EXECUTABLE_ROOT_EXPECTED"
printf "%s\n" "$REAL_JH" > "${2#-DJH_RESULT_FILE=}"
]=])
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env
      "JH_BOOTSTRAP_CMAKE=${bin}/consumer-bootstrap" "GIT_INDEX_FILE=${repo}/.git/index"
      sh -eu -c [=[. .githooks/jh-native && test "$(jh_hook_executable "$PWD")" = "$REAL_JH"]=]
      WORKING_DIRECTORY "${repo}" COMMAND_ERROR_IS_FATAL ANY)
endif()
string(ASCII 12 ff)
string(ASCII 11 vt)
string(ASCII 226 128 168 ls)
string(REPEAT x 100 suffix)
foreach(separator IN ITEMS "${ff}" "${vt}" "${ls}" "\n")
  put("${repo}/message.txt" "fix: split${separator}${suffix}\n")
  if(separator STREQUAL "\n")
    git(ok hook run commit-msg -- message.txt)
  else()
    git(fail hook run commit-msg -- message.txt)
  endif()
endforeach()
file(GLOB leftovers "${repo}/.build/pre-commit/*")
if(leftovers)
  message(FATAL_ERROR "Staged export or report was not removed: ${leftovers}")
endif()
file(REMOVE_RECURSE "${JH_WORK}")
