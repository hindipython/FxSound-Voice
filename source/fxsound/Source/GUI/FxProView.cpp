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
#include "FxProView.h"
#include "FxController.h"
#include "FxLanguage.h"
#include "FxTheme.h"

static constexpr int MARGIN = 14;
static constexpr int ROW_HEIGHT = 36;
static constexpr int ROW_GAP = 10;
static constexpr int GRID_GAP = 2;
static constexpr int SWITCH_WIDTH = 48;
static constexpr int TEXT_HEIGHT = 18;

struct EffectRow
{
	FxEffects::EffectType type;
	const char* key;
	bool level; // dB
};

// Rows of the window from top to bottom. The first MIXER_ROWS stand in the frame
static const EffectRow EFFECT_ROWS[] = {
	{ FxEffects::Voice, "voice", false }, { FxEffects::Front, "front", true }, { FxEffects::Back, "back", true },
	{ FxEffects::Fidelity, "fidelity", false }, { FxEffects::Ambience, "ambience", false }, { FxEffects::Surround, "surround", false },
	{ FxEffects::DynamicBoost, "dynboost", false }, { FxEffects::Bass, "bass", false } };
static constexpr int MIXER_ROWS = 3;

static FxTheme& theme()
{
	return dynamic_cast<FxTheme&>(LookAndFeel::getDefaultLookAndFeel());
}

static int textWidth(const String& text)
{
	auto font = theme().getWindowFont();
#if JUCE_MAJOR_VERSION >= 8
	return roundToInt(std::ceil(GlyphArrangement::getStringWidth(font, text))) + 1;
#else
	return font.getStringWidth(text) + 1;
#endif
}

static String tr(const String& key)
{
	return FxLanguage::text(key);
}

// 62.5, 115, 1.2k: as "%g" of round(hz / 1000, 1) in Python
static String frequencyText(float hz, bool kilo)
{
	auto value = std::nearbyint((kilo ? hz / 1000.0 : hz) * 10.0) / 10.0;
	return String::formatted("%g", value);
}

static String bandHint(float hz)
{
	static const float BOUNDS[] = { 90, 250, 600, 1500, 3500, 7000 };
	auto zone = String((int)std::count_if(std::begin(BOUNDS), std::end(BOUNDS), [hz](float top) { return hz >= top; }));
	auto kilo = hz >= 1000;
	return frequencyText(hz, kilo) + " " + tr(kilo ? "unit.khz" : "unit.hz") + String::charToString(0x20) + String::charToString(0x2014) + String::charToString(0x20)
		+ tr("eq" + zone + ".what") + "\n" + tr("eq" + zone + ".move");
}

//==============================================================================
void FxSwitch::paintButton(Graphics& g, bool, bool)
{
	auto on = getToggleState();
	auto area = getLocalBounds().toFloat().withSizeKeepingCentre(48.0f, 24.0f);
	auto opacity = isEnabled() ? 1.0f : 0.5f;

	g.setColour(Colour(on ? FXCOLOR(SliderTrack) : FXCOLOR(Outline)).withAlpha(opacity));
	g.fillRoundedRectangle(area, 12.0f);
	g.setColour(Colour(on ? 0x394253 : 0xc1c3c7).withAlpha(opacity));
	g.fillEllipse(juce::Rectangle<float>(18.0f, 18.0f).withCentre({ on ? area.getRight() - 12.0f : area.getX() + 12.0f, area.getCentreY() }));
}

void FxTrashButton::paintButton(Graphics& g, bool highlighted, bool down)
{
	getLookAndFeel().drawButtonBackground(g, *this, Colour(FXCOLOR(TextButtonBackground)).withAlpha(1.0f), highlighted, down);

	auto centre = getLocalBounds().toFloat().getCentre();
	g.setColour(Colour(FXCOLOR(DefaultText)).withAlpha(isEnabled() ? 1.0f : 0.5f));
	g.fillRect(centre.x - 2.5f, centre.y - 7.0f, 5.0f, 1.0f);
	g.fillRect(centre.x - 6.5f, centre.y - 6.0f, 13.0f, 2.0f);
	g.fillRoundedRectangle(centre.x - 5.5f, centre.y - 3.0f, 11.0f, 10.0f, 1.0f);
}

