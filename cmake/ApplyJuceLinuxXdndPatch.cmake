# Applies the Linux X11 XDND fixes to the fetched JUCE tree (idempotent).
# Covers:
#   - Outbound text/uri-list RFC 2483/3986 percent-encoding + CRLF, TARGETS & property==None SelectionRequest, repeat-drag state reset
#   - Inbound XDND v3..v5 (direct child and host-forwarded), robust file:// URI-list parsing, accurate XdndStatus accept/reject, and XdndFinished accepted/action
function(valongo_apply_juce_linux_xdnd_patch juce_source_dir patch_file)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        return()
    endif()

    find_package(Git REQUIRED)

    execute_process(
        COMMAND "${GIT_EXECUTABLE}" apply --ignore-whitespace --reverse --check "${patch_file}"
        WORKING_DIRECTORY "${juce_source_dir}"
        RESULT_VARIABLE _already_applied
        OUTPUT_QUIET
        ERROR_QUIET
    )

    if(_already_applied EQUAL 0)
        return()
    endif()

    execute_process(
        COMMAND "${GIT_EXECUTABLE}" apply --ignore-whitespace --whitespace=nowarn "${patch_file}"
        WORKING_DIRECTORY "${juce_source_dir}"
        RESULT_VARIABLE _apply_result
        ERROR_VARIABLE _apply_err
    )

    if(NOT _apply_result EQUAL 0)
        message(FATAL_ERROR "Failed to apply JUCE Linux XDND patch (${patch_file}): ${_apply_err}")
    endif()

    message(STATUS "Applied JUCE Linux XDND patch: ${patch_file}")
endfunction()
