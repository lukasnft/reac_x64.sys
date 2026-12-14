#pragma once

// Clean-room binary-compatible Steinberg ASIO 2.3 COM Interface Definition (x64 Windows)
// Matches the exact COM vtable layout and ABI expected by Reaper, Cubase, Studio One, Ableton Live.

#include <cstdint>

#ifdef _WIN32
#include <unknwn.h>
#endif

// ASIO types
using ASIOBool = long;
constexpr ASIOBool ASIOFalse = 0;
constexpr ASIOBool ASIOTrue  = 1;

using ASIOSampleRate = double;
using ASIOError = long;

constexpr ASIOError ASE_OK               = 0;
constexpr ASIOError ASE_SUCCESS          = 0x3f4847a0L;
constexpr ASIOError ASE_NotPresent       = -1000;
constexpr ASIOError ASE_HWMalfunction    = -999;
constexpr ASIOError ASE_InvalidParameter = -998;
constexpr ASIOError ASE_InvalidMode      = -997;
constexpr ASIOError ASE_SPNotAdvancing   = -996;
constexpr ASIOError ASE_NoClock          = -995;
constexpr ASIOError ASE_NoMemory         = -994;

using ASIOSampleType = long;
constexpr ASIOSampleType ASIOSTInt16MSB   = 0;
constexpr ASIOSampleType ASIOSTInt24MSB   = 1;
constexpr ASIOSampleType ASIOSTInt32MSB   = 2;
constexpr ASIOSampleType ASIOSTFloat32MSB = 3;
constexpr ASIOSampleType ASIOSTFloat64MSB = 4;
constexpr ASIOSampleType ASIOSTInt32MSB16 = 8;
constexpr ASIOSampleType ASIOSTInt32MSB18 = 9;
constexpr ASIOSampleType ASIOSTInt32MSB20 = 10;
constexpr ASIOSampleType ASIOSTInt32MSB24 = 11;

constexpr ASIOSampleType ASIOSTInt16LSB   = 16;
constexpr ASIOSampleType ASIOSTInt24LSB   = 17;
constexpr ASIOSampleType ASIOSTInt32LSB   = 18;
constexpr ASIOSampleType ASIOSTFloat32LSB = 19;
constexpr ASIOSampleType ASIOSTFloat64LSB = 20;
constexpr ASIOSampleType ASIOSTInt32LSB16 = 24;
constexpr ASIOSampleType ASIOSTInt32LSB18 = 25;
constexpr ASIOSampleType ASIOSTInt32LSB20 = 26;
constexpr ASIOSampleType ASIOSTInt32LSB24 = 27;

// ASIO Message Selectors
constexpr long kAsioSelectorSupported    = 1;
constexpr long kAsioEngineVersion        = 2;
constexpr long kAsioResetRequest         = 3;
constexpr long kAsioBufferSizeChange     = 4;
constexpr long kAsioResyncRequest        = 5;
constexpr long kAsioLatenciesChanged     = 6;
constexpr long kAsioSupportsTimeInfo     = 7;
constexpr long kAsioSupportsTimeCode     = 8;
constexpr long kAsioMMCCommand           = 9;
constexpr long kAsioSupportsInputMonitor = 10;
constexpr long kAsioSupportsInputGain    = 11;
constexpr long kAsioSupportsInputMeter   = 12;
constexpr long kAsioSupportsOutputGain   = 13;
constexpr long kAsioSupportsOutputMeter  = 14;
constexpr long kAsioOverload             = 15;

// Future selectors
constexpr long kAsioEnableTimeCodeRead   = 1;
constexpr long kAsioDisableTimeCodeRead  = 2;
constexpr long kAsioSetInputMonitor      = 3;
constexpr long kAsioTransport            = 4;
constexpr long kAsioSetInputGain         = 5;
constexpr long kAsioGetInputMeter        = 6;
constexpr long kAsioSetOutputGain        = 7;
constexpr long kAsioGetOutputMeter       = 8;
constexpr long kAsioCanInputMonitor      = 9;
constexpr long kAsioCanTimeInfo          = 10;
constexpr long kAsioCanTimeCode          = 11;
constexpr long kAsioCanTransport         = 12;
constexpr long kAsioCanInputGain         = 13;
constexpr long kAsioCanInputMeter        = 14;
constexpr long kAsioCanOutputGain        = 15;
constexpr long kAsioCanOutputMeter       = 16;

