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

## Prerequisites

On Debian / Ubuntu / Linux Mint:

```bash
sudo apt update
sudo apt install build-essential cmake libsoapysdr-dev soapysdr-tools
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

If you run **SDR++** both as a **server** and as a **GUI client** on the same machine, start the server with its own dedicated configuration directory (`-r`) so its native USB source modules do not collide with `soapy_source` on startup:

```bash
sdrpp -r ~/.config/sdrpp-server -s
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
- `driver=sdrpp`
- `server=192.168.1.1:5259` *(optional — auto-discovered on LAN if omitted)*
- `sdr_target=HackRF` *(optional — e.g. `HackRF`, `Airspy`, `RTL-SDR`, `SDRplay`)*
- `stream_format=Int16` *(optional — `Int8`, `Int16`, or `Float32`)*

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
