cmake_minimum_required(VERSION 3.16)
project(brodalf VERSION 0.29.1 LANGUAGES C)

# Link the C runtime statically so brodalf.exe runs on a PC without the
# Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(BRODALF_BUILD_TESTS "Build the core tests" ON)
# For a computer whose disk says little of itself: what every folder's disk
# says in the tests (tests/one_disk.c). Never in a build for people.
set(BRODALF_TEST_DISK "" CACHE STRING "Tests alone: what every disk says of itself, model|serial|volume|disk id|partitions")

# Third-party code, vendored so a Windows build needs nothing but a compiler.
add_library(brodalf_sqlite STATIC third_party/sqlite/sqlite3.c)
target_include_directories(brodalf_sqlite PUBLIC third_party/sqlite)
target_compile_definitions(brodalf_sqlite PRIVATE
    SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION SQLITE_DQS=0 SQLITE_ENABLE_FTS5)

# BLAKE3. On x86-64 the SSE2, SSE4.1, AVX2 and AVX-512 paths are built and
# blake3_dispatch.c picks the best one the CPU has at run time: BLAKE3's own
# assembly (faster than its C, above all for files of 2 to 16 KB), or with
# BRODALF_BLAKE3_ASM off, or no assembler, its C intrinsics files with their
# own flags. Elsewhere only the portable code is built.
if(MSVC)
    set(BRODALF_ARCH "${CMAKE_C_COMPILER_ARCHITECTURE_ID}")
else()
    set(BRODALF_ARCH "${CMAKE_SYSTEM_PROCESSOR}")
endif()
string(TOLOWER "${BRODALF_ARCH}" BRODALF_ARCH)
option(BRODALF_BLAKE3_ASM "Build BLAKE3's assembly on x86-64" ON)
set(BRODALF_BLAKE3_SOURCES
    third_party/blake3/blake3.c
    third_party/blake3/blake3_dispatch.c
    third_party/blake3/blake3_portable.c
    src/hashjoin.c)
# BLAKE3_USE_TBB is BLAKE3's name for "the join hook is there": here the hook
# is src/hashjoin.c, not Intel's TBB.
set(BRODALF_BLAKE3_OFF BLAKE3_USE_NEON=0 BLAKE3_USE_TBB)
set(BRODALF_BLAKE3_ASM_KIND "")
set(BRODALF_BLAKE3_ASM_SOURCES "")
if(BRODALF_ARCH MATCHES "^(x86_64|amd64|x64)$" AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND BRODALF_BLAKE3_ASM)
    include(CheckLanguage)
    if(MSVC)
        check_language(ASM_MASM)
        if(CMAKE_ASM_MASM_COMPILER)
            enable_language(ASM_MASM)
            set(BRODALF_BLAKE3_ASM_KIND windows_msvc.asm)
        endif()
    else()
        check_language(ASM)
        if(CMAKE_ASM_COMPILER)
            enable_language(ASM)
            if(WIN32)
                set(BRODALF_BLAKE3_ASM_KIND windows_gnu.S)
            elseif(NOT APPLE)
                set(BRODALF_BLAKE3_ASM_KIND unix.S)
            endif()
        endif()
    endif()
    if(BRODALF_BLAKE3_ASM_KIND)
        foreach(simd sse2 sse41 avx2 avx512)
            list(APPEND BRODALF_BLAKE3_ASM_SOURCES third_party/blake3/blake3_${simd}_x86-64_${BRODALF_BLAKE3_ASM_KIND})
        endforeach()
    endif()
endif()
if(BRODALF_BLAKE3_ASM_SOURCES)
    list(APPEND BRODALF_BLAKE3_SOURCES ${BRODALF_BLAKE3_ASM_SOURCES})
