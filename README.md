# SoapySDRPlusPlus

**SoapySDRPlusPlus** is a **SoapySDR** driver module (`driver=sdrpp`) that lets any SoapySDR-compatible client (**Gqrx**, **CubicSDR**, **GNU Radio**, **SDR++**, **SatDump**, etc.) connect to an **SDR++ Server** (`sdrpp -s`) over TCP/IP.

---

## Key Features

* **100% Dynamic Architecture (Zero Hardware Hardcoding):** Automatically parses binary UI frames (`SmGui`) sent by `sdrpp_server` to discover connected SDRs, sample rates, gain/attenuator sliders, gain modes (`Sensitive`, `Linear`, `Free`), AGC switches, Bias-T, Direct Sampling, and more at runtime.
* **Multi-SDR Support:** Tested with **RTL-SDR**, **Airspy Mini** (up to 6 MSps), and **Perseus SDR**, and compatible with all source modules exposed by `sdrpp_server` (AirspyHF+, BladeRF, HackRF, LimeSDR, PlutoSDR, Hermes, etc.).
* **Automatic Network Discovery:** Automatically discovers active `sdrpp_server` instances on the local network (TCP port `5259`) via `SoapySDRUtil --find`, or connects explicitly using `server=IP:PORT`.
* **Consistent Gain & Attenuator Handling:**
  * Dynamically probes multi-mode gain stages in their exact UI order (`SENSITIVITY → LINEARITY → LNA → MIXER → VGA`).
  * Automatically detects attenuator controls (`ATTENUATOR`) and exposes AGC checkboxes only when supported by the active hardware.
  * Standardized **1 dB** integer step across all gain and attenuator sliders.
* **High-Throughput IQ Streaming:** Real-time `CF32` (`float32`) and `CS16` (`int16`) streaming with an internal ring buffer to prevent packet drops.
- **Selectable network IQ format (`stream_format`)**: `Int8`, `Int16`, `Float32`
- **Lossless Zstd IQ stream compression (`compression`)**: reduces network bandwidth by up to 5x over Wi-Fi or WAN links
- **Accurate signal amplitude scaling (`iqScale`)** matching native SDR++ client dBFS levels and waterfall colors


---

## Project Structure

```text
SoapySDRPlusPlus/
├── CMakeLists.txt              # CMake build configuration (SoapySDR module)
├── include/
│   ├── SDRPPClient.hpp         # TCP binary protocol client & dynamic UI parser
│   └── SoapySDRPlusPlus.hpp    # SoapySDR::Device interface implementation
└── src/
    ├── SDRPPClient.cpp         # Connection, slot discovery, widget control & IQ stream
    └── SoapySDRPlusPlus.cpp    # SoapySDR bridge (enumeration, frequency, rates, gains, streams)
```

---


## Dependencies

* **CMake** (>= 3.10) & C++17 compiler (`g++` / `clang++`)
* **libsoapysdr-dev** (`SoapySDR`)
* **libzstd-dev** (`Zstd`)

## Prerequisites

On Debian / Ubuntu / Linux Mint:

```bash
sudo apt update
sudo apt install build-essential cmake libsoapysdr-dev soapysdr-tools libzstd-dev
```

---

## Building and Installing

```bash
mkdir -p build
cd build
cmake ..
make -j\$(nproc)
sudo make install
sudo ldconfig
```

Verify that SoapySDR loads the module:

```bash
SoapySDRUtil --info
```

---

## Starting SDR++ Server (Important Best Practice)

To avoid configuration conflicts between `sdrpp_server` and a local `sdrpp` GUI client, run the server with a dedicated root directory (`-r`):

```bash
mkdir -p ~/.config/sdrpp_server
sdrpp -s -r ~/.config/sdrpp_server

```
Optional network flags (`-a` for bind address, `-p` for TCP port):

```bash
sdrpp -s -r ~/.config/sdrpp_server -a 0.0.0.0 -p 5259

```

*(By default, the server listens on `0.0.0.0:5259`.)*

---

## Usage

### 1. Discovering Remote Devices

```bash
# Automatic discovery on the local network (or localhost)
SoapySDRUtil --find

# Targeted discovery on a specific server IP
SoapySDRUtil --find="driver=sdrpp,server=192.168.1.1:5259"

# Inspect dynamically discovered capabilities
SoapySDRUtil --probe="driver=sdrpp,server=192.168.1.1:5259"
```

### Device arguments (`SoapySDR::Kwargs`)

| Argument | Description | Example |
| :--- | :--- | :--- |
| `driver` | Driver identifier | `driver=sdrpp` |
| `server` | Remote server IPv4 or DNS hostname and port *(auto-discovered on LAN if omitted)* | `server=192.168.1.1:5259` or `server=my-sdr.ddns.net:5259` |
| `sdr_target` | Target SDR source module name on the server *(optional)* | `sdr_target=HackRF` |
| `device` | Specific hardware device name or serial *(optional)* | `device=977c64de31365013` |
| `stream_format` | Network IQ format: `Int8`, `Int16`, or `Float32` *(default: `Int16`)* | `stream_format=Int8` |
| `compression` | Enable Zstd lossless IQ stream compression: `true` or `false` *(default: `false`)* | `compression=true` |
| `freq_range` | Override reported RX frequency range(s) in Hz (`min:max`, comma-separated) | `freq_range=1e6:6e9` |

### Customizing frequency ranges (`freq_ranges.json`)

By default, `SoapySDRPlusPlus` installs `/usr/local/share/SoapySDRPlusPlus/freq_ranges.json`. You can override or add SDR models without recompiling by creating `~/.config/SoapySDRPlusPlus/freq_ranges.json`:

```json
{
    "Airspy HF+": [[9000, 31000000], [60000000, 260000000]],
    "Blog V4": [[500000, 1766000000]],
    "HackRF": [[1000000, 6000000000]]
}
```

### 2. Using with Gqrx / CubicSDR / SDR++ / GNU Radio

* **Gqrx:** *Configure I/O devices* → select `SDR++ [<Hardware> - <Serial>] (<IP>)` or enter `soapy=0,driver=sdrpp,server=192.168.1.1:5259`.
* **SDR++ (client):** Source → **SoapySDR** → select `SDR++ [...]`.
* **GNU Radio:** Add a *Soapy Source* block with device arguments `driver=sdrpp,server=192.168.1.1:5259`.

---

## Acknowledgments
- **[Alexandre Rouma (Ryzerth)](https://github.com)** — Author of **SDR++** and `sdrpp_server`
- **[Pothosware](https://github.com)** — Creators and maintainers of the **SoapySDR** framework

## License

Open-source software (MIT / GPLv3 — see repository license file).
