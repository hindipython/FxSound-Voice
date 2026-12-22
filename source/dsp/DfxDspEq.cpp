/*
FxSound
Copyright (C) 2025  FxSound LLC

Contributors:
	www.theremino.com (2025)
	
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
#include "codedefs.h"
#include "pt_defs.h"
#include "u_DfxDsp.h"
#include "dfxp.h"
#include "DfxSdk.h"
#include "vals.h"
#include "GraphicEq.h"
#include "reg.h"
#include "mth.h"
#include "ptutil/dfxp/u_dfxp.h"

int DFXP_GRAPHIC_EQ_NUM_BANDS = 31;

int DfxDspPrivate::resetEQ()
{
	int i_band_num;

	for (i_band_num = 1; i_band_num <= DFXP_GRAPHIC_EQ_NUM_BANDS; i_band_num++)
	{
		if (dfxpEqSetBandBoostCut(dfxp_handle_, DFXP_STORAGE_TYPE_MEMORY, i_band_num, (realtype)0.0) != OKAY)
			return(NOT_OKAY);
	}

	return(OKAY);
}

/*
* Modeled after dfxg_GetGraphicEqInfoFromVals() in dfxgPreset.cpp.
*/
int DfxDspPrivate::getGraphicEqInfoFromVals(PT_HANDLE *hp_vals)
{
	PT_HANDLE *hp_graphicEq;
	realtype r_boost_cut;
    realtype r_freq;
	int i_band_num;
	int i_eq_on;

	int graphic_eq_num_bands = DFXP_GRAPHIC_EQ_NUM_BANDS;

	if (valsGetGraphicEq(hp_vals, &hp_graphicEq, &i_eq_on) != OKAY)
		return(NOT_OKAY);

	/*
	* If it is an old preset which does not have any eq data eq to be on but then set all the bands to be flat 
	*/
	if (hp_graphicEq == NULL)
	{
		i_eq_on = IS_TRUE;

		if (dfxpEqSetProcessingOn(dfxp_handle_, DFXP_STORAGE_TYPE_ALL, i_eq_on) != OKAY)
			return(NOT_OKAY);

		for (i_band_num = 1; i_band_num <= graphic_eq_num_bands; i_band_num++)
		{
			r_boost_cut = (realtype)0.0;

			if (dfxpEqSetBandBoostCut(dfxp_handle_, DFXP_STORAGE_TYPE_MEMORY, i_band_num, r_boost_cut) != OKAY)
				return(NOT_OKAY);
		}
	}
	else
	{
		if (dfxpEqSetProcessingOn(dfxp_handle_, DFXP_STORAGE_TYPE_ALL, i_eq_on) != OKAY)
			return(NOT_OKAY);

		PT_HANDLE* graphic_eq_handle;

		dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);

		// ====================================================================================
		//  CORRECTION for variable number of bands (Since version Theremino 2.0)
		//  - Interpolation/selection of gain only if nBands not equal to graphic_eq_num_bands.
		//  - Band frequencies from the preset are applied only when the band count matches;
		//    interpolating frequency across differing band counts previously produced
		//    incorrect/overlapping ranges, so a band-count mismatch keeps the live fixed
		//    (ISO or generic log-spaced) frequency table and only interpolates gain.
		// ====================================================================================
		int nBands;
		GraphicEqGetNumBands(hp_graphicEq, &nBands);
		// ---------------------------------------------------------- Dimension arrays more than max bands number (31)
		realtype r_boost_cut_original[35];
		realtype r_boost_cut_interpolated[35];
		// ---------------------------------------------------------- Read values into the original array
		for (int i_band_num = 1; i_band_num <= nBands; i_band_num++)
		{
			if (GraphicEqGetBandBoostCut(hp_graphicEq, i_band_num, &r_boost_cut_original[i_band_num]) != OKAY)
				return(NOT_OKAY);
		}

		// ---------------------------------------------------------- Interpolate values if the number of bands is different
		if (nBands != graphic_eq_num_bands)
		{
			if (nBands < graphic_eq_num_bands)
			{
				// -------------------------------------------------- Increase number of bands (linear interpolation)
				for (int i = 1; i <= graphic_eq_num_bands; i++)
				{
					realtype source_index = 1.0f + (realtype)(i - 1) * (nBands - 1.0f) / (graphic_eq_num_bands - 1.0f);
					int lower_index = (int)source_index;
					int upper_index = lower_index + 1;
					realtype fraction = source_index - lower_index;

					if (lower_index >= 1 && upper_index <= nBands)
					{
						r_boost_cut_interpolated[i] = r_boost_cut_original[lower_index] + (r_boost_cut_original[upper_index] - r_boost_cut_original[lower_index]) * fraction;
					}
					else if (lower_index == nBands)
					{
						r_boost_cut_interpolated[i] = r_boost_cut_original[lower_index];
					}
				}
			}
			else
			{
				// -------------------------------------------------- Decrease number of bands (equidistant selection)
				for (int i = 1; i <= graphic_eq_num_bands; i++)
				{
					int source_index = 1 + (int)((i - 1.0) * (nBands - 1.0) / (graphic_eq_num_bands - 1.0) + 0.5);
					r_boost_cut_interpolated[i] = r_boost_cut_original[source_index];
				}
			}

			// ------------------------------------------------------ Use interpolated values
			for (int i_band_num = 1; i_band_num <= graphic_eq_num_bands; i_band_num++)
			{
				if (dfxpEqSetBandBoostCut(dfxp_handle_, DFXP_STORAGE_TYPE_MEMORY, i_band_num, r_boost_cut_interpolated[i_band_num]) != OKAY)
					return(NOT_OKAY);
			}
		}
		else
		{
			// ------------------------------------------------------ Use original values if the number of bands is the same
			for (int i_band_num = 1; i_band_num <= graphic_eq_num_bands; i_band_num++)
			{
				if (dfxpEqSetBandBoostCut(dfxp_handle_, DFXP_STORAGE_TYPE_MEMORY, i_band_num, r_boost_cut_original[i_band_num]) != OKAY)
					return(NOT_OKAY);

				if (GraphicEqGetBandCenterFrequency(hp_graphicEq, i_band_num, &r_freq) != OKAY)
					return(NOT_OKAY);

				if (GraphicEqSetBandFreq(graphic_eq_handle, i_band_num, r_freq) != OKAY)
					return(NOT_OKAY);
			}
		}
	}

	return(OKAY);

}

