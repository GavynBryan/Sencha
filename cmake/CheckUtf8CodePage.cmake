# Fails for a program built without sencha_utf8_code_page().
#
#   cmake -DPROGRAMS=<exe>[;<exe>...] -P CheckUtf8CodePage.cmake
if(NOT PROGRAMS)
    message(FATAL_ERROR "no programs to check")
endif()
foreach(program IN LISTS PROGRAMS)
    file(STRINGS "${program}" declared REGEX "activeCodePage.*UTF-8" LIMIT_COUNT 1)
    if(NOT declared)
        message(SEND_ERROR "${program} does not read its text as UTF-8")
    endif()
endforeach()
