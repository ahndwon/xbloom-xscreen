"""PlatformIO pre-script (XS-12): the firmware version as XB_FW_VERSION.

Order: env var XB_VERSION (CI: the tag, e.g. v1.2.3 -> 1.2.3), then
`git describe --tags --always --dirty`, else "dev" (a source tarball without git builds fine).
Unit-tested by tools/test_fw_version.py; never needs network or credentials.
"""
import os
import re
import subprocess

MAX_LEN = 31


def normalize(raw):
    """'refs/tags/v1.2.3' / 'v1.2.3' -> '1.2.3'; unsafe characters dropped; '' -> ''."""
    v = (raw or "").strip()
    if v.startswith("refs/tags/"):
        v = v[len("refs/tags/"):]
    if v[:1] in ("v", "V") and v[1:2].isdigit():
        v = v[1:]
    v = re.sub(r"[^0-9A-Za-z.+_-]", "", v)
    return v[:MAX_LEN]


def from_git(cwd):
    if not os.path.exists(os.path.join(cwd, ".git")):
        return ""
    try:
        out = subprocess.run(["git", "describe", "--tags", "--always", "--dirty"], cwd=cwd, capture_output=True,
                             text=True, timeout=10)
    except (OSError, subprocess.SubprocessError):
        return ""
    return out.stdout.strip() if out.returncode == 0 else ""


def fw_version(environ=None, cwd=None):
    environ = os.environ if environ is None else environ
    v = normalize(environ.get("XB_VERSION", ""))
    if not v:
        v = normalize(from_git(cwd or os.getcwd()))
    return v or "dev"


try:
    Import("env")  # noqa: F821 - provided by PlatformIO / SCons
except NameError:
    env = None

if env is not None:
    version = fw_version(cwd=env.subst("$PROJECT_DIR"))
    env.Append(CPPDEFINES=[("XB_FW_VERSION", env.StringifyMacro(version))])
    print("fw_version: XB_FW_VERSION=%s" % version)
