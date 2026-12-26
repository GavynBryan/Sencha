# Makes DESTINATION hold the files of SOURCE that FILES lists, one to a line, and no other
# apart from dot-folders such as .cooked. What was cooked from a file that is gone goes with it.
cmake_minimum_required(VERSION 3.21)

file(STRINGS "${FILES}" _wanted)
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
