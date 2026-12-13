#include "SDRPPClient.hpp"
#include <iostream>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <cctype>
#include <csignal>
#include <algorithm>
#include <sstream>
#include <locale>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <errno.h>
#include <zstd.h>

SDRPPClient::~SDRPPClient() {
    if (_zstdDctx) { ZSTD_freeDCtx(_zstdDctx); _zstdDctx = nullptr; }
    disconnect();
}

bool SDRPPClient::recvAll(int sock, void* buffer, size_t length, int flags) {
    char* ptr = static_cast<char*>(buffer);
    size_t totalReceived = 0;
    while (totalReceived < length) {
        ssize_t res = recv(sock, ptr + totalReceived, length - totalReceived, flags);
        if (res < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                usleep(1000);
                continue;
            }
            return false;
        }
        if (res == 0) return false;
        totalReceived += static_cast<size_t>(res);
    }
    return true;
}

bool SDRPPClient::connectToServer(const std::string& ip, int port) {
    signal(SIGPIPE, SIG_IGN);
    disconnect();
    _controlSocket = socket(AF_INET, SOCK_STREAM, 0);
    if (_controlSocket < 0) return false;

    int flag = 1;
    setsockopt(_controlSocket, IPPROTO_TCP, TCP_NODELAY, (char *)&flag, sizeof(int));

    int rcvBufSize = 2 * 1024 * 1024;
    setsockopt(_controlSocket, SOL_SOCKET, SO_RCVBUF, (char *)&rcvBufSize, sizeof(int));

    struct timeval tv { 2, 0 };
    setsockopt(_controlSocket, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(_controlSocket, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));

    struct addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    std::string portStr = std::to_string(port);
    if (getaddrinfo(ip.c_str(), portStr.c_str(), &hints, &res) != 0 || !res) {
        close(_controlSocket);
        _controlSocket = -1;
        return false;
    }

    bool connected = false;
    for (struct addrinfo* rp = res; rp != nullptr; rp = rp->ai_next) {
        if (connect(_controlSocket, rp->ai_addr, rp->ai_addrlen) == 0) {
            connected = true;
            break;
        }
    }
    freeaddrinfo(res);

    if (!connected) {
        close(_controlSocket);
        _controlSocket = -1;
        return false;
    }

    _dataSocket = _controlSocket;

    uint32_t opcode = 0;
    uint32_t totalLen = 8 + 4 + 2;
    uint32_t cmdId = 0x00;
    uint16_t dummy = 0x0000;

    std::vector<uint8_t> initPkt(totalLen, 0);
    std::memcpy(initPkt.data() + 0, &opcode, 4);
    std::memcpy(initPkt.data() + 4, &totalLen, 4);
    std::memcpy(initPkt.data() + 8, &cmdId, 4);
    std::memcpy(initPkt.data() + 12, &dummy, 2);

    if (send(_controlSocket, initPkt.data(), initPkt.size(), 0) != static_cast<ssize_t>(initPkt.size())) {
        disconnect();
        return false;
    }

    uint32_t respOpcode = 0, respLen = 0;
    if (!recvAll(_controlSocket, &respOpcode, 4, 0) || !recvAll(_controlSocket, &respLen, 4, 0)) {
        disconnect();
        return false;
    }
    if (respLen > 8) {
        std::vector<uint8_t> discard(respLen - 8);
        recvAll(_controlSocket, discard.data(), discard.size(), 0);
    }

    return true;
}

void SDRPPClient::disconnect() {
    stopStreaming();
    if (_controlSocket >= 0) {
        shutdown(_controlSocket, SHUT_RDWR);
        close(_controlSocket);
        _controlSocket = -1;
        _dataSocket = -1;
    }
}

bool SDRPPClient::sendWidgetBool(const std::string& widgetName, bool val) {
    std::lock_guard<std::mutex> lock(_cmdMutex);
    if (_controlSocket < 0 || widgetName.empty()) return false;
    uint32_t opcode = 0;
    uint32_t cmdId = 1;
    uint8_t widgetTag = 0x01;
    uint8_t strTag = 0x04;
    uint16_t nameLen = static_cast<uint16_t>(widgetName.size());
    uint8_t boolTag = 0x01;
    uint8_t bVal = val ? 1 : 0;
    uint32_t totalPacketLen = 8 + 4 + 1 + 1 + 2 + nameLen + 1 + 1;

    std::vector<uint8_t> pkt(totalPacketLen, 0);
    size_t off = 0;
    std::memcpy(pkt.data() + off, &opcode, 4);                  off += 4;
    std::memcpy(pkt.data() + off, &totalPacketLen, 4);          off += 4;
    std::memcpy(pkt.data() + off, &cmdId, 4);                   off += 4;
    pkt[off++] = widgetTag;
    pkt[off++] = strTag;
    std::memcpy(pkt.data() + off, &nameLen, 2);                 off += 2;
    std::memcpy(pkt.data() + off, widgetName.c_str(), nameLen); off += nameLen;
    pkt[off++] = boolTag;
    pkt[off++] = bVal;

    bool ok = (send(_controlSocket, pkt.data(), pkt.size(), 0) == static_cast<ssize_t>(pkt.size()));
    if (ok) usleep(20000);
    return ok;
}

bool SDRPPClient::sendWidgetInt(const std::string& widgetName, int32_t val) {
    std::lock_guard<std::mutex> lock(_cmdMutex);
    if (_controlSocket < 0 || widgetName.empty()) return false;
    uint32_t opcode = 0;
    uint32_t cmdId = 1;
    uint8_t widgetTag = 0x01;
    uint8_t strTag = 0x04;
    uint16_t nameLen = static_cast<uint16_t>(widgetName.size());
    uint8_t intTag = 0x02;
    uint32_t totalPacketLen = 8 + 4 + 1 + 1 + 2 + nameLen + 1 + 4;

    std::vector<uint8_t> pkt(totalPacketLen, 0);
    size_t off = 0;
    std::memcpy(pkt.data() + off, &opcode, 4);                  off += 4;
    std::memcpy(pkt.data() + off, &totalPacketLen, 4);          off += 4;
    std::memcpy(pkt.data() + off, &cmdId, 4);                   off += 4;
    pkt[off++] = widgetTag;
    pkt[off++] = strTag;
    std::memcpy(pkt.data() + off, &nameLen, 2);                 off += 2;
    std::memcpy(pkt.data() + off, widgetName.c_str(), nameLen); off += nameLen;
    pkt[off++] = intTag;
    std::memcpy(pkt.data() + off, &val, 4);

    bool ok = (send(_controlSocket, pkt.data(), pkt.size(), 0) == static_cast<ssize_t>(pkt.size()));
    if (ok) usleep(20000);
    return ok;
}

