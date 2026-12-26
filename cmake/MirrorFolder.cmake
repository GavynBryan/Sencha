# Makes DESTINATION hold the files SOURCE does, apart from dot-folders such as .cooked.
# What was cooked from a file that is gone goes with it.
file(GLOB_RECURSE _wanted RELATIVE "${SOURCE}" "${SOURCE}/*")
list(FILTER _wanted EXCLUDE REGEX "(^|/)\\.")
foreach(_file IN LISTS _wanted)
    get_filename_component(_folder "${DESTINATION}/${_file}" DIRECTORY)
    file(MAKE_DIRECTORY "${_folder}")
    file(COPY_FILE "${SOURCE}/${_file}" "${DESTINATION}/${_file}" ONLY_IF_DIFFERENT)
endforeach()

file(GLOB_RECURSE _held RELATIVE "${DESTINATION}" "${DESTINATION}/*")
list(FILTER _held EXCLUDE REGEX "(^|/)\\.")
foreach(_file IN LISTS _held)
    if(NOT _file IN_LIST _wanted)
        file(REMOVE "${DESTINATION}/${_file}")
        file(REMOVE_RECURSE "${DESTINATION}/.cooked")
    endif()
endforeach()
