cmake_minimum_required(VERSION 3.28.3)
project(single-thread-epoll-c-s)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/bin)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)



set(TOOLS_SRC 
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/tools.c
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/clist.c
)
set(TOOLS_HEADER
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/tools.h
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/clist.h
)


set(CLIENT_SRC ${CMAKE_CURRENT_SOURCE_DIR}/client.c)
add_executable(client)
target_sources(client
    PRIVATE
        ${CLIENT_SRC}
        ${TOOLS_SRC}
    PRIVATE
        FILE_SET headers
        TYPE HEADERS
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/tools
        FILES ${TOOLS_HEADER}
)

set(SERVER_SRC ${CMAKE_CURRENT_SOURCE_DIR}/server.c)
add_executable(server)
target_sources(server
    PRIVATE
        ${SERVER_SRC}
        ${TOOLS_SRC}
    PRIVATE
        FILE_SET headers
        TYPE HEADERS
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/tools
        FILES ${TOOLS_HEADER}
)