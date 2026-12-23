# Fuzz targets (libFuzzer: needs clang). Only built with -DFILEEM_FUZZ=ON, see the linux-fuzz preset
# and CPP.md. The targets link the Qt-free libraries only; the code under test is instrumented through
# CMAKE_C_FLAGS / CMAKE_CXX_FLAGS of the preset (-fsanitize=fuzzer-no-link,address,undefined).
foreach(target psd raw netpbm jpeg2000 tga svg tracker sid)  # tracker, sid: libopenmpt, libsidplayfp
    add_executable(fuzz_${target} fuzz_${target}.cpp)
    target_link_libraries(fuzz_${target} PRIVATE fileem_img)
    target_compile_options(fuzz_${target} PRIVATE -fsanitize=fuzzer-no-link)
    target_link_options(fuzz_${target} PRIVATE -fsanitize=fuzzer,address,undefined)
    fileem_warnings(fuzz_${target})
endforeach()

# the preview's text checks and formatters (core/text_check, with yaml-cpp)
add_executable(fuzz_text_check fuzz_text_check.cpp)
target_link_libraries(fuzz_text_check PRIVATE fileem_core)
target_compile_options(fuzz_text_check PRIVATE -fsanitize=fuzzer-no-link)
target_link_options(fuzz_text_check PRIVATE -fsanitize=fuzzer,address,undefined)
fileem_warnings(fuzz_text_check)

# certificates, Base64, PowerPoint / Excel and the archive tree (2026-12-08)
add_executable(fuzz_documents fuzz_documents.cpp)
target_link_libraries(fuzz_documents PRIVATE fileem_core)
target_compile_options(fuzz_documents PRIVATE -fsanitize=fuzzer-no-link)
target_link_options(fuzz_documents PRIVATE -fsanitize=fuzzer,address,undefined)
fileem_warnings(fuzz_documents)

# compiled Java classes, STL / OBJ models, files as text or raw (2026-12-22)
add_executable(fuzz_preview_files fuzz_preview_files.cpp)
target_link_libraries(fuzz_preview_files PRIVATE fileem_core)
target_compile_options(fuzz_preview_files PRIVATE -fsanitize=fuzzer-no-link)
target_link_options(fuzz_preview_files PRIVATE -fsanitize=fuzzer,address,undefined)
fileem_warnings(fuzz_preview_files)

add_executable(fuzz_seeds make_seeds.cpp)
target_link_libraries(fuzz_seeds PRIVATE fileem_fixtures)
fileem_warnings(fuzz_seeds)
