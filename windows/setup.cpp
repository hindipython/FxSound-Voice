// Installer of FxSound Voice: program, presets and the signed FxSound audio driver in one file. AGPL-3.0.
#include <windows.h>
#include <initguid.h>
#include <devguid.h>
#include <setupapi.h>
#include <newdev.h>
#include <cfgmgr32.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <string>
#include <vector>
#include <mmreg.h>
#ifndef __in
#define __in
#endif
#include <PolicyConfig.h> // audiopassthru/include
#ifdef __MINGW32__ // its DECLSPEC_UUID is empty
__CRT_UUID_DECL(IPolicyConfigVista, 0x568b9108, 0x44bf, 0x40b4, 0x90, 0x06, 0x86, 0xaf, 0xe5, 0xb5, 0xa6, 0x20)
__CRT_UUID_DECL(CPolicyConfigVistaClient, 0x294935ce, 0xf637, 0x4e7c, 0xa4, 0x1b, 0xab, 0x25, 0x54, 0x60, 0xb8, 0x62)
#endif
using std::wstring;
struct File { int id; const wchar_t *name; };
static const File files[] = {
	{100, L"Factsoft\\1.fac"},
	{101, L"Factsoft\\10.fac"},
	{102, L"Factsoft\\11.fac"},
	{103, L"Factsoft\\12.fac"},
	{104, L"Factsoft\\2.fac"},
	{105, L"Factsoft\\3.fac"},
	{106, L"Factsoft\\4.fac"},
	{107, L"Factsoft\\5.fac"},
	{108, L"Factsoft\\6.fac"},
	{109, L"Factsoft\\7.fac"},
	{110, L"Factsoft\\8.fac"},
	{111, L"Factsoft\\9.fac"},
	{112, L"Factsoft\\Movie Voice.fac"},
	{113, L"FxSound.exe"},
	{114, L"LICENSE.txt"},
	{115, L"readme.txt"},
	{116, L"Factsoft\\70's.fac"},
	{117, L"Factsoft\\80's.fac"},
	{118, L"Factsoft\\Alternative Rock.fac"},
	{119, L"Factsoft\\Bass (Quizal).fac"},
	{120, L"Factsoft\\Bass - ambience (Quizal).fac"},
	{121, L"Factsoft\\Classic Rock.fac"},
	{122, L"Factsoft\\Classical.fac"},
	{123, L"Factsoft\\Conotating Life (Quizal).fac"},
	{124, L"Factsoft\\Jazz.fac"},
	{125, L"Factsoft\\Metal.fac"},
	{126, L"Factsoft\\Modern Country.fac"},
	{127, L"Factsoft\\Modern Rock.fac"},
	{128, L"Factsoft\\Panserotaliya (Quizal).fac"},
	{129, L"Factsoft\\Pop.fac"},
	{130, L"Factsoft\\Quizal Star.fac"},
	{131, L"Factsoft\\R&B.fac"},
	{132, L"Factsoft\\Trap.fac"},
	{133, L"Factsoft\\Underworld Life (Quizal).fac"},
	{134, L"Factsoft\\Yoznogarda dy flybe - Life (Quizal).fac"},
};
static const File driverFiles[] = { {200, L"fxvad.inf"}, {201, L"fxvad.sys"}, {202, L"fxvadntamd64.cat"} };
#define BUILD L"Сборка 15"
static const wchar_t TITLE[] = L"FxSound Voice", HWID[] = L"Root\\FXVAD", DEVICE[] = L"FxSound Audio Enhancer";
static const wchar_t RUN_ONCE[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";
static const wchar_t RUN[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t UNINSTALL[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\FxSound-Voice";

static bool stopped = false; // no FxSound is running: this installer has closed it
static void giveSoundBack();
static int say(const wstring &t, UINT icon = MB_ICONWARNING) { if (stopped) giveSoundBack(); MessageBoxW(nullptr, t.c_str(), TITLE, icon | MB_SETFOREGROUND); return icon == MB_ICONWARNING; }
static wstring hex(DWORD v) { wchar_t s[16]; wsprintfW(s, L"0x%08X", v); return s; }

// An antivirus may hold a new file, and Windows a closed program, for a few seconds.
template <class F> static bool patiently(F f)
{
	for (int i = 0; !f(); i++) {
		DWORD e = GetLastError();
		if (i == 40 || (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION && e != ERROR_LOCK_VIOLATION && e != ERROR_USER_MAPPED_FILE)) return SetLastError(e), false;
		Sleep(250);
	}
	return true;
}
static bool remove(const wstring &path)
{
	return patiently([&] { return DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND; });
}
static bool replace(const wstring &path) // path.new becomes path in one step: the old file stays whole if this fails
{
	SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
	return patiently([&] { return MoveFileExW((path + L".new").c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH); });
}
template <size_t N> static bool extract(const File (&list)[N], const wstring &dir, const wchar_t *suffix = L"")
{
	for (auto &f : list) {
		HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(f.id), MAKEINTRESOURCEW(10));
		HANDLE h = r ? CreateFileW((dir + L"\\" + f.name + suffix).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr) : INVALID_HANDLE_VALUE;
		if (h == INVALID_HANDLE_VALUE) return false;
		DWORD size = SizeofResource(nullptr, r), done = 0;
		BOOL ok = WriteFile(h, LockResource(LoadResource(nullptr, r)), size, &done, nullptr);
		CloseHandle(h);
		if (!ok || done != size) return false;
	}
	return true;
}

// ---- driver ----
template <class F> static void eachDevice(F f)
{
	HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVCLASS_MEDIA, nullptr, nullptr, 0); // also devices that are no longer present
	if (set == INVALID_HANDLE_VALUE) return;
	SP_DEVINFO_DATA dev = { sizeof dev };
	for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &dev); i++) {
		wchar_t id[512] = {};
		if (SetupDiGetDeviceRegistryPropertyW(set, &dev, SPDRP_HARDWAREID, nullptr, (BYTE *)id, sizeof id - 2 * sizeof *id, nullptr) && !lstrcmpiW(id, HWID)) f(set, dev);
	}
	SetupDiDestroyDeviceInfoList(set);
}
enum State { Missing, Ready, Reboot };
static State driverState()
{
	State state = Missing;
	eachDevice([&](HDEVINFO, SP_DEVINFO_DATA &dev) {
		ULONG st = 0, problem = 0;
		if (CM_Get_DevNode_Status(&st, &problem, dev.DevInst, 0) != CR_SUCCESS) return;
		if ((st & (DN_WILL_BE_REMOVED | DN_NEED_RESTART)) || ((st & DN_HAS_PROBLEM) && (problem == CM_PROB_WILL_BE_REMOVED || problem == CM_PROB_NEED_RESTART))) state = Reboot;
		else if ((st & DN_STARTED) && state == Missing) state = Ready;
	});
	return state;
}
static DWORD removeDriver() // needs administrator rights
{
	DWORD err = 0;
	BOOL reboot = FALSE;
	eachDevice([&](HDEVINFO set, SP_DEVINFO_DATA &dev) {
		SP_DEVINSTALL_PARAMS_W result = {};
		result.cbSize = sizeof result;
		if (!SetupDiRemoveDevice(set, &dev)) err = GetLastError() ? GetLastError() : ERROR_GEN_FAILURE; // the same call as in the original FxSound installer
		else if (SetupDiGetDeviceInstallParamsW(set, &dev, &result) && (result.Flags & (DI_NEEDREBOOT | DI_NEEDRESTART))) reboot = TRUE;
	});
	return err ? err : reboot ? ERROR_SUCCESS_REBOOT_REQUIRED : 0;
}
static DWORD installDriver() // needs administrator rights
{
	DWORD err = removeDriver();
	if (err) return err;
	wchar_t win[MAX_PATH];
	GetWindowsDirectoryW(win, MAX_PATH);
	wstring dir = wstring(win) + L"\\Temp\\FxSound-Voice-Driver";
	CreateDirectoryW(dir.c_str(), nullptr);
	if (!extract(driverFiles, dir)) return ERROR_WRITE_FAULT;

	static const wchar_t ids[] = L"Root\\FXVAD\0"; // REG_MULTI_SZ: the literal adds the second zero
	SP_DEVINFO_DATA dev = { sizeof dev };
	BOOL reboot = FALSE;
	HDEVINFO set = SetupDiCreateDeviceInfoList(&GUID_DEVCLASS_MEDIA, nullptr);
	if (set == INVALID_HANDLE_VALUE) return GetLastError();
	if (!SetupDiCreateDeviceInfoW(set, L"MEDIA", &GUID_DEVCLASS_MEDIA, nullptr, nullptr, DICD_GENERATE_ID, &dev)
		|| !SetupDiSetDeviceRegistryPropertyW(set, &dev, SPDRP_HARDWAREID, (const BYTE *)ids, sizeof ids)
		|| !SetupDiCallClassInstaller(DIF_REGISTERDEVICE, set, &dev)) err = GetLastError();
	else if (!UpdateDriverForPlugAndPlayDevicesW(nullptr, HWID, (dir + L"\\fxvad.inf").c_str(), INSTALLFLAG_FORCE, &reboot)) {
		err = GetLastError();
		SetupDiRemoveDevice(set, &dev); // do not leave a device without a driver
	}
	SetupDiDestroyDeviceInfoList(set);
	for (auto &f : driverFiles) DeleteFileW((dir + L"\\" + f.name).c_str());
	RemoveDirectoryW(dir.c_str());
	if (!err) {
		wchar_t sys[MAX_PATH], cmd[] = L"powercfg.exe -REQUESTSOVERRIDE DRIVER \"FxSound Audio Enhancer\" SYSTEM";
		GetSystemDirectoryW(sys, MAX_PATH);
		STARTUPINFOW si = { sizeof si };
		PROCESS_INFORMATION pi;
		if (CreateProcessW((wstring(sys) + L"\\powercfg.exe").c_str(), cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
	}
	return err ? err : reboot ? ERROR_SUCCESS_REBOOT_REQUIRED : 0;
}
static bool isFxSound(IMMDevice *d)
{
	IPropertyStore *p = nullptr;
	PROPVARIANT v;
	PropVariantInit(&v);
	bool yes = SUCCEEDED(d->OpenPropertyStore(STGM_READ, &p)) && SUCCEEDED(p->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && wcsstr(v.pwszVal, DEVICE);
	PropVariantClear(&v);
	if (p) p->Release();
	return yes;
}
static wstring realDevice; // the default device before the driver was installed
// Without the program the FxSound device is silent. If it is the default one, another device becomes the default.
static void giveSoundBack()
{
	IMMDeviceEnumerator *e = nullptr;
	IMMDeviceCollection *all = nullptr;
	IPolicyConfigVista *policy = nullptr;
	if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void **)&e))) return;
	for (ERole role : { eConsole, eMultimedia, eCommunications }) {
		IMMDevice *d = nullptr;
		LPWSTR id = nullptr;
		if (FAILED(e->GetDefaultAudioEndpoint(eRender, role, &d))) continue;
		bool ours = isFxSound(d);
		if (!ours && role == eConsole && SUCCEEDED(d->GetId(&id))) { realDevice = id; CoTaskMemFree(id); }
		d->Release();
		if (!ours) continue;
		UINT n = 0;
		if (realDevice.empty() && SUCCEEDED(e->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &all))) {
			all->GetCount(&n);
			for (UINT i = 0; i < n && realDevice.empty(); i++) // shortcut: the first real device, read the program's own choice if this picks a wrong one
				if (SUCCEEDED(all->Item(i, &d))) {
					if (!isFxSound(d) && SUCCEEDED(d->GetId(&id))) { realDevice = id; CoTaskMemFree(id); }
					d->Release();
				}
			all->Release();
		}
		if (!realDevice.empty() && SUCCEEDED(CoCreateInstance(__uuidof(CPolicyConfigVistaClient), nullptr, CLSCTX_ALL, __uuidof(IPolicyConfigVista), (void **)&policy))) {
			policy->SetDefaultEndpoint(realDevice.c_str(), role);
			policy->Release();
		}
	}
	e->Release();
}
static bool deviceIsActive()
{
	bool found = false;
	IMMDeviceEnumerator *e = nullptr;
	IMMDeviceCollection *all = nullptr;
	UINT n = 0;
	if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void **)&e))) return false;
	if (SUCCEEDED(e->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &all))) {
		all->GetCount(&n);
		for (UINT i = 0; i < n; i++) {
			IMMDevice *d = nullptr;
			if (FAILED(all->Item(i, &d))) continue;
			if (isFxSound(d)) found = true;
			d->Release();
		}
		all->Release();
	}
	e->Release();
	return found;
}

