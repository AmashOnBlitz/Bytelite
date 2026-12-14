#ifdef _WIN32
#include "WelcomeWindow.h"
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cctype>
#include <thread>
#include <vector>

namespace bytelite::welcome {
	namespace {
		using Microsoft::WRL::ComPtr;

		constexpr int EXITOK = 0;
		constexpr int EXITSOFTWARE = 70;

		constexpr float WINDOWWIDTH = 560.0f;
		constexpr float WINDOWHEIGHT = 496.0f;
		constexpr float MARGIN = 24.0f;
		constexpr float ROWHEIGHT = 22.0f;
		constexpr float BARTOP = 444.0f;

		constexpr UINT WMEXTENSIONSTATE = WM_APP + 1;

		constexpr const wchar_t* WINDOWCLASS = L"ByteliteWelcomeWindow";
		constexpr const wchar_t* EXTENSIONID = L"AmashShafiJami.bytelite";
		constexpr const wchar_t* MARKETPLACEURL = L"https://marketplace.visualstudio.com/items?itemName=AmashShafiJami.bytelite";
		constexpr const wchar_t* VSCODEURL = L"vscode:extension/AmashShafiJami.bytelite";

		constexpr UINT32 BACKGROUND = 0xFFFFFF;
		constexpr UINT32 BAR = 0xF0F0F0;
		constexpr UINT32 LINE = 0xDFDFDF;
		constexpr UINT32 FOREGROUND = 0x1A1A1A;
		constexpr UINT32 MUTED = 0x5F5F5F;
		constexpr UINT32 GREEN = 0x107C10;
		constexpr UINT32 RED = 0xC42B1C;

		enum class ExtensionState {
			Checking,
			NoCli,
			NotInstalled,
			Installing,
			Installed,
			Failed
		};

		enum class Target {
			None,
			Primary,
			Secondary,
			Close
		};

		std::wstring Widen(const std::string& text) {
			if (text.empty())
				return L"";
			int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
			std::wstring result(static_cast<std::size_t>(size), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), result.data(), size);
			return result;
		}

		std::string ToLower(std::string text) {
			for (char& c : text)
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			return text;
		}

		std::wstring GetEnv(const wchar_t* name) {
			DWORD length = GetEnvironmentVariableW(name, nullptr, 0);
			if (length == 0)
				return L"";
			std::wstring value(length, L'\0');
			DWORD written = GetEnvironmentVariableW(name, value.data(), length);
			value.resize(written);
			return value;
		}

		bool IsOnPath(const std::filesystem::path& dir) {
			std::wstring value = GetEnv(L"PATH");
			std::size_t start = 0;
			while (start <= value.size()) {
				std::size_t end = value.find(L';', start);
				if (end == std::wstring::npos)
					end = value.size();

				std::wstring entry = value.substr(start, end - start);
				start = end + 1;

				std::erase(entry, L'"');
				if (entry.empty())
					continue;

				std::error_code error;
				if (std::filesystem::equivalent(entry, dir, error))
					return true;
			}
			return false;
		}

		std::filesystem::path FindCodeCli() {
			wchar_t found[MAX_PATH];
			if (SearchPathW(nullptr, L"code.cmd", nullptr, MAX_PATH, found, nullptr) > 0)
				return found;

			std::vector<std::filesystem::path> candidates;
			std::wstring localAppData = GetEnv(L"LOCALAPPDATA");
			if (!localAppData.empty())
				candidates.push_back(std::filesystem::path(localAppData) / L"Programs" / L"Microsoft VS Code" / L"bin" / L"code.cmd");

			std::wstring programFiles = GetEnv(L"ProgramFiles");
			if (!programFiles.empty())
				candidates.push_back(std::filesystem::path(programFiles) / L"Microsoft VS Code" / L"bin" / L"code.cmd");

			for (const std::filesystem::path& candidate : candidates) {
				std::error_code error;
				if (std::filesystem::exists(candidate, error))
					return candidate;
			}
			return {};
		}

