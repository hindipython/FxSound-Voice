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
#include "FxComboBox.h"
#include "FxModel.h"

// The switch of the Linux window (Gtk.Switch)
class FxSwitch : public ToggleButton
{
	void paintButton(Graphics& g, bool, bool) override;
};

class FxTrashButton : public Button
{
public:
	FxTrashButton() : Button("delete") {}

private:
	void paintButton(Graphics& g, bool highlighted, bool down) override;
};

// A slider with its value beside it, or above it when vertical (Gtk.Scale)
class FxScale : public Component
{
public:
	FxScale(bool vertical, double low, double high, bool level); // level: dB with a mark at 0

	void setValue(double value);
	void setText(const String& title, const String& tooltip);

	std::function<void(float)> onChange;

private:
	// The mouse works as in GTK
	class ScaleSlider : public Slider
	{
		double snapValue(double value, DragMode drag_mode) override;
		void mouseWheelMove(const MouseEvent& event, const MouseWheelDetails& wheel) override;

		double wheel_rest_ = 0.0;
	};

	void resized() override;
	void showValue();
	static String format(double value);

	ScaleSlider slider_;
	Label value_;
	bool vertical_;
	String widest_;
};

// The window of the Linux version (linux/app/fxsound/gui.py): the same rows, sliders, order, colours and texts
class FxProView : public Component, private FxModel::Listener
{
public:
	static constexpr int WIDTH = 860;
	static constexpr int HEIGHT = 680;

	FxProView();
	~FxProView() override;

	void update();
	void enablePowerButton(bool enable);
	void enableTooltips(bool enable);

private:
	static constexpr int PRESET_CHANGED_ID = 1000; // the first row "NAME *"
	static constexpr int OUTPUT_AUTO_ID = 1000;

	void resized() override;
	void paint(Graphics& g) override;
	void lookAndFeelChanged() override;
	void modelChanged(FxModel::Event model_event) override;

	void setTexts();
	void updateBands();
	void updatePresets();
	void updateOutputs();
	void updateStatus();
	void savePreset();
	void deletePreset();

	FxSwitch power_;
	Label power_label_;
	Label preset_label_;
	FxComboBox preset_box_;
	TextButton save_;
	FxTrashButton delete_;
	FxComboBox language_box_;
	Label output_label_;
	FxComboBox output_box_;
	std::vector<std::unique_ptr<FxScale>> effects_;
	std::vector<std::unique_ptr<Label>> effect_labels_;
	std::vector<std::unique_ptr<FxScale>> bands_;
	std::vector<std::unique_ptr<Label>> band_labels_;
	Label status_;
	Label default_label_;
	FxSwitch default_;
	TextButton reset_;
	juce::Rectangle<int> frame_;
	std::unique_ptr<TooltipWindow> tooltips_;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FxProView)
};
