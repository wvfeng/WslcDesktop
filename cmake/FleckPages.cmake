set(page "${CMAKE_SOURCE_DIR}/src/Views/MainWindow.fleck")
add_custom_command(OUTPUT main_page.c main_page.hpp
  COMMAND Sunfleck::fleckc --symbol desktop "${page}" main_page.c
  COMMAND Sunfleck::fleckc --format cpp --symbol desktop "${page}" main_page.hpp
  DEPENDS Sunfleck::fleckc "${page}" VERBATIM)
target_sources(WslcDesktop PRIVATE main_page.c main_page.hpp)
target_include_directories(WslcDesktop PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
