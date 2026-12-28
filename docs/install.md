# Install and build

The driver needs a model server as well: see [Choose and run a model](models.md).

## Packages

When released, packages for Debian, Ubuntu and Raspberry Pi OS (64 and 32 bit), macOS and Windows are on the [releases page](https://github.com/grodansparadis/vscpl2drv-llm/releases), and the Debian packages also in the signed VSCP apt repository [apt.vscp.org](https://apt.vscp.org) as `vscpl2drv-llm`:

```bash
curl -fsSL https://apt.vscp.org/vscp-archive-keyring.gpg \
  | sudo tee /usr/share/keyrings/vscp-archive-keyring.gpg >/dev/null
. /etc/os-release
echo "deb [signed-by=/usr/share/keyrings/vscp-archive-keyring.gpg] https://apt.vscp.org/ $VERSION_CODENAME main" \
  | sudo tee /etc/apt/sources.list.d/vscp.list
sudo apt update
sudo apt install vscpl2drv-llm
```

A package installs

| File | What |
| --- | --- |
| `/var/lib/vscp/drivers/level2/libvscpl2drv-llm.so` | The driver |
| `/usr/bin/vscpl2drv-llm-try` | The driver with made-up events, to try it and a model ([Examples](examples.md#try-it-without-a-daemon)) |
| `/usr/share/vscpl2drv-llm/vscpl2drv-llm.json` | A sample configuration with every setting |
| `/usr/share/vscpl2drv-llm/examples/` | The [examples](examples.md) |
| `/usr/share/vscpl2drv-llm/tools/eval.py` | Measures how well a model works with your configuration ([Choose and run a model](models.md#measure-it)) |

## Build

The driver needs a C++17 compiler, CMake 3.16 or later, and the development files of **libcurl**, **OpenSSL** and **expat**. CMake downloads the VSCP sources, the header-only libraries (nlohmann/json, spdlog) and Mongoose (the HTTP server of the chat page and the API).

### Linux and Raspberry Pi

```bash
sudo apt install build-essential cmake pkg-config libcurl4-openssl-dev libssl-dev libexpat1-dev
git clone https://github.com/grodansparadis/vscpl2drv-llm.git
cd vscpl2drv-llm
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DVSCPL2DRV_LLM_BUILD_TESTS=ON
cmake --build build -j4
(cd build && ctest --output-on-failure)
sudo cmake --install build
```

### macOS

```bash
brew install cmake curl openssl@3 expat
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix curl);$(brew --prefix openssl@3);$(brew --prefix expat)"
cmake --build build -j4
```

### Windows

With [vcpkg](https://vcpkg.io):

```bat
vcpkg install curl openssl expat pthreads --triplet x64-windows
cmake -S . -B build -A x64 -DCMAKE_TOOLCHAIN_FILE=C:\vcpkg\scripts\buildsystems\vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build --config Release
```

The driver is `build\Release\libvscpl2drv-llm.dll`. `cmake --install` puts the DLLs it needs next to it.

## Build options

| Option | Default | What |
| --- | --- | --- |
| `VSCPL2DRV_LLM_BUILD_TESTS` | OFF | Build the tests (`ctest`). They use a mock model server, no model and no network |
| `VSCPL2DRV_LLM_BUILD_TRY` | ON | Build `vscpl2drv-llm-try` |
| `FETCHCONTENT_SOURCE_DIR_VSCP_SOURCES` | | A local vscp checkout instead of the pinned download |

The chat page is `resources/web/index.html`, built into the driver: there is nothing more to install for it.
