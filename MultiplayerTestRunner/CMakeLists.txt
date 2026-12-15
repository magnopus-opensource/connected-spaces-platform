cmake_minimum_required(VERSION 3.31)

project(MultiplayerTestRunner LANGUAGES CXX)

add_executable(MultiplayerTestRunner)

target_sources(MultiplayerTestRunner
    PRIVATE
        src/CLIArgs.cpp
        src/CLIArgs.h
        src/LoginRAII.cpp
        src/LoginRAII.h
        src/Main.cpp
        src/SpaceRAII.cpp
        src/SpaceRAII.h
        src/Utils.cpp
        src/Utils.h

        src/InternalUnitTests/Test_CLI.cpp
        src/InternalUnitTests/Test_LoginRAII.cpp
        src/InternalUnitTests/Test_RunnableTests.cpp
        src/InternalUnitTests/Test_SpaceRAII.cpp

        src/RunnableTests/ClearScriptSource.cpp
        src/RunnableTests/ClearScriptSource.h
        src/RunnableTests/CreateAvatar.cpp
        src/RunnableTests/CreateAvatar.h
        src/RunnableTests/CreateConversation.cpp
        src/RunnableTests/CreateConversation.h
        src/RunnableTests/EventBusPing.cpp
        src/RunnableTests/EventBusPing.h
        src/RunnableTests/LeaderElection.cpp
        src/RunnableTests/LeaderElection.h
        src/RunnableTests/LeaderElectionEvent.cpp
        src/RunnableTests/LeaderElectionEvent.h
        src/RunnableTests/LeaderElectionTick.cpp
        src/RunnableTests/LeaderElectionTick.h
)

target_include_directories(MultiplayerTestRunner
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty"
        ${CSP_INCLUDE_DIR}
        ${CSP_SOURCE_DIR}
        ${CSP_SERVICES_DIR}
)

target_link_libraries(MultiplayerTestRunner
    PRIVATE
        # We use csp as a consumer here, so don't need to link against the object target.
        csp-lib
        GTest::gtest
        GTest::gtest_main
        GTest::gmock
        sole::sole
)

if(MSVC)
    target_link_options(MultiplayerTestRunner PRIVATE /ignore:4099)

    set_property(TARGET MultiplayerTestRunner PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
    )

    # Currently used to work around errors with std::getenv
    target_compile_definitions(
        MultiplayerTestRunner
        PRIVATE
            _CRT_SECURE_NO_WARNINGS
    )
endif()

# MSVC options are spelled with '-' rather than '/' so clang-tidy can see them, see csp-lib's compile options in the root CMakeLists.txt.
target_compile_options(MultiplayerTestRunner PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:-permissive->

    $<$<CXX_COMPILER_ID:GNU>:
      -Wno-error=changes-meaning
      -fpermissive
    >
)

set_target_properties(MultiplayerTestRunner PROPERTIES
    OUTPUT_NAME MultiplayerTestRunner
)