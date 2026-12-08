SUITE_bullseye_SETUP() {
    echo 'int value;' >test.c

    cat <<'EOF' >write-fragment.sh
#!/bin/sh
printf '%s\n' 'coverage data for test.c' >"$COVFILE"
exec "$@"
EOF
    chmod +x write-fragment.sh
}

SUITE_bullseye() {
    # -------------------------------------------------------------------------
    TEST "Replay a coverage fragment with its object without using the plain cache entry"

    unset CCACHE_NODIRECT
    $CCACHE_COMPILE -c test.c
    expect_stat cache_miss 1
    local plain_result=$(find_result_files "$CCACHE_DIR")

    CCACHE_PREFIX="$PWD/write-fragment.sh" COVFILE=test.o.cov \
        CCACHE_BULLSEYE_FRAGMENT=test.o.cov \
        $CCACHE_COMPILE -c test.c
    expect_stat cache_miss 2
    expect_stat direct_cache_hit 0
    mv test.o.cov cold.cov
    mv test.o cold.o

    CCACHE_PREFIX="$PWD/write-fragment.sh" COVFILE=test.o.cov \
        CCACHE_BULLSEYE_FRAGMENT=test.o.cov \
        $CCACHE_COMPILE -c test.c
    expect_stat direct_cache_hit 1
    expect_equal_content cold.o test.o
    expect_equal_content cold.cov test.o.cov

    rm test.o test.o.cov
    CCACHE_NODIRECT=1 CCACHE_PREFIX="$PWD/write-fragment.sh" COVFILE=test.o.cov \
        CCACHE_BULLSEYE_FRAGMENT=test.o.cov $CCACHE_COMPILE -c test.c
    expect_stat preprocessed_cache_hit 1
    expect_equal_content cold.o test.o
    expect_equal_content cold.cov test.o.cov

    $CCACHE_COMPILE -c test.c
    expect_stat direct_cache_hit 2
    expect_stat cache_miss 2

    # Replace the instrumented result with a valid result lacking the fragment.
    local bullseye_result=$(find_result_files "$CCACHE_DIR" | grep -Fxv "$plain_result")
    cp "$plain_result" "$bullseye_result"
    rm test.o test.o.cov
    CCACHE_PREFIX="$PWD/write-fragment.sh" COVFILE=test.o.cov \
        CCACHE_BULLSEYE_FRAGMENT=test.o.cov \
        $CCACHE_COMPILE -c test.c
    expect_stat cache_miss 3
    expect_stat direct_cache_hit 2
    expect_stat preprocessed_cache_hit 1
    expect_equal_object_files cold.o test.o
    expect_equal_content cold.cov test.o.cov

    # -------------------------------------------------------------------------
    TEST "Do not cache an object when the requested coverage fragment was not produced"

    COVFILE=test.o.cov CCACHE_BULLSEYE_FRAGMENT=test.o.cov $CCACHE_COMPILE -c test.c
    expect_exists test.o
    expect_missing test.o.cov
    expect_stat compiler_produced_no_output 1
    expect_stat files_in_cache 0

    # -------------------------------------------------------------------------
    TEST "Bypass the cache when the coverage file does not match the object output"

    CCACHE_PREFIX="$PWD/write-fragment.sh" COVFILE=other.cov \
        CCACHE_BULLSEYE_FRAGMENT=other.cov $CCACHE_COMPILE -c test.c
    expect_exists test.o
    expect_exists other.cov
    expect_missing test.o.cov
    expect_stat bad_output_file 1
    expect_stat files_in_cache 0
}
