"""Black-box tests of the C executable; no Go toolchain required."""

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from conftest import FORMAT_DEPTH_MAX, SQL_INDENT_BYTES

BINARY = str(Path(sys.argv.pop(1)).resolve())


def run(*args, sql=b""):
    return subprocess.run([BINARY, *args], input=sql, capture_output=True, timeout=10)


class BinaryTests(unittest.TestCase):
    def test_stdout_dialects(self):
        for dialect in ("generic", "postgresql", "mysql", "sqlite", "duckdb", "clickhouse"):
            with self.subTest(dialect=dialect):
                result = run("format", "--dialect", dialect, sql=b"select a,b from t where id=42;")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn(b"a,", result.stdout)
                self.assertIn(b"id = 42", result.stdout)

    def test_nested_format_expansion(self):
        sql = b"select (" * 40 + b"select 1" + b")" * 40
        result = run("format", sql=sql)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.count(b"select"), 41)
        self.assertEqual(result.stdout.count(b"("), 40)
        self.assertEqual(result.stdout.count(b")"), 40)

    def test_selective_sanitize(self):
        sql = "/* private */ SELECT 'secret', 42, $1 -- private\nFROM t"
        for flags, want in [
            ([], b"SELECT ?, ?, ? FROM t"),
            (["--remove-comments"], b"SELECT 'secret', 42, $1 FROM t"),
            (["--replace-literals"], b"/* private */ SELECT ?, ?, ? -- private\nFROM t"),
            (["--remove-comments", "--replace-literals"], b"SELECT ?, ?, ? FROM t"),
        ]:
            result = run("sanitize", "--dialect", "postgresql", *flags, sql)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout, want)
        self.assertNotEqual(run("format", "--remove-comments", sql).returncode, 0)

    def test_sanitize(self):
        result = run("sanitize", "select * from t where name='secret' and id=42")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn(b"secret", result.stdout)
        self.assertNotIn(b"42", result.stdout)
        self.assertIn(b"?", result.stdout)

    def test_argument_and_pipe_agree(self):
        sql = "select a,b from t where x=1; -- tail\nselect 'keep  spaces';"
        for command in ("format", "sanitize"):
            a = run(command, sql)
            b = run(command, sql=sql.encode())
            self.assertEqual(a.returncode, 0, a.stderr)
            self.assertEqual(b.returncode, 0, b.stderr)
            self.assertEqual(a.stdout, b.stdout)

    def test_files(self):
        cases = [
            (
                "postgresql",
                b"-- name: First :one\nselect   a, b  from   t; -- trailing\n\n-- Second\nselect   'x;  y', $$a;\n b$$;\n",
                b"-- name: First :one\nselect a, b from t; -- trailing\n\n-- Second\nselect 'x;  y', $$a;\n b$$;\n",
            ),
            (
                "sqlite",
                b"\r\n  select   [a]  from t;\r\n\r\n  select   'b';\r\n",
                b"\r\n  select [a] from t;\r\n\r\n  select 'b';\r\n",
            ),
            (
                "postgresql",
                b"/* outer\n /* inner */  end */\nselect   1;",
                b"/* outer\n /* inner */  end */\nselect 1;",
            ),
            (
                "mysql",
                b"# comment\nselect   `a`, 'a  b'; # tail\nselect   2;",
                b"# comment\nselect `a`, 'a  b'; # tail\nselect 2;",
            ),
            ("postgresql", b"select   'a'\n  'b';\n", b"select 'a'\n  'b';\n"),
            ("generic", b"", b""),
            ("generic", b" \t\n\n", b" \t\n\n"),
            ("generic", b"select   1;", b"select 1;"),
            ("postgresql", b"select  a::text, b->>'x', - -1, x != 2;", b"select a::text, b->>'x', - -1, x != 2;"),
            ("postgresql", "select   'æ—¥æœ¬èªž  cafÃ©';\r".encode(), "select 'æ—¥æœ¬èªž  cafÃ©';\r".encode()),
        ]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "queries with spaces.sql"
            for dialect, sql, _ in cases:
                with self.subTest(sql=sql):
                    expected_run = run("format", "--dialect", dialect, sql=sql)
                    self.assertEqual(expected_run.returncode, 0, expected_run.stderr)
                    expected = expected_run.stdout
                    path.write_bytes(sql)
                    path.chmod(0o640)
                    mode = path.stat().st_mode
                    for _ in range(2):
                        result = run("format", "--dialect", dialect, "--edit-file", str(path))
                        self.assertEqual(result.returncode, 0, result.stderr)
                        self.assertEqual(result.stdout, b"")
                        self.assertEqual(path.read_bytes(), expected)
                        self.assertEqual(path.stat().st_mode, mode)
                    self.assertEqual(list(Path(directory).glob("*.tmp")), [])

    def test_errors_preserve_original(self):
        bad = [
            b"select 'unterminated",
            b"/* unfinished",
            b"select $$unfinished",
            b"select \0",
            b"select \xff",
            b"x," * 65537 + b"'broken",
        ]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "bad.sql"
            for sql in bad:
                path.write_bytes(sql)
                result = run("format", "--dialect", "postgresql", "--edit-file", str(path))
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(result.stdout, b"")
                self.assertEqual(path.read_bytes(), sql)
                self.assertEqual(list(Path(directory).glob("*.tmp")), [])

    def test_unicode_arguments_and_paths(self):
        sql = "select   '日本語 café 😀';"
        for command in ("format", "sanitize"):
            argument = run(command, sql)
            piped = run(command, sql=sql.encode())
            self.assertEqual(argument.returncode, 0, argument.stderr)
            self.assertEqual(piped.returncode, 0, piped.stderr)
            self.assertEqual(argument.stdout, piped.stdout)
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory) / "日本語 café 😀"
            folder.mkdir()
            path = folder / "日本.sql"
            path.write_bytes(sql.encode())
            expected = run("format", sql=sql.encode())
            self.assertEqual(expected.returncode, 0, expected.stderr)
            result = run("format", "--edit-file", str(path))
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(path.read_bytes(), expected.stdout)
            self.assertEqual(list(folder.glob("*.tmp")), [])

    @unittest.skipUnless(os.name == "nt", "Windows read-only replacement behavior")
    def test_readonly_failure_removes_temp(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "readonly.sql"
            path.write_bytes(b"select   1;")
            path.chmod(0o444)
            try:
                result = run("format", "--edit-file", str(path))
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(path.read_bytes(), b"select   1;")
                self.assertEqual(list(Path(directory).glob("*.tmp")), [])
            finally:
                path.chmod(0o666)

    def test_bad_arguments(self):
        for args in [
            [],
            ["unknown"],
            ["format", "--dialect", "unknown"],
            ["sanitize", "--edit-file", "x"],
            ["format", "--edit-file", "missing.sql"],
            ["format", "a", "b"],
            ["format", "--edit-file", "x", "select 1"],
            ["format", "--edit-file", ""],
        ]:
            with self.subTest(args=args):
                self.assertNotEqual(run(*args).returncode, 0)

    def test_pipe_limit_and_nul(self):
        for sql in [b"x," * 65537 + b"'broken", b"select \0 1"]:
            self.assertNotEqual(run("format", sql=sql).returncode, 0)

    def test_help(self):
        for args in [("--help",), ("format", "--help")]:
            result = run(*args)
            self.assertEqual(result.returncode, 0)
            self.assertIn(b"Usage:", result.stdout)

    def test_nested_where_condition_wrapping(self):
        sql = (
            b"SELECT 1 FROM ranked "
            b"WHERE (:search::text = '' AND rank IS NOT NULL) "
            b"OR (:search::text <> '' AND ((position('#' IN :search::text) = 0 "
            b"AND strpos(lower(display_name), lower(:search::text)) > 0) "
            b"OR lower(display_name || '#' || lpad(public_tag::text, greatest(6, length(public_tag::text)), '0')) = lower(:search::text)))"
        )
        expected = (
            b"SELECT 1\n"
            b"FROM ranked\n"
            b"WHERE\n"
            + SQL_INDENT_BYTES * 1
            + b"(:search::text = '' AND rank IS NOT NULL)\n"
            + SQL_INDENT_BYTES * 1
            + b"OR (\n"
            + SQL_INDENT_BYTES * 2
            + b":search::text <> ''\n"
            + SQL_INDENT_BYTES * 2
            + b"AND (\n"
            + SQL_INDENT_BYTES * 3
            + b"(\n"
            + SQL_INDENT_BYTES * 4
            + b"position('#' IN :search::text) = 0\n"
            + SQL_INDENT_BYTES * 4
            + b"AND strpos(lower(display_name), lower(:search::text)) > 0\n"
            + SQL_INDENT_BYTES * 3
            + b")\n"
            + SQL_INDENT_BYTES * 3
            + b"OR lower(\n"
            + SQL_INDENT_BYTES * 4
            + b"display_name\n"
            + SQL_INDENT_BYTES * 4
            + b"|| '#'\n"
            + SQL_INDENT_BYTES * 4
            + b"|| lpad(public_tag::text, greatest(6, length(public_tag::text)), '0')\n"
            + SQL_INDENT_BYTES * 3
            + b") = lower(:search::text)\n"
            + SQL_INDENT_BYTES * 2
            + b")\n"
            + SQL_INDENT_BYTES * 1
            + b")"
        )
        first = run("format", "--dialect", "postgresql", sql=sql)
        self.assertEqual(first.returncode, 0)
        self.assertEqual(first.stdout, expected)
        second = run("format", "--dialect", "postgresql", sql=first.stdout)
        self.assertEqual(second.returncode, 0)
        self.assertEqual(second.stdout, expected)

    def test_short_parenthesized_conditions_and_between_stay_compact(self):
        short = b"SELECT 1 FROM t WHERE (a = 1 AND b = 2) OR (c = 3 AND d = 4)"
        out = run("format", "--dialect", "postgresql", sql=short)
        self.assertEqual(out.returncode, 0)
        self.assertEqual(
            out.stdout,
            b"SELECT 1\nFROM t\nWHERE\n"
            + SQL_INDENT_BYTES * 1
            + b"(a = 1 AND b = 2)\n"
            + SQL_INDENT_BYTES * 1
            + b"OR (c = 3 AND d = 4)",
        )
        between = (
            b"SELECT 1 FROM t WHERE (created_at BETWEEN '2026-01-01'::timestamptz "
            b"AND '2026-12-31'::timestamptz AND active = true)"
        )
        out_between = run("format", "--dialect", "postgresql", sql=between)
        self.assertEqual(out_between.returncode, 0)
        self.assertIn(b"BETWEEN '2026-01-01'::timestamptz AND '2026-12-31'::timestamptz", out_between.stdout)

    def test_group_wrapper_skips_nested_select_and_comma_lists(self):
        with_select = (
            b"SELECT 1 FROM t WHERE (a = 1 AND EXISTS (SELECT 1 FROM other o "
            b"WHERE o.id = t.id AND o.active = true AND o.kind = 'ranked'))"
        )
        out = run("format", "--dialect", "postgresql", sql=with_select)
        self.assertEqual(out.returncode, 0)
        expected_select = (
            b"SELECT 1\n"
            b"FROM t\n"
            b"WHERE\n"
            + SQL_INDENT_BYTES * 1
            + b"(\n"
            + SQL_INDENT_BYTES * 2
            + b"a = 1\n"
            + SQL_INDENT_BYTES * 2
            + b"AND EXISTS (\n"
            + SQL_INDENT_BYTES * 2
            + b"SELECT 1\n"
            + SQL_INDENT_BYTES * 2
            + b"FROM other o\n"
            + SQL_INDENT_BYTES * 2
            + b"WHERE\n"
            + SQL_INDENT_BYTES * 3
            + b"o.id = t.id AND o.active = true AND o.kind = 'ranked'\n"
            + SQL_INDENT_BYTES * 1
            + b")\n"
            b")"
        )
        self.assertEqual(out.stdout, expected_select)
        with_commas = (
            b"SELECT 1 FROM t WHERE lower(coalesce(display_name || '#' || public_tag::text, "
            b"'unknown_player_name_placeholder_value')) = lower(:search::text)"
        )
        out_commas = run("format", "--dialect", "postgresql", sql=with_commas)
        self.assertEqual(out_commas.returncode, 0)
        self.assertIn(
            b"coalesce(display_name || '#' || public_tag::text, 'unknown_player_name_placeholder_value')",
            out_commas.stdout,
        )

    def test_select_inline_vs_wrapped_width_limit(self):
        short_select = run("format", "--dialect", "postgresql", sql=b"SELECT 1 FROM t")
        self.assertEqual(short_select.returncode, 0)
        self.assertEqual(short_select.stdout, b"SELECT 1\nFROM t")

        long_expr = b"coalesce(very_long_column_name_one, very_long_column_name_two, very_long_column_name_three) AS result_value"
        long_select = run("format", "--dialect", "postgresql", sql=b"SELECT " + long_expr + b" FROM t")
        self.assertEqual(long_select.returncode, 0)
        self.assertTrue(long_select.stdout.startswith(b"SELECT\n" + SQL_INDENT_BYTES))

        edge_select = b"SELECT coalesce(alpha_beta_gamma_delta_eps_zeta_eta_theta_iota_kappa_ab, 1) AS x"
        self.assertEqual(len(edge_select), 80)
        top_level = run("format", "--dialect", "postgresql", sql=edge_select)
        self.assertEqual(top_level.returncode, 0)
        self.assertTrue(top_level.stdout.startswith(b"SELECT coalesce("))

        nested = b"SELECT 1 FROM t WHERE EXISTS (SELECT 1 FROM u WHERE EXISTS (" + edge_select + b"))"
        nested_out = run("format", "--dialect", "postgresql", sql=nested)
        self.assertEqual(nested_out.returncode, 0)
        self.assertIn(b"SELECT\n" + SQL_INDENT_BYTES * 3 + b"coalesce(", nested_out.stdout)

    def test_format_depth_limit(self):
        # Note: the CLI parser rejects bare paren nesting > 64 levels before the
        # formatter runs; exact SEQUEL_FORMAT_DEPTH_MAX is tested via
        # sequel_format_tokens in sql_format_api_test.c.
        deep = b"(" * (FORMAT_DEPTH_MAX + 1) + b"1" + b")" * (FORMAT_DEPTH_MAX + 1)
        result = run("format", "--dialect", "postgresql", sql=deep)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, b"")

    @unittest.skipIf(os.name == "nt", "POSIX pseudo-terminal required")
    def test_interactive_stdin_does_not_wait(self):
        import pty

        master, slave = pty.openpty()
        try:
            for command in ("format", "sanitize"):
                result = subprocess.run([BINARY, command], stdin=slave, capture_output=True, timeout=3)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(b"Usage:", result.stderr)
            result = subprocess.run([BINARY, "format", "select 1"], stdin=slave, capture_output=True, timeout=3)
            self.assertEqual(result.returncode, 0)
        finally:
            os.close(master)
            os.close(slave)

    @unittest.skipIf(os.name == "nt", "POSIX symlink permissions required")
    def test_symlinks_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            original = Path(directory) / "original.sql"
            original.write_bytes(b"select   1;")
            link = Path(directory) / "link.sql"
            link.symlink_to(original)
            self.assertNotEqual(run("format", "--edit-file", str(link)).returncode, 0)
            self.assertEqual(original.read_bytes(), b"select   1;")


if __name__ == "__main__":
    unittest.main()
