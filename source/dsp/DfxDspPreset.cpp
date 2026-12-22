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
#include "u_DfxDsp.h"
#include "vals.h"
#include "qnt.h"
#include "ptutil/dfxp/u_dfxp.h"
#include <cmath>
#include <cstdlib>
#include <fstream>

/* Vals indexes */
#define DFXG_VALS_FIDELITY_INDEX                 0
#define DFXG_VALS_SURROUND_INDEX                 1
#define DFXG_VALS_VOICE_INDEX                    2 /* Unused, always 0, before the voice effect */
#define DFXG_VALS_AMBIENCE_INDEX                 3
#define DFXG_VALS_DYNAMIC_BOOST_INDEX            4
#define DFXG_VALS_BASS_BOOST_INDEX               5

/* App Depend vals info */
#define DFXG_VALS_NUM_APP_DEPEND_INTS            7
#define DFXG_VALS_APP_DEPEND_FIDELITY_INDEX      0
#define DFXG_VALS_APP_DEPEND_SURROUND_INDEX      1
#define DFXG_VALS_APP_DEPEND_AMBIENCE_INDEX      2
#define DFXG_VALS_APP_DEPEND_DYNAMIC_BOOST_INDEX 3
#define DFXG_VALS_APP_DEPEND_BASS_BOOST_INDEX    4
#define DFXG_VALS_APP_DEPEND_HEADPHONE_INDEX     5
#define DFXG_VALS_APP_DEPEND_MUSIC_MODE_INDEX    6

/*
* The different modes for music processing
*/
#define DFX_UI_MUSIC_MODE_MUSIC1      1
#define DFX_UI_MUSIC_MODE_MUSIC2      2
#define DFX_UI_MUSIC_MODE_SPEECH      3

/*
 * Version of the vals files to be written.
 *
 *  PRE DFX 12: VALS VERSION = 7.0
 *  DFX 12: VALS VERSION = 9.0
 */
#define DFXG_VALS_FILE_VERSION        9.0

/*
 * The front and back levels follow the last EQ band. valsRead() stops at that band, so programs
 * that do not know these lines still open the preset. A missing line means 0 dB.
 */
static const char FRONT_LEVEL_TAG[] = ": Front Level";
static const char BACK_LEVEL_TAG[] = ": Back Level";

static void readLevels(const std::wstring &file_path, float &front_db, float &back_db)
{
	front_db = back_db = 0.0f;

	std::ifstream stream(file_path.c_str());
	std::string line;
	while (std::getline(stream, line))
	{
		bool front = line.find(FRONT_LEVEL_TAG) != std::string::npos;
		if (!front && line.find(BACK_LEVEL_TAG) == std::string::npos)
			continue;

		float db = std::strtof(line.c_str(), nullptr);
		if (!std::isfinite(db))
			db = 0.0f;
		(front ? front_db : back_db) = std::fmin(std::fmax(db, -24.0f), 12.0f);
	}
}

static int appendLevels(const std::wstring &file_path, float front_db, float back_db)
{
	std::ofstream stream(file_path.c_str(), std::ios::app);
	stream << front_db << FRONT_LEVEL_TAG << "\n" << back_db << BACK_LEVEL_TAG << "\n";
	stream.close();

	return stream ? OKAY : NOT_OKAY_NO_BREAK;
}

/* valsRead() takes a cut off or foreign file without an error and fills the settings with leftovers */
static bool isPresetComplete(const std::wstring &file_path)
{
	std::ifstream stream(file_path.c_str());
	std::string line;
	if (!std::getline(stream, line) || line.compare(0, 6, "CLASS1") != 0 || !std::getline(stream, line))
		return false;

	if (std::strtof(line.c_str(), nullptr) < 9.0f)
		return true; /* No EQ block in the old versions */

	std::getline(stream, line); /* The preset name */

	int num_bands = 0;
	int num_gains = 0;
	while (std::getline(stream, line))
	{
		if (line.find(": Number of EQ Bands") != std::string::npos)
			num_bands = std::atoi(line.c_str());
		else if (line.find(": Boost/Cut") != std::string::npos)
			num_gains++;
	}

	return num_bands > 0 && num_gains == num_bands;
}

/*
 * Writes a temporary file and swaps it in, so a full disk or a crash never damages the preset that is already there.
 * Expected failures use NOT_OKAY_NO_BREAK: NOT_OKAY stops the caller with a message box.
 */
