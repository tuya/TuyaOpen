add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/liblvgl)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/libu8g2)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/libjpegturbo)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/libopus)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/micropython)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/qrcode)

set(COMPONENT_LIBS "${COMPONENT_LIBS}" PARENT_SCOPE)
set(COMPONENT_PUBINC "${COMPONENT_PUBINC}" PARENT_SCOPE)
