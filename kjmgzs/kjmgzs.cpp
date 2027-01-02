// kjmgzs.cpp : 定义应用程序的入口点。
//

#ifndef _CRT_RAND_S
#define _CRT_RAND_S
#endif
#include <cstdlib>
#include "framework.h"
#include "kjmgzs.h"
#include "desktop.h"

#include <atomic>
#include <cwchar>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <sstream>
#include <string>
#include <vector>
#include <process.h>
#include <objidl.h>
#include <gdiplus.h>
#include <winhttp.h>
#include <shellapi.h>
#include <bcrypt.h>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "bcrypt.lib")

#define MAX_LOADSTRING 100

// 全局变量:
HINSTANCE hInst;                                // 当前实例
WCHAR szTitle[MAX_LOADSTRING];                  // 标题栏文本
WCHAR szWindowClass[MAX_LOADSTRING];            // 主窗口类名

// 此代码模块中包含的函数的前向声明:
ATOM                MyRegisterClass(HINSTANCE hInstance);
BOOL                InitInstance(HINSTANCE, int);
LRESULT CALLBACK    WndProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK    About(HWND, UINT, WPARAM, LPARAM);

namespace
{
    // 默认不内置线上部署地址或分享码；通过 --server= / KJMGZS_SERVER / exe 同目录 server.txt 配置。
    constexpr wchar_t kDefaultServerUrl[] = L"";
    constexpr wchar_t kDefaultShareCode[] = L"";
    constexpr wchar_t kAppVersion[] = L"1.3.2";
    constexpr DWORD kHttpTimeoutMs = 12000;
    constexpr DWORD kUpdateHttpTimeoutMs = 60000;
    constexpr DWORD kUpdateStartDelayMs = 5000;
    constexpr DWORD kUpdateCheckIntervalMs = 30 * 60 * 1000;
    constexpr size_t kMaxHttpBodyBytes = 4u * 1024u * 1024u;
    constexpr int kPasswordEditId = IDC_PASSWORD_EDIT;
    constexpr UINT_PTR kAnimationTimerId = 1;
    constexpr int kCaptionHeight = 44;
    constexpr int kCaptionButtonSize = 40;
    constexpr int kCaptionRightMargin = 8;
    constexpr int kCaptionButtonGap = 4;
    constexpr int kCaptionCloseGap = 12;
    constexpr int kCaptionButtonCount = 4;   // 0 关闭, 1 最大化, 2 最小化, 3 关于
    constexpr UINT_PTR kDockTimerId = 2;
    constexpr UINT_PTR kBackdropTimerId = 3;
    constexpr UINT_PTR kUpdateTimerId = 4;
    int g_hoverCaptionButton = -1;
    int g_pressedCaptionButton = -1;
    int g_hoverDock = -1;
    int g_pressedDock = -1;
    ULONGLONG g_updateLastCheck = 0;
    std::atomic<int> g_updateState{ 0 };
    std::atomic<bool> g_updateBusy{ false };
    bool g_updateDotVisible = false;
    std::mutex g_updateTextMutex;
    std::wstring g_updateVersion;
    std::wstring g_updateStatus = L"自动更新已开启";
    ULONGLONG g_dockHoverStart = 0;
    double g_dockHoverProgress = 0.0;
    bool g_dockAnimating = false;
    bool g_aboutVisible = false;
    bool g_hoverAboutClose = false;
    bool g_hoverAboutUpdate = false;
    bool g_sessionVisible = false;
    bool g_hoverAboutSession = false;
    bool g_hoverSessionClose = false;
    int g_hoverSessionSite = -1;
    bool g_hoverSessionClear = false;
    bool g_hoverSessionDone = false;
    std::wstring g_sessionStatus = L"清除后需重新登录";
    // 碎片先停留 2 秒，再依次播放合成、图片缩小和标题显现。
    constexpr ULONGLONG kFragmentDisplayDelay = 2000;   //时间
    constexpr ULONGLONG kAssemblyDuration = 2200;
    constexpr ULONGLONG kShrinkDuration = 700;
    constexpr ULONGLONG kTitleRevealDuration = 1000;
    constexpr ULONGLONG kAnimationDuration =
        kAssemblyDuration + kShrinkDuration + kTitleRevealDuration;
    constexpr ULONGLONG kCloseAnimationDuration = 3200;
    ULONGLONG g_animationStart = 0;
    ULONGLONG g_closeAnimationStart = 0;
    HWND g_mainWindow = nullptr;
    HWND g_animationWindow = nullptr;
    bool g_closeAnimationActive = false;
    bool g_closeHarmonyParticles = false;
    int g_closeEffectMode = 0;   // 0 随机, 1 当前横扫粒子, 2 鸿蒙上浮粒子
    BYTE g_closeAnimationOpacity = 255;
    Gdiplus::Image* g_picture = nullptr;
    Gdiplus::Image* g_closeSnapshot = nullptr;
    constexpr std::uint32_t kCloseParticleColor = 0xff48a8ffu;
    int g_closeOriginX = 0;
    int g_closeOriginY = 0;
    Gdiplus::Image* g_background = nullptr;
    IStream* g_backgroundStream = nullptr;
    IStream* g_pictureStream = nullptr;
    HINTERNET g_httpSession = nullptr;
    HDC g_layeredDc = nullptr;
    HBITMAP g_layeredBitmap = nullptr;
    HGDIOBJ g_previousLayeredBitmap = nullptr;
    void* g_layeredPixels = nullptr;
    int g_layeredWidth = 0;
    int g_layeredHeight = 0;

    // 主窗口双缓冲与背景层缓存：避免每次重绘重新分配全屏位图、重算全屏渐变/网格/星点。
    HDC g_mainBufferDc = nullptr;
    HBITMAP g_mainBufferBitmap = nullptr;
    HGDIOBJ g_previousMainBitmap = nullptr;
    int g_mainBufferWidth = 0;
    int g_mainBufferHeight = 0;
    std::unique_ptr<Gdiplus::Bitmap> g_backdropCache;
    ULONGLONG g_backdropCacheTime = 0;
    int g_backdropCacheWidth = 0;
    int g_backdropCacheHeight = 0;

    struct ServerConfig
    {
        std::wstring host;
        INTERNET_PORT port = 443;
        bool secure = true;
        std::wstring basePath = L"/";
        std::wstring shareCode;
    };

    struct HttpResult
    {
        DWORD status = 0;
        std::vector<BYTE> body;
        std::wstring etag;
    };

    struct ContentMeta
    {
        std::wstring name;
        std::wstring sha256;
    };

    enum class VerifyResult
    {
        Verified,
        WrongPassword,
        RateLimited,
        NetworkError
    };

    enum class UpdateState
    {
        Idle = 0,
        Checking = 1,
        Available = 2,
        Downloading = 3,
        Applying = 4,
        UpToDate = 5,
        Failed = 6
    };

    ServerConfig g_serverConfig;

    std::wstring ToLowerAscii(std::wstring value)
    {
        for (wchar_t& ch : value)
        {
            if (ch >= L'A' && ch <= L'Z')
            {
                ch = static_cast<wchar_t>(ch - L'A' + L'a');
            }
        }
        return value;
    }

    std::string ToUtf8(const std::wstring& value)
    {
        if (value.empty()) return {};
        const int size = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (size <= 0) return {};
        std::string result(static_cast<size_t>(size - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, &result[0], size, nullptr, nullptr);
        return result;
    }

    std::wstring FromUtf8(const std::string& value)
    {
        if (value.empty()) return {};
        const int size = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, nullptr, 0);
        if (size <= 0) return {};
        std::wstring result(static_cast<size_t>(size - 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, &result[0], size);
        return result;
    }

    std::wstring GetExeDirectory()
    {
        wchar_t modulePath[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
        std::wstring path(modulePath, length);
        const std::wstring::size_type separator = path.find_last_of(L"\\/");
        if (separator != std::wstring::npos)
        {
            path.resize(separator + 1);
        }
        return path;
    }

    std::wstring GetCacheDirectory()
    {
        wchar_t localAppData[MAX_PATH] = {};
        const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
        std::wstring dir = (length > 0 && length < MAX_PATH)
            ? std::wstring(localAppData, length) : GetExeDirectory();
        dir += L"\\kjmgzs";
        CreateDirectoryW(dir.c_str(), nullptr);
        dir += L"\\cache";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\";
    }

    bool ReadFileBytes(const std::wstring& path, std::vector<BYTE>& bytes)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file) return false;
        file.seekg(0, std::ios::end);
        const std::streamoff size = file.tellg();
        if (size < 0 || size > static_cast<std::streamoff>(kMaxHttpBodyBytes)) return false;
        file.seekg(0, std::ios::beg);
        bytes.resize(static_cast<size_t>(size));
        if (size == 0) return true;
        return file.read(reinterpret_cast<char*>(bytes.data()), size).good();
    }