//==============================================================================
double FxScale::ScaleSlider::snapValue(double value, DragMode)
{
	// 6 pixels around the mark
	return getProperties().contains("mark") && std::abs(getPositionOfValue(value) - getPositionOfValue(0.0)) < 6.0f ? 0.0 : value;
}

void FxScale::ScaleSlider::mouseWheelMove(const MouseEvent& event, const MouseWheelDetails& wheel)
{
	if (!isEnabled() || event.mods.isAnyMouseButtonDown())
	{
		return;
	}

	// JUCE makes 0.5 / 256 of the Windows value, WHEEL_DELTA is one notch.
	// A touchpad sends small parts of it: what is less than a step waits for the next one
	wheel_rest_ += wheel.deltaY * 512.0 / WHEEL_DELTA * (getProperties().contains("mark") ? 5.0 : 1.0);
	auto change = std::round(wheel_rest_ / getInterval()) * getInterval();
	wheel_rest_ -= change;
	setValue(getValue() + change, NotificationType::sendNotificationSync);
}

FxScale::FxScale(bool vertical, double low, double high, bool level) : vertical_(vertical), widest_(format(low < 0 ? low : high))
{
	slider_.setSliderStyle(vertical ? Slider::LinearVertical : Slider::LinearHorizontal);
	slider_.setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
	slider_.setRange(low, high, 0.1);
	if (level)
	{
		slider_.getProperties().set("mark", true);
	}
	slider_.setWantsKeyboardFocus(true);
	slider_.setMouseCursor(MouseCursor::PointingHandCursor);
	slider_.onValueChange = [this]() {
		showValue();
		if (onChange)
		{
			onChange(static_cast<float>(slider_.getValue()));
		}
	};
	addAndMakeVisible(slider_);

	value_.setBorderSize(BorderSize<int>(0));
	value_.setMinimumHorizontalScale(1.0f);
	value_.setJustificationType(vertical ? Justification::centred : Justification::centredLeft);
	value_.setColour(Label::textColourId, Colour(FXCOLOR(HintText)).withAlpha(1.0f));
	addAndMakeVisible(value_);
	showValue();
}

void FxScale::setValue(double value)
{
	slider_.setValue(value, NotificationType::dontSendNotification);
	showValue();
}

void FxScale::setText(const String& title, const String& tooltip)
{
	slider_.setTitle(title);
	slider_.setTooltip(tooltip);
	value_.setTooltip(tooltip);
	value_.setFont(theme().getWindowFont());
}

void FxScale::showValue()
{
	value_.setText(format(slider_.getValue()), NotificationType::dontSendNotification);
}

String FxScale::format(double value)
{
	static const String POINT = []() {
		wchar_t point[8] = {};
		return GetLocaleInfoW(LOCALE_USER_DEFAULT, LOCALE_SDECIMAL, point, 8) > 0 ? String(point) : String(".");
	}();

	return String(std::abs(value) < 0.05 ? 0.0 : value, 1).replace(".", POINT);
}

void FxScale::resized()
{
	auto area = getLocalBounds();
	value_.setBounds(vertical_ ? area.removeFromTop(TEXT_HEIGHT) : area.removeFromRight(textWidth(widest_)));
	slider_.setBounds(area);
}

