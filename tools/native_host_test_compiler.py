# SPDX-License-Identifier: GPL-2.0-or-later
"""Select a runnable Windows compiler for native host-only fixtures."""
from pathlib import Path
import shutil
import subprocess


def select_host_compiler(host_tools, explicit=None):
    """Prefer the verified MinGW path, falling back to Windows-targeting Zig."""
    try:
        compiler = Path(host_tools.host_compiler(explicit)).resolve()
    except ValueError as gcc_error:
        if explicit is not None:
            raise

        zig = shutil.which("zig")
        if not zig:
            raise ValueError(
                "A Windows host GCC or Zig cc is required; use --host-compiler "
                "to identify a MinGW compiler."
            ) from gcc_error

        compiler = Path(zig).resolve()
        probe = subprocess.run(
            [str(compiler), "cc", "-dumpmachine"],
            capture_output=True, text=True, timeout=15,
        )
        target = probe.stdout.strip().lower()
        if (probe.returncode != 0 or
                ("windows" not in target and "mingw" not in target)):
            raise ValueError(
                f"Zig cc must target Windows for these host fixtures; got {target!r}."
            ) from gcc_error
        return [str(compiler), "cc"], compiler

    command = [str(compiler)]
    if compiler.stem.lower() == "zig":
        command.append("cc")
    return command, compiler
