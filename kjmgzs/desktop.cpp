#ifndef NOMINMAX
#define NOMINMAX
#endif
// WebView2 多窗口工作台：Gandi 风格窗口 + macOS/鸿蒙融合交互动画 + Windows 原生窗口体系
#include "desktop.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <dwmapi.h>
#include <gdiplus.h>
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
        constexpr UINT_PTR kAnimTimerId = 41;
        constexpr int kAnimFrameMs = 16;
        constexpr ULONGLONG kOpenDuration = 280;
        constexpr ULONGLONG kCloseDuration = 220;
        constexpr ULONGLONG kMinimizeDuration = 260;

        const wchar_t* kWindowClassName = L"KJMGZS_WEB_WINDOW_V1";

        using Microsoft::WRL::ComPtr;

        // 通用 COM 回调基类
        template <typename Interface>
        class ComHandler : public Interface
        {
        public:
            ULONG STDMETHODCALLTYPE AddRef() override
            {
                return InterlockedIncrement(&ref_);
            }
            ULONG STDMETHODCALLTYPE Release() override
            {
                const ULONG count = InterlockedDecrement(&ref_);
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

        class NewWindowHandler : public ComHandler<ICoreWebView2NewWindowRequestedEventHandler>
        {
        public:
            explicit NewWindowHandler(ICoreWebView2* target) : target_(target) {}
            HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender,
                ICoreWebView2NewWindowRequestedEventArgs* args) override
            {
                UNREFERENCED_PARAMETER(sender);
                if (args != nullptr)
                {
                    // 网页内的 target=_blank 统一在本窗口打开，避免弹出额外浏览器窗口。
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
            ICoreWebView2* target_ = nullptr;
        };

        struct WebWindow
        {
            int index = -1;
            HWND hwnd = nullptr;
            ComPtr<ICoreWebView2Controller> controller;
            ComPtr<ICoreWebView2> webview;
            EventRegistrationToken newWindowToken = {};
            bool open = false;
            bool minimized = false;
            bool visible = false;
            int hoverTraffic = -1;
            int pressedTraffic = -1;
            bool active = false;
            RECT restoreRect = {};
            POINT anchor = {};

            enum class AnimKind { None, Open, Close, Minimize, Restore };
            AnimKind anim = AnimKind::None;
            ULONGLONG animStart = 0;
            RECT animFrom = {};
            RECT animTo = {};
            POINT animDock = {};
            BYTE animAlpha = 255;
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
                    const char close = (*p_ == '{') ? '}' : ']';
                    ++p_;
                    int depth = 1;
                    while (p_ < end_ && depth > 0)
                    {
                        if (*p_ == '"') { ParseString(); continue; }
                        if (*p_ == '{' || *p_ == '[') ++depth;
                        else if (*p_ == '}' || *p_ == ']') --depth;
                        ++p_;
                    }
                    UNREFERENCED_PARAMETER(close);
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

        std::string WideToUtf8(const std::wstring& wide)
        {
            if (wide.empty()) return {};
            const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
            std::string out(static_cast<size_t>(size), '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                out.data(), size, nullptr, nullptr);
            return out;
        }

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
                { L"home", L"工作室首页", L"", L"#12e8e0", L"喵", L"工作台总览与快速入口" },
                { L"docs", L"内容中心", L"", L"#6aa9ff", L"文", L"项目资料与内容浏览" },
                { L"lab", L"实验室", L"", L"#ffc46b", L"验", L"效果预览与交互测试" }
            };

            // exe 同目录 windows.json 可覆盖默认清单与窗口尺寸。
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
                L"<div style=\"margin-top:10px;color:#959cab;font-size:12.5px\">当前标识：<code>" + id
                + L"</code> · 交通灯按钮与 macOS 一致，窗口边框/缩放/任务栏按 Windows 行为。</div></div>"
                L"<div class=\"hint\">关闭窗口后再次点击 Dock 图标可重新打开</div></div></body></html>";
            return html;
        }

        void BuildRoundRect(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& rect, float radius)
        {
            const float r = (std::min)(radius, (std::min)(rect.Width, rect.Height) / 2.0f);
            path.Reset();
            path.AddArc(rect.X, rect.Y, r * 2, r * 2, 180.0f, 90.0f);
            path.AddArc(rect.X + rect.Width - r * 2, rect.Y, r * 2, r * 2, 270.0f, 90.0f);
            path.AddArc(rect.X + rect.Width - r * 2, rect.Y + rect.Height - r * 2, r * 2, r * 2, 0.0f, 90.0f);
            path.AddArc(rect.X, rect.Y + rect.Height - r * 2, r * 2, r * 2, 90.0f, 90.0f);
            path.CloseFigure();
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

        void ApplyWindowRect(HWND hwnd, const RECT& rect, BYTE alpha)
        {
            SetWindowPos(hwnd, nullptr, rect.left, rect.top,
                rect.right - rect.left, rect.bottom - rect.top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            // 动画期间用分层透明度实现淡入淡出；结束后恢复普通窗口属性。
            if (alpha < 255)
            {
                const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
                if ((exStyle & WS_EX_LAYERED) == 0)
                {
                    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle | WS_EX_LAYERED);
                }
                SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);
            }
            else
            {
                const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
                if ((exStyle & WS_EX_LAYERED) != 0)
                {
                    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle & ~WS_EX_LAYERED);
                }
            }
        }

        void SetWebBounds(WebWindow& win)
        {
            if (!win.controller) return;
            RECT client{};
            GetClientRect(win.hwnd, &client);
            const int h = (std::max)(0, static_cast<int>(client.bottom - kCaptionHeight));
            const RECT bounds{ 0, kCaptionHeight, client.right, kCaptionHeight + h };
            win.controller->put_Bounds(bounds);
        }

        void DrawWindowCaption(WebWindow& win)
        {
            RECT client{};
            GetClientRect(win.hwnd, &client);
            const int width = client.right;
            if (width <= 0) return;

            HDC dc = GetDC(win.hwnd);
            if (dc == nullptr) return;
            const HDC buffer = CreateCompatibleDC(dc);
            const HBITMAP bitmap = CreateCompatibleBitmap(dc, width, kCaptionHeight);
            const HGDIOBJ old = buffer != nullptr && bitmap != nullptr
                ? SelectObject(buffer, bitmap) : nullptr;
            const bool ok = buffer != nullptr && bitmap != nullptr && old != nullptr && old != HGDI_ERROR;
            HDC paintDc = ok ? buffer : dc;

            HBRUSH back = CreateSolidBrush(RGB(16, 19, 26));
            const RECT captionRect{ 0, 0, width, kCaptionHeight };
            FillRect(paintDc, &captionRect, back);
            DeleteObject(back);

            Gdiplus::Graphics g(paintDc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

            if (win.active)
            {
                Gdiplus::Pen edge(Gdiplus::Color(150, 18, 232, 224), 1.0f);
                g.DrawLine(&edge, width * 0.18f, 0.5f, width * 0.82f, 0.5f);
            }
            Gdiplus::Pen divider(Gdiplus::Color(255, 255, 255, 20), 1.0f);
            g.DrawLine(&divider, 0.0f, kCaptionHeight - 0.5f, static_cast<Gdiplus::REAL>(width),
                kCaptionHeight - 0.5f);

            // macOS 交通灯（红/黄/绿），悬停显示符号；非激活时整体变灰。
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
                Gdiplus::Color fill = colors[i];
                if (!win.active)
                {
                    fill = Gdiplus::Color(255, 92, 98, 108);
                }
                else if (win.hoverTraffic == i || win.pressedTraffic == i)
                {
                    fill = Gdiplus::Color(255,
                        (std::min)(255, fill.GetR() + (i == 0 ? 10 : 12)),
                        (std::min)(255, fill.GetG() + 12),
                        (std::min)(255, fill.GetB() + 12));
                }
                Gdiplus::SolidBrush dot(fill);
                g.FillEllipse(&dot, cx - kTrafficRadius, cy - kTrafficRadius,
                    kTrafficRadius * 2.0f, kTrafficRadius * 2.0f);

                if (win.active && (win.hoverTraffic == i || win.pressedTraffic == i))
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

            // 居中标题
            Gdiplus::FontFamily family(L"Microsoft YaHei UI");
            Gdiplus::Font font(&family, 12.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush textBrush(Gdiplus::Color(win.active ? 225 : 130, 215, 222, 232));
            Gdiplus::StringFormat format;
            format.SetAlignment(Gdiplus::StringAlignmentCenter);
            format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            const DesktopHost& host = DesktopHost::Instance();
            const std::wstring title = host.Config().items[win.index].title;
            g.DrawString(title.c_str(), static_cast<int>(title.size()), &font,
                Gdiplus::RectF(80.0f, 0.0f, static_cast<Gdiplus::REAL>(width - 160),
                    static_cast<Gdiplus::REAL>(kCaptionHeight)), &format, &textBrush);

            if (ok)
            {
                g.Flush(Gdiplus::FlushIntentionSync);
                BitBlt(dc, 0, 0, width, kCaptionHeight, buffer, 0, 0, SRCCOPY);
                SelectObject(buffer, old);
            }
            if (bitmap != nullptr) DeleteObject(bitmap);
            if (buffer != nullptr) DeleteDC(buffer);
            ReleaseDC(win.hwnd, dc);
        }

        int HitTraffic(const POINT& pt)
        {
            if (pt.y < 0 || pt.y >= kCaptionHeight) return -1;
            for (int i = 0; i < 3; ++i)
            {
                const int cx = kTrafficStartX + i * kTrafficGap;
                const int cy = kCaptionHeight / 2;
                const int dx = pt.x - cx;
                const int dy = pt.y - cy;
                if (dx * dx + dy * dy <= (kTrafficRadius + 4) * (kTrafficRadius + 4))
                {
                    return i;
                }
            }
            return -1;
        }

        LRESULT CALLBACK WebWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
        {
            WebWindow* win = reinterpret_cast<WebWindow*>(
                GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (win == nullptr) return DefWindowProc(hwnd, message, wParam, lParam);

            switch (message)
            {
            case WM_NCHITTEST:
            {
                POINT screen{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                POINT pt = screen;
                ScreenToClient(hwnd, &pt);
                if (pt.y >= 0 && pt.y < kCaptionHeight)
                {
                    return HitTraffic(pt) >= 0 ? HTCLIENT : HTCAPTION;
                }
                return DefWindowProc(hwnd, message, wParam, lParam);
            }
            case WM_NCLBUTTONDBLCLK:
                if (wParam == HTCAPTION)
                {
                    if (IsZoomed(hwnd))
                    {
                        SetWindowPos(hwnd, nullptr, win->restoreRect.left, win->restoreRect.top,
                            win->restoreRect.right - win->restoreRect.left,
                            win->restoreRect.bottom - win->restoreRect.top,
                            SWP_NOZORDER | SWP_NOACTIVATE);
                    }
                    else
                    {
                        GetWindowRect(hwnd, &win->restoreRect);
                        MONITORINFO mi{ sizeof(mi) };
                        GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
                        const RECT& work = mi.rcWork;
                        SetWindowPos(hwnd, nullptr, work.left, work.top,
                            work.right - work.left, work.bottom - work.top,
                            SWP_NOZORDER | SWP_NOACTIVATE);
                    }
                    SetWebBounds(*win);
                    DrawWindowCaption(*win);
                    return 0;
                }
                break;
            case WM_MOUSEMOVE:
            {
                POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                const int hover = HitTraffic(pt);
                if (hover != win->hoverTraffic)
                {
                    win->hoverTraffic = hover;
                    DrawWindowCaption(*win);
                }
                return 0;
            }
            case WM_MOUSELEAVE:
                if (win->hoverTraffic != -1)
                {
                    win->hoverTraffic = -1;
                    DrawWindowCaption(*win);
                }
                return 0;
            case WM_LBUTTONDOWN:
            {
                POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                const int hit = HitTraffic(pt);
                if (hit >= 0)
                {
                    win->pressedTraffic = hit;
                    SetCapture(hwnd);
                    DrawWindowCaption(*win);
                    return 0;
                }
                return 0;
            }
            case WM_LBUTTONUP:
            {
                POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                const int hit = HitTraffic(pt);
                const int pressed = win->pressedTraffic;
                win->pressedTraffic = -1;
                if (GetCapture() == hwnd) ReleaseCapture();
                DrawWindowCaption(*win);
                if (pressed >= 0 && hit == pressed)
                {
                    if (pressed == 0)
                    {
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    }
                    else if (pressed == 1)
                    {
                        ShowWindow(hwnd, SW_MINIMIZE);
                    }
                    else
                    {
                        PostMessageW(hwnd, WM_NCLBUTTONDBLCLK, HTCAPTION, lParam);
                    }
                }
                return 0;
            }
            case WM_ACTIVATE:
                win->active = (LOWORD(wParam) != WA_INACTIVE);
                DrawWindowCaption(*win);
                return 0;
            case WM_SIZE:
                if (wParam == SIZE_RESTORED)
                {
                    win->minimized = false;
                    win->visible = true;
                }
                if (win->anim == WebWindow::AnimKind::None)
                {
                    SetWebBounds(*win);
                }
                return 0;
            case WM_PAINT:
            {
                PAINTSTRUCT ps;
                BeginPaint(hwnd, &ps);
                DrawWindowCaption(*win);
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_ERASEBKGND:
                return 1;
            case WM_TIMER:
                if (wParam == kAnimTimerId)
                {
                    const ULONGLONG elapsed = GetTickCount64() - win->animStart;
                    const auto kind = win->anim;
                    ULONGLONG duration = kOpenDuration;
                    if (kind == WebWindow::AnimKind::Close) duration = kCloseDuration;
                    else if (kind == WebWindow::AnimKind::Minimize || kind == WebWindow::AnimKind::Restore)
                        duration = kMinimizeDuration;
                    const double raw = duration == 0 ? 1.0 :
                        (std::min)(1.0, static_cast<double>(elapsed) / static_cast<double>(duration));
                    const double eased = (kind == WebWindow::AnimKind::Open)
                        ? EaseOutBack(raw) : EaseOutCubic(raw);
                    const BYTE alpha = static_cast<BYTE>(std::lround(255.0 * EaseOutCubic(raw)));
                    RECT target = LerpRect(win->animFrom, win->animTo, eased);
                    ApplyWindowRect(hwnd, target,
                        kind == WebWindow::AnimKind::Close ||
                        kind == WebWindow::AnimKind::Minimize
                            ? static_cast<BYTE>(255 - alpha) : alpha);
                    if (raw >= 1.0)
                    {
                        KillTimer(hwnd, kAnimTimerId);
                        win->anim = WebWindow::AnimKind::None;
                        if (kind == WebWindow::AnimKind::Close)
                        {
                            DestroyWindow(hwnd);
                        }
                        else if (kind == WebWindow::AnimKind::Minimize)
                        {
                            if (win->controller) win->controller->put_IsVisible(FALSE);
                            win->visible = false;
                            win->minimized = true;
                            ShowWindow(hwnd, SW_MINIMIZE);
                        }
                        else
                        {
                            ApplyWindowRect(hwnd, win->animTo, 255);
                            win->visible = true;
                            win->minimized = false;
                            if (win->controller)
                            {
                                SetWebBounds(*win);
                                win->controller->put_IsVisible(TRUE);
                            }
                        }
                        DrawWindowCaption(*win);
                    }
                    return 0;
                }
                break;
            case WM_CLOSE:
                if (win->anim == WebWindow::AnimKind::None)
                {
                    win->anim = WebWindow::AnimKind::Close;
                    win->animStart = GetTickCount64();
                    GetWindowRect(hwnd, &win->animFrom);
                    win->animTo = RECT{ win->anchor.x - 26, win->anchor.y - 26,
                        win->anchor.x + 26, win->anchor.y + 26 };
                    win->animDock = win->anchor;
                    if (win->controller) win->controller->put_IsVisible(FALSE);
                    SetTimer(hwnd, kAnimTimerId, kAnimFrameMs, nullptr);
                }
                return 0;
            case WM_DESTROY:
                KillTimer(hwnd, kAnimTimerId);
                if (win->newWindowToken.value != 0 && win->webview)
                {
                    win->webview->remove_NewWindowRequested(win->newWindowToken);
                    win->newWindowToken = {};
                }
                win->controller.Reset();
                win->webview.Reset();
                win->hwnd = nullptr;
                win->open = false;
                win->visible = false;
                win->minimized = false;
                win->anim = WebWindow::AnimKind::None;
                return 0;
            default:
                break;
            }
            return DefWindowProc(hwnd, message, wParam, lParam);
        }
    }

    // ---------------- DesktopHost::Impl ----------------
    struct DesktopHost::Impl
    {
        HINSTANCE instance = nullptr;
        HWND mainWindow = nullptr;
        DesktopConfig config;
        std::vector<std::unique_ptr<WebWindow>> windows;
        ComPtr<ICoreWebView2Environment> environment;
        ComPtr<ICoreWebView2Environment> envRef;
        std::vector<int> pending;
        bool initialized = false;
        bool hasLocalConfig = false;
        int cascade = 0;

        void CreateEnv()
        {
            const std::wstring userData = GetLocalAppDataDir() + L"\\kjmgzs\\webview2";
            CreateDirectoryW((GetLocalAppDataDir() + L"\\kjmgzs").c_str(), nullptr);
            CreateDirectoryW(userData.c_str(), nullptr);

            auto* handler = new EnvCreatedHandler(
                [this](HRESULT hr, ICoreWebView2Environment* env)
                {
                    if (SUCCEEDED(hr) && env != nullptr)
                    {
                        environment = env;
                        envRef = env;
                        for (int idx : pending)
                        {
                            OpenWindow(idx, windows[idx]->anchor);
                        }
                        pending.clear();
                    }
                });
            const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
                nullptr, userData.c_str(), nullptr, handler);
            handler->Release();
            if (FAILED(hr))
            {
                environment.Reset();
            }
        }

        RECT TargetRect(int index)
        {
            MONITORINFO mi{ sizeof(mi) };
            HMONITOR monitor = mainWindow != nullptr
                ? MonitorFromWindow(mainWindow, MONITOR_DEFAULTTONEAREST)
                : MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
            GetMonitorInfoW(monitor, &mi);
            const RECT& work = mi.rcWork;
            const int width = (std::min)(config.windowWidth, static_cast<int>(work.right - work.left - 60));
            const int height = (std::min)(config.windowHeight, static_cast<int>(work.bottom - work.top - 130));
            int left = static_cast<int>(work.left + (work.right - work.left - width) / 2);
            int top = static_cast<int>(work.top + (work.bottom - work.top - height) / 2 - 20);
            const int offset = (cascade++ % 6) * 28;
            left += offset - 60;
            top += offset - 40;
            left = (std::max)(static_cast<int>(work.left + 12), (std::min)(left, static_cast<int>(work.right - width - 12)));
            top = (std::max)(static_cast<int>(work.top + 12), (std::min)(top, static_cast<int>(work.bottom - height - 78)));
            return RECT{ left, top, left + width, top + height };
        }

        void OpenWindow(int index, POINT dockIconCenter)
        {
            if (index < 0 || index >= static_cast<int>(windows.size())) return;
            WebWindow& win = *windows[index];
            win.anchor = dockIconCenter;

            if (win.open && win.hwnd != nullptr)
            {
                if (win.minimized)
                {
                    win.anim = WebWindow::AnimKind::Restore;
                    win.animStart = GetTickCount64();
                    win.animFrom = RECT{ dockIconCenter.x - 28, dockIconCenter.y - 28,
                        dockIconCenter.x + 28, dockIconCenter.y + 28 };
                    win.animTo = win.restoreRect;
                    ShowWindow(win.hwnd, SW_RESTORE);
                    SetTimer(win.hwnd, kAnimTimerId, kAnimFrameMs, nullptr);
                    if (win.controller) win.controller->put_IsVisible(TRUE);
                    win.visible = true;
                    win.minimized = false;
                }
                else
                {
                    ShowWindow(win.hwnd, SW_RESTORE);
                    SetWindowPos(win.hwnd, HWND_TOP, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                    SetForegroundWindow(win.hwnd);
                }
                return;
            }

            if (!environment)
            {
                if (std::find(pending.begin(), pending.end(), index) == pending.end())
                {
                    pending.push_back(index);
                    CreateEnv();
                }
                return;
            }

            const RECT target = TargetRect(index);
            HWND hwnd = CreateWindowExW(
                WS_EX_APPWINDOW, kWindowClassName, config.items[index].title.c_str(),
                WS_OVERLAPPED | WS_THICKFRAME | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                target.left, target.top, target.right - target.left, target.bottom - target.top,
                nullptr, nullptr, instance, nullptr);
            if (hwnd == nullptr) return;

            // Win11 原生圆角；Win10 下自动忽略。
            const DWORD corner = 2; // DWMWCP_ROUND
            DwmSetWindowAttribute(hwnd, 33, &corner, sizeof(corner));

            win.hwnd = hwnd;
            win.index = index;
            win.open = true;
            win.minimized = false;
            win.active = true;
            win.restoreRect = target;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&win));

            // 从 Dock 图标位置缩放淡入打开。
            win.anim = WebWindow::AnimKind::Open;
            win.animStart = GetTickCount64();
            win.animFrom = RECT{ dockIconCenter.x - 28, dockIconCenter.y - 28,
                dockIconCenter.x + 28, dockIconCenter.y + 28 };
            win.animTo = target;
            ShowWindow(hwnd, SW_SHOW);
            SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SetTimer(hwnd, kAnimTimerId, kAnimFrameMs, nullptr);

            auto* handler = new ControllerCreatedHandler(
                [this, index](HRESULT hr, ICoreWebView2Controller* controller)
                {
                    if (FAILED(hr) || controller == nullptr ||
                        index >= static_cast<int>(windows.size())) return;
                    WebWindow& w = *windows[index];
                    if (w.hwnd == nullptr) return;
                    w.controller = controller;
                    controller->get_CoreWebView2(&w.webview);
                    ComPtr<ICoreWebView2Controller3> controller3;
                    if (SUCCEEDED(controller->QueryInterface(IID_PPV_ARGS(&controller3))))
                    {
                        controller3->put_BoundsMode(COREWEBVIEW2_BOUNDS_MODE_USE_RAW_PIXELS);
                    }
                    SetWebBounds(w);
                    if (w.webview)
                    {
                        auto* newWin = new NewWindowHandler(w.webview.Get());
                        w.webview->add_NewWindowRequested(newWin, &w.newWindowToken);
                        newWin->Release();
                        const WebPageItem& item = config.items[index];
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
                        w.visible = true;
                    }
                });
            const HRESULT hr = environment->CreateCoreWebView2Controller(hwnd, handler);
            handler->Release();
            if (FAILED(hr))
            {
                DestroyWindow(hwnd);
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
        impl_ = new Impl();
        impl_->instance = instance;
        impl_->mainWindow = mainWindow;
        impl_->config = LoadConfig(impl_->hasLocalConfig);

        WNDCLASSEXW wcex{};
        wcex.cbSize = sizeof(wcex);
        wcex.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
        wcex.lpfnWndProc = WebWindowProc;
        wcex.hInstance = instance;
        wcex.hIcon = LoadIcon(instance, MAKEINTRESOURCE(IDI_KJMGZS));
        wcex.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wcex.hbrBackground = nullptr;
        wcex.lpszClassName = kWindowClassName;
        RegisterClassExW(&wcex);

        impl_->windows.resize(impl_->config.items.size());
        for (size_t i = 0; i < impl_->windows.size(); ++i)
        {
            impl_->windows[i].reset(new WebWindow());
            impl_->windows[i]->index = static_cast<int>(i);
        }
        impl_->initialized = true;
        impl_->CreateEnv();
        return true;
    }

    void DesktopHost::Shutdown()
    {
        if (impl_ == nullptr) return;
        for (auto& win : impl_->windows)
        {
            if (win->hwnd != nullptr)
            {
                DestroyWindow(win->hwnd);
            }
        }
        impl_->windows.clear();
        impl_->environment.Reset();
        impl_->envRef.Reset();
        delete impl_;
        impl_ = nullptr;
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
        if (impl_ == nullptr || impl_->hasLocalConfig || config.items.empty()) return;
        impl_->config = config;
        impl_->windows.resize(config.items.size());
        for (size_t i = 0; i < impl_->windows.size(); ++i)
        {
            impl_->windows[i].reset(new WebWindow());
            impl_->windows[i]->index = static_cast<int>(i);
        }
    }

    const DesktopConfig& DesktopHost::Config() const
    {
        static const DesktopConfig fallback;
        return impl_ != nullptr ? impl_->config : fallback;
    }

    bool DesktopHost::IsOpen(int index) const
    {
        return impl_ != nullptr && index >= 0 &&
            index < static_cast<int>(impl_->windows.size()) && impl_->windows[index]->open;
    }

    bool DesktopHost::IsWindowMinimized(int index) const
    {
        return impl_ != nullptr && index >= 0 &&
            index < static_cast<int>(impl_->windows.size()) && impl_->windows[index]->minimized;
    }

    bool DesktopHost::IsAnimating(int index) const
    {
        return impl_ != nullptr && index >= 0 &&
            index < static_cast<int>(impl_->windows.size()) &&
            impl_->windows[index]->anim != WebWindow::AnimKind::None;
    }

    void DesktopHost::Activate(int index, POINT dockIconCenter)
    {
        if (impl_ != nullptr)
        {
            impl_->OpenWindow(index, dockIconCenter);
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

    HWND DesktopHost::FirstWindow() const
    {
        if (impl_ == nullptr) return nullptr;
        for (auto& win : impl_->windows)
        {
            if (win->hwnd != nullptr) return win->hwnd;
        }
        return nullptr;
    }

    void DesktopHost::BringAllToFront()
    {
        if (impl_ == nullptr) return;
        for (auto& win : impl_->windows)
        {
            if (win->hwnd != nullptr && !win->minimized && win->anim == WebWindow::AnimKind::None)
            {
                SetWindowPos(win->hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
        }
    }
}
