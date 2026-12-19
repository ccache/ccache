SUITE_bullseye_SETUP() {
    echo 'int value;' >test.c

    cat <<'EOF' >write-fragment.sh
#!/bin/sh
printf '%s\n' 'coverage data for test.c' >"$COVFILE"
exec "$@"
EOF
    chmod +x write-fragment.sh
}

# Windows needs a native executable to launch the mock covc shell script.
prepare_mock_covc() {
    if $HOST_OS_WINDOWS; then
        cat > mock-covc.c <<'EOF'
#include <process.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    const char **args = calloc(argc + 2, sizeof(*args));
    args[0] = "sh.exe";
    args[1] = "write-fragment.sh";
    for (int i = 1; i < argc; ++i) {
        args[i + 1] = argv[i];
    }
    return (int)_spawnvp(_P_WAIT, args[0], args);
}
EOF
        "$REAL_COMPILER_BIN" $COMPILER_ARGS mock-covc.c -o covc.exe
    else
        cp write-fragment.sh covc
    fi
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

    # -------------------------------------------------------------------------
    TEST "Automatic fragments keep the caller's namespace and isolate plain objects"

    unset CCACHE_NODIRECT
    prepare_mock_covc
    local fragment_path="$(pwd -P)/test.o.cov"
    local mock_covc=covc
    if $HOST_OS_WINDOWS; then
        fragment_path=$(cygpath -w "$fragment_path")
        mock_covc=covc.exe
    fi
    local old_path=$PATH
    export PATH="$PWD:$PATH"
    export COVFILE="$PWD/coverage.cov"
    local compile="$CCACHE_COMPILE -MD -MF test.d -c test.c -o test.o"
    CCACHE_BULLSEYE=0 $compile
    expect_stat cache_miss 1
    CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 2
    expect_exists test.o.cov
    expect_missing coverage.cov
    expect_equal "$(cat coverage.cov.fragments/*.path)" "$fragment_path"
    mv test.o.cov first.cov
    rm test.o coverage.cov.fragments/*.path
    CCACHE_BULLSEYE=true $compile
    expect_stat direct_cache_hit 1
    expect_equal_content first.cov test.o.cov
    expect_equal "$(cat coverage.cov.fragments/*.path)" "$fragment_path"

    CCACHE_NAMESPACE=private CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 3
    CCACHE_BULLSEYE=1 $compile
    expect_stat direct_cache_hit 2
    COVCOPT=changed CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 4
    CCACHE_BULLSEYE=1 $CCACHE_COMPILE -MD -MF test.d -c test.c -o other.o
    expect_stat cache_miss 5
    expect_exists other.o.cov
    echo '# changed instrumenter' >>"$mock_covc"
    CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 6

    echo 'srcdir=$TEST_ROOT' >covc.cfg
    TEST_ROOT=first CCACHE_BULLSEYE=1 $compile
    TEST_ROOT=second CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 8
    TEST_ROOT=second CCACHE_BULLSEYE=1 $compile
    expect_stat direct_cache_hit 3

    # -------------------------------------------------------------------------
    TEST "Automatic Bullseye can redirect records independently of the cache key"

    prepare_mock_covc
    export COVFILE="$PWD/coverage.cov"
    export CCACHE_BULLSEYE=1
    local cold_records="$PWD/cold build/records"
    local warm_records="$PWD/warm build/records"
    CCACHE_BULLSEYE_RECORD_DIR="$cold_records" $compile
    expect_stat cache_miss 1
    expect_equal "$(cat "$cold_records"/*.path)" "$fragment_path"
    mv test.o.cov saved.cov
    rm test.o
    CCACHE_BULLSEYE_RECORD_DIR="$warm_records" CCACHE_READONLY=1 $compile
    expect_stat direct_cache_hit 1
    expect_equal "$(cat "$warm_records"/*.path)" "$fragment_path"
    expect_equal_content saved.cov test.o.cov
    expect_missing coverage.cov.fragments
    if CCACHE_BULLSEYE_RECORD_DIR="$PWD/test.c/records" $compile 2>/dev/null; then
        test_failed "Expected an unusable record directory to fail even on a hit"
    fi
    if CCACHE_BULLSEYE_RECORD_DIR=relative $compile 2>/dev/null; then
        test_failed "Expected a relative record directory to fail"
    fi

    # -------------------------------------------------------------------------
    TEST "Automatic Bullseye honors exclusions and instruments cache bypasses"

    prepare_mock_covc
    export COVFILE="$PWD/coverage.cov"
    export CCACHE_BULLSEYE=1
    echo '-DBullseyeCoverageDisable=1 -c test.c -o excluded.o' >args.rsp
    $CCACHE_COMPILE @args.rsp
    expect_exists excluded.o
    expect_missing excluded.o.cov
    expect_missing coverage.cov
    $CCACHE_COMPILE -c test.c -o uncached.o
    expect_exists uncached.o.cov
    CCACHE_READONLY=1 $CCACHE_COMPILE -MD -MF test.d -c test.c -o miss.o
    expect_exists miss.o.cov
    expect_stat files_in_cache 0
    if CCACHE_BULLSEYE_FRAGMENT=oops $CCACHE_COMPILE -c test.c 2>/dev/null; then
        test_failed "Expected conflicting Bullseye modes to fail"
    fi
    printf '%s\n' '#!/bin/sh' ': >"$COVFILE"' 'exec "$@"' >write-fragment.sh
    if ! $HOST_OS_WINDOWS; then
        cp write-fragment.sh covc
    fi
    if $CCACHE_COMPILE -MD -MF test.d -c test.c -o empty.o 2>/dev/null; then
        test_failed "Expected an empty Bullseye fragment to fail"
    fi
    expect_stat files_in_cache 0
    unset COVFILE
    if $CCACHE_COMPILE -c test.c 2>/dev/null; then
        test_failed "Expected automatic mode without COVFILE to fail"
    fi
    unset CCACHE_BULLSEYE
    export PATH="$old_path"
}
