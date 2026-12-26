# PlatformIO: gibt der Firmware die automatisch gezählte Version mit (siehe version.py).
import os
import sys

Import("env", "projenv")
sys.path.insert(0, os.path.join(env.subst("$PROJECT_DIR"), "tools"))
from version import version  # noqa: E402

number = version()
print("Version", number)
projenv.Append(CPPDEFINES=[("BUILD_VERSION", number)])
