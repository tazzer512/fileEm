# Fuzz targets (libFuzzer: needs clang). Only built with -DFILEEM_FUZZ=ON, see the linux-fuzz preset
# and CPP.md. The targets link the Qt-free libraries only; the code under test is instrumented through
# CMAKE_C_FLAGS / CMAKE_CXX_FLAGS of the preset (-fsanitize=fuzzer-no-link,address,undefined).
foreach(target psd raw netpbm jpeg2000)
    add_executable(fuzz_${target} fuzz_${target}.cpp)
    target_link_libraries(fuzz_${target} PRIVATE fileem_img)
    target_compile_options(fuzz_${target} PRIVATE -fsanitize=fuzzer-no-link)
    target_link_options(fuzz_${target} PRIVATE -fsanitize=fuzzer,address,undefined)
    fileem_warnings(fuzz_${target})
endforeach()

add_executable(fuzz_seeds make_seeds.cpp)
target_link_libraries(fuzz_seeds PRIVATE fileem_fixtures)
fileem_warnings(fuzz_seeds)