bool SDRPPClient::sendWidgetFloat(const std::string& widgetName, float val) {
    std::lock_guard<std::mutex> lock(_cmdMutex);
    if (_controlSocket < 0 || widgetName.empty()) return false;
    uint32_t opcode = 0;
    uint32_t cmdId = 1;
    uint8_t widgetTag = 0x01;
    uint8_t strTag = 0x04;
    uint16_t nameLen = static_cast<uint16_t>(widgetName.size());
    uint8_t floatTag = 0x03;
    uint32_t totalPacketLen = 8 + 4 + 1 + 1 + 2 + nameLen + 1 + 4;

    std::vector<uint8_t> pkt(totalPacketLen, 0);
    size_t off = 0;
    std::memcpy(pkt.data() + off, &opcode, 4);                  off += 4;
    std::memcpy(pkt.data() + off, &totalPacketLen, 4);          off += 4;
    std::memcpy(pkt.data() + off, &cmdId, 4);                   off += 4;
    pkt[off++] = widgetTag;
    pkt[off++] = strTag;
    std::memcpy(pkt.data() + off, &nameLen, 2);                 off += 2;
    std::memcpy(pkt.data() + off, widgetName.c_str(), nameLen); off += nameLen;
    pkt[off++] = floatTag;
    std::memcpy(pkt.data() + off, &val, 4);

    bool ok = (send(_controlSocket, pkt.data(), pkt.size(), 0) == static_cast<ssize_t>(pkt.size()));
    if (ok) usleep(20000);
    return ok;
}

bool SDRPPClient::sendWidgetIntAndRefreshUI(const std::string& widgetName, int32_t val) {
    if (!sendWidgetInt(widgetName, val)) return false;
    if (_isStreaming) return true;

    struct timeval shortTv { 0, 150000 };
    setsockopt(_controlSocket, SOL_SOCKET, SO_RCVTIMEO, (const char*)&shortTv, sizeof(shortTv));

    for (int attempt = 0; attempt < 3; ++attempt) {
        uint32_t op = 0, len = 0;
        if (!recvAll(_controlSocket, &op, 4, 0) || !recvAll(_controlSocket, &len, 4, 0)) break;
        if (len < 8 || len > 500000) break;
        size_t bodyLen = len - 8;
        std::vector<uint8_t> body(bodyLen, 0);
        if (bodyLen > 0 && !recvAll(_controlSocket, body.data(), bodyLen, 0)) break;
        if (op == 1) {
            parseDynamicCapabilities(body);
            break;
        }
    }
    return true;
}

std::vector<uint8_t> SDRPPClient::sendSourceSelectionAndGetUI(int slotIndex) {
    std::vector<uint8_t> emptyUI;
    if (_controlSocket < 0) return emptyUI;

    std::vector<char> drainBuf(4096);
    while (recv(_controlSocket, drainBuf.data(), drainBuf.size(), MSG_DONTWAIT) > 0) {}

    if (!sendWidgetInt("##sdrpp_server_src_sel", static_cast<int32_t>(slotIndex))) return emptyUI;

    struct timeval tv { 1, 0 };
    setsockopt(_controlSocket, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));

    while (true) {
        uint32_t respOpcode = 0, respTotalLen = 0;
        if (!recvAll(_controlSocket, &respOpcode, 4, 0)) return emptyUI;
        if (!recvAll(_controlSocket, &respTotalLen, 4, 0)) return emptyUI;
        if (respTotalLen < 8 || respTotalLen > 500000) return emptyUI;

        size_t bodyLen = respTotalLen - 8;
        std::vector<uint8_t> body(bodyLen, 0);
        if (bodyLen > 0) {
            if (!recvAll(_controlSocket, body.data(), bodyLen, 0)) return emptyUI;
        }
        if (respOpcode == 1) {
            return body;
        }
    }
}

std::vector<std::string> SDRPPClient::probeSourceDevices(int32_t sourceIndex) {
    std::vector<std::string> devices;
    std::vector<uint8_t> uiBuffer = sendSourceSelectionAndGetUI(sourceIndex);
    if (uiBuffer.empty()) return devices;

    std::string payloadStr(reinterpret_cast<const char*>(uiBuffer.data()), uiBuffer.size());
    size_t devPos = payloadStr.find("_dev_sel_");
    if (devPos == std::string::npos) return devices;

    size_t endName = payloadStr.find("Source", devPos);
    if (endName == std::string::npos || endName - devPos > 50) return devices;

    size_t ptr = endName + 6;
    if (ptr + 5 <= uiBuffer.size() && uiBuffer.at(ptr) == 0x02) ptr += 5;
    while (ptr + 3 < uiBuffer.size() && uiBuffer.at(ptr) != 0x04) ptr++;
    if (ptr + 3 >= uiBuffer.size() || uiBuffer.at(ptr) != 0x04) return devices;

    uint16_t listByteLen = 0;
    std::memcpy(&listByteLen, uiBuffer.data() + ptr + 1, 2);
    ptr += 3;

    if (listByteLen == 0 || ptr + listByteLen > uiBuffer.size()) return devices;

    size_t listEnd = ptr + listByteLen;
    std::string currentDev = "";
    while (ptr < listEnd) {
        char c = static_cast<char>(uiBuffer.at(ptr));
        if (c == '\0') {
            if (!currentDev.empty()) {
                size_t hashPos = currentDev.find("##");
                if (hashPos != std::string::npos) {
                    currentDev = currentDev.substr(0, hashPos);
                }
                devices.push_back(currentDev);
                currentDev.clear();
            }
        } else {
            currentDev += c;
        }
        ptr++;
    }
    return devices;
}