//==============================================================================
FxProView::FxProView()
{
	auto& controller = FxController::getInstance();

	for (auto* label : { &power_label_, &preset_label_, &output_label_, &status_, &default_label_ })
	{
		label->setBorderSize(BorderSize<int>(0));
		label->setMinimumHorizontalScale(1.0f);
		addAndMakeVisible(label);
	}
	for (auto* control : std::initializer_list<Component*>{ &power_, &preset_box_, &save_, &delete_, &language_box_, &output_box_, &default_, &reset_ })
	{
		control->setMouseCursor(MouseCursor::PointingHandCursor);
		addAndMakeVisible(control);
	}

	for (auto& row : EFFECT_ROWS)
	{
		effects_.push_back(std::make_unique<FxScale>(false, row.level ? -24.0 : 0.0, row.level ? 12.0 : 10.0, row.level));
		effects_.back()->onChange = [type = row.type](float value) { FxController::getInstance().setEffectValue(type, value); };
		addAndMakeVisible(*effects_.back());

		effect_labels_.push_back(std::make_unique<Label>());
		effect_labels_.back()->setBorderSize(BorderSize<int>(0));
		effect_labels_.back()->setMinimumHorizontalScale(1.0f);
		addAndMakeVisible(*effect_labels_.back());
	}

	power_.onClick = [this]() { FxController::getInstance().setPowerState(power_.getToggleState()); };
	default_.setToggleState(controller.isDefaultOutput(), NotificationType::dontSendNotification);
	default_.onClick = [this]() { FxController::getInstance().setDefaultOutput(default_.getToggleState()); };
	save_.onClick = [this]() { savePreset(); };
	delete_.onClick = [this]() { deletePreset(); };
	reset_.onClick = []() { FxController::getInstance().resetToDefault(); };

	preset_box_.onChange = [this]() {
		if (auto id = preset_box_.getSelectedId(); id > 0 && id != PRESET_CHANGED_ID)
		{
			FxController::getInstance().setPreset(id - 1, false);
		}
	};
	output_box_.onShowPopup = []() { FxController::getInstance().checkDeviceChanges(); };
	output_box_.onChange = [this]() {
		if (auto id = output_box_.getSelectedId(); id > 0)
		{
			FxController::getInstance().chooseOutput(id == OUTPUT_AUTO_ID ? -1 : id - 1);
		}
	};
	language_box_.onChange = [this]() {
		String code = FxLanguage::windowLanguages()[(size_t)language_box_.getSelectedId() - 1].code;
		FxController::getInstance().setLanguage(code == "zh" ? "zh-CN" : code); // as in the list of FxLanguage
	};
	for (auto& language : FxLanguage::windowLanguages())
	{
		language_box_.addItem(language.name, language_box_.getNumItems() + 1);
	}

	setOpaque(true);
	setSize(WIDTH, HEIGHT);
	updateBands();
	setTexts();

	FxModel::getModel().addListener(this);
}

FxProView::~FxProView()
{
	FxModel::getModel().removeListener(this);
}

void FxProView::enablePowerButton(bool enable)
{
	power_.setEnabled(enable);
	power_.setTooltip(!enable ? TRANS("Audio enhancements are not available over Remote Desktop")
		: FxController::getInstance().isHelpTooltipsHidden() ? String() : tr("tip.power"));
}

// A TooltipWindow polls the mouse all the time, so there is none while another window is in front
void FxProView::enableTooltips(bool enable)
{
	if (enable != (tooltips_ != nullptr))
	{
		tooltips_.reset(enable ? new TooltipWindow(this) : nullptr);
	}
}

void FxProView::setTexts()
{
	auto font = theme().getWindowFont();
	auto hint = [](const String& text) { return FxController::getInstance().isHelpTooltipsHidden() ? String() : text; };
	auto label = [&font](Label& component, const String& text, const String& tooltip = {}) {
		component.setFont(font);
		component.setText(text, NotificationType::dontSendNotification);
		component.setTooltip(tooltip);
	};

	label(power_label_, tr("power"));
	label(preset_label_, tr("preset"));
	label(output_label_, tr("output"));
	label(default_label_, tr("default"));
	power_.setTitle(tr("power"));
	enablePowerButton(power_.isEnabled());
	preset_box_.setTitle(tr("preset"));
	preset_box_.setTooltip(hint(tr("tip.preset")));
	save_.setButtonText(tr("save_as"));
	delete_.setTitle(tr("delete"));
	delete_.setTooltip(hint(tr("tip.delete")));
	language_box_.setTitle(tr("language"));
	language_box_.setTooltip(hint(tr("tip.language")));
	output_box_.setTitle(tr("output"));
	output_box_.setTooltip(hint(tr("tip.output")));
	default_.setTitle(tr("default"));
	default_.setTooltip(hint(tr("tip.default")));
	reset_.setButtonText(tr("reset"));
	reset_.setTooltip(hint(tr("tip.reset")));

	for (size_t i = 0; i < effects_.size(); i++)
	{
		auto name = tr(String("effect.") + EFFECT_ROWS[i].key);
		auto tip = hint(tr(String("hint.") + EFFECT_ROWS[i].key));
		label(*effect_labels_[i], name, tip);
		effects_[i]->setText(name, tip);
	}

	auto& languages = FxLanguage::windowLanguages();
	for (size_t i = 0; i < languages.size(); i++)
	{
		if (FxLanguage::windowLanguage() == languages[i].code)
		{
			language_box_.setSelectedId((int)i + 1, NotificationType::dontSendNotification);
		}
	}

	update();
	updatePresets();
	updateOutputs();
	updateStatus();
	resized();
	repaint();
}

