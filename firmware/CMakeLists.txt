cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(nrf52_ecg_heart_rate)

# the detector is shared with the PC tests, so it lives outside the firmware folder
set(ECG_LIB ${CMAKE_CURRENT_SOURCE_DIR}/../lib/ecg)

target_sources(app PRIVATE
  src/main.c
  ${ECG_LIB}/src/qrs.c
  ${ECG_LIB}/src/hr.c
)
target_include_directories(app PRIVATE ${ECG_LIB}/include)
