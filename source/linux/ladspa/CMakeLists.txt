add_library(fxsound_ladspa MODULE fxsound_ladspa.c)
target_include_directories(fxsound_ladspa PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../include)
target_link_libraries(fxsound_ladspa PRIVATE fxdsp)
set_target_properties(fxsound_ladspa PROPERTIES PREFIX "" C_VISIBILITY_PRESET hidden)
# Export only ladspa_descriptor; fail at build time on unresolved symbols.
target_link_options(fxsound_ladspa PRIVATE -Wl,--exclude-libs,ALL -Wl,--no-undefined)

add_executable(test_ladspa test_ladspa.c)
target_include_directories(test_ladspa PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../include)
target_link_libraries(test_ladspa PRIVATE fxdsp m ${CMAKE_DL_LIBS})
add_dependencies(test_ladspa fxsound_ladspa)
add_test(NAME ladspa COMMAND test_ladspa $<TARGET_FILE:fxsound_ladspa>)
