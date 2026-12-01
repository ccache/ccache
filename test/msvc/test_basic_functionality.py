import pytest


def test_basic_compilation(ccache_test):
    source = ccache_test.workdir / "test.c"
    source.write_text("int main() {}\n")

    ccache_test.compile(["/c", "test.c", "/Fohello.obj"])
    stats_1 = ccache_test.stats()
    assert stats_1["miss"] == 1
    assert stats_1["total_hit"] == 0

    ccache_test.compile(["/c", "test.c", "/Fohello.obj"])
    stats_2 = ccache_test.stats()
    assert stats_2["miss"] == 1
    assert stats_2["total_hit"] == 1
    assert (ccache_test.workdir / "hello.obj").exists()

    ccache_test.compile(["/c", "test.c"])
    stats_2 = ccache_test.stats()
    assert stats_2["miss"] == 1
    assert stats_2["total_hit"] == 2
    assert (ccache_test.workdir / "test.obj").exists()


def test_cl_environment_variable_runs_compiler(ccache_test):
    source = ccache_test.workdir / "test.c"
    source.write_text("int main() {}\n")
    ccache_test.env["CL"] = "/W4"

    ccache_test.compile(["/c", "test.c"])
    assert (ccache_test.workdir / "test.obj").exists()


def test_define_change_is_miss(ccache_test):
    source = ccache_test.workdir / "test.c"
    source.write_text("int x = VALUE;\n")

    ccache_test.compile(["/c", "/DVALUE=1", "test.c"])
    stats_1 = ccache_test.stats()
    assert stats_1["miss"] == 1

    ccache_test.compile(["/c", "/DVALUE=2", "test.c"])
    stats_2 = ccache_test.stats()
    assert stats_2["miss"] == 2
    assert stats_2["total_hit"] == 0


# MSVC indents the line marker of an indented #include like the directive.
@pytest.mark.parametrize(
    "include",
    [
        '#include "test.h"',
        '    #include "test.h"',
        '\t#include "test.h"',
        '\f#include "test.h"',
    ],
)
def test_header_change_is_miss(ccache_test, include):
    header = ccache_test.workdir / "test.h"
    header.write_text("#define VALUE 1\n")
    source = ccache_test.workdir / "test.c"
    source.write_text(f"{include}\nint x = VALUE;\n")

    ccache_test.compile(["/c", "test.c"])
    stats_1 = ccache_test.stats()
    assert stats_1["miss"] == 1
    assert stats_1["total_hit"] == 0

    header.write_text("#define VALUE 2\n")
    ccache_test.compile(["/c", "test.c"])
    stats_2 = ccache_test.stats()
    assert stats_2["miss"] == 2
    assert stats_2["direct_hit"] == 0
    assert stats_2["total_hit"] == 0


def test_indented_line_marker_lookalike_keeps_direct_mode(ccache_test):
    # Only the "#line" form of a line marker may be indented.
    source = ccache_test.workdir / "test.cpp"
    source.write_text('const char* text = R"(\n    # 1 "missing.h"\n)";\n')

    ccache_test.compile(["/c", "test.cpp"])
    ccache_test.compile(["/c", "test.cpp"])
    stats = ccache_test.stats()
    assert stats["miss"] == 1
    assert stats["direct_hit"] == 1


def test_basedir_normalizes_paths(ccache_test):
    ccache_test.env["CCACHE_NOHASHDIR"] = "1"
    ccache_test.env["CCACHE_BASEDIR"] = str(ccache_test.workdir)

    dirs = []
    for name in ["dir1", "dir2"]:
        d = ccache_test.workdir / name
        d.mkdir()
        (d / "test.c").write_text("int x;\n")
        dirs.append(d)

    ccache_test.compile(["/c", "test.c"], cwd=dirs[0])
    stats_1 = ccache_test.stats()
    assert stats_1["miss"] == 1

    ccache_test.compile(["/c", "test.c"], cwd=dirs[1])
    stats_2 = ccache_test.stats()
    assert stats_2["miss"] == 1
    assert stats_2["total_hit"] == 1


def test_basedir_keeps_output_lines_without_path(ccache_test):
    ccache_test.env["CCACHE_BASEDIR"] = str(ccache_test.workdir)
    (ccache_test.workdir / "test.cpp").write_text(
        "template <typename T> int f(T t) { return t; }\n"
        "int g() { return f(1.5); }\n"
    )

    # The source file name line and the "with [ T=double ]" lines of the
    # warning have no colon, so no path is found in them.
    expected = ccache_test.run(["cl", "/c", "/W4", "test.cpp"]).stdout
    for hits in [0, 1]:
        result = ccache_test.compile(["/c", "/W4", "test.cpp"])
        assert result.stdout == expected
        assert ccache_test.stats()["direct_hit"] == hits