void FxProView::lookAndFeelChanged()
{
	setTexts();
}

// The number of bands changes only from the command line
void FxProView::updateBands()
{
	auto count = (size_t)FxController::getInstance().getNumEqBands();
	if (bands_.size() == count)
	{
		return;
	}

	bands_.clear();
	band_labels_.clear();
	for (size_t i = 0; i < count; i++)
	{
		bands_.push_back(std::make_unique<FxScale>(true, -12.0, 12.0, true));
		bands_.back()->onChange = [i](float value) { FxController::getInstance().setEqBandBoostCut((int)i, value); };
		addAndMakeVisible(*bands_.back());

		band_labels_.push_back(std::make_unique<Label>());
		band_labels_.back()->setBorderSize(BorderSize<int>(0));
		band_labels_.back()->setMinimumHorizontalScale(0.5f);
		band_labels_.back()->setJustificationType(Justification::centred);
		addAndMakeVisible(*band_labels_.back());
	}
	resized();
}

void FxProView::update()
{
	auto& controller = FxController::getInstance();

	for (size_t i = 0; i < effects_.size(); i++)
	{
		effects_[i]->setValue(controller.getEffectValue(EFFECT_ROWS[i].type) * 10.0f);
	}

	updateBands();
	for (size_t i = 0; i < bands_.size(); i++)
	{
		auto frequency = controller.getEqBandFrequency((int)i); // differs per preset
		auto name = frequency >= 1000 ? frequencyText(frequency, true) + "k" : frequencyText(frequency, false);
		auto tip = controller.isHelpTooltipsHidden() ? String() : bandHint(frequency);

		bands_[i]->setValue(controller.getEqBandBoostCut((int)i));
		bands_[i]->setText(name, tip);
		band_labels_[i]->setFont(theme().getWindowFont());
		band_labels_[i]->setText(name, NotificationType::dontSendNotification);
		band_labels_[i]->setTooltip(tip);
	}
}

// If the sliders were moved since the preset was loaded, the first row is "NAME *". Picking NAME brings the preset back
void FxProView::updatePresets()
{
	auto& model = FxModel::getModel();
	auto selected = model.getSelectedPreset();
	auto preset = model.getPreset(selected);
	auto changed = model.isPresetModified();

	preset_box_.clear(NotificationType::dontSendNotification);
	if (changed)
	{
		preset_box_.addItem(preset.label() + " *", PRESET_CHANGED_ID);
	}
	for (int i = 0; i < model.getPresetCount(); i++)
	{
		preset_box_.addItem(model.getPreset(i).label(), i + 1);
	}
	preset_box_.setSelectedId(changed ? PRESET_CHANGED_ID : selected + 1, NotificationType::dontSendNotification);
	delete_.setEnabled(!changed && preset.type == FxModel::PresetType::UserPreset);
}

void FxProView::updateOutputs()
{
	auto& model = FxModel::getModel();

	output_box_.clear(NotificationType::dontSendNotification);
	output_box_.addItem(tr("output.auto"), OUTPUT_AUTO_ID);
	int id = 1;
	for (auto& device : model.getOutputDevices())
	{
		output_box_.addItem(device.deviceFriendlyName.c_str(), id++);
	}

	auto selected = model.getSelectedOutputIndex() + 1;
	output_box_.setSelectedId(FxController::getInstance().isOutputAuto() || selected == 0 ? OUTPUT_AUTO_ID : selected, NotificationType::dontSendNotification);
}