elseif(BRODALF_ARCH MATCHES "^(x86_64|amd64|x64)$" AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    list(APPEND BRODALF_BLAKE3_SOURCES third_party/blake3/blake3_sse2.c third_party/blake3/blake3_sse41.c)
    set(BRODALF_BLAKE3_WIDE ON)
    set(BRODALF_AVX_FLAGS "")
    if(MINGW AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
        # GCC does not realign the stack for 32- and 64-byte vectors on 64-bit
        # Windows (GCC bug 54412): have the assembler use unaligned moves, or
        # leave AVX2 and AVX-512 out if it cannot.
        include(CheckCCompilerFlag)
        check_c_compiler_flag("-Wa,-muse-unaligned-vector-move" BRODALF_HAVE_UNALIGNED_MOVE)
        if(BRODALF_HAVE_UNALIGNED_MOVE)
            set(BRODALF_AVX_FLAGS "-Wa,-muse-unaligned-vector-move")
        else()
            set(BRODALF_BLAKE3_WIDE OFF)
        endif()
    endif()
    if(BRODALF_BLAKE3_WIDE)
        list(APPEND BRODALF_BLAKE3_SOURCES third_party/blake3/blake3_avx2.c third_party/blake3/blake3_avx512.c)
    else()
        list(APPEND BRODALF_BLAKE3_OFF BLAKE3_NO_AVX2 BLAKE3_NO_AVX512)
    endif()
    if(MSVC)
        set_source_files_properties(third_party/blake3/blake3_avx2.c PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
        set_source_files_properties(third_party/blake3/blake3_avx512.c PROPERTIES COMPILE_OPTIONS "/arch:AVX512")
    else()
        set_source_files_properties(third_party/blake3/blake3_sse2.c PROPERTIES COMPILE_OPTIONS "-msse2")
        set_source_files_properties(third_party/blake3/blake3_sse41.c PROPERTIES COMPILE_OPTIONS "-msse4.1")
        set_source_files_properties(third_party/blake3/blake3_avx2.c PROPERTIES
            COMPILE_OPTIONS "-mavx2;${BRODALF_AVX_FLAGS}")
        set_source_files_properties(third_party/blake3/blake3_avx512.c PROPERTIES
            COMPILE_OPTIONS "-mavx512f;-mavx512vl;${BRODALF_AVX_FLAGS}")
    endif()
else()
    list(APPEND BRODALF_BLAKE3_OFF BLAKE3_NO_SSE2 BLAKE3_NO_SSE41 BLAKE3_NO_AVX2 BLAKE3_NO_AVX512)
endif()
add_library(brodalf_blake3 STATIC ${BRODALF_BLAKE3_SOURCES})
target_include_directories(brodalf_blake3 PUBLIC third_party/blake3 PRIVATE src)
target_compile_definitions(brodalf_blake3 PUBLIC ${BRODALF_BLAKE3_OFF})

add_library(brodalf_zstd STATIC third_party/zstd/zstd.c)
target_include_directories(brodalf_zstd PUBLIC third_party/zstd)
target_compile_definitions(brodalf_zstd PRIVATE ZSTD_DISABLE_ASM)

# Argon2id and XChaCha20-Poly1305 for optional encryption.
add_library(brodalf_monocypher STATIC third_party/monocypher/monocypher.c)
target_include_directories(brodalf_monocypher PUBLIC third_party/monocypher)

# CI passes the commit, so an error report says exactly which build it came from.
set(BRODALF_BUILD_ID "" CACHE STRING "Commit the build came from")

add_library(brodalf_core STATIC
    src/backup.c src/changes.c
    src/catalog.c
    src/compress.c
    src/crypto.c
    src/dbcopy.c
    src/dbheader.c
    src/drive_hw.c
    src/drivetest.c
    src/fastseal.c
    src/hashfast.c
    src/crew.c
    src/jobcut.c
    src/lineage.c
    src/store_local.c
    src/marks.c
    src/disks.c
    src/drivelist.c
    src/drivefind.c
    src/drivenews.c
    src/drivelook.c
    src/drivesays.c
    src/otherdisk.c
    src/gone.c
    src/looked.c
    src/media.c
    src/names.c
    src/newest.c
    src/pagefile.c
    src/behind.c src/takein.c
    src/history.c
    src/platform_posix.c
    src/platform_win32.c
    src/query.c src/pass.c src/facts.c src/queue.c src/survey.c
    src/recover.c
    src/rootdisk.c
    src/report.c
    src/risk.c
    src/scan.c
    src/shadow.c
    src/sheet.c
    src/status.c
    src/unlisted.c
    src/reread.c
    src/util.c
    src/known.c
    src/looks.c
    src/walk.c)
target_include_directories(brodalf_core PUBLIC include PRIVATE src)
if(BRODALF_ARCH MATCHES "^(x86_64|amd64|x64)$" AND NOT BRODALF_BLAKE3_WIDE)
    set_source_files_properties(src/fastseal.c PROPERTIES COMPILE_DEFINITIONS BD_NO_FASTSEAL)
elseif(BRODALF_AVX_FLAGS)
    set_source_files_properties(src/fastseal.c PROPERTIES COMPILE_OPTIONS "${BRODALF_AVX_FLAGS}")
endif()
target_link_libraries(brodalf_core PUBLIC brodalf_sqlite brodalf_blake3 brodalf_zstd brodalf_monocypher)
target_compile_definitions(brodalf_core PRIVATE
    BRODALF_VERSION="${PROJECT_VERSION}"
    BRODALF_BUILD_ID="${BRODALF_BUILD_ID}")
if(WIN32)
    target_link_libraries(brodalf_core PUBLIC bcrypt advapi32 authz ole32 user32 mpr cfgmgr32)
    target_compile_definitions(brodalf_core PRIVATE UNICODE _UNICODE)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(brodalf_core PUBLIC Threads::Threads m)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(brodalf_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(BRODALF_TEST_DISK)
    if(NOT BRODALF_BUILD_TESTS OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "BRODALF_TEST_DISK is for the tests, on Linux")
    endif()
    target_sources(brodalf_core PRIVATE tests/one_disk.c)
    set_source_files_properties(tests/one_disk.c PROPERTIES COMPILE_DEFINITIONS "BRODALF_TEST_DISK=\"${BRODALF_TEST_DISK}\"")
    target_link_options(brodalf_core INTERFACE -Wl,--wrap=bd_drive_hw_read,--wrap=bd_drive_hw_identity,--wrap=bd_volume_tops)
endif()

add_executable(brodalf-cli cli/main.c)
target_link_libraries(brodalf-cli PRIVATE brodalf_core)
if(WIN32)
    target_link_libraries(brodalf-cli PRIVATE shell32)
endif()

if(BRODALF_BUILD_TESTS)
    enable_testing()
    add_executable(test_core tests/test_core.c)
    target_link_libraries(test_core PRIVATE brodalf_core)
    target_include_directories(test_core PRIVATE src)
    add_test(NAME core COMMAND test_core)
    add_executable(test_crypto tests/test_crypto.c)
    target_link_libraries(test_crypto PRIVATE brodalf_core)
    target_include_directories(test_crypto PRIVATE src)
    add_test(NAME crypto COMMAND test_crypto)
    add_executable(test_blake3 tests/test_blake3.c)
    target_link_libraries(test_blake3 PRIVATE brodalf_core)
    target_include_directories(test_blake3 PRIVATE src)
    add_test(NAME blake3 COMMAND test_blake3)
    add_executable(test_hashfast tests/test_hashfast.c)
    target_link_libraries(test_hashfast PRIVATE brodalf_core)
    target_include_directories(test_hashfast PRIVATE src)
    add_test(NAME hashfast COMMAND test_hashfast)
    add_executable(test_walk tests/test_walk.c)
    target_link_libraries(test_walk PRIVATE brodalf_core)
    target_include_directories(test_walk PRIVATE src)
    add_test(NAME walk COMMAND test_walk)
    # Run by hand: how fast the two are here (hash [MB], walk <folder>).
    add_executable(bench_hashwalk tests/bench_hashwalk.c)
    target_link_libraries(bench_hashwalk PRIVATE brodalf_core)
    target_include_directories(bench_hashwalk PRIVATE src)
    # Scans timed (bench_scan.c); by hand.
    add_executable(bench_scan tests/bench_scan.c)
    target_link_libraries(bench_scan PRIVATE brodalf_core)
    target_include_directories(bench_scan PRIVATE src)
    if(WIN32)
        target_sources(bench_scan PRIVATE tests/prof_win.c)
        target_link_libraries(bench_scan PRIVATE dbghelp winmm psapi)
    endif()
    add_executable(test_misc tests/test_misc.c)
    target_link_libraries(test_misc PRIVATE brodalf_core)
    target_include_directories(test_misc PRIVATE src)
    add_test(NAME misc COMMAND test_misc)
    # How far a job is and the time left, from its files and its bytes.
    add_executable(r1_e6_eta tests/r1_e6_eta.c)
    target_link_libraries(r1_e6_eta PRIVATE brodalf_core)
    add_test(NAME r1_e6_eta COMMAND r1_e6_eta)
    # What the window says of a job cut short and of copies that do not count.
    add_executable(r1_f2_says tests/r1_f2_says.c)
    target_link_libraries(r1_f2_says PRIVATE brodalf_core)
    target_include_directories(r1_f2_says PRIVATE src)
    add_test(NAME r1_f2_says COMMAND r1_f2_says)
    # Which files of a root can be restored, and which drives hold plain
    # copies of what was set to be encrypted later.
    add_executable(r2_g1_says tests/r2_g1_says.c)
    target_link_libraries(r2_g1_says PRIVATE brodalf_core)
    target_include_directories(r2_g1_says PRIVATE src)
    add_test(NAME r2_g1_says COMMAND r2_g1_says)
    # The database used in place: damage, refused writes, a cut at every write.
    add_executable(test_pagefile tests/test_pagefile.c)
    target_link_libraries(test_pagefile PRIVATE brodalf_core)
    target_include_directories(test_pagefile PRIVATE src)
    add_test(NAME pagefile COMMAND test_pagefile)
    add_executable(test_memory tests/test_memory.c)
    target_link_libraries(test_memory PRIVATE brodalf_core)
    target_include_directories(test_memory PRIVATE src)
    add_test(NAME memory COMMAND test_memory)
    add_executable(test_gaps tests/test_gaps.c)
    target_link_libraries(test_gaps PRIVATE brodalf_core)
    target_include_directories(test_gaps PRIVATE src)
    add_test(NAME gaps COMMAND test_gaps)
    add_executable(test_flow_main tests/test_flow_main.c)
    target_link_libraries(test_flow_main PRIVATE brodalf_core)
    target_include_directories(test_flow_main PRIVATE src)
    add_test(NAME flow_main COMMAND test_flow_main)
    add_executable(test_flow_cli tests/test_flow_cli.c)
    target_link_libraries(test_flow_cli PRIVATE brodalf_core)
    target_include_directories(test_flow_cli PRIVATE src)
    add_test(NAME flow_cli COMMAND test_flow_cli)
    # A drive that fills up during a backup says so for each copy (critique
    # 0.21.0, 39); a small tmpfs, so as root on Linux only, else skipped.
    add_executable(test_drive_fills tests/test_drive_fills.c)
    target_link_libraries(test_drive_fills PRIVATE brodalf_core)
    target_include_directories(test_drive_fills PRIVATE src)
    add_test(NAME drive_fills COMMAND test_drive_fills)
    add_executable(test_flow_scan tests/test_flow_scan.c)
    target_link_libraries(test_flow_scan PRIVATE brodalf_core)
    target_include_directories(test_flow_scan PRIVATE src)
    add_test(NAME flow_scan COMMAND test_flow_scan)
    add_executable(test_flow_restore tests/test_flow_restore.c)
    target_link_libraries(test_flow_restore PRIVATE brodalf_core)
    target_include_directories(test_flow_restore PRIVATE src)
    add_test(NAME flow_restore COMMAND test_flow_restore)
    add_executable(test_flow_tests tests/test_flow_tests.c)
    target_link_libraries(test_flow_tests PRIVATE brodalf_core)
    target_include_directories(test_flow_tests PRIVATE src)
    add_test(NAME flow_tests COMMAND test_flow_tests disk)
    add_test(NAME flow_shadow COMMAND test_flow_tests shadow)
    # Real FAT32 and exFAT volumes and a share, which CI makes (c-core.yml).
    set(BRODALF_WINDOWS_TESTS "")
    if(WIN32)
        add_executable(test_windows_volumes tests/test_windows_volumes.c)
        target_link_libraries(test_windows_volumes PRIVATE brodalf_core netapi32)
        target_include_directories(test_windows_volumes PRIVATE src)
        add_test(NAME windows_volumes COMMAND test_windows_volumes)
        set(BRODALF_WINDOWS_TESTS windows_volumes)
        # Ctrl+C at a command-line prompt, in a console of its own
        # (tests/win_ctrl_c.c; cli_dead_ends.py does it on POSIX).
        add_executable(test_win_ctrl_c tests/win_ctrl_c.c)
        if(MINGW)
            target_link_options(test_win_ctrl_c PRIVATE -municode)
        endif()
        add_test(NAME cli_ctrl_c_windows
                 COMMAND test_win_ctrl_c $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-ctrl-c)
        set_tests_properties(cli_ctrl_c_windows PROPERTIES TIMEOUT 300)
    endif()
    # A database's disk that is full, names taken on a drive, test files
    # left by a drive test cut short.
    add_executable(r1_e3_engine tests/r1_e3_engine.c)
    target_link_libraries(r1_e3_engine PRIVATE brodalf_core)
    target_include_directories(r1_e3_engine PRIVATE src)
    add_test(NAME r1_e3_engine COMMAND r1_e3_engine)
    # What each file's kind says is what its rows say, after changes in any order.
    add_executable(r2_rA_facts tests/r2_rA_facts.c)
    target_link_libraries(r2_rA_facts PRIVATE brodalf_core)
    target_include_directories(r2_rA_facts PRIVATE src)
    add_test(NAME r2_rA_facts COMMAND r2_rA_facts)
    add_executable(r2_rS_copy tests/r2_rS_copy.c)
    target_link_libraries(r2_rS_copy PRIVATE brodalf_core)
    target_include_directories(r2_rS_copy PRIVATE src)
    add_test(NAME r2_rS_copy COMMAND r2_rS_copy)
    # Restores beside a plan, of picked files, stopped; dates past the ends.
    add_executable(r3_m5_engine tests/r3_m5_engine.c)
    target_link_libraries(r3_m5_engine PRIVATE brodalf_core)
    target_include_directories(r3_m5_engine PRIVATE src)
    add_test(NAME r3_m5_engine COMMAND r3_m5_engine)
    # Scans: no statement for an unchanged file, the same however files are read.
    add_executable(r2_sW_scan tests/r2_sW_scan.c)
    target_link_libraries(r2_sW_scan PRIVATE brodalf_core)
    target_include_directories(r2_sW_scan PRIVATE src)
    add_test(NAME r2_sW_scan COMMAND r2_sW_scan)
    # The ransomware alarm, and a root whose restore is not finished.
    add_executable(r3_m2_ransom tests/r3_m2_ransom.c)
    target_link_libraries(r3_m2_ransom PRIVATE brodalf_core)
    target_include_directories(r3_m2_ransom PRIVATE src)
    add_test(NAME r3_m2_ransom COMMAND r3_m2_ransom)
    # Restores to every past scan of a random history, compared with what was there.
    add_executable(r2_h1_history tests/r2_h1_history.c)
    target_link_libraries(r2_h1_history PRIVATE brodalf_core)
    target_include_directories(r2_h1_history PRIVATE src)
    add_test(NAME r2_h1_history COMMAND r2_h1_history)

    add_executable(r2_h1_behind tests/r2_h1_behind.c)
    target_link_libraries(r2_h1_behind PRIVATE brodalf_core)
    target_include_directories(r2_h1_behind PRIVATE src)
    add_test(NAME r2_h1_behind COMMAND r2_h1_behind)
    # Two PCs with a copy of one database each and shared drives, in any order.
    add_executable(r3_m4_twopcs tests/r3_m4_twopcs.c)
    target_link_libraries(r3_m4_twopcs PRIVATE brodalf_core)
    target_include_directories(r3_m4_twopcs PRIVATE src)
    add_test(NAME r3_m4_twopcs COMMAND r3_m4_twopcs)
    # Every view's word for every kind of file; what the figures after a job
    # take with many drives; a folder renamed only in letter case.
    add_executable(r2_g3_says tests/r2_g3_says.c)
    target_link_libraries(r2_g3_says PRIVATE brodalf_core)
    target_include_directories(r2_g3_says PRIVATE src)
    add_test(NAME r2_g3_says COMMAND r2_g3_says)
    add_executable(r2_g3_figures tests/r2_g3_figures.c)
    target_link_libraries(r2_g3_figures PRIVATE brodalf_core)
    target_include_directories(r2_g3_figures PRIVATE src)
    add_test(NAME r2_g3_figures COMMAND r2_g3_figures 20000 12)
    add_executable(r2_g3_case tests/r2_g3_case.c)
    target_link_libraries(r2_g3_case PRIVATE brodalf_core)
    target_include_directories(r2_g3_case PRIVATE src)
    add_test(NAME r2_g3_case COMMAND r2_g3_case)
    add_executable(r2_k2_engine tests/r2_k2_engine.c)
    target_link_libraries(r2_k2_engine PRIVATE brodalf_core)
    target_include_directories(r2_k2_engine PRIVATE src)
    add_test(NAME r2_k2_engine COMMAND r2_k2_engine)
    add_executable(test_read_back tests/test_read_back.c)
    target_link_libraries(test_read_back PRIVATE brodalf_core)
    target_include_directories(test_read_back PRIVATE src)
    add_test(NAME read_back COMMAND test_read_back)
    # Helper c of the 0.26.0 critique: drive tests cut short, and a disk that
    # says nothing of itself (3, 76).
    add_executable(test_fixes_026c tests/test_fixes_026c.c)
    target_link_libraries(test_fixes_026c PRIVATE brodalf_core)
    target_include_directories(test_fixes_026c PRIVATE src)
    add_test(NAME fixes_026c COMMAND test_fixes_026c)
    # Helper f of the 0.26.0 critique: the sheet's dates and counts (103).
    add_executable(test_fixes_026f tests/test_fixes_026f.c)
    target_link_libraries(test_fixes_026f PRIVATE brodalf_core)
    target_include_directories(test_fixes_026f PRIVATE src)
    add_test(NAME fixes_026f COMMAND test_fixes_026f)
    # The second fix round after 0.26.0, group i: a deleted file on a lost drive.
    add_executable(test_fixes_026i tests/test_fixes_026i.c)
    target_link_libraries(test_fixes_026i PRIVATE brodalf_core)
    target_include_directories(test_fixes_026i PRIVATE src)
    add_test(NAME fixes_026i COMMAND test_fixes_026i)
    # Files as they are: open, locked, damaged, moved, a folder in a file's place.
    add_executable(test_r1_e1 tests/test_r1_e1.c)
    target_link_libraries(test_r1_e1 PRIVATE brodalf_core)
    target_include_directories(test_r1_e1 PRIVATE src)
    add_test(NAME r1_e1 COMMAND test_r1_e1)
    # BRODALF's own files while another program holds them, a database whose
    # disk is not there, roots by any letter case, quoted paths.
    add_executable(test_r1_e4_busy tests/r1_e4_busy.c)
    target_link_libraries(test_r1_e4_busy PRIVATE brodalf_core)
    target_include_directories(test_r1_e4_busy PRIVATE src)
    add_test(NAME r1_e4_busy COMMAND test_r1_e4_busy)
    # The open database: a change tried and taken back, its disk gone and back.
    add_executable(test_r2_rE_open tests/r2_rE_open.c)
    target_link_libraries(test_r2_rE_open PRIVATE brodalf_core)
    target_include_directories(test_r2_rE_open PRIVATE src)
    add_test(NAME r2_rE_open COMMAND test_r2_rE_open)
    add_executable(test_flow_016 tests/test_flow_016.c)
    target_link_libraries(test_flow_016 PRIVATE brodalf_core)
    target_include_directories(test_flow_016 PRIVATE src)
    add_test(NAME flow_016 COMMAND test_flow_016)
    add_executable(test_flow_drives tests/test_flow_drives.c)
    target_link_libraries(test_flow_drives PRIVATE brodalf_core)
    target_include_directories(test_flow_drives PRIVATE src)
    add_test(NAME flow_drives COMMAND test_flow_drives)
    add_executable(test_drive_content tests/test_drive_content.c)
    target_link_libraries(test_drive_content PRIVATE brodalf_core)
    target_include_directories(test_drive_content PRIVATE src)
    add_test(NAME drive_content COMMAND test_drive_content)
    add_test(NAME cli_exit_codes
             COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:brodalf-cli> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-exit-codes
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_exit_codes.cmake)
    add_test(NAME cli_flow
             COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:brodalf-cli> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-flow
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_flow.cmake)
    add_test(NAME cli_restore
             COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:brodalf-cli> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-restore
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_restore.cmake)
    # After a power cut or a crash: jobs cut short, a
    # damaged catalog file.
    add_test(NAME cli_after_cut
             COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:brodalf-cli> -DFIXTURE=$<TARGET_FILE:cli_fixture>
                     -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-after-cut
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_after_cut.cmake)
    # Puts a catalog in a state the command line cannot make (two drives
    # sharing a name, as an earlier version could leave them).
    add_executable(cli_fixture tests/cli_fixture.c)
    target_link_libraries(cli_fixture PRIVATE brodalf_core)
    target_include_directories(cli_fixture PRIVATE src)
    add_test(NAME cli_flow_drives
             COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:brodalf-cli> -DFIXTURE=$<TARGET_FILE:cli_fixture>
                     -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-flow-drives
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_flow_drives.cmake)
    # A drive that needs a check, as the command line tells it (said once,
    # nothing removed). brodalf-cli-needs-check is brodalf-cli with a test
    # hook (tests/needs_check_hook.c) that says which folders need a check;
    # it is built for this test only and never shipped.
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND NOT WIN32)
        add_executable(brodalf-cli-needs-check cli/main.c tests/needs_check_hook.c)
        target_link_libraries(brodalf-cli-needs-check PRIVATE brodalf_core)
        target_include_directories(brodalf-cli-needs-check PRIVATE src)
        add_test(NAME cli_needs_check
                 COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:brodalf-cli-needs-check>
                         -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-needs-check
                         -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_needs_check.cmake)
    endif()
    # What the 0.15.0 review found still missing.
    add_executable(test_still_missing tests/test_still_missing.c)
    target_link_libraries(test_still_missing PRIVATE brodalf_core)
    target_include_directories(test_still_missing PRIVATE src)
    add_test(NAME still_missing COMMAND test_still_missing)
    # Second round of the 0.26.0 critique's fixes, helper h: what counts, kept
    # for each drive, and how much work the counts are (h4).
    add_executable(test_disks tests/test_disks.c)
    target_link_libraries(test_disks PRIVATE brodalf_core)
    target_include_directories(test_disks PRIVATE src)
    add_test(NAME disks COMMAND test_disks)

    add_executable(test_fixes_026h tests/test_fixes_026h.c)
    target_link_libraries(test_fixes_026h PRIVATE brodalf_core)
    target_include_directories(test_fixes_026h PRIVATE src)
    add_test(NAME fixes_026h COMMAND test_fixes_026h)
    # A drive formatted, emptied or pulled out while it is plugged in.
    add_executable(test_r1_e5 tests/r1_e5.c)
    target_link_libraries(test_r1_e5 PRIVATE brodalf_core)
    target_include_directories(test_r1_e5 PRIVATE src)
    add_test(NAME r1_e5_drives COMMAND test_r1_e5)
    # The counts the window app's words come from: files with only an older
    # version on a drive (critique 0.25.0, W7, W8).
    add_executable(test_gui_counts_025l4 tests/test_gui_counts_025l4.c)
    target_link_libraries(test_gui_counts_025l4 PRIVATE brodalf_core)
    target_include_directories(test_gui_counts_025l4 PRIVATE src)
    add_test(NAME gui_counts_025l4 COMMAND test_gui_counts_025l4)
    # The database's saves and its copies and lists on the drives.
    add_executable(test_catalog_saves tests/test_catalog_saves.c)
    target_link_libraries(test_catalog_saves PRIVATE brodalf_core)
    target_include_directories(test_catalog_saves PRIVATE src)
    add_test(NAME catalog_saves COMMAND test_catalog_saves)
    # The copy of the database that goes on a drive before the first file.
    add_executable(r7_u1_first tests/r7_u1_first.c)
    target_link_libraries(r7_u1_first PRIVATE brodalf_core)
    target_include_directories(r7_u1_first PRIVATE src)
    add_test(NAME r7_u1_first COMMAND r7_u1_first)
    # The scan findings of the 0.16 flow critique.
    add_executable(test_flow_rescan tests/test_flow_rescan.c)
    target_link_libraries(test_flow_rescan PRIVATE brodalf_core)
    target_include_directories(test_flow_rescan PRIVATE src)
    add_test(NAME flow_rescan COMMAND test_flow_rescan)
    # Power cuts in jobs other than a backup's copies: the drive test, copies
    # found on a drive, compressing a drive, temp names, a drive's ID file.
    add_executable(test_power_jobs tests/test_power_jobs.c)
    target_link_libraries(test_power_jobs PRIVATE brodalf_core)
    target_include_directories(test_power_jobs PRIVATE src)
    add_test(NAME power_jobs COMMAND test_power_jobs)
    # Damaged catalogs, a save cut short and jobs cut short (src/jobcut.c).
    add_executable(test_open_recovery tests/test_open_recovery.c)
    target_link_libraries(test_open_recovery PRIVATE brodalf_core)
    target_include_directories(test_open_recovery PRIVATE src)
    add_test(NAME open_recovery COMMAND test_open_recovery)
    # A drive or folder that needs a check (Windows' volume dirty flag, after
    # a FAT or exFAT drive was not closed properly): nothing left there is
    # removed or written over. The volume's answer comes from a test hook.
    add_executable(test_needs_check tests/test_needs_check.c)
    target_link_libraries(test_needs_check PRIVATE brodalf_core)
    target_include_directories(test_needs_check PRIVATE src)
    add_test(NAME needs_check COMMAND test_needs_check)
    # The window app's version (gui/brodalf.rc, gui/brodalf.manifest) is the
    # one in project() above, so they cannot drift apart again.
    add_test(NAME version_match
             COMMAND ${CMAKE_COMMAND} -DVERSION=${PROJECT_VERSION} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/version_match.cmake)
    add_executable(bench_many tests/bench_many.c)
    target_link_libraries(bench_many PRIVATE brodalf_core)
    if(WIN32)
        # BRODALF_PROFILE=1 bench_many ...: where the time goes on Windows (tests/prof_win.c).
        target_sources(bench_many PRIVATE tests/prof_win.c)
        target_link_libraries(bench_many PRIVATE dbghelp winmm)
    endif()
    target_include_directories(bench_many PRIVATE src)
    # A backup, a check and a restore on folders given (by hand).
    add_executable(bench_copy tests/bench_copy.c)
    target_link_libraries(bench_copy PRIVATE brodalf_core)
    target_include_directories(bench_copy PRIVATE src)
    if(WIN32)
        target_sources(bench_copy PRIVATE tests/prof_win.c)
        target_link_libraries(bench_copy PRIVATE dbghelp winmm)
    endif()
    add_test(NAME many_files COMMAND bench_many 5000)
    # A database of 100,000 files made in SQL: every query that reads the
    # whole database or a whole drive must finish in time (test_big.c).
    add_executable(test_big tests/test_big.c)
    target_link_libraries(test_big PRIVATE brodalf_core)
    target_include_directories(test_big PRIVATE src)
    add_test(NAME big_database COMMAND test_big 100000)
    # Fails in minutes, not after hours, if a query goes back to reading the
    # database once per file; long enough for a very busy computer.
    set_tests_properties(big_database PROPERTIES TIMEOUT 1500)
    # Power cuts (Linux): every change a run of brodalf-cli makes to the
    # disk is recorded (tests/crashfs/crashfs.c, loaded with LD_PRELOAD),
    # then the run is cut short at many points and the disk rebuilt as a
    # power cut, a pulled drive or a drive that ignores flushes could leave
    # it, on ext4 and on FAT, for 18 commands. In each state the catalog
    # must open, the drive check what the catalog counts, a second run
    # finish (and, cut in turn, leave a catalog that opens), and a restore
    # give the files back (tests/crashfs/power_cut.py; run it by hand with
    # --points 0 for every point). A test for each command, power_cut_<name>;
    # 8 points, 1 seed and 1 second cut unless BRODALF_POWER_CUT_POINTS,
    # BRODALF_POWER_CUT_SEEDS and BRODALF_POWER_CUT_SECOND say otherwise. CI
    # runs them apart from the other tests, on several machines (c-core.yml).
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        find_package(Python3 COMPONENTS Interpreter)
        if(Python3_Interpreter_FOUND)
            add_library(crashfs SHARED tests/crashfs/crashfs.c)
            target_link_libraries(crashfs PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
            # brodalf-cli, but a passphrase costs little to try (cut_hook.c).
            add_executable(brodalf-cli-cut cli/main.c tests/crashfs/cut_hook.c)
            target_link_libraries(brodalf-cli-cut PRIVATE brodalf_core)
            target_include_directories(brodalf-cli-cut PRIVATE src)
            set(POWER_CUT ${CMAKE_CURRENT_SOURCE_DIR}/tests/crashfs/power_cut.py)
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${POWER_CUT})
            execute_process(COMMAND ${Python3_EXECUTABLE} ${POWER_CUT} --list OUTPUT_VARIABLE POWER_CUT_SCENARIOS)
            if(NOT POWER_CUT_SCENARIOS)
                message(FATAL_ERROR "tests/crashfs/power_cut.py --list names no scenario")
            endif()
            foreach(scenario ${POWER_CUT_SCENARIOS})
                add_test(NAME power_cut_${scenario}
                         COMMAND ${Python3_EXECUTABLE} ${POWER_CUT} --scenario ${scenario} --jobs 2
                                 --cli $<TARGET_FILE:brodalf-cli-cut> --shim $<TARGET_FILE:crashfs>
                                 --work ${CMAKE_CURRENT_BINARY_DIR}/power-cut-${scenario})
                set_tests_properties(power_cut_${scenario} PROPERTIES TIMEOUT 3600 PROCESSORS 2)
            endforeach()
            # In these tests a drive whose folder gets another name is
            # unplugged: each folder in work (depth 2: in its folders) is a
            # disk of its own (tests/hw_hook.c). On one real disk that says
            # what it is, the folder was moved, and BRODALF says that.
            function(test_disks name work depth)
                set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT "BRODALF_TEST_DISKS=${work}|${depth}")
            endfunction()
            # The command line's dead ends (UX review 11): Ctrl+C at a
            # prompt, a lock left by a killed command, help and version,
            # mistakes that are not crashes, drives told apart.
            add_test(NAME cli_dead_ends
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_dead_ends.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-dead-ends)
            # The command line's findings from the 0.19.0 UX review.
            add_test(NAME cli_ux_019
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_ux_019.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-ux-019)
            test_disks(cli_ux_019 ${CMAKE_CURRENT_BINARY_DIR}/cli-ux-019 1)
            # The command line's findings from the 0.20.0 UX review.
            add_test(NAME cli_ux_020
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_ux_020.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-ux-020)
            test_disks(cli_ux_020 ${CMAKE_CURRENT_BINARY_DIR}/cli-ux-020 1)
            # The command line's findings from the critique of 0.21.0, part A.
            add_test(NAME cli_critique_021a
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_critique_021a.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-021a)
            # The command line's low findings 30 to 38 of the 0.21.0 critique.
            add_test(NAME cli_critique_021b
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_critique_021b.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-021b)
            add_test(NAME cli_critique_021c
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_critique_021c.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-021c)
            # The command line's findings from the critique of 0.22.0.
            add_test(NAME cli_critique_022
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_critique_022.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-022)
            # Findings 5, 7, 8, 9, 14, 21, 24, 28 and 29 of the 0.22.0 critique.
            add_test(NAME cli_critique_022a
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_critique_022a.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-022a)
            # Findings 11, 20, 22, 23, 25, 26 and 27 of the 0.22.0 critique.
            add_test(NAME cli_critique_022b
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_critique_022b.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-022b)
            # Finding 30 of the 0.22.0 critique: files put back or kept beside
            # are not new at the next scan.
            add_test(NAME cli_critique_022d
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_critique_022d.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-022d)
            # Family C of the 0.23.0 full pass: paths that change and the
            # settings tied to a path.
            add_test(NAME cli_critique_023c
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_critique_023c.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-023c)
            # Family A of the 0.23.0 full pass: drive identity and setup.
            # brodalf-cli-hw is brodalf-cli with a test hook
            # (tests/hw_hook.c) that says what each folder's disk says about
            # itself; it is built for this test only and never shipped.
            add_executable(brodalf-cli-hw cli/main.c tests/hw_hook.c)
            target_link_libraries(brodalf-cli-hw PRIVATE brodalf_core)
            target_include_directories(brodalf-cli-hw PRIVATE src)
            add_test(NAME cli_fixes_023a
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_023a.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-023a)
            # Family E of the 0.23.0 full pass: encryption and the recovery
            # key, with runs cut short at a rename (tests/kill_at_rename.c).
            add_library(kill_at_rename SHARED tests/kill_at_rename.c)
            target_link_libraries(kill_at_rename PRIVATE ${CMAKE_DL_LIBS})
            add_test(NAME cli_critique_023e
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_critique_023e.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-023e
                             $<TARGET_FILE:kill_at_rename>)
            test_disks(cli_critique_023e ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-023e 1)
            # Family D of the 0.23.0 full pass: interruptions and failed
            # writes, with runs killed at a rename (tests/kill_at_rename.c)
            # and writes refused as on a full or read-only disk
            # (tests/fail_io.c).
            add_library(fail_io SHARED tests/fail_io.c)
            target_link_libraries(fail_io PRIVATE ${CMAKE_DL_LIBS})
            add_test(NAME cli_critique_023d
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_critique_023d.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-023d
                             $<TARGET_FILE:kill_at_rename> $<TARGET_FILE:fail_io> $<TARGET_FILE:brodalf-cli-hw>)
            test_disks(cli_critique_023d ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-023d 1)
            # Family F of the 0.23.0 full pass: restore and recover.
            add_test(NAME cli_fixes_023f
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_023f.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-023f
                             --fixture=$<TARGET_FILE:cli_fixture> --hw=$<TARGET_FILE:brodalf-cli-hw>)
            test_disks(cli_fixes_023f ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-023f 2)
            # Family G of the 0.23.0 full pass: the mass-change guard and
            # deleted files.
            add_test(NAME cli_critique_023g
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_critique_023g.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-023g)
            test_disks(cli_critique_023g ${CMAKE_CURRENT_BINARY_DIR}/cli-critique-023g 2)
            # Family B of the 0.23.0 full pass: counting copies and space.
            add_test(NAME cli_fixes_023b
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_023b.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-023b)
            # Family J of the 0.23.0 full pass: other findings (export,
            # many drives, links to the database, backslashes in names,
            # names that differ only in case).
            add_test(NAME cli_fixes_023j
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_023j.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-023j
                             $<TARGET_FILE:fail_io>)
            # Family H of the 0.23.0 full pass: the window app's views, as
            # the engine gives them (the window app's side was checked under Wine).
            add_test(NAME cli_fixes_023h
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_023h.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-023h)
            # Family I of the 0.23.0 full pass: hints, words and docs.
            add_test(NAME cli_fixes_023i
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_023i.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-023i --fail=$<TARGET_FILE:fail_io>)
            # Family M of the 0.23.0 full pass (round 2): the engine and the
            # saved data.
            add_test(NAME cli_fixes_023m
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_023m.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-023m
                             --fixture=$<TARGET_FILE:cli_fixture>)
            test_disks(cli_fixes_023m ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-023m 2)
            # Family L of the 0.23.0 full pass (round 2): counts and wording.
            add_test(NAME cli_fixes_023l
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_023l.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-023l --shim=$<TARGET_FILE:no_dir_flush>)
            # Family C of the 0.24.0 fix check (helper h1): root-move, renamed
            # left-out files, kind changes and empty files in renamed folders.
            add_test(NAME cli_fixes_024h1
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_024h1.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-024h1)
            # Group h2 of the 0.24.0 fix check: a database on a dropped line
            # with an encrypted drive alone (U99); disks with no model and no
            # serial (U104, U223), read through a made-up sysfs.
            add_test(NAME cli_fixes_024h2
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_024h2.py
                             $<TARGET_FILE:brodalf-cli-hw> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-024h2)
            test_disks(cli_fixes_024h2 ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-024h2 2)
            # Group P of the 0.24.0 fix check: waiting roots, stars, earlier
            # names, stopped roots and the recovery sheet's temp files.
            add_test(NAME cli_fixes_024p
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_024p.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-024p --kill=$<TARGET_FILE:kill_at_rename>)
            # Group D of the 0.24.0 fix check: full disks, failed writes and
            # runs cut short that the first fixes covered only in part.
            add_test(NAME cli_fixes_024d
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_024d.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-024d --fail=$<TARGET_FILE:fail_io>
                             --kill=$<TARGET_FILE:kill_at_rename>)
            # Families F and G of the 0.24.0 fix check: restore and recover,
            # the mass-change guard and deleted files.
            add_test(NAME cli_fixes_024fg
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_024fg.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-024fg
                             --fixture=$<TARGET_FILE:cli_fixture> --hw=$<TARGET_FILE:brodalf-cli-hw>)
            test_disks(cli_fixes_024fg ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-024fg 2)
            # Fix check of 0.24.0, group abi: findings 0.24.0 fixed only in part.
            add_test(NAME cli_fixes_024abi
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_024abi.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-024abi --fail=$<TARGET_FILE:fail_io>)
            # Group a of the 0.25.0 critique fixes: which disk a drive or a
            # backup root is on (findings 3, 4, 20, W1, W2).
            add_test(NAME cli_fixes_025a
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_025a.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025a)
            # Critique of 0.25.0, helper b: left-out files and skip lists
            # (root-move several folders up, skip --set over 16 KB, --take-in
            # name rules, a left-out file renamed twice).
            add_test(NAME cli_fixes_025b
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_025b.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025b)
            # Helper g of the 0.25.0 critique fixes: the root-move hold kept
            # in the database (1), a failed left-out merge undone whole (21),
            # the window app's good-copy folder never backed up (W6).
            add_test(NAME cli_fixes_025g
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_025g.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025g
                             --fixture=$<TARGET_FILE:cli_fixture>)
            # Group c of the fixes to the 0.25.0 critique: the mass-change
            # guard and restoring (findings 6, 7, 12 to 17).
            add_test(NAME cli_fixes_025c
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_025c.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025c)
            test_disks(cli_fixes_025c ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025c 2)
            # Helper l3 of the 0.25.0 critique's Low findings: wording, skip
            # lists and small things (27, 31, 33, 34, 39, 42, 46, 49, 60, 61).
            add_test(NAME cli_fixes_025l3
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_025l3.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025l3 --kill=$<TARGET_FILE:kill_at_rename>)
            # Group d of the 0.25.0 critique's fixes: encryption and the
            # recovery key (findings 2, 8, 11, 18 and W3).
            add_test(NAME cli_fixes_025d
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_025d.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025d)
            # Helper b of the 0.26.0 critique's fixes: recovering a database,
            # its passphrase and recovery key (4, 20-24, 34, 59, 63, 70-75).
            add_test(NAME cli_fixes_026b
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_026b.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-026b
                             --kill=$<TARGET_FILE:kill_at_rename>)
            set_tests_properties(cli_fixes_026b PROPERTIES TIMEOUT 600)
            add_test(NAME gui_text_026b
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_026b.py ${CMAKE_CURRENT_SOURCE_DIR})
            # Helper l1 of the 0.25.0 critique's low findings: command-line
            # hints, exit codes and messages (22-24, 35-37, 43, 44, 50-53,
            # 55, 59, 62).
            add_test(NAME cli_fixes_025l1
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_025l1.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025l1
                             --fail=$<TARGET_FILE:fail_io> --kill=$<TARGET_FILE:kill_at_rename>
                             --fixture=$<TARGET_FILE:cli_fixture>)
            test_disks(cli_fixes_025l1 ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025l1 2)
            # Helper d of the 0.26.0 critique's fixes: long names, restores by
            # a date, the mass-change guard and restoring.
            add_test(NAME r2_h1_past
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r2_h1_past.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r2-h1-past)
            # What is alike, however many: no time that grows with its square.
            add_test(NAME r3_m5_many
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_m5_many.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r3-m5-many)
            add_test(NAME r3_m5_cli
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_m5_cli.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r3-m5-cli)
            add_test(NAME r2_k2_catchup
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r2_k2_catchup.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r2-k2-catchup)
            # Contents changed with size and date kept: moved roots, older
            # versions here, disks with no change times.
            add_test(NAME r4_n2_unread
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r4_n2_unread.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r4-n2-unread)
            add_test(NAME r3_m4_cli
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_m4_cli.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r3-m4-cli)
            add_test(NAME cli_fixes_026d
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_026d.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-026d
                             --fixture=$<TARGET_FILE:cli_fixture>
                             --fail=$<TARGET_FILE:fail_io> --kill=$<TARGET_FILE:kill_at_rename>)
            # Helper c of the 0.26.0 critique's fixes: the drive test, which
            # disk a drive is, hints and wording (3, 28, 30, 31, 35, 36,
            # 39-41, 43-47, 53, 77, 79, and 26 and 31 of 0.25.0).
            add_test(NAME cli_fixes_026c
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_026c.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-026c)
            # The database file: its lock, its disk gone, saves that fail,
            # the earlier passphrase, damaged old copies, files by full path.
            add_test(NAME r1_e4_cli
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r1_e4_cli.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r1-e4-cli $<TARGET_FILE:fail_io>
                             $<TARGET_FILE:kill_at_rename>)
            test_disks(r1_e4_cli ${CMAKE_CURRENT_BINARY_DIR}/r1-e4-cli 2)
            # The database used in place: reading, cuts, full disks, copies.
            add_test(NAME r2_rE_db
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r2_rE_db.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r2-rE-db $<TARGET_FILE:fail_io>
                             $<TARGET_FILE:kill_at_rename>)
            test_disks(r2_rE_db ${CMAKE_CURRENT_BINARY_DIR}/r2-rE-db 2)
            set_tests_properties(r2_rE_db PROPERTIES TIMEOUT 600)
            # The disk with the database pulled out in the middle of any job
            # and put back; any page of the database damaged; the power gone
            # with any of the blocks not flushed lost; a database under
            # another's name.
            add_library(r3_m3_away SHARED tests/r3_m3_away.c)
            target_link_libraries(r3_m3_away PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
            add_library(r3_m3_cut SHARED tests/r3_m3_cut.c)
            target_link_libraries(r3_m3_cut PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
            add_test(NAME r3_m3_db_away
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_m3_db_away.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:r3_m3_away> ${CMAKE_CURRENT_BINARY_DIR}/r3-m3-away)
            add_test(NAME r3_m3_damage
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_m3_damage.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/r3-m3-damage)
            # ... nor is what a look found put into one met damaged.
            add_test(NAME r3_i_kept_damaged
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_i_kept_damaged.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/r3-i-kept-damaged)
            add_test(NAME r3_m3_cuts
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_m3_cuts.py
                             $<TARGET_FILE:brodalf-cli-cut> $<TARGET_FILE:r3_m3_cut> ${CMAKE_CURRENT_BINARY_DIR}/r3-m3-cuts 30)
            add_test(NAME r3_m3_names
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_m3_names.py
                             $<TARGET_FILE:brodalf-cli-cut> $<TARGET_FILE:r3_m3_cut> ${CMAKE_CURRENT_BINARY_DIR}/r3-m3-names)
            set_tests_properties(r3_m3_db_away r3_m3_damage r3_i_kept_damaged r3_m3_cuts r3_m3_names PROPERTIES TIMEOUT 900)
            # What recover, a backup that could not save, the sheet, help
            # and READ ME.txt say.
            add_test(NAME r2_g1_cli
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r2_g1_cli.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/r2-g1-cli $<TARGET_FILE:fail_io>)
            # Helper a of the 0.26.0 critique fixes: files and folders the
            # scans could not read, and what every view says of them.
            add_test(NAME cli_fixes_026a
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_026a.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-026a)
            # Helper e of the 0.26.0 critique: readable copies of an encrypted
            # folder, lost drives in those lists, the full copies by drive,
            # extra places, export (15 to 17, 48, 51, 52, 54, 67, 85, 92).
            add_test(NAME cli_fixes_026e
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_026e.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-026e)
            add_test(NAME gui_text_026e
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_026e.py ${CMAKE_CURRENT_SOURCE_DIR})
            # Helper f of the 0.26.0 critique: the German and Spanish window
            # (98 to 108, 111).
            add_test(NAME gui_text_026f
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_026f.py ${CMAKE_CURRENT_SOURCE_DIR}
                             ${CMAKE_C_COMPILER})
            # A folder in a file's place, and moved files matched quickly.
            add_test(NAME r1_e1_cli
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r1_e1_cli.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/r1-e1-cli)
            # Helper g of the second fix round for 0.26.0: scanning, backing
            # up, restoring and the drive test.
            add_test(NAME cli_fixes_026g
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_026g.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-026g
                             --fail=$<TARGET_FILE:fail_io>)
            # Names that are taken on a drive, restores whose folder is not
            # there or goes away, attributes, versions with their dates.
            add_test(NAME r1_e3
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r1_e3.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r1-e3)
            add_test(NAME gui_text_026g
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_026g.py ${CMAKE_CURRENT_SOURCE_DIR})
            add_test(NAME r1_e7_speed
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r1_e7_speed.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r1-e7-speed)
            # Ctrl+C between a question and the read of its answer.
            add_library(r1_f2_ctrl_c SHARED tests/r1_f2_ctrl_c.c)
            target_link_libraries(r1_f2_ctrl_c PRIVATE ${CMAKE_DL_LIBS})
            add_test(NAME r1_f2_ctrl_c
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r1_f2_ctrl_c.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:r1_f2_ctrl_c> ${CMAKE_CURRENT_BINARY_DIR}/r1-f2-ctrl-c)
            # What the command line and the window say of a file whose contents
            # no drive that counts holds; restores with a drive in doubt.
            add_test(NAME r2_g3_cli
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r2_g3_cli.py
                             $<TARGET_FILE:brodalf-cli-hw> $<TARGET_FILE:r2_g3_says> $<TARGET_FILE:fail_io>
                             ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/r2-g3-cli)
            # What every listing command says on some 25 made databases, as
            # text and as JSON, against tests/golden/expected. A difference
            # that is meant: run it with --update and commit the diff.
            add_test(NAME golden
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/golden.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/golden)
            set_tests_properties(golden PROPERTIES PROCESSORS 3)
            # The serious fixes of 0.26.0 that held only in part (fix check
            # 0.26.0, 4 and 20): a drive that may share a disk, a wiped one.
            add_test(NAME cli_fixes_026k
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_026k.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-026k)
            # Second round, helper h: wiped drives, folders that could not be
            # opened, another line's database copies and their keys.
            add_test(NAME cli_fixes_026h
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_026h.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-026h)
            # Drives that are not what they seem: copies gone, clones, older
            # images, wiped ones, no ID file, disk image files.
            add_test(NAME r1_e2_drives
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r1_e2_drives.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r1-e2-drives)
            # What a plugged-in drive really holds decides what counts:
            # ransomware on it, copies gone; places are no identity.
            add_test(NAME r2_g2_drives
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r2_g2_drives.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r2-g2-drives)
            add_test(NAME gui_text_026h
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_026h.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The state of drives, scans and backup roots, in the command
            # line's and the window app's words (tests/r1_e5_clock.c: a clock
            # that is ahead).
            add_library(r1_e5_clock SHARED tests/r1_e5_clock.c)
            target_link_libraries(r1_e5_clock PRIVATE ${CMAKE_DL_LIBS})
            add_test(NAME r1_e5_cli
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r1_e5_cli.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r1-e5-cli $<TARGET_FILE:r1_e5_clock>)
            # What one command says no other takes back (round 3).
            add_test(NAME r3_m1_cli
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_m1_cli.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r3-m1-cli $<TARGET_FILE:r1_e5_clock>)
            add_test(NAME r1_e5_gui
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r1_e5_gui.py ${CMAKE_CURRENT_SOURCE_DIR})
            # Every backup the person starts looks for changes first, and what
            # is said of the files says as of when.
            add_test(NAME r8_w1_gui
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r8_w1_gui.py ${CMAKE_CURRENT_SOURCE_DIR})
            add_test(NAME r8_w1_cli
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r8_w1_cli.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r8-w1-cli)
            # The second fix round after 0.26.0, group i: the window app's
            # headline, details, recovery and restores.
            add_test(NAME gui_text_026i
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_026i.py ${CMAKE_CURRENT_SOURCE_DIR})
            # Every button, menu item and tab a message of the window app
            # sends people to is there (tests/message_targets.py).
            add_test(NAME message_targets
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/message_targets.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's words and their German and Spanish
            # translations that family I of the 0.23.0 pass fixed.
            add_test(NAME gui_text_023i
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_023i.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's counts and words that family L of the 0.23.0
            # pass (round 2) fixed.
            add_test(NAME gui_text_023l
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_023l.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's words for the scan lines of family C of the
            # 0.24.0 fix check (root-move, renamed left-out files).
            add_test(NAME gui_text_024h1
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_024h1.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of group h2 of the 0.24.0 fix check (U99).
            add_test(NAME gui_text_024h2
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_024h2.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of group a of the 0.25.0 critique fixes
            # (findings 3, W2, W4, W5).
            add_test(NAME gui_text_025a
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025a.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of the fix check of 0.26.0 (4, 20, W5).
            add_test(NAME gui_text_026k
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_026k.py ${CMAKE_CURRENT_SOURCE_DIR})
            add_test(NAME gui_text_r2_g2
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_r2_g2.py ${CMAKE_CURRENT_SOURCE_DIR})
            add_test(NAME r3_m4_gui
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_m4_gui.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of group P of the 0.24.0 fix check.
            add_test(NAME gui_text_024p
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_024p.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of group D of the 0.24.0 fix check.
            add_test(NAME gui_text_024d
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_024d.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's words, and their German and Spanish
            # translations, that families F and G of the 0.24.0 fix check fixed.
            add_test(NAME gui_text_024fg
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_024fg.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's screens that family K of the 0.23.0 pass
            # (round 2) fixed: lists at the smallest size, sized buttons.
            add_test(NAME gui_layout_023k
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_layout_023k.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window's painting, layout, scaling and keyboard.
            add_test(NAME r1_e6_gui
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r1_e6_gui.py ${CMAKE_CURRENT_SOURCE_DIR})
            # What restores left alone, plain copies of encrypted folders,
            # missing roots, README, its pictures and the installer.
            add_test(NAME r2_g1_gui
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r2_g1_gui.py ${CMAKE_CURRENT_SOURCE_DIR})
            # Every headline with its button, and ransomware in one order:
            # unplug the drives, clean the PC, then check and restore.
            add_test(NAME r3_m2_gui
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_m2_gui.py ${CMAKE_CURRENT_SOURCE_DIR})
            add_test(NAME r3_m2_cli
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r3_m2_cli.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r3-m2-cli)
            # A new PC, its files and its database from different drives, the
            # steps in every order; and random such stories, some steps killed
            # (r5_q1_newpc.py alone, with seeds, goes through more of them).
            add_test(NAME r5_q1_flow
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r5_q1_flow.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r5-q1-flow)
            add_test(NAME r5_q1_newpc
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r5_q1_newpc.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r5-q1-newpc 0 10 16 19 1015 1016 6188 6189 15027 15028 15038 15039)
            # ... the newer drive encrypted, or its copy of the database
            # damaged; a recovery ended partway.
            add_test(NAME r6_s1_cli
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r6_s1_cli.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r6-s1-cli)
            # A backup cut off, the PC lost: the drive gives back all that is
            # whole on it, and what no list names is said.
            add_test(NAME r7_u1_cut
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r7_u1_cut.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r7-u1-cut)
            # ... also under a temp name, and what the backup read again after
            # the scan; never a copy that was damaged or changed there.
            # What no drive has in its last version, with part of the folder on
            # the new PC already; and any copy of the database there is.
            add_test(NAME r7_u3_back
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r7_u3_back.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r7-u3-back)
            # A drive emptied and filled again, met by a database from before.
            add_test(NAME r8_w4_refilled
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r8_w4_refilled.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r8-w4-refilled)
            # A drive tidied by hand: the next backup to it finds what is gone.
            add_test(NAME r9_x2_tidied
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r9_x2_tidied.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r9-x2-tidied)
            # Changes of many files at once that come with a drive: found and
            # said, and never brought over good files; and random lives of a
            # PC with and without one (alone, with seeds, it goes through more).
            # With --files each file is followed: encrypted a few at a time, and
            # the person's own work in the same scans.
            add_test(NAME r9_x3_changes
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r9_x3_changes.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r9-x3-changes)
            add_test(NAME r9_x3_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r9_x3_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r9-x3-stories 0-7 101 121 129 217 221 1271 1311 6027 6075 6099 10003 10065)
            add_test(NAME r10_y1_byfile
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r10_y1_byfile.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r10-y1-byfile)
            add_test(NAME r10_y1_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r9_x3_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r10-y1-stories --files 1 2 53 68 70 152 160 165 196 384 389 5110 7050 7096 7283 7293 11027 13042)
            # An attack that leaves the start of the files or every other block,
            # and one that begins while a backup runs.
            add_test(NAME r11_z2_parts
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r11_z2_parts.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r11-z2-parts)
            add_test(NAME r11_z2_meanwhile
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r11_z2_meanwhile.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r11-z2-meanwhile)
            add_test(NAME r11_z2_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r9_x3_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r11-z2-stories --files --parts 1 2 40 60 70 75 1016 1018 1022 1053 1058 60007 61007)
            # What the person encrypted, vaults and big jobs of their own beside
            # an attack: a restore undoes the attack alone and loses no file in
            # silence. And random lives, with every way back that is offered.
            add_test(NAME r12_a1_own
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r12_a1_own.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r12-a1-own)
            add_test(NAME r12_a1_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r12_a1_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r12-a1-stories 1-8 101 106 116 133 221 370 408 523 705 5103)
            # A change goes back whole, one that was answered stays, and random
            # lives with every way to restore: nothing is missing without a word
            # (with --old <cli>, no less comes than with that version).
            add_test(NAME r12_b1_whole
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r12_b1_whole.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r12-b1-whole)
            add_test(NAME r12_b1_against
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r12_b1_against.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r12-b1-against 1-12 725 756 811 1093 1094 8052)
            # Too few for a warning: files encrypted under other names or in small
            # pieces, and the ordinary work that looks like it; then random lives.
            add_test(NAME r13_c2_names
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r13_c2_names.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r13-c2-names)
            add_test(NAME r13_c2_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r13_c2_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r13-c2-stories 1-20 2515 3026 3246 3385 3565 4179 5077 6010)
            # What a restore after an attack leaves out it names, and what it says is
            # so: an ending used in two ways, an attack that comes back, twins, files
            # that no drive has, and the person's own big job; then random lives.
            add_test(NAME r14_d2_whole
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r14_d2_whole.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r14-d2-whole)
            # A change that was undone is over, and only then; junk cleared away, files
            # forgotten, and all of what was asked for; then random months.
            add_test(NAME r15_e1_over
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r15_e1_over.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r15-e1-over)
            # Bare disks used one after the other in one dock, and disks that say no
            # number: the right answer and the wrong one, and the way back; then stories.
            add_test(NAME r16_f1_docks
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r16_f1_docks.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r16-f1-docks)
            add_test(NAME r16_f1_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r16_f1_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r16-f1-stories 0 8)
            # A disk that looks like a drive: each row of the table (how alike, what was
            # said, the drive seen since), and what a wrong answer leaves; then stories.
            add_test(NAME r17_g1_alike
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r17_g1_alike.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r17-g1-alike)
            add_test(NAME r17_g1_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r17_g1_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r17-g1-stories 0 10)
            # Alike disks formatted and used again stay as many disks as they were; a new PC
            # with only the older of two drives that took turns at one place.
            add_test(NAME r18_h1_reuse
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r18_h1_reuse.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r18-h1-reuse)
            # Two copies of the database that parted (a lost PC, two PCs): of what each knows of
            # a drive the newest holds, and one disk never counts under two names.
            add_test(NAME r19_drive_news
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r19_drive_news.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r19-drive-news)
            add_test(NAME r15_e1_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r15_e1_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r15-e1-stories 1-8 59 63 65 79 89 112 120)
            add_test(NAME r14_d2_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r14_d2_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r14-d2-stories
                             1-16 310 398 641 1001 1040 1451 2589 2812 2987)
            add_test(NAME r7_u3_lines
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r7_u3_lines.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r7-u3-lines)
            add_test(NAME r7_u2_cut
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r7_u2_cut.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r7-u2-cut)
            # What a cut backup had read again, and what the person did with the
            # file since: which contents are its last; each order, and random
            # stories (alone, with seeds, it goes through more).
            add_library(r10_y2_shut SHARED tests/r10_y2_shut.c)
            target_link_libraries(r10_y2_shut PRIVATE ${CMAKE_DL_LIBS})
            add_test(NAME r10_y2_orders
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r10_y2_orders.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r10-y2-orders)
            add_test(NAME r10_y2_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r10_y2_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r10-y2-stories 0 4 11 14 41 42 48 51)
            # Drives whose disk is plugged in without its copies, anywhere; and
            # the BRODALF folder moved or renamed on one.
            add_test(NAME r11_z1_drives
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r11_z1_drives.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r11-z1-drives)
            add_test(NAME r11_z1_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r11_z1_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r11-z1-stories 0 14)
            # Commands that only read or that refuse change nothing, however
            # the drives stand and after a job cut short.
            add_test(NAME r12_a2_reads
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r12_a2_reads.py
                             $<TARGET_FILE:brodalf-cli-hw> $<TARGET_FILE:cli_fixture> $<TARGET_FILE:kill_at_rename>
                             ${CMAKE_CURRENT_BINARY_DIR}/r12-a2-reads)
            # A drive whose folder was moved is put back, not replaced.
            add_test(NAME r12_a2_moved
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r12_a2_moved.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r12-a2-moved)
            # A drive set up in a folder counts again once a disk that looked
            # like it is another drive.
            add_test(NAME r12_b2_folder
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r12_b2_folder.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r12-b2-folder)
            # A drive copied whole to a new disk, and both kept: what only one of
            # them has is said to be there, and comes back from it.
            add_test(NAME r13_c1_clones
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r13_c1_clones.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r13-c1-clones)
            add_test(NAME r13_c1_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r13_c1_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r13-c1-stories 0 12)
            # What a person gives a disk away for, or a file up: said only when
            # it is certain.
            add_test(NAME r14_d1_certain
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r14_d1_certain.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r14-d1-certain)
            add_test(NAME r14_d1_stories
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r14_d1_stories.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r14-d1-stories 0 10)
            # A drive is looked for once Windows has given it its letter.
            add_test(NAME r12_a2_letters
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r12_a2_letters.py ${CMAKE_CURRENT_SOURCE_DIR}
                             ${CMAKE_C_COMPILER})
            # Another disk at the drive letter of a backup root; and disks that
            # keep no change times (FAT32, exFAT), whose files are read again in
            # turns.
            add_test(NAME r8_w2_roots
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r8_w2_roots.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r8-w2-roots)
            add_test(NAME r8_w2_turns
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r8_w2_turns.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r8-w2-turns)
            # A restore into the backup root itself that is not finished: the
            # files not back yet are not deleted ones.
            add_test(NAME r4_n1_restore
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r4_n1_restore.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r4-n1-restore)
            # Copies once marked missing or damaged are tried again by a
            # restore; copies that give read errors are not damaged ones.
            add_test(NAME r5_q2_marked
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r5_q2_marked.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r5-q2-marked)
            # A file whose size and times stay while its contents change, and
            # the disk's journal.
            add_executable(r5_q3_journal tests/r5_q3_journal.c)
            target_link_libraries(r5_q3_journal PRIVATE brodalf_core)
            target_include_directories(r5_q3_journal PRIVATE src)
            add_test(NAME r5_q3_journal COMMAND r5_q3_journal)
            # A change of many files that was backed up can still be undone.
            add_executable(r5_q3_past tests/r5_q3_past.c tests/hw_hook.c)
            target_link_libraries(r5_q3_past PRIVATE brodalf_core)
            target_include_directories(r5_q3_past PRIVATE src)
            add_test(NAME r5_q3_undo
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r5_q3_undo.py
                             $<TARGET_FILE:brodalf-cli-hw> $<TARGET_FILE:r5_q3_past> ${CMAKE_CURRENT_BINARY_DIR}/r5-q3-undo)
            # What a restore leaves out it says: files a skip rule leaves out,
            # deleted ones, those gone before a date near such a change.
            add_test(NAME r8_w3_kept
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r8_w3_kept.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r8-w3-kept)
            # A folder that a skip rule left out for a while, renamed or not,
            # is like any other once the rule is gone; and what is out is
            # shown, with why.
            add_test(NAME r9_x1_left_out
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r9_x1_left_out.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r9-x1-left-out)
            # Random stories of that, the PC lost at the end (with seeds, alone,
            # it goes through more of them).
            add_test(NAME r9_x1_story
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r9_x1_story.py
                             $<TARGET_FILE:brodalf-cli-hw> ${CMAKE_CURRENT_BINARY_DIR}/r9-x1-story 0 25 50 51 76 77 82 83 138 139)
            # A restore after such a change says first what comes back as it
            # left it, and undoing one leaves later work alone.
            add_executable(r6_s2_past tests/r6_s2_past.c tests/hw_hook.c)
            target_link_libraries(r6_s2_past PRIVATE brodalf_core)
            target_include_directories(r6_s2_past PRIVATE src)
            add_test(NAME r6_s2_restore
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/r6_s2_restore.py
                             $<TARGET_FILE:brodalf-cli-hw> $<TARGET_FILE:r6_s2_past> ${CMAKE_CURRENT_BINARY_DIR}/r6-s2-restore)
            # The disk's change journal could not tell: kept, and said once.
            add_executable(r6_s2_journal tests/r6_s2_journal.c)
            target_link_libraries(r6_s2_journal PRIVATE brodalf_core)
            target_include_directories(r6_s2_journal PRIVATE src)
            add_test(NAME r6_s2_journal COMMAND r6_s2_journal)
            # The window app's side of the fix check of 0.24.0, group abi.
            add_test(NAME gui_text_024abi
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_024abi.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of the critique of 0.25.0, helper b.
            add_test(NAME gui_text_025b
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025b.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of helper c of the 0.26.0 critique's
            # fixes (3, 28, 29, 36, 47, 77, 84, and W5 of 0.25.0).
            add_test(NAME gui_text_026c
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_026c.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of helper l1 of the 0.25.0 critique's low
            # findings (37, 53).
            add_test(NAME gui_text_025l1
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025l1.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of helper l3 of the 0.25.0 critique's Low
            # findings (31, 33, 39, 42, 49).
            add_test(NAME gui_text_025l3
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025l3.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of helper d of the 0.26.0 critique's fixes.
            add_test(NAME gui_text_026d
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_026d.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of helper g of the 0.25.0 critique fixes.
            add_test(NAME gui_text_025g
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025g.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of group c of the fixes to the 0.25.0
            # critique (the mass-change guard and restoring).
            add_test(NAME gui_text_025c
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025c.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of group d of the 0.25.0 critique's fixes.
            add_test(NAME gui_text_025d
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025d.py ${CMAKE_CURRENT_SOURCE_DIR})
            # Fixes for the 0.25.0 critique, helper e: no room for an empty
            # file (9), a root emptied and refilled (10).
            add_test(NAME cli_fixes_025e
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_025e.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025e)
            # Helper l2 of the fixes for the 0.25.0 critique's Low findings:
            # drives, extra places, encryption and recover.
            add_test(NAME cli_fixes_025l2
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_025l2.py
                             $<TARGET_FILE:brodalf-cli> $<TARGET_FILE:brodalf-cli-hw>
                             ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025l2)
            # The window app's side of helper e: the good copy of a damaged
            # file put back in its place (W6).
            add_test(NAME gui_text_025e
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025e.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of helper l2 of the Low findings: an extra
            # place's limit, Encryption's plain copies, Recover's save times.
            add_test(NAME gui_text_025l2
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025l2.py ${CMAKE_CURRENT_SOURCE_DIR})
            # The window app's side of helper f: the Next backup tab for a
            # drive on the same disk as another drive (W5).
            add_test(NAME gui_text_025f
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025f.py ${CMAKE_CURRENT_SOURCE_DIR})
            # Helper l4 of the 0.25.0 critique's Low findings: the window
            # app's states and counts (W7-W10, W12-W19, W22), and a drive
            # where nothing fits gets no copy of BRODALF's program (W12).
            add_test(NAME gui_text_025l4
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025l4.py ${CMAKE_CURRENT_SOURCE_DIR})
            add_test(NAME cli_fixes_025l4
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_025l4.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025l4)
            # Helper l5 of the 0.25.0 critique's Low findings: the window
            # app's text, layout and translations, and the README (W11, W20,
            # W21, W23 to W30); the recovery sheet's extra place (W27).
            add_test(NAME gui_text_025l5
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_025l5.py ${CMAKE_CURRENT_SOURCE_DIR})
            add_test(NAME cli_fixes_025l5
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_fixes_025l5.py
                             $<TARGET_FILE:brodalf-cli> ${CMAKE_CURRENT_BINARY_DIR}/cli-fixes-025l5)
            # Fixes for the 0.26.0 critique, helper a: the window's side.
            add_test(NAME gui_text_026a
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_text_026a.py ${CMAKE_CURRENT_SOURCE_DIR})
        endif()
        # A folder flush that fails, for cli_fixes_023l.
        add_library(no_dir_flush SHARED tests/no_dir_flush.c)
        target_link_libraries(no_dir_flush PRIVATE ${CMAKE_DL_LIBS})
    endif()
    # Power cuts on Windows: the recorder (tests/crashfs/crashfs_win.c, put
    # into brodalf-cli.exe before it runs by crashfs_win_run.exe), for
    # tests/crashfs/power_cut_win.py. That test needs volumes of each kind
    # made for it, so CI runs it (c-core.yml, power-cut-windows), not ctest.
    # Never shipped.
    if(WIN32)
        add_library(crashfs_win SHARED tests/crashfs/crashfs_win.c)
        set_target_properties(crashfs_win PROPERTIES PREFIX "")
        add_executable(crashfs_win_run tests/crashfs/crashfs_win_run.c)
        target_link_libraries(crashfs_win_run PRIVATE shell32)
        if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(crashfs_win PRIVATE -Wall -Wextra -Wno-unused-parameter)
            target_compile_options(crashfs_win_run PRIVATE -Wall -Wextra -Wno-unused-parameter)
        endif()
    endif()
    # The tests make their folders and the catalogs' working copies in the
    # temp folder: under ctest that is one inside the build folder, made
    # before and removed after them, so a test that stops half way (or one
    # that does not tidy up after itself) leaves nothing in the system's.
    set(BRODALF_TEST_TMP ${CMAKE_CURRENT_BINARY_DIR}/test-tmp)
    add_test(NAME test_tmp_make COMMAND ${CMAKE_COMMAND} -E make_directory ${BRODALF_TEST_TMP})
    add_test(NAME test_tmp_remove COMMAND ${CMAKE_COMMAND} -E remove_directory ${BRODALF_TEST_TMP})
    set_tests_properties(test_tmp_make PROPERTIES FIXTURES_SETUP brodalf_test_tmp)
    set_tests_properties(test_tmp_remove PROPERTIES FIXTURES_CLEANUP brodalf_test_tmp)
    set_tests_properties(core crypto blake3 misc memory gaps flow_main flow_cli flow_scan flow_restore flow_tests flow_shadow ${BRODALF_WINDOWS_TESTS} read_back flow_drives drive_content many_files big_database PROPERTIES
                         FIXTURES_REQUIRED brodalf_test_tmp
                         ENVIRONMENT "TMPDIR=${BRODALF_TEST_TMP};TMP=${BRODALF_TEST_TMP};TEMP=${BRODALF_TEST_TMP}")
    set_tests_properties(still_missing PROPERTIES
                         FIXTURES_REQUIRED brodalf_test_tmp
                         ENVIRONMENT "TMPDIR=${BRODALF_TEST_TMP};TMP=${BRODALF_TEST_TMP};TEMP=${BRODALF_TEST_TMP}")
    set_tests_properties(catalog_saves PROPERTIES
                         FIXTURES_REQUIRED brodalf_test_tmp
                         ENVIRONMENT "TMPDIR=${BRODALF_TEST_TMP};TMP=${BRODALF_TEST_TMP};TEMP=${BRODALF_TEST_TMP}")
    set_tests_properties(flow_rescan open_recovery PROPERTIES
                         FIXTURES_REQUIRED brodalf_test_tmp
                         ENVIRONMENT "TMPDIR=${BRODALF_TEST_TMP};TMP=${BRODALF_TEST_TMP};TEMP=${BRODALF_TEST_TMP}")
    set_tests_properties(power_jobs needs_check PROPERTIES
                         FIXTURES_REQUIRED brodalf_test_tmp
                         ENVIRONMENT "TMPDIR=${BRODALF_TEST_TMP};TMP=${BRODALF_TEST_TMP};TEMP=${BRODALF_TEST_TMP}")
    # Every database a test closes is counted again from its tables and
    # compared with what the views go by (bd_audit in src/facts.c).
    get_property(BRODALF_TESTS DIRECTORY PROPERTY TESTS)
    foreach(t ${BRODALF_TESTS})
        set_property(TEST ${t} APPEND PROPERTY ENVIRONMENT "BRODALF_AUDIT=1")
    endforeach()
endif()

if(WIN32)
    add_executable(brodalf WIN32 gui/main.c gui/brodalf.rc)
    # The translations are built into the .exe (tools/lang.py checks them).
    file(GLOB BRODALF_PO ${CMAKE_CURRENT_SOURCE_DIR}/gui/lang/*.po)
    set_source_files_properties(gui/brodalf.rc PROPERTIES OBJECT_DEPENDS "${BRODALF_PO}")
    target_link_libraries(brodalf PRIVATE brodalf_core comctl32 shell32 ole32 uuid uxtheme)
    target_compile_definitions(brodalf PRIVATE UNICODE _UNICODE)
    if(MSVC)
        # The manifest is embedded through the .rc file.
        set_target_properties(brodalf PROPERTIES LINK_FLAGS "/MANIFEST:NO")
    else()
        target_link_options(brodalf PRIVATE -municode)
        target_compile_options(brodalf PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endif()
