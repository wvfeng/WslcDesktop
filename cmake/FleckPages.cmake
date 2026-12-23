set(page "${CMAKE_SOURCE_DIR}/src/Views/MainWindow.fleck")
sunfleck_compile_page(desktop_page INPUT "${page}" OUTPUT main_page.c
  FORMAT c SYMBOL desktop BINDINGS main_page.hpp)
add_dependencies(WslcDesktop desktop_page)
target_sources(WslcDesktop PRIVATE main_page.c main_page.hpp src/Views/DesktopView.cpp)
target_include_directories(WslcDesktop PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
