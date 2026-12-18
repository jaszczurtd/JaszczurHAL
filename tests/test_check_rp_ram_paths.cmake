cmake_minimum_required(VERSION 3.22)
if(NOT JH_ROOT OR NOT WORK_DIR OR NOT EXISTS "${BINUTILS}")
    message(FATAL_ERROR "Specify JH_ROOT, WORK_DIR and BINUTILS")
endif()
file(REAL_PATH "${JH_ROOT}" root)
set(JH_WORK "${WORK_DIR}")
file(MAKE_DIRECTORY "${JH_WORK}/cwd")
include("${root}/cmake/jh_project_config.cmake")
jh_project_config_tool(JH "${root}" "${JH_WORK}")
include("${root}/tools/jh/tests/cli_helpers.cmake")

function(check_image elf atomics expected fragment)
    invoke("${expected}" ram check --file "${elf}" --nm "${nm}" --objdump "${objdump}"
        --atomic-helpers "${atomics}")
    if(NOT fragment STREQUAL "")
        contains("${stdout}${stderr}" "${fragment}" "${elf} (${atomics})")
    endif()
endfunction()

# The fake tools expose only instructions in the requested address range.
function(check_listing expected fragment)
    set(nm "${BINUTILS}")
    set(objdump "${BINUTILS}")
    set(elf "${JH_WORK}/listing.elf")
    string(JOIN "\n" lines "20000000:\tstr\tr3, [r2, #24]" ${ARGN})
    file(WRITE "${elf}" "${lines}\n")
    check_image("${elf}" none "${expected}" "${fragment}")
endfunction()

foreach(mode IN ITEMS DEMANGLED RAW)
    foreach(record IN ITEMS "20000200 invalid T timer_alarm_owned"
                            "error 00000008 T timer_alarm_owned")
        set(ENV{JH_TEST_NM_${mode}} "${record}")
        check_listing(1 "invalid RP symbol range")
    endforeach()
    unset(ENV{JH_TEST_NM_${mode}})
endforeach()

foreach(form IN ITEMS
        "bne.w\t20000200 <__flash_helper_veneer>"
        "bl\t10000024 <flash_helper+0x4>"
        "cbz\tr0, 10000020 <flash_helper>"
        "beq\ta0,zero,10000020 <flash_helper>"
        "jalr\t-1020(ra) # 10000020 <flash_helper>"
        # A disassembler comment names the target in place of an operand.
        "jal\tra,20000300 <ram_helper> # 10000020 <flash_helper>"
        "j\t10000020 <flash_helper>"
        "blne\t10000020 <flash_helper>"
        "bleq.w\t10000020 <flash_helper>")
    check_listing(1 "hal_micros: calls flash_helper" "20000104:\t${form}")
endforeach()
check_listing(1 "hal_micros -> ram_helper: calls flash_helper"
    "20000104:\tbl\t20000300 <ram_helper>"
    "20000304:\tbl\t10000020 <flash_helper>")

# Either of the two functions sharing a name may be the one calling flash.
function(check_twins name first second)
    foreach(flash IN ITEMS "${first}" "${second}")
        math(EXPR call "0x${flash} + 4" OUTPUT_FORMAT HEXADECIMAL)
        string(SUBSTRING "${call}" 2 -1 call)
        check_listing(1 "hal_micros -> ${name}: calls flash_helper"
            "20000104:\tbl\t${first} <${name}>"
            "20000108:\tbl\t${second} <${name}>"
            "${call}:\tbl\t10000020 <flash_helper>")
    endforeach()
endfunction()
check_twins("(anonymous namespace)::helper" 20000500 20000600)
check_twins(overload 20000700 20000800)
foreach(flash IN ITEMS 20000904 20000a04)
    check_listing(1 "timer_alarm_owned: calls flash_helper"
        "${flash}:\tbl\t10000020 <flash_helper>")
endforeach()
check_listing(1 "a veneer to an unknown symbol"
    "20000104:\tbl\t20000400 <__mystery_veneer>")
check_listing(1 "hal_micros: branches to 0x20000f00, no known function"
    "20000104:\tbl\t20000f00 <timer_alarm_owned+0x500>")
# Flash callees allowed only on the hal_gpio_write path, also through a RAM
# helper that a later entry point shares, and the first address past SRAM.
foreach(mode IN ITEMS DEMANGLED RAW)
    set(ENV{JH_TEST_NM_${mode}} "10000040 00000010 T hal_assert_fail\n20082000 00000010 t past_sram")
