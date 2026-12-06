add_executable(DefaultDeviceNameTest
  DefaultDeviceNameTest.cpp
)

target_include_directories(DefaultDeviceNameTest PRIVATE
  ${REPO_ROOT}/src/util
)

target_link_libraries(DefaultDeviceNameTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(DefaultDeviceNameTest)