int SDRPPClient::discoverActiveHardwareSlots(std::vector<std::string>& outActiveSources) {
    outActiveSources.clear();
    _sourceNameToIndex.clear();
    if (_controlSocket < 0) return -1;

    std::vector<uint8_t> baseUI = sendSourceSelectionAndGetUI(0);
    if (baseUI.empty()) return -1;

    std::string payloadStr(reinterpret_cast<const char*>(baseUI.data()), baseUI.size());
    const std::string target = "##sdrpp_server_src_sel";
    size_t pos = payloadStr.find(target);
    if (pos == std::string::npos) return -1;

    size_t ptr = pos + target.size();
    if (ptr + 5 <= baseUI.size() && baseUI.at(ptr) == 0x02) ptr += 5;
    while (ptr + 3 < baseUI.size() && baseUI.at(ptr) != 0x04) ptr++;
    if (ptr + 3 >= baseUI.size() || baseUI.at(ptr) != 0x04) return -1;

    uint16_t listByteLen = 0;
    std::memcpy(&listByteLen, baseUI.data() + ptr + 1, 2);
    ptr += 3;

    if (listByteLen == 0 || ptr + listByteLen > baseUI.size()) return -1;

    size_t listEnd = ptr + listByteLen;
    std::string currentName = "";
    while (ptr < listEnd) {
        char c = static_cast<char>(baseUI.at(ptr));
        if (c == '\0') {
            if (!currentName.empty()) {
                int idx = static_cast<int>(outActiveSources.size());
                _sourceNameToIndex[currentName] = idx;
                outActiveSources.push_back(currentName);
                currentName.clear();
            }
        } else {
            currentName += c;
        }
        ptr++;
    }

    return static_cast<int>(outActiveSources.size());
}

