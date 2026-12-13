# Puts everything the launcher needs to make the game's code on the player's computer into <OUT>/compiler, and the code
# generator into <OUT> beside the runtime library it uses (src/game_code.cpp). Nothing here comes from the game.
#   cmake -DROOT=<repository> -DSDK=<ReXGlue SDK> -DCOMPILER=<tools/game-compiler/...> -DRUNNER=<rexglue> -DOUT=<folder> -P stage.cmake

cmake_minimum_required(VERSION 3.25)

# What the module includes, found with clang -H. A missing header fails the build of the module, so the list is safe.
set(clang_headers
    __stddef_header_macro.h __stddef_max_align_t.h __stddef_null.h __stddef_nullptr_t.h __stddef_offsetof.h
    __stddef_ptrdiff_t.h __stddef_size_t.h __stddef_wchar_t.h crc32intrin.h emmintrin.h limits.h mmintrin.h pmmintrin.h
    popcntintrin.h smmintrin.h stddef.h stdint.h tmmintrin.h xmmintrin.h)
set(simde_headers
    check.h debug-trap.h hedley.h simde-align.h simde-arch.h simde-common.h simde-constify.h simde-detect-clang.h
    simde-diagnostic.h simde-f16.h simde-features.h simde-math.h x86/avx.h x86/avx2.h x86/mmx.h x86/sse.h x86/sse2.h
    x86/sse3.h x86/sse4.1.h x86/sse4.2.h x86/ssse3.h)
set(rex_headers image_info.h platform/fpscr.h ppc/context.h ppc/func.h ppc/intrinsics.h)

if(WIN32)
    set(exe .exe)
endif()
set(to "${OUT}/compiler")
set(staged "")
function(stage from name)
    if(NOT EXISTS "${from}")
        message(FATAL_ERROR "Missing ${from} (tools/build-game-compiler.ps1 or tools/build-game-compiler.sh makes the compiler)")
    endif()
    get_filename_component(folder "${to}/${name}" DIRECTORY)
    file(MAKE_DIRECTORY "${folder}")
    file(COPY_FILE "${from}" "${to}/${name}" ONLY_IF_DIFFERENT)
    set(staged "${staged};${name}" PARENT_SCOPE)
endfunction()

stage("${COMPILER}/gw2cc${exe}" "gw2cc${exe}")
foreach(name geometry_wars_retro_evolved_2_manifest.toml config/overrides.toml config/discovered-functions.toml)
    stage("${ROOT}/${name}" "${name}")
endforeach()
file(GLOB_RECURSE sources RELATIVE "${ROOT}/game-code" "${ROOT}/game-code/*")
list(REMOVE_ITEM sources stage.cmake)
foreach(name ${sources})
    stage("${ROOT}/game-code/${name}" "module/${name}")
endforeach()
foreach(name ${clang_headers})
    stage("${COMPILER}/include/${name}" "module/clang/${name}")
endforeach()
foreach(name ${simde_headers})
    stage("${SDK}/include/simde/${name}" "module/include/simde/${name}")
endforeach()
foreach(name ${rex_headers})
    stage("${SDK}/include/rex/${name}" "module/include/rex/${name}")
endforeach()

# Files of an earlier version would change the module's key.
file(GLOB_RECURSE present RELATIVE "${to}" "${to}/*")
foreach(name ${present})
    if(NOT name IN_LIST staged)
        file(REMOVE "${to}/${name}")
    endif()
endforeach()

# rexglue.exe opens files with UTF-8 names through functions that use the system's code page, so it fails in a folder
# with an umlaut in its name. Its manifest makes UTF-8 the code page of the process (Windows 10 1903 and later).
if(WIN32)
    file(COPY_FILE "${RUNNER}" "${OUT}/rexglue.tmp")
    execute_process(COMMAND "${POWERSHELL}" -NoProfile -ExecutionPolicy Bypass -File "${ROOT}/tools/set-utf8-manifest.ps1"
        -Program "${OUT}/rexglue.tmp" COMMAND_ERROR_IS_FATAL ANY)
    file(COPY_FILE "${OUT}/rexglue.tmp" "${OUT}/rexglue.exe" ONLY_IF_DIFFERENT)
    file(REMOVE "${OUT}/rexglue.tmp")
    # rexglue.exe uses the release runtime library; Debug and RelWithDebInfo builds stage only their own.
    get_filename_component(runner_dir "${RUNNER}" DIRECTORY)
    file(COPY_FILE "${runner_dir}/rexruntime.dll" "${OUT}/rexruntime.dll" ONLY_IF_DIFFERENT)
else()
    file(COPY_FILE "${RUNNER}" "${OUT}/rexglue" ONLY_IF_DIFFERENT)
endif()
