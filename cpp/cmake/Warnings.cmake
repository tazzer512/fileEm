# Warnings as errors, for our targets only (never for FetchContent'ed code).
function(fileem_warnings target)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
endfunction()
