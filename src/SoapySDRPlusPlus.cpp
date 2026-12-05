#include "SoapySDRPlusPlus.hpp"
#include <SoapySDR/Registry.hpp>
#include <SoapySDR/Formats.hpp>
#include <iostream>
#include <fstream>
#include <sstream>
#include <cstdlib>
#include <stdexcept>
#include <algorithm>
#include <mutex>
#include <ifaddrs.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>

static std::recursive_mutex g_sdrppServerMutex;

static SoapySDR::RangeList parseRangeListString(const std::string& str) {
    SoapySDR::RangeList list;
    std::stringstream ss(str);
    std::string segment;
    while (std::getline(ss, segment, ',')) {
        size_t colon = segment.find(':');
        if (colon != std::string::npos) {
            try {
                double fMin = std::stod(segment.substr(0, colon));
                double fMax = std::stod(segment.substr(colon + 1));
                if (fMax >= fMin) list.emplace_back(fMin, fMax);
            } catch (...) {}
        }
    }
    return list;
}

static SoapySDR::RangeList parseRangeListAtKeyPos(const std::string& content, size_t afterKeyPos) {
    size_t colonPos = content.find(':', afterKeyPos);
    if (colonPos == std::string::npos) return {};
    size_t outerStart = content.find('[', colonPos);
    if (outerStart == std::string::npos) return {};

    int depth = 0;
    size_t outerEnd = std::string::npos;
    for (size_t i = outerStart; i < content.size(); ++i) {
        if (content[i] == '[') depth++;
        else if (content[i] == ']') {
            depth--;
            if (depth == 0) { outerEnd = i; break; }
        }
    }
    if (outerEnd == std::string::npos) return {};

    SoapySDR::RangeList list;
    size_t pos = outerStart + 1;
    while (pos < outerEnd) {
        size_t innerStart = content.find('[', pos);
        if (innerStart == std::string::npos || innerStart >= outerEnd) break;
        size_t innerEnd = content.find(']', innerStart);
        if (innerEnd == std::string::npos || innerEnd > outerEnd) break;
        std::string pairStr = content.substr(innerStart + 1, innerEnd - innerStart - 1);
        size_t comma = pairStr.find(',');
        if (comma != std::string::npos) {
            try {
                double fMin = std::stod(pairStr.substr(0, comma));
                double fMax = std::stod(pairStr.substr(comma + 1));
                if (fMax >= fMin) list.emplace_back(fMin, fMax);
            } catch (...) {}
        }
        pos = innerEnd + 1;
    }
    return list;
}

static SoapySDR::RangeList loadFreqRangesFromFile(const std::string& filePath, const std::string& targetSDR, const std::string& targetDevice) {
    std::ifstream in(filePath);
    if (!in.is_open()) return {};
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    if (!targetDevice.empty()) {
        size_t q1 = 0;
        while ((q1 = content.find('"', q1)) != std::string::npos) {
            size_t q2 = content.find('"', q1 + 1);
            if (q2 == std::string::npos) break;
            std::string keyName = content.substr(q1 + 1, q2 - q1 - 1);
            size_t nextNonSpace = content.find_first_not_of(" \t\r\n", q2 + 1);
            if (nextNonSpace != std::string::npos && content[nextNonSpace] == ':' && !keyName.empty()) {
                if (targetDevice.find(keyName) != std::string::npos) {
                    auto list = parseRangeListAtKeyPos(content, q2 + 1);
                    if (!list.empty()) return list;
                }
            }
            q1 = q2 + 1;
        }
    }

    if (!targetSDR.empty()) {
        std::string key = "\"" + targetSDR + "\"";
        size_t keyPos = content.find(key);
        if (keyPos != std::string::npos) {
            return parseRangeListAtKeyPos(content, keyPos + key.size());
        }
    }
    return {};
}

