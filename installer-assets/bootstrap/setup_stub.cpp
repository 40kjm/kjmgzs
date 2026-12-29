#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>

namespace
{
	constexpr char kFooterMagic[] = "KJMGZSPK";
	constexpr DWORD kFooterSize = sizeof(kFooterMagic) - 1 + sizeof(unsigned long long);

	std::wstring QuotePowerShell(const std::wstring& value)
	{
		std::wstring quoted = L"'";
		for (wchar_t character : value)
		{
			quoted += character;
			if (character == L'\'')
			{
				quoted += L'\'';
			}
		}
		quoted += L"'";
		return quoted;
	}

	bool WriteAll(HANDLE file, const char* data, unsigned long long size)
	{
		while (size > 0)
		{
			const DWORD chunk = size > MAXDWORD ? MAXDWORD : static_cast<DWORD>(size);
			DWORD written = 0;
			if (!WriteFile(file, data, chunk, &written, nullptr) || written == 0)
			{
				return false;
			}
			data += written;
			size -= written;
		}
		return true;
	}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	wchar_t modulePath[MAX_PATH] = {};
	const DWORD moduleLength = GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
	if (moduleLength == 0 || moduleLength >= MAX_PATH)
	{
		MessageBoxW(nullptr, L"无法读取安装程序路径。", L"科技喵工作室 安装程序", MB_ICONERROR);
		return 1;
	}

	HANDLE module = CreateFileW(modulePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	LARGE_INTEGER moduleSize = {};
	if (module == INVALID_HANDLE_VALUE || !GetFileSizeEx(module, &moduleSize) || moduleSize.QuadPart < kFooterSize)
	{
		if (module != INVALID_HANDLE_VALUE) CloseHandle(module);
		MessageBoxW(nullptr, L"安装包数据无效。", L"科技喵工作室 安装程序", MB_ICONERROR);
		return 1;
	}

	LARGE_INTEGER footerPosition = {};
	footerPosition.QuadPart = moduleSize.QuadPart - kFooterSize;
	SetFilePointerEx(module, footerPosition, nullptr, FILE_BEGIN);
	char footer[sizeof(kFooterMagic) - 1] = {};
	unsigned long long payloadSize = 0;
	DWORD read = 0;
	const bool footerValid = ReadFile(module, footer, sizeof(footer), &read, nullptr)
		&& read == sizeof(footer)
		&& std::string(footer, sizeof(footer)) == kFooterMagic
		&& ReadFile(module, &payloadSize, sizeof(payloadSize), &read, nullptr)
		&& read == sizeof(payloadSize)
		&& payloadSize <= static_cast<unsigned long long>(moduleSize.QuadPart - kFooterSize);
	if (!footerValid)
	{
		CloseHandle(module);
		MessageBoxW(nullptr, L"安装包数据验证失败。", L"科技喵工作室 安装程序", MB_ICONERROR);
		return 1;
	}

	wchar_t tempPath[MAX_PATH] = {};
	wchar_t tempRoot[MAX_PATH] = {};
	if (GetTempPathW(MAX_PATH, tempRoot) == 0 || GetTempFileNameW(tempRoot, L"kjm", 0, tempPath) == 0)
	{
		CloseHandle(module);
		MessageBoxW(nullptr, L"无法创建临时安装目录。", L"科技喵工作室 安装程序", MB_ICONERROR);
		return 1;
	}
	DeleteFileW(tempPath);
	if (!CreateDirectoryW(tempPath, nullptr))
	{
		CloseHandle(module);
		MessageBoxW(nullptr, L"无法创建临时安装目录。", L"科技喵工作室 安装程序", MB_ICONERROR);
		return 1;
	}

	const std::filesystem::path tempDirectory(tempPath);
	const std::filesystem::path archivePath = tempDirectory / L"payload.zip";
	HANDLE archive = CreateFileW(archivePath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	LARGE_INTEGER payloadPosition = {};
	payloadPosition.QuadPart = moduleSize.QuadPart - kFooterSize - static_cast<LONGLONG>(payloadSize);
	SetFilePointerEx(module, payloadPosition, nullptr, FILE_BEGIN);
	std::vector<char> buffer(1024 * 1024);
	unsigned long long remaining = payloadSize;
	bool copied = archive != INVALID_HANDLE_VALUE;
	while (copied && remaining > 0)
	{
		const DWORD chunk = remaining > buffer.size() ? static_cast<DWORD>(buffer.size()) : static_cast<DWORD>(remaining);
		if (!ReadFile(module, buffer.data(), chunk, &read, nullptr) || read != chunk || !WriteAll(archive, buffer.data(), read))
		{
			copied = false;
			break;
		}
		remaining -= read;
	}
	if (archive != INVALID_HANDLE_VALUE) CloseHandle(archive);
	CloseHandle(module);
	if (!copied)
	{
		std::filesystem::remove_all(tempDirectory);
		MessageBoxW(nullptr, L"无法解压安装数据。", L"科技喵工作室 安装程序", MB_ICONERROR);
		return 1;
	}

	const std::filesystem::path extractDirectory = tempDirectory / L"files";
	std::wstring command = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \"Expand-Archive -LiteralPath ";
	command += QuotePowerShell(archivePath.wstring());
	command += L" -DestinationPath ";
	command += QuotePowerShell(extractDirectory.wstring());
	command += L" -Force; if ($?) { & (Join-Path ";
	command += QuotePowerShell(extractDirectory.wstring());
	command += L" 'install.ps1') }\"";

	STARTUPINFOW startup = {};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION process = {};
	std::vector<wchar_t> mutableCommand(command.begin(), command.end());
	mutableCommand.push_back(L'\0');
	const BOOL started = CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
	if (!started)
	{
		std::filesystem::remove_all(tempDirectory);
		MessageBoxW(nullptr, L"无法启动安装程序组件。", L"科技喵工作室 安装程序", MB_ICONERROR);
		return 1;
	}

	WaitForSingleObject(process.hProcess, INFINITE);
	DWORD exitCode = 1;
	GetExitCodeProcess(process.hProcess, &exitCode);
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	std::filesystem::remove_all(tempDirectory);
	if (exitCode != 0)
	{
		MessageBoxW(nullptr, L"安装失败。请确认 Windows PowerShell 可用后重试。", L"科技喵工作室 安装程序", MB_ICONERROR);
		return static_cast<int>(exitCode);
	}
	return 0;
}
