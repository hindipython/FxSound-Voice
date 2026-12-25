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

#pragma once

#include <JuceHeader.h>
#include "FxProView.h"

// A usual window with the title bar of Windows, as the Linux version has the one of its desktop
class FxMainWindow : public DocumentWindow
{
public:
	FxMainWindow();
	~FxMainWindow() override;

	void show();
	void hide();
	void update();
	void setIcon(bool power, bool processing);
	void enablePowerButton(bool enable);

private:
	static constexpr int SPACE_FOR_TITLE_BAR = 40;

	void closeButtonPressed() override;
	void activeWindowStatusChanged() override;
	void moved() override;

	FxProView view_;
	bool placed_ = false;
	String maximised_state_; // empty when the hidden window was not maximised

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FxMainWindow)
};