static SoapySDR::RangeList lookupTargetFreqRanges(const std::string& targetSDR, const std::string& targetDevice) {
    const char* home = std::getenv("HOME");
    if (home) {
        auto userList = loadFreqRangesFromFile(std::string(home) + "/.config/SoapySDRPlusPlus/freq_ranges.json", targetSDR, targetDevice);
        if (!userList.empty()) return userList;
    }
    auto sysList = loadFreqRangesFromFile("/usr/local/share/SoapySDRPlusPlus/freq_ranges.json", targetSDR, targetDevice);
    if (!sysList.empty()) return sysList;
    return loadFreqRangesFromFile("/usr/share/SoapySDRPlusPlus/freq_ranges.json", targetSDR, targetDevice);
}

SoapySDRPlusPlus::SoapySDRPlusPlus(const SoapySDR::Kwargs &args)
: _ip("127.0.0.1"), _port(5259), _currentSampleRate(1024000.0), _currentFrequency(100000000.0), _currentGain(0.0) {

    std::lock_guard<std::recursive_mutex> lock(g_sdrppServerMutex);
    std::string serverStr = "";
    if (args.count("server") != 0) serverStr = args.at("server");
    else if (args.count("remote") != 0) serverStr = args.at("remote");

    if (!serverStr.empty()) {
        size_t colonPos = serverStr.find(":");
        _ip = (colonPos != std::string::npos) ? serverStr.substr(0, colonPos) : serverStr;
        if (colonPos != std::string::npos) _port = std::stoi(serverStr.substr(colonPos + 1));
    }
    if (args.count("sdr_target") != 0) {
        _targetSDR = args.at("sdr_target");
    }
    if (args.count("device") != 0) {
        _targetDevice = args.at("device");
    }

    std::cout << "[SoapySDRPlusPlus] Connecting to " << _ip << ":" << _port << " (" << _targetSDR << " -> " << _targetDevice << ")" << std::endl;

    if (!_client.connectToServer(_ip, _port)) {
        throw std::runtime_error("SDRPPClient failed to connect to remote server");
    }

    std::vector<std::string> availableSources;
    _client.discoverActiveHardwareSlots(availableSources);

    if (!_targetSDR.empty()) {
        if (!_client.selectDevice(_targetSDR, _targetDevice)) {
            _client.disconnect();
            throw std::runtime_error("Requested SDR source or device '" + _targetDevice + "' not found on remote sdrpp_server");
        }
    } else if (!_targetDevice.empty()) {
        bool found = false;
        for (const auto& src : availableSources) {
            if (_client.selectDevice(src, _targetDevice)) {
                _targetSDR = src;
                found = true;
                break;
            }
        }
        if (!found) {
            _client.disconnect();
            throw std::runtime_error("Requested device '" + _targetDevice + "' not found on remote sdrpp_server");
        }
    }

    auto rates = _client.getHardwareCaps().sampleRates;
    if (!rates.empty()) {
        _currentSampleRate = rates.front();
    }

    for (const auto& item : _client.getHardwareCaps().settings) {
        if (item.isChoice) {
            _settingValues[item.key] = item.defaultChoice;
        } else {
            _settingValues[item.key] = item.defaultBool ? "true" : "false";
        }
    }

    _settingValues["stream_format"] = "Int16";
    if (args.count("stream_format") != 0) {
        writeSetting("stream_format", args.at("stream_format"));
    }


    if (args.count("freq_range") != 0 && !args.at("freq_range").empty()) {
        _customFreqRanges = parseRangeListString(args.at("freq_range"));
    }
    if (_customFreqRanges.empty()) {
        _customFreqRanges = lookupTargetFreqRanges(_targetSDR, _targetDevice);
    }

    _client.disconnect();
}

SoapySDRPlusPlus::~SoapySDRPlusPlus() {
    std::lock_guard<std::recursive_mutex> lock(g_sdrppServerMutex);
    _client.disconnect();
}

std::string SoapySDRPlusPlus::getDriverKey(void) const { return "sdrpp"; }
std::string SoapySDRPlusPlus::getHardwareKey(void) const { return _targetDevice.empty() ? "sdrpp_remote" : _targetDevice; }

size_t SoapySDRPlusPlus::getNumChannels(const int dir) const {
    return (dir == SOAPY_SDR_RX) ? 1 : 0;
}

bool SoapySDRPlusPlus::hasHardwareTime(const std::string &) const { return false; }