// Pack structs strictly per Steinberg ASIO SDK (4-byte alignment on Windows)
#pragma pack(push, 4)

struct ASIO64Bit {
    uint32_t hi;
    uint32_t lo;
};

using ASIOSamples = ASIO64Bit;
using ASIOTimeStamp = ASIO64Bit;

struct ASIOClockSource {
    long index;
    long associatedChannel;
    long associatedGroup;
    ASIOBool isCurrentSource;
    char name[32];
};

struct ASIOChannelInfo {
    long channel;
    ASIOBool isInput;
    ASIOBool isActive;
    long channelGroup;
    ASIOSampleType type;
    char name[32];
};

struct ASIOBufferInfo {
    ASIOBool isInput;
    long channelNum;
    void* buffers[2];
};

struct ASIOTimeCode {
    double speed;
    ASIOSamples timeCodeSamples;
    unsigned long flags;
    char future[64];
};

enum ASIOTimeCodeFlags : unsigned long {
    kTcValid      = 1u << 0,
    kTcRunning    = 1u << 1,
    kTcReverse    = 1u << 2,
    kTcOnspeed    = 1u << 3,
    kTcStill      = 1u << 4,
    kTcSpeedValid = 1u << 8
};

struct ASIOTimeInfo {
    double speed;
    ASIOTimeStamp systemTime;
    ASIOSamples samplePosition;
    ASIOSampleRate sampleRate;
    unsigned long flags;
    char reserved[12];
};

enum AsioTimeInfoFlags : unsigned long {
    kSystemTimeValid     = 1u << 0,
    kSamplePositionValid = 1u << 1,
    kSampleRateValid     = 1u << 2,
    kSpeedValid          = 1u << 3,
    kSampleRateChanged   = 1u << 4,
    kClockSourceChanged  = 1u << 5
};

struct ASIOTime {
    long reserved[4];
    ASIOTimeInfo timeInfo;
    ASIOTimeCode timeCode;
};

struct ASIOCallbacks {
    void (*bufferSwitch)(long doubleBufferIndex, ASIOBool directProcess);
    void (*sampleRateDidChange)(ASIOSampleRate sRate);
    long (*asioMessage)(long selector, long value, void* message, double* opt);
    ASIOTime* (*bufferSwitchTimeInfo)(ASIOTime* params, long doubleBufferIndex, ASIOBool directProcess);
};

#pragma pack(pop)

#ifdef _WIN32
// Clean-room IASIO COM interface (inherits IUnknown; note: ASIO hosts QueryInterface with CLSID == IID)
MIDL_INTERFACE("18987231-A2B4-4F18-A123-7D4F51A79B10")
IASIO : public IUnknown {
public:
    virtual ASIOBool init(void* sysHandle) = 0;
    virtual void getDriverName(char* name) = 0;
    virtual long getDriverVersion() = 0;
    virtual void getErrorMessage(char* string) = 0;
    virtual ASIOError start() = 0;
    virtual ASIOError stop() = 0;
    virtual ASIOError getChannels(long* numInputChannels, long* numOutputChannels) = 0;
    virtual ASIOError getLatencies(long* inputLatency, long* outputLatency) = 0;
    virtual ASIOError getBufferSize(long* minSize, long* maxSize, long* preferredSize, long* granularity) = 0;
    virtual ASIOError canSampleRate(ASIOSampleRate sampleRate) = 0;
    virtual ASIOError getSampleRate(ASIOSampleRate* sampleRate) = 0;
    virtual ASIOError setSampleRate(ASIOSampleRate sampleRate) = 0;
    virtual ASIOError getClockSources(ASIOClockSource* clocks, long* numSources) = 0;
    virtual ASIOError setClockSource(long reference) = 0;
    virtual ASIOError getSamplePosition(ASIOSamples* sPos, ASIOTimeStamp* tStamp) = 0;
    virtual ASIOError getChannelInfo(ASIOChannelInfo* info) = 0;
    virtual ASIOError createBuffers(ASIOBufferInfo* bufferInfos, long numChannels, long bufferSize, ASIOCallbacks* callbacks) = 0;
    virtual ASIOError disposeBuffers() = 0;
    virtual ASIOError controlPanel() = 0;
    virtual ASIOError future(long selector, void* opt) = 0;
    virtual ASIOError outputReady() = 0;
};
#endif
