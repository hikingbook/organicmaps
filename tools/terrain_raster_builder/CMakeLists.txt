project(terrain_raster_builder)

omim_add_executable(${PROJECT_NAME} terrain_raster_builder.cpp)
target_link_libraries(${PROJECT_NAME} PRIVATE terrain)
