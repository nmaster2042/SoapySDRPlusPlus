#pragma once
#include <SoapySDR/Device.hpp>
#include "SDRPPClient.hpp"
#include <string>
#include <vector>
#include <map>

class SoapySDRPlusPlus : public SoapySDR::Device {
public:
    SoapySDRPlusPlus(const SoapySDR::Kwargs &args);
    ~SoapySDRPlusPlus();

    std::string getDriverKey(void) const override;
    std::string getHardwareKey(void) const override;
    size_t getNumChannels(const int dir) const override;
    bool hasHardwareTime(const std::string &name) const override;

    std::vector<std::string> listAntennas(const int direction, const size_t channel) const override;
    bool hasGainMode(const int direction, const size_t channel) const override;
    bool getGainMode(const int direction, const size_t channel) const override;
    void setGainMode(const int direction, const size_t channel, const bool automatic) override;
    std::vector<std::string> listGains(const int direction, const size_t channel) const override;
    SoapySDR::Range getGainRange(const int direction, const size_t channel) const override;
    SoapySDR::Range getGainRange(const int direction, const size_t channel, const std::string &name) const override;
    void setGain(const int direction, const size_t channel, const double value) override;
    void setGain(const int direction, const size_t channel, const std::string &name, const double value) override;
    double getGain(const int direction, const size_t channel) const override;
    double getGain(const int direction, const size_t channel, const std::string &name) const override;

    std::vector<std::string> listFrequencies(const int direction, const size_t channel) const override;
    SoapySDR::RangeList getFrequencyRange(const int direction, const size_t channel) const override;
    SoapySDR::RangeList getFrequencyRange(const int direction, const size_t channel, const std::string &name) const override;
    void setFrequency(const int direction, const size_t channel, const double frequency, const SoapySDR::Kwargs &args = SoapySDR::Kwargs()) override;
    void setFrequency(const int direction, const size_t channel, const std::string &name, const double frequency, const SoapySDR::Kwargs &args = SoapySDR::Kwargs()) override;
    double getFrequency(const int direction, const size_t channel) const override;
    double getFrequency(const int direction, const size_t channel, const std::string &name) const override;

    std::vector<double> listSampleRates(const int direction, const size_t channel) const override;
    void setSampleRate(const int direction, const size_t channel, const double rate) override;
    double getSampleRate(const int direction, const size_t channel) const override;
    SoapySDR::RangeList getBandwidthRange(const int direction, const size_t channel) const override;
    void setBandwidth(const int direction, const size_t channel, const double bw) override;
    double getBandwidth(const int direction, const size_t channel) const override;

    std::vector<std::string> getStreamFormats(const int direction, const size_t channel) const override;
    std::string getNativeStreamFormat(const int direction, const size_t channel, double &fullScale) const override;
    size_t getStreamMTU(SoapySDR::Stream *stream) const override;

    SoapySDR::Stream *setupStream(const int dir, const std::string &format, const std::vector<size_t> &channels, const SoapySDR::Kwargs &args) override;
    void closeStream(SoapySDR::Stream *stream) override;
    int activateStream(SoapySDR::Stream *stream, const int flags, const long long timeNs, const size_t numElems) override;
    int deactivateStream(SoapySDR::Stream *stream, const int flags, const long long timeNs) override;
    int readStream(SoapySDR::Stream *stream, void * const *buffs, const size_t numElems, int &flags, long long &timeNs, const long timeoutUs) override;

    SoapySDR::ArgInfoList getSettingInfo(void) const override;
    void writeSetting(const std::string &key, const std::string &value) override;
    std::string readSetting(const std::string &key) const override;

private:
    SDRPPClient _client;
    std::string _ip;
    int _port;
    std::string _targetSDR;
    std::string _targetDevice;
    double _currentSampleRate;
    double _currentFrequency;
    double _currentGain;
    std::map<std::string, double> _stageGains;
    std::map<std::string, std::string> _settingValues;
    std::string _streamFormat;
    bool _agcEnabled = false;
    SoapySDR::RangeList _customFreqRanges;
};
