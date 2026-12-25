# Cross-compile toolchain

Not vendored. Clone it separately:

    git clone https://github.com/shauninman/union-miyoomini-toolchain
    cd union-miyoomini-toolchain
    make shell

`make shell` builds the image and drops into a container shell with
`CROSS_COMPILE`, `PATH`, `PREFIX` and `UNION_PLATFORM` set. The cross-compiler is
GCC 8.3 (GNU Toolchain for A-profile 8.3-2019.03), downloaded as a prebuilt blob
from a GitHub release rather than built in the image.

## Non-interactive use

`make shell` uses `docker run -it` and needs a TTY. To build without one, build
the image once and then run commands directly, mounting this repo into the
container's workspace:

    cd union-miyoomini-toolchain && make .build

    docker run --rm \
      -v /path/to/notice:/root/workspace/notice \
      -w /root/workspace/notice \
      miyoomini-toolchain \
      /bin/bash -lc 'make -f Makefile.miyoo'

`-lc` matters: the environment is exported from `.bashrc`, so a non-login,
non-interactive shell will not have `CROSS_COMPILE` set.

## Patches applied

None so far. The upstream HEAD commit ("update base for eol") already bases the
image on `debian/eol:buster-slim`, which resolves the archived-repository problem
that older forks needed patches for.
