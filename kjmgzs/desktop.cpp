#ifndef NOMINMAX
#define NOMINMAX
#endif
// WebView2 主窗口内嵌子窗口工作台：Gandi 深色视觉 + macOS 交通灯 + Windows 原生窗口交互
#include "desktop.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include <dwmapi.h>
#include <gdiplus.h>
#include <objbase.h>
#include <objidl.h>
#include <shlobj.h>
#include <windowsx.h>
#include <shellapi.h>
#include <wrl/client.h>

#include "WebView2.h"
#include "Resource.h"

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdiplus.lib")

namespace kjmgzs
{
    namespace
    {
        constexpr int kCaptionHeight = 40;
        constexpr int kTrafficRadius = 6;
        constexpr int kTrafficGap = 20;
        constexpr int kTrafficStartX = 20;
        // 给 WebView2 四周留出父窗口边框，边缘拖拽热点才不会被网页子窗口吞掉；
        // 右下角加宽并绘制可见手柄，方便鼠标拖动缩放。
        constexpr int kFrameBorder = 12;
        constexpr int kFrameBorderRight = 20;
        constexpr int kFrameBorderBottom = 22;
        constexpr int kResizeGrip = 12;
        constexpr int kResizeCorner = 24;
        constexpr int kWorkspaceMarginX = 22;
        constexpr int kWorkspaceTop = 18;
        constexpr int kDockClearance = 108;   // 主窗口底部 Dock 胶囊高度 + 留白
        constexpr int kMinChildW = 360;
        constexpr int kMinChildH = 240;
        constexpr UINT_PTR kAnimTimerId = 41;
        constexpr UINT_PTR kBoundsRefreshTimerId = 42;
        constexpr int kAnimFrameMs = 24;
        constexpr ULONGLONG kOpenDuration = 260;
        constexpr ULONGLONG kRestoreDuration = 240;

        const wchar_t* kWindowClassName = L"KJMGZS_WEB_CHILD_V2";

        using Microsoft::WRL::ComPtr;

        // 通用 COM 回调基类
        template <typename Interface>
        class ComHandler : public Interface
        {
        public:
            ULONG STDMETHODCALLTYPE AddRef() override
            {
                return static_cast<ULONG>(InterlockedIncrement(&ref_));
            }
            ULONG STDMETHODCALLTYPE Release() override
            {
                const ULONG count = static_cast<ULONG>(InterlockedDecrement(&ref_));
                if (count == 0)
                {
                    delete this;
                }
                return count;
            }
            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
            {
                if (riid == IID_IUnknown || riid == __uuidof(Interface))
                {
                    *ppv = static_cast<Interface*>(this);
                    AddRef();
                    return S_OK;
                }
                *ppv = nullptr;
                return E_NOINTERFACE;
            }

        protected:
            virtual ~ComHandler() = default;

        private:
            LONG ref_ = 1;
        };

        class EnvCreatedHandler : public ComHandler<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>
        {
        public:
            explicit EnvCreatedHandler(std::function<void(HRESULT, ICoreWebView2Environment*)> cb)
                : cb_(std::move(cb)) {}
            HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, ICoreWebView2Environment* env) override
            {
                cb_(errorCode, env);
                return S_OK;
            }
        private:
            std::function<void(HRESULT, ICoreWebView2Environment*)> cb_;
        };

