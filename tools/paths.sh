# Where the build and test scripts find things (sourced from the project folder). Each can be set in the
# environment; otherwise a file or link in work/ (not in git) is used.
GAMEDATA=${GAMEDATA:-$PWD/work/gamedata}                      # the folder holding minigolf_installer.exe or its files
SF3500_TC=${SF3500_TC:-$PWD/work/toolchain}                   # the cross toolchain's host folder
SYSROOT=${SYSROOT:-$SF3500_TC/mipsel-buildroot-linux-gnu/sysroot}
if [ -z "${QEMU:-}" ]; then
  if [ -x "$PWD/work/qemu-mipsel-static" ]; then QEMU=$PWD/work/qemu-mipsel-static
  else QEMU=$(command -v qemu-mipsel-static || echo qemu-mipsel-static); fi
fi
if [ -z "${PYTHON:-}" ]; then
  if [ -x "$PWD/work/venv/bin/python" ]; then PYTHON=$PWD/work/venv/bin/python; else PYTHON=python3; fi
fi
