# metadata.json's KPlugin.Version is what Plasma shows the user (widget list,
# System Settings) and cannot be generated from project(VERSION) --
# plasma_install_package() takes the package directory as-is. Catch drift
# between the two at configure time instead of at release time.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/package/metadata.json" _metadata_json)
string(JSON _metadata_version GET "${_metadata_json}" KPlugin Version)
if(NOT _metadata_version STREQUAL PROJECT_VERSION)
    message(FATAL_ERROR
        "package/metadata.json KPlugin.Version is ${_metadata_version} but "
        "project(VERSION) is ${PROJECT_VERSION} -- update metadata.json's "
        "Version field to match.")
endif()

plasma_install_package(package io.github.swim233.plasma-lyrics)
ki18n_install(translations)

if(BUILD_TESTING)
    # The appearance tests are plain QML, but they run through a QuickTest
    # binary rather than the qmltestrunner on PATH: that one is Qt 5 on Arch,
    # and it fails silently on Qt 6 QML.
    find_package(Qt6 6.6 REQUIRED COMPONENTS QuickTest)
    add_executable(tst_appearance autotests/qmltest.cpp)
    target_link_libraries(tst_appearance PRIVATE Qt6::QuickTest Qt6::Qml KF6::I18n KF6::I18nQml)
    target_compile_options(tst_appearance PRIVATE -Wno-missing-field-initializers)
    target_compile_definitions(tst_appearance PRIVATE
        QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/autotests")
    add_test(NAME tst_appearance COMMAND tst_appearance)
    # LC_ALL=C.UTF-8 stops Qt's own startup locale warning from reaching
    # the real journal via sd_journal_send() (see
    # core/tests/CMakeLists.txt for the full explanation).
    #
    # FAIL_REGULAR_EXPRESSION is the only thing that makes a QML binding loop
    # fail anything: it is reported as a warning, so the bare binary exits 0
    # with one present. Deliberately not scoped to a known loop -- the value is
    # catching the ones nobody predicted. Not a message handler inside
    # qmltest.cpp, because QTest installs its own handler for the duration of
    # the run and would swallow one installed around it.
    #
    # NOT COVERED: a loop raised while THE FIRST TEST FILE QuickTest LOADS is
    # being loaded -- tst_appearance.qml, by sort order -- on a
    # journald-enabled Qt (Arch's) in a ctest run without a controlling
    # terminal: an agent's shell, or CI's Arch job. QTestLog is not active yet,
    # so Qt's default handler applies: the warning carries no "QWARN :" prefix
    # and goes to sd_journal_send() (see core/tests/CMakeLists.txt) instead of
    # ctest's pipe -- into the real journal on a developer machine, dropped in
    # CI's container, which has no journal socket. Run from a terminal, the
    # same handler writes to stderr and ctest fails; so does CI's Debian 13
    # job, whose Qt has no journald output at all.
    #
    # The hole is exactly one file wide because QuickTest loads and runs each
    # file in sequence rather than loading all documents up front. It is empty
    # as long as tst_appearance.qml's top-level declarations inside the
    # TestCase are Component blocks that only a test function creates and
    # binding-free QtObject stubs, which emit nothing while loading. Adding a
    # test file that sorts earlier would move the uncovered region to that
    # file.
    #
    # The prefix is the marker: a loop you can see with
    # QT_FORCE_STDERR_LOGGING=1 but which carries no "QWARN :" is one this gate
    # cannot catch on a journald-enabled Qt without a controlling terminal.
    set_tests_properties(tst_appearance PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;LC_ALL=C.UTF-8"
        FAIL_REGULAR_EXPRESSION "Binding loop")

    # package/contents/config/main.xml is read by nothing else in this tree:
    # qmllint never opens it and tst_appearance instantiates the config pages
    # without a schema. KConfigLoader gives up silently at the first XML error
    # and every later <entry> vanishes, so this is the only gate between an
    # ill-formed comment and every panel key disappearing at runtime.
    find_package(Qt6 6.6 REQUIRED COMPONENTS Test)
    add_executable(tst_configschema autotests/tst_configschema.cpp)
    target_link_libraries(tst_configschema PRIVATE Qt6::Test)
    target_compile_definitions(tst_configschema PRIVATE
        PLASMOID_PACKAGE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/package")
    add_test(NAME tst_configschema COMMAND tst_configschema)
    set_tests_properties(tst_configschema PROPERTIES ENVIRONMENT "LC_ALL=C.UTF-8")
endif()