		bool HasVsCodeProtocol() {
			HKEY key = nullptr;
			if (RegOpenKeyExW(HKEY_CLASSES_ROOT, L"vscode", 0, KEY_READ, &key) != ERROR_SUCCESS)
				return false;
			RegCloseKey(key);
			return true;
		}

		bool RunHidden(const std::wstring& commandLine, std::string& output, DWORD& exitCode) {
			SECURITY_ATTRIBUTES attributes = {};
			attributes.nLength = sizeof(attributes);
			attributes.bInheritHandle = TRUE;

			HANDLE readEnd = nullptr;
			HANDLE writeEnd = nullptr;
			if (!CreatePipe(&readEnd, &writeEnd, &attributes, 0))
				return false;
			SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);

			HANDLE nullInput = CreateFileW(
				L"NUL",
				GENERIC_READ,
				FILE_SHARE_READ | FILE_SHARE_WRITE,
				&attributes,
				OPEN_EXISTING,
				FILE_ATTRIBUTE_NORMAL,
				nullptr
			);

			STARTUPINFOW startup = {};
			startup.cb = sizeof(startup);
			startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
			startup.wShowWindow = SW_HIDE;
			startup.hStdInput = nullInput;
			startup.hStdOutput = writeEnd;
			startup.hStdError = writeEnd;

			PROCESS_INFORMATION process = {};
			std::wstring mutableLine = commandLine;
			BOOL started = CreateProcessW(
				nullptr,
				mutableLine.data(),
				nullptr,
				nullptr,
				TRUE,
				CREATE_NO_WINDOW,
				nullptr,
				nullptr,
				&startup,
				&process
			);

			CloseHandle(writeEnd);
			if (nullInput != INVALID_HANDLE_VALUE)
				CloseHandle(nullInput);
			if (!started) {
				CloseHandle(readEnd);
				return false;
			}

			char buffer[4096];
			DWORD count = 0;
			while (ReadFile(readEnd, buffer, sizeof(buffer), &count, nullptr) && count > 0)
				output.append(buffer, count);

