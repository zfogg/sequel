"""Shared SQL formatting constants for Python test suites."""

import os

_indent_style = os.environ.get("SEQUEL_FORMAT_INDENT_STYLE", "spaces")
_indent_size = int(os.environ.get("SEQUEL_FORMAT_INDENT_SIZE", "2"))
if _indent_style == "tabs":
    SQL_INDENT = "\t" * _indent_size
elif _indent_style == "spaces":
    SQL_INDENT = " " * _indent_size
else:
    raise ValueError(f"Unsupported SEQUEL_FORMAT_INDENT_STYLE: {_indent_style!r}")

SQL_INDENT_BYTES = SQL_INDENT.encode("ascii")
FORMAT_DEPTH_MAX = int(os.environ.get("SEQUEL_FORMAT_DEPTH_MAX", "4096"))
