package com.virtualapplications.play.settings;

import androidx.preference.PreferenceDataStore;

import com.virtualapplications.play.SettingsManager;

/**
 * Keeps preferences in the emulator's configuration, instead of Android's.
 */
class EmulatorDataStore extends PreferenceDataStore
{
	@Override
	public boolean getBoolean(String key, boolean defaultValue)
	{
		return SettingsManager.getPreferenceBoolean(key);
	}

	@Override
	public void putBoolean(String key, boolean value)
	{
		SettingsManager.setPreferenceBoolean(key, value);
	}

	@Override
	public int getInt(String key, int defaultValue)
	{
		return SettingsManager.getPreferenceInteger(key);
	}

	@Override
	public void putInt(String key, int value)
	{
		SettingsManager.setPreferenceInteger(key, SettingsManager.getNearestValue(key, value));
	}

	//Lists and text fields hold integers as text.

	@Override
	public String getString(String key, String defaultValue)
	{
		return String.valueOf(getInt(key, 0));
	}

	@Override
	public void putString(String key, String value)
	{
		try
		{
			putInt(key, Integer.parseInt(value));
		}
		catch(NumberFormatException e)
		{
			//Not a number: the value stays as it was
		}
	}
}