    bool WriteFileBytes(const std::wstring& path, const std::vector<BYTE>& bytes)
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file) return false;
        if (!bytes.empty())
        {
            file.write(reinterpret_cast<const char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size()));
        }
        return file.good();
    }

    std::wstring ReadTextFile(const std::wstring& path)
    {
        std::vector<BYTE> bytes;
        if (!ReadFileBytes(path, bytes) || bytes.empty()) return {};
        return FromUtf8(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }

    bool WriteTextFile(const std::wstring& path, const std::wstring& text)
    {
        const std::string utf8 = ToUtf8(text);
        std::vector<BYTE> bytes(utf8.begin(), utf8.end());
        return WriteFileBytes(path, bytes);
    }

    bool ParseServerUrl(const std::wstring& url, ServerConfig& config)
    {
        const size_t schemeEnd = url.find(L"://");
        if (schemeEnd == std::wstring::npos) return false;
        const std::wstring scheme = ToLowerAscii(url.substr(0, schemeEnd));
        if (scheme != L"https" && scheme != L"http") return false;
        config.secure = (scheme == L"https");
        config.port = config.secure ? 443 : 80;
        const size_t hostStart = schemeEnd + 3;
        size_t hostEnd = url.find_first_of(L"/:", hostStart);
        if (hostEnd == std::wstring::npos) hostEnd = url.size();
        config.host = url.substr(hostStart, hostEnd - hostStart);
        if (config.host.empty()) return false;

        if (hostEnd < url.size() && url[hostEnd] == L':')
        {
            const size_t portEnd = url.find(L'/', hostEnd + 1);
            const std::wstring portText = url.substr(hostEnd + 1,
                portEnd == std::wstring::npos ? std::wstring::npos : portEnd - hostEnd - 1);
            if (portText.empty()) return false;
            unsigned long parsed = 0;
            for (wchar_t ch : portText)
            {
                if (ch < L'0' || ch > L'9') return false;
                parsed = parsed * 10 + static_cast<unsigned long>(ch - L'0');
                if (parsed > 65535u) return false;
            }
            config.port = static_cast<INTERNET_PORT>(parsed);
            hostEnd = portEnd == std::wstring::npos ? url.size() : portEnd;
        }

        if (hostEnd < url.size())
        {
            config.basePath = url.substr(hostEnd);
            if (config.basePath.empty() || config.basePath.front() != L'/')
            {
                config.basePath.insert(config.basePath.begin(), L'/');
            }
            if (config.basePath.back() != L'/')
            {
                config.basePath.push_back(L'/');
            }
        }
        else
        {
            config.basePath = L"/";
        }
        return true;
    }

    ServerConfig LoadServerConfig(int argc, wchar_t** argv)
    {
        ServerConfig config;
        ParseServerUrl(kDefaultServerUrl, config);
        config.shareCode = kDefaultShareCode;

        std::wstring serverUrl;
        std::wstring shareCode;
        for (int index = 1; index < argc; ++index)
        {
            const std::wstring arg(argv[index]);
            if (arg.rfind(L"--server=", 0) == 0) serverUrl = arg.substr(9);
            else if (arg.rfind(L"--sharecode=", 0) == 0) shareCode = arg.substr(12);
        }
        if (serverUrl.empty())
        {
            wchar_t envUrl[1024] = {};
            GetEnvironmentVariableW(L"KJMGZS_SERVER", envUrl, 1024);
            serverUrl = envUrl;
        }
        if (shareCode.empty())
        {
            wchar_t envCode[256] = {};
            GetEnvironmentVariableW(L"KJMGZS_SHARECODE", envCode, 256);
            shareCode = envCode;
        }

        const std::wstring configText = ReadTextFile(GetExeDirectory() + L"server.txt");
        if (!configText.empty())
        {
            std::wistringstream stream(configText);
            std::wstring line;
            while (std::getline(stream, line))
            {
                while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n'))
                {
                    line.pop_back();
                }
                if (line.empty() || line.front() == L'#') continue;
                if (line.rfind(L"server=", 0) == 0)
                {
                    if (serverUrl.empty()) serverUrl = line.substr(7);
                }
                else if (line.rfind(L"sharecode=", 0) == 0)
                {
                    if (shareCode.empty()) shareCode = line.substr(10);
                }
                else if (serverUrl.empty()
                    && (line.rfind(L"http://", 0) == 0 || line.rfind(L"https://", 0) == 0))
                {
                    serverUrl = line;
                }
            }
        }

        if (!serverUrl.empty())
        {
            const size_t query = serverUrl.find(L'?');
            if (query != std::wstring::npos)
            {
                const std::wstring tail = serverUrl.substr(query + 1);
                const size_t pos = tail.find(L"sharecode=");
                if (pos != std::wstring::npos)
                {
                    std::wstring extracted = tail.substr(pos + 10);
                    const size_t amp = extracted.find(L'&');
                    if (amp != std::wstring::npos) extracted.resize(amp);
                    if (shareCode.empty()) shareCode = extracted;
                }
                serverUrl.resize(query);
            }
            ServerConfig parsed;
            if (ParseServerUrl(serverUrl, parsed)) config = parsed;
        }
        config.shareCode = shareCode;
        return config;
    }

    std::wstring BuildApiPath(const ServerConfig& config, const std::wstring& apiPath)
    {
        std::wstring relative = apiPath;
        while (!relative.empty() && relative.front() == L'/')
        {
            relative.erase(relative.begin());
        }
        std::wstring full = config.basePath + relative;
        if (!config.shareCode.empty())
        {
            full += (full.find(L'?') == std::wstring::npos) ? L"?sharecode=" : L"&sharecode=";
            full += config.shareCode;
        }
        return full;
    }

    bool HttpRequest(HINTERNET session, const ServerConfig& config,
        const std::wstring& method, const std::wstring& apiPath,
        const std::string& requestBody, HttpResult& result,
        DWORD timeoutMs = kHttpTimeoutMs)
    {
        result = HttpResult{};
        HINTERNET connection = WinHttpConnect(session, config.host.c_str(), config.port, 0);
        if (connection == nullptr) return false;
        HINTERNET request = WinHttpOpenRequest(connection, method.c_str(),
            BuildApiPath(config, apiPath).c_str(), nullptr, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES, config.secure ? WINHTTP_FLAG_SECURE : 0);
        if (request == nullptr)
        {
            WinHttpCloseHandle(connection);
            return false;
        }

        DWORD timeout = timeoutMs;
        WinHttpSetOption(request, WINHTTP_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
        WinHttpSetOption(request, WINHTTP_OPTION_SEND_TIMEOUT, &timeout, sizeof(timeout));
        WinHttpSetOption(request, WINHTTP_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));

        const wchar_t* headers = WINHTTP_NO_ADDITIONAL_HEADERS;
        DWORD headerLength = 0;
        const std::wstring jsonHeader = L"Content-Type: application/json; charset=utf-8\r\n";
        if (!requestBody.empty())
        {
            headers = jsonHeader.c_str();
            headerLength = static_cast<DWORD>(jsonHeader.length());
        }

        LPVOID requestData = requestBody.empty()
            ? WINHTTP_NO_REQUEST_DATA
            : static_cast<LPVOID>(const_cast<char*>(requestBody.data()));
        bool ok = WinHttpSendRequest(request, headers, headerLength,
            requestData, static_cast<DWORD>(requestBody.size()),
            static_cast<DWORD>(requestBody.size()), 0);
        if (ok) ok = WinHttpReceiveResponse(request, nullptr);
        if (ok)
        {
            DWORD status = 0;
            DWORD bufferLength = sizeof(status);
            if (WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &bufferLength, WINHTTP_NO_HEADER_INDEX))
            {
                result.status = status;
            }
            wchar_t etagBuffer[128] = {};
            DWORD etagLength = sizeof(etagBuffer);
            if (WinHttpQueryHeaders(request, WINHTTP_QUERY_ETAG, WINHTTP_HEADER_NAME_BY_INDEX,
                etagBuffer, &etagLength, WINHTTP_NO_HEADER_INDEX))
            {
                result.etag.assign(etagBuffer, etagLength / sizeof(wchar_t));
                while (!result.etag.empty() && result.etag.back() == L'\0')
                {
                    result.etag.pop_back();
                }
            }
            while (ok)
            {
                DWORD available = 0;
                if (!WinHttpQueryDataAvailable(request, &available))
                {
                    ok = false;
                    break;
                }
                if (available == 0) break;
                if (available > kMaxHttpBodyBytes - result.body.size())
                {
                    ok = false;
                    break;
                }
                const size_t offset = result.body.size();
                result.body.resize(offset + available);
                DWORD read = 0;
                if (!WinHttpReadData(request, result.body.data() + offset, available, &read))
                {
                    ok = false;
                    break;
                }
                result.body.resize(offset + read);
                if (read == 0) break;
            }
        }
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connection);
        return ok;
    }

    std::string ExtractJsonString(const std::string& json, size_t quoteIndex)
    {
        std::string value;
        for (size_t index = quoteIndex + 1; index < json.size(); ++index)
        {
            if (json[index] == '\\' && index + 1 < json.size())
            {
                value.push_back(json[++index]);
                continue;
            }
            if (json[index] == '"') break;
            value.push_back(json[index]);
        }
        return value;
    }

    bool FetchContentInfo(HINTERNET session, const ServerConfig& config,
        std::vector<ContentMeta>& result)
    {
        HttpResult response;
        if (!HttpRequest(session, config, L"GET", L"/api/info", "", response)
            || response.status != 200)
        {
            return false;
        }
        const std::string json(reinterpret_cast<const char*>(response.body.data()),
            response.body.size());
        const size_t listKey = json.find("\"content\"");
        if (listKey == std::string::npos) return false;
        const size_t arrayStart = json.find('[', listKey);
        const size_t arrayEnd = arrayStart == std::string::npos
            ? std::string::npos : json.find(']', arrayStart);
        if (arrayStart == std::string::npos || arrayEnd == std::string::npos) return false;
        const std::string list = json.substr(arrayStart + 1, arrayEnd - arrayStart - 1);
        size_t cursor = 0;
        while (cursor < list.size())
        {
            const size_t objectStart = list.find('{', cursor);
            const size_t objectEnd = objectStart == std::string::npos
                ? std::string::npos : list.find('}', objectStart);
            if (objectStart == std::string::npos || objectEnd == std::string::npos) break;
            const std::string object = list.substr(objectStart, objectEnd - objectStart);
            ContentMeta meta;
            const size_t nameKey = object.find("\"name\"");
            if (nameKey != std::string::npos)
            {
                const size_t quote = object.find('"', nameKey + 6);
                if (quote != std::string::npos)
                {
                    meta.name = FromUtf8(ExtractJsonString(object, quote));
                }
            }
            const size_t shaKey = object.find("\"sha256\"");
            if (shaKey != std::string::npos)
            {
                const size_t quote = object.find('"', shaKey + 8);
                if (quote != std::string::npos)
                {
                    meta.sha256 = ToLowerAscii(FromUtf8(ExtractJsonString(object, quote)));
                }
            }
            if (!meta.name.empty()) result.push_back(meta);
            cursor = objectEnd + 1;
        }
        return !result.empty();
    }

    bool LoadImageFromBytes(const std::vector<BYTE>& bytes,
        Gdiplus::Image*& image, IStream*& stream)
    {
        if (bytes.empty()) return false;
        HGLOBAL buffer = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
        if (buffer == nullptr) return false;
        void* locked = GlobalLock(buffer);
        if (locked == nullptr)
        {
            GlobalFree(buffer);
            return false;
        }
        std::memcpy(locked, bytes.data(), bytes.size());
        GlobalUnlock(buffer);
        if (FAILED(CreateStreamOnHGlobal(buffer, TRUE, &stream)))
        {
            GlobalFree(buffer);
            return false;
        }
        image = Gdiplus::Image::FromStream(stream, FALSE);
        if (image == nullptr || image->GetLastStatus() != Gdiplus::Ok)
        {
            delete image;
            image = nullptr;
            stream->Release();
            stream = nullptr;
            return false;
        }
        return true;
    }

    bool LoadContentImage(HINTERNET session, const ServerConfig& config,
        const std::wstring& name, const std::wstring& expectedSha,
        Gdiplus::Image*& image, IStream*& stream)
    {
        const std::wstring cachePath = GetCacheDirectory() + name;
        const std::wstring shaPath = cachePath + L".sha256";
        const std::wstring cachedSha = ToLowerAscii(ReadTextFile(shaPath));

        std::vector<BYTE> bytes;
        if (expectedSha.empty() || cachedSha == expectedSha)
        {
            if (ReadFileBytes(cachePath, bytes) && LoadImageFromBytes(bytes, image, stream))
            {
                return true;
            }
            bytes.clear();
        }

        HttpResult response;
        if (HttpRequest(session, config, L"GET", L"/api/content/" + name, "", response)
            && response.status == 200 && !response.body.empty()
            && LoadImageFromBytes(response.body, image, stream))
        {
            WriteFileBytes(cachePath, response.body);
            std::wstring shaToCache = expectedSha;
            if (shaToCache.empty())
            {
                shaToCache = response.etag;
                while (!shaToCache.empty() && (shaToCache.front() == L'"' || shaToCache.front() == L'\''))
                {
                    shaToCache.erase(shaToCache.begin());
                }
                while (!shaToCache.empty() && (shaToCache.back() == L'"' || shaToCache.back() == L'\''))
                {
                    shaToCache.pop_back();
                }
            }
            WriteTextFile(shaPath, shaToCache);
            return true;
        }

        // 后端暂时不可达时允许使用已有缓存
        if (ReadFileBytes(cachePath, bytes) && LoadImageFromBytes(bytes, image, stream))
        {
            return true;
        }
        return false;
    }

    std::string EscapeJson(const std::wstring& value)
    {
        const std::string utf8 = ToUtf8(value);
        std::string escaped;
        for (unsigned char ch : utf8)
        {
            switch (ch)
            {
            case '"': escaped += "\\\""; break;
            case '\\': escaped += "\\\\"; break;
            case '\b': escaped += "\\b"; break;
            case '\f': escaped += "\\f"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default:
                if (ch < 0x20)
                {
                    char buffer[8] = {};
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", ch);
                    escaped += buffer;
                }
                else
                {
                    escaped.push_back(static_cast<char>(ch));
                }
                break;
            }
        }
        return escaped;
    }

    VerifyResult VerifyPasswordOnline(HINTERNET session, const ServerConfig& config,
        const std::wstring& password)
    {
        const std::string body = "{\"password\":\"" + EscapeJson(password) + "\"}";
        HttpResult response;
        if (!HttpRequest(session, config, L"POST", L"/api/verify", body, response))
        {
            return VerifyResult::NetworkError;
        }
        if (response.status == 200)
        {
            const std::string json(reinterpret_cast<const char*>(response.body.data()),
                response.body.size());
            if (json.find("\"ok\":true") != std::string::npos
                || json.find("\"ok\": true") != std::string::npos)
            {
                return VerifyResult::Verified;
            }
            return VerifyResult::NetworkError;
        }
        if (response.status == 429) return VerifyResult::RateLimited;
        if (response.status == 401) return VerifyResult::WrongPassword;
        return VerifyResult::NetworkError;
    }

    std::string ExtractJsonField(const std::string& json, const char* key)
    {
        const std::string needle = std::string("\"") + key + "\"";
        const size_t keyPos = json.find(needle);
        if (keyPos == std::string::npos) return {};
        const size_t colon = json.find(':', keyPos + needle.size());
        if (colon == std::string::npos) return {};
        const size_t quote = json.find('"', colon + 1);
        if (quote == std::string::npos || quote - colon > 8) return {};
        return ExtractJsonString(json, quote);
    }

    bool IsNewerVersion(const std::wstring& remote, const std::wstring& local)
    {
        auto parse = [](const std::wstring& text, int parts[4]) {
            for (int index = 0; index < 4; ++index) parts[index] = 0;
            size_t cursor = 0;
            for (int index = 0; index < 4 && cursor < text.size(); ++index)
            {
                int value = 0;
                bool digits = false;
                while (cursor < text.size() && text[cursor] >= L'0' && text[cursor] <= L'9')
                {
                    value = value * 10 + (text[cursor] - L'0');
                    ++cursor;
                    digits = true;
                }
                if (!digits) return false;
                parts[index] = value;
                if (cursor < text.size() && text[cursor] == L'.') ++cursor;
            }
            return true;
        };
        int remoteParts[4] = {};
        int localParts[4] = {};
        if (!parse(remote, remoteParts) || !parse(local, localParts)) return false;
        for (int index = 0; index < 4; ++index)
        {
            if (remoteParts[index] != localParts[index])
            {
                return remoteParts[index] > localParts[index];
            }
        }
        return false;
    }

    std::wstring Sha256Hex(const std::vector<BYTE>& bytes)
    {
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0)))
        {
            return {};
        }
        if (!BCRYPT_SUCCESS(BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0)))
        {
            BCryptCloseAlgorithmProvider(algorithm, 0);
            return {};
        }
        BYTE digest[32] = {};
        const bool ok = BCRYPT_SUCCESS(BCryptHashData(hash,
            const_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()), 0))
            && BCRYPT_SUCCESS(BCryptFinishHash(hash, digest, sizeof(digest), 0));
        BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(algorithm, 0);
        if (!ok) return {};
        static const wchar_t* hex = L"0123456789abcdef";
        std::wstring result;
        result.reserve(64);
        for (BYTE value : digest)
        {
            result.push_back(hex[value >> 4]);
            result.push_back(hex[value & 0x0f]);
        }
        return result;
    }

    std::wstring EscapePowerShellLiteral(const std::wstring& value)
    {
        std::wstring escaped;
        for (wchar_t ch : value)
        {
            if (ch == L'\'') escaped += L"''";
            else escaped.push_back(ch);
        }
        return escaped;
    }

    bool WriteTextFileWithBom(const std::wstring& path, const std::wstring& text)
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file) return false;
        const char bom[] = { '\xEF', '\xBB', '\xBF' };
        file.write(bom, sizeof(bom));
        const std::string utf8 = ToUtf8(text);
        file.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
        return file.good();
    }

    void SetUpdateStatus(UpdateState state, const std::wstring& version = {},
        const std::wstring& detail = {})
    {
        g_updateState.store(static_cast<int>(state));
        g_updateDotVisible = (state == UpdateState::Available
            || state == UpdateState::Downloading || state == UpdateState::Applying);
        std::lock_guard<std::mutex> lock(g_updateTextMutex);
        g_updateVersion = version;
        switch (state)
        {
        case UpdateState::Checking:
            g_updateStatus = L"正在检查更新...";
            break;
        case UpdateState::Available:
            g_updateStatus = L"发现新版本 " + version + L"，准备更新";
            break;
        case UpdateState::Downloading:
            g_updateStatus = L"正在下载新版本 " + version;
            break;
        case UpdateState::Applying:
            g_updateStatus = L"正在安装更新并重启...";
            break;
        case UpdateState::UpToDate:
            g_updateStatus = L"已是最新版本";
            break;
        case UpdateState::Failed:
            g_updateStatus = detail.empty() ? L"更新失败，可点击重试" : detail;
            break;
        default:
            g_updateStatus = L"自动更新已开启";
            break;
        }
    }

    std::wstring GetUpdateStatusText()
    {
        std::lock_guard<std::mutex> lock(g_updateTextMutex);
        return g_updateStatus;
    }

    bool LaunchHiddenUpdater(const std::wstring& scriptPath)
    {
        std::wstring command = L"powershell.exe -NoProfile -ExecutionPolicy Bypass "
            L"-WindowStyle Hidden -File \"" + scriptPath + L"\"";
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION process = {};
        const BOOL created = CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
        if (!created) return false;
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return true;
    }

    unsigned __stdcall AutoUpdateThreadProc(void*)
    {
        SetUpdateStatus(UpdateState::Checking);
        HttpResult updateResponse;
        const bool checked = HttpRequest(g_httpSession, g_serverConfig, L"GET",
            L"/api/update", "", updateResponse, kUpdateHttpTimeoutMs);
        if (!checked || updateResponse.status != 200)
        {
            SetUpdateStatus(UpdateState::Failed, L"无法连接更新服务，可点击重试");
            return 0;
        }
        const std::string updateJson(reinterpret_cast<const char*>(updateResponse.body.data()),
            updateResponse.body.size());
        if (updateJson.find("\"ok\":true") == std::string::npos
            && updateJson.find("\"ok\": true") == std::string::npos)
        {
            SetUpdateStatus(UpdateState::UpToDate);
            return 0;
        }
        const std::wstring remoteVersion = FromUtf8(ExtractJsonField(updateJson, "version"));
        const std::wstring remoteUrl = FromUtf8(ExtractJsonField(updateJson, "url"));
        const std::wstring remoteSha = ToLowerAscii(FromUtf8(ExtractJsonField(updateJson, "sha256")));
        if (!IsNewerVersion(remoteVersion, kAppVersion))
        {
            SetUpdateStatus(UpdateState::UpToDate);
            return 0;
        }
        if (remoteUrl.empty() || remoteSha.size() != 64)
        {
            SetUpdateStatus(UpdateState::Failed, L"更新信息不完整，可点击重试");
            return 0;
        }
        SetUpdateStatus(UpdateState::Available, remoteVersion);
        HttpResult packageResponse;
        const bool downloaded = HttpRequest(g_httpSession, g_serverConfig, L"GET",
            remoteUrl, "", packageResponse, kUpdateHttpTimeoutMs);
        if (!downloaded || packageResponse.status != 200 || packageResponse.body.empty())
        {
            SetUpdateStatus(UpdateState::Failed, L"更新包下载失败，可点击重试");
            return 0;
        }
        SetUpdateStatus(UpdateState::Downloading, remoteVersion);
        if (ToLowerAscii(Sha256Hex(packageResponse.body)) != remoteSha)
        {
            SetUpdateStatus(UpdateState::Failed, L"更新包校验失败，可点击重试");
            return 0;
        }
        const std::wstring updateDir = GetCacheDirectory() + L"update\\";
        CreateDirectoryW(updateDir.c_str(), nullptr);
        const std::wstring zipPath = updateDir + L"kjmgzs-update.zip";
        const std::wstring scriptPath = updateDir + L"apply-update.ps1";
        if (!WriteFileBytes(zipPath, packageResponse.body))
        {
            SetUpdateStatus(UpdateState::Failed, L"更新包写入失败，可点击重试");
            return 0;
        }
        wchar_t exePath[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        const std::wstring script =
            L"$ErrorActionPreference = 'Stop'\r\n"
            L"$target = '" + EscapePowerShellLiteral(std::wstring(exePath)) + L"'\r\n"
            L"$zip = '" + EscapePowerShellLiteral(zipPath) + L"'\r\n"
            L"$waitPid = " + std::to_wstring(GetCurrentProcessId()) + L"\r\n"
            L"for ($i = 0; $i -lt 120; $i++) {\r\n"
            L"    if (-not (Get-Process -Id $waitPid -ErrorAction SilentlyContinue)) { break }\r\n"
            L"    Start-Sleep -Milliseconds 500\r\n"
            L"}\r\n"
            L"$dir = Split-Path -Parent $target\r\n"
            L"Expand-Archive -LiteralPath $zip -DestinationPath $dir -Force\r\n"
            L"Remove-Item -LiteralPath $zip -Force -ErrorAction SilentlyContinue\r\n"
            L"Start-Process -FilePath $target\r\n";
        if (!WriteTextFileWithBom(scriptPath, script) || !LaunchHiddenUpdater(scriptPath))
        {
            SetUpdateStatus(UpdateState::Failed, L"无法启动更新程序，可点击重试");
            return 0;
        }
        SetUpdateStatus(UpdateState::Applying, remoteVersion);
        if (g_mainWindow != nullptr)
        {
            PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
        }
        else
        {
            PostQuitMessage(0);
        }
        return 0;
    }

    void StartAutoUpdateCheck(bool manual)
    {
        if (g_closeAnimationActive || g_updateBusy.exchange(true)) return;
        g_updateLastCheck = GetTickCount64();
        if (manual) SetUpdateStatus(UpdateState::Checking);
        const uintptr_t thread = _beginthreadex(nullptr, 0, AutoUpdateThreadProc, nullptr, 0, nullptr);
        if (thread == 0)
        {
            g_updateBusy.store(false);
            SetUpdateStatus(UpdateState::Failed);
            return;
        }
        CloseHandle(reinterpret_cast<HANDLE>(thread));
    }

    void AddRoundedRectPath(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& rect, float radius)
    {
        const float diameter = radius * 2.0f;
        path.AddArc(rect.X, rect.Y, diameter, diameter, 180.0f, 90.0f);
        path.AddArc(rect.X + rect.Width - diameter, rect.Y, diameter, diameter, 270.0f, 90.0f);
        path.AddArc(rect.X + rect.Width - diameter, rect.Y + rect.Height - diameter,
            diameter, diameter, 0.0f, 90.0f);
        path.AddArc(rect.X, rect.Y + rect.Height - diameter, diameter, diameter, 90.0f, 90.0f);
        path.CloseFigure();
    }

    const Gdiplus::Font&  MakeFont(float size, Gdiplus::FontStyle style,
        const wchar_t* preferred, const wchar_t* fallback)
    {
        // GDI+ 字体创建开销很高，主窗口每秒重绘多次时不能逐帧构造。
        // 动态尺寸（Dock 悬停缩放）量化到 0.5px，缓存上限防止无限增长。
        const float quantizedSize = static_cast<float>(static_cast<int>(size * 2.0f + 0.5f)) / 2.0f;
        struct FontKey
        {
            int sizeHalf;
            int style;
            std::wstring preferred;
            std::wstring fallback;
            bool operator<(const FontKey& other) const
            {
                if (sizeHalf != other.sizeHalf) return sizeHalf < other.sizeHalf;
                if (style != other.style) return style < other.style;
                if (preferred != other.preferred) return preferred < other.preferred;
                return fallback < other.fallback;
            }
        };
        static std::map<FontKey, std::unique_ptr<Gdiplus::Font>> cache;
        if (cache.size() > 96) cache.clear();
        const FontKey key{ static_cast<int>(quantizedSize * 2.0f),
            static_cast<int>(style), preferred, fallback };
        auto it = cache.find(key);
        if (it != cache.end()) return *it->second;

        std::unique_ptr<Gdiplus::Font> font;
        Gdiplus::FontFamily family(preferred);
        if (family.GetLastStatus() == Gdiplus::Ok && family.IsAvailable())
        {
            font.reset(new Gdiplus::Font(&family, quantizedSize, style, Gdiplus::UnitPixel));
        }
        else
        {
            Gdiplus::FontFamily spare(fallback);
            font.reset(new Gdiplus::Font(&spare, quantizedSize, style, Gdiplus::UnitPixel));
        }
        return *cache.emplace(key, std::move(font)).first->second;
    }

    RECT GetCaptionButtonRect(int button, int clientWidth)
    {
        int right = clientWidth - kCaptionRightMargin;
        for (int index = 0; index < button; ++index)
        {
            right -= kCaptionButtonSize;
            right -= index == 0 ? kCaptionCloseGap : kCaptionButtonGap;
        }
        return RECT{ right - kCaptionButtonSize, 0, right, kCaptionHeight };
    }

    int HitTestCaptionButton(int x, int y, int clientWidth)
    {
        if (y < 0 || y >= kCaptionHeight)
        {
            return -1;
        }
        for (int button = 0; button < kCaptionButtonCount; ++button)
        {
            const RECT rect = GetCaptionButtonRect(button, clientWidth);
            if (x >= rect.left && x < rect.right)
            {
                return button;
            }
        }
        return -1;
    }

    void DrawCaptionButtons(Gdiplus::Graphics& graphics, HWND hWnd, int clientWidth)
    {
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

        // 半透明磨砂标题栏 + 底部分隔线
        Gdiplus::SolidBrush captionBrush(Gdiplus::Color(240, 14, 17, 23));
        graphics.FillRectangle(&captionBrush, 0.0f, 0.0f,
            static_cast<Gdiplus::REAL>(clientWidth), static_cast<Gdiplus::REAL>(kCaptionHeight));
        Gdiplus::Pen divider(Gdiplus::Color(28, 255, 255, 255), 1.0f);
        graphics.DrawLine(&divider, 0.0f, kCaptionHeight - 0.5f,
            static_cast<Gdiplus::REAL>(clientWidth), kCaptionHeight - 0.5f);

        // 品牌小图标：蓝色渐变圆角块 + 白色斜光
        const Gdiplus::RectF brandRect(14.0f, 10.0f, 24.0f, 24.0f);
        Gdiplus::GraphicsPath brandPath;
        AddRoundedRectPath(brandPath, brandRect, 6.0f);
        Gdiplus::LinearGradientBrush brandBrush(brandRect,
            Gdiplus::Color(255, 20, 145, 225), Gdiplus::Color(255, 98, 232, 255), 90.0f);
        graphics.FillPath(&brandBrush, &brandPath);
        Gdiplus::SolidBrush sparkBrush(Gdiplus::Color(235, 255, 255, 255));
        Gdiplus::PointF spark[] = {
            { 27.0f, 15.0f }, { 30.0f, 15.0f }, { 24.0f, 29.0f }, { 21.0f, 29.0f }
        };
        graphics.FillPolygon(&sparkBrush, spark, 4);
        Gdiplus::SolidBrush sparkDot(Gdiplus::Color(220, 255, 255, 255));
        graphics.FillEllipse(&sparkDot, 18.0f, 17.0f, 5.0f, 4.0f);
        graphics.FillEllipse(&sparkDot, 28.0f, 23.0f, 5.0f, 4.0f);

        const Gdiplus::Font& titleFont = MakeFont(17.0f, Gdiplus::FontStyleBold,
            L"Microsoft YaHei UI", L"SimHei");
        Gdiplus::SolidBrush titleBrush(Gdiplus::Color(255, 230, 234, 240));
        Gdiplus::StringFormat titleFormat;
        titleFormat.SetAlignment(Gdiplus::StringAlignmentNear);
        titleFormat.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        graphics.DrawString(L"科技喵工作室", 6, &titleFont,
            Gdiplus::RectF(46.0f, 0.0f, static_cast<Gdiplus::REAL>(clientWidth - 200),
                static_cast<Gdiplus::REAL>(kCaptionHeight)),
            &titleFormat, &titleBrush);

        for (int button = 0; button < kCaptionButtonCount; ++button)
        {
            const RECT buttonRect = GetCaptionButtonRect(button, clientWidth);
            const Gdiplus::RectF buttonBounds(
                static_cast<Gdiplus::REAL>(buttonRect.left) + 2.0f, 4.0f,
                static_cast<Gdiplus::REAL>(buttonRect.right - buttonRect.left) - 4.0f,
                static_cast<Gdiplus::REAL>(kCaptionHeight) - 8.0f);
            const bool hovered = button == g_hoverCaptionButton;
            const bool pressed = button == g_pressedCaptionButton;
            const bool isClose = button == 0;
            if (hovered || pressed)
            {
                Gdiplus::GraphicsPath hoverPath;
                AddRoundedRectPath(hoverPath, buttonBounds, 7.0f);
                Gdiplus::Color hoverColor = isClose
                    ? (pressed ? Gdiplus::Color(240, 255, 95, 87) : Gdiplus::Color(225, 232, 74, 70))
                    : (pressed ? Gdiplus::Color(115, 28, 190, 210) : Gdiplus::Color(75, 38, 155, 180));
                Gdiplus::SolidBrush hoverBrush(hoverColor);
                graphics.FillPath(&hoverBrush, &hoverPath);
            }

            const float centerX = (buttonBounds.X + buttonBounds.Width / 2.0f);
            const float centerY = (buttonBounds.Y + buttonBounds.Height / 2.0f);
            const Gdiplus::Color iconColor = (isClose && (hovered || pressed))
                ? Gdiplus::Color(255, 255, 255, 255) : Gdiplus::Color(255, 165, 174, 188);
            Gdiplus::Pen iconPen(iconColor, 1.6f);
            if (isClose)
            {
                graphics.DrawLine(&iconPen, centerX - 5.0f, centerY - 5.0f,
                    centerX + 5.0f, centerY + 5.0f);
                graphics.DrawLine(&iconPen, centerX + 5.0f, centerY - 5.0f,
                    centerX - 5.0f, centerY + 5.0f);
            }
            else if (button == 1 && IsZoomed(hWnd))
            {
                graphics.DrawRectangle(&iconPen, centerX - 4.0f, centerY - 3.0f, 9.0f, 8.0f);
                graphics.DrawLine(&iconPen, centerX - 6.0f, centerY - 3.0f,
                    centerX - 6.0f, centerY + 5.0f);
                graphics.DrawLine(&iconPen, centerX - 6.0f, centerY + 5.0f,
                    centerX + 2.0f, centerY + 5.0f);
            }
            else if (button == 1)
            {
                graphics.DrawRectangle(&iconPen, centerX - 5.0f, centerY - 5.0f, 10.0f, 10.0f);
            }
            else if (button == 2)
            {
                graphics.DrawLine(&iconPen, centerX - 5.0f, centerY + 4.0f,
                    centerX + 5.0f, centerY + 4.0f);
            }
            else
            {
                const Gdiplus::Font& aboutFont = MakeFont(15.0f, Gdiplus::FontStyleBold,
                    L"Segoe UI", L"Arial");
                Gdiplus::SolidBrush aboutBrush(iconColor);
                Gdiplus::StringFormat aboutFormat;
                aboutFormat.SetAlignment(Gdiplus::StringAlignmentCenter);
                aboutFormat.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                graphics.DrawString(L"?", 1, &aboutFont, buttonBounds, &aboutFormat, &aboutBrush);
                if (g_updateDotVisible)
                {
                    Gdiplus::SolidBrush dotBrush(Gdiplus::Color(255, 32, 224, 210));
                    graphics.FillEllipse(&dotBrush, buttonBounds.X + buttonBounds.Width - 9.0f,
                        buttonBounds.Y + 2.0f, 7.0f, 7.0f);
                }
            }
        }
    }

    unsigned int FragmentHash(unsigned int value);

    struct BackdropStar
    {
        float nx;
        float ny;
        float radius;
        float phase;
    };

    std::vector<BackdropStar> BuildBackdropStars()
    {
        std::vector<BackdropStar> stars;
        stars.reserve(96);
        for (unsigned int i = 0; i < 96; ++i)
        {
            const unsigned int h = FragmentHash(i * 2654435761u + 0x9e3779b9u);
            const unsigned int h2 = FragmentHash(h ^ 0x85ebca6bu);
            stars.push_back(BackdropStar{
                static_cast<float>(h & 0xffffu) / 65535.0f,
                static_cast<float>(h2 & 0xffffu) / 65535.0f,
                0.7f + static_cast<float>((h >> 20) & 0x7u) * 0.22f,
                static_cast<float>((h2 >> 18) & 0xffu) / 255.0f * 6.28318f
            });
        }
        return stars;
    }

    Gdiplus::Color HexAccentColor(const std::wstring& hex)
    {
        if (hex.size() != 7 || hex[0] != L'#') return Gdiplus::Color(255, 18, 232, 224);
        auto nibble = [](wchar_t c) -> int
        {
            if (c >= L'0' && c <= L'9') return c - L'0';
            if (c >= L'a' && c <= L'f') return c - L'a' + 10;
            if (c >= L'A' && c <= L'F') return c - L'A' + 10;
            return 0;
        };
        return Gdiplus::Color(255,
            nibble(hex[1]) * 16 + nibble(hex[2]),
            nibble(hex[3]) * 16 + nibble(hex[4]),
            nibble(hex[5]) * 16 + nibble(hex[6]));
    }

    struct DockGeometry
    {
        RECT capsule = {};
        std::vector<RECT> icons;
    };

    DockGeometry GetDockGeometry(const RECT& clientRect)
    {
        DockGeometry geom;
        const auto& items = kjmgzs::DesktopHost::Instance().Config().items;
        const int pageCount = static_cast<int>(items.size());
        const int iconSize = 48;
        const int gap = 12;
        const int pad = 14;
        const int divider = 14;
        const int count = pageCount + 1;  // 最后一个是「关于」
        const int width = pad * 2 + count * iconSize + (count - 1) * gap + divider;
        const int height = 72;
        const int left = (clientRect.right - width) / 2;
        const int top = clientRect.bottom - height - 24;
        geom.capsule = RECT{ left, top, left + width, top + height };
        int x = left + pad;
        for (int i = 0; i < count; ++i)
        {
            if (i == pageCount)
            {
                x += divider;
            }
            geom.icons.push_back(RECT{ x, top + 12, x + iconSize, top + 12 + iconSize });
            x += iconSize + gap;
        }
        return geom;
    }

    // 高频悬停/动画只刷局部矩形，避免整屏 BitBlt 与 GDI+ 重绘。
    void InvalidateDockRegion(HWND hWnd)
    {
        RECT client{};
        if (!GetClientRect(hWnd, &client)) return;
        const DockGeometry dock = GetDockGeometry(client);
        RECT r = dock.capsule;
        r.top -= 48;    // 悬停标签区域
        r.left -= 16;
        r.right += 16;
        r.bottom += 12;
        InvalidateRect(hWnd, &r, FALSE);
    }

    void InvalidateCaptionButtonsRegion(HWND hWnd)
    {
        RECT client{};
        if (!GetClientRect(hWnd, &client)) return;
        const RECT r{ (std::max)(0, static_cast<int>(client.right) - 260),
            0, client.right, kCaptionHeight };
        InvalidateRect(hWnd, &r, FALSE);
    }

    int HitTestDock(const POINT& point, const RECT& clientRect)
    {
        const DockGeometry geom = GetDockGeometry(clientRect);
        for (size_t i = 0; i < geom.icons.size(); ++i)
        {
            const RECT& r = geom.icons[i];
            if (point.x >= r.left - 6 && point.x <= r.right + 6 &&
                point.y >= r.top - 12 && point.y <= r.bottom + 14)
            {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    POINT GetDockIconCenter(int index, const RECT& clientRect)
    {
        const DockGeometry geom = GetDockGeometry(clientRect);
        if (index < 0 || index >= static_cast<int>(geom.icons.size()))
        {
            return POINT{ clientRect.right / 2, clientRect.bottom - 60 };
        }
        const RECT& r = geom.icons[index];
        return POINT{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    }

    RECT GetAboutPanelRect(const RECT& clientRect)
    {
        const int width = (std::min)(520, (std::max)(280, static_cast<int>(clientRect.right) - 120));
        const int height = (std::min)(340, (std::max)(240,
            static_cast<int>(clientRect.bottom) - kCaptionHeight - 170));
        const int left = (clientRect.right - width) / 2;
        const int top = kCaptionHeight + (clientRect.bottom - kCaptionHeight - 108 - height) / 2;
        return RECT{ left, top, left + width, top + height };
    }

    RECT GetSessionPanelRect(const RECT& clientRect)
    {
        const int width = (std::min)(560, (std::max)(300, static_cast<int>(clientRect.right) - 100));
        const int height = (std::min)(360, (std::max)(260,
            static_cast<int>(clientRect.bottom) - kCaptionHeight - 150));
        const int left = (clientRect.right - width) / 2;
        const int top = kCaptionHeight + (clientRect.bottom - kCaptionHeight - 108 - height) / 2;
        return RECT{ left, top, left + width, top + height };
    }

    RECT GetAboutCloseRect(const RECT& clientRect)
    {
        const RECT panel = GetAboutPanelRect(clientRect);
        return RECT{ panel.right - 44, panel.top + 14, panel.right - 14, panel.top + 44 };
    }

    RECT GetAboutUpdateRect(const RECT& clientRect)
    {
        const RECT panel = GetAboutPanelRect(clientRect);
        return RECT{ panel.left + 28, panel.bottom - 60, panel.left + 148, panel.bottom - 26 };
    }

    RECT GetAboutSessionRect(const RECT& clientRect)
    {
        const RECT panel = GetAboutPanelRect(clientRect);
        return RECT{ panel.left + 160, panel.bottom - 60, panel.left + 280, panel.bottom - 26 };
    }

    RECT GetSessionCloseRect(const RECT& clientRect)
    {
        const RECT panel = GetSessionPanelRect(clientRect);
        return RECT{ panel.right - 44, panel.top + 14, panel.right - 14, panel.top + 44 };
    }

    RECT GetSessionSiteRect(const RECT& clientRect, int index)
    {
        const RECT panel = GetSessionPanelRect(clientRect);
        const int column = index % 3;
        const int row = index / 3;
        const int cellW = (panel.right - panel.left - 56 - 24) / 3;
        const int left = panel.left + 28 + column * (cellW + 12);
        const int top = panel.top + 140 + row * 50;
        return RECT{ left, top, left + cellW, top + 42 };
    }

    RECT GetSessionClearRect(const RECT& clientRect)
    {
        const RECT panel = GetSessionPanelRect(clientRect);
        return RECT{ panel.left + 28, panel.bottom - 58, panel.left + 158, panel.bottom - 24 };
    }

    RECT GetSessionDoneRect(const RECT& clientRect)
    {
        const RECT panel = GetSessionPanelRect(clientRect);
        return RECT{ panel.right - 128, panel.bottom - 58, panel.right - 28, panel.bottom - 24 };
    }

    void DrawPanelButton(Gdiplus::Graphics& graphics, const RECT& rect,
        const wchar_t* label, bool hovered, bool danger = false)
    {
        const Gdiplus::RectF box(static_cast<float>(rect.left), static_cast<float>(rect.top),
            static_cast<float>(rect.right - rect.left),
            static_cast<float>(rect.bottom - rect.top));
        Gdiplus::GraphicsPath path;
        AddRoundedRectPath(path, box, 8.0f);
        const Gdiplus::Color fillColor = hovered
            ? (danger ? Gdiplus::Color(230, 210, 68, 62) : Gdiplus::Color(220, 26, 160, 190))
            : (danger ? Gdiplus::Color(105, 175, 52, 48) : Gdiplus::Color(90, 22, 120, 148));
        Gdiplus::SolidBrush fill(fillColor);
        graphics.FillPath(&fill, &path);
        Gdiplus::Pen pen(danger
            ? Gdiplus::Color(150, 240, 130, 120) : Gdiplus::Color(130, 130, 220, 240), 1.0f);
        graphics.DrawPath(&pen, &path);
        const Gdiplus::Font& font = MakeFont(12.5f, Gdiplus::FontStyleRegular,
            L"Microsoft YaHei UI", L"Segoe UI");
        Gdiplus::SolidBrush brush(Gdiplus::Color(255, 235, 244, 250));
        Gdiplus::StringFormat format;
        format.SetAlignment(Gdiplus::StringAlignmentCenter);
        format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        graphics.DrawString(label, -1, &font, box, &format, &brush);
    }

    void DrawPanelShell(Gdiplus::Graphics& graphics, const Gdiplus::RectF& panel,
        BYTE accentR, BYTE accentG, BYTE accentB, const RECT& closeRect, bool hoverClose)
    {
        Gdiplus::GraphicsPath shadowPath;
        AddRoundedRectPath(shadowPath, Gdiplus::RectF(panel.X + 6.0f, panel.Y + 14.0f,
            panel.Width, panel.Height), 18.0f);
        Gdiplus::SolidBrush shadowFill(Gdiplus::Color(150, 0, 0, 0));
        graphics.FillPath(&shadowFill, &shadowPath);

        Gdiplus::GraphicsPath panelPath;
        AddRoundedRectPath(panelPath, panel, 18.0f);
        Gdiplus::SolidBrush panelFill(Gdiplus::Color(240, 12, 15, 21));
        graphics.FillPath(&panelFill, &panelPath);
        Gdiplus::Pen panelPen(Gdiplus::Color(62, 255, 255, 255), 1.0f);
        graphics.DrawPath(&panelPen, &panelPath);

        Gdiplus::Pen accentPen(Gdiplus::Color(255, accentR, accentG, accentB), 1.5f);
        graphics.DrawLine(&accentPen, panel.X + panel.Width * 0.24f, panel.Y + 0.75f,
            panel.X + panel.Width * 0.76f, panel.Y + 0.75f);

        const Gdiplus::RectF closeBox(static_cast<float>(closeRect.left),
            static_cast<float>(closeRect.top),
            static_cast<float>(closeRect.right - closeRect.left),
            static_cast<float>(closeRect.bottom - closeRect.top));
        Gdiplus::GraphicsPath closePath;
        AddRoundedRectPath(closePath, closeBox, 8.0f);
        Gdiplus::SolidBrush closeFill(hoverClose
            ? Gdiplus::Color(220, 232, 74, 70) : Gdiplus::Color(35, 255, 255, 255));
        graphics.FillPath(&closeFill, &closePath);
        Gdiplus::Pen closePen(Gdiplus::Color(210, 255, 255, 255), 1.5f);
        const float cx = closeBox.X + closeBox.Width / 2.0f;
        const float cy = closeBox.Y + closeBox.Height / 2.0f;
        graphics.DrawLine(&closePen, cx - 5.0f, cy - 5.0f, cx + 5.0f, cy + 5.0f);
        graphics.DrawLine(&closePen, cx + 5.0f, cy - 5.0f, cx - 5.0f, cy + 5.0f);
    }

    void DrawAboutPanel(Gdiplus::Graphics& graphics, const RECT& clientRect)
    {
        const RECT panelRect = GetAboutPanelRect(clientRect);
        const Gdiplus::RectF panel(static_cast<float>(panelRect.left),
            static_cast<float>(panelRect.top),
            static_cast<float>(panelRect.right - panelRect.left),
            static_cast<float>(panelRect.bottom - panelRect.top));
        DrawPanelShell(graphics, panel, 18, 232, 224,
            GetAboutCloseRect(clientRect), g_hoverAboutClose);

        Gdiplus::StringFormat leftFormat;
        leftFormat.SetAlignment(Gdiplus::StringAlignmentNear);
        leftFormat.SetLineAlignment(Gdiplus::StringAlignmentNear);
        const Gdiplus::Font& titleFont = MakeFont(24.0f, Gdiplus::FontStyleBold,
            L"Microsoft YaHei UI", L"SimHei");
        Gdiplus::SolidBrush titleBrush(Gdiplus::Color(255, 238, 240, 245));
        graphics.DrawString(L"关于科技喵工作室", -1, &titleFont,
            Gdiplus::RectF(panel.X + 28.0f, panel.Y + 24.0f, panel.Width - 100.0f, 42.0f),
            &leftFormat, &titleBrush);

        const Gdiplus::Font& bodyFont = MakeFont(13.5f, Gdiplus::FontStyleRegular,
            L"Microsoft YaHei UI", L"Segoe UI");
        Gdiplus::SolidBrush bodyBrush(Gdiplus::Color(220, 168, 178, 194));
        const wchar_t* lines[] =
        {
            L"版本 1.3.2  ·  WebView2 内嵌工作台",
            L"所有网页窗口均为当前主窗口的子窗口，拖拽与缩放不会越界。",
            L"Dock 与关于面板全部自绘，不使用系统菜单栏。",
            L"网页清单与内容由后端下发，可在 exe 同目录 windows.json 覆盖。"
        };
        float y = panel.Y + 86.0f;
        for (const wchar_t* line : lines)
        {
            graphics.DrawString(line, -1, &bodyFont,
                Gdiplus::RectF(panel.X + 28.0f, y, panel.Width - 56.0f, 30.0f),
                &leftFormat, &bodyBrush);
            y += 32.0f;
        }

        DrawPanelButton(graphics, GetAboutUpdateRect(clientRect),
            g_updateBusy.load() ? L"检查中..." : L"检查更新", g_hoverAboutUpdate);
        DrawPanelButton(graphics, GetAboutSessionRect(clientRect),
            L"登录态管理", g_hoverAboutSession);

        const std::wstring statusText = GetUpdateStatusText();
        const Gdiplus::Font& statusFont = MakeFont(12.0f, Gdiplus::FontStyleRegular,
            L"Microsoft YaHei UI", L"Segoe UI");
        Gdiplus::SolidBrush statusBrush(g_updateDotVisible
            ? Gdiplus::Color(235, 90, 232, 224) : Gdiplus::Color(200, 168, 178, 194));
        graphics.DrawString(statusText.c_str(), -1, &statusFont,
            Gdiplus::RectF(panel.X + 294.0f, panel.Y + panel.Height - 60.0f,
                panel.Width - 322.0f, 34.0f),
            &leftFormat, &statusBrush);
    }

    void DrawSessionPanel(Gdiplus::Graphics& graphics, const RECT& clientRect)
    {
        const RECT panelRect = GetSessionPanelRect(clientRect);
        const Gdiplus::RectF panel(static_cast<float>(panelRect.left),
            static_cast<float>(panelRect.top),
            static_cast<float>(panelRect.right - panelRect.left),
            static_cast<float>(panelRect.bottom - panelRect.top));
        DrawPanelShell(graphics, panel, 20, 190, 235,
            GetSessionCloseRect(clientRect), g_hoverSessionClose);

        Gdiplus::StringFormat leftFormat;
        leftFormat.SetAlignment(Gdiplus::StringAlignmentNear);
        leftFormat.SetLineAlignment(Gdiplus::StringAlignmentNear);
        const Gdiplus::Font& titleFont = MakeFont(24.0f, Gdiplus::FontStyleBold,
            L"Microsoft YaHei UI", L"SimHei");
        Gdiplus::SolidBrush titleBrush(Gdiplus::Color(255, 238, 240, 245));
        graphics.DrawString(L"登录态管理", -1, &titleFont,
            Gdiplus::RectF(panel.X + 28.0f, panel.Y + 24.0f, panel.Width - 100.0f, 42.0f),
            &leftFormat, &titleBrush);

        const Gdiplus::Font& bodyFont = MakeFont(13.0f, Gdiplus::FontStyleRegular,
            L"Microsoft YaHei UI", L"Segoe UI");
        Gdiplus::SolidBrush bodyBrush(Gdiplus::Color(215, 168, 178, 194));
        graphics.DrawString(L"登录态保存在本机 WebView2 配置中，不上传后端。", -1, &bodyFont,
            Gdiplus::RectF(panel.X + 28.0f, panel.Y + 78.0f, panel.Width - 56.0f, 26.0f),
            &leftFormat, &bodyBrush);
        graphics.DrawString(L"点击下方站点打开内嵌窗口，登录或扫码一次即可长期保持。", -1, &bodyFont,
            Gdiplus::RectF(panel.X + 28.0f, panel.Y + 104.0f, panel.Width - 56.0f, 26.0f),
            &leftFormat, &bodyBrush);

        const kjmgzs::DesktopConfig& config = kjmgzs::DesktopHost::Instance().Config();
        for (int index = 0; index < static_cast<int>(config.items.size()) && index < 6; ++index)
        {
            DrawPanelButton(graphics, GetSessionSiteRect(clientRect, index),
                config.items[index].title.c_str(), g_hoverSessionSite == index);
        }

        DrawPanelButton(graphics, GetSessionClearRect(clientRect),
            L"清除登录态", g_hoverSessionClear, true);
        DrawPanelButton(graphics, GetSessionDoneRect(clientRect),
            L"关闭", g_hoverSessionDone);

        const Gdiplus::Font& statusFont = MakeFont(12.0f, Gdiplus::FontStyleRegular,
            L"Microsoft YaHei UI", L"Segoe UI");
        Gdiplus::SolidBrush statusBrush(Gdiplus::Color(200, 168, 178, 194));
        graphics.DrawString(g_sessionStatus.c_str(), -1, &statusFont,
            Gdiplus::RectF(panel.X + 170.0f, panel.Y + panel.Height - 58.0f,
                panel.Width - 310.0f, 34.0f),
            &leftFormat, &statusBrush);
    }

    void DrawGlowEllipse(Gdiplus::Graphics& graphics, float x, float y, float w, float h,
        BYTE centerAlpha, BYTE r, BYTE g, BYTE b)
    {
        Gdiplus::GraphicsPath path;
        path.AddEllipse(x, y, w, h);
        Gdiplus::PathGradientBrush brush(&path);
        brush.SetCenterColor(Gdiplus::Color(centerAlpha, r, g, b));
        Gdiplus::Color surround = Gdiplus::Color(0, r, g, b);
        INT count = 1;
        brush.SetSurroundColors(&surround, &count);
        graphics.FillEllipse(&brush, x, y, w, h);
    }

    void DrawBackdropLayer(Gdiplus::Graphics& graphics, const RECT& clientRect, ULONGLONG now)
    {
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        const int width = clientRect.right;
        const int height = clientRect.bottom - kCaptionHeight;
        if (width <= 0 || height <= 0) return;

        // 静态背景：呼吸光取中间亮度，避免常驻定时器每帧重算全屏渐变。
        UNREFERENCED_PARAMETER(now);
        const float breath = 0.91f;
        const float contentTop = static_cast<float>(kCaptionHeight);

        // 深黑底 + 呼吸青光 + 一抹暖金（Gandi 视觉语言）
        Gdiplus::SolidBrush baseBrush(Gdiplus::Color(255, 7, 8, 11));
        graphics.FillRectangle(&baseBrush, 0.0f, contentTop,
            static_cast<Gdiplus::REAL>(width), static_cast<Gdiplus::REAL>(height));

        Gdiplus::RectF bodyRect(0.0f, contentTop,
            static_cast<Gdiplus::REAL>(width), static_cast<Gdiplus::REAL>(height));
        graphics.SetClip(bodyRect);

        DrawGlowEllipse(graphics, width * 0.5f - 520.0f, contentTop - 380.0f,
            1040.0f, 760.0f, static_cast<BYTE>(46 * breath), 18, 232, 224);
        DrawGlowEllipse(graphics, width * 0.72f - 260.0f, contentTop - 120.0f,
            520.0f, 420.0f, static_cast<BYTE>(14 * breath), 255, 230, 0);
        DrawGlowEllipse(graphics, width * 0.14f - 220.0f, contentTop + height * 0.55f,
            440.0f, 340.0f, 14, 45, 130, 255);

        // 64px 极淡网格，向下渐隐
        const int gridHeight = (std::min)(760, height);
        for (int band = 0; band < 12; ++band)
        {
            const float fade = 1.0f - static_cast<float>(band) / 12.0f;
            const BYTE alpha = static_cast<BYTE>(9 * fade * fade);
            if (alpha == 0) continue;
            Gdiplus::Pen pen(Gdiplus::Color(alpha, 255, 255, 255), 1.0f);
            const float y0 = contentTop + gridHeight * band / 12;
            const float y1 = contentTop + gridHeight * (band + 1) / 12;
            for (int gx = (width / 2) % 64; gx < width; gx += 64)
            {
                graphics.DrawLine(&pen, static_cast<float>(gx), y0, static_cast<float>(gx), y1);
            }
            for (int gy = static_cast<int>(y0); gy < y1; gy += 64)
            {
                graphics.DrawLine(&pen, 0.0f, static_cast<float>(gy),
                    static_cast<float>(width), static_cast<float>(gy));
            }
        }

        // 星点
        static const std::vector<BackdropStar> stars = BuildBackdropStars();
        for (const BackdropStar& star : stars)
        {
            const double twinkle = 0.72;
            const BYTE alpha = static_cast<BYTE>((std::max)(20.0, 165.0 * twinkle));
            Gdiplus::SolidBrush dot(Gdiplus::Color(alpha, 205, 245, 255));
            graphics.FillEllipse(&dot, star.nx * width - star.radius,
                contentTop + star.ny * height - star.radius,
                star.radius * 2.0f, star.radius * 2.0f);
        }

        // 中央品牌区
        Gdiplus::StringFormat centerFormat;
        centerFormat.SetAlignment(Gdiplus::StringAlignmentCenter);
        centerFormat.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        const float centerY = contentTop + height * 0.40f;
        const Gdiplus::RectF pillRect(width * 0.5f - 118.0f, centerY - 108.0f, 236.0f, 30.0f);
        Gdiplus::GraphicsPath pillPath;
        AddRoundedRectPath(pillPath, pillRect, 15.0f);
        Gdiplus::SolidBrush pillFill(Gdiplus::Color(28, 255, 255, 255));
        Gdiplus::Pen pillPen(Gdiplus::Color(70, 255, 255, 255), 1.0f);
        graphics.FillPath(&pillFill, &pillPath);
        graphics.DrawPath(&pillPen, &pillPath);
        Gdiplus::SolidBrush liveDot(Gdiplus::Color(255, 18, 232, 224));
        graphics.FillEllipse(&liveDot, pillRect.X + 16.0f, pillRect.Y + 11.5f, 7.0f, 7.0f);
        const Gdiplus::Font& pillFont = MakeFont(12.0f, Gdiplus::FontStyleRegular,
            L"Microsoft YaHei UI", L"Segoe UI");
        Gdiplus::SolidBrush pillText(Gdiplus::Color(220, 200, 205, 214));
        Gdiplus::StringFormat pillFormat;
        pillFormat.SetAlignment(Gdiplus::StringAlignmentCenter);
        pillFormat.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        graphics.DrawString(L"KJMGZS  ·  WEB WORKSPACE", -1, &pillFont,
            Gdiplus::RectF(pillRect.X + 20.0f, pillRect.Y, pillRect.Width - 24.0f, pillRect.Height),
            &pillFormat, &pillText);

        const Gdiplus::Font& titleFont = MakeFont(54.0f, Gdiplus::FontStyleBold,
            L"Microsoft YaHei UI", L"SimHei");
        Gdiplus::RectF titleRect(0.0f, centerY - 60.0f,
            static_cast<Gdiplus::REAL>(width), 78.0f);
        Gdiplus::SolidBrush titleShadow(Gdiplus::Color(110, 0, 0, 0));
        graphics.DrawString(L"科技喵工作室", 6, &titleFont,
            Gdiplus::RectF(0.0f, titleRect.Y + 3.0f, titleRect.Width, titleRect.Height),
            &centerFormat, &titleShadow);
        Gdiplus::SolidBrush titleBrush(Gdiplus::Color(255, 238, 240, 245));
        graphics.DrawString(L"科技喵工作室", 6, &titleFont, titleRect, &centerFormat, &titleBrush);

        const Gdiplus::Font& subFont = MakeFont(15.0f, Gdiplus::FontStyleRegular,
            L"Microsoft YaHei UI", L"Segoe UI");
        Gdiplus::SolidBrush subBrush(Gdiplus::Color(170, 149, 156, 171));
        graphics.DrawString(L"点击下方图标打开内嵌网页窗口 · 窗口限定在主窗口内，可拖拽、缩放、层叠", -1,
            &subFont, Gdiplus::RectF(0.0f, centerY + 26.0f,
                static_cast<Gdiplus::REAL>(width), 32.0f), &centerFormat, &subBrush);
    }

    void DrawStudioContent(Gdiplus::Graphics& graphics, const RECT& clientRect)
    {
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        const int width = clientRect.right;
        const int height = clientRect.bottom;
        if (width <= 0 || height <= 0) return;

        Gdiplus::SolidBrush baseBrush(Gdiplus::Color(255, 7, 8, 11));
        graphics.FillRectangle(&baseBrush, 0.0f, 0.0f,
            static_cast<Gdiplus::REAL>(width), static_cast<Gdiplus::REAL>(height));

        // 背景层（渐变光、网格、星点、中央标题）只在首次或窗口尺寸变化时重算一次，
        // 常态与主窗口交互帧仅做一次贴图，彻底释放 CPU 给 WebView2。
        const ULONGLONG now = GetTickCount64();
        const bool needRebuild = !g_backdropCache
            || g_backdropCache->GetLastStatus() != Gdiplus::Ok
            || g_backdropCacheWidth != width || g_backdropCacheHeight != height;
        if (needRebuild)
        {
            g_backdropCache.reset(new Gdiplus::Bitmap(width, height, PixelFormat32bppARGB));
            if (g_backdropCache->GetLastStatus() == Gdiplus::Ok)
            {
                Gdiplus::Graphics cacheGraphics(g_backdropCache.get());
                DrawBackdropLayer(cacheGraphics, clientRect, now);
                g_backdropCacheWidth = width;
                g_backdropCacheHeight = height;
                g_backdropCacheTime = now;
            }
        }
        if (g_backdropCache && g_backdropCache->GetLastStatus() == Gdiplus::Ok)
        {
            graphics.DrawImage(g_backdropCache.get(), 0, 0);
        }
        else
        {
            DrawBackdropLayer(graphics, clientRect, now);
        }

        if (g_aboutVisible)
        {
            DrawAboutPanel(graphics, clientRect);
        }
        if (g_sessionVisible)
        {
            DrawSessionPanel(graphics, clientRect);
        }

        Gdiplus::StringFormat centerFormat;
        centerFormat.SetAlignment(Gdiplus::StringAlignmentCenter);
        centerFormat.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        // 底部 Dock
        const DockGeometry dock = GetDockGeometry(clientRect);
        const Gdiplus::RectF dockRect(static_cast<float>(dock.capsule.left),
            static_cast<float>(dock.capsule.top),
            static_cast<float>(dock.capsule.right - dock.capsule.left),
            static_cast<float>(dock.capsule.bottom - dock.capsule.top));

        Gdiplus::GraphicsPath shadowPath;
        Gdiplus::RectF shadowRect(dockRect.X + 4.0f, dockRect.Y + 10.0f, dockRect.Width, dockRect.Height);
        AddRoundedRectPath(shadowPath, shadowRect, 22.0f);
        Gdiplus::SolidBrush shadowFill(Gdiplus::Color(130, 0, 0, 0));
        graphics.FillPath(&shadowFill, &shadowPath);

        Gdiplus::GraphicsPath dockPath;
        AddRoundedRectPath(dockPath, dockRect, 22.0f);
        Gdiplus::SolidBrush dockFill(Gdiplus::Color(215, 14, 17, 23));
        Gdiplus::Pen dockPen(Gdiplus::Color(42, 255, 255, 255), 1.0f);
        graphics.FillPath(&dockFill, &dockPath);
        graphics.DrawPath(&dockPen, &dockPath);
        Gdiplus::Pen topEdge(Gdiplus::Color(90, 18, 232, 224), 1.0f);
        graphics.DrawLine(&topEdge, dockRect.X + dockRect.Width * 0.2f, dockRect.Y + 0.5f,
            dockRect.X + dockRect.Width * 0.8f, dockRect.Y + 0.5f);

        const auto& items = kjmgzs::DesktopHost::Instance().Config().items;
        const int pageCount = static_cast<int>(items.size());
        if (pageCount < static_cast<int>(dock.icons.size()))
        {
            const RECT& a = dock.icons[pageCount - 1];
            const RECT& b = dock.icons[pageCount];
            Gdiplus::Pen sep(Gdiplus::Color(45, 255, 255, 255), 1.0f);
            graphics.DrawLine(&sep, static_cast<float>((a.right + b.left) / 2),
                static_cast<float>(dock.capsule.top + 18),
                static_cast<float>((a.right + b.left) / 2),
                static_cast<float>(dock.capsule.bottom - 18));
        }

        for (int i = 0; i < static_cast<int>(dock.icons.size()); ++i)
        {
            const RECT& base = dock.icons[i];
            const double hoverAmount = (i == g_hoverDock) ? g_dockHoverProgress : 0.0;
            const float scale = static_cast<float>(1.0 + 0.18 * hoverAmount);
            const float lift = static_cast<float>(8.0 * hoverAmount);
            const float cx = static_cast<float>((base.left + base.right) / 2);
            const float cy = static_cast<float>((base.top + base.bottom) / 2) - lift;
            const float size = static_cast<float>(base.right - base.left) * scale;
            const Gdiplus::RectF iconRect(cx - size / 2.0f, cy - size / 2.0f, size, size);

            Gdiplus::Color accent = (i < pageCount)
                ? HexAccentColor(items[i].accent) : Gdiplus::Color(255, 165, 175, 190);
            Gdiplus::Color dark = Gdiplus::Color(255, 16, 22, 32);
            Gdiplus::GraphicsPath iconPath;
            AddRoundedRectPath(iconPath, iconRect, size * 0.28f);
            Gdiplus::Image* siteIcon = (i < pageCount)
                ? kjmgzs::DesktopHost::Instance().GetSiteIcon(i) : nullptr;
            if (siteIcon != nullptr)
            {
                // 用网站自己的封面图标，底色保留轻微强调色呼应。
                Gdiplus::SolidBrush tileFill(Gdiplus::Color(235, 20, 24, 33));
                graphics.FillPath(&tileFill, &iconPath);
                const float pad = size * 0.08f;
                graphics.DrawImage(siteIcon,
                    iconRect.X + pad, iconRect.Y + pad,
                    size - pad * 2.0f, size - pad * 2.0f);
            }
            else
            {
                Gdiplus::LinearGradientBrush iconBrush(iconRect, accent, dark, 45.0f);
                graphics.FillPath(&iconBrush, &iconPath);
                const Gdiplus::Font& glyphFont = MakeFont(22.0f * scale, Gdiplus::FontStyleBold,
                    L"Microsoft YaHei UI", L"Segoe UI");
                Gdiplus::SolidBrush glyphBrush(Gdiplus::Color(255, 255, 255, 255));
                graphics.DrawString(i < pageCount ? items[i].glyph.c_str() : L"i",
                    i < pageCount ? static_cast<int>(items[i].glyph.size()) : 1,
                    &glyphFont, iconRect, &centerFormat, &glyphBrush);
            }
            Gdiplus::Pen iconPen(Gdiplus::Color(60, 255, 255, 255), 1.0f);
            graphics.DrawPath(&iconPen, &iconPath);

            if (i < pageCount && (kjmgzs::DesktopHost::Instance().IsOpen(i) || i == g_hoverDock))
            {
                const Gdiplus::Color dotColor = kjmgzs::DesktopHost::Instance().IsOpen(i)
                    ? Gdiplus::Color(255, 18, 232, 224) : Gdiplus::Color(120, 200, 210, 225);
                Gdiplus::SolidBrush dot(dotColor);
                graphics.FillEllipse(&dot, cx - 2.5f,
                    static_cast<float>(dock.capsule.bottom - 9), 5.0f, 5.0f);
            }

            if (hoverAmount > 0.05)
            {
                const std::wstring label = (i < pageCount)
                    ? items[i].title : L"关于科技喵工作室";
                const Gdiplus::Font& labelFont = MakeFont(12.0f, Gdiplus::FontStyleRegular,
                    L"Microsoft YaHei UI", L"Segoe UI");
                Gdiplus::RectF labelRect(cx - 72.0f, dockRect.Y - 38.0f - lift, 144.0f, 26.0f);
                Gdiplus::GraphicsPath labelPath;
                AddRoundedRectPath(labelPath, labelRect, 13.0f);
                Gdiplus::SolidBrush labelFill(Gdiplus::Color(
                    static_cast<BYTE>(230 * hoverAmount), 22, 26, 34));
                Gdiplus::Pen labelPen(Gdiplus::Color(
                    static_cast<BYTE>(80 * hoverAmount), 255, 255, 255), 1.0f);
                graphics.FillPath(&labelFill, &labelPath);
                graphics.DrawPath(&labelPen, &labelPath);
                Gdiplus::SolidBrush labelText(Gdiplus::Color(
                    static_cast<BYTE>(255 * hoverAmount), 238, 240, 245));
                graphics.DrawString(label.c_str(), static_cast<int>(label.size()),
                    &labelFont, labelRect, &centerFormat, &labelText);
            }
        }

        graphics.ResetClip();
    }

    bool LoadContentImages(HINTERNET session, const ServerConfig& config,
        std::wstring& failureDetail)
    {
        std::vector<ContentMeta> metas;
        FetchContentInfo(session, config, metas);
        auto findSha = [&metas](const std::wstring& name) -> std::wstring
        {
            for (const ContentMeta& meta : metas)
            {
                if (meta.name == name) return meta.sha256;
            }
            return {};
        };

        if (!LoadContentImage(session, config, L"bj.png", findSha(L"bj.png"),
            g_background, g_backgroundStream))
        {
            failureDetail = L"无法加载背景内容 bj.png，请检查网络连接或 exe 同目录的 server.txt 配置。";
            return false;
        }
        if (!LoadContentImage(session, config, L"kjm.jpg", findSha(L"kjm.jpg"),
            g_picture, g_pictureStream))
        {
            failureDetail = L"无法加载主图内容 kjm.jpg，请检查网络连接或 exe 同目录的 server.txt 配置。";
            return false;
        }
        return true;
    }

    void CleanupImages()
    {
        delete g_picture;
        g_picture = nullptr;
        delete g_background;
        g_background = nullptr;
        delete g_closeSnapshot;
        g_closeSnapshot = nullptr;
        if (g_pictureStream != nullptr)
        {
            g_pictureStream->Release();
            g_pictureStream = nullptr;
        }
        if (g_backgroundStream != nullptr)
        {
            g_backgroundStream->Release();
            g_backgroundStream = nullptr;
        }
    }

    unsigned int FragmentHash(unsigned int value)
    {
        value ^= value >> 16;
        value *= 0x7feb352d;
        value ^= value >> 15;
        value *= 0x846ca68b;
        value ^= value >> 16;
        return value;
    }

    // 通过逐步扩大的裁剪区域，实现标题从左向右显现。
    void DrawStudioTitle(Gdiplus::Graphics& graphics, const Gdiplus::RectF& bounds,
        double revealProgress)
    {
        if (revealProgress <= 0.0)
        {
            return;
        }

        const wchar_t title[] = L"科技喵工作室";
        Gdiplus::GraphicsState state = graphics.Save();
        graphics.SetClip(Gdiplus::RectF(bounds.X, bounds.Y,
            bounds.Width * static_cast<float>(revealProgress), bounds.Height));
        Gdiplus::FontFamily fontFamily(L"华文行楷");
        const bool hasCalligraphy = fontFamily.GetLastStatus() == Gdiplus::Ok
            && fontFamily.IsAvailable();
        std::unique_ptr<Gdiplus::Font> calligraphyFont;
        if (hasCalligraphy)
        {
            calligraphyFont.reset(new Gdiplus::Font(&fontFamily, 42.0f,
                Gdiplus::FontStyleRegular, Gdiplus::UnitPixel));
        }
        const Gdiplus::Font&  font = calligraphyFont
            ? *calligraphyFont
            : MakeFont(36.0f, Gdiplus::FontStyleBold, L"Microsoft YaHei UI", L"SimHei");
        Gdiplus::StringFormat format;
        format.SetAlignment(Gdiplus::StringAlignmentCenter);
        format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        Gdiplus::SolidBrush brush(Gdiplus::Color(255, 20, 145, 225));
        graphics.DrawString(title, static_cast<INT>(std::wcslen(title)), &font,
            bounds, &format, &brush);
        graphics.Restore(state);
    }

    // 碎片先停留并轻微晃动，随后汇聚成图片、缩小并显示工作室名称。
    void DrawScatteredGlass(Gdiplus::Graphics& graphics, const RECT& clientRect)
    {
        const ULONGLONG elapsedSinceStart = GetTickCount64() - g_animationStart;
        const ULONGLONG elapsed = elapsedSinceStart > kFragmentDisplayDelay
            ? elapsedSinceStart - kFragmentDisplayDelay : 0;
        double progress = static_cast<double>(elapsed) / kAssemblyDuration;
        if (progress > 1.0)
        {
            progress = 1.0;
        }
        const double eased = 1.0 - std::pow(1.0 - progress, 3.0);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        if (g_picture == nullptr || g_picture->GetLastStatus() != Gdiplus::Ok)
        {
            return;
        }

        const int columns = 8;
        const int rows = 8;
        const double imageAspect = static_cast<double>(g_picture->GetWidth())
            / static_cast<double>(g_picture->GetHeight());
        const int maxImageWidth = clientRect.right * 40 / 100;
        const int maxImageHeight = clientRect.bottom * 50 / 100;
        int imageWidth = maxImageWidth;
        int imageHeight = static_cast<int>(imageWidth / imageAspect);
        if (imageHeight > maxImageHeight)
        {
            imageHeight = maxImageHeight;
            imageWidth = static_cast<int>(imageHeight * imageAspect);
        }
        const int imageX = (clientRect.right - imageWidth) / 2;
        const int imageY = (clientRect.bottom - imageHeight) / 2;

        // 碎片拼合后进入缩小阶段，缩小完成后开始显示标题。
        if (elapsed >= kAssemblyDuration)
        {
            double shrinkProgress = static_cast<double>(elapsed - kAssemblyDuration)
                / kShrinkDuration;
            if (shrinkProgress > 1.0)
            {
                shrinkProgress = 1.0;
            }
            const double easedShrink = 1.0 - std::pow(1.0 - shrinkProgress, 3.0);
            const int finalWidth = imageWidth * 7 / 10;
            const int finalHeight = imageHeight * 7 / 10;
            const int currentWidth = imageWidth - static_cast<int>((imageWidth - finalWidth) * easedShrink);
            const int currentHeight = imageHeight - static_cast<int>((imageHeight - finalHeight) * easedShrink);
            const int finalY = (clientRect.bottom - finalHeight - 80) / 2;
            const int currentY = imageY + static_cast<int>((finalY - imageY) * easedShrink);
            const int currentX = (clientRect.right - currentWidth) / 2;
            Gdiplus::Rect pictureRect(currentX, currentY, currentWidth, currentHeight);
            graphics.DrawImage(g_picture, pictureRect);

            if (shrinkProgress >= 1.0)
            {
                double revealProgress = static_cast<double>(elapsed - kAssemblyDuration - kShrinkDuration)
                    / kTitleRevealDuration;
                if (revealProgress > 1.0)
                {
                    revealProgress = 1.0;
                }
                const float titleWidth = static_cast<float>(clientRect.right * 60 / 100);
                const Gdiplus::RectF titleBounds(
                    (clientRect.right - titleWidth) / 2.0f,
                    static_cast<float>(finalY + finalHeight + 12),
                    titleWidth, 64.0f);
                DrawStudioTitle(graphics, titleBounds, revealProgress);
            }
            return;
        }

        Gdiplus::PointF vertices[(columns + 1) * (rows + 1)];
        for (int row = 0; row <= rows; ++row)
        {
            for (int column = 0; column <= columns; ++column)
            {
                const int index = row * (columns + 1) + column;
                const int baseX = imageX + column * imageWidth / columns;
                const int baseY = imageY + row * imageHeight / rows;
                int jitterX = 0;
                int jitterY = 0;
                if (column > 0 && column < columns)
                {
                    const int cellWidth = imageWidth / columns;
                    jitterX = static_cast<int>(FragmentHash(index * 31 + 7)
                        % static_cast<unsigned int>(cellWidth / 3 + 1)) - cellWidth / 6;
                }
                if (row > 0 && row < rows)
                {
                    const int cellHeight = imageHeight / rows;
                    jitterY = static_cast<int>(FragmentHash(index * 47 + 13)
                        % static_cast<unsigned int>(cellHeight / 3 + 1)) - cellHeight / 6;
                }
                vertices[index] = Gdiplus::PointF(
                    static_cast<float>(baseX + jitterX),
                    static_cast<float>(baseY + jitterY));
            }
        }

        unsigned int fragmentIndex = 0;
        for (int row = 0; row < rows; ++row)
        {
            for (int column = 0; column < columns; ++column)
            {
                const int topLeft = row * (columns + 1) + column;
                const int topRight = topLeft + 1;
                const int bottomLeft = topLeft + columns + 1;
                const int bottomRight = bottomLeft + 1;
                Gdiplus::PointF triangles[2][3] = {
                    { vertices[topLeft], vertices[topRight], vertices[bottomRight] },
                    { vertices[topLeft], vertices[bottomRight], vertices[bottomLeft] }
                };

                for (int half = 0; half < 2; ++half, ++fragmentIndex)
                {
                    const unsigned int seed = fragmentIndex + 1;
                    const float targetCenterX = (triangles[half][0].X
                        + triangles[half][1].X + triangles[half][2].X) / 3.0f;
                    const float targetCenterY = (triangles[half][0].Y
                        + triangles[half][1].Y + triangles[half][2].Y) / 3.0f;
                    const int scatterWidth = imageWidth * 20 / 10;
                    const int scatterHeight = imageHeight * 3 / 2;
                    const float startCenterX = static_cast<float>(imageX + imageWidth / 2
                        - scatterWidth / 2 + static_cast<int>(FragmentHash(seed * 19)
                            % static_cast<unsigned int>(scatterWidth > 0 ? scatterWidth : 1)));
                    const float startCenterY = static_cast<float>(imageY + imageHeight / 2
                        - scatterHeight / 2 + static_cast<int>(FragmentHash(seed * 37)
                            % static_cast<unsigned int>(scatterHeight > 0 ? scatterHeight : 1)));
                    float offsetX = static_cast<float>((startCenterX - targetCenterX) * (1.0 - eased));
                    float offsetY = static_cast<float>((startCenterY - targetCenterY) * (1.0 - eased));
                    if (elapsedSinceStart < kFragmentDisplayDelay)
                    {
                        const ULONGLONG remainingDelay = kFragmentDisplayDelay - elapsedSinceStart;
                        const float fade = remainingDelay < 200
                            ? static_cast<float>(remainingDelay) / 200.0f : 1.0f;
                        const double phase = elapsedSinceStart / 180.0 + seed * 1.73;
                        offsetX += static_cast<float>(std::sin(phase) * 4.0 * fade);
                        offsetY += static_cast<float>(std::cos(phase * 0.83) * 4.0 * fade);
                    }
                    Gdiplus::PointF piece[3];
                    for (int vertex = 0; vertex < 3; ++vertex)
                    {
                        piece[vertex] = Gdiplus::PointF(
                            triangles[half][vertex].X + offsetX,
                            triangles[half][vertex].Y + offsetY);
                    }

                    Gdiplus::GraphicsPath clipPath;
                    clipPath.AddPolygon(piece, 3);
                    graphics.SetClip(&clipPath);
                    Gdiplus::Rect imageRect(
                        imageX + static_cast<int>(offsetX),
                        imageY + static_cast<int>(offsetY),
                        imageWidth, imageHeight);
                    graphics.DrawImage(g_picture, imageRect);
                    Gdiplus::SolidBrush glassTint(Gdiplus::Color(18, 185, 220, 255));
                    graphics.FillPolygon(&glassTint, piece, 3);
                    graphics.ResetClip();

                    if (progress < 1.0)
                    {
                        Gdiplus::Pen outline(Gdiplus::Color(150, 145, 195, 235), 1.4f);
                        graphics.DrawPolygon(&outline, piece, 3);
                        if (fragmentIndex % 5 == 0)
                        {
                            Gdiplus::Pen shine(Gdiplus::Color(110, 225, 245, 255), 1.0f);
                            graphics.DrawLine(&shine, piece[0], piece[1]);
                        }
                    }
                }
            }
        }
    }

    bool CaptureMainWindowForClose(HWND hWnd)
    {
        RECT clientRect = {};
        if (!GetClientRect(hWnd, &clientRect))
        {
            return false;
        }

        const int width = clientRect.right - clientRect.left;
        const int height = clientRect.bottom - clientRect.top;
        POINT screenOrigin = { clientRect.left, clientRect.top };
        if (width <= 0 || height <= 0 || !ClientToScreen(hWnd, &screenOrigin))
        {
            return false;
        }

        auto* snapshot = new Gdiplus::Bitmap(width, height, PixelFormat32bppPARGB);
        if (snapshot->GetLastStatus() != Gdiplus::Ok)
        {
            delete snapshot;
            return false;
        }

        {
            Gdiplus::Graphics snapshotGraphics(snapshot);
            snapshotGraphics.Clear(Gdiplus::Color(255, 245, 248, 255));
            if (g_background != nullptr && g_background->GetLastStatus() == Gdiplus::Ok)
            {
                snapshotGraphics.DrawImage(g_background, Gdiplus::Rect(0, 0, width, height));
            }
            DrawCaptionButtons(snapshotGraphics, hWnd, width);
        }

        delete g_closeSnapshot;
        g_closeSnapshot = snapshot;
        g_closeOriginX = screenOrigin.x;
        g_closeOriginY = screenOrigin.y;
        return true;
    }

    void DrawDustDisintegration()
    {
        if (g_layeredPixels == nullptr || g_closeSnapshot == nullptr)
        {
            return;
        }

        const int width = g_layeredWidth;
        const int height = g_layeredHeight;
        const int sourceWindowWidth = static_cast<int>(g_closeSnapshot->GetWidth());
        const double elapsedProgress = static_cast<double>(
            GetTickCount64() - g_closeAnimationStart) / kCloseAnimationDuration;
        const double progress = elapsedProgress < 1.0 ? elapsedProgress : 1.0;
        constexpr double scatterEnd = 0.22;
        const double scatterProgress = progress < scatterEnd ? progress / scatterEnd : 1.0;
        const double scatterEase = 1.0 - std::pow(1.0 - scatterProgress, 2.0);
        const double travelProgress = progress <= scatterEnd ? 0.0
            : (progress - scatterEnd) / (1.0 - scatterEnd);
        const double verticalProgress = travelProgress < 0.55
            ? travelProgress / 0.55 : 1.0;
        const double verticalEase = 1.0 - std::pow(1.0 - verticalProgress, 2.0);
        const double fadeProgress = progress > 0.90
            ? (progress - 0.90) / 0.10 : 0.0;
        g_closeAnimationOpacity = 255;

        const size_t pixelCount = static_cast<size_t>(width) * height;
        std::memset(g_layeredPixels, 0, pixelCount * sizeof(std::uint32_t));
        auto* destinationPixels = static_cast<std::uint32_t*>(g_layeredPixels);

        const int columns = 64;
        const int rows = 40;
        static constexpr unsigned char glow[5][5] = {
            { 18, 38, 48, 38, 18 },
            { 38, 90, 130, 90, 38 },
            { 48, 130, 220, 130, 48 },
            { 38, 90, 130, 90, 38 },
            { 18, 38, 48, 38, 18 }
        };
        const double particleFade = 1.0 - fadeProgress;
        for (int row = 0; row < rows; ++row)
        {
            const int sourceTop = row * height / rows;
            const int sourceBottom = (row + 1) * height / rows;
            for (int column = 0; column < columns; ++column)
            {
                const int sourceLeft = column * sourceWindowWidth / columns;
                const int sourceRight = (column + 1) * sourceWindowWidth / columns;
                const int sourceWidth = sourceRight - sourceLeft;
                const int sourceHeight = sourceBottom - sourceTop;
                if (sourceWidth <= 0 || sourceHeight <= 0) continue;

                const unsigned int seed = FragmentHash(
                    static_cast<unsigned int>(row * columns + column + 1));
                const double angle = static_cast<double>(seed % 6283u) / 1000.0;
                const double spread = 26.0 + static_cast<double>((seed >> 8) % 35u);
                const double scatterX = std::cos(angle) * spread * scatterEase;
                const double scatterY = std::sin(angle) * spread * scatterEase;
                const int sourceCenterX = sourceLeft + sourceWidth / 2;
                const int sourceCenterY = sourceTop + sourceHeight / 2;
                const int scatteredCenterX = sourceCenterX + static_cast<int>(scatterX);
                const int scatteredCenterY = sourceCenterY + static_cast<int>(scatterY);
                const int minimumParticleBandHeight = (height < 50) ? height : 50;
                const int targetCenterY = height / 2
                    + (row * 2 - (rows - 1)) * minimumParticleBandHeight / (2 * (rows - 1));
                const double horizontalTravelDistance = width + sourceWindowWidth + 32.0;
                const double horizontalSpeed = 0.96
                    + static_cast<double>((seed >> 16) % 81u) / 1000.0;
                int centerX = scatteredCenterX
                    + static_cast<int>(horizontalTravelDistance * travelProgress * horizontalSpeed);
                int centerY = scatteredCenterY
                    + static_cast<int>((targetCenterY - scatteredCenterY) * verticalEase);
                double particleOpacity = particleFade;
                std::uint32_t particleColor = kCloseParticleColor;
                int dotRadius = travelProgress > 0.82 ? 1 : 2;
                if (g_closeHarmonyParticles)
                {
                    const double flowPhase = travelProgress * 6.0 + angle;
                    const double sidewaysFlow = std::sin(flowPhase) * (12.0 + spread * 0.35);
                    const double upwardFlow = height * 0.62 * travelProgress
                        * (0.78 + static_cast<double>((seed >> 12) % 45u) / 100.0);
                    centerX += static_cast<int>(sidewaysFlow);
                    centerY = scatteredCenterY - static_cast<int>(upwardFlow)
                        + static_cast<int>(std::sin(flowPhase * 0.7) * 14.0);
                    const double harmonyFade = progress > 0.72
                        ? (progress - 0.72) / 0.28 : 0.0;
                    particleOpacity = 1.0 - harmonyFade;
                    dotRadius = (seed & 3u) == 0 ? 1 : 2;
                    switch ((seed >> 5) % 3u)
                    {
                    case 0: particleColor = 0xff48a8ffu; break;
                    case 1: particleColor = 0xff62e8ffu; break;
                    default: particleColor = 0xffa0eaffu; break;
                    }
                }
                const int colorAlpha = static_cast<int>(255.0 * particleOpacity);
                const int colorRed = static_cast<int>((particleColor >> 16) & 0xffu);
                const int colorGreen = static_cast<int>((particleColor >> 8) & 0xffu);
                const int colorBlue = static_cast<int>(particleColor & 0xffu);

                for (int offsetY = -dotRadius; offsetY <= dotRadius; ++offsetY)
                {
                    const int y = centerY + offsetY;
                    if (y < 0 || y >= height) continue;
                    for (int offsetX = -dotRadius; offsetX <= dotRadius; ++offsetX)
                    {
                        const int x = centerX + offsetX;
                        if (x < 0 || x >= width) continue;
                        const int glowX = offsetX + 2;
                        const int glowY = offsetY + 2;
                        const unsigned int alpha = static_cast<unsigned int>(
                            glow[glowY][glowX] * colorAlpha / 255);
                        if (alpha == 0) continue;
                        const size_t index = static_cast<size_t>(y) * width + x;
                        const std::uint32_t oldPixel = destinationPixels[index];
                        const unsigned int inverseAlpha = 255u - alpha;
                        const unsigned int oldAlpha = oldPixel >> 24;
                        const unsigned int outAlpha = alpha
                            + oldAlpha * inverseAlpha / 255u;
                        const unsigned int red = colorRed * alpha / 255u
                            + ((oldPixel >> 16) & 0xffu) * inverseAlpha / 255u;
                        const unsigned int green = colorGreen * alpha / 255u
                            + ((oldPixel >> 8) & 0xffu) * inverseAlpha / 255u;
                        const unsigned int blue = colorBlue * alpha / 255u
                            + (oldPixel & 0xffu) * inverseAlpha / 255u;
                        destinationPixels[index] = (outAlpha << 24)
                            | (red << 16) | (green << 8) | blue;
                    }
                }
            }
        }
    }

    bool CreateLayeredSurface(int width, int height)
    {
        BITMAPINFO bitmapInfo = {};
        bitmapInfo.bmiHeader.biSize = sizeof(bitmapInfo.bmiHeader);
        bitmapInfo.bmiHeader.biWidth = width;
        bitmapInfo.bmiHeader.biHeight = -height;
        bitmapInfo.bmiHeader.biPlanes = 1;
        bitmapInfo.bmiHeader.biBitCount = 32;
        bitmapInfo.bmiHeader.biCompression = BI_RGB;

        g_layeredDc = CreateCompatibleDC(nullptr);
        g_layeredBitmap = CreateDIBSection(g_layeredDc, &bitmapInfo, DIB_RGB_COLORS,
            &g_layeredPixels, nullptr, 0);
        if (g_layeredDc == nullptr || g_layeredBitmap == nullptr || g_layeredPixels == nullptr)
        {
            if (g_layeredBitmap != nullptr)
            {
                DeleteObject(g_layeredBitmap);
                g_layeredBitmap = nullptr;
            }
            if (g_layeredDc != nullptr)
            {
                DeleteDC(g_layeredDc);
                g_layeredDc = nullptr;
            }
            g_layeredPixels = nullptr;
            return false;
        }

        g_previousLayeredBitmap = SelectObject(g_layeredDc, g_layeredBitmap);
        g_layeredWidth = width;
        g_layeredHeight = height;
        return true;
    }

    void DestroyLayeredSurface()
    {
        if (g_layeredDc != nullptr && g_previousLayeredBitmap != nullptr)
        {
            SelectObject(g_layeredDc, g_previousLayeredBitmap);
        }
        if (g_layeredBitmap != nullptr)
        {
            DeleteObject(g_layeredBitmap);
        }
        if (g_layeredDc != nullptr)
        {
            DeleteDC(g_layeredDc);
        }
        g_layeredDc = nullptr;
        g_layeredBitmap = nullptr;
        g_previousLayeredBitmap = nullptr;
        g_layeredPixels = nullptr;
        g_layeredWidth = 0;
        g_layeredHeight = 0;
    }

    void UpdateLayeredAnimation(HWND hWnd)
    {
        RECT clientRect;
        GetClientRect(hWnd, &clientRect);
        const int width = clientRect.right;
        const int height = clientRect.bottom;
        if (width <= 0 || height <= 0)
        {
            return;
        }
        if (g_layeredDc == nullptr || width != g_layeredWidth || height != g_layeredHeight)
        {
            DestroyLayeredSurface();
            if (!CreateLayeredSurface(width, height))
            {
                return;
            }
        }

        if (g_closeAnimationActive)
        {
            DrawDustDisintegration();
        }
        else
        {
            Gdiplus::Bitmap canvas(width, height, width * 4,
                PixelFormat32bppPARGB, static_cast<BYTE*>(g_layeredPixels));
            Gdiplus::Graphics graphics(&canvas);
            graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
            DrawScatteredGlass(graphics, clientRect);
        }

        RECT windowRect = {};
        if (!GetWindowRect(hWnd, &windowRect))
        {
            return;
        }
        POINT destination = { windowRect.left, windowRect.top };
        POINT source = {};
        SIZE size = { width, height };
        const BYTE opacity = g_closeAnimationActive ? g_closeAnimationOpacity : 255;
        BLENDFUNCTION blend = { AC_SRC_OVER, 0, opacity, AC_SRC_ALPHA };
        UpdateLayeredWindow(hWnd, nullptr, &destination, &size, g_layeredDc,
            &source, 0, &blend, ULW_ALPHA);
    }

    struct PasswordDialogData
    {
        HINTERNET session = nullptr;
        ServerConfig config;
        bool authenticated = false;
    };

    INT_PTR CALLBACK PasswordDialogProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
    {
        auto* data = reinterpret_cast<PasswordDialogData*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));

        switch (message)
        {
        case WM_INITDIALOG:
            SetWindowLongPtrW(hDlg, GWLP_USERDATA, lParam);
            SetFocus(GetDlgItem(hDlg, kPasswordEditId));
            AnimateWindow(hDlg, 260, AW_BLEND | AW_ACTIVATE);
            return FALSE;

        case WM_COMMAND:
            if (LOWORD(wParam) == IDOK)
            {
                wchar_t enteredPassword[128] = {};
                GetDlgItemTextW(hDlg, kPasswordEditId, enteredPassword,
                    static_cast<int>(sizeof(enteredPassword) / sizeof(enteredPassword[0])));

                SetCursor(LoadCursor(nullptr, IDC_WAIT));
                VerifyResult result = VerifyResult::NetworkError;
                if (data != nullptr && data->session != nullptr)
                {
                    result = VerifyPasswordOnline(data->session, data->config, enteredPassword);
                }
                SetCursor(LoadCursor(nullptr, IDC_ARROW));

                if (result == VerifyResult::Verified)
                {
                    if (data != nullptr)
                    {
                        data->authenticated = true;
                    }
                    EndDialog(hDlg, IDOK);
                }
                else
                {
                    if (result == VerifyResult::RateLimited)
                    {
                        MessageBoxW(hDlg, L"尝试过于频繁，请稍后再试。", L"科技喵工作室",
                            MB_ICONWARNING | MB_OK);
                    }
                    else if (result == VerifyResult::NetworkError)
                    {
                        MessageBoxW(hDlg, L"无法连接验证服务，请检查网络或 server.txt 配置。",
                            L"科技喵工作室", MB_ICONWARNING | MB_OK);
                    }
                    EndDialog(hDlg, IDCANCEL);
                }
                return TRUE;
            }

            if (LOWORD(wParam) == IDCANCEL)
            {
                EndDialog(hDlg, IDCANCEL);
                return TRUE;
            }
            break;
        }

        return FALSE;
    }

    bool ShowPasswordDialog(HINSTANCE hInstance, HINTERNET session, const ServerConfig& config)
    {
        PasswordDialogData data;
        data.session = session;
        data.config = config;
        DialogBoxParamW(hInstance, MAKEINTRESOURCE(IDD_PASSWORD_DIALOG), nullptr,
            PasswordDialogProc, reinterpret_cast<LPARAM>(&data));
        return data.authenticated;
    }
}

int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
                     _In_opt_ HINSTANCE hPrevInstance,
                     _In_ LPWSTR    lpCmdLine,
                     _In_ int       nCmdShow)
{
    UNREFERENCED_PARAMETER(hPrevInstance);
    UNREFERENCED_PARAMETER(lpCmdLine);

    // WebView2 用 RAW_PIXELS 边界；进程若不声明 DPI 感知，Windows 缩放屏上会出现内容错位/裁切。
    HMODULE user32Module = GetModuleHandleW(L"user32.dll");
    using SetDpiContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    const auto setDpiContext = user32Module != nullptr
        ? reinterpret_cast<SetDpiContextFn>(
            GetProcAddress(user32Module, "SetProcessDpiAwarenessContext")) : nullptr;
    if (setDpiContext != nullptr)
    {
        setDpiContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
    else
    {
        SetProcessDPIAware();
    }

    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int index = 1; index < argc; ++index)
    {
        const std::wstring arg(argv[index]);
        if (arg == L"--close-effect=dust") g_closeEffectMode = 1;
        else if (arg == L"--close-effect=harmony") g_closeEffectMode = 2;
        else if (arg == L"--close-effect=random") g_closeEffectMode = 0;
    }
    const ServerConfig serverConfig = LoadServerConfig(argc, argv != nullptr ? argv : nullptr);
    g_serverConfig = serverConfig;
    if (argv != nullptr) LocalFree(argv);

    g_httpSession = WinHttpOpen(L"KJMGZS/2.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);

    std::wstring failureDetail;
    if (serverConfig.host.empty())
    {
        failureDetail = L"未配置后端地址。请在 exe 同目录放置 server.txt，或使用 --server= 参数指定服务地址。";
        MessageBoxW(nullptr, failureDetail.c_str(), L"缺少服务配置", MB_ICONERROR | MB_OK);
        if (g_httpSession != nullptr)
        {
            WinHttpCloseHandle(g_httpSession);
            g_httpSession = nullptr;
        }
        Gdiplus::GdiplusShutdown(gdiplusToken);
        return 1;
    }
    if (!LoadContentImages(g_httpSession, serverConfig, failureDetail))
    {
        MessageBoxW(nullptr, failureDetail.c_str(), L"无法加载内容", MB_ICONERROR | MB_OK);
        if (g_httpSession != nullptr)
        {
            WinHttpCloseHandle(g_httpSession);
            g_httpSession = nullptr;
        }
        CleanupImages();
        Gdiplus::GdiplusShutdown(gdiplusToken);
        return 1;
    }

    // 窗口清单以程序内嵌的 6 个站点为准，exe 同目录 windows.json 可覆盖；
    // 不再由线上 /api/windows 覆盖，避免服务端旧清单顶掉内置站点与图标。

    if (!ShowPasswordDialog(hInstance, g_httpSession, serverConfig))
    {
        if (g_httpSession != nullptr)
        {
            WinHttpCloseHandle(g_httpSession);
            g_httpSession = nullptr;
        }
        CleanupImages();
        Gdiplus::GdiplusShutdown(gdiplusToken);
        return 0;
    }

    // 初始化全局字符串
    LoadStringW(hInstance, IDS_APP_TITLE, szTitle, MAX_LOADSTRING);
    LoadStringW(hInstance, IDC_KJMGZS, szWindowClass, MAX_LOADSTRING);
    MyRegisterClass(hInstance);

    // 执行应用程序初始化:
    if (!InitInstance (hInstance, nCmdShow))
    {
        if (g_httpSession != nullptr)
        {
            WinHttpCloseHandle(g_httpSession);
            g_httpSession = nullptr;
        }
        CleanupImages();
        Gdiplus::GdiplusShutdown(gdiplusToken);
        return FALSE;
    }

    HACCEL hAccelTable = LoadAccelerators(hInstance, MAKEINTRESOURCE(IDC_KJMGZS));

    MSG msg;

    // 主消息循环:
    while (GetMessage(&msg, nullptr, 0, 0))
    {
        if (!TranslateAccelerator(msg.hwnd, hAccelTable, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }

    if (g_httpSession != nullptr)
    {
        WinHttpCloseHandle(g_httpSession);
        g_httpSession = nullptr;
    }
    CleanupImages();
    Gdiplus::GdiplusShutdown(gdiplusToken);
    return (int) msg.wParam;
}



//
//  函数: MyRegisterClass()
//
//  目标: 注册窗口类。
//
ATOM MyRegisterClass(HINSTANCE hInstance)
{
    WNDCLASSEXW wcex;

    wcex.cbSize = sizeof(WNDCLASSEX);

    wcex.style          = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    wcex.lpfnWndProc    = WndProc;
    wcex.cbClsExtra     = 0;
    wcex.cbWndExtra     = 0;
    wcex.hInstance      = hInstance;
    wcex.hIcon          = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_KJMGZS));
    wcex.hCursor        = LoadCursor(nullptr, IDC_ARROW);
    wcex.hbrBackground  = (HBRUSH)(COLOR_WINDOW+1);
    wcex.lpszMenuName   = nullptr;
    wcex.lpszClassName  = szWindowClass;
    wcex.hIconSm        = LoadIcon(wcex.hInstance, MAKEINTRESOURCE(IDI_SMALL));

    return RegisterClassExW(&wcex);
}

//
//   函数: InitInstance(HINSTANCE, int)
//
//   目标: 保存实例句柄并创建主窗口
//
//   注释:
//
//        在此函数中，我们在全局变量中保存实例句柄并
//        创建和显示主程序窗口。
//
BOOL InitInstance(HINSTANCE hInstance, int nCmdShow)
{
   UNREFERENCED_PARAMETER(nCmdShow);
   hInst = hInstance; // 将实例句柄存储在全局变量中

   const DWORD mainWindowStyle = WS_OVERLAPPED | WS_THICKFRAME
       | WS_MINIMIZEBOX | WS_MAXIMIZEBOX
       | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
   MONITORINFO monitorInfo{ sizeof(monitorInfo) };
   GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &monitorInfo);
   const RECT& work = monitorInfo.rcWork;
   const int mainWidth = (std::min)(1200, static_cast<int>(work.right - work.left - 80));
   const int mainHeight = (std::min)(760, static_cast<int>(work.bottom - work.top - 100));
   const int mainLeft = static_cast<int>(work.left + (work.right - work.left - mainWidth) / 2);
   const int mainTop = static_cast<int>(work.top + (work.bottom - work.top - mainHeight) / 2);
   g_mainWindow = CreateWindowW(szWindowClass, szTitle, mainWindowStyle,
      mainLeft, mainTop, mainWidth, mainHeight, nullptr, nullptr, hInstance, nullptr);

   if (!g_mainWindow)
   {
      return FALSE;
   }

   LONG_PTR currentWindowStyle = GetWindowLongPtrW(g_mainWindow, GWL_STYLE);
   currentWindowStyle &= ~static_cast<LONG_PTR>(WS_CAPTION);
   SetWindowLongPtrW(g_mainWindow, GWL_STYLE, currentWindowStyle);
   SetWindowPos(g_mainWindow, nullptr, 0, 0, 0, 0,
      SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);

   g_animationWindow = CreateWindowExW(
      WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
      szWindowClass, L"", WS_POPUP,
      0, 0, GetSystemMetrics(SM_CXVIRTUALSCREEN),
      GetSystemMetrics(SM_CYVIRTUALSCREEN), nullptr, nullptr, hInstance, nullptr);

   if (!g_animationWindow)
   {
       DestroyWindow(g_mainWindow);
       g_mainWindow = nullptr;
       return FALSE;
   }

   const int screenX = GetSystemMetrics(SM_XVIRTUALSCREEN);
   const int screenY = GetSystemMetrics(SM_YVIRTUALSCREEN);
   const int screenWidth = GetSystemMetrics(SM_CXVIRTUALSCREEN);
   const int screenHeight = GetSystemMetrics(SM_CYVIRTUALSCREEN);
   SetWindowPos(g_animationWindow, HWND_TOPMOST, screenX, screenY,
      screenWidth, screenHeight, SWP_NOACTIVATE | SWP_SHOWWINDOW);

   // 图片已在此之前加载完成；从碎片开始显示时计时，至少停留两秒再合成。
   g_animationStart = GetTickCount64();
   SetTimer(g_animationWindow, kAnimationTimerId, 16, nullptr);
   ShowWindow(g_animationWindow, SW_SHOW);
   UpdateWindow(g_animationWindow);

    kjmgzs::DesktopHost::Instance().Initialize(hInstance, g_mainWindow);
   // 背景静态缓存，不再启动常驻背景重绘定时器
   // 启动 5 秒后首次检查，之后每 30 分钟检查一次
   g_updateLastCheck = GetTickCount64() - (kUpdateCheckIntervalMs - kUpdateStartDelayMs);
   SetTimer(g_mainWindow, kUpdateTimerId, 60000, nullptr);

   return TRUE;
}

//
//  函数: WndProc(HWND, UINT, WPARAM, LPARAM)
//
//  目标: 处理主窗口的消息。
//
//  WM_COMMAND  - 处理应用程序菜单
//  WM_PAINT    - 绘制主窗口
//  WM_DESTROY  - 发送退出消息并返回
//
//
LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        break;
    case WM_NCHITTEST:
        if (hWnd == g_mainWindow)
        {
            const LRESULT hit = DefWindowProc(hWnd, message, wParam, lParam);
            if (hit != HTCLIENT)
            {
                return hit;
            }
            POINT point = {
                static_cast<short>(LOWORD(lParam)),
                static_cast<short>(HIWORD(lParam))
            };
            ScreenToClient(hWnd, &point);
            RECT clientRect;
            GetClientRect(hWnd, &clientRect);
            if (point.y >= 0 && point.y < kCaptionHeight)
            {
                return HitTestCaptionButton(point.x, point.y, clientRect.right) >= 0
                    ? HTCLIENT : HTCAPTION;
            }
            return HTCLIENT;
        }
        break;
    case WM_MOUSEMOVE:
        if (hWnd == g_mainWindow)
        {
            TRACKMOUSEEVENT tracking = { sizeof(TRACKMOUSEEVENT), TME_LEAVE, hWnd, 0 };
            TrackMouseEvent(&tracking);
            POINT point = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            RECT clientRect;
            GetClientRect(hWnd, &clientRect);
            const int hoverButton = HitTestCaptionButton(point.x, point.y, clientRect.right);
            if (hoverButton != g_hoverCaptionButton)
            {
                g_hoverCaptionButton = hoverButton;
                InvalidateCaptionButtonsRegion(hWnd);
            }
            const int hoverDock = HitTestDock(point, clientRect);
            if (hoverDock != g_hoverDock)
            {
                g_hoverDock = hoverDock;
                g_dockHoverStart = GetTickCount64();
                g_dockAnimating = true;
                SetTimer(hWnd, kDockTimerId, 24, nullptr);
                InvalidateDockRegion(hWnd);
            }
            const RECT aboutClose = GetAboutCloseRect(clientRect);
            const bool hoverAboutClose = g_aboutVisible &&
                PtInRect(&aboutClose, point) != FALSE;
            if (hoverAboutClose != g_hoverAboutClose)
            {
                g_hoverAboutClose = hoverAboutClose;
                InvalidateRect(hWnd, nullptr, FALSE);
            }
            const RECT aboutUpdate = GetAboutUpdateRect(clientRect);
            const bool hoverAboutUpdate = g_aboutVisible &&
                PtInRect(&aboutUpdate, point) != FALSE;
            if (hoverAboutUpdate != g_hoverAboutUpdate)
            {
                g_hoverAboutUpdate = hoverAboutUpdate;
                InvalidateRect(hWnd, nullptr, FALSE);
            }
            const RECT aboutSession = GetAboutSessionRect(clientRect);
            const bool hoverAboutSession = g_aboutVisible &&
                PtInRect(&aboutSession, point) != FALSE;
            if (hoverAboutSession != g_hoverAboutSession)
            {
                g_hoverAboutSession = hoverAboutSession;
                InvalidateRect(hWnd, nullptr, FALSE);
            }
            int hoverSessionSite = -1;
            bool hoverSessionClose = false;
            bool hoverSessionClear = false;
            bool hoverSessionDone = false;
            if (g_sessionVisible)
            {
                const RECT sessionClose = GetSessionCloseRect(clientRect);
                const RECT sessionClear = GetSessionClearRect(clientRect);
                const RECT sessionDone = GetSessionDoneRect(clientRect);
                hoverSessionClose = PtInRect(&sessionClose, point) != FALSE;
                hoverSessionClear = PtInRect(&sessionClear, point) != FALSE;
                hoverSessionDone = PtInRect(&sessionDone, point) != FALSE;
                const int count = (std::min)(6, static_cast<int>(
                    kjmgzs::DesktopHost::Instance().Config().items.size()));
                for (int index = 0; index < count; ++index)
                {
                    const RECT siteRect = GetSessionSiteRect(clientRect, index);
                    if (PtInRect(&siteRect, point))
                    {
                        hoverSessionSite = index;
                        break;
                    }
                }
            }
            if (hoverSessionSite != g_hoverSessionSite
                || hoverSessionClose != g_hoverSessionClose
                || hoverSessionClear != g_hoverSessionClear
                || hoverSessionDone != g_hoverSessionDone)
            {
                g_hoverSessionSite = hoverSessionSite;
                g_hoverSessionClose = hoverSessionClose;
                g_hoverSessionClear = hoverSessionClear;
                g_hoverSessionDone = hoverSessionDone;
                InvalidateRect(hWnd, nullptr, FALSE);
            }
        }
        break;
    case WM_MOUSELEAVE:
        if (hWnd == g_mainWindow)
        {
            if (g_hoverCaptionButton != -1 || g_hoverDock != -1 || g_hoverAboutClose
                || g_hoverAboutUpdate || g_hoverAboutSession || g_hoverSessionSite >= 0
                || g_hoverSessionClose || g_hoverSessionClear || g_hoverSessionDone)
            {
                g_hoverCaptionButton = -1;
                g_hoverDock = -1;
                g_hoverAboutClose = false;
                g_hoverAboutUpdate = false;
                g_hoverAboutSession = false;
                g_hoverSessionSite = -1;
                g_hoverSessionClose = false;
                g_hoverSessionClear = false;
                g_hoverSessionDone = false;
                g_dockAnimating = true;
                SetTimer(hWnd, kDockTimerId, 16, nullptr);
                InvalidateRect(hWnd, nullptr, FALSE);
            }
        }
        break;
    case WM_LBUTTONDOWN:
        if (hWnd == g_mainWindow)
        {
            POINT point = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            RECT clientRect;
            GetClientRect(hWnd, &clientRect);
            if (g_sessionVisible)
            {
                const RECT sessionPanel = GetSessionPanelRect(clientRect);
                const RECT sessionClose = GetSessionCloseRect(clientRect);
                const RECT sessionClear = GetSessionClearRect(clientRect);
                const RECT sessionDone = GetSessionDoneRect(clientRect);
                if (PtInRect(&sessionClose, point) || PtInRect(&sessionDone, point))
                {
                    g_sessionVisible = false;
                    g_hoverSessionSite = -1;
                    g_hoverSessionClose = false;
                    g_hoverSessionClear = false;
                    g_hoverSessionDone = false;
                    InvalidateRect(hWnd, nullptr, FALSE);
                    return 0;
                }
                if (PtInRect(&sessionClear, point))
                {
                    g_sessionStatus = kjmgzs::DesktopHost::Instance().ClearSessionData()
                        ? L"已清除登录态，请重新打开站点登录" : L"清除失败，请稍后重试";
                    InvalidateRect(hWnd, nullptr, FALSE);
                    return 0;
                }
                const int count = (std::min)(6, static_cast<int>(
                    kjmgzs::DesktopHost::Instance().Config().items.size()));
                for (int index = 0; index < count; ++index)
                {
                    const RECT siteRect = GetSessionSiteRect(clientRect, index);
                    if (PtInRect(&siteRect, point))
                    {
                        const POINT center{ (siteRect.left + siteRect.right) / 2,
                            (siteRect.top + siteRect.bottom) / 2 };
                        g_sessionVisible = false;
                        g_hoverSessionSite = -1;
                        kjmgzs::DesktopHost::Instance().Activate(index, center);
                        InvalidateRect(hWnd, nullptr, FALSE);
                        return 0;
                    }
                }
                if (PtInRect(&sessionPanel, point)) return 0;
            }
            if (g_aboutVisible)
            {
                const RECT aboutClose = GetAboutCloseRect(clientRect);
                const RECT aboutPanel = GetAboutPanelRect(clientRect);
                if (PtInRect(&aboutClose, point))
                {
                    g_aboutVisible = false;
                    g_hoverAboutClose = false;
                    InvalidateRect(hWnd, nullptr, FALSE);
                    return 0;
                }
                if (PtInRect(&aboutPanel, point))
                {
                    const RECT aboutUpdate = GetAboutUpdateRect(clientRect);
                    const RECT aboutSession = GetAboutSessionRect(clientRect);
                    if (PtInRect(&aboutUpdate, point))
                    {
                        StartAutoUpdateCheck(true);
                        InvalidateRect(hWnd, nullptr, FALSE);
                    }
                    else if (PtInRect(&aboutSession, point))
                    {
                        g_aboutVisible = false;
                        g_sessionVisible = true;
                        g_hoverAboutClose = false;
                        g_hoverAboutUpdate = false;
                        g_hoverAboutSession = false;
                        g_sessionStatus = L"清除后需重新登录";
                        InvalidateRect(hWnd, nullptr, FALSE);
                    }
                    return 0;
                }
            }
            const int button = HitTestCaptionButton(point.x, point.y, clientRect.right);
            if (button >= 0)
            {
                // 按下即执行，不依赖鼠标捕获 + 抬起 + WM_SYSCOMMAND 的间接链路；
                // 无 WS_SYSMENU 的自绘窗口上 SC_CLOSE 可能被系统吞掉，直接投递 WM_CLOSE。
                if (button == 0)
                {
                    SendMessageW(hWnd, WM_CLOSE, 0, 0);
                }
                else if (button == 1)
                {
                    ShowWindow(hWnd, IsZoomed(hWnd) ? SW_RESTORE : SW_MAXIMIZE);
                }
                else if (button == 2)
                {
                    ShowWindow(hWnd, SW_MINIMIZE);
                }
                else
                {
                    g_aboutVisible = !g_aboutVisible;
                    g_sessionVisible = false;
                    g_hoverAboutClose = false;
                    g_hoverAboutUpdate = false;
                    g_hoverAboutSession = false;
                    InvalidateRect(hWnd, nullptr, FALSE);
                }
                return 0;
            }
            const int dockItem = HitTestDock(point, clientRect);
            if (dockItem >= 0)
            {
                g_pressedDock = dockItem;
                SetCapture(hWnd);
                return 0;
            }
            if (point.y >= 0 && point.y < kCaptionHeight)
            {
                ReleaseCapture();
                POINT screenPoint = point;
                ClientToScreen(hWnd, &screenPoint);
                SendMessageW(hWnd, WM_NCLBUTTONDOWN, HTCAPTION,
                    MAKELPARAM(screenPoint.x, screenPoint.y));
                return 0;
            }
        }
        break;
    case WM_LBUTTONDBLCLK:
        if (hWnd == g_mainWindow)
        {
            POINT point = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            RECT clientRect;
            GetClientRect(hWnd, &clientRect);
            if (point.y >= 0 && point.y < kCaptionHeight
                && HitTestCaptionButton(point.x, point.y, clientRect.right) < 0)
            {
                ShowWindow(hWnd, IsZoomed(hWnd) ? SW_RESTORE : SW_MAXIMIZE);
                return 0;
            }
        }
        break;
    case WM_LBUTTONUP:
        if (hWnd == g_mainWindow && g_pressedDock >= 0)
        {
            POINT point = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            RECT clientRect;
            GetClientRect(hWnd, &clientRect);
            const int pressed = g_pressedDock;
            g_pressedDock = -1;
            if (GetCapture() == hWnd) ReleaseCapture();
            if (HitTestDock(point, clientRect) == pressed)
            {
                const int pageCount = static_cast<int>(
                    kjmgzs::DesktopHost::Instance().Config().items.size());
                if (pressed < pageCount)
                {
                    const POINT center = GetDockIconCenter(pressed, clientRect);
                    kjmgzs::DesktopHost::Instance().Activate(pressed, center);
                }
                else
                {
                    g_aboutVisible = !g_aboutVisible;
                    g_sessionVisible = false;
                    g_hoverAboutClose = false;
                    g_hoverAboutUpdate = false;
                    g_hoverAboutSession = false;
                    InvalidateRect(hWnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        if (hWnd == g_mainWindow && g_pressedCaptionButton >= 0)
        {
            g_pressedCaptionButton = -1;
            if (GetCapture() == hWnd) ReleaseCapture();
        }
        break;
    case WM_SIZE:
        if (hWnd == g_mainWindow)
        {
            kjmgzs::DesktopHost::Instance().OnParentResized();
            g_aboutVisible = false;
            g_sessionVisible = false;
            g_hoverAboutClose = false;
            g_hoverAboutUpdate = false;
            g_hoverAboutSession = false;
            g_hoverSessionSite = -1;
            g_hoverSessionClose = false;
            g_hoverSessionClear = false;
            g_hoverSessionDone = false;
            InvalidateRect(hWnd, nullptr, FALSE);
        }
        break;
    case WM_SYSCOMMAND:
        // 屏蔽系统菜单，全部改用自绘标题栏与 Dock。
        if ((wParam & 0xFFF0) == SC_KEYMENU || (wParam & 0xFFF0) == SC_MOUSEMENU)
        {
            return 0;
        }
        break;
    case WM_CONTEXTMENU:
        if (hWnd == g_mainWindow)
        {
            return 0;
        }
        break;
    case WM_CLOSE:
        if (hWnd == g_mainWindow)
        {
            kjmgzs::DesktopHost::Instance().CloseAll();
            if (g_closeAnimationActive)
            {
                return 0;
            }
            if (g_animationWindow == nullptr || !CaptureMainWindowForClose(hWnd))
            {
                DestroyWindow(hWnd);
                return 0;
            }

            g_closeAnimationActive = true;
            g_closeAnimationStart = GetTickCount64();
            if (g_closeEffectMode == 1)
            {
                g_closeHarmonyParticles = false;
            }
            else if (g_closeEffectMode == 2)
            {
                g_closeHarmonyParticles = true;
            }
            else
            {
                // 使用系统 CSPRNG 取一位，避免 GetTickCount64/PID/TID 低位规律导致连抽同一特效
                unsigned int randomBits = 0;
                if (rand_s(&randomBits) == 0)
                {
                    g_closeHarmonyParticles = (randomBits & 1u) != 0;
                }
                else
                {
                    const unsigned int effectSeed = FragmentHash(static_cast<unsigned int>(
                        g_closeAnimationStart ^ GetCurrentProcessId() ^ GetCurrentThreadId()));
                    g_closeHarmonyParticles = (effectSeed & 1u) != 0;
                }
            }
            KillTimer(g_animationWindow, kAnimationTimerId);
            if (SetTimer(g_animationWindow, kAnimationTimerId, 33, nullptr) == 0)
            {
                g_closeAnimationActive = false;
                delete g_closeSnapshot;
                g_closeSnapshot = nullptr;
                DestroyWindow(hWnd);
                return 0;
            }

            const int snapshotWidth = static_cast<int>(g_closeSnapshot->GetWidth());
            const int snapshotHeight = static_cast<int>(g_closeSnapshot->GetHeight());
            int animationWidth = snapshotWidth;
            MONITORINFO monitorInfo = {};
            monitorInfo.cbSize = sizeof(monitorInfo);
            const HMONITOR monitor = MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST);
            if (GetMonitorInfoW(monitor, &monitorInfo))
            {
                const int widthToMonitorEdge = monitorInfo.rcMonitor.right - g_closeOriginX;
                if (widthToMonitorEdge > animationWidth)
                {
                    animationWidth = widthToMonitorEdge;
                }
            }
            SetWindowPos(g_animationWindow, HWND_TOPMOST,
                g_closeOriginX, g_closeOriginY, animationWidth, snapshotHeight,
                SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            DestroyLayeredSurface();
            UpdateLayeredAnimation(g_animationWindow);
            ShowWindow(g_animationWindow, SW_SHOWNOACTIVATE);
            ShowWindow(hWnd, SW_HIDE);
            return 0;
        }
        break;
    case WM_TIMER:
        if (hWnd == g_mainWindow && wParam == kDockTimerId)
        {
            const double elapsed = static_cast<double>(GetTickCount64() - g_dockHoverStart);
            const double target = (g_hoverDock >= 0) ? 1.0 : 0.0;
            const double step = elapsed / 160.0;
            if (g_dockHoverProgress < target)
            {
                g_dockHoverProgress = (std::min)(target, g_dockHoverProgress + step);
            }
            else
            {
                g_dockHoverProgress = (std::max)(target, g_dockHoverProgress - step);
            }
            InvalidateDockRegion(hWnd);
            if (g_dockHoverProgress == target)
            {
                KillTimer(hWnd, kDockTimerId);
                g_dockAnimating = false;
            }
            return 0;
        }
        if (hWnd == g_mainWindow && wParam == kUpdateTimerId)
        {
            const ULONGLONG elapsed = GetTickCount64() - g_updateLastCheck;
            if (elapsed >= kUpdateCheckIntervalMs && !g_updateBusy.load())
            {
                StartAutoUpdateCheck(false);
            }
            return 0;
        }
        if (wParam == kAnimationTimerId && hWnd == g_animationWindow)
        {
            if (g_closeAnimationActive)
            {
                if (GetTickCount64() - g_closeAnimationStart >= kCloseAnimationDuration)
                {
                    KillTimer(hWnd, kAnimationTimerId);
                    g_closeAnimationActive = false;
                    if (g_mainWindow != nullptr)
                    {
                        DestroyWindow(g_mainWindow);
                    }
                    ShowWindow(hWnd, SW_HIDE);
                    DestroyWindow(hWnd);
                }
                else
                {
                    InvalidateRect(hWnd, nullptr, FALSE);
                }
            }
            else if (GetTickCount64() - g_animationStart
                >= kFragmentDisplayDelay + kAnimationDuration + 500)
            {
                KillTimer(hWnd, kAnimationTimerId);
                ShowWindow(hWnd, SW_HIDE);
                if (g_mainWindow != nullptr)
                {
                    AnimateWindow(g_mainWindow, 360, AW_BLEND | AW_ACTIVATE);
                    ShowWindow(g_mainWindow, SW_SHOW);
                    InvalidateRect(g_mainWindow, nullptr, TRUE);
                    UpdateWindow(g_mainWindow);
                }
            }
            else
            {
                InvalidateRect(hWnd, nullptr, FALSE);
            }
        }
        break;
    case WM_COMMAND:
        {
            int wmId = LOWORD(wParam);
            // 分析菜单选择:
            switch (wmId)
            {
            case IDM_ABOUT:
                g_aboutVisible = !g_aboutVisible;
                g_sessionVisible = false;
                g_hoverAboutClose = false;
                g_hoverAboutUpdate = false;
                g_hoverAboutSession = false;
                InvalidateRect(hWnd, nullptr, FALSE);
                break;
            case IDM_EXIT:
                SendMessageW(hWnd, WM_CLOSE, 0, 0);
                break;
            default:
                return DefWindowProc(hWnd, message, wParam, lParam);
            }
        }
        break;
    case WM_PAINT:
        {
            PAINTSTRUCT ps;
            BeginPaint(hWnd, &ps);
            if (hWnd == g_animationWindow)
            {
                UpdateLayeredAnimation(hWnd);
                EndPaint(hWnd, &ps);
                break;
            }

            RECT clientRect;
            GetClientRect(hWnd, &clientRect);
            if (g_mainBufferDc == nullptr || g_mainBufferWidth != clientRect.right
                || g_mainBufferHeight != clientRect.bottom)
            {
                if (g_mainBufferDc != nullptr)
                {
                    if (g_previousMainBitmap != nullptr)
                    {
                        SelectObject(g_mainBufferDc, g_previousMainBitmap);
                    }
                    DeleteDC(g_mainBufferDc);
                    g_mainBufferDc = nullptr;
                    g_previousMainBitmap = nullptr;
                }
                if (g_mainBufferBitmap != nullptr)
                {
                    DeleteObject(g_mainBufferBitmap);
                    g_mainBufferBitmap = nullptr;
                }
                g_mainBufferWidth = 0;
                g_mainBufferHeight = 0;
                g_mainBufferDc = CreateCompatibleDC(ps.hdc);
                if (g_mainBufferDc != nullptr)
                {
                    g_mainBufferBitmap = CreateCompatibleBitmap(ps.hdc,
                        clientRect.right, clientRect.bottom);
                    if (g_mainBufferBitmap != nullptr)
                    {
                        g_previousMainBitmap = SelectObject(g_mainBufferDc, g_mainBufferBitmap);
                        g_mainBufferWidth = clientRect.right;
                        g_mainBufferHeight = clientRect.bottom;
                    }
                }
            }
            const bool useBuffer = g_mainBufferDc != nullptr
                && g_mainBufferBitmap != nullptr && g_previousMainBitmap != nullptr
                && g_previousMainBitmap != HGDI_ERROR;
            HDC paintDc = useBuffer ? g_mainBufferDc : ps.hdc;
            {
                Gdiplus::Graphics graphics(paintDc);
                DrawStudioContent(graphics, clientRect);
                DrawCaptionButtons(graphics, hWnd, clientRect.right);
                if (useBuffer)
                {
                    graphics.Flush(Gdiplus::FlushIntentionSync);
                    BitBlt(ps.hdc, 0, 0, clientRect.right, clientRect.bottom,
                        g_mainBufferDc, 0, 0, SRCCOPY);
                }
            }
            EndPaint(hWnd, &ps);
        }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_DESTROY:
        KillTimer(hWnd, kAnimationTimerId);
        KillTimer(hWnd, kDockTimerId);
        KillTimer(hWnd, kBackdropTimerId);
        KillTimer(hWnd, kUpdateTimerId);
        if (hWnd == g_animationWindow)
        {
            g_animationWindow = nullptr;
            DestroyLayeredSurface();
        }
        if (hWnd == g_mainWindow)
        {
            delete g_closeSnapshot;
            g_closeSnapshot = nullptr;
            g_backdropCache.reset();
            if (g_mainBufferDc != nullptr)
            {
                if (g_previousMainBitmap != nullptr)
                {
                    SelectObject(g_mainBufferDc, g_previousMainBitmap);
                }
                DeleteDC(g_mainBufferDc);
                g_mainBufferDc = nullptr;
                g_previousMainBitmap = nullptr;
            }
            if (g_mainBufferBitmap != nullptr)
            {
                DeleteObject(g_mainBufferBitmap);
                g_mainBufferBitmap = nullptr;
            }
            g_mainBufferWidth = 0;
            g_mainBufferHeight = 0;
            g_mainWindow = nullptr;
            kjmgzs::DesktopHost::Instance().Shutdown();
            PostQuitMessage(0);
        }
        break;
    default:
        return DefWindowProc(hWnd, message, wParam, lParam);
    }
    return 0;
}

// “关于”框的消息处理程序。
INT_PTR CALLBACK About(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
{
    UNREFERENCED_PARAMETER(lParam);
    switch (message)
    {
    case WM_INITDIALOG:
        return (INT_PTR)TRUE;

    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)
        {
            EndDialog(hDlg, LOWORD(wParam));
            return (INT_PTR)TRUE;
        }
        break;
    }
    return (INT_PTR)FALSE;
}
