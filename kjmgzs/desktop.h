#pragma once

#include <windows.h>
#include <objbase.h>
#include <gdiplus.h>
#include <memory>
#include <string>
#include <vector>

namespace kjmgzs
{
    struct WebPageItem
    {
        std::wstring id;
        std::wstring title;
        std::wstring url;        // 为空时使用内置占位页
        std::wstring accent;     // #RRGGBB
        std::wstring icon;       // 网站图标名（内嵌 RCDATA / 同目录 site_icons）
        std::wstring glyph;      // 无图标时的回退文字
        std::wstring subtitle;   // 占位页说明
    };

    struct DesktopConfig
    {
        int windowWidth = 940;
        int windowHeight = 600;
        std::vector<WebPageItem> items;
    };

    // 解析 windows.json（UTF-8），成功且条目非空时返回 true。
    bool ParseWindowsConfig(const std::string& json, DesktopConfig& config);

    // 网页窗口全部是主窗口的子窗口，绝不跑出主窗口客户区。
    class DesktopHost
    {
    public:
        static DesktopHost& Instance();

        // 初始化 WebView2 环境与窗口清单；mainWindow 是网页窗口的唯一父窗口。
        bool Initialize(HINSTANCE instance, HWND mainWindow);
        void Shutdown();

        const DesktopConfig& Config() const;
        // 返回对应站点图标的缓存 Image（可能为 nullptr，调用方需回退到文字字形）。
        Gdiplus::Image* GetSiteIcon(int index);
        // 远程清单仅在本地 windows.json 缺失时生效；允许在 Initialize 之前调用。
        void SetRemoteConfig(const DesktopConfig& config);
        bool IsOpen(int index) const;

        // dockIconCenter 使用主窗口客户区坐标；若已打开则置顶激活，若最小化则还原。
        void Activate(int index, POINT dockIconCenter);
        void BringToFront(int index);
        void CloseAll();
        // 清除 WebView2 内所有站点的登录态（Cookie、本地存储、IndexedDB 等）。
        bool ClearSessionData();

        // 主窗口尺寸变化时把所有子窗口约束回主窗口内部。
        void OnParentResized();

    private:
        DesktopHost() = default;
        ~DesktopHost() = default;
        DesktopHost(const DesktopHost&) = delete;
        DesktopHost& operator=(const DesktopHost&) = delete;

        struct Impl;
        std::shared_ptr<Impl> impl_;
    };
}
