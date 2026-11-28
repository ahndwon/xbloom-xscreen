"""Decode the committed public CA bundle before PlatformIO embeds it."""
import base64
from pathlib import Path

Import("env")  # provided by PlatformIO
data = Path(env.subst("$PROJECT_DIR")) / "data"
source = data / "x509_crt_bundle.b64"
target = data / "x509_crt_bundle.bin"
bundle = base64.b64decode(b"".join(source.read_bytes().split()), validate=True)
if not target.exists() or target.read_bytes() != bundle:
    target.write_bytes(bundle)
