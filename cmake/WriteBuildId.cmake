# Writes SENCHA_BUILD_ID into a header, and leaves the header alone when it already says so.
#
#   cmake -DBUILD_ID=<id or empty> -DFOLDER=<sources> -DOUTPUT=<header> -P WriteBuildId.cmake
#
# With no id it is the commit the folder is at, and "-dirty" after it when tracked files differ.
# Outside a git repository it is empty. Tags are excluded, so it is always the commit's hash.
cmake_minimum_required(VERSION 3.21)

if(BUILD_ID STREQUAL "")
    execute_process(
        COMMAND git --no-optional-locks -C "${FOLDER}" describe --always --dirty --abbrev=12 --exclude=*
        OUTPUT_VARIABLE BUILD_ID
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
elseif(NOT BUILD_ID MATCHES "^[A-Za-z0-9._+-]+$")
    message(FATAL_ERROR "SENCHA_BUILD_ID is '${BUILD_ID}', and may hold letters, digits and . _ + - only")
endif()
file(CONFIGURE OUTPUT "${OUTPUT}" @ONLY CONTENT "#pragma once
#define SENCHA_BUILD_ID \"@BUILD_ID@\"
")
