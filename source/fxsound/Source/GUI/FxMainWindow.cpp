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
#include "FxMainWindow.h"
#include "FxController.h"
#include <dwmapi.h>

#pragma comment(lib, "dwmapi.lib")

FxMainWindow::FxMainWindow() : DocumentWindow("FxSound", Colour(FXCOLOR(WindowBackground)).withAlpha(1.0f), DocumentWindow::allButtons, false)
{
	// On a screen too low for the window everything is drawn smaller
	auto& desktop = Desktop::getInstance();
	if (auto* display = desktop.getDisplays().getPrimaryDisplay())
	{
		auto needed = (float)(FxProView::HEIGHT + SPACE_FOR_TITLE_BAR);
		if (auto height = (float)display->userArea.getHeight(); height > 0.0f && height < needed)
		{
			desktop.setGlobalScaleFactor(height / needed);
		}
	}

	setUsingNativeTitleBar(true);
	setResizable(true, false);
	setResizeLimits(FxProView::WIDTH, 640, 10000, 10000);
	setContentNonOwned(&view_, true);
}

FxMainWindow::~FxMainWindow()
{
	clearContentComponent();
}

void FxMainWindow::show()
{
	if (!placed_)
	{
		placed_ = true;
		int x = 0;
		int y = 0;
		FxController::getInstance().getWindowPosition(x, y);
		centreWithSize(getWidth(), getHeight());
		auto& displays = Desktop::getInstance().getDisplays();
		// The title bar is above these bounds, at least 20 pixels of it must be on the screen
		if ((x != 0 || y != 0) && displays.getTotalBounds(true).contains(getBounds().withPosition(x, y).withTop(y - 20)))
		{
			setTopLeftPosition(x, y);
		}
		else if (auto* display = displays.getPrimaryDisplay())
		{
			setTopLeftPosition(getX(), jmax(getY(), display->userArea.getY() + SPACE_FOR_TITLE_BAR));
		}
	}

	if (!isOnDesktop())
	{
		addToDesktop();
		FxController::getInstance().setRenderingEngine(*this);

		BOOL dark = TRUE;
		auto window = (HWND)getWindowHandle();
		if (FAILED(DwmSetWindowAttribute(window, 20, &dark, sizeof(dark)))) // DWMWA_USE_IMMERSIVE_DARK_MODE
		{
			DwmSetWindowAttribute(window, 19, &dark, sizeof(dark)); // its number before Windows 10 2004
		}
	}
	setVisible(true); // after the title bar is dark
	if (maximised_state_.isNotEmpty())
	{
		restoreWindowStateFromString(maximised_state_);
		maximised_state_.clear();
	}
	toFront(true);

	if (auto window = (HWND)getWindowHandle())
	{
		if (IsIconic(window))
		{
			ShowWindow(window, SW_RESTORE);
		}
		SetForegroundWindow(window);
		SetWindowPos(window, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
	}
}

void FxMainWindow::hide()
{
	// Windows destroys the window of an open dialog together with this one, so the dialogs close first
	if (ModalComponentManager::getInstance()->cancelAllModalComponents())
	{
		MessageManager::callAsync([]() { FxController::getInstance().hideMainWindow(); });
		return;
	}

	maximised_state_ = isFullScreen() ? getWindowStateAsString() : String();
	removeFromDesktop();
	setVisible(false);
}

void FxMainWindow::update()
{
	view_.update();
}

void FxMainWindow::enablePowerButton(bool enable)
{
	view_.enablePowerButton(enable);
}

void FxMainWindow::setIcon(bool power, bool processing)
{
	HINSTANCE hInst = GetModuleHandle(NULL);
	HWND hWnd = (HWND)getWindowHandle();

	HICON curr_icon = (HICON)SendMessage(hWnd, WM_GETICON, ICON_SMALL, 0);
	HICON icon = NULL;

	if (power)
	{
		if (processing)
		{
			if (FxTheme::getThemeMode() == FxThemeMode::Dark)
				icon = LoadIcon(hInst, L"IDI_LOGO_RED");
			else
				icon = LoadIcon(hInst, L"IDI_LOGO_BLUE");
		}
		else
		{
			icon = LoadIcon(hInst, L"IDI_LOGO_WHITE");
		}
	}
	else
	{
		icon = LoadIcon(hInst, L"IDI_LOGO_GRAY");
	}

	if (icon != NULL)
	{
		SendMessage(hWnd, WM_SETICON, ICON_SMALL, (LPARAM)icon);
	}

	if (curr_icon != NULL)
	{
		DestroyIcon(curr_icon);
	}
}

void FxMainWindow::closeButtonPressed()
{
	FxController::getInstance().hideMainWindow();
}

void FxMainWindow::activeWindowStatusChanged()
{
	DocumentWindow::activeWindowStatusChanged();
	view_.enableTooltips(isActiveWindow());
}

void FxMainWindow::moved()
{
	DocumentWindow::moved();

	// Only while the whole window is on the desktop
	if (placed_ && isShowing() && !isFullScreen() && Desktop::getInstance().getDisplays().getTotalBounds(true).contains(getBounds()))
	{
		FxController::getInstance().saveWindowPosition(getX(), getY());
	}
}
