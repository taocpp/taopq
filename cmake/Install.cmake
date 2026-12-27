include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(taopq_pc_dir "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
if(IS_ABSOLUTE "${taopq_pc_dir}")
  set(taopq_pc_prefix "${CMAKE_INSTALL_PREFIX}")
else()
  # Account for nested library directories such as lib/x86_64-linux-gnu.
  file(RELATIVE_PATH taopq_pc_relative "${CMAKE_INSTALL_FULL_LIBDIR}/pkgconfig" "${CMAKE_INSTALL_PREFIX}")
  string(REGEX REPLACE "/$" "" taopq_pc_relative "${taopq_pc_relative}")
  set(taopq_pc_prefix "\${pcfiledir}/${taopq_pc_relative}")
endif()
set(taopq_pc_libdir "\${prefix}")
set(taopq_pc_includedir "\${prefix}")
cmake_path(APPEND taopq_pc_libdir "${CMAKE_INSTALL_LIBDIR}")
cmake_path(APPEND taopq_pc_includedir "${CMAKE_INSTALL_INCLUDEDIR}")
if(WIN32)
  set(taopq_pc_private_libs "-lws2_32")
endif()
configure_file(cmake/taopq.pc.in taopq.pc @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/taopq.pc" DESTINATION "${taopq_pc_dir}")

set(taopq_config_dir "${CMAKE_INSTALL_LIBDIR}/cmake/taopq")
install(TARGETS taopq EXPORT taopq-targets INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}" FILES_MATCHING PATTERN "*.hpp")
install(FILES
  "${CMAKE_CURRENT_BINARY_DIR}/include/tao/pq/internal/config.hpp"
  "${CMAKE_CURRENT_BINARY_DIR}/include/tao/pq/internal/version.hpp"
  DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/tao/pq/internal"
)
install(FILES LICENSE_1_0.txt DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(EXPORT taopq-targets
  FILE taopqTargets.cmake
  NAMESPACE taocpp::
  DESTINATION "${taopq_config_dir}"
)

configure_file(cmake/taopqPostgreSQL.cmake taopqPostgreSQL.cmake COPYONLY)
configure_package_config_file(
  cmake/taopqConfig.cmake.in
  "${CMAKE_CURRENT_BINARY_DIR}/taopqConfig.cmake"
  INSTALL_DESTINATION "${taopq_config_dir}"
)
if(PROJECT_VERSION_MAJOR EQUAL 0)
  set(taopq_compatibility ExactVersion)
else()
  set(taopq_compatibility SameMajorVersion)
endif()
write_basic_package_version_file(
  "${CMAKE_CURRENT_BINARY_DIR}/taopqConfigVersion.cmake"
  COMPATIBILITY ${taopq_compatibility}
)
install(FILES
  "${CMAKE_CURRENT_BINARY_DIR}/taopqPostgreSQL.cmake"
  "${CMAKE_CURRENT_BINARY_DIR}/taopqConfig.cmake"
  "${CMAKE_CURRENT_BINARY_DIR}/taopqConfigVersion.cmake"
  DESTINATION "${taopq_config_dir}"
)
export(EXPORT taopq-targets FILE taopqTargets.cmake NAMESPACE taocpp::)
