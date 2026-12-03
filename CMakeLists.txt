cmake_minimum_required(VERSION 3.25)

set(PLATFORM "win" CACHE STRING "Platform")
set(ARCH "x64" CACHE STRING "Arch")

option(BUILD_SHARED "Option to build shared library" ON)
option(BUILD_STATIC "Option to build static library" ON)
option(POST_BUILD_COPY_EXT_LIBS "Option to copy external libraries to build directory" ON)
option(SPI_SUPPORT "SPI support" OFF)
option(ENABLE_SANITIZERS "Enable AddressSanitizer and UBSan for Debug builds" OFF)
add_compile_definitions($<$<BOOL:${SPI_SUPPORT}>:SPI_SUPPORT>)

message(STATUS "PLATFORM: ${PLATFORM}")
message(STATUS "ARCH: ${ARCH}")

message(STATUS "BUILD_SHARED: ${BUILD_SHARED}")
message(STATUS "BUILD_STATIC: ${BUILD_STATIC}")
message(STATUS "POST_BUILD_COPY_EXT_LIBS: ${POST_BUILD_COPY_EXT_LIBS}")
message(STATUS "ENABLE_SANITIZERS: ${ENABLE_SANITIZERS}")

if(PLATFORM STREQUAL "ios" OR PLATFORM STREQUAL "ios-simulator")
   set(CMAKE_SYSTEM_NAME iOS)
   if (PLATFORM STREQUAL "ios-simulator")
      set(CMAKE_OSX_SYSROOT iphonesimulator)
   endif()
   set(CMAKE_OSX_DEPLOYMENT_TARGET 17.0)
elseif(PLATFORM STREQUAL "tvos")
   set(CMAKE_SYSTEM_NAME tvOS)
   set(CMAKE_OSX_DEPLOYMENT_TARGET 17.0)
elseif(PLATFORM STREQUAL "android")
   set(CMAKE_SYSTEM_NAME Android)
   set(CMAKE_SYSTEM_VERSION 30)
   set(CMAKE_ANDROID_ARCH_ABI arm64-v8a)
endif()

file(READ src/ZeDMD.h version)
string(REGEX MATCH "#[ \t]*define[ \t]+ZEDMD_VERSION_MAJOR[ \t]+([0-9]+)" _tmp "${version}")
if("${CMAKE_MATCH_1}" STREQUAL "")
   message(FATAL_ERROR "Failed to parse ZEDMD_VERSION_MAJOR from src/ZeDMD.h")
endif()
set(VERSION_MAJOR "${CMAKE_MATCH_1}")
string(REGEX MATCH "#[ \t]*define[ \t]+ZEDMD_VERSION_MINOR[ \t]+([0-9]+)" _tmp "${version}")
if("${CMAKE_MATCH_1}" STREQUAL "")
   message(FATAL_ERROR "Failed to parse ZEDMD_VERSION_MINOR from src/ZeDMD.h")
endif()
set(VERSION_MINOR "${CMAKE_MATCH_1}")
string(REGEX MATCH "#[ \t]*define[ \t]+ZEDMD_VERSION_PATCH[ \t]+([0-9]+)" _tmp "${version}")
if("${CMAKE_MATCH_1}" STREQUAL "")
   message(FATAL_ERROR "Failed to parse ZEDMD_VERSION_PATCH from src/ZeDMD.h")
endif()
set(VERSION_PATCH "${CMAKE_MATCH_1}")

project(zedmd VERSION "${VERSION_MAJOR}.${VERSION_MINOR}.${VERSION_PATCH}"
   DESCRIPTION "Cross-platform library for communicating with ZeDMD.")

if(PLATFORM STREQUAL "win")
   if(ARCH STREQUAL "x86")
      add_compile_definitions(WIN32 _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR)
   endif()
elseif(PLATFORM STREQUAL "macos")
   if (ARCH STREQUAL "arm64")
      set(CMAKE_OSX_ARCHITECTURES arm64)
   elseif(ARCH STREQUAL "x64")
      set(CMAKE_OSX_ARCHITECTURES x86_64)
   endif()
   set(CMAKE_BUILD_WITH_INSTALL_RPATH TRUE)
   set(CMAKE_INSTALL_RPATH "@executable_path")
elseif(PLATFORM STREQUAL "ios" OR PLATFORM STREQUAL "ios-simulator" OR PLATFORM STREQUAL "tvos")
   set(CMAKE_OSX_ARCHITECTURES arm64)
elseif(PLATFORM STREQUAL "linux" OR PLATFORM STREQUAL "android")
   set(CMAKE_BUILD_WITH_INSTALL_RPATH TRUE)
   set(CMAKE_INSTALL_RPATH "$ORIGIN")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_C_STANDARD 99)

