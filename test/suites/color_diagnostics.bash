if $COMPILER_TYPE_GCC; then
    color_diagnostics_enable='-fdiagnostics-color'
    color_diagnostics_disable='-fno-diagnostics-color'
elif $COMPILER_TYPE_CLANG; then
    color_diagnostics_enable='-fcolor-diagnostics'
    color_diagnostics_disable='-fno-color-diagnostics'
fi

SUITE_color_diagnostics_PROBE() {
    if ! script --return --quiet --command true /dev/null </dev/null >/dev/null 2>&1; then
        echo "the script tool is not installed or does not support required options"
        return
    fi

    if ! $RUN_WIN_XFAIL; then
        echo "this test suite does not work on Windows"
        return
    fi

    # Probe that real compiler actually supports colored diagnostics.
    if [[ ! $color_diagnostics_enable || ! $color_diagnostics_disable ]]; then
        echo "compiler $COMPILER does not support colored diagnostics"
    elif ! $COMPILER $color_diagnostics_enable -E - </dev/null >/dev/null 2>&1; then
        echo "compiler $COMPILER (version: $compiler_version) does not support $color_diagnostics_enable"
    elif ! $COMPILER $color_diagnostics_disable -E - </dev/null >/dev/null 2>&1; then
        echo "compiler $COMPILER (version: $compiler_version) does not support $color_diagnostics_disable"
    fi
}

SUITE_color_diagnostics_SETUP() {
    unset GCC_COLORS GCC_URLS TERM_URLS COLORTERM
    export TERM=vt100
}

color_diagnostics_expect_color() {
    expect_contains "${1:?}" $'\033['
    expect_contains <(grep -F 'Wreturn-type' "$1") $'\033['
    expect_contains <(grep -F 'from preprocessor' "$1") $'\033['
}

color_diagnostics_expect_no_color() {
    expect_not_contains "${1:?}" $'\033['
}

color_diagnostics_expect_urls() {
    expect_contains <(grep -F 'Wreturn-type' "${1:?}") $'\033]8;'
}

color_diagnostics_expect_no_urls() {
    expect_not_contains "${1:?}" $'\033]8;'
}

color_diagnostics_compiler_emits_urls() {
    echo 'int f(void) {}' \
        | $COMPILER -fdiagnostics-urls=always -Wreturn-type -c -o /dev/null -x c - 2>&1 \
        | grep -Fq $'\033]8;'
}

# -fdiagnostics-plain-output was added in GCC 13.
color_diagnostics_compiler_supports_plain_output() {
    $COMPILER -fdiagnostics-plain-output -E - </dev/null >/dev/null 2>&1
}

color_diagnostics_generate_code() {
    cat <<'EOF' >"$1"
int stderr(void) { /* Warn about no return statement. */ }
#warning "Warning from preprocessor"
EOF
}

# Heap's permutation algorithm
color_diagnostics_generate_permutations() {
    local -i i
    local -i k="${1:?}-1"
    if ((k)); then
        color_diagnostics_generate_permutations "$k"
        for ((i = 0; i < k; ++i)); do
            if ((k & 1)); then
                local tmp=${A[$i]}
                A[$i]=${A[$k]}
                A[$k]=$tmp
            else
                local tmp=${A[0]}
                A[0]=${A[$k]}
                A[$k]=$tmp
            fi
            color_diagnostics_generate_permutations "$k"
        done
    else
        echo "${A[@]}"
    fi
}

color_diagnostics_run_on_pty() {
    # command uses bash syntax, make sure that script uses the bash shell to run
    SHELL=$BASH \
    script --return --quiet --command "unset GCC_COLORS GCC_URLS TERM_URLS COLORTERM; CCACHE_DIR='$CCACHE_DIR' ${2:?}" /dev/null </dev/null >"${1:?}"

    # script returns early on some platforms (leaving a child process living for
    # a short while) and the output may therefore still be pending. Work around
    # this by sleeping until the output file has content.
    retries=0
    while [ ! -s "$1" -a "$retries" -lt 100 ]; do
        sleep 0.1
        retries=$((retries + 1))
    done
}