void FxProView::updateStatus()
{
	auto error = !FxController::getInstance().isPlaybackDeviceAvailable();
	auto text = error ? TRANS("FxSound is unable to play processed audio through the selected output device.\r\nAnother application could be using it in exclusive mode or the device could be\r\ndisconnected. To disable exclusive mode follow these ").upToFirstOccurrenceOf("\r\n", false, false)
					  : tr("status.running");
	output_box_.setError(error);
	status_.setFont(theme().getWindowFont());
	status_.setText(text, NotificationType::dontSendNotification);
}

void FxProView::modelChanged(FxModel::Event model_event)
{
	switch (model_event)
	{
	case FxModel::Event::PresetSelected:
		update();
		updatePresets();
		break;

	case FxModel::Event::PresetListUpdated:
	case FxModel::Event::PresetModified:
		updatePresets();
		break;

	case FxModel::Event::OutputListUpdated:
	case FxModel::Event::OutputSelected:
	case FxModel::Event::OutputError:
		updateOutputs();
		updateStatus();
		break;

	default:
		power_.setToggleState(FxModel::getModel().getPowerState(), NotificationType::dontSendNotification);
	}
}

void FxProView::savePreset()
{
	auto& model = FxModel::getModel();
	auto* dialog = new AlertWindow(tr("dlg.save_title"), String(), AlertWindow::NoIcon, this);
	dialog->addTextEditor("name", model.getPreset(model.getSelectedPreset()).label());
	dialog->getTextEditor("name")->setInputRestrictions(64);
	dialog->getTextEditor("name")->setSelectAllWhenFocused(true);
	dialog->addButton(tr("dlg.cancel"), 0, KeyPress(KeyPress::escapeKey));
	dialog->addButton(tr("dlg.save"), 1, KeyPress(KeyPress::returnKey));
	dialog->enterModalState(true, ModalCallbackFunction::create([dialog](int result) {
		auto& model = FxModel::getModel();
		auto name = StringArray::fromTokens(dialog->getTextEditorContents("name").removeCharacters("<>:\"/\\|?*"), true).joinIntoString(" ").trim();
		if (result != 1 || name.isEmpty())
		{
			return;
		}

		auto exists = false;
		for (int i = 0; i < model.getPresetCount(); i++)
		{
			auto preset = model.getPreset(i);
			if (preset.name.equalsIgnoreCase(name) || preset.label().equalsIgnoreCase(name))
			{
				name = preset.name;
				exists = true;
			}
		}

		auto& controller = FxController::getInstance();
		if (name == model.getPreset(model.getSelectedPreset()).name)
		{
			controller.savePreset();
		}
		else if (exists || model.getUserPresetCount() < controller.getMaxUserPresets())
		{
			controller.savePreset(name);
		}
		else
		{
			model.pushMessage(TRANS("Reached the limit on new presets."));
		}
	}), true);
	dialog->getTextEditor("name")->grabKeyboardFocus(); // JUCE gives it to the first button
}

void FxProView::deletePreset()
{
	auto& model = FxModel::getModel();
	auto preset = model.getPreset(model.getSelectedPreset());
	auto* dialog = new AlertWindow(tr("delete") + ": " + preset.label(), tr("tip.delete"), AlertWindow::NoIcon, this);
	dialog->addButton(tr("dlg.cancel"), 0, KeyPress(KeyPress::escapeKey));
	dialog->addButton(tr("delete"), 1, KeyPress(KeyPress::returnKey));
	dialog->enterModalState(true, ModalCallbackFunction::create([name = preset.name](int result) {
		auto& model = FxModel::getModel();
		if (result == 1 && model.getPreset(model.getSelectedPreset()).name == name) // a hotkey may have changed it meanwhile
		{
			FxController::getInstance().deletePreset();
		}
	}), true);
}

