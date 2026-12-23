// Declarations for the PS4 system libraries this app uses.
//
// The OpenOrbis SDK headers for several of these (Http, Ssl, Net, AvPlayer, ImeDialog)
// only contain `void f();` placeholders, so every function is declared here with its
// real signature instead, and no SDK header is included. The struct layouts follow the
// official SDK documentation as reverse engineered by the OpenOrbis and shadPS4 projects.
#pragma once

#include <cstddef>
#include <cstdint>
#include <sys/types.h>

extern "C" {

// ---- kernel ----
int sceKernelAllocateDirectMemory(off_t searchStart, off_t searchEnd, size_t len, size_t alignment, int memoryType, off_t* physAddrOut);
int32_t sceKernelMapDirectMemory(void** addr, size_t len, int prot, int flags, off_t directMemoryStart, size_t alignment);
int32_t sceKernelReleaseDirectMemory(off_t start, size_t len);
size_t sceKernelGetDirectMemorySize();
int sceKernelMunmap(void* addr, size_t len);
int sceKernelUsleep(unsigned int microseconds);
int sceKernelLoadStartModule(const char* path, size_t argc, const void* argv, uint32_t flags, void* option, int* result);
int32_t sceKernelDlsym(int32_t handle, const char* symbol, void** address);

// memory types for sceKernelAllocateDirectMemory
enum
{
    SCE_KERNEL_WB_ONION = 0,  // cached, coherent with the CPU (fast CPU reads)
    SCE_KERNEL_WC_GARLIC = 3, // write-combined, fast for the GPU, very slow for CPU reads
};
enum
{
    SCE_KERNEL_PROT_CPU_RW_GPU_RW = 0x33,
};

// ---- system modules ----
int sceSysmoduleLoadModule(uint16_t id);
int sceSysmoduleLoadModuleInternal(uint32_t id);

enum : uint16_t
{
    SCE_SYSMODULE_IME_DIALOG = 0x0096,
    SCE_SYSMODULE_AV_PLAYER = 0x00A5,
};
enum : uint32_t
{
    SCE_SYSMODULE_INTERNAL_NETCTL = 0x80000009,
    SCE_SYSMODULE_INTERNAL_HTTP = 0x8000000A,
    SCE_SYSMODULE_INTERNAL_SSL = 0x8000000B,
    SCE_SYSMODULE_INTERNAL_COMMON_DIALOG = 0x80000018,
    SCE_SYSMODULE_INTERNAL_NET = 0x8000001C,
};

// ---- system service / user ----
int32_t sceSystemServiceHideSplashScreen();
struct SceUserServiceInitializeParams
{
    uint32_t priority;
};
int sceUserServiceInitialize(SceUserServiceInitializeParams* params);
int sceUserServiceGetInitialUser(int* userId);

// ---- video out ----
struct SceVideoOutBufferAttribute
{
    int32_t format;
    int32_t tmode;
    int32_t aspect;
    uint32_t width;
    uint32_t height;
    uint32_t pixelPitch;
    uint64_t reserved[2];
};
int sceVideoOutOpen(int userId, int busType, int index, const void* param);
int sceVideoOutClose(int handle);
void sceVideoOutSetBufferAttribute(SceVideoOutBufferAttribute* attr, uint32_t pixelFormat, uint32_t tilingMode, uint32_t aspectRatio, uint32_t width, uint32_t height, uint32_t pitchInPixel);
int sceVideoOutRegisterBuffers(int handle, int startIndex, void* const* addresses, int bufferNum, const SceVideoOutBufferAttribute* attribute);
int sceVideoOutSetFlipRate(int handle, int rate);
int sceVideoOutSubmitFlip(int handle, int bufferIndex, unsigned int flipMode, int64_t flipArg);
int sceVideoOutIsFlipPending(int handle);

enum : uint32_t
{
    SCE_VIDEO_OUT_PIXEL_FORMAT_A8R8G8B8_SRGB = 0x80000000, // 32-bit ARGB, same as our canvas
};

// ---- controller ----
struct ScePadData
{
    uint32_t buttons;
    uint8_t leftStickX, leftStickY;
    uint8_t rightStickX, rightStickY;
    uint8_t analogL2, analogR2;
    uint16_t padding;
    float quat[4];
    float vel[3];
    float accel[3];
    uint8_t touch[24];
    uint8_t connected;
    uint64_t timestamp;
    uint8_t ext[16];
    uint8_t count;
    uint8_t unknown[15];
};
int scePadInit(void);
int scePadOpen(int userId, int type, int index, void* param);
int scePadReadState(int handle, ScePadData* data);

enum : uint32_t
{
    SCE_PAD_BUTTON_L3 = 0x00000002,
    SCE_PAD_BUTTON_R3 = 0x00000004,
    SCE_PAD_BUTTON_OPTIONS = 0x00000008,
    SCE_PAD_BUTTON_UP = 0x00000010,
    SCE_PAD_BUTTON_RIGHT = 0x00000020,
    SCE_PAD_BUTTON_DOWN = 0x00000040,
    SCE_PAD_BUTTON_LEFT = 0x00000080,
    SCE_PAD_BUTTON_L2 = 0x00000100,
    SCE_PAD_BUTTON_R2 = 0x00000200,
    SCE_PAD_BUTTON_L1 = 0x00000400,
    SCE_PAD_BUTTON_R1 = 0x00000800,
    SCE_PAD_BUTTON_TRIANGLE = 0x00001000,
    SCE_PAD_BUTTON_CIRCLE = 0x00002000,
    SCE_PAD_BUTTON_CROSS = 0x00004000,
    SCE_PAD_BUTTON_SQUARE = 0x00008000,
    SCE_PAD_BUTTON_TOUCH_PAD = 0x00100000,
};

// ---- audio out ----
int32_t sceAudioOutInit(void);
int32_t sceAudioOutOpen(int32_t userId, int32_t type, int32_t index, uint32_t numSamples, uint32_t sampleRate, uint32_t paramType);
int32_t sceAudioOutOutput(int32_t handle, const void* ptr);
int32_t sceAudioOutClose(int32_t handle);
enum
{
    SCE_AUDIO_OUT_PORT_TYPE_MAIN = 0,
    SCE_AUDIO_OUT_PARAM_FORMAT_S16_STEREO = 1,
};

// ---- network ----
int sceNetInit(void);

// sockets (phone remote server)
typedef uint32_t SceNetSocklen_t;
struct SceNetSockaddr
{
    uint8_t sa_len;
    uint8_t sa_family;
    char sa_data[14];
};
struct SceNetSockaddrIn
{
    uint8_t sin_len;
    uint8_t sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    uint16_t sin_vport;
    char sin_zero[6];
};
enum
{
    SCE_NET_AF_INET = 2,
    SCE_NET_SOCK_STREAM = 1,
    SCE_NET_SOL_SOCKET = 0xffff,
    SCE_NET_SO_REUSEADDR = 0x0004,
    SCE_NET_SO_RCVTIMEO = 0x1006,
};
int sceNetSocket(const char* name, int family, int type, int protocol);
int sceNetBind(int s, const SceNetSockaddr* addr, SceNetSocklen_t addrlen);
int sceNetListen(int s, int backlog);
int sceNetAccept(int s, SceNetSockaddr* addr, SceNetSocklen_t* addrlen);
int sceNetRecv(int s, void* buf, size_t len, int flags);
int sceNetSend(int s, const void* msg, size_t len, int flags);
int sceNetSocketClose(int s);
int sceNetSetsockopt(int s, int level, int optname, const void* optval, SceNetSocklen_t optlen);
uint16_t sceNetHtons(uint16_t host16);

// network state (the console's IP address)
int sceNetCtlInit(void);
int sceNetCtlGetInfo(int code, void* info);
enum
{
    SCE_NET_CTL_INFO_IP_ADDRESS = 14,
};
int sceNetPoolCreate(const char* name, int size, int flags);
int sceSslInit(size_t poolSize);
int sceHttpInit(int libnetMemId, int libsslCtxId, size_t poolSize);

typedef int32_t (*SceHttpsCallback)(int32_t libsslCtxId, uint32_t verifyErr, void* const sslCert[], int32_t certNum, void* userArg);
int32_t sceHttpCreateTemplate(int32_t httpCtxId, const char* userAgent, int32_t httpVer, int32_t autoProxyConf);
int32_t sceHttpDeleteTemplate(int32_t templateId);
int32_t sceHttpCreateConnectionWithURL(int32_t templateId, const char* url, bool isKeepalive);
int32_t sceHttpDeleteConnection(int32_t connId);
int32_t sceHttpCreateRequestWithURL2(int32_t connId, const char* method, const char* url, uint64_t contentLength);
int32_t sceHttpDeleteRequest(int32_t reqId);
int32_t sceHttpAddRequestHeader(int32_t id, const char* name, const char* value, int32_t mode);
int32_t sceHttpSendRequest(int32_t reqId, const void* postData, size_t size);
int32_t sceHttpGetStatusCode(int32_t reqId, int32_t* statusCode);
int32_t sceHttpGetAllResponseHeaders(int32_t reqId, char** header, size_t* headerSize);
int32_t sceHttpReadData(int32_t reqId, void* data, uint32_t size);
int32_t sceHttpSetConnectTimeOut(int32_t id, uint32_t usec);
int32_t sceHttpSetRecvTimeOut(int32_t id, uint32_t usec);
int32_t sceHttpSetSendTimeOut(int32_t id, uint32_t usec);
int32_t sceHttpSetResolveTimeOut(int32_t id, uint32_t usec);
int32_t sceHttpSetAutoRedirect(int32_t id, int32_t enable);
int32_t sceHttpsDisableOption(int32_t id, uint32_t sslFlags);
int32_t sceHttpsSetSslCallback(int32_t id, SceHttpsCallback cbfunc, void* userArg);

enum
{
    SCE_HTTP_VERSION_1_1 = 2,
    SCE_HTTP_HEADER_OVERWRITE = 0,
    SCE_HTTPS_FLAG_SERVER_VERIFY = 0x01,
};

// ---- common dialog / on-screen keyboard ----
int32_t sceCommonDialogInitialize(void);

struct SceImeDialogSetting
{
    int32_t userId;
    int32_t type; // 0 = default text
    uint64_t supportedLanguages;
    int32_t enterLabel; // 2 = "Search"
    int32_t inputMethod;
    void* filter;
    uint32_t option;
    uint32_t maxTextLength;
    uint16_t* inputTextBuffer; // UTF-16
    float posx;
    float posy;
    int32_t horizontalAlignment;
    int32_t verticalAlignment;
    const uint16_t* placeholder;
    const uint16_t* title;
    int8_t reserved[16];
};
struct SceImeDialogResult
{
    int32_t endstatus; // 0 = OK, 1 = cancelled, 2 = aborted
    int8_t reserved[12];
};
int32_t sceImeDialogInit(const SceImeDialogSetting* param, void* extended);
int32_t sceImeDialogGetStatus(void); // 0 none, 1 running, 2 finished
int32_t sceImeDialogGetResult(SceImeDialogResult* result);
int32_t sceImeDialogTerm(void);

// ---- AvPlayer (hardware video decoding) ----
typedef void* SceAvPlayerHandle;

typedef void* (*SceAvPlayerAllocate)(void* p, uint32_t alignment, uint32_t size);
typedef void (*SceAvPlayerDeallocate)(void* p, void* mem);
typedef void* (*SceAvPlayerAllocateTexture)(void* p, uint32_t alignment, uint32_t size);
typedef void (*SceAvPlayerDeallocateTexture)(void* p, void* mem);
typedef int (*SceAvPlayerOpenFile)(void* p, const char* filename);
typedef int (*SceAvPlayerCloseFile)(void* p);
typedef int (*SceAvPlayerReadOffsetFile)(void* p, uint8_t* buffer, uint64_t position, uint32_t length);
typedef uint64_t (*SceAvPlayerSizeFile)(void* p);
typedef void (*SceAvPlayerEventCallback)(void* p, int32_t eventId, int32_t sourceId, void* eventData);

struct SceAvPlayerMemAllocator
{
    void* objectPointer;
    SceAvPlayerAllocate allocate;
    SceAvPlayerDeallocate deallocate;
    SceAvPlayerAllocateTexture allocateTexture;
    SceAvPlayerDeallocateTexture deallocateTexture;
};
struct SceAvPlayerFileReplacement
{
    void* objectPointer;
    SceAvPlayerOpenFile open;
    SceAvPlayerCloseFile close;
    SceAvPlayerReadOffsetFile readOffset;
    SceAvPlayerSizeFile size;
};
struct SceAvPlayerEventReplacement
{
    void* objectPointer;
    SceAvPlayerEventCallback eventCallback;
};
struct SceAvPlayerInitData
{
    SceAvPlayerMemAllocator memoryReplacement;
    SceAvPlayerFileReplacement fileReplacement;
    SceAvPlayerEventReplacement eventReplacement;
    int32_t debugLevel; // 0 none, 1 info, 2 warnings, 3 all
    uint32_t basePriority;
    int32_t numOutputVideoFrameBuffers;
    bool autoStart;
    uint8_t reserved[3];
    const char* defaultLanguage;
};

struct SceAvPlayerAudio
{
    uint16_t channelCount;
    uint8_t reserved1[2];
    uint32_t sampleRate;
    uint32_t size;
    uint8_t languageCode[4];
};
struct SceAvPlayerVideo
{
    uint32_t width;
    uint32_t height;
    float aspectRatio;
    uint8_t languageCode[4];
};
struct SceAvPlayerFrameInfo
{
    uint8_t* pData;
    uint8_t reserved[4];
    uint64_t timeStamp;
    union
    {
        SceAvPlayerAudio audio;
        SceAvPlayerVideo video;
        uint8_t raw[16];
    } details;
};

struct SceAvPlayerVideoEx
{
    uint32_t width;
    uint32_t height;
    float aspectRatio;
    uint8_t languageCode[4];
    uint32_t framerate;
    uint32_t cropLeftOffset;
    uint32_t cropRightOffset;
    uint32_t cropTopOffset;
    uint32_t cropBottomOffset;
    uint32_t pitch;
    uint8_t lumaBitDepth;
    uint8_t chromaBitDepth;
    bool videoFullRangeFlag;
    uint8_t reserved1[37];
};
struct SceAvPlayerFrameInfoEx
{
    void* pData;
    uint8_t reserved[4];
    uint64_t timeStamp;
    union
    {
        SceAvPlayerVideoEx video;
        SceAvPlayerAudio audio;
        uint8_t raw[80];
    } details;
};

struct SceAvPlayerStreamInfo
{
    uint32_t type; // 0 video, 1 audio, 2 timed text
    uint8_t reserved[4];
    union
    {
        SceAvPlayerVideo video;
        SceAvPlayerAudio audio;
        uint8_t raw[16];
    } details;
    uint64_t duration;
    uint64_t startTime;
};

enum
{
    SCE_AVPLAYER_STATE_STOP = 0x01,
    SCE_AVPLAYER_STATE_READY = 0x02,
    SCE_AVPLAYER_STATE_PLAY = 0x03,
    SCE_AVPLAYER_STATE_PAUSE = 0x04,
    SCE_AVPLAYER_STATE_BUFFERING = 0x05,
    SCE_AVPLAYER_TIMED_TEXT_DELIVERY = 0x10,
    SCE_AVPLAYER_WARNING_ID = 0x20,
    SCE_AVPLAYER_ENCRYPTION = 0x30,
    SCE_AVPLAYER_DRM_ERROR = 0x40,
};
enum
{
    SCE_AVPLAYER_VIDEO = 0,
    SCE_AVPLAYER_AUDIO = 1,
};
enum
{
    SCE_AVPLAYER_AV_SYNC_MODE_DEFAULT = 0,
    SCE_AVPLAYER_AV_SYNC_MODE_NONE = 1,
};

SceAvPlayerHandle sceAvPlayerInit(SceAvPlayerInitData* init);
int32_t sceAvPlayerAddSource(SceAvPlayerHandle h, const char* filename);
int32_t sceAvPlayerStreamCount(SceAvPlayerHandle h);
int32_t sceAvPlayerGetStreamInfo(SceAvPlayerHandle h, uint32_t streamId, SceAvPlayerStreamInfo* info);
int32_t sceAvPlayerEnableStream(SceAvPlayerHandle h, uint32_t streamId);
int32_t sceAvPlayerDisableStream(SceAvPlayerHandle h, uint32_t streamId);
int32_t sceAvPlayerStart(SceAvPlayerHandle h);
int32_t sceAvPlayerStop(SceAvPlayerHandle h);
int32_t sceAvPlayerPause(SceAvPlayerHandle h);
int32_t sceAvPlayerResume(SceAvPlayerHandle h);
int32_t sceAvPlayerClose(SceAvPlayerHandle h);
int32_t sceAvPlayerJumpToTime(SceAvPlayerHandle h, uint64_t jumpTimeMsec);
int32_t sceAvPlayerSetTrickSpeed(SceAvPlayerHandle h, int32_t trickSpeed); // percent, 100 = normal
uint64_t sceAvPlayerCurrentTime(SceAvPlayerHandle h);
bool sceAvPlayerIsActive(SceAvPlayerHandle h);
bool sceAvPlayerGetVideoDataEx(SceAvPlayerHandle h, SceAvPlayerFrameInfoEx* videoInfo);
bool sceAvPlayerGetAudioData(SceAvPlayerHandle h, SceAvPlayerFrameInfo* audioInfo);
int32_t sceAvPlayerSetAvSyncMode(SceAvPlayerHandle h, int32_t syncMode);

} // extern "C"
