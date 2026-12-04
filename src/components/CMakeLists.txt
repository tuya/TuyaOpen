add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/cloud)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/ai)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/media)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/peripherals)

set(COMPONENT_LIBS "${COMPONENT_LIBS}" PARENT_SCOPE)
set(COMPONENT_PUBINC "${COMPONENT_PUBINC}" PARENT_SCOPE)