void FxProView::resized()
{
	auto rtl = FxLanguage::windowLanguage() == "ar";
	auto place = [this, rtl](Component& component, juce::Rectangle<int> bounds) {
		component.setBounds(rtl ? bounds.withX(getWidth() - bounds.getRight()) : bounds);
	};
	for (auto* label : { &power_label_, &preset_label_, &output_label_, &status_, &default_label_ })
	{
		label->setJustificationType(rtl ? Justification::centredRight : Justification::centredLeft);
	}

	auto area = getLocalBounds().reduced(MARGIN);

	auto row = area.removeFromTop(ROW_HEIGHT);
	place(power_label_, row.removeFromLeft(textWidth(power_label_.getText())));
	place(power_, row.withTrimmedLeft(8).withWidth(SWITCH_WIDTH));
	row.removeFromLeft(SWITCH_WIDTH + 8 + 14);
	place(preset_label_, row.removeFromLeft(textWidth(preset_label_.getText())));
	row.removeFromLeft(14);
	int language_width = 0;
	for (auto& language : FxLanguage::windowLanguages())
	{
		language_width = jmax(language_width, textWidth(language.name));
	}
	place(language_box_, row.removeFromRight(language_width + 41));
	row.removeFromRight(8);
	place(delete_, row.removeFromRight(ROW_HEIGHT));
	row.removeFromRight(8);
	place(save_, row.removeFromRight(textWidth(save_.getButtonText()) + 32));
	row.removeFromRight(8);
	place(preset_box_, row);

	area.removeFromTop(ROW_GAP);
	row = area.removeFromTop(ROW_HEIGHT);
	place(output_label_, row.removeFromLeft(textWidth(output_label_.getText())));
	row.removeFromLeft(8);
	place(output_box_, row);

	auto grid = [&](juce::Rectangle<int> bounds, size_t first, size_t last) {
		int label_width = 0;
		for (auto i = first; i < last; i++)
		{
			label_width = jmax(label_width, textWidth(effect_labels_[i]->getText()));
		}
		for (auto i = first; i < last; i++)
		{
			auto line = bounds.removeFromTop(ROW_HEIGHT);
			bounds.removeFromTop(GRID_GAP);
			effect_labels_[i]->setJustificationType(rtl ? Justification::centredRight : Justification::centredLeft);
			place(*effect_labels_[i], line.removeFromLeft(label_width));
			line.removeFromLeft(10);
			place(*effects_[i], line);
		}
	};

	area.removeFromTop(ROW_GAP);
	frame_ = area.removeFromTop(MIXER_ROWS * (ROW_HEIGHT + GRID_GAP) - GRID_GAP + 18);
	grid(frame_.reduced(9), 0, MIXER_ROWS);

	area.removeFromTop(ROW_GAP);
	auto others = (int)effects_.size() - MIXER_ROWS;
	grid(area.removeFromTop(others * (ROW_HEIGHT + GRID_GAP) - GRID_GAP), MIXER_ROWS, effects_.size());

	row = area.removeFromBottom(ROW_HEIGHT);
	place(reset_, row.removeFromRight(textWidth(reset_.getButtonText()) + 32));
	row.removeFromRight(8);
	place(default_, row.removeFromRight(SWITCH_WIDTH));
	row.removeFromRight(8);
	place(default_label_, row.removeFromRight(textWidth(default_label_.getText())));
	row.removeFromRight(8);
	place(status_, row);

	// Bass is on the left in every language
	area.removeFromTop(ROW_GAP);
	area.removeFromBottom(ROW_GAP);
	auto count = (float)bands_.size();
	auto width = (area.getWidth() - 4.0f * (count - 1.0f)) / count;
	for (size_t i = 0; i < bands_.size(); i++)
	{
		auto column = area.withX(area.getX() + roundToInt((float)i * (width + 4.0f))).withWidth(roundToInt(width));
		band_labels_[i]->setBounds(column.removeFromBottom(TEXT_HEIGHT));
		column.removeFromBottom(GRID_GAP);
		bands_[i]->setBounds(column);
	}
}

void FxProView::paint(Graphics& g)
{
	g.fillAll(Colour(FXCOLOR(WindowBackground)).withAlpha(1.0f));
	g.setColour(Colour(FXCOLOR(Outline)).withAlpha(1.0f));
	g.drawRect(frame_, 1);
}
