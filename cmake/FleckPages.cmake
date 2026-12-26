set(page "${CMAKE_SOURCE_DIR}/src/Views/MainWindow.fleck")
sunfleck_compile_page(desktop_page INPUT "${page}" OUTPUT main_page.c
  FORMAT c SYMBOL desktop BINDINGS main_page.hpp)
add_dependencies(WslcDesktop desktop_page)
target_sources(WslcDesktop PRIVATE main_page.c main_page.hpp src/Views/DesktopView.cpp)
target_include_directories(WslcDesktop PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

# Only captions referenced by Fleck need an entry in the UI resource dictionary.
# Confirmation messages, error text and log strings stay in the language pack.
file(GLOB_RECURSE views CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/Views/*.fleck")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${views})
set(captions "")
foreach(view IN LISTS views)
  file(READ "${view}" markup)
  string(REGEX MATCHALL "DynamicResource (Text|Icon)_[A-Za-z0-9_]+" keys "${markup}")
  list(APPEND captions ${keys})
endforeach()
list(REMOVE_DUPLICATES captions)
list(SORT captions)
list(TRANSFORM captions REPLACE "^DynamicResource (.*)$" "\"\\1\",")
list(JOIN captions "\n" captions)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/view_captions.inc" CONTENT "${captions}\n")