			WaitForSingleObject(process.hProcess, INFINITE);
			GetExitCodeProcess(process.hProcess, &exitCode);
			CloseHandle(process.hProcess);
			CloseHandle(process.hThread);
			CloseHandle(readEnd);
			return true;
		}

		std::wstring CliCommand(const std::filesystem::path& cli, const std::wstring& arguments) {
			return L"cmd.exe /d /s /c \"\"" + cli.wstring() + L"\" " + arguments + L"\"";
		}

		void QueryExtension(HWND window) {
			std::filesystem::path cli = FindCodeCli();
			ExtensionState state = ExtensionState::NoCli;
			if (!cli.empty()) {
				state = ExtensionState::NotInstalled;
				std::string output;
				DWORD exitCode = 1;
				if (RunHidden(CliCommand(cli, L"--list-extensions"), output, exitCode) &&
					exitCode == 0 &&
					ToLower(output).find("amashshafijami.bytelite") != std::string::npos)
					state = ExtensionState::Installed;
			}
			PostMessageW(window, WMEXTENSIONSTATE, static_cast<WPARAM>(state), 0);
		}

		void InstallExtension(HWND window) {
			std::filesystem::path cli = FindCodeCli();
			ExtensionState state = ExtensionState::Failed;
			if (!cli.empty()) {
				std::string output;
				DWORD exitCode = 1;
				std::wstring arguments = std::wstring(L"--install-extension ") + EXTENSIONID + L" --force";
				if (RunHidden(CliCommand(cli, arguments), output, exitCode) && exitCode == 0)
					state = ExtensionState::Installed;
			}
			PostMessageW(window, WMEXTENSIONSTATE, static_cast<WPARAM>(state), 0);
		}

		bool OpenUrl(HWND window, const wchar_t* url) {
			HINSTANCE result = ShellExecuteW(window, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
			return reinterpret_cast<INT_PTR>(result) > 32;
		}

		std::wstring PlatformName() {
#if defined(_M_ARM64) || defined(__aarch64__)
			return L"Windows ARM64";
#else
			return L"Windows x64";
#endif
		}
	}

	class WelcomeWindow {
	public:
		explicit WelcomeWindow(const WelcomeInfo& info) : mInfo(info) {

		}

		bool Create() {
			if (FAILED(D2D1CreateFactory(
				D2D1_FACTORY_TYPE_SINGLE_THREADED,
				__uuidof(ID2D1Factory),
				nullptr,
				reinterpret_cast<void**>(mFactory.GetAddressOf()))))
				return false;

			if (FAILED(DWriteCreateFactory(
				DWRITE_FACTORY_TYPE_SHARED,
				__uuidof(IDWriteFactory),
				reinterpret_cast<IUnknown**>(mWrite.GetAddressOf()))))
				return false;

			mTitleFormat = MakeFormat(L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 17.0f);
			mTextFormat = MakeFormat(L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 12.0f);
			mBoldFormat = MakeFormat(L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f);
			mMonoFormat = MakeFormat(L"Consolas", DWRITE_FONT_WEIGHT_NORMAL, 13.0f);
			mButtonFormat = MakeFormat(L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 12.0f);
			mWrapFormat = MakeFormat(L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 12.0f, true);
			if (!mTitleFormat || !mTextFormat || !mBoldFormat || !mMonoFormat || !mButtonFormat || !mWrapFormat)
				return false;

			mButtonFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);

			HDC screen = GetDC(nullptr);
			int dpi = GetDeviceCaps(screen, LOGPIXELSX);
			ReleaseDC(nullptr, screen);
			mScale = static_cast<float>(dpi) / 96.0f;

			mOnPath = IsOnPath(mInfo.binDir);
			BuildLayout();

			HINSTANCE instance = GetModuleHandleW(nullptr);
			HICON icon = LoadIconW(instance, L"IDI_ICON1");
			if (!icon)
				icon = LoadIconW(nullptr, IDI_APPLICATION);

			WNDCLASSEXW windowClass = {};
			windowClass.cbSize = sizeof(windowClass);
			windowClass.style = CS_HREDRAW | CS_VREDRAW;
			windowClass.lpfnWndProc = WindowProc;
			windowClass.hInstance = instance;
			windowClass.hIcon = icon;
			windowClass.hIconSm = icon;
			windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
			windowClass.lpszClassName = WINDOWCLASS;
			if (!RegisterClassExW(&windowClass))
				return false;

			DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
			RECT frame = {
				0,
				0,
				static_cast<LONG>(WINDOWWIDTH * mScale + 0.5f),
				static_cast<LONG>(WINDOWHEIGHT * mScale + 0.5f)
			};
			AdjustWindowRect(&frame, style, FALSE);

			int width = frame.right - frame.left;
			int height = frame.bottom - frame.top;
			RECT workArea = {};
			SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
			int x = workArea.left + ((workArea.right - workArea.left) - width) / 2;
			int y = workArea.top + ((workArea.bottom - workArea.top) - height) / 2;

			std::wstring title = Widen(mInfo.languageName) + L" Setup";
			mWindow = CreateWindowExW(
				0,
				WINDOWCLASS,
				title.c_str(),
				style,
				x,
				y,
				width,
				height,
				nullptr,
				nullptr,
				instance,
				this
			);
			if (!mWindow)
				return false;

			ShowWindow(mWindow, SW_SHOW);
			UpdateWindow(mWindow);
			SetForegroundWindow(mWindow);

			std::thread(QueryExtension, mWindow).detach();
			return true;
		}

		int Run() {
			MSG message = {};
			while (GetMessageW(&message, nullptr, 0, 0) > 0) {
				TranslateMessage(&message);
				DispatchMessageW(&message);
			}
			return static_cast<int>(message.wParam);
		}

	private:
		WelcomeInfo mInfo;
		HWND mWindow = nullptr;
		float mScale = 1.0f;
		bool mOnPath = false;
		bool mTracking = false;
		ExtensionState mState = ExtensionState::Checking;
		Target mHover = Target::None;
		Target mPressed = Target::None;

		D2D1_RECT_F mPrimary = {};
		D2D1_RECT_F mSecondary = {};
		D2D1_RECT_F mClose = {};

		ComPtr<ID2D1Factory> mFactory;
		ComPtr<IDWriteFactory> mWrite;
		ComPtr<ID2D1HwndRenderTarget> mTarget;
		ComPtr<ID2D1SolidColorBrush> mBrush;

		ComPtr<IDWriteTextFormat> mTitleFormat;
		ComPtr<IDWriteTextFormat> mTextFormat;
		ComPtr<IDWriteTextFormat> mBoldFormat;
		ComPtr<IDWriteTextFormat> mMonoFormat;
		ComPtr<IDWriteTextFormat> mButtonFormat;
		ComPtr<IDWriteTextFormat> mWrapFormat;

		static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
			WelcomeWindow* self = nullptr;
			if (message == WM_NCCREATE) {
				CREATESTRUCTW* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
				self = static_cast<WelcomeWindow*>(create->lpCreateParams);
				self->mWindow = window;
				SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
			}
			else {
				self = reinterpret_cast<WelcomeWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
			}

			if (!self)
				return DefWindowProcW(window, message, wParam, lParam);
			return self->HandleMessage(message, wParam, lParam);
		}

		LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
			switch (message) {
			case WM_PAINT: {
				PAINTSTRUCT paint;
				BeginPaint(mWindow, &paint);
				Render();
				EndPaint(mWindow, &paint);
				return 0;
			}
			case WM_ERASEBKGND:
				return 1;
			case WM_SIZE:
				if (mTarget)
					mTarget->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
				return 0;
			case WM_MOUSEMOVE: {
				if (!mTracking) {
					TRACKMOUSEEVENT track = {};
					track.cbSize = sizeof(track);
					track.dwFlags = TME_LEAVE;
					track.hwndTrack = mWindow;
					TrackMouseEvent(&track);
					mTracking = true;
				}
				Target hover = HitTest(
					static_cast<float>(GET_X_LPARAM(lParam)) / mScale,
					static_cast<float>(GET_Y_LPARAM(lParam)) / mScale
				);
				if (hover != mHover) {
					mHover = hover;
					Invalidate();
				}
				return 0;
			}
			case WM_MOUSELEAVE:
				mTracking = false;
				mHover = Target::None;
				Invalidate();
				return 0;
			case WM_SETCURSOR:
				if (LOWORD(lParam) == HTCLIENT && mHover != Target::None && IsEnabled(mHover)) {
					SetCursor(LoadCursorW(nullptr, IDC_HAND));
					return TRUE;
				}
				break;
			case WM_LBUTTONDOWN:
				mPressed = mHover;
				if (mPressed != Target::None)
					SetCapture(mWindow);
				Invalidate();
				return 0;
			case WM_LBUTTONUP: {
				ReleaseCapture();
				Target released = HitTest(
					static_cast<float>(GET_X_LPARAM(lParam)) / mScale,
					static_cast<float>(GET_Y_LPARAM(lParam)) / mScale
				);
				Target pressed = mPressed;
				mPressed = Target::None;
				Invalidate();
				if (pressed != Target::None && pressed == released && IsEnabled(pressed))
					Activate(pressed);
				return 0;
			}
			case WM_KEYDOWN:
				if (wParam == VK_ESCAPE) {
					DestroyWindow(mWindow);
					return 0;
				}
				if (wParam == VK_RETURN && IsEnabled(Target::Primary)) {
					Activate(Target::Primary);
					return 0;
				}
				break;
			case WMEXTENSIONSTATE:
				mState = static_cast<ExtensionState>(wParam);
				Invalidate();
				return 0;
			case WM_DESTROY:
				PostQuitMessage(EXITOK);
				return 0;
			default:
				break;
			}
			return DefWindowProcW(mWindow, message, wParam, lParam);
		}

		ComPtr<IDWriteTextFormat> MakeFormat(
			const wchar_t* family,
			DWRITE_FONT_WEIGHT weight,
			float size,
			bool wrap = false
		) {
			ComPtr<IDWriteTextFormat> format;
			if (FAILED(mWrite->CreateTextFormat(
				family,
				nullptr,
				weight,
				DWRITE_FONT_STYLE_NORMAL,
				DWRITE_FONT_STRETCH_NORMAL,
				size,
				L"en-us",
				format.GetAddressOf())))
				return nullptr;

			if (wrap) {
				format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
				return format;
			}

			format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
			format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

			ComPtr<IDWriteInlineObject> ellipsis;
			if (SUCCEEDED(mWrite->CreateEllipsisTrimmingSign(format.Get(), ellipsis.GetAddressOf()))) {
				DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
				format->SetTrimming(&trimming, ellipsis.Get());
			}
			return format;
		}

		void BuildLayout() {
			float buttonTop = 400.0f;
			mPrimary = D2D1::RectF(MARGIN, buttonTop, MARGIN + 130.0f, buttonTop + 28.0f);
			mSecondary = D2D1::RectF(mPrimary.right + 8.0f, buttonTop, mPrimary.right + 8.0f + 150.0f, buttonTop + 28.0f);

			float closeTop = BARTOP + 12.0f;
			mClose = D2D1::RectF(WINDOWWIDTH - MARGIN - 86.0f, closeTop, WINDOWWIDTH - MARGIN, closeTop + 28.0f);
		}

		static bool Contains(const D2D1_RECT_F& rect, float x, float y) {
			return (
				x >= rect.left &&
				x <= rect.right &&
				y >= rect.top &&
				y <= rect.bottom
				);
		}

		Target HitTest(float x, float y) const {
			if (Contains(mPrimary, x, y))
				return Target::Primary;
			if (Contains(mSecondary, x, y))
				return Target::Secondary;
			if (Contains(mClose, x, y))
				return Target::Close;
			return Target::None;
		}

		bool IsEnabled(Target target) const {
			if (target == Target::Secondary || target == Target::Close)
				return true;
			if (target == Target::Primary) {
				return (
					mState == ExtensionState::NoCli ||
					mState == ExtensionState::NotInstalled ||
					mState == ExtensionState::Failed
					);
			}
			return false;
		}

		void Invalidate() {
			InvalidateRect(mWindow, nullptr, FALSE);
		}

		void Activate(Target target) {
			if (target == Target::Close) {
				DestroyWindow(mWindow);
				return;
			}

			if (target == Target::Secondary) {
				OpenUrl(mWindow, MARKETPLACEURL);
				return;
			}

			if (mState == ExtensionState::NoCli) {
				if (HasVsCodeProtocol() && OpenUrl(mWindow, VSCODEURL))
					return;
				OpenUrl(mWindow, MARKETPLACEURL);
				return;
			}

			mState = ExtensionState::Installing;
			Invalidate();
			std::thread(InstallExtension, mWindow).detach();
		}

		bool CreateDeviceResources() {
			if (mTarget)
				return true;

			RECT client;
			GetClientRect(mWindow, &client);
			D2D1_SIZE_U size = D2D1::SizeU(
				static_cast<UINT32>(client.right - client.left),
				static_cast<UINT32>(client.bottom - client.top)
			);

			if (FAILED(mFactory->CreateHwndRenderTarget(
				D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96.0f, 96.0f),
				D2D1::HwndRenderTargetProperties(mWindow, size),
				mTarget.GetAddressOf())))
				return false;
			mTarget->SetDpi(96.0f * mScale, 96.0f * mScale);

			if (FAILED(mTarget->CreateSolidColorBrush(D2D1::ColorF(FOREGROUND), mBrush.GetAddressOf()))) {
				DiscardDeviceResources();
				return false;
			}
			return true;
		}

		void DiscardDeviceResources() {
			mBrush.Reset();
			mTarget.Reset();
		}

		void FillBox(const D2D1_RECT_F& rect, UINT32 color) {
			mBrush->SetColor(D2D1::ColorF(color));
			mTarget->FillRectangle(rect, mBrush.Get());
		}

		void StrokeBox(const D2D1_RECT_F& rect, UINT32 color, float width) {
			float half = width * 0.5f;
			D2D1_RECT_F inset = D2D1::RectF(rect.left + half, rect.top + half, rect.right - half, rect.bottom - half);
			mBrush->SetColor(D2D1::ColorF(color));
			mTarget->DrawRectangle(inset, mBrush.Get(), width);
		}

		void DrawSeparator(float y, float left, float right) {
			mBrush->SetColor(D2D1::ColorF(LINE));
			mTarget->DrawLine(D2D1::Point2F(left, y + 0.5f), D2D1::Point2F(right, y + 0.5f), mBrush.Get(), 1.0f);
		}

		void DrawLabel(
			const std::wstring& text,
			IDWriteTextFormat* format,
			const D2D1_RECT_F& rect,
			UINT32 color
		) {
			mBrush->SetColor(D2D1::ColorF(color));
			mTarget->DrawText(
				text.c_str(),
				static_cast<UINT32>(text.size()),
				format,
				rect,
				mBrush.Get(),
				D2D1_DRAW_TEXT_OPTIONS_CLIP
			);
		}

		void DrawButton(
			const D2D1_RECT_F& rect,
			const std::wstring& label,
			bool isDefault,
			Target target
		) {
			bool enabled = IsEnabled(target);
			bool hover = enabled && mHover == target;
			bool pressed = hover && mPressed == target;

			UINT32 fill = 0xE1E1E1;
			UINT32 border = 0xADADAD;
			UINT32 text = FOREGROUND;
			float borderWidth = 1.0f;

			if (!enabled) {
				fill = 0xCCCCCC;
				border = 0xBFBFBF;
				text = 0x838383;
			}
			else if (pressed) {
				fill = 0xCCE4F7;
				border = 0x005499;
			}
			else if (hover) {
				fill = 0xE5F1FB;
				border = 0x0078D7;
			}
			else if (isDefault) {
				border = 0x0078D7;
				borderWidth = 2.0f;
			}

			FillBox(rect, fill);
			StrokeBox(rect, border, borderWidth);
			DrawLabel(label, mButtonFormat.Get(), rect, text);
		}

		void DrawContent() {
			float left = MARGIN;
			float right = WINDOWWIDTH - MARGIN;

			DrawLabel(
				Widen(mInfo.languageName) + L" was installed successfully",
				mTitleFormat.Get(),
				D2D1::RectF(left, 18.0f, right, 46.0f),
				FOREGROUND
			);
			DrawLabel(
				L"Setup has finished installing " + Widen(mInfo.languageName) + L" on this computer.",
				mTextFormat.Get(),
				D2D1::RectF(left, 48.0f, right, 70.0f),
				MUTED
			);

			std::wstring commandLine = Widen(mInfo.cliName) + L" is on your PATH";
			UINT32 commandColor = GREEN;
			if (!mOnPath) {
				commandLine = L"Not on PATH yet, open a new terminal after installing";
				commandColor = MUTED;
			}

			struct Row {
				std::wstring label;
				std::wstring value;
				UINT32 color;
			};
			std::vector<Row> rows = {
				{ L"Version", Widen(mInfo.version), FOREGROUND },
				{ L"Platform", PlatformName(), FOREGROUND },
				{ L"Install location", mInfo.rootDir.wstring(), FOREGROUND },
				{ L"Command line", commandLine, commandColor },
				{ L"File type", Widen(mInfo.fileExtension), FOREGROUND }
			};

			float top = 88.0f;
			for (std::size_t i = 0; i < rows.size(); i++) {
				float rowTop = top + ROWHEIGHT * static_cast<float>(i);
				DrawLabel(rows[i].label, mTextFormat.Get(), D2D1::RectF(left, rowTop, left + 120.0f, rowTop + ROWHEIGHT), MUTED);
				DrawLabel(rows[i].value, mTextFormat.Get(), D2D1::RectF(left + 124.0f, rowTop, right, rowTop + ROWHEIGHT), rows[i].color);
			}

			DrawSeparator(214.0f, left, right);

			std::wstring cli = Widen(mInfo.cliName);
			std::wstring ext = Widen(mInfo.fileExtension);
			DrawLabel(L"Getting started", mBoldFormat.Get(), D2D1::RectF(left, 224.0f, right, 246.0f), FOREGROUND);
			DrawLabel(cli + L" build hello" + ext, mMonoFormat.Get(), D2D1::RectF(left + 12.0f, 248.0f, right, 270.0f), FOREGROUND);
			DrawLabel(cli + L" --help", mMonoFormat.Get(), D2D1::RectF(left + 12.0f, 270.0f, right, 292.0f), FOREGROUND);

			DrawSeparator(306.0f, left, right);

			DrawLabel(L"Visual Studio Code extension", mBoldFormat.Get(), D2D1::RectF(left, 316.0f, right, 338.0f), FOREGROUND);
			DrawLabel(
				L"The " + Widen(mInfo.languageName) + L" extension adds editor support for " + ext + L" files in Visual Studio Code.",
				mWrapFormat.Get(),
				D2D1::RectF(left, 340.0f, right, 376.0f),
				MUTED
			);

			std::wstring status;
			UINT32 statusColor = MUTED;
			std::wstring primaryLabel = L"Install extension";
			switch (mState) {
			case ExtensionState::Checking:
				status = L"Checking for Visual Studio Code...";
				break;
			case ExtensionState::NoCli:
				status = L"Visual Studio Code was not found. The button opens the extension page.";
				break;
			case ExtensionState::NotInstalled:
				status = L"Not installed.";
				statusColor = FOREGROUND;
				break;
			case ExtensionState::Installing:
				status = L"Installing...";
				statusColor = FOREGROUND;
				primaryLabel = L"Installing...";
				break;
			case ExtensionState::Installed:
				status = L"Installed. Reload Visual Studio Code if it is open.";
				statusColor = GREEN;
				primaryLabel = L"Installed";
				break;
			case ExtensionState::Failed:
				status = L"Installation failed. Try the Marketplace page instead.";
				statusColor = RED;
				break;
			}
			DrawLabel(status, mTextFormat.Get(), D2D1::RectF(left, 374.0f, right, 396.0f), statusColor);

			DrawButton(mPrimary, primaryLabel, true, Target::Primary);
			DrawButton(mSecondary, L"View on Marketplace", false, Target::Secondary);
		}

		void Render() {
			if (!CreateDeviceResources())
				return;

			mTarget->BeginDraw();
			mTarget->SetTransform(D2D1::Matrix3x2F::Identity());
			mTarget->Clear(D2D1::ColorF(BACKGROUND));

			DrawContent();

			FillBox(D2D1::RectF(0.0f, BARTOP, WINDOWWIDTH, WINDOWHEIGHT), BAR);
			DrawSeparator(BARTOP, 0.0f, WINDOWWIDTH);
			DrawButton(mClose, L"Close", false, Target::Close);

			if (mTarget->EndDraw() == static_cast<HRESULT>(D2DERR_RECREATE_TARGET)) {
				DiscardDeviceResources();
				Invalidate();
			}
		}
	};

	bool IsStandaloneLaunch() {
		DWORD processes[2];
		if (GetConsoleProcessList(processes, 2) > 1)
			return false;

		HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
		if (output != nullptr && output != INVALID_HANDLE_VALUE && GetFileType(output) != FILE_TYPE_CHAR)
			return false;
		return true;
	}

	int Show(const WelcomeInfo& info) {
		SetProcessDPIAware();
		CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

		int code = EXITSOFTWARE;
		{
			WelcomeWindow window(info);
			if (window.Create())
				code = window.Run();
		}

		CoUninitialize();
		return code;
	}
}
#endif // _WIN32