set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_C_VISIBILITY_PRESET hidden)

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
   if(ENABLE_SANITIZERS AND (PLATFORM STREQUAL "macos" OR PLATFORM STREQUAL "linux"))
      set(SANITIZER_FLAGS -fsanitize=address,undefined)
      add_compile_options(${SANITIZER_FLAGS} -fno-omit-frame-pointer -g)
      add_link_options(${SANITIZER_FLAGS})
   endif()
endif()

set(ZEDMD_SOURCES
   src/ZeDMDComm.h
   src/ZeDMDComm.cpp
   src/ZeDMDSpi.h
   src/ZeDMDSpi.cpp
   src/ZeDMDWiFi.h
   src/ZeDMDWiFi.cpp
   src/ZeDMD.h
   src/ZeDMD.cpp
   third-party/include/miniz/miniz.h
   third-party/include/miniz/miniz.c
)

if (ARCH STREQUAL "aarch64")
   find_package(PkgConfig REQUIRED)
   pkg_check_modules(GPIOD REQUIRED libgpiod)
   if (GPIOD_VERSION VERSION_GREATER_EQUAL "2.0")
      set(ZEDMD_GPIOD_API_V2 1)
   endif()
endif()

set(ZEDMD_INCLUDE_DIRS
   src
   third-party/include
)

if(BUILD_SHARED)
   add_library(zedmd_shared SHARED ${ZEDMD_SOURCES})

   target_include_directories(zedmd_shared PUBLIC ${ZEDMD_INCLUDE_DIRS})

   if(PLATFORM STREQUAL "win")
      target_link_directories(zedmd_shared PUBLIC
         third-party/build-libs/${PLATFORM}/${ARCH}
         third-party/runtime-libs/${PLATFORM}/${ARCH}
      )
      if(ARCH STREQUAL "x64")
         target_link_libraries(zedmd_shared PUBLIC libserialport64 sockpp64 ws2_32)
      else()
         target_link_libraries(zedmd_shared PUBLIC libserialport sockpp ws2_32)
      endif()
   elseif(PLATFORM STREQUAL "win-mingw")
      target_link_directories(zedmd_shared PUBLIC
         third-party/build-libs/${PLATFORM}/${ARCH}
         third-party/runtime-libs/${PLATFORM}/${ARCH}
      )
      target_link_libraries(zedmd_shared PUBLIC serialport64 sockpp64 ws2_32)
   elseif(PLATFORM STREQUAL "macos")
      target_link_directories(zedmd_shared PUBLIC
         third-party/runtime-libs/${PLATFORM}/${ARCH}
      )
      target_link_libraries(zedmd_shared PUBLIC serialport sockpp)
   elseif(PLATFORM STREQUAL "linux")
      target_link_directories(zedmd_shared PUBLIC
         third-party/runtime-libs/${PLATFORM}/${ARCH}
      )
      if (ARCH STREQUAL "aarch64")
         target_link_libraries(zedmd_shared PUBLIC serialport sockpp ${GPIOD_LIBRARIES})
         if (ZEDMD_GPIOD_API_V2)
            target_compile_definitions(zedmd_shared PUBLIC ZEDMD_GPIOD_API_V2=1)
         endif()
      else()
         target_link_libraries(zedmd_shared PUBLIC serialport sockpp)
      endif()
   elseif(PLATFORM STREQUAL "ios" OR PLATFORM STREQUAL "ios-simulator" OR PLATFORM STREQUAL "tvos")
      target_link_directories(zedmd_shared PUBLIC
         third-party/build-libs/${PLATFORM}/${ARCH}
      )
      target_link_libraries(zedmd_shared PUBLIC sockpp)
   elseif(PLATFORM STREQUAL "android")
      target_link_directories(zedmd_shared PUBLIC
         third-party/runtime-libs/${PLATFORM}/${ARCH}
      )
      target_link_libraries(zedmd_shared PUBLIC sockpp)
   endif()

   if((PLATFORM STREQUAL "win" OR PLATFORM STREQUAL "win-mingw") AND ARCH STREQUAL "x64")
      set(ZEDMD_OUTPUT_NAME "zedmd64")
   else()
      set(ZEDMD_OUTPUT_NAME "zedmd")
   endif()

   if(PLATFORM STREQUAL "win-mingw")
      set_target_properties(zedmd_shared PROPERTIES
         PREFIX ""
         IMPORT_PREFIX ""
         OUTPUT_NAME ${ZEDMD_OUTPUT_NAME}
         VERSION ${VERSION_MAJOR}.${VERSION_MINOR}.${VERSION_PATCH}
      )
   else()
      set_target_properties(zedmd_shared PROPERTIES
         OUTPUT_NAME ${ZEDMD_OUTPUT_NAME}
         VERSION ${VERSION_MAJOR}.${VERSION_MINOR}.${VERSION_PATCH}
      )
   endif()

   install(TARGETS zedmd_shared
      LIBRARY DESTINATION ${CMAKE_INSTALL_PREFIX}/lib
   )
   install(FILES src/ZeDMD.h src/ZeDMDLightPacket.h DESTINATION ${CMAKE_INSTALL_PREFIX}/include)

   if(PLATFORM STREQUAL "win" OR PLATFORM STREQUAL "win-mingw" OR PLATFORM STREQUAL "macos" OR PLATFORM STREQUAL "linux")
      add_executable(zedmd-test
         src/test.cpp
      )

      target_link_libraries(zedmd-test PUBLIC zedmd_shared)

      if(POST_BUILD_COPY_EXT_LIBS)
         add_dependencies(zedmd-test copy_ext_libs)
      endif()

      add_executable(zedmd-client
         src/client.cpp
      )

      if(PLATFORM STREQUAL "win")
         if(ARCH STREQUAL "x64")
            target_link_libraries(zedmd-client PUBLIC zedmd_shared cargs64)
         else()
            target_link_libraries(zedmd-client PUBLIC zedmd_shared cargs)
         endif()
      elseif(PLATFORM STREQUAL "win-mingw")
         target_link_libraries(zedmd-client PUBLIC zedmd_shared cargs64)
      else()
         target_link_libraries(zedmd-client PUBLIC zedmd_shared cargs)
      endif()

      if(POST_BUILD_COPY_EXT_LIBS)
         add_dependencies(zedmd-client copy_ext_libs)
      endif()
   endif()
