cmake_minimum_required(VERSION 3.20)
project(ecg_unit_tests C)

set(CMAKE_C_STANDARD 99)
set(ECG ${CMAKE_CURRENT_SOURCE_DIR}/../../lib/ecg)

add_executable(test_ecg test_main.c ${ECG}/src/qrs.c ${ECG}/src/hr.c)
target_include_directories(test_ecg PRIVATE ${ECG}/include)
target_compile_options(test_ecg PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_ecg PRIVATE -fsanitize=address,undefined)
target_link_libraries(test_ecg m)

enable_testing()
add_test(NAME ecg_unit_tests COMMAND test_ecg)
