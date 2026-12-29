#pragma once

#include <windows.h>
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
        std::wstring glyph;      // Dock 图标文字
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

    class DesktopHost
    {
    public:
        static DesktopHost& Instance();

        // 初始化 WebView2 环境与窗口清单；mainWindow 用于关闭时的联动。
        bool Initialize(HINSTANCE instance, HWND mainWindow);
        void Shutdown();

        const DesktopConfig& Config() const;
        // 远程清单仅在本地 windows.json 缺失时生效。
        void SetRemoteConfig(const DesktopConfig& config);
        bool IsOpen(int index) const;
        bool IsWindowMinimized(int index) const;
        bool IsAnimating(int index) const;

        // 从 Dock 图标处弹出窗口；若已打开则激活，若最小化则还原。
        void Activate(int index, POINT dockIconCenter);
        void CloseAll();

        // 由主窗口转发崩溃/关闭流程。
        HWND FirstWindow() const;
        void BringAllToFront();

    private:
        DesktopHost() = default;
        ~DesktopHost() = default;
        DesktopHost(const DesktopHost&) = delete;
        DesktopHost& operator=(const DesktopHost&) = delete;

        struct Impl;
        Impl* impl_ = nullptr;
    };
}
