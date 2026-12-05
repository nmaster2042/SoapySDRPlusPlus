#pragma once
#include <string>
#include <vector>
#include <map>
#include <utility>
#include <cstdint>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>

struct SDRSettingItem {
    std::string key;
    std::string name;
    std::string widgetName;
    bool isChoice;
    bool defaultBool;
    std::string defaultChoice;
    std::vector<std::string> choices;
    std::vector<std::string> choiceWidgets;
};

struct SDRHardwareCaps {
    std::vector<double> sampleRates;
    std::string srWidgetName;
    std::string devWidgetName;
    std::string agcWidgetName;
    std::map<std::string, std::pair<double, double>> gains;
    std::vector<std::string> gainOrder;
    std::map<std::string, std::string> gainWidgets;
    std::map<std::string, bool> gainIsFloat;
    std::vector<SDRSettingItem> settings;
};

struct ZSTD_DCtx_s;

class SDRPPClient {
public:
    SDRPPClient() : _port(5259), _controlSocket(-1), _dataSocket(-1), _isStreaming(false), _ringHead(0), _ringTail(0), _ringCount(0) {}
    ~SDRPPClient();

    bool connectToServer(const std::string& ip, int port);
    void disconnect();
    bool isConnected() const { return _controlSocket >= 0; }
    bool isStreaming() const { return _isStreaming.load(); }

    int discoverActiveHardwareSlots(std::vector<std::string>& outLabels);
    std::vector<std::string> probeSourceDevices(int slotIndex);
    bool verifyHardwarePresenceDirect(int slotIndex);

    bool selectDevice(const std::string& sourceName, const std::string& deviceName);
    SDRHardwareCaps getHardwareCaps() const { return _currentCaps; }

    bool sendWidgetBool(const std::string& widgetName, bool value);
    bool sendWidgetInt(const std::string& widgetName, int32_t value);
    bool sendWidgetIntAndRefreshUI(const std::string& widgetName, int32_t value);
    bool sendWidgetFloat(const std::string& widgetName, float value);

    bool setFrequency(double freqHz);
    bool setSampleRate(double rateHz);
    bool setSampleType(int pcmType); // 0 = Int8, 1 = Int16, 2 = Float32
    int getSampleType() const { return _sampleType; }
    bool setCompression(bool enabled);
    bool getCompression() const { return _compression; }
    bool setGain(const std::string& gainName, double value);

    bool startStreaming();
    bool stopStreaming();
    int readIQSamples(void* outBuffer, size_t maxElems, bool asFloat32, long timeoutUs);

private:
    bool recvAll(int sock, void* buffer, size_t length, int flags);
    std::vector<uint8_t> sendSourceSelectionAndGetUI(int slotIndex);
    void parseDynamicCapabilities(const std::vector<uint8_t>& uiBuffer);
    void rxWorkerLoop();

    std::string _ip;
    int _port;
    int _controlSocket;
    int _sampleType = 1; // 1 = Int16 par défaut
    bool _compression = false;
    ZSTD_DCtx_s* _zstdDctx = nullptr;
    int _dataSocket;
    std::atomic<bool> _isStreaming;
    std::map<std::string, int> _sourceNameToIndex;
    SDRHardwareCaps _currentCaps;
    std::mutex _cmdMutex;

    static constexpr size_t RING_CAPACITY = 524288;
    std::vector<float> _ringBuffer;
    size_t _ringHead;
    size_t _ringTail;
    size_t _ringCount;
    std::mutex _ringMutex;
    std::condition_variable _ringCv;
    std::thread _rxThread;
};