endif()

if(BUILD_STATIC)
   add_library(zedmd_static STATIC ${ZEDMD_SOURCES})

   target_include_directories(zedmd_static PUBLIC ${ZEDMD_INCLUDE_DIRS})

   if(PLATFORM STREQUAL "win" OR PLATFORM STREQUAL "win-mingw")
      set_target_properties(zedmd_static PROPERTIES
         PREFIX ""
         OUTPUT_NAME "zedmd_static"
      )
   else()
      set_target_properties(zedmd_static PROPERTIES
         OUTPUT_NAME "zedmd"
      )
   endif()

   if(PLATFORM STREQUAL "linux" AND ARCH STREQUAL "aarch64" AND ZEDMD_GPIOD_API_V2)
      target_compile_definitions(zedmd_static PUBLIC ZEDMD_GPIOD_API_V2=1)
   endif()

   install(TARGETS zedmd_static
      LIBRARY DESTINATION ${CMAKE_INSTALL_PREFIX}/lib
   )
   install(FILES src/ZeDMD.h src/ZeDMDLightPacket.h DESTINATION ${CMAKE_INSTALL_PREFIX}/include)

   if(PLATFORM STREQUAL "win" OR PLATFORM STREQUAL "win-mingw" OR PLATFORM STREQUAL "macos" OR PLATFORM STREQUAL "linux")
      add_executable(zedmd-test-portable
         src/test.cpp
      )

      if(PLATFORM STREQUAL "win")
         target_link_directories(zedmd-test-portable PUBLIC
            third-party/build-libs/${PLATFORM}/${ARCH}
            third-party/runtime-libs/${PLATFORM}/${ARCH}
         )

         if(ARCH STREQUAL "x64")
            target_link_libraries(zedmd-test-portable PUBLIC zedmd_static libserialport64 sockpp64 ws2_32)
         else()
            target_link_libraries(zedmd-test-portable PUBLIC zedmd_static libserialport sockpp ws2_32)
         endif()
      elseif(PLATFORM STREQUAL "win-mingw")
         target_link_directories(zedmd-test-portable PUBLIC
            third-party/build-libs/${PLATFORM}/${ARCH}
            third-party/runtime-libs/${PLATFORM}/${ARCH}
         )
         target_link_libraries(zedmd-test-portable PUBLIC zedmd_static serialport64 sockpp64 ws2_32)
      elseif(PLATFORM STREQUAL "macos")
         target_link_directories(zedmd-test-portable PUBLIC
            third-party/runtime-libs/${PLATFORM}/${ARCH}
         )
         target_link_libraries(zedmd-test-portable PUBLIC zedmd_static serialport sockpp)
      elseif(PLATFORM STREQUAL "linux")
         target_link_directories(zedmd-test-portable PUBLIC
            third-party/runtime-libs/${PLATFORM}/${ARCH}
         )
         if (ARCH STREQUAL "aarch64")
            target_link_libraries(zedmd-test-portable PUBLIC zedmd_static serialport sockpp ${GPIOD_LIBRARIES})
         else()
            target_link_libraries(zedmd-test-portable PUBLIC zedmd_static serialport sockpp)
         endif()
      endif()

      if(POST_BUILD_COPY_EXT_LIBS)
         add_dependencies(zedmd-test-portable copy_ext_libs)
      endif()

      add_executable(zedmd-client-portable
         src/client.cpp
      )

      if(PLATFORM STREQUAL "win")
         target_link_directories(zedmd-client-portable PUBLIC
            third-party/build-libs/${PLATFORM}/${ARCH}
            third-party/runtime-libs/${PLATFORM}/${ARCH}
         )

         if(ARCH STREQUAL "x64")
            target_link_libraries(zedmd-client-portable PUBLIC zedmd_static cargs64 libserialport64 sockpp64 ws2_32)
         else()
            target_link_libraries(zedmd-client-portable PUBLIC zedmd_static cargs libserialport sockpp ws2_32)
         endif()
      elseif(PLATFORM STREQUAL "win-mingw")
         target_link_directories(zedmd-client-portable PUBLIC
            third-party/build-libs/${PLATFORM}/${ARCH}
            third-party/runtime-libs/${PLATFORM}/${ARCH}
         )
         target_link_libraries(zedmd-client-portable PUBLIC zedmd_static cargs64 serialport64 sockpp64 ws2_32)
      elseif(PLATFORM STREQUAL "macos")
         target_link_directories(zedmd-client-portable PUBLIC
            third-party/runtime-libs/${PLATFORM}/${ARCH}
         )
         target_link_libraries(zedmd-client-portable PUBLIC zedmd_static cargs serialport sockpp)
      elseif(PLATFORM STREQUAL "linux")
         target_link_directories(zedmd-client-portable PUBLIC
            third-party/runtime-libs/${PLATFORM}/${ARCH}
         )
         if (ARCH STREQUAL "aarch64")
            target_link_libraries(zedmd-client-portable PUBLIC zedmd_static cargs serialport sockpp ${GPIOD_LIBRARIES})
         else()
            target_link_libraries(zedmd-client-portable PUBLIC zedmd_static cargs serialport sockpp)
         endif()
      endif()

      if(POST_BUILD_COPY_EXT_LIBS)
         add_dependencies(zedmd-client-portable copy_ext_libs)
      endif()
   endif()