std::vector<std::string> SoapySDRPlusPlus::listAntennas(const int direction, const size_t) const {
    return (direction == SOAPY_SDR_RX) ? std::vector<std::string>{"RX"} : std::vector<std::string>{};
}

bool SoapySDRPlusPlus::hasGainMode(const int, const size_t) const {
    for (const auto& item : _client.getHardwareCaps().settings) {
        if (!item.isChoice && item.key.find("agc") != std::string::npos) {
            return true;
        }
    }
    return !_client.getHardwareCaps().agcWidgetName.empty();
}

void SoapySDRPlusPlus::setGainMode(const int, const size_t, const bool automatic) {
    _agcEnabled = automatic;
    const auto& caps = _client.getHardwareCaps();
    bool sent = false;

    for (const auto& item : caps.settings) {
        if (!item.isChoice && item.key.find("agc") != std::string::npos) {
            if (item.key == "tuner_agc" || item.key.find("lna_agc") != std::string::npos || item.key.find("mixer_agc") != std::string::npos) {
                _settingValues[item.key] = automatic ? "true" : "false";
                _client.sendWidgetBool(item.widgetName, automatic);
                sent = true;
            }
        }
    }

    if (!sent && !caps.agcWidgetName.empty()) {
        _client.sendWidgetBool(caps.agcWidgetName, automatic);
    }

    if (!automatic) {
        if (!_stageGains.empty()) {
            for (const auto& kv : _stageGains) {
                _client.setGain(kv.first, kv.second);
            }
        } else {
            _client.setGain("", _currentGain);
        }
    }
}

bool SoapySDRPlusPlus::getGainMode(const int, const size_t) const {
    return _agcEnabled;
}

std::vector<std::string> SoapySDRPlusPlus::listGains(const int, const size_t) const {
    const auto& caps = _client.getHardwareCaps();
    if (!caps.gainOrder.empty()) {
        return caps.gainOrder;
    }
    std::vector<std::string> names;
    for (const auto& kv : caps.gains) {
        names.push_back(kv.first);
    }
    return names;
}

SoapySDR::Range SoapySDRPlusPlus::getGainRange(const int direction, const size_t) const {
    if (direction == SOAPY_SDR_RX) {
        const auto& caps = _client.getHardwareCaps();
        if (!caps.gains.empty()) {
            double totalMin = 0.0;
            double totalMax = 0.0;
            for (const auto& g : caps.gains) {
                totalMin += g.second.first;
                totalMax += g.second.second;
            }
            return SoapySDR::Range(totalMin, totalMax, 1.0);
        }
    }
    return SoapySDR::Range(0.0, 0.0);
}

SoapySDR::Range SoapySDRPlusPlus::getGainRange(const int, const size_t, const std::string &name) const {
    const auto& gains = _client.getHardwareCaps().gains;
    if (gains.count(name)) {
        const auto& p = gains.at(name);
        return SoapySDR::Range(p.first, p.second, 1.0);
    }
    if (!gains.empty()) {
        const auto& p = gains.begin()->second;
        return SoapySDR::Range(p.first, p.second, 1.0);
    }
    return SoapySDR::Range(0.0, 0.0, 1.0);
}

void SoapySDRPlusPlus::setGain(const int, const size_t, const double value) {
    _currentGain = value;
    if (!_agcEnabled) {
        _client.setGain("", value);
    }
}

void SoapySDRPlusPlus::setGain(const int, const size_t, const std::string &name, const double value) {
    _currentGain = value;
    _stageGains[name] = value;
    if (!_agcEnabled) {
        _client.setGain(name, value);
    }
}

double SoapySDRPlusPlus::getGain(const int, const size_t) const {
    return _currentGain;
}

double SoapySDRPlusPlus::getGain(const int, const size_t, const std::string &) const {
    return _currentGain;
}

std::vector<std::string> SoapySDRPlusPlus::listFrequencies(const int direction, const size_t) const {
    if (direction == SOAPY_SDR_RX) {
        return { "RF" };
    }
    return {};
}

