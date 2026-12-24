add_executable(NetworkHostnameTest
  NetworkHostnameTest.cpp
)

target_include_directories(NetworkHostnameTest PRIVATE
  ${REPO_ROOT}/src/util
)

target_link_libraries(NetworkHostnameTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(NetworkHostnameTest)