SUITE_color_diagnostics() {
    # -------------------------------------------------------------------------
    TEST "Colored diagnostics automatically disabled when stderr is not a TTY"

    color_diagnostics_generate_code test1.c
    $CCACHE_COMPILE -Wreturn-type -c -o test1.o test1.c 2>test1.stderr
    color_diagnostics_expect_no_color test1.stderr

    # Check that subsequently running on a TTY generates a cache hit.
    color_diagnostics_run_on_pty test1.output "$CCACHE_COMPILE -Wreturn-type -c -o test1.o test1.c"
    color_diagnostics_expect_color test1.output
    expect_stat cache_miss 1
    expect_stat preprocessed_cache_hit 1

    # -------------------------------------------------------------------------
    TEST "Colored diagnostics automatically enabled when stderr is a TTY"

    color_diagnostics_generate_code test1.c
    color_diagnostics_run_on_pty test1.output "$CCACHE_COMPILE -Wreturn-type -c -o test1.o test1.c"
    color_diagnostics_expect_color test1.output

    # Check that subsequently running without a TTY generates a cache hit.
    $CCACHE_COMPILE -Wreturn-type -c -o test1.o test1.c 2>test1.stderr
    color_diagnostics_expect_no_color test1.stderr
    expect_stat cache_miss 1
    expect_stat preprocessed_cache_hit 1

    if $COMPILER_TYPE_GCC; then
        # ---------------------------------------------------------------------
        TEST "-fcolor-diagnostics not accepted for GCC"

        generate_code 1 test.c

        if $CCACHE_COMPILE -fcolor-diagnostics -c test.c >&/dev/null; then
            test_failed "-fcolor-diagnostics unexpectedly accepted by GCC"
        fi
        expect_stat preprocessor_error 1

        # ---------------------------------------------------------------------
        TEST "-fcolor-diagnostics not accepted for GCC for cached result"

        generate_code 1 test.c

        if ! $CCACHE_COMPILE -c test.c >&/dev/null; then
            test_failed "unknown error compiling"
        fi
        if $CCACHE_COMPILE -fcolor-diagnostics -c test.c >&/dev/null; then
            test_failed "-fcolor-diagnostics unexpectedly accepted by GCC"
        fi
        expect_stat preprocessor_error 1

        # ---------------------------------------------------------------------
        TEST "-fcolor-diagnostics passed to underlying compiler for unknown compiler type"

        generate_code 1 test.c

        CCACHE_COMPILERTYPE=other $CCACHE_COMPILE -c test.c
        expect_stat cache_miss 1

        if CCACHE_COMPILERTYPE=other $CCACHE_COMPILE -fcolor-diagnostics -c test.c >&/dev/null; then
            test_failed "-fcolor-diagnostics unexpectedly accepted by GCC"
        fi
        expect_stat preprocessor_error 1

        # ---------------------------------------------------------------------
        if color_diagnostics_compiler_supports_plain_output; then
            TEST "-fdiagnostics-plain-output on a TTY"

            color_diagnostics_generate_code test1.c
            color_diagnostics_run_on_pty test1.output "$CCACHE_COMPILE -fdiagnostics-plain-output -Wreturn-type -c -o test1.o test1.c"
            expect_contains test1.output 'Wreturn-type'
            expect_not_contains test1.output $'\033'
        fi

        # ---------------------------------------------------------------------
        TEST "Retry without -fdiagnostics-urls for GCC older than 10"

        generate_code 1 test.c

        # Mimic GCC 9, which suggests -fdiagnostics-color when rejecting
        # -fdiagnostics-urls.
        cat >gcc <<EOF
#!/bin/sh
for arg in "\$@"; do
    case \$arg in
        -fdiagnostics-urls=*)
            echo "gcc: error: unrecognized command line option '\$arg'; did you mean '-fdiagnostics-color=always'?" >&2
            exit 1
            ;;
    esac
