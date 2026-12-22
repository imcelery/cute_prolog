function(expect_output label expected_status expected_output executable)
    execute_process(COMMAND "${executable}" ${ARGN}
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    string(REPLACE "\r\n" "\n" output "${output}")
    if(NOT status STREQUAL expected_status OR NOT output STREQUAL expected_output)
        message(FATAL_ERROR "${label}: exit=${status}, stdout=${output}, stderr=${error}")
    endif()
endfunction()

expect_output(version 0 "CUTE Prolog ${PROJECT_VERSION}" "${CUTEPL}" --version)
expect_output(arithmetic 0 "X = 3.5." "${CUTEPL}" --query "X is 3 + 0.5.")
expect_output(failed_query 1 "false." "${CUTEPL}" --query "fail.")
expect_output(halt_status 7 "" "${CUTEPL}" --query "halt(7).")

file(COPY_FILE "${EXAMPLE}" "${CMAKE_CURRENT_BINARY_DIR}/routes тест.pl")
set(routes "${CMAKE_CURRENT_BINARY_DIR}/routes тест.pl")
expect_output(load_and_query 0 "X = kazan.\nX = tver.\nX = samara."
    "${CUTEPL}" --load "${routes}" --query "route(moscow, X).")
expect_output(positional_source 0 "true." "${CUTEPL}" "${routes}" --query "route(moscow, samara).")
expect_output(missing_file 1 "" "${CUTEPL}" --load "${routes}.missing" --query "true.")

expect_output(compiled_modules 0 "X = 10." "${CUTEPL_TESTS}" --query "native_ops_client:client_value(X).")
expect_output(compiled_cycles 0 "1\n3" "${CUTEPL_TESTS}" cycle_case check)
expect_output(compiled_unicode 0 "C = _G0, T = _G1." "${CUTEPL_TESTS}" --query
    "findall(C,(native_unicode_fixture:unicode_token(T),atom_codes(T,C)),[[97],[946],[945]]).")
