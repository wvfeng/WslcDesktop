set(page "${CMAKE_SOURCE_DIR}/src/Views/MainWindow.fleck")
set(views Navigation ResourceWorkspace Projects Preferences ActionForm StatusBar Prompt)
foreach(view IN LISTS views)
  set(resource "${CMAKE_SOURCE_DIR}/src/Views/${view}.fleck")
  list(APPEND view_files "${resource}")
  list(APPEND view_args --resource "${resource}")
endforeach()
find_program(POWERSHELL_EXECUTABLE pwsh REQUIRED)
set(binding_page "${CMAKE_CURRENT_BINARY_DIR}/main_bindings.fleck")
add_custom_command(OUTPUT main_page.c main_page.hpp "${binding_page}"
  COMMAND Sunfleck::fleckc --symbol desktop ${view_args} "${page}" main_page.c
  COMMAND "${POWERSHELL_EXECUTABLE}" -NoProfile -File "${CMAKE_SOURCE_DIR}/scripts/expand-fleck-bindings.ps1"
    -Page "${page}" -Output "${binding_page}"
  COMMAND Sunfleck::fleckc --format cpp --symbol desktop "${binding_page}" main_page.hpp
  DEPENDS Sunfleck::fleckc "${page}" ${view_files} "${CMAKE_SOURCE_DIR}/scripts/expand-fleck-bindings.ps1" VERBATIM)
target_sources(WslcDesktop PRIVATE main_page.c main_page.hpp src/Views/DesktopView.cpp)
target_include_directories(WslcDesktop PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
