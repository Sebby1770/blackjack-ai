cmake_minimum_required(VERSION 3.16)
project(blackjack_ai VERSION 1.9.0 LANGUAGES CXX)

# The CLI reports kVersion from src/main.cpp; packages use PROJECT_VERSION.
# Refuse to configure when the two drift apart.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp" BLACKJACK_KVERSION_LINE
     REGEX "kVersion = \"[0-9]+\\.[0-9]+\\.[0-9]+\"")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" BLACKJACK_KVERSION "${BLACKJACK_KVERSION_LINE}")
if(NOT BLACKJACK_KVERSION STREQUAL PROJECT_VERSION)
    message(FATAL_ERROR
        "project() VERSION ${PROJECT_VERSION} does not match kVersion "
        "'${BLACKJACK_KVERSION}' in src/main.cpp")
endif()

include(CTest)
include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

option(BLACKJACK_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(BLACKJACK_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
set(BLACKJACK_SQLITE "AUTO" CACHE STRING "SQLite support: AUTO, ON, or OFF")
set_property(CACHE BLACKJACK_SQLITE PROPERTY STRINGS AUTO ON OFF)
string(TOUPPER "${BLACKJACK_SQLITE}" BLACKJACK_SQLITE)
if(NOT BLACKJACK_SQLITE MATCHES "^(AUTO|ON|OFF)$")
    message(FATAL_ERROR "BLACKJACK_SQLITE must be AUTO, ON, or OFF (got '${BLACKJACK_SQLITE}')")
endif()

function(blackjack_configure_target target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
        if(BLACKJACK_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        if(BLACKJACK_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()

    if(BLACKJACK_ENABLE_SANITIZERS)
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(${target} PRIVATE
                -fsanitize=address,undefined
                -fno-omit-frame-pointer
            )
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        else()
            message(FATAL_ERROR
                "BLACKJACK_ENABLE_SANITIZERS requires a GCC- or Clang-compatible compiler")
        endif()
    endif()
endfunction()

# ---- core library ----------------------------------------------------------
add_library(bjcore
    src/Card.cpp
    src/Hand.cpp
    src/Deck.cpp
    src/Environment.cpp
    src/TabularAgent.cpp
    src/QLearningAgent.cpp
    src/DoubleQLearningAgent.cpp
    src/SarsaAgent.cpp
    src/ExpectedSarsaAgent.cpp
    src/MonteCarloAgent.cpp
    src/BasicStrategyAgent.cpp
    src/CountingAgent.cpp
    src/Chart.cpp
    src/Stats.cpp
    src/Persistence.cpp
    src/Json.cpp
    src/Rules.cpp
    src/Game.cpp
    src/Analyzer.cpp
)
add_library(blackjack::core ALIAS bjcore)
target_include_directories(bjcore
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_compile_features(bjcore PUBLIC cxx_std_17)
blackjack_configure_target(bjcore)

find_package(Threads REQUIRED)
target_link_libraries(bjcore PRIVATE Threads::Threads)

# ---- optional SQLite persistence ------------------------------------------
if(NOT BLACKJACK_SQLITE STREQUAL "OFF")
    find_package(SQLite3 QUIET)
    if(SQLite3_FOUND)
        set(BLACKJACK_HAVE_SQLITE TRUE)
        message(STATUS "SQLite ${SQLite3_VERSION} found -- SQL persistence enabled")
        target_compile_definitions(bjcore PRIVATE USE_SQLITE)
        target_link_libraries(bjcore PRIVATE SQLite::SQLite3)
    elseif(BLACKJACK_SQLITE STREQUAL "ON")
        message(FATAL_ERROR "BLACKJACK_SQLITE=ON, but SQLite3 was not found")
    else()
        message(STATUS "SQLite not found -- building with CSV-only persistence")
    endif()
else()
    message(STATUS "SQLite support disabled")
endif()

# ---- executable ------------------------------------------------------------
add_executable(blackjack src/main.cpp)
target_link_libraries(blackjack PRIVATE blackjack::core)
blackjack_configure_target(blackjack)

# ---- tests -----------------------------------------------------------------
if(BUILD_TESTING)
    add_executable(bjtests tests/tests.cpp)
    target_link_libraries(bjtests PRIVATE blackjack::core)
    blackjack_configure_target(bjtests)
    if(BLACKJACK_HAVE_SQLITE)
        # The schema-migration test opens blackjack.db with sqlite3 directly.
        target_compile_definitions(bjtests PRIVATE USE_SQLITE)
        target_link_libraries(bjtests PRIVATE SQLite::SQLite3)
    endif()
    add_test(NAME unit COMMAND bjtests)
    set_tests_properties(unit PROPERTIES TIMEOUT 120)
endif()

# ---- installation and packages --------------------------------------------
install(TARGETS blackjack bjcore
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(DIRECTORY include/blackjack
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.hpp"
)
install(FILES LICENSE README.md DESTINATION ${CMAKE_INSTALL_DOCDIR})

set(CPACK_PACKAGE_NAME "blackjack-ai")
set(CPACK_PACKAGE_VENDOR "Sebastian Forbes")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "Blackjack strategy research, simulation, and reinforcement-learning toolkit")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
set(CPACK_GENERATOR "TGZ;ZIP")
set(CPACK_SOURCE_GENERATOR "TGZ;ZIP")
# Hand the regexes below to cpack exactly as written. Without this, "\\.d$"
# reaches cpack as ".d$" and silently drops every *.md file from the source
# package.
set(CPACK_VERBATIM_VARIABLES YES)
# Local build output and generated data (see .gitignore). The root-level
# binaries are anchored to the source directory so include/blackjack/ survives.
set(CPACK_SOURCE_IGNORE_FILES
    "/\\.git/"
    "/build[^/]*/"
    "/CMakeFiles/"
    "/__pycache__/"
    "\\.o$"
    "\\.d$"
    "\\.a$"
    "\\.db$"
    "/stats\\.csv$"
    "/stats\\.v1[^/]*\\.csv$"
    "\\.policy$"
    "/policy\\.txt$"
    "\\.DS_Store$"
    "^${CMAKE_CURRENT_SOURCE_DIR}/blackjack$"
    "^${CMAKE_CURRENT_SOURCE_DIR}/bjtests$"
    "^${CMAKE_CURRENT_SOURCE_DIR}/blackjack-ai-[^/]*$"
)
include(CPack)
