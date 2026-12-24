add_library(${EXAMPLE_LIB})
target_sources(${EXAMPLE_LIB} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src/example_lvgl_fs.c)
target_sources(${EXAMPLE_LIB} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src/gif_catalog.c)
