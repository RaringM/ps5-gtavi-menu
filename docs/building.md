# Building

`make` builds `build/gtavi-menu.elf`. It sends nothing to a console.

## With your own tools

You need Linux with `make`, `git`, Python 3, clang, lld and LLVM of version 21 or newer, and a release of the
[PS5 payload SDK](https://github.com/ps5-payload-dev/sdk).

```sh
make
```

| Option | Meaning |
| --- | --- |
| `PS5_PAYLOAD_SDK=/path` | where the SDK is, if it is not in `/opt/ps5-payload-sdk` |
| `LLVM_CONFIG=/path/to/llvm-config` | which LLVM to use; without it the SDK takes the newest it finds |
| `OUT=folder` | where to build, if not in `build` |

The part that runs inside the game has limited room there. `make` stops if your compiler makes it too large, as clang 20
does.

## In a container

The container brings the exact compiler and SDK of a release. It needs podman or docker, and the network the first time.

```sh
podman build -o build .
docker build -f Containerfile -o build .    # the same with docker
```

## Compare with a release

Build the tag in the container. The result must equal the line in the release's `SHA256SUMS`.

```sh
git checkout v0.1.0
podman build -o build .
sha256sum build/gtavi-menu.elf
```

Your own compiler or SDK gives a working file with other bytes. Built from a Git checkout whose version ends in
`-dev`, the file also holds its short commit hash, which the menu shows.

## Next

[Architecture](ARCHITECTURE.md) explains the code, and [Contributing](../CONTRIBUTING.md) what we ask of a change.