SoapySDR::RangeList SoapySDRPlusPlus::getFrequencyRange(const int direction, const size_t) const {
    if (direction == SOAPY_SDR_RX) {
        if (!_customFreqRanges.empty()) {
            return _customFreqRanges;
        }
        auto caps = _client.getHardwareCaps();
        if (caps.gains.empty() && !caps.sampleRates.empty()) {
            double maxRate = *std::max_element(caps.sampleRates.begin(), caps.sampleRates.end());
            if (maxRate <= 384e3) {
                return { SoapySDR::Range(0.0, maxRate / 2.0) };
            }
        }
        return { SoapySDR::Range(0.0, 6e9) };
    }
    return {};
}

SoapySDR::RangeList SoapySDRPlusPlus::getFrequencyRange(const int direction, const size_t channel, const std::string &) const {
    return getFrequencyRange(direction, channel);
}

void SoapySDRPlusPlus::setFrequency(const int, const size_t, const double frequency, const SoapySDR::Kwargs &) {
    _currentFrequency = frequency;
    _client.setFrequency(frequency);
}

void SoapySDRPlusPlus::setFrequency(const int, const size_t, const std::string &, const double frequency, const SoapySDR::Kwargs &) {
    _currentFrequency = frequency;
    _client.setFrequency(frequency);
}

double SoapySDRPlusPlus::getFrequency(const int, const size_t) const {
    return _currentFrequency;
}

double SoapySDRPlusPlus::getFrequency(const int, const size_t, const std::string &) const {
    return _currentFrequency;
}

std::vector<double> SoapySDRPlusPlus::listSampleRates(const int, const size_t) const {
    auto rates = _client.getHardwareCaps().sampleRates;
    if (rates.empty()) {
        rates.push_back((_currentSampleRate > 0.0) ? _currentSampleRate : 2400000.0);
    }
    return rates;
}

void SoapySDRPlusPlus::setSampleRate(const int, const size_t, const double rate) {
    if (rate > 0.0) {
        _currentSampleRate = rate;
        _client.setSampleRate(rate);
    }
}

double SoapySDRPlusPlus::getSampleRate(const int, const size_t) const {
    return (_currentSampleRate > 0.0) ? _currentSampleRate : 2400000.0;
}

SoapySDR::RangeList SoapySDRPlusPlus::getBandwidthRange(const int direction, const size_t) const {
    if (direction == SOAPY_SDR_RX) {
        auto rates = _client.getHardwareCaps().sampleRates;
        if (!rates.empty()) {
            double minR = *std::min_element(rates.begin(), rates.end());
            double maxR = *std::max_element(rates.begin(), rates.end());
            return { SoapySDR::Range(minR, maxR) };
        }
    }
    return {};
}

void SoapySDRPlusPlus::setBandwidth(const int, const size_t, const double) {}

double SoapySDRPlusPlus::getBandwidth(const int, const size_t) const {
    return _currentSampleRate;
}

std::vector<std::string> SoapySDRPlusPlus::getStreamFormats(const int direction, const size_t) const {
    if (direction == SOAPY_SDR_RX) {
        return { SOAPY_SDR_CF32, SOAPY_SDR_CS16 };
    }
    return {};
}

std::string SoapySDRPlusPlus::getNativeStreamFormat(const int, const size_t, double &fullScale) const {
    fullScale = 32768.0;
    return SOAPY_SDR_CS16;
}

size_t SoapySDRPlusPlus::getStreamMTU(SoapySDR::Stream *) const {
    return 5120;
}