void SDRPPClient::parseDynamicCapabilities(const std::vector<uint8_t>& uiBuffer) {
    SDRHardwareCaps prevCaps = _currentCaps;
    _currentCaps = SDRHardwareCaps{};
    if (uiBuffer.empty()) {
        _currentCaps = prevCaps;
        return;
    }
    _currentCaps.gains = prevCaps.gains;
    _currentCaps.gainWidgets = prevCaps.gainWidgets;
    _currentCaps.gainIsFloat = prevCaps.gainIsFloat;
    _currentCaps.gainOrder = prevCaps.gainOrder;

    std::string payloadStr(reinterpret_cast<const char*>(uiBuffer.data()), uiBuffer.size());

    size_t srPos = payloadStr.find("##_");
    while (srPos != std::string::npos) {
        size_t endName = payloadStr.find("Source", srPos);
        if (endName != std::string::npos && endName - srPos < 60) {
            std::string fullWidget = payloadStr.substr(srPos, (endName + 6) - srPos);
            if (fullWidget.find("_dev_sel_") != std::string::npos) {
                _currentCaps.devWidgetName = fullWidget;
            } else if (fullWidget.find("_sr_sel_") != std::string::npos) {
                _currentCaps.srWidgetName = fullWidget;
                size_t ptr = endName + 6;
                if (ptr + 5 <= uiBuffer.size() && uiBuffer.at(ptr) == 0x02) ptr += 5;
                while (ptr + 3 < uiBuffer.size() && uiBuffer.at(ptr) != 0x04) ptr++;
                if (ptr + 3 < uiBuffer.size() && uiBuffer.at(ptr) == 0x04) {
                    uint16_t listByteLen = 0;
                    std::memcpy(&listByteLen, uiBuffer.data() + ptr + 1, 2);
                    ptr += 3;
                    if (listByteLen > 0 && ptr + listByteLen <= uiBuffer.size()) {
                        size_t listEnd = ptr + listByteLen;
                        std::string item = "";
                        while (ptr < listEnd) {
                            char c = static_cast<char>(uiBuffer.at(ptr));
                            if (c == '\0') {
                                if (!item.empty()) {
                                    std::string lower = item;
                                    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
                                    double mult = 1.0;
                                    if (lower.find("ghz") != std::string::npos) mult = 1e9;
                                    else if (lower.find("mhz") != std::string::npos) mult = 1e6;
                                    else if (lower.find("khz") != std::string::npos) mult = 1e3;

                                    std::istringstream iss(lower);
                                    iss.imbue(std::locale::classic());
                                    double num = 0.0;
                                    if ((iss >> num) && num > 0.0) {
                                        _currentCaps.sampleRates.push_back(num * mult);
                                    }
                                    item.clear();
                                }
                            } else {
                                item += c;
                            }
                            ptr++;
                        }
                    }
                }
            }
        }
        srPos = payloadStr.find("##_", srPos + 3);
    }

    size_t pos = payloadStr.find("##_");
    while (pos != std::string::npos) {
        size_t endName = payloadStr.find("Source", pos);
        if (endName != std::string::npos && endName - pos < 60) {
            std::string fullWidget = payloadStr.substr(pos, (endName + 6) - pos);
            std::string lowerW = fullWidget;
            std::transform(lowerW.begin(), lowerW.end(), lowerW.begin(), ::tolower);

            if (lowerW.find("_agc_") != std::string::npos) {
                _currentCaps.agcWidgetName = fullWidget;
            }

            bool isGainSlider = (lowerW.find("gain") != std::string::npos ||
            lowerW.find("_att") != std::string::npos ||
            lowerW.find("_lin_") != std::string::npos ||
            lowerW.find("_lna_") != std::string::npos ||
            lowerW.find("_mix_") != std::string::npos ||
            lowerW.find("_vga_") != std::string::npos) &&
            (lowerW.find("_gm_") == std::string::npos) &&
            (lowerW.find("columns") == std::string::npos);

            if (isGainSlider) {
                size_t ptr = endName + 6;
                if (ptr + 15 <= uiBuffer.size() && uiBuffer.at(ptr) == 0x02 && uiBuffer.at(ptr + 5) == 0x02 && uiBuffer.at(ptr + 10) == 0x02) {
                    int32_t minVal = 0, maxVal = 0;
                    std::memcpy(&minVal, uiBuffer.data() + ptr + 6, 4);
                    std::memcpy(&maxVal, uiBuffer.data() + ptr + 11, 4);

                    std::string gainLabel = "TUNER";
                    if (lowerW.find("sens") != std::string::npos) gainLabel = "SENSITIVITY";
                    else if (lowerW.find("lin") != std::string::npos) gainLabel = "LINEARITY";
                    else if (lowerW.find("_att") != std::string::npos) gainLabel = "ATTENUATOR";
                    else if (lowerW.find("_lna_") != std::string::npos) gainLabel = "LNA";
                    else if (lowerW.find("_mix_") != std::string::npos) gainLabel = "MIXER";
                    else if (lowerW.find("_vga_") != std::string::npos) gainLabel = "VGA";

                    _currentCaps.gains[gainLabel] = { static_cast<double>(minVal), static_cast<double>(maxVal) };
                    _currentCaps.gainWidgets[gainLabel] = fullWidget;
                    _currentCaps.gainIsFloat[gainLabel] = false;
                    if (std::find(_currentCaps.gainOrder.begin(), _currentCaps.gainOrder.end(), gainLabel) == _currentCaps.gainOrder.end()) {
                        _currentCaps.gainOrder.push_back(gainLabel);
                    }
                }
                else if (ptr + 15 <= uiBuffer.size() && uiBuffer.at(ptr) == 0x03 && uiBuffer.at(ptr + 5) == 0x03 && uiBuffer.at(ptr + 10) == 0x03) {
                    float minVal = 0.0f, maxVal = 0.0f;
                    std::memcpy(&minVal, uiBuffer.data() + ptr + 6, 4);
                    std::memcpy(&maxVal, uiBuffer.data() + ptr + 11, 4);

                    std::string gainLabel = "TUNER";
                    if (lowerW.find("_att") != std::string::npos) gainLabel = "ATTENUATOR";
                    else if (lowerW.find("_lna_") != std::string::npos) gainLabel = "LNA";
                    else if (lowerW.find("_mix_") != std::string::npos) gainLabel = "MIXER";
                    else if (lowerW.find("_vga_") != std::string::npos) gainLabel = "VGA";

                    _currentCaps.gains[gainLabel] = { static_cast<double>(minVal), static_cast<double>(maxVal) };
                    _currentCaps.gainWidgets[gainLabel] = fullWidget;
                    _currentCaps.gainIsFloat[gainLabel] = true;
                    if (std::find(_currentCaps.gainOrder.begin(), _currentCaps.gainOrder.end(), gainLabel) == _currentCaps.gainOrder.end()) {
                        _currentCaps.gainOrder.push_back(gainLabel);
                    }
                }
            }
        }
        pos = payloadStr.find("##_", pos + 3);
    }

    std::map<std::string, SDRSettingItem> radioGroups;

    for (size_t i = 0; i + 5 < uiBuffer.size(); ++i) {
        if (uiBuffer.at(i) == 0x04) {
            uint16_t strLen = 0;
            std::memcpy(&strLen, uiBuffer.data() + i + 1, 2);
            size_t strStart = i + 3;
            if (strLen > 8 && strLen < 80 && strStart + strLen + 2 <= uiBuffer.size()) {
                if (uiBuffer.at(strStart + strLen) == 0x01 && uiBuffer.at(strStart + strLen + 1) <= 1) {
                    std::string fullStr(reinterpret_cast<const char*>(uiBuffer.data() + strStart), strLen);
                    size_t hashPos = fullStr.find("##_");
                    if (hashPos != std::string::npos && hashPos > 0 && fullStr.find("Source") != std::string::npos) {
                        std::string label = fullStr.substr(0, hashPos);
                        std::string widgetSuffix = fullStr.substr(hashPos);
                        std::string lowerFull = fullStr;
                        std::transform(lowerFull.begin(), lowerFull.end(), lowerFull.begin(), ::tolower);

                        if (label.find("End") == 0 || lowerFull.find("columns") != std::string::npos) continue;

                        bool val = (uiBuffer.at(strStart + strLen + 1) != 0);

                        if (lowerFull.find("_gm_") != std::string::npos) {
                            auto& grp = radioGroups[widgetSuffix];
                            grp.key = "gain_mode";
                            grp.name = "Gain Mode";
                            grp.widgetName = widgetSuffix;
                            grp.isChoice = true;
                            grp.choices.push_back(label);
                            grp.choiceWidgets.push_back(fullStr);
                            if (val || grp.defaultChoice.empty()) grp.defaultChoice = label;
                        } else {
                            std::string key = label;
                            std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
                                return std::isalnum(c) ? static_cast<char>(std::tolower(c)) : '_';
                            });
                            _currentCaps.settings.push_back({ key, label, fullStr, false, val, "", {}, {} });
                        }
                    }
                }
            }
        }
    }

    for (const auto& kv : radioGroups) {
        _currentCaps.settings.push_back(kv.second);
    }

    size_t selPos = payloadStr.find("##_");
    while (selPos != std::string::npos) {
        size_t endName = payloadStr.find("Source", selPos);
        if (endName != std::string::npos && endName - selPos < 60) {
            std::string fullWidget = payloadStr.substr(selPos, (endName + 6) - selPos);
            if (fullWidget.find("_dev_sel_") == std::string::npos &&
                fullWidget.find("_sr_sel_") == std::string::npos &&
                fullWidget.find("sdrpp_server") == std::string::npos) {

                size_t ptr = endName + 6;
            if (ptr + 8 <= uiBuffer.size() && uiBuffer.at(ptr) == 0x02) {
                int32_t currentIdx = 0;
                std::memcpy(&currentIdx, uiBuffer.data() + ptr + 1, 4);
                ptr += 5;

                size_t searchLimit = std::min(ptr + 16, uiBuffer.size());
                while (ptr + 3 < searchLimit && uiBuffer.at(ptr) != 0x04) ptr++;

                if (ptr + 3 < uiBuffer.size() && uiBuffer.at(ptr) == 0x04) {
                    uint16_t listByteLen = 0;
                    std::memcpy(&listByteLen, uiBuffer.data() + ptr + 1, 2);
                    ptr += 3;
                    if (listByteLen > 2 && ptr + listByteLen <= uiBuffer.size()) {
                        std::vector<std::string> opts;
                        size_t listEnd = ptr + listByteLen;
                        std::string item = "";
                        bool validText = true;
                        while (ptr < listEnd) {
                            char c = static_cast<char>(uiBuffer.at(ptr));
                            if (c == '\0') {
                                if (!item.empty()) { opts.push_back(item); item.clear(); }
                            } else {
                                if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E) {
                                    validText = false;
                                    break;
                                }
                                item += c;
                            }
                            ptr++;
                        }
                        if (validText && opts.size() >= 2) {
                            std::string key = "mode_sel";
                            std::string name = "Mode";
                            if (fullWidget.find("_att") != std::string::npos) { key = "attenuator"; name = "Attenuator"; }
                            else if (fullWidget.find("_ds_") != std::string::npos) { key = "direct_sampling"; name = "Direct Sampling"; }
                            else if (fullWidget.find("_clk_") != std::string::npos) { key = "clock_source"; name = "Clock Source"; }
                            else if (fullWidget.find("_bw_") != std::string::npos) { key = "bandwidth_mode"; name = "Bandwidth"; }
                            std::string defOpt = (currentIdx >= 0 && currentIdx < static_cast<int>(opts.size())) ? opts.at(currentIdx) : opts.front();
                            _currentCaps.settings.push_back({ key, name, fullWidget, true, false, defOpt, opts, {} });

                            if (key == "attenuator" && _currentCaps.gains.empty()) {
                                double minDb = 1e9, maxDb = -1e9;
                                for (const auto& opt : opts) {
                                    std::istringstream iss(opt);
                                    iss.imbue(std::locale::classic());
                                    double v = 0.0;
                                    if (iss >> v) {
                                        minDb = std::min(minDb, v);
                                        maxDb = std::max(maxDb, v);
                                    }
                                }
                                if (minDb <= maxDb) {
                                    _currentCaps.gains["ATTENUATOR"] = { minDb, maxDb };
                                    _currentCaps.gainWidgets["ATTENUATOR"] = fullWidget;
                                    _currentCaps.gainIsFloat["ATTENUATOR"] = false;
                                    _currentCaps.gainOrder.push_back("ATTENUATOR");
                                }
                            }
                        }
                    }
                }
            }
                }
        }
        selPos = payloadStr.find("##_", selPos + 3);
    }

    if (_currentCaps.devWidgetName.empty()) {
        _currentCaps.devWidgetName = prevCaps.devWidgetName;
    }
    if (_currentCaps.sampleRates.empty()) {
        _currentCaps.sampleRates = prevCaps.sampleRates;
        _currentCaps.srWidgetName = prevCaps.srWidgetName;
    }
    if (_currentCaps.gainWidgets.empty()) {
        _currentCaps.gains = prevCaps.gains;
        _currentCaps.gainWidgets = prevCaps.gainWidgets;
        _currentCaps.gainIsFloat = prevCaps.gainIsFloat;
        _currentCaps.gainOrder = prevCaps.gainOrder;
    }
}

