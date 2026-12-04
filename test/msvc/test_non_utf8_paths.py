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


# cl.exe names a header next to the including file by its absolute path.
def write_non_ascii_source_dir(ccache_test):
    source_dir = ccache_test.workdir / "Größe"
    source_dir.mkdir()
    (source_dir / "h.h").write_text("#define VALUE 0\n#define VALUE 1\n")
    (source_dir / "test.c").write_text('#include "h.h"\nint x = VALUE;\n')
    return ["cl", "/c", r"Größe\test.c"]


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


# In depend mode, ccache takes the include files from the /showIncludes lines.
# With base_dir, it makes the paths in them and in diagnostics relative.
@pytest.mark.parametrize("mode", ["depend", "base_dir", "base_dir_show_includes"])
def test_non_utf8_path_in_output_falls_back_to_compiler(ccache_test, mode):
    cl_args = write_non_ascii_source_dir(ccache_test)
    if mode == "depend":
        ccache_test.env["CCACHE_DEPEND"] = "1"
    else:
        ccache_test.env["CCACHE_BASEDIR"] = str(ccache_test.workdir)
    if mode == "base_dir_show_includes":
        cl_args.append("/showIncludes")
    assert_falls_back_to_compiler(ccache_test, cl_args)


# ccache passes the /I path below base_dir to cl.exe as a relative path, so
# cl.exe names the header by a relative path, which ccache keeps as it is.
@pytest.mark.parametrize("show_includes", [False, True])
def test_base_dir_keeps_relative_non_utf8_path(ccache_test, show_includes):
    ccache_test.env["CCACHE_BASEDIR"] = str(ccache_test.workdir)
    cl_args = write_non_ascii_header(ccache_test)
    if show_includes:
        cl_args.append("/showIncludes")
    obj = ccache_test.workdir / "test.obj"

    outputs = []
    for hits in [0, 1]:
        result = run_in_cp850_console(ccache_test, [ccache_test.ccache_exe, *cl_args])
        assert result.returncode == 0, result.stdout + result.stderr
        assert obj.exists()
        obj.unlink()
        outputs.append(result.stdout)
        stats = ccache_test.stats()
        assert stats["miss"] == 1
        assert stats["direct_hit"] == hits
    assert r"Größe\h.h(2): warning".encode("cp850") in outputs[0]
    assert outputs[1] == outputs[0]


def test_absolute_paths_in_stderr_keeps_non_utf8_path(ccache_test):
    ccache_test.env["CCACHE_ABSSTDERR"] = "1"
    cl_args = write_non_ascii_header(ccache_test)
    expected = run_in_cp850_console(ccache_test, cl_args).stdout
    assert "Größe".encode("cp850") in expected
    obj = ccache_test.workdir / "test.obj"

    # The paths are rewritten when sending the output, on a miss and on a hit.
    for hits in [0, 1]:
        obj.unlink()
        result = run_in_cp850_console(ccache_test, [ccache_test.ccache_exe, *cl_args])
        assert result.returncode == 0, result.stdout + result.stderr
        assert result.stdout == expected
        assert obj.exists()
        stats = ccache_test.stats()
        assert stats["miss"] == 1
        assert stats["direct_hit"] == hits
