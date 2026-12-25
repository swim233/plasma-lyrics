# --explain is a read-only diagnostic and must never touch the settings file,
# and in particular must not run Config::migrateLegacySettings() (which calls
# QSettings::sync() unconditionally).

set(_ini "${CONFIG_HOME}/plasma-lyrics/plasma-lyricsd.ini")
file(MAKE_DIRECTORY "${CONFIG_HOME}/plasma-lyrics")
# A leftover `@Invalid()` literal on all three keys that
# migrateLegacySettings() would rewrite if it ran on this path.
file(WRITE "${_ini}"
    "[players]\nblacklist=@Invalid()\n\n[filter]\nmusicUrlPrefixes=@Invalid()\nplatforms=@Invalid()\n")

file(READ "${_ini}" _before_contents)

execute_process(
    # --provider local keeps this test free of any real network dependency.
    COMMAND "${CMAKE_COMMAND}" -E env "XDG_CONFIG_HOME=${CONFIG_HOME}"
            "XDG_CACHE_HOME=${CACHE_HOME}"
            "${DAEMON}" --explain --provider local Song Artist
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)

file(READ "${_ini}" _after_contents)

# Sanity check that --explain actually ran the real path rather than the file
# staying untouched because the process failed before getting there. Exit
# code is not part of this check: 1 is the normal, expected result for a
# query that matches nothing.
if(NOT output MATCHES "provider chain:")
    message(FATAL_ERROR "--explain did not complete normally, cannot conclude anything from this run:\nresult=${result}\n${output}${error}")
endif()

# Not comparing mtimes: file(TIMESTAMP) here only has one-second resolution,
# so it could not reliably tell "rewritten with identical bytes" apart from
# "never touched" within a single fast test run.
if(NOT _before_contents STREQUAL _after_contents)
    message(FATAL_ERROR
        "--explain modified the settings file content:\nbefore:\n${_before_contents}\nafter:\n${_after_contents}\ndaemon output:\n${output}${error}")
endif()