bool SDRPPClient::selectDevice(const std::string& sourceName, const std::string& deviceName) {
    if (_sourceNameToIndex.count(sourceName) == 0) return false;
    std::vector<std::string> devs;
    for (int retry = 0; retry < 4; ++retry) {
        devs = probeSourceDevices(_sourceNameToIndex[sourceName]);
        if (!devs.empty()) break;
        usleep(80000);
    }
    if (devs.empty()) return false;

    size_t targetIdx = 0;
    bool found = false;
    for (size_t i = 0; i < devs.size(); ++i) {
        if (devs.at(i) == deviceName || deviceName.empty()) {
            targetIdx = i;
            found = true;
            break;
        }
    }
    if (!found) return false;

    std::string devWidget = _currentCaps.devWidgetName;
    if (devWidget.empty()) {
        std::string prefix = sourceName;
        std::transform(prefix.begin(), prefix.end(), prefix.begin(), ::tolower);
        prefix.erase(std::remove(prefix.begin(), prefix.end(), '-'), prefix.end());
        prefix.erase(std::remove(prefix.begin(), prefix.end(), ' '), prefix.end());
        devWidget = "##_" + prefix + "_dev_sel_" + sourceName + " Source";
    }

    uint32_t opcode = 0;
    uint32_t cmdId = 1;
    uint8_t widgetTag = 0x01;
    uint8_t strTag = 0x04;
    uint16_t nameLen = static_cast<uint16_t>(devWidget.size());
    uint32_t totalPacketLen = 8 + 4 + 1 + 1 + 2 + nameLen + 1 + 4;
    uint8_t intTag = 0x02;
    uint32_t idx32 = static_cast<uint32_t>(targetIdx);

    std::vector<uint8_t> pkt(totalPacketLen, 0);
    size_t off = 0;
    std::memcpy(pkt.data() + off, &opcode, 4);                 off += 4;
    std::memcpy(pkt.data() + off, &totalPacketLen, 4);         off += 4;
    std::memcpy(pkt.data() + off, &cmdId, 4);                  off += 4;
    pkt[off++] = widgetTag;
    pkt[off++] = strTag;
    std::memcpy(pkt.data() + off, &nameLen, 2);                off += 2;
    std::memcpy(pkt.data() + off, devWidget.c_str(), nameLen); off += nameLen;
    pkt[off++] = intTag;
    std::memcpy(pkt.data() + off, &idx32, 4);

    if (send(_controlSocket, pkt.data(), pkt.size(), 0) != static_cast<ssize_t>(pkt.size())) return false;

    struct timeval tv { 1, 0 };
    setsockopt(_controlSocket, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    while (true) {
        uint32_t respOpcode = 0, respTotalLen = 0;
        if (!recvAll(_controlSocket, &respOpcode, 4, 0) || !recvAll(_controlSocket, &respTotalLen, 4, 0)) break;
        if (respTotalLen < 8 || respTotalLen > 500000) break;
        size_t bodyLen = respTotalLen - 8;
        std::vector<uint8_t> body(bodyLen, 0);
        if (bodyLen > 0 && !recvAll(_controlSocket, body.data(), bodyLen, 0)) break;
        if (respOpcode == 1) {
            parseDynamicCapabilities(body);
            break;
        }
    }

    SDRHardwareCaps mergedCaps = _currentCaps;
    SDRSettingItem choiceItem;
    bool hasChoiceGroup = false;
    for (const auto& item : _currentCaps.settings) {
        if (item.isChoice && item.choiceWidgets.size() >= 2) {
            choiceItem = item;
            hasChoiceGroup = true;
            break;
        }
    }

    if (hasChoiceGroup) {
        size_t initialIdx = 0;
        for (size_t i = 0; i < choiceItem.choices.size(); ++i) {
            if (choiceItem.choices.at(i) == choiceItem.defaultChoice) {
                initialIdx = i;
                break;
            }
        }

        SDRHardwareCaps initialCaps = _currentCaps;
        std::vector<std::vector<std::string>> gainsByMode(choiceItem.choiceWidgets.size());

        struct timeval shortTv { 0, 300000 };
        setsockopt(_controlSocket, SOL_SOCKET, SO_RCVTIMEO, (const char*)&shortTv, sizeof(shortTv));

        for (size_t idx = 0; idx < choiceItem.choiceWidgets.size(); ++idx) {
            if (idx == initialIdx) {
                gainsByMode[idx] = initialCaps.gainOrder;
                for (const auto& gName : initialCaps.gainOrder) {
                    mergedCaps.gains[gName] = initialCaps.gains[gName];
                    mergedCaps.gainWidgets[gName] = initialCaps.gainWidgets[gName];
                    mergedCaps.gainIsFloat[gName] = initialCaps.gainIsFloat[gName];
                }
                continue;
            }

            std::vector<char> drainBuf(4096);
            while (recv(_controlSocket, drainBuf.data(), drainBuf.size(), MSG_DONTWAIT) > 0) {}

            sendWidgetBool(choiceItem.choiceWidgets.at(idx), true);
            usleep(100000);

            for (int attempt = 0; attempt < 5; ++attempt) {
                uint32_t op = 0, len = 0;
                if (!recvAll(_controlSocket, &op, 4, 0) || !recvAll(_controlSocket, &len, 4, 0)) break;
                if (len < 8 || len > 500000) break;
                std::vector<uint8_t> b(len - 8, 0);
                if (!b.empty() && !recvAll(_controlSocket, b.data(), b.size(), 0)) break;
                if (op == 1) {
                    _currentCaps.gainOrder.clear();
                    parseDynamicCapabilities(b);
                    gainsByMode[idx] = _currentCaps.gainOrder;
                    for (const auto& gName : _currentCaps.gainOrder) {
                        mergedCaps.gains[gName] = _currentCaps.gains[gName];
                        mergedCaps.gainWidgets[gName] = _currentCaps.gainWidgets[gName];
                        mergedCaps.gainIsFloat[gName] = _currentCaps.gainIsFloat[gName];
                    }
                    for (const auto& s : _currentCaps.settings) {
                        bool exists = false;
                        for (const auto& ms : mergedCaps.settings) {
                            if (ms.key == s.key) { exists = true; break; }
                        }
                        if (!exists) mergedCaps.settings.push_back(s);
                    }
                    if (mergedCaps.agcWidgetName.empty() && !_currentCaps.agcWidgetName.empty()) {
                        mergedCaps.agcWidgetName = _currentCaps.agcWidgetName;
                    }
                    break;
                }
            }
        }

        mergedCaps.gainOrder.clear();
        for (size_t m = 0; m < gainsByMode.size(); ++m) {
            for (const auto& gName : gainsByMode[m]) {
                if (std::find(mergedCaps.gainOrder.begin(), mergedCaps.gainOrder.end(), gName) == mergedCaps.gainOrder.end()) {
                    mergedCaps.gainOrder.push_back(gName);
                }
            }
        }

        std::vector<char> drainBuf(4096);
        while (recv(_controlSocket, drainBuf.data(), drainBuf.size(), MSG_DONTWAIT) > 0) {}

        sendWidgetBool(choiceItem.choiceWidgets.at(initialIdx), true);
        usleep(100000);
        for (int attempt = 0; attempt < 5; ++attempt) {
            uint32_t op = 0, len = 0;
            if (!recvAll(_controlSocket, &op, 4, 0) || !recvAll(_controlSocket, &len, 4, 0)) break;
            if (len < 8 || len > 500000) break;
            std::vector<uint8_t> b(len - 8, 0);
            if (!b.empty() && !recvAll(_controlSocket, b.data(), b.size(), 0)) break;
            if (op == 1) break;
        }

        struct timeval normalTv { 2, 0 };
        setsockopt(_controlSocket, SOL_SOCKET, SO_RCVTIMEO, (const char*)&normalTv, sizeof(normalTv));
    }

    _currentCaps = mergedCaps;
    return true;
}

bool SDRPPClient::setFrequency(double freqHz) {
    if (_controlSocket < 0) return false;
    uint32_t opcode = 0;
    uint32_t cmdId = 4;
    uint32_t totalLen = 8 + 4 + 8;

    std::vector<uint8_t> pkt(totalLen, 0);
    std::memcpy(pkt.data() + 0, &opcode, 4);
    std::memcpy(pkt.data() + 4, &totalLen, 4);
    std::memcpy(pkt.data() + 8, &cmdId, 4);
    std::memcpy(pkt.data() + 12, &freqHz, 8);

    return send(_controlSocket, pkt.data(), pkt.size(), 0) == static_cast<ssize_t>(pkt.size());
}

bool SDRPPClient::setSampleRate(double rateHz) {
    if (_controlSocket < 0 || _currentCaps.srWidgetName.empty() || _currentCaps.sampleRates.empty()) return false;

    size_t bestIdx = 0;
    double bestDiff = std::abs(_currentCaps.sampleRates.front() - rateHz);
    for (size_t i = 1; i < _currentCaps.sampleRates.size(); ++i) {
        double diff = std::abs(_currentCaps.sampleRates.at(i) - rateHz);
        if (diff < bestDiff) {
            bestDiff = diff;
            bestIdx = i;
        }
    }

    return sendWidgetIntAndRefreshUI(_currentCaps.srWidgetName, static_cast<int32_t>(bestIdx));
}

bool SDRPPClient::setSampleType(int pcmType) {
    std::lock_guard<std::mutex> lock(_cmdMutex);
    if (pcmType < 0 || pcmType > 2) return false;
    _sampleType = pcmType;
    if (_controlSocket < 0) return false;

    uint32_t opcode = 0;
    uint32_t cmdId = 0x06;
    uint8_t typeByte = static_cast<uint8_t>(pcmType);
    uint32_t totalLen = 8 + 4 + 1;

    std::vector<uint8_t> pkt(totalLen, 0);
    std::memcpy(pkt.data() + 0, &opcode, 4);
    std::memcpy(pkt.data() + 4, &totalLen, 4);
    std::memcpy(pkt.data() + 8, &cmdId, 4);
    *(pkt.data() + 12) = typeByte;

    bool ok = (send(_controlSocket, pkt.data(), pkt.size(), 0) == static_cast<ssize_t>(pkt.size()));
    if (ok) usleep(10000);
    return ok;
}

bool SDRPPClient::setCompression(bool enabled) {
    std::lock_guard<std::mutex> lock(_cmdMutex);
    _compression = enabled;
    if (_controlSocket < 0) return false;

    uint32_t opcode = 0;
    uint32_t cmdId = 0x07;
    uint8_t compByte = enabled ? 1 : 0;
    uint32_t totalLen = 8 + 4 + 1;

    std::vector<uint8_t> pkt(totalLen, 0);
    std::memcpy(pkt.data() + 0, &opcode, 4);
    std::memcpy(pkt.data() + 4, &totalLen, 4);
    std::memcpy(pkt.data() + 8, &cmdId, 4);
    *(pkt.data() + 12) = compByte;

    bool ok = (send(_controlSocket, pkt.data(), pkt.size(), 0) == static_cast<ssize_t>(pkt.size()));
    if (ok) usleep(10000);
    return ok;
}

bool SDRPPClient::setGain(const std::string& gainName, double value) {
    if (_controlSocket < 0 || _currentCaps.gainWidgets.empty()) return false;

    std::string targetKey = gainName;
    if (targetKey.empty()) {
        targetKey = _currentCaps.gainOrder.empty() ? _currentCaps.gainWidgets.begin()->first : _currentCaps.gainOrder.front();
    } else if (_currentCaps.gainWidgets.count(targetKey) == 0) {
        return false;
    }

    const std::string& widget = _currentCaps.gainWidgets.at(targetKey);

    if (targetKey == "ATTENUATOR") {
        for (const auto& s : _currentCaps.settings) {
            if (s.key == "attenuator" && s.isChoice && !s.choices.empty()) {
                size_t bestIdx = 0;
                double bestDiff = 1e9;
                for (size_t i = 0; i < s.choices.size(); ++i) {
                    std::istringstream iss(s.choices.at(i));
                    iss.imbue(std::locale::classic());
                    double dbVal = 0.0;
                    if (iss >> dbVal) {
                        double diff = std::abs(dbVal - value);
                        if (diff < bestDiff) {
                            bestDiff = diff;
                            bestIdx = i;
                        }
                    }
                }
                return sendWidgetInt(widget, static_cast<int32_t>(bestIdx));
            }
        }
    }

    bool isFloat = _currentCaps.gainIsFloat.at(targetKey);
    if (isFloat) {
        return sendWidgetFloat(widget, static_cast<float>(value));
    } else {
        return sendWidgetInt(widget, static_cast<int32_t>(std::round(value)));
    }
}

bool SDRPPClient::startStreaming() {
    if (_controlSocket < 0) return false;

    setSampleType(_sampleType);
    setCompression(_compression);

    uint32_t opcode = 0;
    uint32_t totalLen = 8 + 4;
    uint32_t cmdId = 2;

    std::vector<uint8_t> pkt(totalLen, 0);
    std::memcpy(pkt.data() + 0, &opcode, 4);
    std::memcpy(pkt.data() + 4, &totalLen, 4);
    std::memcpy(pkt.data() + 8, &cmdId, 4);

    if (send(_controlSocket, pkt.data(), pkt.size(), 0) != static_cast<ssize_t>(pkt.size())) return false;

    _ringBuffer.clear();
    _ringCount = 0;
    _isStreaming = true;
    return true;
}

bool SDRPPClient::stopStreaming() {
    if (_isStreaming && _controlSocket >= 0) {
        uint32_t opcode = 0;
        uint32_t totalLen = 8 + 4;
        uint32_t cmdId = 3;

        std::vector<uint8_t> pkt(totalLen, 0);
        std::memcpy(pkt.data() + 0, &opcode, 4);
        std::memcpy(pkt.data() + 4, &totalLen, 4);
        std::memcpy(pkt.data() + 8, &cmdId, 4);
        send(_controlSocket, pkt.data(), pkt.size(), 0);
    }
    _isStreaming = false;
    _ringBuffer.clear();
    _ringCount = 0;
    return true;
}

int SDRPPClient::readIQSamples(void* outBuffer, size_t maxElems, bool asFloat32, long timeoutUs) {
    if (_dataSocket < 0 || !_isStreaming || maxElems == 0) return -1;

    static size_t ringReadOffset = 0;
    size_t totalRead = 0;

    if (_ringCount > 0) {
        size_t toCopy = std::min(maxElems, _ringCount);
        const float* srcPtr = _ringBuffer.data() + ringReadOffset * 2;
        if (asFloat32) {
            std::memcpy(outBuffer, srcPtr, toCopy * 2 * sizeof(float));
        } else {
            int16_t* dst = reinterpret_cast<int16_t*>(outBuffer);
            for (size_t i = 0; i < toCopy * 2; ++i) dst[i] = static_cast<int16_t>(srcPtr[i] * 32767.0f);
        }
        ringReadOffset += toCopy;
        _ringCount -= toCopy;
        totalRead += toCopy;
        if (_ringCount == 0) {
            _ringBuffer.clear();
            ringReadOffset = 0;
        }
        if (totalRead >= maxElems) return static_cast<int>(totalRead);
    } else {
        ringReadOffset = 0;
    }

    static long lastTimeout = -1;
    long effectiveTimeout = std::max(timeoutUs, 1000000L);
    if (effectiveTimeout != lastTimeout) {
        struct timeval tv { effectiveTimeout / 1000000, static_cast<suseconds_t>(effectiveTimeout % 1000000) };
        setsockopt(_dataSocket, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
        lastTimeout = effectiveTimeout;
    }

    static std::vector<uint8_t> pktBuf;
    static std::vector<uint8_t> decompBuf;

    while (totalRead < maxElems) {
        uint32_t opcode = 0, totalLen = 0;
        if (!recvAll(_dataSocket, &opcode, 4, 0)) {
            if (totalRead > 0) return static_cast<int>(totalRead);
            return (errno == EAGAIN || errno == EWOULDBLOCK) ? -1 : -2;
        }
        if (!recvAll(_dataSocket, &totalLen, 4, 0)) return (totalRead > 0) ? static_cast<int>(totalRead) : -2;
        if (totalLen < 8 || totalLen > 4000000) return -2;

        size_t bodyLen = totalLen - 8;
        if (pktBuf.size() < bodyLen) pktBuf.resize(bodyLen);
        if (bodyLen > 0 && !recvAll(_dataSocket, pktBuf.data(), bodyLen, 0)) return (totalRead > 0) ? static_cast<int>(totalRead) : -2;

        if (opcode != 2 && opcode != 3) continue;

        const uint8_t* frameData = pktBuf.data();
        size_t frameLen = bodyLen;

        if (opcode == 3) {
            if (!_zstdDctx) _zstdDctx = ZSTD_createDCtx();
            unsigned long long origSize = ZSTD_getFrameContentSize(pktBuf.data(), bodyLen);
            size_t targetSize = (origSize != ZSTD_CONTENTSIZE_UNKNOWN && origSize != ZSTD_CONTENTSIZE_ERROR && origSize <= 4000000)
            ? static_cast<size_t>(origSize) : 4000000;
            if (decompBuf.size() < targetSize) decompBuf.resize(targetSize);
            size_t dSize = _zstdDctx
            ? ZSTD_decompressDCtx(_zstdDctx, decompBuf.data(), decompBuf.size(), pktBuf.data(), bodyLen)
            : ZSTD_decompress(decompBuf.data(), decompBuf.size(), pktBuf.data(), bodyLen);
            if (ZSTD_isError(dSize) || dSize <= 8) continue;
            frameData = decompBuf.data();
            frameLen = dSize;
        } else if (frameLen <= 8) {
            continue;
        }

        uint8_t pcmType = *(frameData + 2);
        float iqScale = 1.0f;
        std::memcpy(&iqScale, frameData + 4, 4);
        if (!std::isfinite(iqScale) || iqScale <= 0.0f || iqScale > 100.0f) iqScale = 1.0f;

        const uint8_t* iqData = frameData + 8;
        size_t iqBytes = frameLen - 8;
        size_t needed = maxElems - totalRead;

        if (pcmType == 0) {
            const int8_t* src = reinterpret_cast<const int8_t*>(iqData);
            size_t packetElems = iqBytes / 2;
            if (packetElems == 0) continue;
            size_t toCopy = std::min(needed, packetElems);
            const float norm = iqScale / 128.0f;
            if (asFloat32) {
                float* dst = reinterpret_cast<float*>(outBuffer) + totalRead * 2;
                for (size_t i = 0; i < toCopy * 2; ++i) dst[i] = static_cast<float>(src[i]) * norm;
            } else {
                int16_t* dst = reinterpret_cast<int16_t*>(outBuffer) + totalRead * 2;
                const float s16 = 256.0f * iqScale;
                for (size_t i = 0; i < toCopy * 2; ++i) dst[i] = static_cast<int16_t>(src[i] * s16);
            }
            if (toCopy < packetElems) {
                size_t rem = packetElems - toCopy;
                _ringBuffer.resize(rem * 2);
                const int8_t* remSrc = src + toCopy * 2;
                for (size_t i = 0; i < rem * 2; ++i) _ringBuffer[i] = static_cast<float>(remSrc[i]) * norm;
                _ringCount = rem;
            }
            totalRead += toCopy;
        } else if (pcmType == 2) {
            const float* src = reinterpret_cast<const float*>(iqData);
            size_t packetElems = iqBytes / 8;
            if (packetElems == 0) continue;
            size_t toCopy = std::min(needed, packetElems);
            if (asFloat32) {
                float* dst = reinterpret_cast<float*>(outBuffer) + totalRead * 2;
                if (iqScale == 1.0f) {
                    std::memcpy(dst, src, toCopy * 2 * sizeof(float));
                } else {
                    for (size_t i = 0; i < toCopy * 2; ++i) dst[i] = src[i] * iqScale;
                }
            } else {
                int16_t* dst = reinterpret_cast<int16_t*>(outBuffer) + totalRead * 2;
                const float s16 = 32767.0f * iqScale;
                for (size_t i = 0; i < toCopy * 2; ++i) dst[i] = static_cast<int16_t>(src[i] * s16);
            }
            if (toCopy < packetElems) {
                size_t rem = packetElems - toCopy;
                _ringBuffer.resize(rem * 2);
                const float* remSrc = src + toCopy * 2;
                for (size_t i = 0; i < rem * 2; ++i) _ringBuffer[i] = remSrc[i] * iqScale;
                _ringCount = rem;
            }
            totalRead += toCopy;
        } else {
            const int16_t* src = reinterpret_cast<const int16_t*>(iqData);
            size_t packetElems = iqBytes / 4;
            if (packetElems == 0) continue;
            size_t toCopy = std::min(needed, packetElems);
            const float norm = iqScale / 32768.0f;
            if (asFloat32) {
                float* dst = reinterpret_cast<float*>(outBuffer) + totalRead * 2;
                for (size_t i = 0; i < toCopy * 2; ++i) dst[i] = static_cast<float>(src[i]) * norm;
            } else {
                int16_t* dst = reinterpret_cast<int16_t*>(outBuffer) + totalRead * 2;
                for (size_t i = 0; i < toCopy * 2; ++i) dst[i] = static_cast<int16_t>(src[i] * iqScale);
            }
            if (toCopy < packetElems) {
                size_t rem = packetElems - toCopy;
                _ringBuffer.resize(rem * 2);
                const int16_t* remSrc = src + toCopy * 2;
                for (size_t i = 0; i < rem * 2; ++i) _ringBuffer[i] = static_cast<float>(remSrc[i]) * norm;
                _ringCount = rem;
            }
            totalRead += toCopy;
        }
    }

    return static_cast<int>(totalRead);
}



