# Runs the real application firmware on a computer, with the ATtiny1616 behind
# mock/ replaced, and talks to it over a bus that damages and loses transfers.
#
#   cmake -S firmware/test/i2c_frame -B build/i2c_frame && cmake --build build/i2c_frame
#   ctest --test-dir build/i2c_frame --output-on-failure
cmake_minimum_required(VERSION 3.13)
project(fader_buddy_i2c_test CXX)
enable_testing()

set(CMAKE_CXX_STANDARD 17)
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)

add_library(fader_firmware STATIC
  ${SRC}/main.cpp ${SRC}/motor_cal.cpp ${SRC}/i2c_peripheral.cpp mock/mock.cpp)
target_include_directories(fader_firmware PUBLIC mock ${SRC})
target_compile_options(fader_firmware PUBLIC -fsanitize=address,undefined)
target_link_options(fader_firmware PUBLIC -fsanitize=address,undefined)

add_executable(test_i2c test_i2c.cpp)
target_link_libraries(test_i2c PRIVATE fader_firmware)
target_compile_options(test_i2c PRIVATE -Wall -Wextra -Werror)
add_test(NAME i2c COMMAND test_i2c ${CMAKE_CURRENT_SOURCE_DIR}/vectors.txt)