void DfxDspPrivate::eqOn(bool on)
{
	dfxpEqSetProcessingOn(dfxp_handle_, DFXP_STORAGE_TYPE_ALL, on ? IS_TRUE : IS_FALSE);
}

int DfxDspPrivate::getNumEqBands()
{
	int num_bands = 0;
    PT_HANDLE* graphic_eq_handle;

    dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);

	GraphicEqGetNumBands(graphic_eq_handle, &num_bands);

	return num_bands;
}

float DfxDspPrivate::getBalance()
{
	float balance_db;

	PT_HANDLE* graphic_eq_handle;
	dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);
	GraphicEqGetBalance(graphic_eq_handle, &balance_db);

	return balance_db;
}

void DfxDspPrivate::setBalance(float gain_db)
{
	PT_HANDLE* graphic_eq_handle;
	dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);
	GraphicEqSetBalance(graphic_eq_handle, gain_db);
}

float DfxDspPrivate::getNormalization()
{
	float gain_db;

	PT_HANDLE* graphic_eq_handle;
	dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);
	GraphicEqGetNormalization(graphic_eq_handle, &gain_db);

	return gain_db;
}

void DfxDspPrivate::setNormalization(float gain_db)
{
	PT_HANDLE* graphic_eq_handle;
	dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);
	GraphicEqSetNormalization(graphic_eq_handle, gain_db);
}

float DfxDspPrivate::getVolumeLeveling()
{
	float gain_db;

	PT_HANDLE* graphic_eq_handle;
	dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);
	GraphicEqGetVolumeLeveling(graphic_eq_handle, &gain_db);

	return gain_db;
}

void DfxDspPrivate::setVolumeLeveling(float gain_db)
{
	PT_HANDLE* graphic_eq_handle;
	dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);
	GraphicEqSetVolumeLeveling(graphic_eq_handle, gain_db);
}

float DfxDspPrivate::getMasterGain()
{
	float gain_db;

	PT_HANDLE* graphic_eq_handle;
	dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);
	GraphicEqGetMasterGain(graphic_eq_handle, &gain_db);

	return gain_db;
}

void DfxDspPrivate::setMasterGain(float gain_db)
{
	PT_HANDLE* graphic_eq_handle;
	dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);
	GraphicEqSetMasterGain(graphic_eq_handle, gain_db);
}

float DfxDspPrivate::getFilterQ()
{
	float q_multiplier;

	PT_HANDLE* graphic_eq_handle;
	dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);
	GraphicEqGetFilterQ(graphic_eq_handle, &q_multiplier);

	return q_multiplier;
}

void DfxDspPrivate::setFilterQ(float q_multiplier)
{
	PT_HANDLE* graphic_eq_handle;
	dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);
	GraphicEqSetFilterQ(graphic_eq_handle, q_multiplier);
}
void DfxDspPrivate::setNumBands(int num_bands)
{
	PT_HANDLE* graphic_eq_handle;

	dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);
	GraphicEqSetNumBands(graphic_eq_handle, num_bands);
}
float DfxDspPrivate::getEqBandFrequency(int band_num)
{
	float band_freq = 0.0;

    dfxpEqGetBandCenterFrequency(dfxp_handle_, band_num + 1, &band_freq);

	return band_freq;
}

void DfxDspPrivate::setEqBandFrequency(int band_num, float freq)
{
    PT_HANDLE* graphic_eq_handle;

    dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);

    GraphicEqSetBandFreq(graphic_eq_handle, band_num + 1, freq);
}

void DfxDspPrivate::getEqBandFrequencyRange(int band_num, float* min_freq, float* max_freq)
{
    PT_HANDLE* graphic_eq_handle;

    *min_freq = 0;
    *max_freq = 0;

    dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);

    GraphicEqGetBandFrequencyRange(graphic_eq_handle, band_num + 1, min_freq, max_freq);
}

bool DfxDspPrivate::getDefaultEqBandFrequency(int band_num, float* freq)
{
    PT_HANDLE* graphic_eq_handle;
    realtype default_freq;

    dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);

    if (GraphicEqGetDefaultBandFreq(graphic_eq_handle, band_num + 1, &default_freq) != OKAY)
        return false;

    *freq = default_freq;
    return true;
}

float DfxDspPrivate::getEqBandBoostCut(int band_num)
{
    PT_HANDLE* graphic_eq_handle;

	float band_boost_cut = 0.0;

    dfxpEqGetGraphicEqHdl(dfxp_handle_, &graphic_eq_handle);

	GraphicEqGetBandBoostCut(graphic_eq_handle, band_num + 1, &band_boost_cut);

	return band_boost_cut;
}

void DfxDspPrivate::setEqBandBoostCut(int band_num, float boost)
{
	dfxpEqSetBandBoostCut(dfxp_handle_, DFXP_STORAGE_TYPE_MEMORY, band_num + 1, boost);
}