done
exec $COMPILER "\$@"
EOF
        chmod +x gcc

        CCACHE_LOGFILE=ccache.log $CCACHE ./gcc -c test.c
        expect_stat cache_miss 1
        expect_contains ccache.log "-fdiagnostics-urls is unsupported"
        expect_not_contains ccache.log "-fdiagnostics-color is unsupported"
    fi

    if $COMPILER_TYPE_GCC && color_diagnostics_compiler_emits_urls; then
        # ---------------------------------------------------------------------
        TEST "Diagnostic URLs automatically enabled when stderr is a TTY"

        color_diagnostics_generate_code test1.c
        color_diagnostics_run_on_pty test1.output "$CCACHE_COMPILE -Wreturn-type -c -o test1.o test1.c"
        color_diagnostics_expect_urls test1.output

        # Check that subsequently running without a TTY generates a cache hit.
        $CCACHE_COMPILE -Wreturn-type -c -o test1.o test1.c 2>test1.stderr
        color_diagnostics_expect_no_urls test1.stderr
        color_diagnostics_expect_no_color test1.stderr
        expect_stat cache_miss 1
        expect_stat preprocessed_cache_hit 1

        # ---------------------------------------------------------------------
        TEST "Diagnostic URLs replayed on a TTY after a miss without a TTY"

        color_diagnostics_generate_code test1.c
        $CCACHE_COMPILE -Wreturn-type -c -o test1.o test1.c 2>test1.stderr
        color_diagnostics_expect_no_urls test1.stderr
        color_diagnostics_expect_no_color test1.stderr

        color_diagnostics_run_on_pty test1.output "$CCACHE_COMPILE -Wreturn-type -c -o test1.o test1.c"
        color_diagnostics_expect_urls test1.output
        expect_stat cache_miss 1
        expect_stat preprocessed_cache_hit 1

        # ---------------------------------------------------------------------
        TEST "-fdiagnostics-urls=never on a TTY"

        color_diagnostics_generate_code test1.c
        color_diagnostics_run_on_pty test1.output "$CCACHE_COMPILE -fdiagnostics-urls=never -Wreturn-type -c -o test1.o test1.c"
        color_diagnostics_expect_no_urls test1.output
        color_diagnostics_expect_color test1.output

        # ---------------------------------------------------------------------
        TEST "-fdiagnostics-urls=always without a TTY"

        color_diagnostics_generate_code test1.c
        $CCACHE_COMPILE -fdiagnostics-urls=always -Wreturn-type -c -o test1.o test1.c 2>test1.stderr
        color_diagnostics_expect_urls test1.stderr
        color_diagnostics_expect_no_color test1.stderr
    fi

    if $COMPILER_TYPE_CLANG; then
        # ---------------------------------------------------------------------
        TEST "-fcolor-diagnostics works when passed to cc1 with -Xclang"

        color_diagnostics_generate_code test1.c
        $CCACHE_COMPILE -Xclang -fcolor-diagnostics -Wreturn-type -c -o test1.o test1.c 2>test1.stderr
        color_diagnostics_expect_color test1.stderr
    fi

    while read -r case; do
        # ---------------------------------------------------------------------
        TEST "Cache object shared across ${case}"

        color_diagnostics_generate_code test1.c
        local each
        for each in ${case}; do
            case $each in
                color,*)
                    local color_flag=$color_diagnostics_enable
                    local color_expect=color
                    ;;
                nocolor,*)
                    local color_flag=$color_diagnostics_disable
                    local color_expect=no_color
                    ;;
            esac
            case $each in
                *,tty)
                    color_diagnostics_run_on_pty test1.output "$CCACHE_COMPILE $color_flag -Wreturn-type -c -o test1.o test1.c"
                    color_diagnostics_expect_$color_expect test1.output
                    ;;
                *,notty)
                    $CCACHE_COMPILE $color_flag -Wreturn-type -c -o test1.o test1.c 2>test1.stderr
                    color_diagnostics_expect_$color_expect test1.stderr
                    ;;
            esac
        done
        expect_stat cache_miss 1
        expect_stat preprocessed_cache_hit 3
    done < <(
        A=({color,nocolor},{tty,notty})
        color_diagnostics_generate_permutations "${#A[@]}"
    )
}
