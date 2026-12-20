cmake_minimum_required(VERSION 3.24)

project(qtmonitor
    VERSION 0.3.3
    DESCRIPTION "A Qt6 resource and task monitor for Linux"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# DBus and Network both ship inside qt6-base alongside Widgets, so neither
# adds a package dependency. DBus reads login sessions from systemd-logind,
# whose runtime files are explicitly documented as unparseable; Network is
# used only for QNetworkInterface, to read interface addresses without
# hand-rolling a netlink client.
# LinguistTools is build-time only: it supplies lupdate/lrelease so the
# .ts catalogs can be refreshed and compiled. Nothing links against it.
find_package(Qt6 REQUIRED COMPONENTS Widgets DBus Network LinguistTools)

# Tests are opt-in so an ordinary build needs neither Qt6::Test nor ctest.
# The CI workflow turns them on; packaging does not.
option(QTMONITOR_BUILD_TESTS "Build the parser tests" OFF)
if(QTMONITOR_BUILD_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
endif()

qt_standard_project_setup()
# qt_standard_project_setup() turns on AUTOMOC and AUTOUIC but not AUTORCC;
# without it src/resources.qrc is listed but never compiled, and every
# bundled icon fallback resolves to nothing.
set(CMAKE_AUTORCC ON)

qt_add_executable(qtmonitor
    src/main.cpp
    src/config.cpp
    src/config.h
    src/desktopfile.cpp
    src/desktopfile.h
    src/glyphicons.cpp
    src/glyphicons.h
    src/headerbar.cpp
    src/headerbar.h
    src/hosttheme.cpp
    src/hosttheme.h
    src/formatting.h
    src/mainwindow.cpp
    src/mainwindow.h
    src/processmodel.cpp
    src/servicemodel.cpp
    src/servicemodel.h
    src/processmodel.h
    src/sampler.cpp
    src/sampler.h
    src/settings.cpp
    src/settings.h
    src/settingsdialog.cpp
    src/settingsdialog.h
    src/providers/appidentity.cpp
    src/providers/appidentity.h
    src/providers/processdetails.cpp
    src/providers/processdetails.h
    src/providers/servicedata.cpp
    src/providers/servicedata.h
    src/providers/serviceprovider.cpp
    src/providers/serviceprovider.h
    src/providers/batteryprovider.cpp
    src/providers/batteryprovider.h
    src/providers/cpuprovider.cpp
    src/providers/cpuprovider.h
    src/providers/diskprovider.cpp
    src/providers/diskprovider.h
    src/providers/drmgpuprovider.cpp
    src/providers/drmgpuprovider.h
    src/providers/gpuprovider.cpp
    src/providers/gpuprovider.h
    src/providers/gpusensors.cpp
    src/providers/gpusensors.h
    src/providers/hardwareinfo.cpp
    src/providers/hardwareinfo.h
    src/providers/hwmonprovider.cpp
    src/providers/hwmonprovider.h
    src/providers/memoryprovider.cpp
    src/providers/memoryprovider.h
    src/providers/networkprovider.cpp
    src/providers/networkprovider.h
    src/providers/nvtopgpuprovider.cpp
    src/providers/nvtopgpuprovider.h
    src/providers/optionaltools.cpp
    src/providers/optionaltools.h
    src/providers/processcontrol.cpp
    src/providers/processcontrol.h
    src/providers/processname.cpp
    src/providers/processname.h
    src/providers/processprovider.cpp
    src/providers/processprovider.h
    src/providers/sessionprovider.cpp
    src/providers/sessionprovider.h
    src/providers/startupprovider.cpp
    src/providers/startupprovider.h
    src/providers/upowerbatteries.cpp
    src/providers/upowerbatteries.h
    src/tabs/batterypage.cpp
    src/tabs/batterypage.h
    src/tabs/coregrid.cpp
    src/tabs/coregrid.h
    src/tabs/cpupage.cpp
    src/tabs/cpupage.h
    src/tabs/diskpage.cpp
    src/tabs/diskpage.h
    src/tabs/gpupage.cpp
    src/tabs/gpupage.h
    src/tabs/historygraph.cpp
    src/tabs/historygraph.h
    src/tabs/memorypage.cpp
    src/tabs/memorypage.h
    src/tabs/minigraph.cpp
    src/tabs/minigraph.h
    src/tabs/networkpage.cpp
    src/tabs/networkpage.h
    src/tabs/performancepage.cpp
    src/tabs/performancepage.h
    src/tabs/sensorspage.cpp
    src/tabs/sensorspage.h
    src/tabs/appinspector.cpp
    src/tabs/appinspector.h
    src/tabs/appspage.cpp
    src/tabs/appspage.h
    src/tabs/framedtree.cpp
    src/tabs/framedtree.h
    src/tabs/serviceinspector.cpp
    src/tabs/serviceinspector.h
    src/tabs/servicespage.cpp
    src/tabs/servicespage.h
    src/tabs/viewheading.cpp
    src/tabs/viewheading.h
    src/tabs/resourcecolors.h
    src/tabs/resourcepage.cpp
    src/tabs/resourcepage.h
    src/tabs/searchable.h
    src/tabs/summaryrow.cpp
    src/tabs/summaryrow.h
    src/tabs/startuppage.cpp
    src/tabs/startuppage.h
    src/tabs/theming.h
    src/tabs/userspage.cpp
    src/tabs/userspage.h
    src/resources.qrc
)

target_link_libraries(qtmonitor PRIVATE
    Qt6::Widgets
    Qt6::DBus
    Qt6::Network
)

# One version number, in project() above, for the binary, the About dialog
# and (via packaging/version.sh) the packages.
target_compile_definitions(qtmonitor PRIVATE
    QTMONITOR_VERSION="${PROJECT_VERSION}"
)

# Translations. The .qm files are compiled from the catalogs below and
# embedded in the binary under :/i18n, so a translated build is one file with
# no runtime lookup path to get wrong. `cmake --build build --target
# update_translations` re-runs lupdate over the sources to refresh them.
qt_add_translations(qtmonitor
    TS_FILES translations/qtmonitor_en.ts
)

install(TARGETS qtmonitor
    RUNTIME DESTINATION bin
)

install(FILES org.qtmonitor.app.desktop
    DESTINATION share/applications
)

# AppStream metadata, which is what lists the app in Discover, GNOME Software
# and Flathub. Without it the project is findable only by people who already
# know its name.
install(FILES org.qtmonitor.app.metainfo.xml
    DESTINATION share/metainfo
)

# The desktop entry's Icon=qtmonitor is resolved through the hicolor theme at
# launch, so the SVG has to land on disk as well as inside the binary's Qt
# resources: the compiled-in copy is only reachable once the app is running,
# which is too late for the launcher that has to draw the icon first.
install(FILES src/icons/qtmonitor.svg
    DESTINATION share/icons/hicolor/scalable/apps
)

if(QTMONITOR_BUILD_TESTS)
    add_subdirectory(tests)
endif()