endif()

if(POST_BUILD_COPY_EXT_LIBS AND (PLATFORM STREQUAL "win" OR PLATFORM STREQUAL "win-mingw" OR PLATFORM STREQUAL "macos" OR PLATFORM STREQUAL "linux"))
   add_custom_target(copy_ext_libs ALL)

   if(PLATFORM STREQUAL "win")
      add_dependencies(copy_ext_libs zedmd_shared)
      if(ARCH STREQUAL "x64")
         add_custom_command(TARGET copy_ext_libs POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/build-libs/${PLATFORM}/${ARCH}/cargs64.lib" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/cargs64.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/build-libs/${PLATFORM}/${ARCH}/libserialport64.lib" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libserialport64-0.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/build-libs/${PLATFORM}/${ARCH}/sockpp64.lib" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/sockpp64.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libgcc_s_seh-1.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libstdc++-6.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libwinpthread-1.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
         )
      else()
         add_custom_command(TARGET copy_ext_libs POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/build-libs/${PLATFORM}/${ARCH}/cargs.lib" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/cargs.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/build-libs/${PLATFORM}/${ARCH}/libserialport.lib" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libserialport-0.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/build-libs/${PLATFORM}/${ARCH}/sockpp.lib" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/sockpp.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libgcc_s_dw2-1.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libstdc++-6.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libwinpthread-1.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
         )
      endif()
   elseif(PLATFORM STREQUAL "win-mingw")
      add_dependencies(copy_ext_libs zedmd_shared)
      add_custom_command(TARGET copy_ext_libs POST_BUILD
         COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libcargs64.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
         COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libserialport64-0.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
         COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libsockpp64.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
         COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libgcc_s_seh-1.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
         COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libstdc++-6.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
         COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/libwinpthread-1.dll" "$<TARGET_FILE_DIR:zedmd_shared>"
      )
   elseif(PLATFORM STREQUAL "macos")
      add_custom_command(TARGET copy_ext_libs POST_BUILD
         COMMAND cp -a "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/*.dylib" "${CMAKE_BINARY_DIR}/"
      )
   elseif(PLATFORM STREQUAL "linux")
      add_custom_command(TARGET copy_ext_libs POST_BUILD
         COMMAND cp -a "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/*.so" "${CMAKE_BINARY_DIR}/"
         COMMAND cp -a "${CMAKE_SOURCE_DIR}/third-party/runtime-libs/${PLATFORM}/${ARCH}/*.so.*" "${CMAKE_BINARY_DIR}/"
      )
   endif()
endif()
