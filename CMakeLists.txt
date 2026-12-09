cmake_minimum_required(VERSION 3.10)

project(sshsrv VERSION 1.0 LANGUAGES C)

find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(libssh REQUIRED)

set(SOURCES src/main.c src/sshsrv.c)
set(LIBRARIES ssh)

if(PS4)
  list(APPEND SOURCES src/sys_ps4.c)
else()
  list(APPEND SOURCES src/sys_linux.c)
endif()

target_compile_definitions(nyancat PRIVATE main=nyancat_main)

add_executable(sshsrv ${SOURCES} $<TARGET_OBJECTS:nyancat>)
target_link_libraries(sshsrv PRIVATE ${LIBRARIES})


if(PS4)
  orbis_add_self(sshsrv)
endif()
