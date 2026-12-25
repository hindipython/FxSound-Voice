/*
FxSound
Copyright (C) 2025  FxSound LLC

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU Affero General Public License for more details.

You should have received a copy of the GNU Affero General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include <JuceHeader.h>
#include "FxSystemTrayView.h"
#include "../Utils/SysInfo/SysInfo.h"


FxSystemTrayView::FxSystemTrayView()
{
    FxModel::getModel().addListener(this);

    custom_notification_ = true;

    // On a monitor, this empty window would keep JUCE's vertical sync thread awake all the time
    setTopLeftPosition(0, -32000);
    addToDesktop(0);

    FxController::getInstance().setRenderingEngine(*this);

    HWND hWnd = (HWND)getWindowHandle();

    SetWindowLongPtr(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    componentWndProc_ = (WNDPROC)GetWindowLongPtr(hWnd, GWLP_WNDPROC);
    SetWindowLongPtr(hWnd, GWLP_WNDPROC, (LONG_PTR)wndProc);

    taskbar_created_message_ = RegisterWindowMessage(TEXT("TaskbarCreated"));

    addIcon();

    setAccessible(false);
}

FxSystemTrayView::~FxSystemTrayView()
{
    FxModel::getModel().removeListener(this);

    HWND hWnd = (HWND)getWindowHandle();

    SetWindowLongPtr(hWnd, GWLP_WNDPROC, (LONG_PTR)componentWndProc_);
    SetWindowLongPtr(hWnd, GWLP_USERDATA, NULL);

    NOTIFYICONDATA nid = getIconData(hWnd);
    Shell_NotifyIcon(NIM_DELETE, &nid);

    removeFromDesktop();
}

void FxSystemTrayView::modelChanged(FxModel::Event model_event)
{
    if (!FxController::getInstance().isNotificationsHidden() && model_event == FxModel::Event::Notification)
    {
        showNotification();
    }
}

void FxSystemTrayView::setStatus(bool power, bool processing)
{
    HINSTANCE hInst = GetModuleHandle(NULL);

    String param = power ? TRANS(L"on") : TRANS(L"off");

    wchar_t tool_tip[1024];
    swprintf_s(tool_tip, String(TRANS("FxSound is %s.")).toWideCharPointer(), param.toWideCharPointer());
	wcscat_s(tool_tip, 1024, L"\n\n");
    wcscat_s(tool_tip, 1024, String(TRANS("Output: ")).toWideCharPointer());
    auto& model = FxModel::getModel();
	String output_device_name = model.getSelectedOutput().deviceFriendlyName.c_str();
	wcscat_s(tool_tip, 1024, output_device_name.toWideCharPointer());

    NOTIFYICONDATA nid = getIconData((HWND)getWindowHandle());

    nid.uFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    if (power)
    {
        if (processing)
        {
            if (FxTheme::getThemeMode() == FxThemeMode::Dark)
            {
                nid.hIcon = LoadIcon(hInst, L"IDI_LOGO_RED");
            }
            else
            {
                nid.hIcon = LoadIcon(hInst, L"IDI_LOGO_BLUE");
            }
        }
        else
        {
            nid.hIcon = LoadIcon(hInst, L"IDI_LOGO_WHITE");
        }
    }
    else
    {
        nid.hIcon = LoadIcon(hInst, L"IDI_LOGO_GRAY");
    }

    if (nid.hIcon == NULL)
    {
        return;
    }

    lstrcpyn(nid.szTip, tool_tip, (int)std::size(nid.szTip));

    if (!Shell_NotifyIcon(NIM_MODIFY, &nid))
    {
        addIcon(); // the taskbar was not ready before
        Shell_NotifyIcon(NIM_MODIFY, &nid);
    }
}

Point<int> FxSystemTrayView::getSystemTrayWindowPosition(int width, int height)
{
    Point<int> pos = { 0, 0 };

    NOTIFYICONIDENTIFIER icon_id = {};
    RECT rect;

    HWND hWnd = (HWND)getWindowHandle();

    icon_id.cbSize = sizeof(NOTIFYICONIDENTIFIER);
    icon_id.hWnd = hWnd;
    icon_id.uID = ICON_ID;

    if (FAILED(Shell_NotifyIconGetRect(&icon_id, &rect)))
    {
        return pos;
    }

    auto display = Desktop::getInstance().getDisplays().getPrimaryDisplay();
    if (display != nullptr)
    {
        juce::Rectangle<int> prect{ rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top };
        auto lrect = Desktop::getInstance().getDisplays().physicalToLogical(prect);

        auto area = display->userArea;

        if (lrect.getX() < area.getCentreX())
        {
            pos.x = area.getX() + 10;
        }
        else
        {
            pos.x = area.getRight() - width - 10;
        }


        if (lrect.getY() < area.getCentreY())
        {
            pos.y = area.getY() + 10;
        }
        else
        {
            pos.y = area.getBottom() - height - 10;
        }
    }

    return pos;
}

// Not by a GUID: Windows ties it to the path of the program that used it first, here the official FxSound,
// and refuses the icon to a program at another path.
NOTIFYICONDATA FxSystemTrayView::getIconData(HWND hWnd)
{
    NOTIFYICONDATA nid = { sizeof(nid) };
    nid.hWnd = hWnd;
    nid.uID = ICON_ID;
    return nid;
}

void FxSystemTrayView::addIcon()
{
    NOTIFYICONDATA nid = getIconData((HWND)getWindowHandle());

    HINSTANCE hInst = GetModuleHandle(NULL);

    if (FxModel::getModel().getPowerState())
    {
        if (FxController::getInstance().isAudioProcessing())
        {
            if (FxTheme::getThemeMode() == FxThemeMode::Dark)
            {
                nid.hIcon = LoadIcon(hInst, L"IDI_LOGO_RED");
            }
            else
            {
                nid.hIcon = LoadIcon(hInst, L"IDI_LOGO_BLUE");
            }
        }
        else
        {
            nid.hIcon = LoadIcon(hInst, L"IDI_LOGO_WHITE");
        }
    }
    else
    {
        nid.hIcon = LoadIcon(hInst, L"IDI_LOGO_GRAY");
    }

    nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_SHOWTIP;
    nid.uCallbackMessage = WMAPP_FXTRAYICON;
    lstrcpy(nid.szTip, L"FxSound");
    auto added = Shell_NotifyIcon(NIM_ADD, &nid);
    FxController::getInstance().logMessage(added ? String("tray icon: added") : "tray icon: failed, error " + String((int)GetLastError()));

    // NOTIFYICON_VERSION_4 is prefered
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIcon(NIM_SETVERSION, &nid);

    setVisible(true);
}

// The menu of the Linux version and "Settings": start with Windows, hotkeys, notifications
void FxSystemTrayView::showContextMenu()
{
    auto& model = FxModel::getModel();

    PopupMenu preset_menu;
    for (auto i = 0; i < model.getPresetCount(); i++)
    {
        preset_menu.addItem(model.getPreset(i).label(), true, i == model.getSelectedPreset(), [i]() { FxController::getInstance().setPreset(i); });
    }

    PopupMenu context_menu;
    context_menu.addItem(FxLanguage::text("tray.show"), []() { FxController::getInstance().showMainWindow(); });
    context_menu.addItem(FxLanguage::text("tray.onoff"), !SysInfo::isRemoteSession(), model.getPowerState(),
        []() { FxController::getInstance().setPowerState(!FxModel::getModel().getPowerState()); });
    context_menu.addSubMenu(FxLanguage::text("tray.presets"), preset_menu);
    context_menu.addItem(TRANS("Settings"), []() {
        auto* settings_dialog = new FxSettingsDialog();
        settings_dialog->enterModalState(true, ModalCallbackFunction::create([](int)
            {
                FxController::getInstance().refreshOutputList();
            }), true);
    });
    context_menu.addSeparator();
    context_menu.addItem(FxLanguage::text("tray.quit"), []() { FxController::getInstance().exit(); });

    HWND hWnd = (HWND)getWindowHandle();

    SetFocus(hWnd);
    SetForegroundWindow(hWnd);

    context_menu.showMenuAsync(PopupMenu::Options()
        .withTargetComponent(this)
        .withMousePosition()
        .withDeletionCheck(*this));
}

void FxSystemTrayView::showNotification()
{
    String message;
    std::pair<String, String> link;
    FxModel::getModel().popMessage(message, link);

    if (message.isNotEmpty())
    {
        if (custom_notification_ || link.first.isNotEmpty())
        {
            QUERY_USER_NOTIFICATION_STATE quns;
            if (FAILED(SHQueryUserNotificationState(&quns)) || quns != QUNS_ACCEPTS_NOTIFICATIONS)
            {
                return;
            }

            notification_.setMessage(message, link);
            Point<int> pos = getSystemTrayWindowPosition(notification_.getWidth(), notification_.getHeight());
            notification_.setBounds(pos.x, pos.y, notification_.getWidth(), notification_.getHeight());
            notification_.showMessage();
        }
        else
        {
            NOTIFYICONDATA nid = getIconData((HWND)getWindowHandle());

            nid.uFlags = NIF_INFO | NIF_REALTIME;
            nid.dwInfoFlags = NIIF_NOSOUND | NIIF_RESPECT_QUIET_TIME;

            String title = L"FxSound";
            title.copyToUTF16(nid.szInfoTitle, sizeof(nid.szInfoTitle) - 1);
            message.copyToUTF16(nid.szInfo, sizeof(nid.szInfo) - 1);

            Shell_NotifyIcon(NIM_MODIFY, &nid);
        }
    }
}

LRESULT CALLBACK FxSystemTrayView::wndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto tray_view = reinterpret_cast<FxSystemTrayView*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));

    if (message == tray_view->taskbar_created_message_)
    {
        tray_view->addIcon();
    }
    else if (message == WMAPP_FXTRAYICON)
    {
        switch (LOWORD(lParam))
        {
        case NIN_SELECT:
            if (FxController::getInstance().isMainWindowVisible())
            {
                FxController::getInstance().hideMainWindow();
            }
            else
            {
                FxController::getInstance().showMainWindow();
            }
            break;

        case NIN_BALLOONTIMEOUT:
        case NIN_BALLOONUSERCLICK:
        {
            NOTIFYICONDATA nid = getIconData(hwnd);
            nid.uFlags = NIF_SHOWTIP;
            Shell_NotifyIcon(NIM_MODIFY, &nid);
        }
        break;

        case WM_CONTEXTMENU:
            tray_view->showContextMenu();
            break;
        }
    }
    else
    {
        return CallWindowProc(tray_view->componentWndProc_, hwnd, message, wParam, lParam);
    }

    return 0;
}