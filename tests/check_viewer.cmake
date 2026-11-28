# Acceptance check for the Viewer's version path: `aurora-viewer --version`
# must print the Aurora version and exit with status 0. CTest's
# PASS_REGULAR_EXPRESSION ignores the exit status, so both conditions are
# asserted here.

execute_process(
    COMMAND "${AURORA_VIEWER}" --version
    OUTPUT_VARIABLE viewer_stdout
    ERROR_VARIABLE viewer_stderr
    RESULT_VARIABLE viewer_result
)

if(NOT viewer_result EQUAL 0)
    message(FATAL_ERROR
        "Viewer exited with status ${viewer_result}\n"
        "stdout: ${viewer_stdout}\n"
        "stderr: ${viewer_stderr}")
endif()

if(NOT viewer_stdout MATCHES "Aurora ${AURORA_EXPECTED_VERSION}")
    message(FATAL_ERROR
        "Viewer did not print 'Aurora ${AURORA_EXPECTED_VERSION}'\n"
        "stdout: ${viewer_stdout}\n"
        "stderr: ${viewer_stderr}")
endif()