endforeach()
check_listing(0 "PASS" "20000004:\tbl\t10000040 <hal_assert_fail>")
check_listing(1 "hal_micros: calls hal_assert_fail at 0x10000040"
    "20000104:\tbl\t10000040 <hal_assert_fail>")
check_listing(1 "timer_alarm_owned -> ram_helper: calls hal_assert_fail"
    "20000004:\tbl\t20000300 <ram_helper>"
    "20000304:\tbl\t10000040 <hal_assert_fail>"
    "20000904:\tbl\t20000300 <ram_helper>")
check_listing(1 "hal_micros: calls past_sram at 0x20082000"
    "20000104:\tbl\t20082000 <past_sram>")
foreach(mode IN ITEMS DEMANGLED RAW)
    unset(ENV{JH_TEST_NM_${mode}})
endforeach()
# A local branch, a register call, a literal load and an unreachable function.
check_listing(0 "PASS"
    "20000104:\tbne.n\t20000108 <hal_micros+0x8>"
    "2000010a:\tblx\tr3"
    "2000010c:\tldr\tr0, [pc, #8]\t@ (10000024 <flash_helper+0x4>)"
    "20000304:\tbl\t10000020 <flash_helper>")
message(STATUS "RP RAM listings PASS")

# Link small freestanding images. The cross tools inspect them on the host.
set(probe "${root}/tests/fixtures/memory/rp_ram_paths")
function(link_image name)
    set(image "${JH_WORK}/${label}-${name}.elf")
    if(name STREQUAL "cxx")
        set(compiler "${prefix}-g++" -fno-exceptions -fno-rtti)
        set(source "${probe}.cpp")
    else()
        set(compiler "${prefix}-gcc")
        set(source "${probe}.c")
    endif()
    execute_process(COMMAND ${compiler} ${flags} -O1 -ffreestanding -nostdlib
        -Wl,--no-warn-rwx-segments ${ARGN} -T "${probe}.ld" "${source}" -o "${image}"
        COMMAND_ERROR_IS_FATAL ANY)
    set(elf "${image}" PARENT_SCOPE)
endfunction()

function(check_images label prefix)
    set(nm "${prefix}-nm")
    set(objdump "${prefix}-objdump")
    set(flags ${ARGN})
    link_image(clean)
    check_image("${elf}" none 0 "PASS")
    link_image(micros-calls-flash -DMICROS_CALLS_FLASH)
    check_image("${elf}" none 1 "hal_micros: calls flash_helper")
    link_image(micros-via-ram -DMICROS_VIA_RAM_HELPER)
    check_image("${elf}" none 1 "hal_micros -> ram_helper: calls flash_helper")
    link_image(micros-in-flash -DMICROS_IN_FLASH)
    check_image("${elf}" none 1 "hal_micros: at 0x1")
    link_image(no-micros -DNO_MICROS)
    check_image("${elf}" none 1 "hal_micros: missing from the image")
    link_image(atomic-4 -DATOMIC=__atomic_fetch_add_4)
    check_image("${elf}" none 1 "calls __atomic_fetch_add_4")
    check_image("${elf}" wide 1 "calls __atomic_fetch_add_4")
    check_image("${elf}" all 0 "")
    link_image(atomic-8 -DATOMIC=__atomic_store_8)
    check_image("${elf}" none 1 "calls __atomic_store_8")
    check_image("${elf}" wide 0 "")
    if(EXISTS "${prefix}-g++")
        link_image(cxx)
        check_image("${elf}" none 1 "hal_micros -> (anonymous namespace)::helper: calls flash_helper")
    endif()
    if(label STREQUAL "arm")
        set(flags -mthumb -mcpu=cortex-m33)
        link_image(it-call -DMICROS_IT_CALL)
        check_image("${elf}" none 1 "hal_micros: calls flash_helper")
    endif()
    message(STATUS "RP RAM ${label} images PASS")
endfunction()

find_program(arm arm-none-eabi-gcc)
if(arm)
    string(REGEX REPLACE "-gcc$" "" prefix "${arm}")
    check_images(arm "${prefix}" -mthumb -mcpu=cortex-m0plus)
else()
    message(STATUS "Skipping ARM images because arm-none-eabi-gcc is absent")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/managed_riscv.cmake")
managed_riscv_prefix(riscv)
if(EXISTS "${riscv}-gcc")
    check_images(riscv "${riscv}" -march=rv32imac -mabi=ilp32)
else()
    message(STATUS "Skipping RISC-V images because ${riscv}-gcc is absent")
endif()
