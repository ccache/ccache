import json
import subprocess

import pytest


# The CI workflow sets CCACHE_BASEDIR for every step.
@pytest.fixture(autouse=True)
def no_inherited_base_dir(ccache_test):
    ccache_test.env.pop("CCACHE_BASEDIR", None)


def write_non_ascii_header(ccache_test):
    include_dir = ccache_test.workdir / "Größe"
    include_dir.mkdir()
    # The redefinition makes cl.exe name the header in a warning.
    (include_dir / "h.h").write_text("#define VALUE 0\n#define VALUE 1\n")
    (ccache_test.workdir / "test.c").write_text('#include "h.h"\nint x = VALUE;\n')
    return ["cl", "/c", f"/I{include_dir}", "test.c"]


# cl.exe writes diagnostics and /showIncludes lines in the output code page of
# its console. Run in a new console with code page 850, so that the tests don't
# depend on the console they run in.
def run_in_cp850_console(ccache_test, args):
    return subprocess.run(
        ["cmd", "/c", "chcp", "850", ">nul", "&&", *args],
        cwd=ccache_test.workdir,
        env=ccache_test.env,
        capture_output=True,
        creationflags=subprocess.CREATE_NO_WINDOW,
    )


def assert_falls_back_to_compiler(ccache_test, cl_args):
    expected = run_in_cp850_console(ccache_test, cl_args).stdout
    assert "Größe".encode("cp850") in expected
    obj = ccache_test.workdir / "test.obj"
    obj.unlink()

    result = run_in_cp850_console(ccache_test, [ccache_test.ccache_exe, *cl_args])

    assert result.returncode == 0, result.stdout + result.stderr
    assert result.stdout == expected
    assert obj.exists()
    stats = json.loads(
        ccache_test.run(
            [ccache_test.ccache_exe, "--print-stats", "--format", "json"]
        ).stdout
    )
    assert stats["unsupported_source_encoding"] == 1
    assert stats["cache_miss"] == 0


def test_msvc_utf8_false_falls_back_to_compiler(ccache_test):
    # Without /utf-8, cl.exe writes the paths in its preprocessor output in the
    # ANSI code page.
    ccache_test.env["CCACHE_NOMSVC_UTF8"] = "1"
    assert_falls_back_to_compiler(ccache_test, write_non_ascii_header(ccache_test))
