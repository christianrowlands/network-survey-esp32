# NS Scout firmware. Build one board with:
#   idf.py -B build/<board> -DSDKCONFIG=build/<board>/sdkconfig \
#          -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;boards/<board>.defaults" build
# or build every board with scripts/build-all-targets.sh.
cmake_minimum_required(VERSION 3.22)

set(PROJECT_VER "0.2.0-rc.5")

# Build only what main needs (it lists every project component).
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# One committed lock file per chip, so builds for several targets do not
# rewrite each other's (component versions are pinned exactly in the manifests).
# A board whose dependencies differ from the other boards of its chip (the
# T-Display C5 adds LVGL) has its own, dependencies.lock.<board>.
set(lock dependencies.lock.${IDF_TARGET})
if(SDKCONFIG_DEFAULTS MATCHES "boards/([^/;]+)\\.defaults")
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/dependencies.lock.${CMAKE_MATCH_1}")
        set(lock dependencies.lock.${CMAKE_MATCH_1})
    endif()
endif()
idf_build_set_property(DEPENDENCIES_LOCK ${lock})
project(network_survey_board)