SoapySDR::ArgInfoList SoapySDRPlusPlus::getSettingInfo() const {
    SoapySDR::ArgInfoList infoList;
    const auto& caps = _client.getHardwareCaps();
    for (const auto& s : caps.settings) {
        SoapySDR::ArgInfo info;
        info.key = s.key;
        info.name = s.name;
        if (s.isChoice) {
            info.type = SoapySDR::ArgInfo::STRING;
            info.value = s.defaultChoice;
            info.options = s.choices;
        } else {
            info.type = SoapySDR::ArgInfo::BOOL;
            info.value = s.defaultBool ? "true" : "false";
        }
        infoList.push_back(info);
    }

    SoapySDR::ArgInfo fmtInfo;
    fmtInfo.key = "stream_format";
    fmtInfo.name = "Stream Format";
    fmtInfo.description = "Network IQ format between sdrpp_server and client (Int8, Int16, Float32)";
    fmtInfo.type = SoapySDR::ArgInfo::STRING;
    fmtInfo.value = readSetting("stream_format");
    fmtInfo.options = { "Int8", "Int16", "Float32" };
    infoList.push_back(fmtInfo);

    SoapySDR::ArgInfo compInfo;
    compInfo.key = "compression";
    compInfo.name = "Compression";
    compInfo.description = "Enable Zstd lossless IQ stream compression";
    compInfo.type = SoapySDR::ArgInfo::BOOL;
    compInfo.value = readSetting("compression");
    infoList.push_back(compInfo);

    return infoList;
}

void SoapySDRPlusPlus::writeSetting(const std::string &key, const std::string &value) {
    if (key == "stream_format") {
        std::string normVal = (value == "Int8" || value == "Float32") ? value : "Int16";
        _settingValues[key] = normVal;
        if (normVal == "Int8") _client.setSampleType(0);
        else if (normVal == "Float32") _client.setSampleType(2);
        else _client.setSampleType(1);
        return;
    }

    if (key == "compression") {
        bool bVal = (value == "true" || value == "1");
        _settingValues[key] = bVal ? "true" : "false";
        _client.setCompression(bVal);
        return;
    }

    _settingValues[key] = value;

    const auto& caps = _client.getHardwareCaps();
    for (const auto& s : caps.settings) {
        if (s.key == key) {
            if (s.isChoice) {
                for (size_t i = 0; i < s.choices.size(); ++i) {
                    if (s.choices.at(i) == value) {
                        if (!s.choiceWidgets.empty() && i < s.choiceWidgets.size()) {
                            _client.sendWidgetBool(s.choiceWidgets.at(i), true);
                        } else {
                            _client.sendWidgetIntAndRefreshUI(s.widgetName, static_cast<int32_t>(i));
                        }
                        break;
                    }
                }
                if (key == "gain_mode" && !_agcEnabled) {
                    for (const auto& kv : _stageGains) {
                        if (kv.first == "LNA" && _settingValues["lna_agc"] == "true") continue;
                        if (kv.first == "MIXER" && _settingValues["mixer_agc"] == "true") continue;
                        _client.setGain(kv.first, kv.second);
                    }
                }
            } else {
                bool bVal = (value == "true" || value == "1");
                _client.sendWidgetBool(s.widgetName, bVal);
            }
            return;
        }
    }
}

std::string SoapySDRPlusPlus::readSetting(const std::string &key) const {
    if (_settingValues.count(key) != 0) {
        return _settingValues.at(key);
    }

    if (key == "stream_format") {
        int t = _client.getSampleType();
        if (t == 0) return "Int8";
        if (t == 2) return "Float32";
        return "Int16";
    }

    if (key == "compression") {
        return _client.getCompression() ? "true" : "false";
    }

    const auto& caps = _client.getHardwareCaps();
    for (const auto& s : caps.settings) {
        if (s.key == key) {
            return s.isChoice ? s.defaultChoice : (s.defaultBool ? "true" : "false");
        }
    }
    return "";
}

SoapySDR::Stream *SoapySDRPlusPlus::setupStream(const int dir, const std::string &format, const std::vector<size_t> &, const SoapySDR::Kwargs &) {
    if (dir != SOAPY_SDR_RX) throw std::runtime_error("setupStream RX support only");
    if (format != SOAPY_SDR_CF32 && format != SOAPY_SDR_CS16) {
        throw std::runtime_error("Unsupported stream format: " + format);
    }
    _streamFormat = format;
    return reinterpret_cast<SoapySDR::Stream *>(this);
}

void SoapySDRPlusPlus::closeStream(SoapySDR::Stream *) {}

