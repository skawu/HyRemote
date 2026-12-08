include_guard(GLOBAL)

# Shared qmake/CMake source inventory. Group selection remains in each existing target.
function(hyremote_shared_sources group output)
    set(_inventory "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/hyremote-shared-sources.pri")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_inventory}")
    file(STRINGS "${_inventory}" _sources REGEX "^HYREMOTE_${group}_SOURCES [+]= ")
    if(NOT _sources)
        message(FATAL_ERROR "Missing shared HyRemote source group: ${group}")
    endif()
    list(TRANSFORM _sources REPLACE "^HYREMOTE_${group}_SOURCES [+]= " "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../")
    set(${output} "${_sources}" PARENT_SCOPE)
endfunction()