static int writePreset(PT_HANDLE *vals_hdl, const std::wstring &dir_path, const std::wstring &preset_name, float front_db, float back_db)
{
	std::wstring dir = dir_path;
	std::wstring temp_name = preset_name + L".tmp";
	std::wstring temp_path = dir_path + L"\\" + temp_name;
	std::wstring path = dir_path + L"\\" + preset_name + L".fac";

	bool writable = std::ofstream(temp_path.c_str()).is_open(); /* valsSave() shows a message box when it cannot open the file */

	if (writable &&
		valsSave(vals_hdl, &dir[0], &temp_name[0]) == OKAY &&
		appendLevels(temp_path, front_db, back_db) == OKAY &&
		isPresetComplete(temp_path) &&
		MoveFileExW(temp_path.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		return OKAY;

	DeleteFileW(temp_path.c_str());
	return NOT_OKAY_NO_BREAK;
}

/*
* Modeled after dfxg_LoadPreset() in dfxgPreset.cpp.
*/
int DfxDspPrivate::loadPreset(std::wstring preset_file_full_path)
{
	//	int exists;
	PT_HANDLE *new_vals_hdl;
	//	int legal_free_preset;
	//	int is_factory_preset;

	if (!isPresetComplete(preset_file_full_path))
		return(NOT_OKAY_NO_BREAK);

	// processPresetFade() needs up to 11 ms for the next block and 8 ms for the ramp. The time runs out by itself after an error.
	silent_ms_ = 200.0f;
	Sleep(30);

	/* Read the file */
	if (valsRead(&preset_file_full_path[0], IS_FALSE, NULL, &new_vals_hdl) != OKAY)
		return(NOT_OKAY);

	/* Store the vals settings into the global state info */
	if (getStateInfoFromVals(new_vals_hdl, true) != OKAY)
		return(NOT_OKAY);

	float front_db, back_db;
	readLevels(preset_file_full_path, front_db, back_db);
	front_.value = front_db / 10.0f;
	back_.value = back_db / 10.0f;

	silent_ms_ = 40.0f; // the caller sets the levels again, and the filters settle

	/* Store the preset num in the registry */
	// SHOULD LET JUCE REMEMBER CURRENT PRESET SELECTION
	//if (writeRegistrySessionLongValue((long)i_prelst_index, DFXG_REGISTRY_CURRENT_PRESET_NUM_WIDE) != OKAY)
	//return(NOT_OKAY);

	/* Store the new clean preset settigns */
	//if (dfxg_PresetStoreCleanSettings(hp_dfxg) != OKAY)
	//return(NOT_OKAY);

	/* Check if the preset is dirty (It should not be dirty at this point) */
	//if (dfxg_PresetCalcAndSetDirtyFlag(hp_dfxg) != OKAY)
	//return(NOT_OKAY);

	/*setEffectValue(DfxDsp::Effect::Fidelity, fidelity_.value*10.0f);
	setEffectValue(DfxDsp::Effect::Ambience, ambience_.value*10.0f);
	setEffectValue(DfxDsp::Effect::Surround, surround_.value*10.0f);
	setEffectValue(DfxDsp::Effect::DynamicBoost, dynamic_boost_.value*10.0f);
	setEffectValue(DfxDsp::Effect::Bass, bass_boost_.value*10.0f);*/

	/* Free the vals handle */
	if (valsFreeUp(&new_vals_hdl) != OKAY)
		return(NOT_OKAY);

	return(OKAY);
}

int DfxDspPrivate::savePreset(std::wstring preset_name, std::wstring preset_file_full_path)
{
	PT_HANDLE *vals_hdl;

	if (createValsFromStateInfo(&preset_name[0], &vals_hdl) != OKAY)
		return(NOT_OKAY);

	int result = writePreset(vals_hdl, preset_file_full_path, preset_name, front_.value * 10.0f, back_.value * 10.0f);

	/* Free the vals handle */
	if (valsFreeUp(&vals_hdl) != OKAY)
		return(NOT_OKAY);

	return(result);
}

int DfxDspPrivate::exportPreset(std::wstring preset_source_file_full_path, std::wstring preset_name, std::wstring preset_export_path)
{
	PT_HANDLE* vals_hdl;

	if (!isPresetComplete(preset_source_file_full_path))
		return(NOT_OKAY_NO_BREAK);

	if (valsRead(&preset_source_file_full_path[0], IS_FALSE, NULL, &vals_hdl) != OKAY)
		return(NOT_OKAY);

	float front_db, back_db;
	readLevels(preset_source_file_full_path, front_db, back_db);

	int result = writePreset(vals_hdl, preset_export_path, preset_name, front_db, back_db);

	if (valsFreeUp(&vals_hdl) != OKAY)
		return(NOT_OKAY);

	return(result);
}

/*
* Modeled after dfxg_GetStateInfoFromVals() in dfxgPreset.cpp.
*/
int DfxDspPrivate::getStateInfoFromVals(PT_HANDLE *hp_vals, bool b_include_eq)
{
	int i_value;
	int button_on;
	realtype vals_file_version;
	//	int update_from_registry_active_original_setting;

	if (hp_vals == NULL)
		return(NOT_OKAY);

	/* Temporarily make sure the update from registry timer is off. */
	update_from_registry_ = false;

	/* Get the vals file version */
	if (valsGetFileVersion(hp_vals, &vals_file_version) != OKAY)
		return(NOT_OKAY);

	/* Set the fidelity information */
	if (valsGetAppDependentInt(hp_vals, DFXG_VALS_APP_DEPEND_FIDELITY_INDEX, &(button_on)) != OKAY)
		return(NOT_OKAY);

	fidelity_.bypass = !(button_on);

	if (valsGetMainParamValue(hp_vals, DFXG_VALS_FIDELITY_INDEX, &i_value) != OKAY)
		return(NOT_OKAY);

	if (qntIToRCalc(midi_to_rval_qnt_handle_, i_value, &(fidelity_.value)) != OKAY)
		return(NOT_OKAY);

	/* Set the ambience information */
	if (valsGetAppDependentInt(hp_vals, DFXG_VALS_APP_DEPEND_AMBIENCE_INDEX, &(button_on)) != OKAY)
		return(NOT_OKAY);

	ambience_.bypass = !(button_on);

	if (valsGetMainParamValue(hp_vals, DFXG_VALS_AMBIENCE_INDEX, &i_value) != OKAY)
		return(NOT_OKAY);

	if (qntIToRCalc(midi_to_rval_qnt_handle_, i_value, &(ambience_.value)) != OKAY)
		return(NOT_OKAY);

	/* Set the surround information */
	if (valsGetAppDependentInt(hp_vals, DFXG_VALS_APP_DEPEND_SURROUND_INDEX, &(button_on)) != OKAY)
		return(NOT_OKAY);

	surround_.bypass = !(button_on);

	if (valsGetMainParamValue(hp_vals, DFXG_VALS_SURROUND_INDEX, &i_value) != OKAY)
		return(NOT_OKAY);

	if (qntIToRCalc(midi_to_rval_qnt_handle_, i_value, &(surround_.value)) != OKAY)
		return(NOT_OKAY);

	/* Set the dynamic_boost information */
	if (valsGetAppDependentInt(hp_vals, DFXG_VALS_APP_DEPEND_DYNAMIC_BOOST_INDEX, &(button_on)) != OKAY)
		return(NOT_OKAY);

	dynamic_boost_.bypass = !(button_on);

	if (valsGetMainParamValue(hp_vals, DFXG_VALS_DYNAMIC_BOOST_INDEX, &i_value) != OKAY)
		return(NOT_OKAY);

	if (qntIToRCalc(midi_to_rval_qnt_handle_, i_value, &(dynamic_boost_.value)) != OKAY)
		return(NOT_OKAY);

	/* Set the bass_boost information */
	if (vals_file_version < 3.0)
	{
		button_on = IS_TRUE;
		i_value = 0;
	}
	else
	{
		if (valsGetAppDependentInt(hp_vals, DFXG_VALS_APP_DEPEND_BASS_BOOST_INDEX, &(button_on)) != OKAY)
			return(NOT_OKAY);

		bass_boost_.bypass = !(button_on);

		if (valsGetMainParamValue(hp_vals, DFXG_VALS_BASS_BOOST_INDEX, &i_value) != OKAY)
			return(NOT_OKAY);

		if (qntIToRCalc(midi_to_rval_qnt_handle_, i_value, &(bass_boost_.value)) != OKAY)
			return(NOT_OKAY);
	}

	/* Set the voice information */
	if (valsGetMainParamValue(hp_vals, DFXG_VALS_VOICE_INDEX, &i_value) != OKAY)
		return(NOT_OKAY);

	if (qntIToRCalc(midi_to_rval_qnt_handle_, i_value, &(voice_.value)) != OKAY)
		return(NOT_OKAY);

	/* Set the headphone information */
	if (vals_file_version < 4.0)
	{
		headphone_on_ = IS_FALSE;
	}
	else
	{
		if (valsGetAppDependentInt(hp_vals, DFXG_VALS_APP_DEPEND_HEADPHONE_INDEX, &(headphone_on_)) != OKAY)
			return(NOT_OKAY);
	}

	/*
	* Set the music information
	*
	* NOTE: As of DFX Version 13, we only allow music mode 2.
	*
	*/
	music_mode_ = DFX_UI_MUSIC_MODE_MUSIC2;

	/* Communicate the changes to the DSP processing module */
	/*
	if (dfxg_CommunicateAll(hp_dfxg) != OKAY)
	{
	cast_handle->timers.update_from_registry.active = update_from_registry_active_original_setting;
	return(NOT_OKAY);
	}
	*/
	if (b_include_eq)
	{
		/* Get the EQ settings from the preset */
		if (getGraphicEqInfoFromVals(hp_vals) != OKAY)
		{
			update_from_registry_ = true;
			return(NOT_OKAY);
		}
	}

	/* Turn the update from registry back on if it was originally on */
	update_from_registry_ = true;

	return(OKAY);
}

int DfxDspPrivate::createValsFromStateInfo(wchar_t *preset_name, PT_HANDLE **hpp_vals)
{
	int midi_value;
	PT_HANDLE *hp_graphicEq;
	int i_eq_on;

	if (hpp_vals == NULL)
		return(NOT_OKAY);

	/* Create the vals handle */
	if (valsInit(hpp_vals, slout1_, 1, DFXG_VALS_FILE_VERSION, IS_FALSE) != OKAY)
		return(NOT_OKAY);

	if (valsInitAppDependentInfo(*hpp_vals, DFXG_VALS_NUM_APP_DEPEND_INTS, 0, 0) != OKAY)
		return(NOT_OKAY);

	if (valsSetComment(*hpp_vals, preset_name) != OKAY)
		return(NOT_OKAY);

	/* Get the eq handle */
	if (dfxpEqGetGraphicEqHdl(dfxp_handle_, &hp_graphicEq) != OKAY)
		return(NOT_OKAY);
	if (dfxpEqGetProcessingOn(dfxp_handle_, DFXP_STORAGE_TYPE_REGISTRY, &i_eq_on) != OKAY)
		return(NOT_OKAY);
	if (valsSetGraphicEq(*hpp_vals, hp_graphicEq, i_eq_on) != OKAY)
		return(NOT_OKAY);

	/* Set the fidelity information */
	if (valsSetAppDependentInt(*hpp_vals, DFXG_VALS_APP_DEPEND_FIDELITY_INDEX,
		!(fidelity_.bypass)) != OKAY)
		return(NOT_OKAY);

	if (qntRToICalc(rval_to_midi_qnt_handle_, fidelity_.value, &midi_value) != OKAY)
		return(NOT_OKAY);

	if (valsSetMainParamValue(*hpp_vals, DFXG_VALS_FIDELITY_INDEX, midi_value) != OKAY)
		return(NOT_OKAY);

	/* Set the ambience information */
	if (valsSetAppDependentInt(*hpp_vals, DFXG_VALS_APP_DEPEND_AMBIENCE_INDEX,
		!(ambience_.bypass)) != OKAY)
		return(NOT_OKAY);

	if (qntRToICalc(rval_to_midi_qnt_handle_, ambience_.value, &midi_value) != OKAY)
		return(NOT_OKAY);

	if (valsSetMainParamValue(*hpp_vals, DFXG_VALS_AMBIENCE_INDEX, midi_value) != OKAY)
		return(NOT_OKAY);

	/* Set the surround information */
	if (valsSetAppDependentInt(*hpp_vals, DFXG_VALS_APP_DEPEND_SURROUND_INDEX,
		!(surround_.bypass)) != OKAY)
		return(NOT_OKAY);

	if (qntRToICalc(rval_to_midi_qnt_handle_, surround_.value, &midi_value) != OKAY)
		return(NOT_OKAY);

	if (valsSetMainParamValue(*hpp_vals, DFXG_VALS_SURROUND_INDEX, midi_value) != OKAY)
		return(NOT_OKAY);

	/* Set the dynamic_boost information */
	if (valsSetAppDependentInt(*hpp_vals, DFXG_VALS_APP_DEPEND_DYNAMIC_BOOST_INDEX,
		!(dynamic_boost_.bypass)) != OKAY)
		return(NOT_OKAY);

	if (qntRToICalc(rval_to_midi_qnt_handle_, dynamic_boost_.value, &midi_value) != OKAY)
		return(NOT_OKAY);

	if (valsSetMainParamValue(*hpp_vals, DFXG_VALS_DYNAMIC_BOOST_INDEX, midi_value) != OKAY)
		return(NOT_OKAY);

	/* Set the bass_boost information */
	if (valsSetAppDependentInt(*hpp_vals, DFXG_VALS_APP_DEPEND_BASS_BOOST_INDEX,
		!(bass_boost_.bypass)) != OKAY)
		return(NOT_OKAY);

	if (qntRToICalc(rval_to_midi_qnt_handle_, bass_boost_.value, &midi_value) != OKAY)
		return(NOT_OKAY);

	if (valsSetMainParamValue(*hpp_vals, DFXG_VALS_BASS_BOOST_INDEX, midi_value) != OKAY)
		return(NOT_OKAY);

	/* Set the voice information */
	if (qntRToICalc(rval_to_midi_qnt_handle_, voice_.value, &midi_value) != OKAY)
		return(NOT_OKAY);

	if (valsSetMainParamValue(*hpp_vals, DFXG_VALS_VOICE_INDEX, midi_value) != OKAY)
		return(NOT_OKAY);

	/* Set the headphone information */
	if (valsSetAppDependentInt(*hpp_vals, DFXG_VALS_APP_DEPEND_HEADPHONE_INDEX,
		headphone_on_) != OKAY)
		return(NOT_OKAY);

	/* Set the music mode */
	if (valsSetAppDependentInt(*hpp_vals, DFXG_VALS_APP_DEPEND_MUSIC_MODE_INDEX,
		music_mode_) != OKAY)
		return(NOT_OKAY);

	return(OKAY);
}

DfxPreset DfxDspPrivate::getPresetInfo(std::wstring preset_file_full_path)
{
	DfxPreset dfx_preset;
	PT_HANDLE *vals_hdl;
	wchar_t *wcp_comment;

	dfx_preset.full_path = preset_file_full_path;

	// Read the file. An unreadable one gets no name, and the callers skip it
	if (!isPresetComplete(preset_file_full_path) || valsRead(&preset_file_full_path[0], IS_FALSE, NULL, &vals_hdl) != OKAY)
	{
		return dfx_preset;
	}

	/* Get the comment */
	if (valsGetComment(vals_hdl, &wcp_comment) != OKAY)
	{
	}
	if (wcp_comment != NULL)
	{
		dfx_preset.name = wcp_comment;
		//swprintf(wcp_line_str, L"%s", wcp_comment);
	}

	// Free up the vals handle 
	if (valsFreeUp(&vals_hdl) != OKAY)
	{
	}

	return dfx_preset;

}

/*
int dfxg_DlgPresetInit(PT_HANDLE *hp_dfxg, HWND hDlg)
{
int num_presets;
int index;
int preset_exists;
wchar_t wcp_fullpath[PT_MAX_PATH_STRLEN];
wchar_t *wcp_comment;
PT_HANDLE *vals_hdl;
wchar_t wcp_line_str[PT_MAX_GENERIC_STRLEN];
int i_current_preset_listbox_num;
int i_current_prelst_index;
wchar_t wcp_preset_name[PT_MAX_GENERIC_STRLEN];

// Store that the dialog is up
cast_handle->dialog_info.up_general = (cast_handle->dialog_info.up_general) | DFXG_DIALOG_GENERAL_PRESET;
cast_handle->dialog_info.hwndDlgPreset = hDlg;

// Store the current settings in the special system cache so they can be restored on cancel
if (dfxg_PresetGetCurrentPresetName(hp_dfxg, wcp_preset_name) != OKAY)
return(NOT_OKAY);
if (dfxg_CreateValsFromStateInfo(hp_dfxg, wcp_preset_name, &(cast_handle->dialog_info.preset_dlg_info.hp_vals_pre_select)) != OKAY)
return(NOT_OKAY);

num_presets = 0;

cast_handle->dialog_info.preset_dlg_info.i_initial_prelst_index = -1;

// Build the list of preset
for (index = 0; index < PRELST_MAX_USER_PRESET_INDEX; index++)
{
// Check if this preset exists
if (prelstGetExists(cast_handle->preset_info.prelst_hdl, index, &preset_exists) != OKAY)
return(NOT_OKAY);

if (preset_exists)
{
// Construct the fullpath to the file
if (prelstConstructFullpath(cast_handle->preset_info.prelst_hdl, index, wcp_fullpath) != OKAY)
return(NOT_OKAY);

// Read the file
if (valsRead(wcp_fullpath, cast_handle->trace.mode, cast_handle->slout1, &vals_hdl) != OKAY)
return(NOT_OKAY);

if (vals_hdl == NULL)
return(NOT_OKAY);

// Get the comment
if (valsGetComment(vals_hdl, &wcp_comment) != OKAY)
return(NOT_OKAY);
if (wcp_comment == NULL)
return(NOT_OKAY);

// Construct the line
//	      swprintf(wcp_line_str, L"(%d) %s", index + 1, wcp_comment);
swprintf(wcp_line_str, L"%s", wcp_comment);

SendDlgItemMessage(hDlg, IDC_PRESET_LIST, LB_ADDSTRING,
0, (LPARAM)(LPSTR)wcp_line_str);
num_presets++;

// Free up the vals handle
if (valsFreeUp(&vals_hdl) != OKAY)
return(NOT_OKAY);
}
}

// Read what the current preset number is and use that as the default
if (dfxg_PresetGetCurrentPrelstIndex(hp_dfxg, &i_current_prelst_index) != OKAY)
return(NOT_OKAY);

// Make sure the specified current preset exists
if (prelstGetExists(cast_handle->preset_info.prelst_hdl, i_current_prelst_index, &preset_exists) != OKAY)
return(NOT_OKAY);

if (preset_exists)
{
if (prelstCalcRealToListNum(cast_handle->preset_info.prelst_hdl, i_current_prelst_index,
&i_current_preset_listbox_num) != OKAY)
return(NOT_OKAY);

cast_handle->dialog_info.preset_dlg_info.i_initial_prelst_index = i_current_prelst_index;
}
else
{
i_current_preset_listbox_num = -1; // No selection
}

// Set the default selection
SendDlgItemMessage(hDlg, IDC_PRESET_LIST, LB_SETCURSEL, i_current_preset_listbox_num, 0);

// Based on the current selection enable or disable the delete button
if (dfxg_DlgPresetSetDeleteEnabling(hp_dfxg, hDlg) != OKAY)
return(NOT_OKAY);

return(OKAY);
}
*/

/*
int DfxDsp::initPresets(std::wstring facotryPresetDirectoryFullPath, std::wstring userPresetDirectoryFullPath, std::wstring systemPresetDirectoryFullPath)
{
struct dfxgHdlType *cast_handle;

cast_handle = (struct dfxgHdlType *)(hp_dfxg);

if (cast_handle == NULL)
return(OKAY);

int i_current_prelst_index;
int preset_exists;
int i_success;


// Create the path to the special system preset dir and create the folder if it does not exist
if (fileCreateDirectoryAndParents_Wide(&systemPresetDirectoryFullPath[0], &i_success, NULL) != OKAY)
return(NOT_OKAY);

// Initialize the preset list
if (prelstCreate(&preset_handle_,
NULL,
&facotryPresetDirectoryFullPath[0],
&userPresetDirectoryFullPath[0],
DFXG_MIN_USER_PRESET_INDEX,
PRELST_MAX_USER_PRESET_INDEX) != OKAY)
return(NOT_OKAY);

// Read what the current preset number
if (dfxg_PresetGetCurrentPrelstIndex(hp_dfxg, &i_current_prelst_index) != OKAY)
return(NOT_OKAY);

// Make sure the specified current preset exists
if (prelstGetExists(cast_handle->preset_info.prelst_hdl, i_current_prelst_index, &preset_exists) != OKAY)
return(OKAY);

// If it does not exist , set the current preset to be the default one
if (!preset_exists)
{
if (dfxg_WriteRegistrySessionLongValue(hp_dfxg, (long)DFXG_DEFAULT_PRESET_INDEX, DFXG_REGISTRY_CURRENT_PRESET_NUM_WIDE) != OKAY)
return(NOT_OKAY);
}

// Store the virgin settings of the current preset to be the "clean" cache
if (dfxg_PresetStoreCleanSettings(hp_dfxg) != OKAY)
return(NOT_OKAY);

return(OKAY);
}
*/