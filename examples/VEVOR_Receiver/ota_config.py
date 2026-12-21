Import("env")

import re
from pathlib import Path

secrets_file = Path(env.subst("$PROJECT_DIR")) / "include" / "secrets.h"

if not secrets_file.exists():
    raise RuntimeError("Missing include/secrets.h")

content = secrets_file.read_text(encoding="utf-8-sig")

def get_secret(name):
    pattern = rf'^\s*#define\s+{name}\s+"([^"]+)"'
    match = re.search(pattern, content, re.MULTILINE)

    if not match:
        raise RuntimeError(f"Missing {name} in secrets.h")

    return match.group(1)

ota_host = get_secret("OTA_HOST")
ota_password = get_secret("OTA_PASSWORD")

env.Replace(UPLOAD_PORT=ota_host)

env.Append(
    UPLOAD_FLAGS=["--auth=" + ota_password]
)

print(f"[OTA] Target: {ota_host}")
print("[OTA] Authentication configured")