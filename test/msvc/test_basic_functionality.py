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


@pytest.mark.parametrize("direct", [True, False])
def test_per_object_pdb_is_restored_and_links(ccache_test, direct):
    ccache_test.env["CCACHE_MSVC_ZI"] = "1"
    if not direct:
        ccache_test.env["CCACHE_NODIRECT"] = "1"

    (ccache_test.workdir / "test.c").write_text("int main(void) { return 0; }\n")
    output = ccache_test.workdir / "output dir"
    output.mkdir()
    obj = output / "test.obj"
    pdb = output / "test.obj.pdb"
    args = [
        "/c", "/Zi", "/Fooutput dir/test.obj", "/Fdoutput dir/test.obj.pdb", "test.c"
    ]

    ccache_test.compile(args)
    assert ccache_test.stats()["miss"] == 1
    original_obj = obj.read_bytes()
    original_pdb = pdb.read_bytes()

    # An existing PDB might also be used by compilations outside ccache.
    ccache_test.compile(args)
    assert ccache_test.stats()["miss"] == 1
    assert ccache_test.stats()["total_hit"] == 0

    obj.unlink()
    pdb.unlink()
    ccache_test.compile(args)
    stats = ccache_test.stats()
    assert stats["miss"] == 1
    assert stats["direct_hit" if direct else "preprocessed_hit"] == 1
    assert obj.read_bytes() == original_obj
    assert pdb.read_bytes() == original_pdb

    ccache_test.run(["link", "/DEBUG:FULL", "/WX", "/OUT:test.exe", str(obj)])
    assert (ccache_test.workdir / "test.pdb").exists()

    ccache_test.compile(["/c", "/Zi", "/Foother.obj", "/Fdother.obj.pdb", "test.c"])
    assert ccache_test.stats()["miss"] == 2
    assert ccache_test.stats()["total_hit"] == 1


@pytest.mark.parametrize("direct", [True, False])
def test_automatic_pdb_restores_after_clean_and_links(ccache_test, direct):
    env = ccache_test.env
    env["CCACHE_MSVC_ZI"] = "1"
    if not direct:
        env["CCACHE_NODIRECT"] = "1"

    workdir = ccache_test.workdir
    (workdir / "test.c").write_text("int main(void) { return 0; }\n")
    output = workdir / "output dir"
    output.mkdir()
    obj = output / "test.obj"
    pdb = output / "test.obj.pdb"
    shared_pdb = workdir / "shared.pdb"
    linker_pdb = output / "test.pdb"
    shared_pdb.write_bytes(b"shared compiler PDB")
    linker_pdb.write_bytes(b"linker PDB")
    (workdir / "compile.rsp").write_text(
        '/c /Zi "/Fooutput dir/test.obj" /Fdshared.pdb test.c\n'
    )
    args = ["@compile.rsp"]

    # An empty read-only cache still runs the compiler with the private /Fd.
    env["CCACHE_READONLY"] = "1"
    ccache_test.compile(args)
    assert pdb.is_file()
    obj.unlink()
    del env["CCACHE_READONLY"]
    ccache_test.reset_stats()

    ccache_test.compile(args)
    assert ccache_test.stats()["miss"] == 1
    original_obj = obj.read_bytes()
    original_pdb = pdb.read_bytes()

    # Ninja clean removes the object, but not the private PDB.
    obj.unlink()
    ccache_test.compile(args)
    stats = ccache_test.stats()
    assert stats["miss"] == 1
    assert stats["direct_hit" if direct else "preprocessed_hit"] == 1
    assert obj.read_bytes() == original_obj
    assert pdb.read_bytes() == original_pdb
    assert shared_pdb.read_bytes() == b"shared compiler PDB"
    assert linker_pdb.read_bytes() == b"linker PDB"

    ccache_test.run(["link", "/DEBUG:FULL", "/WX", "/OUT:test.exe", str(obj)])


@pytest.mark.parametrize(
    ("explicit_pdb", "warns"),
    [(None, False), ("test.obj.pdb", False), ("shared.pdb", True)],
)
def test_automatic_pdb_warns_only_when_overriding_fd(ccache_test, explicit_pdb, warns):
    ccache_test.env["CCACHE_MSVC_ZI"] = "1"
    workdir = ccache_test.workdir
    (workdir / "test.c").write_text("int value;\n")
    args = ["/c", "/Zi", "/Fotest.obj", "test.c"]
    if explicit_pdb is not None:
        args.append(f"/Fd{explicit_pdb}")

    warning = "ccache: warning: overriding MSVC /Fd path"
    for _ in range(2):
        result = ccache_test.compile(args)
        assert result.stderr.count(warning) == int(warns)
        if warns:
            assert f'{warning} "shared.pdb" with "test.obj.pdb"' in result.stderr
        assert (workdir / "test.obj.pdb").is_file()
        (workdir / "test.obj").unlink()

    assert ccache_test.stats()["total_hit"] == 1


@pytest.mark.parametrize("explicit_pdb", ["shared.pdb", "test.pdb", "test.obj.pdb"])
def test_zi_bypasses_cache_without_opt_in(ccache_test, explicit_pdb):
    workdir = ccache_test.workdir
    (workdir / "test.c").write_text("int value;\n")
    args = ["/c", "/Zi", "/Fotest.obj", f"/Fd{explicit_pdb}", "test.c"]
    for _ in range(2):
        result = ccache_test.compile(args)
        assert "ccache: warning:" not in result.stderr
        (workdir / "test.obj").unlink()
        (workdir / explicit_pdb).unlink()

    assert ccache_test.stats()["miss"] == 0
    assert ccache_test.stats()["total_hit"] == 0


@pytest.mark.parametrize("env_var", ["CL", "_CL_"])
def test_cl_environment_variable_preserves_shared_pdb(ccache_test, env_var):
    source = ccache_test.workdir / "test.c"
    source.write_text("int main(void) { return 0; }\n")
    ccache_test.env["CCACHE_MSVC_ZI"] = "1"
    ccache_test.env[env_var] = "/W4"

    ccache_test.compile(["/c", "/Zi", "/Fdshared.pdb", "test.c"])
    assert (ccache_test.workdir / "test.obj").exists()
    assert (ccache_test.workdir / "shared.pdb").exists()
    assert not (ccache_test.workdir / "test.obj.pdb").exists()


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