// ---- helpers ----
static wstring self() { wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH); return p; }
static DWORD elevated(const wchar_t *arg) // runs this file again as administrator, returns its exit code
{
	wstring me = self();
	SHELLEXECUTEINFOW x = { sizeof x };
	x.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
	x.lpVerb = L"runas"; x.lpFile = me.c_str(); x.lpParameters = arg; x.nShow = SW_SHOWNORMAL;
	if (!ShellExecuteExW(&x) || !x.hProcess) return GetLastError() ? GetLastError() : ERROR_CANCELLED;
	DWORD code = 0;
	WaitForSingleObject(x.hProcess, INFINITE);
	GetExitCodeProcess(x.hProcess, &code);
	CloseHandle(x.hProcess);
	return code;
}
static BOOL CALLBACK quitWindow(HWND w, LPARAM pid)
{
	DWORD owner = 0, thread = GetWindowThreadProcessId(w, &owner);
	if (owner == (DWORD)pid) PostThreadMessageW(thread, WM_QUIT, 0, 0);
	return TRUE;
}
// A second FxSound.exe only passes its command line to the first one, so any running copy has to go.
// It is asked to quit first: then it gives the default sound device back.
static bool stopProgram()
{
	bool ok = true;
	DWORD mine = 0, session = 0;
	ProcessIdToSessionId(GetCurrentProcessId(), &mine);
	HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	PROCESSENTRY32W e = { sizeof e };
	for (BOOL more = Process32FirstW(snap, &e); more; more = Process32NextW(snap, &e)) {
		if (lstrcmpiW(e.szExeFile, L"FxSound.exe") || e.th32ProcessID == GetCurrentProcessId() || !ProcessIdToSessionId(e.th32ProcessID, &session) || session != mine) continue;
		HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, e.th32ProcessID);
		if (!p) { if (GetLastError() == ERROR_ACCESS_DENIED) ok = false; continue; } // any other error: it has just closed itself
		EnumWindows(quitWindow, e.th32ProcessID);
		if (WaitForSingleObject(p, 10000) != WAIT_OBJECT_0) { TerminateProcess(p, 0); WaitForSingleObject(p, 3000); }
		CloseHandle(p);
	}
	CloseHandle(snap);
	if (ok) { stopped = true; giveSoundBack(); }
	return ok;
}
static wstring folder(int csidl) { wchar_t p[MAX_PATH] = {}; SHGetFolderPathW(nullptr, csidl, nullptr, 0, p); return p; }
static void setText(const wchar_t *key, const wchar_t *name, const wstring &value)
{
	RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_SZ, value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t)));
}
static int askReboot(const wstring &setup)
{
	setText(RUN_ONCE, L"FxSoundVoice", L"\"" + setup + L"\" /resume");
	return say(L"Нужно перезагрузить компьютер: Windows ещё не закончила со старым звуковым драйвером.\n\nПерезагрузите. После входа установка продолжится сама.", MB_ICONINFORMATION);
}
static int uninstall(const wstring &dir, const wstring &setup, const wstring &link)
{
	if (!stopProgram()) return say(L"FxSound запущен с правами администратора. Закройте его через значок возле часов и повторите удаление.");
	wchar_t own[8], run[2 * MAX_PATH], sys[MAX_PATH] = {};
	DWORD size = sizeof own;
	DWORD err = RegGetValueW(HKEY_CURRENT_USER, UNINSTALL, L"OwnDriver", RRF_RT_REG_SZ, nullptr, own, &size) ? 0 : elevated(L"/remove");
	if (err && err != ERROR_SUCCESS_REBOOT_REQUIRED) return say(L"Драйвер не удалён, код " + hex(err) + L". Программа оставлена на месте.");
	bool gone = true;
	for (auto &f : files) gone = remove(dir + L"\\" + f.name) && remove(dir + L"\\" + f.name + L".new") && gone;
	if (!gone) return say(L"Файлы программы заняты, возможно, антивирусом. Повторите удаление через минуту.\n" + dir);
	remove(setup + L".new");
	RemoveDirectoryW((dir + L"\\Factsoft").c_str());
	DeleteFileW(link.c_str());
	RegDeleteTreeW(HKEY_CURRENT_USER, UNINSTALL);
	RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_ONCE, L"FxSoundVoice");
	size = sizeof run;
	if (!RegGetValueW(HKEY_CURRENT_USER, RUN, L"FxSound", RRF_RT_REG_SZ, nullptr, run, &size) && !_wcsnicmp(run + (*run == L'"'), (dir + L"\\FxSound.exe").c_str(), dir.size() + 12))
		RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, L"FxSound");
	int code = say(err ? L"FxSound Voice удалён. Перезагрузите компьютер, чтобы Windows убрала драйвер." : L"FxSound Voice удалён.", MB_ICONINFORMATION);
	GetSystemDirectoryW(sys, MAX_PATH);
	wstring cmd = L"cmd.exe /d /c ping -n 3 127.0.0.1 >nul & del /q \"" + dir + L"\\Setup.exe\" & rd \"" + dir + L"\"";
	STARTUPINFOW si = { sizeof si };
	PROCESS_INFORMATION pi;
	if (CreateProcessW((wstring(sys) + L"\\cmd.exe").c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, sys, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
	return code;
}
static int start(const wstring &dir, const wstring &exe, bool first)
{
	// Name the broken system DLL instead of leaving the user with a bare code.
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX); // inherited: our message replaces the system one
	static const wchar_t *const dlls[] = { L"advapi32", L"comctl32", L"gdi32", L"imm32", L"oleaut32", L"shcore", L"shlwapi", L"winmm", L"wtsapi32",
		L"dwrite", L"d2d1", L"d3d11", L"dxgi", L"dcomp", L"dwmapi", L"dbghelp", L"opengl32", L"mmdevapi", L"audioses" };
	wstring bad, cmd = L"\"" + exe + (first ? L"\" --preset=\"Movie Voice\"" : L"\""); // an update keeps the preset of the user
	for (auto d : dlls)
		if (!LoadLibraryExW((wstring(d) + L".dll").c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) bad += wstring(d) + L".dll (" + std::to_wstring(GetLastError()) + L")\n";
	STARTUPINFOW si = { sizeof si };
	PROCESS_INFORMATION pi;
	DWORD code = 0;
	if (!patiently([&] { return CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi); })) code = GetLastError();
	else {
		if (WaitForSingleObject(pi.hProcess, 10000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
	}
	return code ? say(L"FxSound не запустился. Сфотографируйте это окно.\n\n" BUILD L", код " + hex(code) + L"\n\nНеисправные системные файлы:\n" + (bad.empty() ? L"не найдены" : bad)) : 0;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int)
{
	if (wcsstr(args, L"/driver")) return installDriver();
	if (wcsstr(args, L"/remove")) return removeDriver();
	CoInitialize(nullptr);
	wstring base = folder(CSIDL_LOCAL_APPDATA);
	if (base.empty()) return say(L"Не найдена папка пользователя.");
	const wstring dir = base + L"\\FxSound-Voice", exe = dir + L"\\FxSound.exe", setup = dir + L"\\Setup.exe",
		link = folder(CSIDL_DESKTOPDIRECTORY) + L"\\FxSound Voice.lnk";
	if (WaitForSingleObject(CreateMutexW(nullptr, FALSE, L"Local\\FxSound-Voice-Setup"), 15000) == WAIT_TIMEOUT) return say(L"Установка уже идёт. Закончите её в другом окне."); // a second double click
	if (wcsstr(args, L"/uninstall")) return uninstall(dir, setup, link);

	// Everything that can fail for lack of space comes before the running program is closed.
	CreateDirectoryW(dir.c_str(), nullptr);
	CreateDirectoryW((dir + L"\\Factsoft").c_str(), nullptr);
	const bool copy = lstrcmpiW(self().c_str(), setup.c_str());
	if (!extract(files, dir, L".new") || (copy && !CopyFileW(self().c_str(), (setup + L".new").c_str(), FALSE))) {
		wstring code = hex(GetLastError());
		for (auto &f : files) DeleteFileW((dir + L"\\" + f.name + L".new").c_str());
		DeleteFileW((setup + L".new").c_str());
		return say(L"Не удалось записать файлы в\n" + dir + L"\nПроверьте свободное место на диске. Код " + code);
	}
	if (!stopProgram()) return say(L"FxSound уже запущен с правами администратора. Закройте его через значок возле часов и запустите этот файл ещё раз.");
	RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_ONCE, L"FxSoundVoice");
	bool replaced = !copy || replace(setup);
	for (auto &f : files) replaced = replaced && replace(dir + L"\\" + f.name);
	if (!replaced) {
		say(L"Файлы программы заняты, возможно, антивирусом. Запустите установку ещё раз через минуту.\n" + dir + L"\nКод " + hex(GetLastError()));
		if (deviceIsActive()) start(dir, exe, false); // the old program goes on working
		return 1;
	}
	const bool first = RegGetValueW(HKEY_CURRENT_USER, UNINSTALL, L"Started", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) && GetFileAttributesW(link.c_str()) == INVALID_FILE_ATTRIBUTES; // builds before 9 left only the link
	setText(UNINSTALL, L"DisplayName", TITLE);
	setText(UNINSTALL, L"DisplayIcon", exe);
	setText(UNINSTALL, L"UninstallString", L"\"" + setup + L"\" /uninstall");

	State state = driverState();
	if (state == Reboot && !wcsstr(args, L"/resume")) return askReboot(setup);
	if (state != Ready) {
		DWORD err = elevated(L"/driver");
		if (!err || err == ERROR_SUCCESS_REBOOT_REQUIRED) setText(UNINSTALL, L"OwnDriver", L"1");
		if (err == ERROR_SUCCESS_REBOOT_REQUIRED) return askReboot(setup);
		if (err == ERROR_CANCELLED) return say(L"Без разрешения администратора звуковой драйвер не поставить. Запустите файл ещё раз и нажмите «Да».");
		if (err) return say(L"Драйвер не установился. Сфотографируйте это окно.\n\n" BUILD L", код драйвера " + hex(err));
	}
	for (int i = 0; i < 40 && !deviceIsActive(); i++) Sleep(500); // Windows needs a few seconds to show a new device
	if (!deviceIsActive()) return say(L"Драйвер установлен, но Windows не показывает устройство «FxSound».\n\nПерезагрузите компьютер и запустите файл ещё раз. Если не поможет: Параметры, Звук, Управление звуковыми устройствами, включите FxSound.");

	giveSoundBack(); // Windows may have made the new device the default one: the program must find the real one there
	if (start(dir, exe, first)) return 1;
	setText(UNINSTALL, L"Started", L"1");
	IShellLinkW *l = nullptr;
	if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void **)&l))) {
		l->SetPath(exe.c_str());
		l->SetWorkingDirectory(dir.c_str());
		IPersistFile *pf = nullptr;
		if (SUCCEEDED(l->QueryInterface(IID_IPersistFile, (void **)&pf))) { pf->Save(link.c_str(), TRUE); pf->Release(); }
		l->Release();
	}
	return 0;
}