        class ControllerCreatedHandler : public ComHandler<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>
        {
        public:
            explicit ControllerCreatedHandler(std::function<void(HRESULT, ICoreWebView2Controller*)> cb)
                : cb_(std::move(cb)) {}
            HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, ICoreWebView2Controller* controller) override
            {
                cb_(errorCode, controller);
                return S_OK;
            }
        private:
            std::function<void(HRESULT, ICoreWebView2Controller*)> cb_;
        };

        class ClearBrowsingDataHandler : public ComHandler<ICoreWebView2ClearBrowsingDataCompletedHandler>
        {
        public:
            explicit ClearBrowsingDataHandler(std::function<void(HRESULT)> cb)
                : cb_(std::move(cb)) {}
            HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode) override
            {
                cb_(errorCode);
                return S_OK;
            }
        private:
            std::function<void(HRESULT)> cb_;
        };

        class NewWindowHandler : public ComHandler<ICoreWebView2NewWindowRequestedEventHandler>
        {
        public:
            explicit NewWindowHandler(ComPtr<ICoreWebView2> target) : target_(std::move(target)) {}
            HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender,
                ICoreWebView2NewWindowRequestedEventArgs* args) override
            {
                UNREFERENCED_PARAMETER(sender);
                if (args != nullptr)
                {
                    // 网页内的 target=_blank 统一在本子窗口打开，绝不弹出外部浏览器窗口。
                    LPWSTR uri = nullptr;
                    if (SUCCEEDED(args->get_Uri(&uri)) && uri != nullptr && target_ != nullptr)
                    {
                        target_->Navigate(uri);
                        CoTaskMemFree(uri);
                    }
                    args->put_Handled(TRUE);
                }
                return S_OK;
            }
        private:
            ComPtr<ICoreWebView2> target_;
        };

        struct WebWindow
        {
            int index = -1;
            HWND hwnd = nullptr;
            UINT64 generation = 0;
            ComPtr<ICoreWebView2Controller> controller;
            ComPtr<ICoreWebView2> webview;
            EventRegistrationToken newWindowToken = {};
            bool open = false;
            bool minimized = false;
            bool visible = false;
            bool maximized = false;
            bool active = false;
            bool loadError = false;
            int hoverTraffic = -1;
            RECT rect = {};          // 主窗口客户区坐标
            RECT restoreRect = {};
            POINT anchor = {};       // Dock 图标中心，主窗口客户区坐标

            enum class DragMode { None, Move, Left, Right, Top, Bottom,
                TopLeft, TopRight, BottomLeft, BottomRight };
            DragMode drag = DragMode::None;
            POINT dragStartParent = {};
            RECT dragStartRect = {};

            enum class AnimKind { None, Open, Close, Minimize, Restore };
            AnimKind anim = AnimKind::None;
            ULONGLONG animStart = 0;
            RECT animFrom = {};
            RECT animTo = {};
        };

        // ---------------- 极简 UTF-8 JSON 解析（仅用于 windows.json） ----------------
        class JsonReader
        {
        public:
            explicit JsonReader(const std::string& text) : p_(text.data()), end_(text.data() + text.size()) {}

            void ParseConfig(DesktopConfig& cfg)
            {
                SkipWs();
                if (!Consume('{')) return;
                while (true)
                {
                    SkipWs();
                    if (Consume('}')) break;
                    const std::string key = ParseString();
                    SkipWs();
                    if (!Consume(':')) break;
                    if (key == "windowWidth")
                    {
                        int value = 0;
                        if (ParseInt(value) && value >= 480 && value <= 3840) cfg.windowWidth = value;
                    }
                    else if (key == "windowHeight")
                    {
                        int value = 0;
                        if (ParseInt(value) && value >= 320 && value <= 2160) cfg.windowHeight = value;
                    }
                    else if (key == "items")
                    {
                        ParseItems(cfg.items);
                    }
                    else
                    {
                        SkipValue();
                    }
                    SkipWs();
                    if (!Consume(',')) break;
                }
            }

        private:
            const char* p_ = nullptr;
            const char* end_ = nullptr;

            void SkipWs()
            {
                while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) ++p_;
            }
            bool Consume(char c)
            {
                SkipWs();
                if (p_ < end_ && *p_ == c) { ++p_; return true; }
                return false;
            }
            static void AppendUtf8(std::string& out, unsigned int code)
            {
                if (code <= 0x7f) out.push_back(static_cast<char>(code));
                else if (code <= 0x7ff)
                {
                    out.push_back(static_cast<char>(0xc0 | (code >> 6)));
                    out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
                }
                else if (code <= 0xffff)
                {
                    out.push_back(static_cast<char>(0xe0 | (code >> 12)));
                    out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
                    out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
                }
                else
                {
                    out.push_back(static_cast<char>(0xf0 | (code >> 18)));
                    out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3f)));
                    out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
                    out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
                }
            }
            std::string ParseString()
            {
                std::string out;
                if (!Consume('"')) return out;
                while (p_ < end_ && *p_ != '"')
                {
                    unsigned char c = static_cast<unsigned char>(*p_++);
                    if (c == '\\' && p_ < end_)
                    {
                        const char esc = *p_++;
                        switch (esc)
                        {
                        case 'n': out.push_back('\n'); break;
                        case 'r': out.push_back('\r'); break;
                        case 't': out.push_back('\t'); break;
                        case 'u':
                        {
                            unsigned int code = 0;
                            for (int i = 0; i < 4 && p_ < end_; ++i)
                            {
                                const char h = *p_++;
                                code <<= 4;
                                if (h >= '0' && h <= '9') code |= static_cast<unsigned int>(h - '0');
                                else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned int>(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned int>(h - 'A' + 10);
                            }
                            AppendUtf8(out, code);
                            break;
                        }
                        default: out.push_back(esc); break;
                        }
                    }
                    else
                    {
                        out.push_back(static_cast<char>(c));
                    }
                }
                Consume('"');
                return out;
            }
            bool ParseInt(int& out)
            {
                SkipWs();
                const char* start = p_;
                bool negative = false;
                if (p_ < end_ && *p_ == '-') { negative = true; ++p_; }
                int value = 0;
                bool any = false;
                while (p_ < end_ && *p_ >= '0' && *p_ <= '9')
                {
                    value = value * 10 + (*p_ - '0');
                    ++p_;
                    any = true;
                }
                if (!any) { p_ = start; return false; }
                out = negative ? -value : value;
                return true;
            }
            void SkipValue()
            {
                SkipWs();
                if (p_ >= end_) return;
                if (*p_ == '"') { ParseString(); return; }
                if (*p_ == '{' || *p_ == '[')
                {
                    ++p_;
                    int depth = 1;
                    while (p_ < end_ && depth > 0)
                    {
                        if (*p_ == '"') { ParseString(); continue; }
                        if (*p_ == '{' || *p_ == '[') ++depth;
                        else if (*p_ == '}' || *p_ == ']') --depth;
                        ++p_;
                    }
                    return;
                }
                while (p_ < end_ && *p_ != ',' && *p_ != '}' && *p_ != ']') ++p_;
            }
            void ParseItems(std::vector<WebPageItem>& items)
            {
                if (!Consume('[')) return;
                while (true)
                {
                    SkipWs();
                    if (Consume(']')) break;
                    if (!Consume('{')) break;
                    WebPageItem item;
                    while (true)
                    {
                        SkipWs();
                        if (Consume('}')) break;
                        const std::string key = ParseString();
                        SkipWs();
                        if (!Consume(':')) break;
                        const std::string val = ParseString();
                        if (key == "id") item.id = Utf8ToWide(val);
                        else if (key == "title") item.title = Utf8ToWide(val);
                        else if (key == "url") item.url = Utf8ToWide(val);
                        else if (key == "accent") item.accent = Utf8ToWide(val);
                        else if (key == "icon") item.icon = Utf8ToWide(val);
                        else if (key == "glyph") item.glyph = Utf8ToWide(val);
                        else if (key == "subtitle") item.subtitle = Utf8ToWide(val);
                        SkipWs();
                        if (!Consume(',')) break;
                    }
                    if (!item.title.empty() && items.size() < 8)
                    {
                        items.push_back(std::move(item));
                    }
                    SkipWs();
                    if (!Consume(',')) break;
                }
            }
            static std::wstring Utf8ToWide(const std::string& utf8)
            {
                if (utf8.empty()) return {};
                const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                    static_cast<int>(utf8.size()), nullptr, 0);
                std::wstring wide(static_cast<size_t>(size), L'\0');
                MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                    static_cast<int>(utf8.size()), wide.data(), size);
                return wide;
            }
        };

        std::wstring GetModuleDir()
        {
            wchar_t path[MAX_PATH] = {};
            const DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
            std::wstring result(path, len);
            const size_t pos = result.find_last_of(L"\\/");
            if (pos != std::wstring::npos) result.resize(pos + 1);
            return result;
        }

        std::wstring GetLocalAppDataDir()
        {
            wchar_t path[MAX_PATH] = {};
            if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, path)))
            {
                return GetModuleDir();
            }
            return std::wstring(path);
        }

        DesktopConfig LoadConfig(bool& hasLocal)
        {
            hasLocal = false;
            DesktopConfig cfg;
            cfg.items =
            {
                { L"codemao_old", L"编程猫旧社区", L"https://shequ.codemao.cn/", L"#ff8a3d", L"codemao_old", L"旧", L"编程猫经典社区" },
                { L"pickcat", L"编程猫新社区", L"https://shequ.pickcat.com/", L"#ff6b8a", L"pickcat", L"新", L"编程猫全新社区" },
                { L"kitten4", L"编程猫编辑器", L"https://kitten4.codemao.cn/", L"#3ad1ff", L"kitten4", L"猫", L"Kitten4 图形化创作" },
                { L"ccw", L"共创社区", L"https://www.ccw.site/", L"#12e8e0", L"ccw", L"共", L"共创世界社区" },
                { L"gandi", L"共创编辑器", L"https://www.ccw.site/gandi", L"#12e8e0", L"ccw", L"编", L"共创 Gandi 编辑器" },
                { L"gandi3", L"共创新编辑器", L"https://www.ccw.site/gandi3", L"#12e8e0", L"ccw", L"创", L"共创 Gandi3 新编辑器" }
            };

            const std::wstring configPath = GetModuleDir() + L"windows.json";
            std::ifstream file(configPath, std::ios::binary);
            if (file)
            {
                const std::string text((std::istreambuf_iterator<char>(file)),
                    std::istreambuf_iterator<char>());
                DesktopConfig parsed;
                JsonReader reader(text);
                reader.ParseConfig(parsed);
                if (!parsed.items.empty()) cfg.items = std::move(parsed.items);
                if (parsed.windowWidth > 0) cfg.windowWidth = parsed.windowWidth;
                if (parsed.windowHeight > 0) cfg.windowHeight = parsed.windowHeight;
                hasLocal = true;
            }
            return cfg;
        }

        std::wstring BuildPlaceholderHtmlWide(const WebPageItem& item, int index)
        {
            const std::wstring accent = item.accent.empty() ? L"#12e8e0" : item.accent;
            const std::wstring title = item.title.empty() ? L"内嵌窗口" : item.title;
            const std::wstring subtitle = item.subtitle.empty() ? L"内嵌网页窗口" : item.subtitle;
            const std::wstring glyph = item.glyph.empty() ? L"喵" : item.glyph;
            const std::wstring id = item.id.empty() ? L"window" : item.id;

            std::wstring css = L"--accent:" + accent;
            std::wstring html = L"<!doctype html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
                L"<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><style>"
                L":root{" + css + L";}*{box-sizing:border-box;margin:0;padding:0}"
                L"html,body{height:100%;background:#07080b;color:#eef0f5;font:400 15px/1.7 'Segoe UI','Microsoft YaHei UI',sans-serif;overflow:hidden}"
                L".bg{position:fixed;inset:0;pointer-events:none}"
                L".aura{position:absolute;left:50%;top:-230px;width:900px;height:560px;transform:translateX(-50%);"
                L"background:radial-gradient(closest-side,color-mix(in srgb,var(--accent) 16%,transparent),transparent 68%);"
                L"animation:breathe 12s ease-in-out infinite}@keyframes breathe{50%{opacity:.72;transform:translateX(-50%) scale(1.04)}}"
                L".grid{position:absolute;inset:0 0 auto;height:560px;"
                L"background-image:linear-gradient(rgba(255,255,255,.028) 1px,transparent 1px),linear-gradient(90deg,rgba(255,255,255,.028) 1px,transparent 1px);"
                L"background-size:64px 64px;mask:radial-gradient(ellipse 62% 72% at 50% 0%,#000 30%,transparent 80%)}"
                L".wrap{position:relative;z-index:1;min-height:100%;display:flex;flex-direction:column;align-items:center;justify-content:center;padding:36px;text-align:center}"
                L".badge{display:inline-flex;align-items:center;gap:8px;height:28px;padding:0 12px;border-radius:999px;"
                L"border:1px solid rgba(255,255,255,.12);background:rgba(255,255,255,.03);color:#c8cdd6;font-size:12.5px}"
                L".dot{width:7px;height:7px;border-radius:50%;background:var(--accent);box-shadow:0 0 8px var(--accent)}"
                L".icon{width:74px;height:74px;margin:24px 0 16px;border-radius:20px;display:grid;place-items:center;"
                L"font-size:32px;font-weight:600;color:#fff;"
                L"background:linear-gradient(145deg,color-mix(in srgb,var(--accent) 88%,#000),color-mix(in srgb,var(--accent) 40%,#0b0d12));"
                L"box-shadow:0 0 0 1px rgba(255,255,255,.12),0 24px 60px -20px color-mix(in srgb,var(--accent) 55%,transparent)}"
                L"h1{font-size:28px;font-weight:600;letter-spacing:.02em;background:linear-gradient(180deg,#fff 30%,rgba(238,240,245,.62));"
                L"-webkit-background-clip:text;background-clip:text;color:transparent}"
                L".sub{margin-top:8px;color:#959cab;font-size:15px}"
                L".card{margin-top:28px;width:min(560px,100%);padding:18px 20px;border-radius:14px;text-align:left;"
                L"border:1px solid rgba(255,255,255,.1);background:rgba(16,19,26,.78);box-shadow:0 30px 80px -40px rgba(0,0,0,.9)}"
                L".card::before{content:\"\";display:block;height:1px;margin:-18px 20% 17px;"
                L"background:linear-gradient(90deg,transparent,var(--accent),transparent)}"
                L".card b{color:var(--accent);font-weight:500}"
                L"code{font:13px Consolas,monospace;color:#dbe3f0;background:rgba(255,255,255,.06);padding:2px 6px;border-radius:6px}"
                L".hint{margin-top:16px;color:#636a78;font-size:12.5px}"
                L"</style></head><body><div class=\"bg\"><div class=\"aura\"></div><div class=\"grid\"></div></div>"
                L"<div class=\"wrap\"><div class=\"badge\"><span class=\"dot\"></span> 科技喵工作室 · 内嵌网页 "
                + std::to_wstring(index + 1) + L"</div>"
                L"<div class=\"icon\">" + glyph + L"</div><h1>" + title + L"</h1><div class=\"sub\">" + subtitle + L"</div>"
                L"<div class=\"card\"><div style=\"margin-bottom:8px\">这个窗口是 <b>WebView2</b> 内嵌网页，支持现代浏览器全部能力。</div>"
                L"<div>要换成真实网页，在 exe 同目录的 <code>windows.json</code> 中把 <b>items["
                + std::to_wstring(index) + L"].url</b> 改为目标地址即可，无需重新编译。</div>"
                L"<div style=\"margin-top:10px;color:#959cab;font-size:12.5px\">窗口完全限定在主窗口内部；交通灯按钮与 macOS 一致，拖拽/缩放按 Windows 习惯。</div></div>"
                L"<div class=\"hint\">关闭窗口后再次点击 Dock 图标可重新打开</div></div></body></html>";
            return html;
        }

        Gdiplus::Color ParseAccent(const std::wstring& hex)
        {
            if (hex.size() != 7 || hex[0] != L'#') return Gdiplus::Color(255, 18, 232, 224);
            auto nibble = [](wchar_t c) -> int
            {
                if (c >= L'0' && c <= L'9') return c - L'0';
                if (c >= L'a' && c <= L'f') return c - L'a' + 10;
                if (c >= L'A' && c <= L'F') return c - L'A' + 10;
                return 0;
            };
            const int r = nibble(hex[1]) * 16 + nibble(hex[2]);
            const int g = nibble(hex[3]) * 16 + nibble(hex[4]);
            const int b = nibble(hex[5]) * 16 + nibble(hex[6]);
            return Gdiplus::Color(255, r, g, b);
        }

        // 优先从 exe 内嵌 RCDATA 读取站点图标，其次尝试 exe 同目录 site_icons\<name>.png。
        Gdiplus::Image* LoadSiteIcon(const std::wstring& name)
        {
            if (name.empty()) return nullptr;
            static const struct { const wchar_t* name; UINT id; } kBuiltin[] =
            {
                { L"codemao_old", IDR_SITE_CODEMAO_OLD },
                { L"pickcat", IDR_SITE_PICKCAT },
                { L"kitten4", IDR_SITE_KITTEN4 },
                { L"ccw", IDR_SITE_CCW },
            };
            UINT resId = 0;
            for (const auto& entry : kBuiltin)
            {
                if (name == entry.name) { resId = entry.id; break; }
            }
            HMODULE module = GetModuleHandleW(nullptr);
            if (resId != 0 && module != nullptr)
            {
                HRSRC res = FindResourceW(module, MAKEINTRESOURCEW(resId), RT_RCDATA);
                if (res != nullptr)
                {
                    HGLOBAL loaded = LoadResource(module, res);
                    const DWORD size = SizeofResource(module, res);
                    const void* data = loaded != nullptr ? LockResource(loaded) : nullptr;
                    if (data != nullptr && size > 0)
                    {
                        HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size);
                        if (mem != nullptr)
                        {
                            void* dest = GlobalLock(mem);
                            if (dest != nullptr)
                            {
                                std::memcpy(dest, data, size);
                                GlobalUnlock(mem);
                                IStream* stream = nullptr;
                                if (SUCCEEDED(CreateStreamOnHGlobal(mem, TRUE, &stream)) &&
                                    stream != nullptr)
                                {
                                    Gdiplus::Image* image = Gdiplus::Image::FromStream(stream);
                                    stream->Release();
                                    if (image != nullptr && image->GetLastStatus() == Gdiplus::Ok)
                                    {
                                        return image;
                                    }
                                    delete image;
                                    return nullptr;
                                }
                                GlobalFree(mem);
                            }
                            else
                            {
                                GlobalFree(mem);
                            }
                        }
                    }
                }
            }
            const std::wstring path = GetModuleDir() + L"site_icons\\" + name + L".png";
            Gdiplus::Image* image = Gdiplus::Image::FromFile(path.c_str());
            if (image != nullptr && image->GetLastStatus() == Gdiplus::Ok)
            {
                return image;
            }
            delete image;
            return nullptr;
        }

        double EaseOutCubic(double t)
        {
            return 1.0 - std::pow(1.0 - t, 3.0);
        }

        double EaseOutBack(double t)
        {
            const double c1 = 1.15;
            const double c3 = c1 + 1.0;
            return 1.0 + c3 * std::pow(t - 1.0, 3.0) + c1 * std::pow(t - 1.0, 2.0);
        }

        RECT LerpRect(const RECT& from, const RECT& to, double t)
        {
            auto lerp = [t](long a, long b) -> long
            {
                return static_cast<long>(std::lround(a + (b - a) * t));
            };
            return RECT{ lerp(from.left, to.left), lerp(from.top, to.top),
                lerp(from.right, to.right), lerp(from.bottom, to.bottom) };
        }

        // 主窗口客户区内，网页子窗口允许活动的范围（避开主窗口标题栏和底部 Dock）。
        RECT WorkspaceRect(HWND mainWindow)
        {
            RECT client{};
            GetClientRect(mainWindow, &client);
            const int cw = static_cast<int>(client.right);
            const int ch = static_cast<int>(client.bottom);
            const int left = (std::min)(kWorkspaceMarginX, cw / 4);
            const int top = (std::min)(kCaptionHeight + kWorkspaceTop, ch / 4);
            int right = (std::max)(left + 80, cw - kWorkspaceMarginX);
            int bottom = (std::max)(top + 80, ch - kDockClearance);
            right = (std::min)(right, cw);
            bottom = (std::min)(bottom, ch);
            return RECT{ left, top, right, bottom };
        }

        // 最大化时铺满整个主窗口客户区，而不是只占工作区。
        RECT FullParentRect(HWND mainWindow)
        {
            RECT client{};
            GetClientRect(mainWindow, &client);
            return client;
        }

        bool IsFullParentRect(const RECT& r, HWND mainWindow)
        {
            const RECT client = FullParentRect(mainWindow);
            return r.left == client.left && r.top == client.top
                && r.right == client.right && r.bottom == client.bottom;
        }

        RECT ClampToWorkspace(const RECT& r, const RECT& ws)
        {
            const int w = (std::max)(1, (std::min)(static_cast<int>(r.right - r.left),
                static_cast<int>(ws.right - ws.left)));
            const int h = (std::max)(1, (std::min)(static_cast<int>(r.bottom - r.top),
                static_cast<int>(ws.bottom - ws.top)));
            const int left = (std::max)(static_cast<int>(ws.left),
                (std::min)(static_cast<int>(r.left), static_cast<int>(ws.right) - w));
            const int top = (std::max)(static_cast<int>(ws.top),
                (std::min)(static_cast<int>(r.top), static_cast<int>(ws.bottom) - h));
            return RECT{ left, top, left + w, top + h };
        }

        // WebView2 不支持 SetWindowRgn 裁剪的宿主窗口（会导致内容缺块/黑屏），
        // 因此子窗口保持标准矩形，按 Windows 原生方式显示。
        void SetWebBounds(WebWindow& win)
        {
            if (!win.controller || win.hwnd == nullptr) return;
            RECT client{};
            GetClientRect(win.hwnd, &client);
            const int w = (std::max)(0, static_cast<int>(client.right)
                - kFrameBorder - kFrameBorderRight);
            const int h = (std::max)(0, static_cast<int>(client.bottom)
                - kCaptionHeight - kFrameBorderBottom);
            const RECT bounds{ kFrameBorder, kCaptionHeight,
                kFrameBorder + w, kCaptionHeight + h };
            win.controller->put_Bounds(bounds);
        }

        void ApplyChildRect(WebWindow& win, const RECT& r)
        {
            win.rect = r;
            SetWindowPos(win.hwnd, nullptr, r.left, r.top,
                r.right - r.left, r.bottom - r.top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            SetWebBounds(win);
        }

        int HitTraffic(const POINT& pt)
        {
            if (pt.y < 0 || pt.y >= kCaptionHeight) return -1;
            const int cy = kCaptionHeight / 2;
            int best = -1;
            int bestDist = (kTrafficRadius + 7) * (kTrafficRadius + 7);
            for (int i = 0; i < 3; ++i)
            {
                const int cx = kTrafficStartX + i * kTrafficGap;
                const int dx = pt.x - cx;
                const int dy = pt.y - cy;
                const int dist = dx * dx + dy * dy;
                if (dist <= bestDist)
                {
                    bestDist = dist;
                    best = i;
                }
            }
            // 标题栏左上角整块都能命中最近的按钮，避免像素级点不中。
            if (best >= 0) return best;
            if (pt.x >= 0 && pt.x <= kTrafficStartX + 2 * kTrafficGap + 16)
            {
                return (pt.x < kTrafficStartX + kTrafficGap / 2) ? 0
                    : (pt.x < kTrafficStartX + kTrafficGap + kTrafficGap / 2) ? 1 : 2;
            }
            return -1;
        }

        WebWindow::DragMode HitDragZone(const POINT& pt, int w, int h)
        {
            if (pt.y >= 0 && pt.y < kCaptionHeight)
            {
                return WebWindow::DragMode::Move;
            }
            // 右下角手柄优先，命中范围最大，避免边线太细点不中。
            if (pt.x >= w - kResizeCorner && pt.y >= h - kResizeCorner)
            {
                return WebWindow::DragMode::BottomRight;
            }
            const bool left = pt.x >= 0 && pt.x <= kResizeGrip;
            const bool right = pt.x >= w - kFrameBorderRight && pt.x < w;
            const bool top = pt.y >= 0 && pt.y <= kResizeGrip;
            const bool bottom = pt.y >= h - kFrameBorderBottom && pt.y < h;
            if (left && top) return WebWindow::DragMode::TopLeft;
            if (right && top) return WebWindow::DragMode::TopRight;
            if (left && bottom) return WebWindow::DragMode::BottomLeft;
            if (right && bottom) return WebWindow::DragMode::BottomRight;
            if (left) return WebWindow::DragMode::Left;
            if (right) return WebWindow::DragMode::Right;
            if (top) return WebWindow::DragMode::Top;
            if (bottom) return WebWindow::DragMode::Bottom;
            return WebWindow::DragMode::None;
        }

        void DrawChildFrame(WebWindow& win, HDC hdc)
        {
            if (win.hwnd == nullptr) return;
            RECT client{};
            GetClientRect(win.hwnd, &client);
            const int width = client.right;
            const int height = client.bottom;
            if (width <= 0 || height <= 0) return;

            Gdiplus::Graphics g(hdc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

            Gdiplus::SolidBrush bodyBack(Gdiplus::Color(255, 10, 12, 17));
            g.FillRectangle(&bodyBack, 0.0f, 0.0f,
                static_cast<Gdiplus::REAL>(width), static_cast<Gdiplus::REAL>(height));

            Gdiplus::SolidBrush back(Gdiplus::Color(255, win.active ? 17 : 13,
                win.active ? 21 : 16, win.active ? 30 : 22));
            // 只圆标题栏上沿，内容区保持矩形，避免 WebView2 圆角裁剪异常。
            const float capR = 12.0f;
            Gdiplus::GraphicsPath capPath;
            capPath.AddArc(0.5f, 0.5f, capR * 2, capR * 2, 180.0f, 90.0f);
            capPath.AddLine(capR, 0.5f, static_cast<float>(width) - capR, 0.5f);
            capPath.AddArc(static_cast<float>(width) - capR * 2 - 0.5f, 0.5f,
                capR * 2, capR * 2, 270.0f, 90.0f);
            capPath.AddLine(static_cast<float>(width) - 0.5f, capR,
                static_cast<float>(width) - 0.5f, static_cast<float>(kCaptionHeight));
            capPath.AddLine(static_cast<float>(width) - 0.5f, static_cast<float>(kCaptionHeight),
                0.5f, static_cast<float>(kCaptionHeight));
            capPath.CloseFigure();
            g.FillPath(&back, &capPath);

            Gdiplus::GraphicsPath framePath;
            framePath.AddRectangle(Gdiplus::RectF(0.5f, 0.5f,
                static_cast<Gdiplus::REAL>(width) - 1.0f,
                static_cast<Gdiplus::REAL>(height) - 1.0f));
            Gdiplus::Pen framePen(Gdiplus::Color(win.active ? 72 : 36, 255, 255, 255), 1.0f);
            g.DrawPath(&framePen, &framePath);

            const DesktopConfig& cfg = DesktopHost::Instance().Config();
            Gdiplus::Color accent = Gdiplus::Color(255, 18, 232, 224);
            std::wstring title;
            if (win.index >= 0 && win.index < static_cast<int>(cfg.items.size()))
            {
                accent = ParseAccent(cfg.items[win.index].accent);
                title = cfg.items[win.index].title;
            }
            if (win.active)
            {
                Gdiplus::Pen edge(accent, 1.0f);
                g.DrawLine(&edge, width * 0.18f, 0.5f, width * 0.82f, 0.5f);
            }
            Gdiplus::Pen divider(Gdiplus::Color(28, 255, 255, 255), 1.0f);
            g.DrawLine(&divider, 0.0f, kCaptionHeight - 0.5f,
                static_cast<Gdiplus::REAL>(width), kCaptionHeight - 0.5f);

            // macOS 交通灯：红关闭 / 黄收起到 Dock / 绿在主窗口内最大化还原
            const Gdiplus::Color colors[3] =
            {
                Gdiplus::Color(255, 255, 95, 87),
                Gdiplus::Color(255, 254, 188, 46),
                Gdiplus::Color(255, 39, 201, 63)
            };
            for (int i = 0; i < 3; ++i)
            {
                const float cx = static_cast<float>(kTrafficStartX + i * kTrafficGap);
                const float cy = static_cast<float>(kCaptionHeight / 2);
                Gdiplus::Color fill = win.active ? colors[i] : Gdiplus::Color(255, 92, 98, 108);
                if (win.active && win.hoverTraffic == i)
                {
                    fill = Gdiplus::Color(255,
                        (std::min)(255, fill.GetR() + 12),
                        (std::min)(255, fill.GetG() + 12),
                        (std::min)(255, fill.GetB() + 12));
                }
                Gdiplus::SolidBrush dot(fill);
                g.FillEllipse(&dot, cx - kTrafficRadius, cy - kTrafficRadius,
                    kTrafficRadius * 2.0f, kTrafficRadius * 2.0f);

                if (win.active && win.hoverTraffic == i)
                {
                    const Gdiplus::Color symbolColor(255, 40, 28, 24);
                    Gdiplus::Pen pen(symbolColor, 1.35f);
                    if (i == 0)
                    {
                        g.DrawLine(&pen, cx - 2.5f, cy - 2.5f, cx + 2.5f, cy + 2.5f);
                        g.DrawLine(&pen, cx + 2.5f, cy - 2.5f, cx - 2.5f, cy + 2.5f);
                    }
                    else if (i == 1)
                    {
                        g.DrawLine(&pen, cx - 3.0f, cy, cx + 3.0f, cy);
                    }
                    else
                    {
                        g.DrawLine(&pen, cx - 3.0f, cy, cx + 3.0f, cy);
                        g.DrawLine(&pen, cx, cy - 3.0f, cx, cy + 3.0f);
                    }
                }
            }

            // 右下角可见缩放手柄，提示该区域可拖拽调整窗口大小。
            {
                Gdiplus::Pen gripPen(Gdiplus::Color(win.active ? 165 : 95, 200, 215, 230), 1.2f);
                const float wf = static_cast<float>(width);
                const float hf = static_cast<float>(height);
                g.DrawLine(&gripPen, wf - 17.0f, hf - 6.0f, wf - 6.0f, hf - 17.0f);
                g.DrawLine(&gripPen, wf - 17.0f, hf - 12.0f, wf - 12.0f, hf - 17.0f);
            }

            Gdiplus::FontFamily family(L"Microsoft YaHei UI");
            Gdiplus::Font font(&family, 12.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush textBrush(Gdiplus::Color(win.active ? 225 : 130, 215, 222, 232));
            Gdiplus::StringFormat format;
            format.SetAlignment(Gdiplus::StringAlignmentCenter);
            format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            float titleLeft = 80.0f;
            Gdiplus::Image* siteIcon = DesktopHost::Instance().GetSiteIcon(win.index);
            if (siteIcon != nullptr)
            {
                g.DrawImage(siteIcon, 78.0f, (kCaptionHeight - 18.0f) / 2.0f, 18.0f, 18.0f);
                titleLeft = 104.0f;
            }
            g.DrawString(title.c_str(), static_cast<int>(title.size()), &font,
                Gdiplus::RectF(titleLeft, 0.0f,
                    static_cast<Gdiplus::REAL>(width) - titleLeft - 80.0f,
                    static_cast<Gdiplus::REAL>(kCaptionHeight)), &format, &textBrush);

            if (win.loadError && win.controller == nullptr)
            {
                Gdiplus::FontFamily msgFamily(L"Microsoft YaHei UI");
                Gdiplus::Font msgFont(&msgFamily, 14.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::SolidBrush msgBrush(Gdiplus::Color(220, 190, 200, 215));
                Gdiplus::StringFormat msgFormat;
                msgFormat.SetAlignment(Gdiplus::StringAlignmentCenter);
                msgFormat.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                const std::wstring msg = L"WebView2 运行时不可用，无法加载内嵌网页";
                g.DrawString(msg.c_str(), static_cast<int>(msg.size()), &msgFont,
                    Gdiplus::RectF(16.0f, static_cast<Gdiplus::REAL>(kCaptionHeight),
                        static_cast<Gdiplus::REAL>(width - 32),
                        static_cast<Gdiplus::REAL>(height - kCaptionHeight)),
                    &msgFormat, &msgBrush);
            }
        }

        LRESULT CALLBACK WebWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
        {
            WebWindow* win = reinterpret_cast<WebWindow*>(
                GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (win == nullptr) return DefWindowProc(hwnd, message, wParam, lParam);
            const HWND parent = GetParent(hwnd);

            switch (message)
            {
            case WM_NCHITTEST:
                // 拖拽与缩放全部由客户区自绘命中逻辑处理，避免系统非客户区把窗口拖出主窗口。
                return HTCLIENT;
            case WM_SETCURSOR:
            {
                if (LOWORD(lParam) == HTCLIENT)
                {
                    POINT pt{};
                    if (GetCursorPos(&pt) && ScreenToClient(hwnd, &pt))
                    {
                        RECT client{};
                        GetClientRect(hwnd, &client);
                        const auto mode = HitDragZone(pt, client.right, client.bottom);
                        LPCWSTR cursorId = nullptr;
                        switch (mode)
                        {
                        case WebWindow::DragMode::Left:
                        case WebWindow::DragMode::Right: cursorId = IDC_SIZEWE; break;
                        case WebWindow::DragMode::Top:
                        case WebWindow::DragMode::Bottom: cursorId = IDC_SIZENS; break;
                        case WebWindow::DragMode::TopLeft:
                        case WebWindow::DragMode::BottomRight: cursorId = IDC_SIZENWSE; break;
                        case WebWindow::DragMode::TopRight:
                        case WebWindow::DragMode::BottomLeft: cursorId = IDC_SIZENESW; break;
                        default: break;
                        }
                        if (cursorId != nullptr)
                        {
                            SetCursor(LoadCursor(nullptr, cursorId));
                            return TRUE;
                        }
                    }
                }
                break;
            }
            case WM_MOUSEMOVE:
            {
                TRACKMOUSEEVENT tracking{ sizeof(tracking), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tracking);

                if (win->drag != WebWindow::DragMode::None && GetCapture() == hwnd)
                {
                    POINT parentPt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                    ClientToScreen(hwnd, &parentPt);
                    ScreenToClient(parent, &parentPt);
                    const int dx = parentPt.x - win->dragStartParent.x;
                    const int dy = parentPt.y - win->dragStartParent.y;
                    RECT r = win->dragStartRect;
                    switch (win->drag)
                    {
                    case WebWindow::DragMode::Move:
                        OffsetRect(&r, dx, dy);
                        break;
                    case WebWindow::DragMode::Left: r.left += dx; break;
                    case WebWindow::DragMode::Right: r.right += dx; break;
                    case WebWindow::DragMode::Top: r.top += dy; break;
                    case WebWindow::DragMode::Bottom: r.bottom += dy; break;
                    case WebWindow::DragMode::TopLeft: r.left += dx; r.top += dy; break;
                    case WebWindow::DragMode::TopRight: r.right += dx; r.top += dy; break;
                    case WebWindow::DragMode::BottomLeft: r.left += dx; r.bottom += dy; break;
                    case WebWindow::DragMode::BottomRight: r.right += dx; r.bottom += dy; break;
                    default: break;
                    }
                    const RECT ws = WorkspaceRect(parent);
                    const int minW = (std::min)(kMinChildW,
                        static_cast<int>(ws.right - ws.left));
                    const int minH = (std::min)(kMinChildH,
                        static_cast<int>(ws.bottom - ws.top));
                    if (r.right - r.left < minW)
                    {
                        if (win->drag == WebWindow::DragMode::Left ||
                            win->drag == WebWindow::DragMode::TopLeft ||
                            win->drag == WebWindow::DragMode::BottomLeft)
                            r.left = r.right - minW;
                        else r.right = r.left + minW;
                    }
                    if (r.bottom - r.top < minH)
                    {
                        if (win->drag == WebWindow::DragMode::Top ||
                            win->drag == WebWindow::DragMode::TopLeft ||
                            win->drag == WebWindow::DragMode::TopRight)
                            r.top = r.bottom - minH;
                        else r.bottom = r.top + minH;
                    }
                    win->maximized = false;
                    ApplyChildRect(*win, ClampToWorkspace(r, ws));
                    return 0;
                }

                const POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                const int hover = HitTraffic(pt);
                if (hover != win->hoverTraffic)
                {
                    win->hoverTraffic = hover;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            case WM_MOUSELEAVE:
                if (win->hoverTraffic != -1)
                {
                    win->hoverTraffic = -1;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_LBUTTONDOWN:
            {
                DesktopHost::Instance().BringToFront(win->index);
                const POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                const int hit = HitTraffic(pt);
                if (hit >= 0)
                {
                    // 按下即执行，不走「捕获 -> 抬起 -> 投递 WM_CLOSE -> 定时器」链路，
                    // 任何一环被吞都不会造成按钮失效。
                    KillTimer(hwnd, kAnimTimerId);
                    win->anim = WebWindow::AnimKind::None;
                    win->drag = WebWindow::DragMode::None;
                    if (GetCapture() == hwnd) ReleaseCapture();
                    if (hit == 0)
                    {
                        // 红点：同步关闭，立即释放 WebView2。
                        if (win->controller) win->controller->put_IsVisible(FALSE);
                        DestroyWindow(hwnd);
                        return 0;
                    }
                    if (hit == 1)
                    {
                        // 黄点：收起到 Dock，不产生系统任务栏窗口。
                        if (win->controller) win->controller->put_IsVisible(FALSE);
                        ShowWindow(hwnd, SW_HIDE);
                        win->minimized = true;
                        win->visible = false;
                        win->maximized = false;
                        InvalidateRect(parent, nullptr, FALSE);
                        return 0;
                    }
                    // 绿点：在主窗口工作区内最大化 / 还原。
                    const RECT ws = WorkspaceRect(parent);
                    if (win->maximized)
                    {
                        win->maximized = false;
                        ApplyChildRect(*win, ClampToWorkspace(win->restoreRect, ws));
                    }
                    else
                    {
                        win->restoreRect = win->rect;
                        win->maximized = true;
                        // 最大化铺满整个主窗口客户区（含主窗口标题栏与 Dock 区域）。
                        ApplyChildRect(*win, FullParentRect(parent));
                    }
                    SetTimer(hwnd, kBoundsRefreshTimerId, 80, nullptr);
                    InvalidateRect(parent, nullptr, FALSE);
                    return 0;
                }
                RECT client{};
                GetClientRect(hwnd, &client);
                const auto mode = HitDragZone(pt, client.right, client.bottom);
                if (mode != WebWindow::DragMode::None)
                {
                    POINT parentPt = pt;
                    ClientToScreen(hwnd, &parentPt);
                    ScreenToClient(parent, &parentPt);
                    win->drag = mode;
                    win->dragStartParent = parentPt;
                    win->dragStartRect = win->rect;
                    SetCapture(hwnd);
                }
                return 0;
            }
            case WM_LBUTTONDBLCLK:
            {
                const POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                if (HitTraffic(pt) < 0 && pt.y >= 0 && pt.y < kCaptionHeight)
                {
                    const RECT ws = WorkspaceRect(parent);
                    if (win->maximized)
                    {
                        win->maximized = false;
                        ApplyChildRect(*win, ClampToWorkspace(win->restoreRect, ws));
                    }
                    else
                    {
                        win->restoreRect = win->rect;
                        win->maximized = true;
                        // 最大化铺满整个主窗口客户区（含主窗口标题栏与 Dock 区域）。
                        ApplyChildRect(*win, FullParentRect(parent));
                    }
                    SetTimer(hwnd, kBoundsRefreshTimerId, 80, nullptr);
                }
                return 0;
            }
            case WM_LBUTTONUP:
                win->drag = WebWindow::DragMode::None;
                if (GetCapture() == hwnd) ReleaseCapture();
                return 0;
            case WM_ACTIVATE:
                win->active = (LOWORD(wParam) != WA_INACTIVE);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_SIZE:
                // 动画每一帧都要同步 WebView2 边界，否则异步创建完成后会停在中间尺寸。
                SetWebBounds(*win);
                return 0;
            case WM_PAINT:
            {
                PAINTSTRUCT ps;
                BeginPaint(hwnd, &ps);
                DrawChildFrame(*win, ps.hdc);
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_ERASEBKGND:
                return 1;
            case WM_TIMER:
                if (wParam == kBoundsRefreshTimerId)
                {
                    KillTimer(hwnd, kBoundsRefreshTimerId);
                    SetWebBounds(*win);
                    return 0;
                }
                if (wParam == kAnimTimerId)
                {
                    const ULONGLONG elapsed = GetTickCount64() - win->animStart;
                    const auto kind = win->anim;
                    ULONGLONG duration = kOpenDuration;
                    if (kind == WebWindow::AnimKind::Minimize ||
                        kind == WebWindow::AnimKind::Restore) duration = kRestoreDuration;
                    const double raw = duration == 0 ? 1.0 :
                        (std::min)(1.0, static_cast<double>(elapsed) / static_cast<double>(duration));
                    const double eased = (kind == WebWindow::AnimKind::Open ||
                        kind == WebWindow::AnimKind::Restore)
                        ? EaseOutBack(raw) : EaseOutCubic(raw);
                    const RECT ws = WorkspaceRect(parent);
                    const bool fullTarget = IsFullParentRect(win->animTo, parent);
                    const RECT clampRect = fullTarget ? FullParentRect(parent) : ws;
                    const RECT target = ClampToWorkspace(
                        LerpRect(win->animFrom, win->animTo, eased), clampRect);
                    ApplyChildRect(*win, target);
                    if (raw >= 1.0)
                    {
                        KillTimer(hwnd, kAnimTimerId);
                        win->anim = WebWindow::AnimKind::None;
                        if (kind == WebWindow::AnimKind::Minimize)
                        {
                            win->minimized = true;
                            win->visible = false;
                            ShowWindow(hwnd, SW_HIDE);
                        }
                        else
                        {
                            ApplyChildRect(*win, fullTarget
                                ? win->animTo : ClampToWorkspace(win->animTo, ws));
                            win->visible = true;
                            win->minimized = false;
                            if (win->controller)
                            {
                                win->controller->put_IsVisible(TRUE);
                            }
                            SetWebBounds(*win);
                            // 异步 resize 可能滞后一帧，延时再同步一次避免内容缺块。
                            SetTimer(hwnd, kBoundsRefreshTimerId, 80, nullptr);
                        }
                        if (win->hwnd != nullptr)
                        {
                            InvalidateRect(parent, nullptr, FALSE);
                        }
                    }
                    return 0;
                }
                break;
            case WM_CLOSE:
                // 兜底：任何来源的关闭请求都立即同步销毁，不依赖定时器。
                KillTimer(hwnd, kAnimTimerId);
                win->anim = WebWindow::AnimKind::None;
                if (win->controller) win->controller->put_IsVisible(FALSE);
                DestroyWindow(hwnd);
                return 0;
            case WM_DESTROY:
                KillTimer(hwnd, kAnimTimerId);
                KillTimer(hwnd, kBoundsRefreshTimerId);
                if (win->newWindowToken.value != 0 && win->webview)
                {
                    win->webview->remove_NewWindowRequested(win->newWindowToken);
                    win->newWindowToken = {};
                }
                win->controller.Reset();
                win->webview.Reset();
                win->hwnd = nullptr;
                ++win->generation;
                win->open = false;
                win->visible = false;
                win->minimized = false;
                win->maximized = false;
                win->active = false;
                win->loadError = false;
                win->anim = WebWindow::AnimKind::None;
                win->drag = WebWindow::DragMode::None;
                InvalidateRect(parent, nullptr, FALSE);
                return 0;
            default:
                break;
            }
            return DefWindowProc(hwnd, message, wParam, lParam);
        }

        // Initialize 之前的远程清单暂存，避免后端下发的 windows.json 被忽略。
        DesktopConfig g_pendingRemoteConfig;
        bool g_hasPendingRemoteConfig = false;
    }

    // ---------------- DesktopHost::Impl ----------------
    struct DesktopHost::Impl : std::enable_shared_from_this<Impl>
    {
        HINSTANCE instance = nullptr;
        HWND mainWindow = nullptr;
        DesktopConfig config;
        std::vector<std::unique_ptr<WebWindow>> windows;
        ComPtr<ICoreWebView2Environment> environment;
        ComPtr<ICoreWebView2Environment> envRef;
        ComPtr<ICoreWebView2Profile2> profile2;
        std::vector<Gdiplus::Image*> iconCache;
        std::vector<int> pending;
        bool initialized = false;
        bool hasLocalConfig = false;
        bool envCreating = false;
        bool shuttingDown = false;
        bool comInitialized = false;
        int cascade = 0;

        void CreateEnv()
        {
            if (envCreating || environment || shuttingDown) return;
            envCreating = true;
            const std::wstring userData = GetLocalAppDataDir() + L"\\kjmgzs\\webview2";
            CreateDirectoryW((GetLocalAppDataDir() + L"\\kjmgzs").c_str(), nullptr);
            CreateDirectoryW(userData.c_str(), nullptr);

            std::weak_ptr<Impl> weak = shared_from_this();
            auto* handler = new EnvCreatedHandler(
                [weak](HRESULT hr, ICoreWebView2Environment* env)
                {
                    auto self = weak.lock();
                    if (!self || self->shuttingDown) return;
                    self->envCreating = false;
                    const std::vector<int> toOpen = std::move(self->pending);
                    self->pending.clear();
                    if (SUCCEEDED(hr) && env != nullptr)
                    {
                        self->environment = env;
                        self->envRef = env;
                        for (int idx : toOpen)
                        {
                            if (idx >= 0 && idx < static_cast<int>(self->windows.size()))
                            {
                                self->OpenWindow(idx, self->windows[idx]->anchor);
                            }
                        }
                    }
                    else
                    {
                        for (int idx : toOpen)
                        {
                            if (idx >= 0 && idx < static_cast<int>(self->windows.size()))
                            {
                                WebWindow& win = *self->windows[idx];
                                win.loadError = true;
                                if (win.hwnd != nullptr) InvalidateRect(win.hwnd, nullptr, FALSE);
                            }
                        }
                    }
                });
            const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
                nullptr, userData.c_str(), nullptr, handler);
            handler->Release();
            if (FAILED(hr))
            {
                envCreating = false;
                environment.Reset();
            }
        }

        RECT TargetRect(int index)
        {
            UNREFERENCED_PARAMETER(index);
            const RECT ws = WorkspaceRect(mainWindow);
            const int availW = ws.right - ws.left;
            const int availH = ws.bottom - ws.top;
            // 上下左右都留出可拖拽余量，绝不把工作区占满导致拖不动。
            constexpr int kMoveSlackX = 120;
            constexpr int kMoveSlackY = 140;
            const int capW = (std::max)(kMinChildW, availW - kMoveSlackX);
            const int capH = (std::max)(kMinChildH, availH - kMoveSlackY);
            int width = (std::min)(config.windowWidth, capW);
            int height = (std::min)(config.windowHeight, capH);
            width = (std::max)(width, (std::min)(kMinChildW, availW));
            height = (std::max)(height, (std::min)(kMinChildH, availH));
            int left = ws.left + (availW - width) / 2;
            int top = ws.top + (availH - height) / 2;
            const int offset = (cascade++ % 6) * 22;
            left += offset - 55;
            top += offset - 44;
            return ClampToWorkspace(RECT{ left, top, left + width, top + height }, ws);
        }

        void BringToFront(int index)
        {
            if (index < 0 || index >= static_cast<int>(windows.size())) return;
            for (auto& w : windows)
            {
                if (w->active)
                {
                    w->active = false;
                    if (w->hwnd != nullptr) InvalidateRect(w->hwnd, nullptr, FALSE);
                }
            }
            WebWindow& win = *windows[index];
            win.active = true;
            if (win.hwnd != nullptr)
            {
                SetWindowPos(win.hwnd, HWND_TOP, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                InvalidateRect(win.hwnd, nullptr, FALSE);
            }
        }

        void OpenWindow(int index, POINT dockIconCenter)
        {
            if (index < 0 || index >= static_cast<int>(windows.size()) ||
                mainWindow == nullptr || shuttingDown) return;
            WebWindow& win = *windows[index];
            win.anchor = dockIconCenter;

            if (win.open && win.hwnd != nullptr)
            {
                BringToFront(index);
                if (win.minimized)
                {
                    win.anim = WebWindow::AnimKind::Restore;
                    win.animStart = GetTickCount64();
                    win.animFrom = RECT{ dockIconCenter.x - 22, dockIconCenter.y - 22,
                        dockIconCenter.x + 22, dockIconCenter.y + 22 };
                    win.animTo = ClampToWorkspace(win.restoreRect, WorkspaceRect(mainWindow));
                    ShowWindow(win.hwnd, SW_SHOW);
                    SetTimer(win.hwnd, kAnimTimerId, kAnimFrameMs, nullptr);
                    if (win.controller) win.controller->put_IsVisible(TRUE);
                    win.visible = true;
                    win.minimized = false;
                }
                return;
            }

            if (!environment)
            {
                if (std::find(pending.begin(), pending.end(), index) == pending.end())
                {
                    pending.push_back(index);
                }
                CreateEnv();
                return;
            }

            const RECT target = TargetRect(index);
            // 必须是 WS_CHILD 且父窗口带 WS_CLIPCHILDREN；Webview2 不支持分层/透明窗口。
            HWND hwnd = CreateWindowExW(0, kWindowClassName,
                config.items[index].title.c_str(),
                WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
                target.left, target.top, target.right - target.left,
                target.bottom - target.top,
                mainWindow, nullptr, instance, nullptr);
            if (hwnd == nullptr) return;

            win.hwnd = hwnd;
            win.index = index;
            win.open = true;
            win.minimized = false;
            win.visible = true;
            win.maximized = false;
            win.loadError = false;
            win.rect = target;
            win.restoreRect = target;
            ++win.generation;
            const UINT64 generation = win.generation;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&win));
            BringToFront(index);

            win.anim = WebWindow::AnimKind::Open;
            win.animStart = GetTickCount64();
            win.animFrom = RECT{ dockIconCenter.x - 24, dockIconCenter.y - 24,
                dockIconCenter.x + 24, dockIconCenter.y + 24 };
            win.animTo = target;
            ShowWindow(hwnd, SW_SHOW);
            SetTimer(hwnd, kAnimTimerId, kAnimFrameMs, nullptr);

            std::weak_ptr<Impl> weak = shared_from_this();
            auto* handler = new ControllerCreatedHandler(
                [weak, index, generation, hwnd](HRESULT hr, ICoreWebView2Controller* controller)
                {
                    auto self = weak.lock();
                    if (!self || self->shuttingDown ||
                        FAILED(hr) || controller == nullptr ||
                        index >= static_cast<int>(self->windows.size())) return;
                    WebWindow& w = *self->windows[index];
                    if (w.hwnd != hwnd || w.generation != generation) return;
                    w.controller = controller;
                    controller->get_CoreWebView2(&w.webview);
                    if (!self->profile2 && w.webview)
                    {
                        ComPtr<ICoreWebView2_13> webview13;
                        if (SUCCEEDED(w.webview.As(&webview13)) && webview13)
                        {
                            ComPtr<ICoreWebView2Profile> profile;
                            if (SUCCEEDED(webview13->get_Profile(&profile)) && profile)
                            {
                                profile.As(&self->profile2);
                            }
                        }
                    }
                    ComPtr<ICoreWebView2Controller3> controller3;
                    if (SUCCEEDED(controller->QueryInterface(IID_PPV_ARGS(&controller3))))
                    {
                        controller3->put_BoundsMode(COREWEBVIEW2_BOUNDS_MODE_USE_RAW_PIXELS);
                    }
                    SetWebBounds(w);
                    if (w.webview)
                    {
                        // 关闭浏览器默认右键菜单与缩放浮层，统一使用程序自绘 UI。
                        ComPtr<ICoreWebView2Settings> settings;
                        if (SUCCEEDED(w.webview->get_Settings(&settings)) && settings)
                        {
                            settings->put_AreDefaultContextMenusEnabled(FALSE);
                            settings->put_IsZoomControlEnabled(FALSE);
                        }
                        auto* newWin = new NewWindowHandler(w.webview);
                        w.webview->add_NewWindowRequested(newWin, &w.newWindowToken);
                        newWin->Release();
                        const WebPageItem& item = self->config.items[index];
                        if (!item.url.empty())
                        {
                            w.webview->Navigate(item.url.c_str());
                        }
                        else
                        {
                            const std::wstring html = BuildPlaceholderHtmlWide(item, index);
                            w.webview->NavigateToString(html.c_str());
                        }
                    }
                    if (w.anim == WebWindow::AnimKind::None)
                    {
                        controller->put_IsVisible(TRUE);
                    }
                    SetTimer(hwnd, kBoundsRefreshTimerId, 120, nullptr);
                });
            const HRESULT hr = environment->CreateCoreWebView2Controller(hwnd, handler);
            handler->Release();
            if (FAILED(hr))
            {
                win.loadError = true;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }

        void ClearIconCache()
        {
            for (Gdiplus::Image* image : iconCache) delete image;
            iconCache.clear();
        }

        bool ClearSessionData()
        {
            if (shuttingDown) return false;
            // 关闭所有网页窗口，避免清理时页面仍持有会话
            for (auto& win : windows)
            {
                if (win->hwnd != nullptr) DestroyWindow(win->hwnd);
            }
            if (!profile2) return true;   // 从未打开过网页，本来就没有登录态
            auto* handler = new ClearBrowsingDataHandler([](HRESULT) {});
            const HRESULT hr = profile2->ClearBrowsingDataAll(handler);
            handler->Release();
            return SUCCEEDED(hr);
        }

        void ApplyRemoteConfig(const DesktopConfig& remote)
        {
            if (hasLocalConfig || remote.items.empty()) return;
            // 销毁已打开的子窗口，防止旧窗口索引与新清单错位。
            for (auto& win : windows)
            {
                if (win->hwnd != nullptr) DestroyWindow(win->hwnd);
            }
            windows.clear();
            ClearIconCache();
            config = remote;
            pending.clear();
            windows.resize(config.items.size());
            for (size_t i = 0; i < windows.size(); ++i)
            {
                windows[i].reset(new WebWindow());
                windows[i]->index = static_cast<int>(i);
            }
        }

        void ApplyConfig(const DesktopConfig& cfg)
        {
            ClearIconCache();
            config = cfg;
            cascade = 0;
            windows.resize(config.items.size());
            for (size_t i = 0; i < windows.size(); ++i)
            {
                windows[i].reset(new WebWindow());
                windows[i]->index = static_cast<int>(i);
            }
            if (g_hasPendingRemoteConfig && !hasLocalConfig)
            {
                ApplyRemoteConfig(g_pendingRemoteConfig);
            }
        }

        void OnParentResized()
        {
            if (mainWindow == nullptr) return;
            const RECT ws = WorkspaceRect(mainWindow);
            for (auto& win : windows)
            {
                if (win->hwnd == nullptr || win->anim != WebWindow::AnimKind::None) continue;
                const RECT target = win->maximized
                    ? FullParentRect(mainWindow) : ClampToWorkspace(win->rect, ws);
                ApplyChildRect(*win, target);
            }
        }
    };

    DesktopHost& DesktopHost::Instance()
    {
        static DesktopHost host;
        return host;
    }

    bool DesktopHost::Initialize(HINSTANCE instance, HWND mainWindow)
    {
        if (impl_ != nullptr) return true;
        auto impl = std::make_shared<Impl>();
        impl->instance = instance;
        impl->mainWindow = mainWindow;
        impl->config = LoadConfig(impl->hasLocalConfig);

        WNDCLASSEXW wcex{};
        wcex.cbSize = sizeof(wcex);
        wcex.style = CS_DBLCLKS;
        wcex.lpfnWndProc = WebWindowProc;
        wcex.hInstance = instance;
        wcex.hIcon = LoadIcon(instance, MAKEINTRESOURCE(IDI_KJMGZS));
        wcex.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wcex.hbrBackground = nullptr;
        wcex.lpszClassName = kWindowClassName;
        RegisterClassExW(&wcex);

        // WebView2 环境与回调要求 UI 线程处于 STA COM 中。
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        // RPC_E_CHANGED_MODE 表示 COM 已被别的模块以 MTA 初始化，不能由我们 CoUninitialize。
        impl->comInitialized = SUCCEEDED(comHr);

        impl->ApplyConfig(impl->config);
        impl->initialized = true;
        impl_ = impl;
        impl_->CreateEnv();
        return true;
    }

    void DesktopHost::Shutdown()
    {
        if (impl_ == nullptr) return;
        std::shared_ptr<Impl> impl = impl_;
        impl->shuttingDown = true;
        for (auto& win : impl->windows)
        {
            if (win->hwnd != nullptr)
            {
                DestroyWindow(win->hwnd);
            }
        }
        impl->windows.clear();
        impl->ClearIconCache();
        impl->pending.clear();
        impl->environment.Reset();
        impl->envRef.Reset();
        if (impl->comInitialized)
        {
            CoUninitialize();
            impl->comInitialized = false;
        }
        impl_.reset();
    }

    bool ParseWindowsConfig(const std::string& json, DesktopConfig& config)
    {
        DesktopConfig parsed;
        JsonReader reader(json);
        reader.ParseConfig(parsed);
        if (parsed.items.empty()) return false;
        config = std::move(parsed);
        return true;
    }

    void DesktopHost::SetRemoteConfig(const DesktopConfig& config)
    {
        g_pendingRemoteConfig = config;
        g_hasPendingRemoteConfig = true;
        if (impl_ != nullptr)
        {
            impl_->ApplyRemoteConfig(config);
        }
    }

    const DesktopConfig& DesktopHost::Config() const
    {
        static const DesktopConfig fallback;
        return impl_ != nullptr ? impl_->config : fallback;
    }

    Gdiplus::Image* DesktopHost::GetSiteIcon(int index)
    {
        if (impl_ == nullptr || index < 0 ||
            index >= static_cast<int>(impl_->config.items.size()))
        {
            return nullptr;
        }
        if (impl_->iconCache.size() < impl_->config.items.size())
        {
            impl_->iconCache.resize(impl_->config.items.size(), nullptr);
        }
        if (impl_->iconCache[index] == nullptr)
        {
            impl_->iconCache[index] = LoadSiteIcon(impl_->config.items[index].icon);
        }
        return impl_->iconCache[index];
    }

    bool DesktopHost::IsOpen(int index) const
    {
        return impl_ != nullptr && index >= 0 &&
            index < static_cast<int>(impl_->windows.size()) && impl_->windows[index]->open;
    }

    void DesktopHost::Activate(int index, POINT dockIconCenter)
    {
        if (impl_ != nullptr)
        {
            impl_->OpenWindow(index, dockIconCenter);
        }
    }

    void DesktopHost::BringToFront(int index)
    {
        if (impl_ != nullptr)
        {
            impl_->BringToFront(index);
        }
    }

    void DesktopHost::CloseAll()
    {
        if (impl_ == nullptr) return;
        for (auto& win : impl_->windows)
        {
            if (win->hwnd != nullptr)
            {
                DestroyWindow(win->hwnd);
            }
        }
    }

    bool DesktopHost::ClearSessionData()
    {
        return impl_ != nullptr && impl_->ClearSessionData();
    }

    void DesktopHost::OnParentResized()
    {
        if (impl_ != nullptr)
        {
            impl_->OnParentResized();
        }
    }
}
