# Distributed under the OSI-approved BSD 3-Clause License.  See accompanying
# file Copyright.txt or https://cmake.org/licensing for details.

cmake_minimum_required(VERSION 3.5)

file(MAKE_DIRECTORY
  "/home/aulas/esp-idf/components/bootloader/subproject"
  "/home/aulas/projects/oled-btc/build/bootloader"
  "/home/aulas/projects/oled-btc/build/bootloader-prefix"
  "/home/aulas/projects/oled-btc/build/bootloader-prefix/tmp"
  "/home/aulas/projects/oled-btc/build/bootloader-prefix/src/bootloader-stamp"
  "/home/aulas/projects/oled-btc/build/bootloader-prefix/src"
  "/home/aulas/projects/oled-btc/build/bootloader-prefix/src/bootloader-stamp"
)

set(configSubDirs )
foreach(subDir IN LISTS configSubDirs)
    file(MAKE_DIRECTORY "/home/aulas/projects/oled-btc/build/bootloader-prefix/src/bootloader-stamp/${subDir}")
endforeach()
if(cfgdir)
  file(MAKE_DIRECTORY "/home/aulas/projects/oled-btc/build/bootloader-prefix/src/bootloader-stamp${cfgdir}") # cfgdir has leading slash
endif()
