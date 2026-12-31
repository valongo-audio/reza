# Every menu of Reza gets its style: they are opened only through reza::ui::menus::show (Source/ui/RezaLookAndFeel.h). JUCE gives a menu opened
# any other way its own look, which only shows on screen, so it is checked here. A dialog with lists or text fields is a window of its own and
# would need the same style: there is none, and one is not added unnoticed. Run by ctest: cmake -DROOT=<repo> -P cmake/CheckMenus.cmake
file(GLOB_RECURSE sources "${ROOT}/Source/*.h" "${ROOT}/Source/*.cpp")
list(LENGTH sources count)
if(count LESS 30)
    message(FATAL_ERROR "CheckMenus: only ${count} sources found under '${ROOT}'")
endif()

set(bad "")
foreach(path IN LISTS sources)
    if(path MATCHES "/ui/RezaLookAndFeel\\.h$")
        continue()
    endif()
    file(READ "${path}" text)
    if(text MATCHES "showMenuAsync|showWithOptionalCallback|[.>]showMenu *\\(|[.>]showAt *\\(")
        list(APPEND bad "${path}: opens a menu without menus::show")
    endif()
    if(text MATCHES "[.>](addTextEditor|addComboBox) *\\(")
        list(APPEND bad "${path}: a dialog with fields, whose menus would not get the style")
    endif()
endforeach()

if(bad)
    list(JOIN bad "\n  " lines)
    message(FATAL_ERROR "CheckMenus:\n  ${lines}")
endif()
