# Parser tests.
#
# The provider sources are compiled straight into the test binary rather than
# linked from a library. The alternative — extracting a providers library the
# app also links — would be the right move once there is a second test target,
# but today it would add a build artefact to buy nothing.
#
# GpuRegistry is compiled in for its pure merge helpers but never
# constructed: it would start nvtop. DrmGpuProvider is tested on its own, and
# only its sysfs discovery honours the injected root; nvtop's parsing and
# device matching are free functions driven from a fixture.

qt_add_executable(tst_providers
    tst_providers.cpp
    ../src/desktopfile.cpp
    ../src/providers/appidentity.cpp
    ../src/providers/processdetails.cpp
    ../src/providers/processname.cpp
    ../src/providers/servicedata.cpp
    ../src/providers/batteryprovider.cpp
    ../src/providers/cpuprovider.cpp
    ../src/providers/diskprovider.cpp
    ../src/providers/drmgpuprovider.cpp
    ../src/providers/gpuprovider.cpp
    ../src/providers/gpusensors.cpp
    ../src/providers/hwmonprovider.cpp
    ../src/providers/memoryprovider.cpp
    ../src/providers/networkprovider.cpp
    ../src/providers/nvtopgpuprovider.cpp
    ../src/providers/optionaltools.cpp
    ../src/tabs/coregrid.cpp
)

target_include_directories(tst_providers PRIVATE ${CMAKE_SOURCE_DIR}/src)

# Qt6::Network is needed because the network provider asks QNetworkInterface
# for addresses. That query hits the real host rather than the fixture root,
# so the tests assert only on the counters parsed out of /proc/net/dev.
target_link_libraries(tst_providers PRIVATE
    Qt6::Core
    Qt6::Network
    Qt6::Test
)

# The fixtures are read from the source tree, so the tests run correctly from
# any build directory without an install step or a working-directory rule.
target_compile_definitions(tst_providers PRIVATE
    QTMONITOR_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)

add_test(NAME providers COMMAND tst_providers)

# QTest needs no display for these — nothing constructs a widget — but the
# offscreen platform keeps it from failing on a machine with no X or Wayland
# session, which is every CI runner.
set_tests_properties(providers PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

# Model tests. ProcessModel only needs the ProcessInfo struct, not the /proc
# walker behind it, so no provider sources are compiled in. Qt6::Test brings
# QAbstractItemModelTester, which checks the tree's invariants on every diff.
qt_add_executable(tst_processmodel
    tst_processmodel.cpp
    ../src/processmodel.cpp
)

target_include_directories(tst_processmodel PRIVATE ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(tst_processmodel PRIVATE
    Qt6::Core
    Qt6::Test
)

add_test(NAME processmodel COMMAND tst_processmodel)

set_tests_properties(processmodel PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

# ServiceModel: sections, the per-section diff and the state filter. QtCore
# only, like the process model.
qt_add_executable(tst_servicemodel
    tst_servicemodel.cpp
    ../src/servicemodel.cpp
    ../src/providers/servicedata.cpp
)

target_include_directories(tst_servicemodel PRIVATE ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(tst_servicemodel PRIVATE
    Qt6::Core
    Qt6::Test
)

add_test(NAME servicemodel COMMAND tst_servicemodel)

set_tests_properties(servicemodel PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

# The AppImage's reader for qt5ct, qt6ct and qtengine settings, against
# files written into a temporary directory. It returns QPalette and QFont,
# hence Qt6::Gui and a QGuiApplication.
qt_add_executable(tst_hosttheme
    tst_hosttheme.cpp
    ../src/hosttheme.cpp
)

target_include_directories(tst_hosttheme PRIVATE ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(tst_hosttheme PRIVATE
    Qt6::Gui
    Qt6::Test
)

target_compile_definitions(tst_hosttheme PRIVATE
    QTMONITOR_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)

add_test(NAME hosttheme COMMAND tst_hosttheme)

set_tests_properties(hosttheme PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

# Settings migration and the .desktop reader/writer: pure file handling, run
# against temporary files.
qt_add_executable(tst_config
    tst_config.cpp
    ../src/config.cpp
    ../src/desktopfile.cpp
)

target_include_directories(tst_config PRIVATE ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(tst_config PRIVATE
    Qt6::Core
    Qt6::Test
)

add_test(NAME config COMMAND tst_config)

set_tests_properties(config PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