int SoapySDRPlusPlus::activateStream(SoapySDR::Stream *, const int, const long long, const size_t) {
    std::lock_guard<std::recursive_mutex> lock(g_sdrppServerMutex);

    if (!_client.isConnected()) {
        if (!_client.connectToServer(_ip, _port)) {
            return SOAPY_SDR_STREAM_ERROR;
        }
        std::vector<std::string> availableSources;
        _client.discoverActiveHardwareSlots(availableSources);
        if (!_client.selectDevice(_targetSDR, _targetDevice)) {
            _client.disconnect();
            return SOAPY_SDR_STREAM_ERROR;
        }
    }

    _client.setSampleRate(_currentSampleRate);
    _client.setFrequency(_currentFrequency);

    for (const auto& kv : _settingValues) {
        if (kv.first == "stream_format" || kv.first == "compression") continue;
        writeSetting(kv.first, kv.second);
    }

    if (!_agcEnabled) {
        if (!_stageGains.empty()) {
            for (const auto& kv : _stageGains) {
                _client.setGain(kv.first, kv.second);
            }
        } else {
            _client.setGain("", _currentGain);
        }
    }

    if (!_client.startStreaming()) {
        return SOAPY_SDR_STREAM_ERROR;
    }

    return 0;
}

int SoapySDRPlusPlus::deactivateStream(SoapySDR::Stream *, const int, const long long) {
    std::lock_guard<std::recursive_mutex> lock(g_sdrppServerMutex);
    _client.disconnect();
    return 0;
}

int SoapySDRPlusPlus::readStream(SoapySDR::Stream *, void * const *buffs, const size_t numElems, int &flags, long long &, const long timeoutUs) {
    flags = 0;
    if (!buffs || !(*buffs)) return SOAPY_SDR_STREAM_ERROR;
    bool asFloat32 = (_streamFormat == SOAPY_SDR_CF32);
    size_t elemSize = asFloat32 ? (2 * sizeof(float)) : (2 * sizeof(int16_t));
    uint8_t* outPtr = reinterpret_cast<uint8_t*>(*buffs);

    size_t totalRead = 0;
    while (totalRead < numElems) {
        int res = _client.readIQSamples(outPtr + totalRead * elemSize, numElems - totalRead, asFloat32, timeoutUs);
        if (res == -1) {
            if (totalRead > 0) break;
            return SOAPY_SDR_TIMEOUT;
        }
        if (res <= 0) {
            if (totalRead > 0) break;
            return SOAPY_SDR_STREAM_ERROR;
        }
        totalRead += static_cast<size_t>(res);
    }
    return static_cast<int>(totalRead);
}

SoapySDR::Device *makeSDRPP(const SoapySDR::Kwargs &args) {
    return new SoapySDRPlusPlus(args);
}

std::vector<std::string> discoverSDRPPServers(int port) {
    std::vector<std::string> candidateIPs;
    std::vector<std::string> ownLocalIPs = { "127.0.0.1" };

    struct ifaddrs *ifaddr = nullptr;
    if (getifaddrs(&ifaddr) == 0) {
        for (struct ifaddrs *ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
            std::string ifName = ifa->ifa_name;
            if (ifName == "lo") continue;

            if (ifName.find("docker") == 0 || ifName.find("br-") == 0 ||
                ifName.find("veth") == 0 || ifName.find("virbr") == 0) {
                continue;
                }

                uint32_t ip = ntohl(reinterpret_cast<struct sockaddr_in*>(ifa->ifa_addr)->sin_addr.s_addr);
            struct in_addr ownAddr;
            ownAddr.s_addr = htonl(ip);
            ownLocalIPs.push_back(inet_ntoa(ownAddr));

            uint32_t base = ip & 0xFFFFFF00;
            for (uint32_t host = 1; host <= 254; ++host) {
                struct in_addr addr;
                addr.s_addr = htonl(base | host);
                std::string ipStr = inet_ntoa(addr);
                if (std::find(candidateIPs.begin(), candidateIPs.end(), ipStr) == candidateIPs.end()) {
                    candidateIPs.push_back(ipStr);
                }
            }
        }
        freeifaddrs(ifaddr);
    }

    candidateIPs.push_back("127.0.0.1");

    std::vector<int> sockets(candidateIPs.size(), -1);
    std::vector<struct pollfd> pfds;
    std::vector<size_t> pfdToIdx;

    for (size_t i = 0; i < candidateIPs.size(); ++i) {
        int sock = socket(AF_INET, SOCK_STREAM, 0);
        if (sock < 0) continue;
        fcntl(sock, F_SETFL, O_NONBLOCK);
        struct sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        inet_pton(AF_INET, candidateIPs[i].c_str(), &addr.sin_addr);
        int res = connect(sock, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));
        if (res == 0 || (res < 0 && errno == EINPROGRESS)) {
            sockets[i] = sock;
            pfds.push_back({ sock, POLLOUT, 0 });
            pfdToIdx.push_back(i);
        } else {
            close(sock);
        }
    }

    std::vector<std::string> activeServers;
    bool localServerFound = false;

    if (!pfds.empty()) {
        poll(pfds.data(), pfds.size(), 60);
        for (size_t j = 0; j < pfds.size(); ++j) {
            size_t idx = pfdToIdx[j];
            if (pfds[j].revents & POLLOUT) {
                int err = 0;
                socklen_t len = sizeof(err);
                if (getsockopt(sockets[idx], SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0) {
                    const std::string& foundIP = candidateIPs[idx];
                    bool isOwnIP = (std::find(ownLocalIPs.begin(), ownLocalIPs.end(), foundIP) != ownLocalIPs.end());

                    if (isOwnIP) {
                        if (localServerFound) continue;
                        localServerFound = true;
                    }

                    if (std::find(activeServers.begin(), activeServers.end(), foundIP) == activeServers.end()) {
                        activeServers.push_back(foundIP);
                    }
                }
            }
        }
    }

    for (int s : sockets) {
        if (s >= 0) close(s);
    }
    return activeServers;
}

SoapySDR::KwargsList findSDRPP(const SoapySDR::Kwargs &args) {
    SoapySDR::KwargsList results;

    std::lock_guard<std::recursive_mutex> lock(g_sdrppServerMutex);

    if (args.count("remote") != 0 && args.at("remote").empty()) {
        return results;
    }

    int port = 5259;
    std::string requestedTarget = args.count("sdr_target") ? args.at("sdr_target") : "";
    std::string requestedDevice = args.count("device") ? args.at("device") : "";
    std::vector<std::string> targetIPs;

    std::string serverStr = "";
    if (args.count("server") != 0) serverStr = args.at("server");
    else if (args.count("remote") != 0) serverStr = args.at("remote");

    if (!serverStr.empty()) {
        size_t colonPos = serverStr.find(":");
        std::string ip = (colonPos != std::string::npos) ? serverStr.substr(0, colonPos) : serverStr;
        if (colonPos != std::string::npos) port = std::stoi(serverStr.substr(colonPos + 1));
        targetIPs.push_back(ip);
    } else {
        targetIPs = discoverSDRPPServers(port);
    }

    for (const std::string& ip : targetIPs) {
        SDRPPClient masterClient;
        if (!masterClient.connectToServer(ip, port)) continue;

        std::vector<std::string> validDrivers;
        masterClient.discoverActiveHardwareSlots(validDrivers);

        for (int i = 0; i < static_cast<int>(validDrivers.size()); ++i) {
            const std::string& sourceName = validDrivers[i];
            if (!requestedTarget.empty() && requestedTarget != sourceName) continue;

            std::vector<std::string> devices = masterClient.probeSourceDevices(i);
            for (const std::string& devName : devices) {
                if (!requestedDevice.empty() && requestedDevice != devName) continue;

                SoapySDR::Kwargs dev;
                dev["driver"] = "sdrpp";
                dev["server"] = ip + ":" + std::to_string(port);
                dev["sdr_target"] = sourceName;
                dev["device"] = devName;
                dev["serial"] = devName;
                dev["label"] = "SDR++ [" + sourceName + " - " + devName + "] (" + ip + ")";
                results.push_back(dev);
            }
        }
        masterClient.disconnect();
    }
    return results;
}

static SoapySDR::Registry registerSDRPP("sdrpp", &findSDRPP, &makeSDRPP, SOAPY_SDR_ABI_VERSION);

